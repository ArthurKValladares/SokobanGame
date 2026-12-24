#include "engine/MakerControllerParts.hpp"

#include "engine/text/MakerText.hpp"
#include "engine/ui/MakerHelp.hpp"
#include "engine/ui/UiScale.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cmath>

// The camera over the board, by pointer, by keys and detached from it, and the
// cursor that walks the board without a pointer.
namespace sokoban {

using namespace makerController;

bool MakerController::handleCameraEvent(const SDL_Event& event)
{
    if (!detachedCamera_.active()) return false;

    if (event.type == SDL_EVENT_WINDOW_RESIZED ||
        event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) {
        viewport_.reset();
    }
    SDL_Window* const window = host_.window();
    const bool canCapture = cameraDialog_ && !host_.optionsOpen() &&
        viewport_ && event.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
        event.button.windowID == SDL_GetWindowID(window) &&
        ui_.contains(
            *viewport_,
            scaleUiPosition(
                { event.button.x, event.button.y },
                host_.windowSize(),
                host_.windowPixelSize()));
    const bool wasCaptured = detachedCamera_.capturingMouse();
    if (detachedCamera_.handleEvent(event, window, canCapture)) {
        if (wasCaptured != detachedCamera_.capturingMouse())
            ui_.cancelPointerInteraction();
        return true;
    }
    if (detachedCamera_.capturingMouse()) {
        if (event.type == SDL_EVENT_KEY_DOWN ||
            event.type == SDL_EVENT_KEY_UP) {
            input_.handleEvent(event, InputState::PressPolicy::Suppress);
            return true;
        }
        if (event.type == SDL_EVENT_MOUSE_WHEEL) return true;
    }
    return false;
}

bool MakerController::updateViewportNavigation(
    const InputRouter::PointerInput& pointer,
    UiRect scene,
    std::optional<Vec2> wheelPosition,
    bool enabled)
{
    if (!enabled || scene.size.x <= 0.0f || scene.size.y <= 0.0f) {
        panPosition_.reset();
        return false;
    }

    const auto toPixels = [&](Vec2 point) {
        return scaleUiPosition(
            point, host_.windowSize(), host_.windowPixelSize());
    };
    const bool editing = pointer.primaryDown || session_->strokeActive() ||
        meshGizmo_.dragging() || areaDragAnchor_;
    if (!panPosition_ && !editing && pointer.middlePressedAt) {
        const Vec2 press = toPixels(*pointer.middlePressedAt);
        if (ui_.contains(scene, press)) {
            panPosition_ = press;
            session_->cancelMove();
            ui_.cancelPointerInteraction();
        }
    }
    if (panPosition_) {
        if (pointer.middleDown || pointer.middleReleasedAt) {
            const Vec2 current = pointer.middleReleasedAt
                ? toPixels(*pointer.middleReleasedAt)
                : ui_.mousePosition();
            Vec2 delta = current - *panPosition_;
            if (const auto board = projectedBoardFootprint(scene)) {
                delta = MakerViewportCamera::limitPan(delta, *board, scene);
            }
            viewportCamera_.pan(delta, scene.size);
            panPosition_ = current;
        }
        if (!pointer.middleDown) panPosition_.reset();
        return true;
    }
    if (!editing && pointer.wheel.y != 0.0f && wheelPosition &&
        ui_.contains(scene, *wheelPosition)) {
        auto board = projectedBoardFootprint(scene);
        const float factor =
            viewportCamera_.zoom(pointer.wheel.y, *wheelPosition, scene);
        if (board && factor != 1.0f) {
            // Zooming in beside the board pushes it away from the pointer,
            // and far enough in, off the screen. Scale last frame's
            // footprint the way the zoom just did and pan back whatever is
            // missing.
            for (Vec2& corner : *board) {
                corner = *wheelPosition + (corner - *wheelPosition) * factor;
            }
            const Vec2 correction =
                MakerViewportCamera::limitPan({}, *board, scene);
            if (correction != Vec2 {}) {
                viewportCamera_.pan(correction, scene.size);
            }
        }
        return true;
    }
    return false;
}

std::optional<MakerViewportCamera::Footprint> MakerController::
    projectedBoardFootprint(UiRect scene)
{
    if (!boardFootprint_) return std::nullopt;
    const auto& board = *boardFootprint_;
    // On top of the ground layer, where the board cursor is projected too.
    const std::array<GridPosition3, 4> corners { {
        { board.left, board.top, 1 },
        { board.right, board.top, 1 },
        { board.right, board.bottom, 1 },
        { board.left, board.bottom, 1 },
    } };
    MakerViewportCamera::Footprint projected {};
    for (std::size_t i = 0; i < corners.size(); ++i) {
        const auto pixel = host_.projectToScene(toVec3(corners[i]), scene);
        // A corner the camera cannot project leaves nothing to measure
        // against, so the gesture is not limited.
        if (!pixel) return std::nullopt;
        projected[i] = *pixel;
    }
    return projected;
}

void MakerController::clearBoardCursor()
{
    boardCursor_.reset();
    boardAreaAnchor_.reset();
    boardDirection_ = {};
    boardReveal_ = false;
}

std::string_view MakerController::boardCursorHint()
{
    constexpr std::array directions {
        InputAction::MakerBoardUp,
        InputAction::MakerBoardDown,
        InputAction::MakerBoardLeft,
        InputAction::MakerBoardRight,
    };
    const bool gamepad = input_.activeDevice() == ActiveInputDevice::Gamepad;
    const auto device =
        gamepad ? BindingDeviceClass::Gamepad : BindingDeviceClass::Keyboard;
    const InputBindings& bindings = input_.bindings();
    bool current = boardCursorHint_.device == device;
    for (std::size_t i = 0; i < directions.size(); ++i) {
        const auto& saved = bindings.forAction(directions[i]);
        if (boardCursorHint_.bindings[i] == saved) continue;
        boardCursorHint_.bindings[i] = saved;
        current = false;
    }
    if (!current) {
        boardCursorHint_.device = device;
        boardCursorHint_.text = trf(
            gamepad ? MakerText::BoardCursorHintGamepad
                    : MakerText::BoardCursorHintKeyboard,
            { { "keys",
                makerHelp::boardCursorDirectionsLabel(ui_.frameArena(), bindings, device) } });
    }
    return boardCursorHint_.text;
}

void MakerController::toggleBoardCursor(std::optional<GridPosition3> hovered)
{
    if (boardCursor_) {
        clearBoardCursor();
        return;
    }
    auto& maker = *session_;
    const auto& editor = maker.editor();
    if (editor.documentWidth() == 0 || editor.documentHeight() == 0) return;
    maker.endStroke();
    maker.cancelMove();
    areaDragAnchor_.reset();
    ui_.cancelPointerInteraction();
    boardCursor_ = hovered && screenContains(editor, *hovered)
        ? xy(*hovered)
        : GridPosition {
              static_cast<int>(editor.documentWidth() / 2),
              static_cast<int>(editor.documentHeight() / 2),
          };
    boardReveal_ = true;
}

GridPosition MakerController::nextBoardStep(
    GridPosition direction,
    bool projectionReady)
{
    const auto now = std::chrono::steady_clock::now();
    const bool held = direction == boardDirection_;
    boardDirection_ = direction;
    if (direction == GridPosition {} || (held && now < boardNextStep_))
        return {};
    boardNextStep_ = now + std::chrono::milliseconds(held ? 85 : 300);
    if (!projectionReady) return direction;
    // Step the way the board lies on screen.
    const Vec3 right = host_.sceneCamera()->right;
    const GridPosition along = std::abs(right.x) >= std::abs(right.y)
        ? GridPosition { right.x < 0.0f ? -1 : 1, 0 }
        : GridPosition { 0, right.y < 0.0f ? -1 : 1 };
    return { along.x * direction.x - along.y * direction.y,
             along.y * direction.x + along.x * direction.y };
}

std::optional<GridPosition3> MakerController::updateBoardCursor(
    GridPosition direction,
    UiRect scene,
    bool projectionReady)
{
    if (!boardCursor_) return std::nullopt;
    auto& maker = *session_;
    const auto& editor = maker.editor();
    if (editor.documentWidth() == 0 || editor.documentHeight() == 0)
        return std::nullopt;
    const GridPosition previous = *boardCursor_;
    const GridPosition next =
        previous + nextBoardStep(direction, projectionReady);
    boardCursor_ = GridPosition {
        std::clamp(next.x, 0, static_cast<int>(editor.documentWidth()) - 1),
        std::clamp(next.y, 0, static_cast<int>(editor.documentHeight()) - 1),
    };
    const GridPosition3 cell { boardCursor_->x,
                               boardCursor_->y,
                               static_cast<int>(editor.activeLayer()) };
    if (boardAreaAnchor_ &&
        (maker.tool() != MakerSession::Tool::SelectArea ||
         boardAreaAnchor_->z != cell.z || isMakerPropertyPanel(panel_))) {
        boardAreaAnchor_.reset();
    }
    if (boardCursor_ != previous) {
        boardReveal_ = true;
        if (boardAreaAnchor_) (void)maker.selectArea(*boardAreaAnchor_, cell);
    }
    if (boardReveal_ && projectionReady) {
        revealBoardCell(cell, scene);
        boardReveal_ = false;
    }
    return cell;
}

void MakerController::revealBoardCell(GridPosition3 cell, UiRect scene)
{
    const auto projected = host_.projectToScene(
        toVec3({ cell.x, cell.y, std::max(1, cell.z) }) +
            Vec3 { 0.5f, 0.5f, 0.03f },
        scene);
    if (!projected) {
        viewportCamera_.frameSelection(cell, cell);
        return;
    }
    const Vec2 inset = scene.size * MakerViewportCamera::keepInViewFraction;
    const Vec2 low = scene.position + inset;
    const Vec2 high = scene.position + scene.size - inset;
    const Vec2 visible { std::clamp(projected->x, low.x, high.x),
                         std::clamp(projected->y, low.y, high.y) };
    if (visible != *projected)
        viewportCamera_.pan(visible - *projected, scene.size);
}

void MakerController::activateBoardCursor(
    GridPosition3 cell,
    const InputRouter::Frame& input)
{
    auto& maker = *session_;
    const auto& keys = input.makerEditor;
    if (input.makerBoard.contextPressed || panel_ == MakerPanel::TileProperties) {
        inspectBoardCell(cell);
        return;
    }
    if (panel_ == MakerPanel::LevelProperties) return;
    if (keys.pickModifier) {
        if (maker.pickTile(cell) && maker.linkLayerIsolated())
            viewport_.reset();
        return;
    }
    if (keys.moving) {
        (void)maker.moveCell(cell);
        return;
    }
    const auto mode = strokeModeFor(keys);
    if (mode == MakerSession::StrokeMode::Brush) {
        switch (maker.tool()) {
        case MakerSession::Tool::SelectArea:
            if (boardAreaAnchor_) {
                (void)maker.selectArea(*boardAreaAnchor_, cell);
                boardAreaAnchor_.reset();
            } else if (maker.selectArea(cell, cell)) {
                boardAreaAnchor_ = cell;
            }
            return;
        case MakerSession::Tool::FloodFill:
            (void)maker.floodFill(cell);
            return;
        case MakerSession::Tool::PasteArea:
            (void)maker.pasteSelection(cell);
            return;
        case MakerSession::Tool::Connect:
            (void)maker.connectCell(cell);
            return;
        case MakerSession::Tool::ConnectSelectors:
            (void)maker.clickPuzzleSelectorConnection(cell);
            return;
        case MakerSession::Tool::Paint:
            if (maker.overworld() && !maker.placingTileDecoration() &&
                openSelectorTarget(cell))
                return;
            break;
        case MakerSession::Tool::Erase:
            break;
        }
    }
    (void)maker.beginStroke(cell, mode);
    maker.endStroke();
}

} // namespace sokoban
