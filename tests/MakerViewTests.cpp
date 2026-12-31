#include "TestHarness.hpp"
#include "UiTextSearch.hpp"

#include "engine/CampaignLibrary.hpp"
#include "engine/InputBindings.hpp"
#include "engine/Localization.hpp"
#include "engine/MakerSession.hpp"
#include "engine/ui/FontAtlas.hpp"
#include "engine/ui/UiDialog.hpp"
#include "engine/ui/MakerHelp.hpp"
#include "engine/ui/MakerPaletteVariants.hpp"
#include "engine/ui/MakerTileGuide.hpp"
#include "engine/ui/MakerView.hpp"
#include "engine/ui/UiColorValues.hpp"
#include "engine/ui/UiTheme.hpp"
#include "engine/ui/UiTextEdit.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <utility>
#include <vector>

namespace {

using namespace sokoban;

bool intersects(UiRect first, UiRect second)
{
    return first.position.x < second.position.x + second.size.x &&
        second.position.x < first.position.x + first.size.x &&
        first.position.y < second.position.y + second.size.y &&
        second.position.y < first.position.y + first.size.y;
}

bool leavesBoardClear(const UiDrawCommand& command, const MakerLayout& layout)
{
    if (!intersects(command.rect, layout.board) || (command.clip && !intersects(*command.clip, layout.board))) {
        return true;
    }
    const UiRect controls {
        layout.board.position + Vec2 { 10.0f, 10.0f } * layout.scale,
        Vec2 { 350.0f, 28.0f } * layout.scale,
    };
    if (!command.clip) return false;
    const UiRect clip = *command.clip;
    return clip.position.x >= controls.position.x && clip.position.y >= controls.position.y &&
        clip.position.x + clip.size.x <= controls.position.x + controls.size.x &&
        clip.position.y + clip.size.y <= controls.position.y + controls.size.y;
}

void testBoardStaysOpen(const FontAtlas& font)
{
    TEST("makerChromeLeavesBoardViewportOpen");
    UiContext ui(font);
    MakerView view;
    constexpr std::array viewports { Vec2 { 640.0f, 480.0f }, Vec2 { 1280.0f, 720.0f } };
    for (Vec2 viewport : viewports) {
        const MakerLayout layout = MakerView::layout(viewport);
        CHECK(layout.board.size.x >= 300.0f);
        CHECK(layout.board.size.y >= 300.0f);
        CHECK(!intersects(layout.board, layout.palette));
        CHECK(!intersects(layout.board, layout.toolbar));
        CHECK(!intersects(layout.board, layout.footer));
        ui.beginFrame(viewport, UiPointerInput {});
        (void)view.draw(ui, layout, {});
        ui.endFrame();
        CHECK(std::ranges::all_of(ui.drawData().commands, [&](const UiDrawCommand& command) {
            return leavesBoardClear(command, layout);
        }));
        const MakerLayout playtest = MakerView::playtestLayout(viewport);
        CHECK(playtest.toolbar == (UiRect { {}, { viewport.x, 62.0f } }));
        CHECK(playtest.board == (UiRect { { 0.0f, 62.0f }, { viewport.x, viewport.y - 62.0f } }));
        CHECK(playtest.palette.size == Vec2 {});
        CHECK(playtest.footer.size == Vec2 {});
        std::vector<std::pair<UiRect, UiRect>> activeGlyphs;
        for (bool solved : { false, true }) {
            ui.beginFrame(viewport, UiPointerInput {});
            CHECK(view.drawPlaytest(ui, playtest, { .solved = solved }).command == MakerCommand::None);
            ui.endFrame();
            std::vector<std::pair<UiRect, UiRect>> glyphs;
            for (const auto& command : ui.drawData().commands) {
                CHECK(!intersects(command.rect, playtest.board) ||
                    (command.clip && !intersects(*command.clip, playtest.board)));
                if (command.kind == UiDrawKind::FontGlyph) {
                    glyphs.emplace_back(command.rect, command.uvRect);
                }
            }
            CHECK(!glyphs.empty());
            if (solved) {
                CHECK(glyphs != activeGlyphs);
            } else {
                activeGlyphs = std::move(glyphs);
            }
        }
    }
}

void testPalettePointerOwnership(const FontAtlas& font)
{
    TEST("makerPaletteSelectsOnlyFromItsOwnPress");
    constexpr Vec2 viewport { 640.0f, 776.0f };
    const MakerLayout layout = MakerView::layout(viewport);
    UiContext ui(font);
    MakerView view;
    const auto draw = [&](UiPointerInput pointer = {}, MakerViewInput input = {}) {
        ui.beginFrame(viewport, pointer);
        const auto action = view.draw(ui, layout, {}, input);
        ui.endFrame();
        return action;
    };
    const auto swatch = [&](TileType tile) -> std::optional<Vec2> {
        for (const auto& command : ui.drawData().commands) {
            if (command.kind == UiDrawKind::Solid && command.rect.size == Vec2 { 16.0f, 16.0f } &&
                command.color == tileColor(tile)) {
                const Vec2 center = command.rect.position + command.rect.size * 0.5f;
                if (command.clip && ui.contains(*command.clip, center)) return center;
            }
        }
        return std::nullopt;
    };
    (void)draw();
    const auto goal = swatch(TileType::End);
    CHECK(goal.has_value());
    if (!goal) return;
    const Vec2 board = layout.board.position + layout.board.size * 0.5f;
    CHECK(!draw({ .position = *goal, .down = true, .pressedAt = *goal }).tile);
    CHECK(!draw({ .position = board, .releasedAt = board }).tile);
    CHECK(!draw({ .position = board, .down = true, .pressedAt = board }).tile);
    CHECK(!draw({ .position = *goal, .releasedAt = *goal }).tile);
    CHECK(draw({ .position = *goal, .pressedAt = *goal, .releasedAt = *goal }).tile == TileType::End);

    (void)draw({ .position = board }, { .wheelY = -100.0f, .wheelPosition = board });
    CHECK(swatch(TileType::End).has_value());
    (void)draw({ .position = *goal }, { .wheelY = -100.0f, .wheelPosition = *goal });
    CHECK(!swatch(TileType::End));
}

void testDisplayScale(const FontAtlas& font)
{
    TEST("makerDisplayScalePreservesLogicalLayoutAndScroll");
    constexpr Vec2 logicalViewport { 640.0f, 776.0f };
    constexpr float scale = 2.0f;
    const Vec2 viewport = logicalViewport * scale;
    const MakerLayout logical = MakerView::layout(logicalViewport);
    const MakerLayout physical = MakerView::layout(viewport, scale);
    CHECK(physical.scale == scale);
    const auto pixels = [](UiRect rect) -> UiRect {
        return { rect.position * scale, rect.size * scale };
    };
    CHECK(physical.board == pixels(logical.board));
    CHECK(physical.palette == pixels(logical.palette));
    CHECK(physical.toolbar == pixels(logical.toolbar));
    CHECK(physical.footer == pixels(logical.footer));
    const MakerLayout logicalPlaytest = MakerView::playtestLayout(logicalViewport);
    const MakerLayout physicalPlaytest = MakerView::playtestLayout(viewport, scale);
    CHECK(physicalPlaytest.toolbar == pixels(logicalPlaytest.toolbar));
    CHECK(physicalPlaytest.board == pixels(logicalPlaytest.board));
    CHECK(physicalPlaytest.scale == scale);

    UiContext ui(font);
    MakerView view;
    const auto draw = [&](MakerViewInput input = {}) {
        ui.beginFrame(viewport, UiPointerInput {});
        (void)view.draw(ui, physical, {}, input);
        ui.endFrame();
    };
    const auto goal = [&]() -> std::optional<UiRect> {
        const auto swatch = std::ranges::find_if(ui.drawData().commands, [](const UiDrawCommand& command) {
            return command.kind == UiDrawKind::Solid && command.rect.size == Vec2 { 32.0f, 32.0f } &&
                command.color == tileColor(TileType::End);
        });
        if (swatch != ui.drawData().commands.end()) return swatch->rect;
        return std::nullopt;
    };
    draw();
    CHECK(std::ranges::all_of(ui.drawData().commands, [&](const UiDrawCommand& command) {
        return leavesBoardClear(command, physical);
    }));
    CHECK(std::ranges::any_of(ui.drawData().commands, [](const UiDrawCommand& command) {
        return command.kind == UiDrawKind::FontGlyph && command.fontSize == 48.0f;
    }));
    const auto firstGoal = goal();
    CHECK(firstGoal.has_value());
    if (!firstGoal) return;
    draw({ .wheelY = -1.0f, .wheelPosition = firstGoal->position });
    const auto shiftedGoal = goal();
    CHECK(shiftedGoal.has_value());
    if (shiftedGoal) CHECK(firstGoal->position.y - shiftedGoal->position.y == 52.0f * scale);
}

std::vector<Vec2> visibleTileSwatches(const UiContext& ui, const MakerLayout& layout)
{
    std::vector<Vec2> result;
    for (const auto& command : ui.drawData().commands) {
        if (command.kind != UiDrawKind::Solid ||
            command.rect.size != Vec2 { 16.0f, 16.0f } * layout.scale) {
            continue;
        }
        const Vec2 center = command.rect.position + command.rect.size * 0.5f;
        if (ui.contains(layout.palette, center) && command.clip && ui.contains(*command.clip, center)) {
            result.push_back(center);
        }
    }
    return result;
}

void testContiguousPaletteRows(const FontAtlas& font)
{
    TEST("makerTileGroupsShareRowEdgesWithoutSharingClicks");
    constexpr Vec2 viewport { 1280, 1120 };
    constexpr float scale = 1.25f;
    const auto layout = MakerView::layout(viewport, scale);
    UiContext ui(font);
    MakerView view;
    const auto draw = [&](UiPointerInput pointer = {}) {
        ui.beginFrame(viewport, pointer);
        const auto action = view.draw(ui, layout, {});
        ui.endFrame();
        return action.tile;
    };
    (void)draw();
    const auto rows = visibleTileSwatches(ui, layout);
    CHECK(rows.size() >= 16);
    if (rows.size() < 16) return;
    constexpr float pitch = 32.0f * scale;
    CHECK(rows[0].y == layout.palette.position.y + 132.0f * scale);
    for (std::size_t i = 1; i < 14; ++i)
        CHECK(rows[i].y - rows[i - 1].y == pitch);
    // Keep space for the Terrain heading and a gap between the two groups.
    CHECK(rows[14].y - rows[13].y == pitch + (28.0f + 6.0f) * scale);
    CHECK(rows[15].y - rows[14].y == pitch);

    const Vec2 wall = rows[1] - Vec2 { 0, pitch * 0.5f };
    const Vec2 ground = wall - Vec2 { 0, 1 };
    CHECK(draw({ .position = ground, .pressedAt = ground, .releasedAt = ground }) == TileType::Ground);
    CHECK(draw({ .position = wall, .pressedAt = wall, .releasedAt = wall }) == TileType::Wall);
    CHECK(!draw({ .position = ground, .down = true, .pressedAt = ground }));
    CHECK(!draw({ .position = wall, .releasedAt = wall }));
}

void testMakerButtonFeedback(const FontAtlas& font)
{
    TEST("makerToolsTabsAndTilesShareLeftSelectionAndHoverMarkers");
    for (float scale : { 1.0f, 1.75f }) {
        const Vec2 viewport = Vec2 { 1280, 900 } * scale;
        const auto layout = MakerView::layout(viewport, scale);
        UiContext ui(font);
        MakerView view;
        const auto draw = [&](Vec2 pointer) {
            ui.beginFrame(viewport, UiPointerInput { .position = pointer });
            const auto action = view.draw(ui, layout, {});
            ui.endFrame();
            CHECK(!action.tile && action.command == MakerCommand::None);
        };
        // Inspect the last face under the label, then its vertical marker.
        // Tile rows share a background until one is hovered or selected.
        const auto appearance = [&](Vec2 point) {
            struct Appearance { Vec4 fill; Vec4 marker; };
            Appearance result {};
            float left = 0;
            for (const auto& command : ui.drawData().commands) {
                if (command.kind != UiDrawKind::LatticeSurface && command.kind != UiDrawKind::Solid) continue;
                if (command.clip && !ui.contains(*command.clip, point)) continue;
                const auto rect = command.rect;
                if (ui.contains(rect, point)) {
                    left = rect.position.x;
                    result = { command.color, {} };
                } else if (command.kind == UiDrawKind::Solid && rect.position.x >= left &&
                           rect.position.x + rect.size.x <= left + 8 * scale &&
                           rect.size.y > 2 * rect.size.x && rect.size.y >= 8 * scale &&
                           ui.contains(rect, { rect.position.x, point.y })) {
                    result.marker = command.color;
                }
            }
            return result;
        };
        const Vec2 paint = Vec2 { 58, 70 } * scale;
        const Vec2 undo = Vec2 { 450, 70 } * scale;
        const Vec2 tabRow = layout.palette.position + Vec2 { 0, layout.palette.size.y - 19.5f * scale };
        const Vec2 tiles = tabRow + Vec2 { 28, 0 } * scale;
        const Vec2 properties = tabRow + Vec2 { 146, 0 } * scale;
        const Vec2 basics = layout.palette.position + Vec2 { 90, 102 } * scale;
        const Vec2 ground = layout.palette.position + Vec2 { 90, 132 } * scale;
        const Vec2 rock = layout.palette.position + Vec2 { 90, 196 } * scale;

        draw({});
        CHECK(appearance(paint).marker == uiTheme::accent);
        CHECK(appearance(tiles).marker == uiTheme::accent);
        float tabSize = 0.0f;
        for (const auto& command : ui.drawData().commands) {
            if (command.kind != UiDrawKind::FontGlyph || !command.clip ||
                !ui.contains(layout.palette, command.clip->position) ||
                std::abs(command.clip->position.y - (tiles.y - 13.5f * scale)) > 0.1f)
                continue;
            if (tabSize == 0.0f) tabSize = command.fontSize;
            CHECK(std::abs(tabSize - command.fontSize) < 0.1f);
        }
        CHECK(tabSize > 0.0f);
        const auto tabFill = appearance(properties).fill;
        const auto rockFill = appearance(rock).fill;
        const auto disabledFill = appearance(undo).fill;
        const auto groupFill = appearance(basics).fill;
        CHECK(groupFill != rockFill && groupFill != appearance(ground).fill && groupFill != tabFill);
        draw(basics);
        CHECK(appearance(basics).fill != groupFill && appearance(basics).marker == uiTheme::brass);
        draw(properties);
        const auto hover = appearance(properties);
        CHECK(hover.marker == uiTheme::brass && hover.fill != tabFill);
        CHECK(appearance(tiles).marker == uiTheme::accent);
        draw(rock);
        CHECK(appearance(rock).marker == uiTheme::brass);
        CHECK(appearance(rock).fill != rockFill && appearance(rock).fill == hover.fill);
        CHECK(appearance(properties).fill == tabFill && appearance(properties).marker == Vec4 {});
        draw(tiles);
        CHECK(appearance(tiles).marker == uiTheme::brass);
        draw(undo);
        CHECK(appearance(undo).fill == disabledFill && appearance(undo).marker == Vec4 {});
        CHECK(appearance(tiles).marker == uiTheme::accent);
    }
}

void testPlaytestControls(const FontAtlas& font)
{
    TEST("makerTestPlayAndReturnPreservePaletteSearch");
    constexpr Vec2 viewport { 1280.0f, 960.0f };
    constexpr float scale = 2.0f;
    const MakerLayout layout = MakerView::layout(viewport, scale);
    const MakerLayout playtest = MakerView::playtestLayout(viewport, scale);
    UiContext ui(font);
    MakerView view;
    const auto drawEditor = [&](UiPointerInput pointer = {}) {
        ui.beginFrame(viewport, pointer);
        const auto action = view.draw(ui, layout, {});
        ui.endFrame();
        return action.command;
    };
    const auto drawTest = [&](UiPointerInput pointer = {}, bool solved = false) {
        ui.beginFrame(viewport, pointer);
        const auto action = view.drawPlaytest(ui, playtest, { .solved = solved });
        ui.endFrame();
        return action.command;
    };
    const Vec2 testPlay { viewport.x - 206.0f * scale, 31.0f * scale };
    const Vec2 returnToMaker { viewport.x - 100.0f * scale, 31.0f * scale };
    const Vec2 board = layout.board.position + layout.board.size * 0.5f;
    const Vec2 playtestBoard = playtest.board.position + playtest.board.size * 0.5f;

    CHECK(drawEditor() == MakerCommand::None);
    CHECK(view.focusTileSearch());
    auto* edit = view.activeTextEdit();
    CHECK(edit != nullptr);
    if (!edit) return;
    CHECK(edit->insert("basics cliff"));
    CHECK(drawEditor({ .position = testPlay, .down = true, .pressedAt = testPlay }) == MakerCommand::None);
    CHECK(drawEditor({ .position = board, .releasedAt = board }) == MakerCommand::None);
    CHECK(drawEditor({ .position = testPlay, .pressedAt = testPlay, .releasedAt = testPlay }) ==
        MakerCommand::TestPlay);

    CHECK(drawTest() == MakerCommand::None);
    CHECK(!view.tileSearchFocused() && !view.focusTileSearch());
    CHECK(visibleTileSwatches(ui, layout).empty());
    CHECK(drawTest({ .position = playtestBoard, .down = true, .pressedAt = playtestBoard }) == MakerCommand::None);
    CHECK(drawTest({ .position = returnToMaker, .releasedAt = returnToMaker }) == MakerCommand::None);
    CHECK(drawTest({ .position = returnToMaker, .pressedAt = returnToMaker, .releasedAt = returnToMaker }, true) ==
        MakerCommand::ReturnToMaker);

    CHECK(drawEditor() == MakerCommand::None);
    CHECK(view.focusTileSearch());
    CHECK(edit->text() == "basics cliff");
    CHECK(visibleTileSwatches(ui, layout).size() == 1);
}

void testMakerOptionsButton(const FontAtlas& font)
{
    TEST("makerOptionsStaysBesideBackAcrossToolbarLayouts");
    for (const float width : { 480.0f, 640.0f, 1280.0f, 1440.0f }) {
        constexpr float scale = 1.75f;
        const Vec2 viewport = Vec2 { width, 600.0f } * scale;
        const auto layout = MakerView::layout(viewport, scale);
        UiContext ui(font);
        MakerView view;
        const auto draw = [&](UiPointerInput pointer, UiNavigation navigation = {}) {
            ui.beginFrame(viewport, pointer);
            const auto action = view.draw(ui, layout, {}, { .navigation = navigation });
            ui.endFrame();
            return action.command;
        };
        const Vec2 options = Vec2 { width - 150.0f, 31.0f } * scale;
        const Vec2 back = Vec2 { width - 80.0f, 31.0f } * scale;
        CHECK(draw({ .position = options, .down = true, .pressedAt = options }) == MakerCommand::None);
        CHECK(draw({ .position = back, .releasedAt = back }) == MakerCommand::None);
        CHECK(draw({ .position = options, .pressedAt = options, .releasedAt = options }) == MakerCommand::Options);
        CHECK(!view.toolbarOverflowOpen());
        CHECK(draw({}, { .next = true }) == MakerCommand::None);
        CHECK(draw({}, { .activate = true }) == MakerCommand::Back);
        CHECK(draw({}, { .previous = true }) == MakerCommand::None);
        CHECK(draw({}, { .activate = true }) == MakerCommand::Options);
    }
}

void testHelpDialog(const FontAtlas& font)
{
    TEST("makerHelpOpensScrollsAndShowsCurrentBindings");
    constexpr Vec2 viewport { 640.0f, 480.0f };
    const MakerLayout layout = MakerView::layout(viewport);
    UiContext ui(font);
    MakerView view;
    const auto click = [](Vec2 position) {
        return UiPointerInput { .position = position, .pressedAt = position, .releasedAt = position };
    };
    constexpr Vec2 helpButton { viewport.x - 29.0f, 31.0f };
    constexpr Vec2 backButton { viewport.x - 96.0f, 31.0f };
    constexpr Vec2 testPlayButton { viewport.x - 206.0f, 31.0f };
    const auto editor = [&](UiPointerInput pointer) {
        ui.beginFrame(viewport, pointer);
        const auto command = view.draw(ui, layout, {}).command;
        ui.endFrame();
        return command;
    };
    CHECK(editor({ .position = helpButton, .down = true, .pressedAt = helpButton }) == MakerCommand::None);
    CHECK(editor({ .position = backButton, .releasedAt = backButton }) == MakerCommand::None);
    CHECK(editor(click(backButton)) == MakerCommand::Back);
    CHECK(editor(click(helpButton)) == MakerCommand::Help);

    auto bindings = defaultInputBindings();
    std::vector<std::pair<UiRect, UiRect>> helpGlyphs;
    const auto dialog = [&](UiPointerInput pointer = {}, MakerViewInput input = {}) {
        ui.beginFrame(viewport, pointer);
        const auto editorAction = view.draw(ui, layout, {}, { .interactive = false });
        CHECK(editorAction.command == MakerCommand::None && !editorAction.tile);
        const std::size_t overlay = ui.drawData().commands.size();
        const bool closed = view.drawHelp(ui, viewport, layout.scale, bindings, input);
        ui.endFrame();
        helpGlyphs.clear();
        const auto& commands = ui.drawData().commands;
        for (std::size_t index = overlay; index < commands.size(); ++index) {
            const auto& command = commands[index];
            if (command.kind == UiDrawKind::FontGlyph) {
                helpGlyphs.emplace_back(command.rect, command.uvRect);
            }
        }
        return closed;
    };

    view.beginHelp();
    CHECK(!dialog());
    const auto top = helpGlyphs;
    CHECK(!top.empty());
    CHECK(!dialog(click(testPlayButton)));
    CHECK(helpGlyphs == top);
    CHECK(!dialog({}, { .wheelY = -100.0f, .wheelPosition = Vec2 {} }));
    CHECK(helpGlyphs == top);
    CHECK(!dialog({}, { .wheelY = -100.0f, .wheelPosition = viewport * 0.5f }));
    CHECK(helpGlyphs != top);
    CHECK(!helpGlyphs.empty());
    CHECK(dialog({}, { .navigation = { .activate = true } }));

    view.beginHelp();
    CHECK(!dialog());
    CHECK(helpGlyphs == top);
    assignBinding(bindings, InputAction::EditorRotateTile, KeyboardBinding { "P" });
    CHECK(!dialog());
    CHECK(helpGlyphs != top);

    // The board cursor's four directions share one row, and it names the
    // keys once any of them has been rebound.
    FrameArena labels("test", 4096);
    const auto directionsRow = std::ranges::find(
        makerHelp::viewportRows, true, &makerHelp::Row::usesBoardCursorDirections);
    CHECK(directionsRow != std::end(makerHelp::viewportRows));
    if (directionsRow == std::end(makerHelp::viewportRows)) return;
    auto directions = defaultInputBindings();
    CHECK(makerHelp::shortcutLabel(labels, *directionsRow, directions) == "Arrow keys / D-pad or left stick");
    assignBinding(directions, InputAction::MakerBoardUp, KeyboardBinding { "I" });
    CHECK(makerHelp::boardCursorDirectionsLabel(labels, directions, BindingDeviceClass::Keyboard) ==
        "I, Down, Left, Right");
    CHECK(makerHelp::boardCursorDirectionsLabel(labels, directions, BindingDeviceClass::Gamepad) ==
        "D-pad or left stick");
    CHECK(makerHelp::shortcutLabel(labels, *directionsRow, directions) ==
        "I, Down, Left, Right / D-pad or left stick");
    assignBinding(directions, InputAction::MakerBoardLeft, GamepadButtonBinding { "west" });
    CHECK(makerHelp::boardCursorDirectionsLabel(labels, directions, BindingDeviceClass::Gamepad) ==
        "Pad dpup / Pad lefty-, Pad dpdown / Pad lefty+, Pad leftx- / Pad west, Pad dpright / Pad leftx+");
}

void testCameraDialog(const FontAtlas& font)
{
    TEST("makerCameraDialogPreviewsAnglesAndOwnsDetachedControls");
    using Command = MakerCameraDialogAction::Command;
    constexpr Vec2 viewport { 640.0f, 540.0f };
    const MakerLayout layout = MakerView::layout(viewport);
    UiContext ui(font);
    MakerView view;
    MakerCameraDialogState state { .canDetach = true };
    const auto click = [](Vec2 position) {
        return UiPointerInput { .position = position, .pressedAt = position, .releasedAt = position };
    };
    ui.beginFrame(viewport, click({ 459.0f, 69.0f }));
    CHECK(view.draw(ui, layout, {}).command == MakerCommand::Camera);
    ui.endFrame();

    const auto draw = [&](UiPointerInput pointer = {}, UiNavigation navigation = {}) {
        ui.beginFrame(viewport, pointer);
        const auto editor = view.draw(ui, layout, { .showViewportControls = false }, { .interactive = false });
        CHECK(editor.command == MakerCommand::None);
        const auto action = view.drawCameraDialog(ui, layout, state, { .navigation = navigation });
        ui.endFrame();
        CHECK(std::ranges::none_of(ui.drawData().commands, [&](const UiDrawCommand& command) {
            return intersects(command.rect, layout.board) &&
                (!command.clip || intersects(*command.clip, layout.board));
        }));
        return action;
    };
    const Vec2 tiltRight = layout.palette.position + Vec2 { 154.0f, 86.0f };
    const Vec2 detach = layout.palette.position + Vec2 { 160.0f, 214.0f };
    const Vec2 reset = layout.palette.position + Vec2 { 90.0f, 168.0f };
    const Vec2 attach = layout.palette.position + Vec2 { 55.0f, 214.0f };
    const Vec2 apply = layout.palette.position + Vec2 { 150.0f, 324.0f };
    view.beginCameraDialog();
    CHECK(!draw().angles);
    const auto slide = draw(click(tiltRight));
    CHECK(slide.command == Command::None);
    CHECK(slide.angles && slide.angles->valid());
    CHECK(slide.angles && slide.angles->pitchDegrees > state.defaults.pitchDegrees);
    state.angles = slide.angles;
    if (!state.angles) return;
    CHECK(draw(click(reset)).angles == std::nullopt);
    CHECK(draw(click(apply)).command == Command::Apply);
    CHECK(draw(click(detach)).command == Command::ToggleDetached);

    state.detached = true;
    const auto ignored = draw(click(tiltRight));
    CHECK(ignored.command == Command::None);
    CHECK(ignored.angles == state.angles);
    CHECK(draw(click(detach)).command == Command::ResetPose);
    CHECK(draw(click(attach)).command == Command::ToggleDetached);
    state.mouseCaptured = true;
    CHECK(draw(click(attach)).command == Command::None);
    CHECK(draw({}, { .activate = true }).command == Command::None);

    // A puzzle's own zoom sits between the angles and the detached camera.
    const BoardZoom board { .cell = { 1, 1, 0 }, .width = 9, .height = 5, .depth = 2 };
    state = { .canDetach = true, .canZoom = true, .automaticZoom = board };
    const float scale = std::min(1.0f, layout.palette.size.y / 481.0f);
    const auto at = [&](float x, float y) {
        const float inset = 12.0f * scale;
        return click(layout.palette.position +
            Vec2 { inset + x * (layout.palette.size.x - 2.0f * inset), y * scale });
    };
    CHECK(!draw().zoom);
    CHECK(draw(at(0.75f, 266.0f)).zoom == board); // Fixed
    const auto wider = draw(at(0.96f, 231.0f)).zoom;
    CHECK(wider && std::abs(wider->framedTiles() - 10.0f) < 0.001f && wider->cell == board.cell);
    const auto slid = draw(at(0.8f, 231.0f)).zoom;
    CHECK(slid && slid->framedTiles() > 20.0f && slid->valid());
    // The slider stops between whole tiles; - and + go to the ones around it.
    int between = 0;
    for (float x = 0.3f; x < 0.6f; x += 0.01f) {
        const auto zoom = draw(at(x, 231.0f)).zoom;
        CHECK(zoom.has_value());
        if (!zoom) continue;
        const float tenths = zoom->framedTiles() * 10.0f;
        CHECK(std::abs(tenths - std::round(tenths)) < 0.01f);
        if (std::abs(std::fmod(std::round(tenths), 5.0f)) > 0.5f) ++between;
    }
    CHECK(between > 10);
    BoardZoom fractional = board;
    fractional.setFramedTiles(9.3f);
    state.zoom = fractional;
    const auto up = draw(at(0.96f, 231.0f)).zoom;
    CHECK(up && std::abs(up->framedTiles() - 10.0f) < 0.001f);
    CHECK(draw(at(0.04f, 231.0f)).zoom == board);
    state.zoom.reset();
    CHECK(!draw(at(0.5f, 300.0f)).zoom); // Nothing is selected.
    state.selectionZoom = BoardZoom { .width = 3, .height = 3, .depth = 2 };
    CHECK(draw(at(0.5f, 300.0f)).zoom == state.selectionZoom);
    state.zoom = wider;
    CHECK(draw().zoom == wider);
    CHECK(draw(at(0.04f, 231.0f)).zoom == board);
    CHECK(!draw(at(0.25f, 266.0f)).zoom); // Automatic
    CHECK(draw(at(0.75f, 455.0f)).command == Command::Apply);
    state.detached = true;
    CHECK(draw(at(0.25f, 266.0f)).zoom == wider);
}

void testPaletteSearchFiltersWithinGroups(const FontAtlas& font)
{
    TEST("makerPaletteSearchFiltersWithinGroups");
    constexpr Vec2 viewport { 1280.0f, 900.0f };
    const MakerLayout layout = MakerView::layout(viewport);
    UiContext ui(font);
    MakerView view;
    const auto draw = [&](UiPointerInput pointer = {}, MakerViewInput input = {}) {
        ui.beginFrame(viewport, pointer);
        const auto action = view.draw(ui, layout, {}, input);
        ui.endFrame();
        return action;
    };

    (void)draw();
    const auto unfiltered = visibleTileSwatches(ui, layout);
    CHECK(view.focusTileSearch());
    auto* edit = view.activeTextEdit();
    CHECK(edit != nullptr);
    if (!edit) return;
    CHECK(edit->insert("Wa"));
    (void)draw();
    const auto prefix = visibleTileSwatches(ui, layout);
    CHECK(prefix.size() > 2);

    edit->setComposition("Ll", 2, 0);
    (void)draw();
    CHECK(visibleTileSwatches(ui, layout) == prefix);
    CHECK(edit->insert("Ll"));
    (void)draw();
    const auto walls = visibleTileSwatches(ui, layout);
    CHECK(walls.size() == 11);
    if (walls.size() != 4) return;

    const auto headingGlyph = [&](const UiDrawCommand& command) {
        return command.kind == UiDrawKind::FontGlyph && command.fontSize == 15.0f * layout.scale &&
            command.clip && intersects(*command.clip, layout.palette) &&
            command.clip->position.y < walls[0].y;
    };
    // The matching tiles belong to Basics; Terrain's heading follows them
    // for its Randomize Walls tool, and Decorations' for the two snow
    // brushes that sit on and against walls. No heading is emitted for
    // groups without a match.
    CHECK(std::ranges::count_if(ui.drawData().commands, [&](const auto& command) {
        return headingGlyph(command) && command.rect.position.y < walls[0].y;
    }) == 6);
    CHECK(std::ranges::count_if(ui.drawData().commands, [&](const auto& command) {
        return headingGlyph(command) && command.rect.position.y >= walls[0].y &&
            command.rect.position.y < walls[1].y;
    }) == 0);
    CHECK(std::ranges::count_if(ui.drawData().commands, headingGlyph) == 24);

    const auto activatedWhileEditing = draw({}, { .navigation = { .activate = true } });
    CHECK(!activatedWhileEditing.tile && activatedWhileEditing.command == MakerCommand::None);
    view.blurTileSearch();
    CHECK(draw({ .position = walls[0], .pressedAt = walls[0], .releasedAt = walls[0] }).tile ==
        TileType::Wall);
    CHECK(draw({ .position = walls[1], .pressedAt = walls[1], .releasedAt = walls[1] }).tile ==
        TileType::CliffWall);
    CHECK(draw({ .position = walls[2], .pressedAt = walls[2], .releasedAt = walls[2] }).tile ==
        TileType::HedgeWall);
    CHECK(draw({ .position = walls[3], .pressedAt = walls[3], .releasedAt = walls[3] }).tile ==
        TileType::SandstoneWall);
    CHECK(draw({ .position = walls[4], .pressedAt = walls[4], .releasedAt = walls[4] }).tile ==
        TileType::BasaltWall);
    CHECK(draw({ .position = walls[5], .pressedAt = walls[5], .releasedAt = walls[5] }).tile ==
        TileType::MossyRuinWall);

    CHECK(view.focusTileSearch());
    edit->setText("sTrEaM waTER");
    (void)draw();
    const auto stream = visibleTileSwatches(ui, layout);
    CHECK(stream.size() == 1);
    if (stream.size() == 1) {
        view.blurTileSearch();
        CHECK(draw({ .position = stream[0], .pressedAt = stream[0], .releasedAt = stream[0] }).tile ==
            TileType::StreamUp);
    }

    CHECK(view.focusTileSearch());
    edit->setText("boulder skipping stone");
    (void)draw();
    const auto skippingStone = visibleTileSwatches(ui, layout);
    CHECK(skippingStone.size() == 1);
    if (skippingStone.size() == 1) {
        view.blurTileSearch();
        CHECK(draw({ .position = skippingStone[0], .pressedAt = skippingStone[0],
            .releasedAt = skippingStone[0] }).tile == TileType::RoundRock);
    }

    CHECK(view.focusTileSearch());
    edit->setText("zzzz");
    (void)draw();
    CHECK(visibleTileSwatches(ui, layout).empty());
    const auto caret = view.textCaret();
    CHECK(std::ranges::any_of(ui.drawData().commands, [&](const UiDrawCommand& command) {
        return command.kind == UiDrawKind::FontGlyph && command.rect.position.y > caret.position.y + caret.size.y &&
            command.clip && intersects(*command.clip, layout.palette);
    }));
    edit->setText("");
    (void)draw();
    CHECK(visibleTileSwatches(ui, layout) == unfiltered);
}

void testDecorationPalette(const FontAtlas& font)
{
    TEST("makerDecorationPaletteSearchAndBrushControls");
    constexpr Vec2 viewport { 1280.0f, 900.0f };
    const MakerLayout layout = MakerView::layout(viewport);
    UiContext ui(font);
    MakerView view;
    MakerViewState state;
    const auto draw = [&](UiPointerInput pointer = {}, MakerViewInput input = {}) {
        ui.beginFrame(viewport, pointer);
        const auto action = view.draw(ui, layout, state, input);
        ui.endFrame();
        return action;
    };
    const auto click = [&](Vec2 point, MakerViewInput input = {}) {
        return draw({ .position = point, .pressedAt = point, .releasedAt = point }, input);
    };
    const auto search = [&](std::string_view query) {
        CHECK(view.focusTileSearch());
        auto* edit = view.activeTextEdit();
        CHECK(edit != nullptr);
        if (edit) edit->setText(query);
        (void)draw();
        view.blurTileSearch();
    };
    (void)draw();
    const std::array queries { "pebbles", "scree", "grass decorations", "moss decorations", "fallen leaves", "wildflowers", "dry tufts", "mushrooms and ferns", "pine cones", "reeds and cattails", "driftwood", "box hedge", "drystone", "snow drift", "sand drift", "snow cap", "railing", "log rail", "rope and post", "wattle", "iron railing", "snow fence",
        "kelp", "ribbon weed", "milfoil", "sunken log", "stump", "mossy boulders", "staghorn", "brain coral", "gorgonian", "urchins",
        "giant clams", "pirate", "ice shards", "amphora", "travertine", "lava vents", "tube worms", "fallen columns" };
    static_assert(queries.size() == TileDecorations::styles.size());
    for (std::size_t i = 0; i < queries.size(); ++i) {
        search(queries[i]);
        const Vec2 row = layout.palette.position + Vec2 { 60.0f, 132.0f };
        const auto selected = click(row);
        CHECK(!selected.tile && selected.command == MakerCommand::None);
        CHECK(selected.tileDecoration.has_value());
        if (selected.tileDecoration) {
            CHECK(selected.tileDecoration->style == TileDecorations::styles[i]);
            CHECK(selected.tileDecoration->variant == 0);
            CHECK(selected.tileDecoration->quarterTurns == 0);
        }
        CHECK(!click(row, { .interactive = false }).tileDecoration);
    }

    state.tileDecoration = TileDecorations::Brush {
        TileDecorations::Style::Grass, TileDecorations::Layout::Corner, 3, 2, true,
    };
    search("fallen leaves");
    const auto leaves = click(layout.palette.position + Vec2 { 60.0f, 132.0f });
    CHECK(leaves.tileDecoration.has_value());
    if (leaves.tileDecoration) {
        auto expected = *state.tileDecoration;
        expected.style = TileDecorations::Style::Leaves;
        CHECK(*leaves.tileDecoration == expected);
    }

    search("wooden fence");
    const auto fence = click(layout.palette.position + Vec2 { 60.0f, 132.0f });
    CHECK(fence.tileDecoration.has_value());
    if (fence.tileDecoration) {
        CHECK(fence.tileDecoration->style == TileDecorations::Style::Fence);
        CHECK(fence.tileDecoration->layout == TileDecorations::Layout::Edge);
        CHECK(fence.tileDecoration->quarterTurns == 2);
        CHECK(fence.tileDecoration->variant == 3 && fence.tileDecoration->randomVariation);
        state.tileDecoration = fence.tileDecoration;
    }

    state.tileDecoration.reset();
    search("decorations");
    const auto first = click(layout.palette.position + Vec2 { 60.0f, 132.0f });
    CHECK(first.tileDecoration.has_value());
    if (first.tileDecoration) CHECK(first.tileDecoration->style == TileDecorations::Style::Pebbles);
    CHECK(draw({}, { .navigation = { .next = true } }).command == MakerCommand::None);
    CHECK(draw({}, { .navigation = { .next = true } }).command == MakerCommand::None);
    const auto keyboard = draw({}, { .navigation = { .activate = true } });
    CHECK(keyboard.tileDecoration.has_value());
    if (keyboard.tileDecoration) CHECK(keyboard.tileDecoration->style == TileDecorations::Style::Scree);

    state.tileDecoration = TileDecorations::Brush {};
    for (Vec2 size : { Vec2 { 640, 480 }, Vec2 { 1280, 720 } }) {
        ui.beginFrame(size, UiPointerInput {});
        const MakerLayout compact = MakerView::layout(size);
        (void)view.draw(ui, compact, state);
        ui.endFrame();
        CHECK(std::ranges::all_of(ui.drawData().commands, [&](const UiDrawCommand& command) {
            return leavesBoardClear(command, compact);
        }));
    }
}

void testPaletteVariationMenus(const FontAtlas& font)
{
    TEST("makerVariationDotsChooseLayoutsMeshesAndColors");
    constexpr Vec2 viewport { 1280, 900 };
    const auto layout = MakerView::layout(viewport);
    UiContext ui(font);
    MakerView view;
    MakerViewState state;
    const auto draw = [&](UiPointerInput pointer = {}, MakerViewInput input = {}) {
        ui.beginFrame(viewport, pointer);
        const auto action = view.draw(ui, layout, state, input);
        ui.endFrame();
        return action;
    };
    const auto click = [&](Vec2 point) {
        return draw({ .position = point, .pressedAt = point, .releasedAt = point });
    };
    const auto search = [&](std::string_view query) {
        CHECK(view.focusTileSearch());
        view.activeTextEdit()->setText(query);
        (void)draw();
        view.blurTileSearch();
    };
    const Vec2 dot = layout.palette.position + Vec2 { layout.palette.size.x - 31, 132 };
    // This viewport leaves sufficient room for the anchored popup beside the palette.
    const Vec2 popup { dot.x + 19, dot.y - 21 };
    (void)draw();
    search("fallen leaves");
    const auto opened = click(dot);
    CHECK(view.variationMenuOpen());
    CHECK(opened.tileDecoration && opened.tileDecoration->style == TileDecorations::Style::Leaves);
    state.tileDecoration = opened.tileDecoration;
    state.tileDecoration->quarterTurns = 1;
    const auto corner = click(popup + Vec2 { 87, 81 });
    CHECK(corner.tileDecoration.has_value());
    if (corner.tileDecoration) {
        CHECK(corner.tileDecoration->layout == TileDecorations::Layout::Corner);
        CHECK(corner.tileDecoration->quarterTurns == 1);
        state.tileDecoration = corner.tileDecoration;
    }
    CHECK(view.variationMenuOpen());
    const auto random = click(popup + Vec2 { 228, 148 });
    CHECK(random.tileDecoration && random.tileDecoration->randomVariation);
    if (random.tileDecoration) state.tileDecoration = random.tileDecoration;
    const auto third = click(popup + Vec2 { 132, 148 });
    CHECK(third.tileDecoration && third.tileDecoration->variant == 2 && !third.tileDecoration->randomVariation);
    // Closing consumes the outside click instead of activating another palette row.
    const auto outside = click(layout.board.position + layout.board.size * 0.8f);
    CHECK(!view.variationMenuOpen());
    CHECK(!outside.tile && !outside.tileDecoration && outside.command == MakerCommand::None);

    state.tileDecoration.reset();
    state.brush = TileType::GroundRock04;
    state.quarterTurns = 2;
    search("ground");
    CHECK(click(dot).tile == TileType::GroundRock04);
    CHECK(view.variationMenuOpen());
    const auto ground = click(popup + Vec2 { 87, 195 });
    CHECK(ground.tile == TileType::GroundRock02);
    CHECK(ground.randomTileVariation == false);
    if (ground.tile) state.brush = *ground.tile;
    const auto randomGround = click(popup + Vec2 { 137, 295 });
    CHECK(randomGround.tile == TileType::GroundRock02);
    CHECK(randomGround.randomTileVariation == true);
    state.randomTileVariation = true;
    const auto fixedGround = click(popup + Vec2 { 187, 195 });
    CHECK(fixedGround.tile == TileType::GroundRock04);
    CHECK(fixedGround.randomTileVariation == false);

    // The rock comes first; a baked one trades the mesh variations for tints.
    const auto boulders = click(popup + Vec2 { 187, 81 });
    CHECK(boulders.tile == state.brush && !boulders.randomTileVariation);
    CHECK((boulders.groundRock == GroundRock { GroundBodySet::Boulders, state.groundRock.color }));
    if (boulders.groundRock) state.groundRock = *boulders.groundRock;
    const auto frost = click(popup + Vec2 { 158, 146 });
    CHECK((frost.groundRock == GroundRock { GroundBodySet::Boulders, groundRockColors[3].color }));
    const auto mixed = click(popup + Vec2 { 200, 186 });
    CHECK(mixed.editRockTint && !mixed.groundRock);
    const auto everywhere = click(popup + Vec2 { 137, 228 });
    CHECK(everywhere.applyRockEverywhere && everywhere.tile == state.brush);
    state.groundRock = {};
    CHECK(view.closeVariationMenu());
    CHECK(!view.closeVariationMenu());

    state.brush = TileType::WardrobeWitch;
    state.randomTileVariation = false;
    search("Objects wardrobe");
    CHECK(click(dot).tile == TileType::WardrobeWitch);
    CHECK(view.variationMenuOpen());
    CHECK(click(popup + Vec2 { 37, 81 }).tile == TileType::WardrobeLorekeeper);
    CHECK(view.closeVariationMenu());

    state.brush = TileType::BeamEmitterBlueWest;
    search("beam orange");
    CHECK(click(dot).tile == TileType::BeamEmitterBlueWest);
    const auto orange = click(popup + Vec2 { 84, 80 });
    CHECK(orange.tile == TileType::BeamEmitterOrangeWest);
    if (orange.tile) state.brush = *orange.tile;
    // Beam menus contain colors only; directions remain the Rotate action.
    const auto belowColors = click(popup + Vec2 { 37, 149 });
    CHECK(!belowColors.tile && !view.variationMenuOpen());
    CHECK(!view.closeVariationMenu());

    state.tileDecoration = TileDecorations::Brush { .style = TileDecorations::Style::Fence,
        .quarterTurns = 3 };
    search("wooden fence");
    (void)click(dot);
    CHECK(view.variationMenuOpen());
    const auto randomFence = click(popup + Vec2 { 228, 80 });
    CHECK(randomFence.tileDecoration && randomFence.tileDecoration->randomVariation);
    CHECK(randomFence.tileDecoration && randomFence.tileDecoration->quarterTurns == 3);
    CHECK(view.closeVariationMenu());
}

void testCompactVariationMenuScrolling(const FontAtlas& font)
{
    TEST("makerCompactVariationMenuFitsAllLayoutAndMeshChoices");
    constexpr Vec2 viewport { 640, 360 };
    const auto layout = MakerView::layout(viewport);
    UiContext ui(font);
    MakerView view;
    MakerViewState state { .tileDecoration = TileDecorations::Brush {} };
    const auto draw = [&](UiPointerInput pointer = {}, MakerViewInput input = {}) {
        ui.beginFrame(viewport, pointer);
        const auto action = view.draw(ui, layout, state, input);
        ui.endFrame();
        return action;
    };
    (void)draw();
    CHECK(view.focusTileSearch());
    view.activeTextEdit()->setText("grass decorations");
    (void)draw();
    view.blurTileSearch();
    const Vec2 dot = layout.palette.position + Vec2 { layout.palette.size.x - 31, 135 };
    (void)draw({ .position = dot, .pressedAt = dot, .releasedAt = dot });
    CHECK(view.variationMenuOpen());
    // Four layouts and five mesh choices all fit without repeated rotations.
    for (int index = 0; index < 8; ++index)
        (void)draw({}, { .navigation = { .next = true } });
    const auto random = draw({}, { .navigation = { .activate = true } });
    CHECK(random.tileDecoration && random.tileDecoration->randomVariation);
    CHECK(std::ranges::all_of(ui.drawData().commands, [&](const UiDrawCommand& command) {
        if (!command.clip) return true;
        return command.clip->position.y >= 0 && command.clip->position.y + command.clip->size.y <= viewport.y;
    }));
    CHECK(view.closeVariationMenu());
}

void testBeamColorMenuFitsEverySwatch(const FontAtlas& font)
{
    TEST("makerBeamColorMenuShowsAndSelectsAllColorsAtEveryScale");
    struct Display {
        Vec2 viewport;
        float scale;
    };
    constexpr std::array displays {
        Display { { 1280, 900 }, 1.0f },
        Display { { 640, 360 }, 1.0f },
        Display { { 560, 720 }, 2.0f },
    };
    for (const auto& [viewport, scale] : displays) {
        const auto layout = MakerView::layout(viewport, scale);
        UiContext ui(font);
        MakerView view;
        MakerViewState state { .brush = TileType::BeamEmitterBlueWest };
        const auto draw = [&](UiPointerInput pointer = {}, MakerViewInput input = {}) {
            ui.beginFrame(viewport, pointer);
            const auto action = view.draw(ui, layout, state, input);
            ui.endFrame();
            return action;
        };
        const auto click = [&](Vec2 point) {
            return draw({ .position = point, .pressedAt = point, .releasedAt = point });
        };
        (void)draw();
        CHECK(view.focusTileSearch());
        view.activeTextEdit()->setText("beam orange");
        (void)draw();
        view.blurTileSearch();
        const auto openMenu = [&]() {
            (void)draw();
            std::optional<Vec2> dot;
            for (const auto& command : ui.drawData().commands) {
                const Vec2 center = command.rect.position + command.rect.size * 0.5f;
                if (command.kind == UiDrawKind::Solid && command.clip &&
                    command.color == tileColor(state.brush) &&
                    command.rect.size == Vec2 { 14, 14 } * scale &&
                    ui.contains(*command.clip, center))
                    dot = center;
            }
            CHECK(dot.has_value());
            if (!dot) return false;
            (void)click(*dot);
            CHECK(view.variationMenuOpen());
            // Opening is applied at the end of the palette frame. Read the
            // popup's draw commands on its first visible frame.
            (void)draw();
            return view.variationMenuOpen();
        };
        if (!openMenu()) continue;

        for (const auto color : makerPaletteVariants::beamColors) {
            const auto tile = beamEmitterTile(color, 3);
            std::optional<UiDrawCommand> swatch;
            for (const auto& command : ui.drawData().commands) {
                if (command.kind == UiDrawKind::Solid && command.clip &&
                    command.color == tileColor(tile) &&
                    command.rect.size.x == command.rect.size.y &&
                    command.rect.size.x > 16.0f * scale && command.cornerRadius == 0.0f)
                    swatch = command;
            }
            CHECK(swatch.has_value());
            if (!swatch) continue;
            const auto fits = [](UiRect inner, UiRect outer) {
                constexpr float tolerance = 0.01f;
                return inner.position.x + tolerance >= outer.position.x &&
                    inner.position.y + tolerance >= outer.position.y &&
                    inner.position.x + inner.size.x <=
                        outer.position.x + outer.size.x + tolerance &&
                    inner.position.y + inner.size.y <=
                        outer.position.y + outer.size.y + tolerance;
            };
            CHECK(fits(swatch->rect, *swatch->clip));
            CHECK(fits(swatch->rect, { {}, viewport }));
            Vec2 point = swatch->rect.position + swatch->rect.size * 0.5f;
            // The last color must be clickable near its right edge, too.
            if (color == BeamColor::Red)
                point.x = swatch->rect.position.x + swatch->rect.size.x - 1.0f;
            const auto selected = click(point);
            CHECK(selected.tile == tile);
            if (selected.tile) state.brush = *selected.tile;
            CHECK(view.variationMenuOpen());
        }

        CHECK(view.closeVariationMenu());
        if (!openMenu()) continue;
        for (std::size_t index = 1;
             index < makerPaletteVariants::beamColors.size();
             ++index)
            (void)draw({}, { .navigation = { .next = true } });
        const auto keyboardRed = draw({}, { .navigation = { .activate = true } });
        CHECK(keyboardRed.tile == TileType::BeamEmitterRedWest);
    }
}

void testRotationOnlyTileHasNoSubmenu(const FontAtlas& font)
{
    TEST("makerRotationOnlyTilesDoNotOpenVariationMenus");
    constexpr Vec2 viewport { 1280, 900 };
    const auto layout = MakerView::layout(viewport);
    UiContext ui(font);
    MakerView view;
    MakerViewState state { .brush = TileType::ConveyorRight };
    const auto textureFor = [](TileType tile) {
        return RenderTexture { static_cast<uint32_t>(tile) + 1 };
    };
    const auto draw = [&](UiPointerInput pointer = {}) {
        ui.beginFrame(viewport, pointer);
        const auto action = view.draw(ui, layout, state,
            { .tileThumbnail = textureFor });
        ui.endFrame();
        return action;
    };
    (void)draw();
    CHECK(view.focusTileSearch());
    view.activeTextEdit()->setText("conveyor");
    (void)draw();
    view.blurTileSearch();
    const auto picture = std::ranges::find_if(ui.drawData().commands,
        [&](const UiDrawCommand& command) {
            return command.kind == UiDrawKind::TextureImage &&
                command.texture == textureFor(TileType::ConveyorRight) &&
                command.rect.size == Vec2 { 28, 28 } && command.clip &&
                ui.contains(*command.clip, command.rect.position + command.rect.size * 0.5f);
        });
    CHECK(picture != ui.drawData().commands.end());
    if (picture == ui.drawData().commands.end()) return;
    const Vec2 formerDot { layout.palette.position.x + layout.palette.size.x - 31,
        picture->rect.position.y + 17 };
    const auto selected = draw({ .position = formerDot, .pressedAt = formerDot,
        .releasedAt = formerDot });
    CHECK(selected.tile == TileType::ConveyorRight);
    CHECK(!view.variationMenuOpen());
}

void testPaletteVariantCatalog()
{
    TEST("makerPaletteFamiliesRetainExactTileVariants");
    using namespace makerPaletteVariants;
    for (const auto& group : editorTilePalette::groups) {
        const auto family = tileFamily(group.tiles[0]);
        for (const auto tile : group.variants()) {
            CHECK(tileFamily(tile) == family);
            const auto variants = tileVariants(family);
            CHECK(std::ranges::find(variants, tile) != variants.end());
            CHECK(hasTileVariants(tile) ==
                (tileTypeIsBeamEmitter(tile) || !group.rotationOnly));
        }
    }
    CHECK(supportsRandomTileVariation(TileType::Ground));
    CHECK(supportsRandomTileVariation(TileType::WallStone03));
    CHECK(supportsRandomTileVariation(TileType::CliffWall02));
    CHECK(!supportsRandomTileVariation(TileType::RotatorClockwise));
    CHECK(!supportsRandomTileVariation(TileType::WardrobeKnight));
    CHECK(!supportsRandomTileVariation(TileType::BeamEmitterGreenNorth));
    CHECK(tileFamily(TileType::WardrobeKnight) == TileType::WardrobeRogue);
    for (const auto tile : { TileType::FenceNorth, TileType::FenceEast,
             TileType::FenceSouth, TileType::FenceWest }) {
        CHECK(tileFamily(tile) == TileType::FenceNorth);
        CHECK(!hasTileVariants(tile));
        CHECK(makerTileGuide::name(tile) == "Fence");
        CHECK(makerTileGuide::brushName(tile) == tileTypeName(tile));
        CHECK(makerTileGuide::matches(tile, "Terrain", "fence mirror reflections"));
    }
    CHECK(tileVariants(TileType::WardrobeRogue).size() == characterRoster.size());
    const auto beams = tileVariants(TileType::BeamEmitterGreenNorth);
    CHECK(beams.size() == 24);
    for (const auto color : beamColors) {
        for (uint32_t turns = 0; turns < 4; ++turns)
            CHECK(std::ranges::count(beams, beamEmitterTile(color, turns)) == 1);
    }
    for (const auto swatch : beamSwatches(TileType::BeamEmitterPinkEast))
        CHECK(tileTypeQuarterTurns(swatch) == 1);
    // Those in crystal have the same choices, among themselves.
    CHECK(tileFamily(TileType::CrystalBeamEmitterRedWest) == TileType::CrystalBeamEmitterGreenNorth);
    CHECK(tileVariants(TileType::CrystalBeamEmitterGreenNorth).size() == 24);
    for (const auto tile : { TileType::CrystalBeamEmitterPinkEast, TileType::CrystalBeamEmitterPinkUp, TileType::BeamEmitterPinkDown })
        for (const auto swatch : beamSwatches(tile)) {
            CHECK(tileTypeIsCrystalBeamEmitter(swatch) == tileTypeIsCrystalBeamEmitter(tile));
            CHECK(beamEmitterVertical(swatch) == beamEmitterVertical(tile));
        }
}

void testPaletteGroupCollapse(const FontAtlas& font)
{
    TEST("makerPaletteGroupsSlideAndReverseWithoutFocusingClosingRows");
    constexpr Vec2 viewport { 1280.0f, 900.0f };
    const MakerLayout layout = MakerView::layout(viewport);
    UiContext ui(font);
    MakerView view;
    const auto textureFor = [](TileType tile) { return RenderTexture { static_cast<uint32_t>(tile) + 1 }; };
    const auto draw = [&](UiPointerInput pointer = {}, UiNavigation navigation = {}, float dt = 0.0f) {
        ui.beginFrame(viewport, pointer, dt);
        const auto action = view.draw(ui, layout, {}, { .navigation = navigation, .tileThumbnail = textureFor });
        ui.endFrame();
        return action;
    };
    const auto row = [&](TileType tile) -> std::optional<Vec2> {
        const auto command = std::ranges::find_if(ui.drawData().commands, [&](const UiDrawCommand& candidate) {
            const Vec2 center = candidate.rect.position + candidate.rect.size * 0.5f;
            return candidate.kind == UiDrawKind::TextureImage && candidate.texture == textureFor(tile) &&
                candidate.rect.size == Vec2 { 28.0f, 28.0f } && candidate.clip && ui.contains(*candidate.clip, center);
        });
        return command != ui.drawData().commands.end()
            ? std::optional { command->rect.position + command->rect.size * 0.5f } : std::nullopt;
    };
    const auto click = [](Vec2 position) {
        return UiPointerInput { .position = position, .pressedAt = position, .releasedAt = position };
    };
    const auto noAction = [](const MakerViewAction& action) {
        return !action.tile && action.command == MakerCommand::None;
    };
    const auto search = [&](std::string_view query) {
        CHECK(view.focusTileSearch());
        auto* edit = view.activeTextEdit();
        CHECK(edit != nullptr);
        if (edit) edit->setText(query);
        (void)draw();
    };

    (void)draw();
    CHECK(row(TileType::Wall) && row(TileType::CliffWall));
    const UiRect basicsHeader { layout.palette.position + Vec2 { 10, 88 },
        { layout.palette.size.x - 28.0f, 28.0f } };
    // Click near the right edge to exercise the full-width header hit area.
    const Vec2 basics = basicsHeader.position + Vec2 { basicsHeader.size.x - 5.0f, 14.0f };
    constexpr Vec2 collapsedStep { 0, 28.0f + 2.0f };
    const Vec2 terrainBelowClosedBasics = basics + collapsedStep;
    const auto firstTile = row(TileType::Ground);
    CHECK(firstTile.has_value());
    if (!firstTile) return;

    constexpr float dt = 1.0f / 60.0f;
    const auto terrainY = [&] { return row(TileType::Ladder).value_or(Vec2 {}).y; };
    const float expanded = terrainY();
    const float collapsed = firstTile->y + collapsedStep.y;
    for (bool opening : { false, true }) {
        CHECK(noAction(draw(click(basics), {}, dt)));
        float previous = opening ? collapsed : expanded;
        CHECK(terrainY() == previous);
        for (int frame = 0; frame < 15; ++frame) {
            CHECK(noAction(draw({}, {}, dt)));
            const float y = terrainY();
            CHECK(opening ? (previous <= y && y <= expanded) : (previous >= y && y >= collapsed));
            if (frame == 3) CHECK(collapsed < y && y < expanded);
            previous = y;
        }
        CHECK(previous == (opening ? expanded : collapsed));
        CHECK(opening ? row(TileType::Ground) == firstTile : !row(TileType::Ground));
        // Both idle states keep a full-width paper face without a rule across the label.
        CHECK(std::ranges::any_of(ui.drawData().commands, [&](const UiDrawCommand& cmd) {
            return cmd.kind == UiDrawKind::LatticeSurface && cmd.paper != UiPaper::Flat &&
                cmd.rect == basicsHeader;
        }));
        CHECK(std::ranges::none_of(ui.drawData().commands, [&](const UiDrawCommand& cmd) {
            return cmd.kind == UiDrawKind::Line && intersects(cmd.rect, basicsHeader) &&
                cmd.rect.size.x > basicsHeader.size.x * 0.25f;
        }));
    }

    // Ground is still visible, but two steps from Basics must reach Terrain's first tile.
    CHECK(noAction(draw(click(basics), {}, dt)));
    CHECK(noAction(draw({}, { .next = true }, dt)));
    CHECK(noAction(draw({}, { .next = true }, dt)));
    CHECK(draw({}, { .activate = true }, dt).tile == TileType::Ladder);
    const auto sliding = row(TileType::Ground);
    CHECK(sliding && sliding->y < firstTile->y);
    CHECK(noAction(draw(click(basics), {}, dt)));
    const float turning = terrainY();
    CHECK(collapsed < turning && turning < expanded);
    CHECK(noAction(draw({}, {}, dt)));
    CHECK(turning < terrainY() && terrainY() < expanded);
    for (int i = 0; i < 15; ++i) (void)draw({}, {}, dt);
    CHECK(terrainY() == expanded && row(TileType::Ground) == firstTile);

    // As Ground emerges, its hidden top must not steal a click from Basics.
    CHECK(noAction(draw(click(basics), {}, dt)));
    (void)draw();
    CHECK(noAction(draw(click(basics), {}, dt)));
    const Vec2 headerEdge = *firstTile - Vec2 { 0, 18 };
    CHECK(noAction(draw(click(headerEdge), {}, dt)));
    (void)draw();
    CHECK(!row(TileType::Ground) && terrainY() == collapsed);
    CHECK(noAction(draw(click(basics), {}, dt)));
    CHECK(draw(click(*firstTile), {}, 0.08f).tile == TileType::Ground);
    (void)draw();

    TEST("makerPaletteGroupCollapseSeparatesNormalAndSearchState");
    const Vec2 board = layout.board.position + layout.board.size * 0.5f;
    CHECK(noAction(draw({ .position = basics, .down = true, .pressedAt = basics })));
    CHECK(noAction(draw({ .position = board, .releasedAt = board })));
    CHECK(row(TileType::Wall).has_value());

    CHECK(noAction(draw(click(basics))));
    (void)draw();
    CHECK(!row(TileType::Ground) && !row(TileType::Wall) && row(TileType::Ladder));
    CHECK(row(TileType::Ladder) == *firstTile + collapsedStep);
    // The next keyboard stop after a collapsed header is the next section.
    CHECK(noAction(draw({}, { .next = true })));
    CHECK(noAction(draw({}, { .activate = true })));
    (void)draw();
    CHECK(!row(TileType::Wall) && !row(TileType::Ladder) && row(TileType::Rogue));
    CHECK(row(TileType::Rogue) == *firstTile + collapsedStep * 2.0f);
    CHECK(noAction(draw({}, { .activate = true })));
    (void)draw();
    CHECK(!row(TileType::Wall) && row(TileType::Ladder));

    CHECK(noAction(draw(click(terrainBelowClosedBasics))));
    (void)draw();
    CHECK(!row(TileType::Wall) && !row(TileType::Ladder));

    // "wa" matches Wall and Cliff Wall in Basics and Water in Terrain.
    search("wa");
    CHECK(row(TileType::Wall) && row(TileType::CliffWall) && row(TileType::Water));
    CHECK(noAction(draw(click(basics))));
    (void)draw();
    CHECK(!row(TileType::Wall) && !row(TileType::CliffWall) && row(TileType::Water));
    search("barrier wall");
    CHECK(row(TileType::Wall) && !row(TileType::CliffWall));
    search("   ");
    CHECK(!row(TileType::Wall) && !row(TileType::Ladder) && row(TileType::Rogue));
    search("wall");
    CHECK(row(TileType::Wall) && row(TileType::CliffWall));
    search("");
    CHECK(!row(TileType::Wall) && !row(TileType::Ladder));

    CHECK(draw(click({ viewport.x - 206.0f, 31.0f })).command == MakerCommand::TestPlay);
    ui.beginFrame(viewport, click({ viewport.x - 100.0f, 31.0f }));
    CHECK(view.drawPlaytest(ui, MakerView::playtestLayout(viewport), {}).command == MakerCommand::ReturnToMaker);
    ui.endFrame();
    (void)draw();
    CHECK(!row(TileType::Wall) && !row(TileType::CliffWall));
}

void testPaletteSelectsDistinctObjectsAndRotators(const FontAtlas& font)
{
    TEST("makerPaletteSelectsDistinctObjectsAndRotators");
    constexpr Vec2 viewport { 640.0f, 600.0f };
    const MakerLayout layout = MakerView::layout(viewport);
    UiContext ui(font);
    MakerView view;
    const auto draw = [&](UiPointerInput pointer = {}) {
        ui.beginFrame(viewport, pointer);
        const auto action = view.draw(ui, layout, {});
        ui.endFrame();
        return action;
    };
    (void)draw();
    const auto searchAndSelect = [&](std::string_view query, std::span<const TileType> expected) {
        CHECK(view.focusTileSearch());
        auto* edit = view.activeTextEdit();
        CHECK(edit != nullptr);
        if (!edit) return;
        edit->setText(query);
        (void)draw();
        const auto rows = visibleTileSwatches(ui, layout);
        CHECK(rows.size() == expected.size());
        if (rows.size() != expected.size()) return;
        for (std::size_t i = 0; i < rows.size(); ++i) {
            if (i > 0) CHECK(rows[i].y - rows[i - 1].y == 32.0f * layout.scale);
            const Vec2 point = rows[i];
            CHECK(draw({ .position = point, .pressedAt = point, .releasedAt = point }).tile == expected[i]);
        }
    };
    const std::array crystals { TileType::Crystal, TileType::SkippingCrystal, TileType::Tree,
        TileType::CrystalMagicMirrorNorthWest };
    const std::array gems { TileType::Gem };
    const std::array receivers { TileType::GemReceiver };
    const std::array rotators { TileType::RotatorClockwise, TileType::RotatorCounterClockwise };
    searchAndSelect("objects crystal", crystals);
    searchAndSelect("objects gemstone", gems);
    searchAndSelect("mechanisms gem socket", receivers);
    searchAndSelect("mechanisms rotator", std::span(rotators).first(1));
    searchAndSelect("counter-clockwise", std::span(rotators).last(1));
}

void testPaletteThumbnailsAndBoardGuide(const FontAtlas& font)
{
    TEST("makerPaletteDrawsNativeThumbnailsAndInspectsBoardTile");
    constexpr Vec2 viewport { 640.0f, 480.0f };
    const MakerLayout layout = MakerView::layout(viewport);
    UiContext ui(font);
    MakerView view;
    const auto textureFor = [](TileType tile) {
        return RenderTexture { static_cast<uint32_t>(tile) + 1 };
    };
    std::vector<TileType> requested;
    MakerViewInput input;
    input.tileThumbnail = [&](TileType tile) {
        requested.push_back(tile);
        return tile == TileType::Wall ? noTexture : textureFor(tile);
    };
    const auto draw = [&](Vec2 position, const MakerViewState& state = {}, bool click = false) {
        requested.clear();
        ui.beginFrame(viewport, position, false, click);
        const auto action = view.draw(ui, layout, state, input);
        CHECK(!action.tile && action.command == MakerCommand::None);
        ui.endFrame();
    };
    const auto thumbnail = [&](TileType tile, float size) {
        return std::ranges::find_if(ui.drawData().commands, [&](const auto& command) {
            return command.kind == UiDrawKind::TextureImage && command.texture == textureFor(tile) &&
                command.rect.size == Vec2 { size, size };
        });
    };

    draw({});
    CHECK(requested.size() < 10);
    CHECK(std::ranges::find(requested, TileType::Minecart) == requested.end());
    CHECK(thumbnail(TileType::Ground, 30.0f) == ui.drawData().commands.end());
    const auto listHeight = [&] {
        const auto first = thumbnail(TileType::Ground, 28.0f);
        return first != ui.drawData().commands.end() && first->clip ? first->clip->size.y : 0.0f;
    };
    const float expandedHeight = listHeight();
    CHECK(expandedHeight > 0.0f);
    const Vec2 toggle = layout.palette.position + Vec2 { 61, 23 };
    draw(toggle);
    CHECK(listHeight() == expandedHeight);
    draw(toggle, {}, true);
    draw({});
    CHECK(!requested.empty() && requested.back() == TileType::Ground);
    const float reducedHeight = listHeight();
    CHECK(reducedHeight > 0.0f && reducedHeight < expandedHeight);
    const auto swatches = visibleTileSwatches(ui, layout);
    CHECK(swatches.size() == 1);
    if (swatches.empty()) return;
    const auto ground = thumbnail(TileType::Ground, 28.0f);
    CHECK(ground != ui.drawData().commands.end());
    if (ground == ui.drawData().commands.end()) return;
    CHECK(ground->clip && intersects(*ground->clip, layout.palette));

    const auto wallSwatch = swatches.front();
    draw(wallSwatch);
    CHECK(!requested.empty() && requested.back() == TileType::Wall);

    const Vec2 board = layout.board.position + layout.board.size * 0.5f;
    const MakerViewState blockedPlacement {
        .brush = TileType::Water,
        .hovered = GridPosition3 { 1, 2, 0 },
        .placementHint = "Lily pads must be placed in an empty cell directly above water.",
        .placementBlocked = true,
        .boardTile = TileType::PortalEast,
    };
    draw(board, blockedPlacement);
    CHECK(!requested.empty() && requested.back() == TileType::PortalEast);
    const auto inspector = thumbnail(TileType::PortalEast, 30.0f);
    CHECK(inspector != ui.drawData().commands.end());
    if (inspector != ui.drawData().commands.end()) {
        CHECK(inspector->clip && intersects(*inspector->clip, layout.palette));
        CHECK(std::ranges::any_of(ui.drawData().commands, [&](const auto& command) {
            return command.kind == UiDrawKind::FontGlyph && command.clip &&
                intersects(*command.clip, layout.palette) &&
                command.rect.position.y > inspector->rect.position.y + inspector->rect.size.y;
        }));
    }
    const auto warningText = [&](const UiDrawCommand& command) {
        return command.kind == UiDrawKind::FontGlyph && command.clip &&
            intersects(*command.clip, layout.board) && command.color == uiTheme::danger;
    };
    const auto warning = std::ranges::find_if(ui.drawData().commands, warningText);
    CHECK(warning != ui.drawData().commands.end());
    if (warning == ui.drawData().commands.end()) return;
    const float firstLineY = warning->rect.position.y;
    CHECK(firstLineY > board.y);
    CHECK(std::ranges::any_of(ui.drawData().commands, [&](const auto& command) {
        return warningText(command) && command.rect.position.y > firstLineY + 15.0f;
    }));
    draw({ board.x, firstLineY + 5.0f }, blockedPlacement);
    const auto movedWarning = std::ranges::find_if(ui.drawData().commands, warningText);
    CHECK(movedWarning != ui.drawData().commands.end());
    if (movedWarning != ui.drawData().commands.end()) {
        CHECK(movedWarning->rect.position.y < board.y);
    }
    draw(toggle, {}, true);
    draw(board, blockedPlacement);
    CHECK(listHeight() == expandedHeight);
    CHECK(thumbnail(TileType::PortalEast, 30.0f) == ui.drawData().commands.end());
    CHECK(std::ranges::any_of(ui.drawData().commands, warningText));

    TEST("makerTileGuideSlidesClippedTextAndReversesInPlace");
    const auto tick = [&](bool click = false) {
        const auto pointer = click
            ? UiPointerInput { .position = toggle, .pressedAt = toggle, .releasedAt = toggle }
            : UiPointerInput {};
        ui.beginFrame(viewport, pointer, 1.0f / 60.0f);
        (void)view.draw(ui, layout, {}, input);
        ui.endFrame();
        return listHeight();
    };
    const auto descriptionGlyph = [&] {
        const auto icon = thumbnail(TileType::Ground, 30.0f);
        const auto end = ui.drawData().commands.end();
        if (icon != end) {
            const auto glyph = std::find_if(icon, end, [&](const UiDrawCommand& cmd) {
                return cmd.kind == UiDrawKind::FontGlyph && cmd.clip &&
                    cmd.clip->position.y > icon->rect.position.y + icon->rect.size.y;
            });
            if (glyph != end) return *glyph;
        }
        return UiDrawCommand {};
    };
    for (bool opening : { true, false }) {
        float previous = tick(true);
        CHECK(previous == (opening ? expandedHeight : reducedHeight));
        UiDrawCommand sliding {};
        for (int frame = 1; frame <= 14; ++frame) {
            const float height = tick();
            CHECK(opening ? height <= previous : height >= previous);
            if (frame == 1) CHECK(reducedHeight < height && height < expandedHeight);
            if (opening && frame == 7) sliding = descriptionGlyph();
            previous = height;
        }
        CHECK(previous == (opening ? reducedHeight : expandedHeight));
        if (!opening) continue;
        const auto settled = descriptionGlyph();
        CHECK(sliding.clip && settled.clip && sliding.clip->size.y < settled.clip->size.y);
        CHECK(sliding.rect.position.y > settled.rect.position.y);
        CHECK(sliding.fontSize == settled.fontSize && sliding.rect.size == settled.rect.size);
    }
    (void)tick(true);
    for (int i = 0; i < 4; ++i) (void)tick();
    const float turning = tick(true);
    const float reversing = tick();
    CHECK(reducedHeight < turning && turning < reversing && reversing < expandedHeight);
    draw({});
    CHECK(listHeight() == expandedHeight);

    TEST("makerGuideKeepsScrolledTilesInPlaceAndCoversTheirHitTargets");
    input.wheelPosition = layout.palette.position + Vec2 { 40, 110 };
    input.wheelY = -8.0f;
    draw({});
    input.wheelY = 0;
    const auto endPosition = [&] {
        const auto end = thumbnail(TileType::End, 28.0f);
        return end == ui.drawData().commands.end() ? Vec2 {} : end->rect.position;
    };
    const auto scrolled = endPosition();
    CHECK(scrolled.y > 0);
    (void)tick(true);
    for (int i = 0; i < 12; ++i) {
        (void)tick();
        CHECK(endPosition() == scrolled);
    }
    draw(scrolled + Vec2 { 10, 74 }, {}, true);
    (void)tick(true);
    for (int i = 0; i < 12; ++i) {
        (void)tick();
        CHECK(endPosition() == scrolled);
    }
}

void testCompactTileGuideSlide(const FontAtlas& font)
{
    TEST("makerCompactGuideCoversSearchAndAreaButtonsAsItSlides");
    const Vec2 viewport { 640, 360 };
    const auto layout = MakerView::layout(viewport);
    UiContext ui(font);
    MakerView view;
    const MakerViewState state { .area = { .mode = MakerAreaViewState::Mode::Rectangle } };
    const auto toggle = layout.palette.position + Vec2 { 61, 23 };
    const auto floodFill = layout.palette.position + Vec2 { 50, 112 };
    const auto tick = [&](Vec2 point, float dt) {
        ui.beginFrame(viewport, { .position = point, .pressedAt = point, .releasedAt = point }, dt);
        const auto result = view.draw(ui, layout, state);
        ui.endFrame();
        CHECK(!result.tile);
        return result.command;
    };
    CHECK(tick(floodFill, 0) == MakerCommand::FloodFill);
    CHECK(tick(toggle, 0.016f) == MakerCommand::None);
    // Halfway up, only the top of the Flood Fill button is still visible.
    CHECK(tick(floodFill, 0.085f) == MakerCommand::None);
    CHECK(view.focusTileSearch());
    CHECK(tick(floodFill, 0.09f) == MakerCommand::None);
    CHECK(!view.focusTileSearch());
    CHECK(tick(toggle, 0.016f) == MakerCommand::None);
    CHECK(tick(floodFill, 0.085f) == MakerCommand::None);
    CHECK(tick(floodFill, 0.09f) == MakerCommand::FloodFill);
    CHECK(view.focusTileSearch());
    (void)tick(toggle, 0.016f);
    (void)tick(floodFill, 0.1f);
    view.hideTileGuide();
    CHECK(tick(floodFill, 0.016f) == MakerCommand::FloodFill);
}

void testPaletteKeyboardRevealsRows(const FontAtlas& font)
{
    TEST("makerPaletteKeyboardRevealsOffscreenTiles");
    constexpr Vec2 viewport { 640.0f, 480.0f };
    const MakerLayout layout = MakerView::layout(viewport);
    UiContext ui(font);
    MakerView view;
    std::optional<TileType> inspected;
    MakerViewInput input;
    // Enable inspection before checking that keyboard focus updates the guide.
    ui.beginFrame(viewport, layout.palette.position + Vec2 { 61, 23 }, false, true);
    (void)view.draw(ui, layout, {}, input);
    ui.endFrame();
    input.navigation.next = true;
    input.tileThumbnail = [&](TileType tile) {
        inspected = tile;
        return noTexture;
    };
    std::vector<TileType> visited;
    // A complete palette traversal also steps through headings and toolbar controls.
    for (std::size_t frame = 0; frame < 2 * tileTypeCount; ++frame) {
        ui.beginFrame(viewport, UiPointerInput {});
        (void)view.draw(ui, layout, {}, input);
        ui.endFrame();
        if (inspected && std::ranges::find(visited, *inspected) == visited.end()) {
            visited.push_back(*inspected);
        }
    }
    CHECK(std::ranges::find(visited, TileType::LilyPad) != visited.end());
    CHECK(std::ranges::find(visited, TileType::MinecartGate) != visited.end());
}

void testPaletteSearchPressOwnsGesture(const FontAtlas& font)
{
    TEST("makerPaletteSearchPressOwnsGesture");
    constexpr Vec2 viewport { 640.0f, 480.0f };
    const MakerLayout layout = MakerView::layout(viewport);
    UiContext ui(font);
    MakerView view;
    const auto draw = [&](UiPointerInput pointer = {}) {
        ui.beginFrame(viewport, pointer);
        const auto action = view.draw(ui, layout, {});
        CHECK(!action.tile && action.command == MakerCommand::None);
        CHECK(!ui.dragPosition("maker.board", layout.board));
        ui.endFrame();
    };

    (void)draw();
    CHECK(view.focusTileSearch());
    (void)draw();
    const auto caret = view.textCaret();
    CHECK(caret.size.y > 0.0f);
    const Vec2 press = caret.position + Vec2 { 3.0f, 3.0f };
    view.blurTileSearch();
    CHECK(!view.tileSearchFocused() && !view.activeTextEdit());
    CHECK(view.handleTileSearchPress(ui, press, false));
    auto* edit = view.activeTextEdit();
    CHECK(edit != nullptr);
    if (!edit) return;

    CHECK(edit->insert("Pa"));
    const auto typedCaret = edit->caret();
    draw({ .position = press, .down = true, .pressedAt = press });
    CHECK(edit->caret() == typedCaret);
    const Vec2 board = layout.board.position + layout.board.size * 0.5f;
    draw({ .position = board, .releasedAt = board });
    CHECK(view.tileSearchFocused());
    CHECK(view.handleTileSearchPress(ui, board, false));
    CHECK(!view.tileSearchFocused() && !view.activeTextEdit());
    CHECK(edit->text() == "Pa");
}

void testDraftSaveDialog(const FontAtlas& font)
{
    TEST("makerSaveDialogUsesNativeTextAndOwnsInput");
    using Command = MakerDraftDialogAction::Command;
    constexpr Vec2 viewport { 640.0f, 480.0f };
    constexpr Vec2 toolbarSave { 260.0f, 31.0f };
    constexpr Vec2 toolbarLoad { 334.0f, 31.0f };
    constexpr Vec2 dialogSave { 500.0f, 318.0f };
    const MakerLayout layout = MakerView::layout(viewport);
    UiContext ui(font);
    MakerView view;
    const auto click = [](Vec2 at) {
        return UiPointerInput { .position = at, .pressedAt = at, .releasedAt = at };
    };
    const auto editor = [&](Vec2 at) {
        ui.beginFrame(viewport, click(at));
        const auto action = view.draw(ui, layout, {});
        ui.endFrame();
        return action.command;
    };
    const auto dialog = [&](UiPointerInput pointer = {}, MakerViewInput input = {}) {
        ui.beginFrame(viewport, pointer);
        const auto editorAction = view.draw(ui, layout, {}, { .interactive = false });
        CHECK(editorAction.command == MakerCommand::None && !editorAction.tile);
        const auto action = view.drawDraftDialog(ui, viewport, layout.scale, {}, input);
        ui.endFrame();
        return action;
    };
    CHECK(editor(toolbarSave) == MakerCommand::Save);
    CHECK(editor(toolbarLoad) == MakerCommand::Load);

    view.beginDraftDialog(MakerDraftDialogMode::Save);
    auto* edit = view.activeDraftNameEdit();
    CHECK(view.draftNameFocused() && edit);
    if (!edit) return;
    CHECK(dialog({}, { .navigation = { .activate = true } }).command == Command::None);
    CHECK(edit->insert("Oak"));
    const auto activated = dialog({}, { .navigation = { .activate = true } });
    CHECK(activated.command == Command::Submit && activated.name == "Oak");
    CHECK(dialog(click(toolbarLoad)).command == Command::None);
    CHECK(!view.draftNameFocused());

    view.beginDraftDialog(MakerDraftDialogMode::Save, "Oak");
    CHECK(edit->selectedText() == "Oak");
    CHECK(edit->insert("Oak and Ivy"));
    edit->setComposition("!", 1, 0);
    CHECK(view.submitDraftName().command == Command::None);
    edit->clearComposition();
    CHECK(view.submitDraftName().name == "Oak and Ivy");
    CHECK(dialog().command == Command::None);
    const auto caret = view.draftNameCaret();
    CHECK(caret.size.y > 0.0f);
    view.blurDraftName();
    CHECK(view.handleDraftNamePress(ui, caret.position + Vec2 { 0.0f, 1.0f }, false));
    CHECK(view.activeDraftNameEdit() == edit);
    const auto clicked = dialog(click(dialogSave));
    CHECK(clicked.command == Command::Submit && clicked.name == "Oak and Ivy");
}

void testDraftLoadDialog(const FontAtlas& font)
{
    TEST("makerLoadDialogScrollsAndConfirmsByName");
    using Command = MakerDraftDialogAction::Command;
    constexpr Vec2 viewport { 640.0f, 480.0f };
    std::vector<std::string> drafts;
    for (int i = 0; i < 18; ++i) drafts.push_back("Draft " + std::to_string(i + 1));
    UiContext ui(font);
    MakerView view;
    const auto draw = [&](const MakerDraftDialogState& state, UiPointerInput pointer = {},
                          MakerViewInput input = {}) {
        ui.beginFrame(viewport, pointer);
        const auto action = view.drawDraftDialog(ui, viewport, 1.0f, state, input);
        ui.endFrame();
        return action;
    };
    view.beginDraftDialog(MakerDraftDialogMode::Load);
    CHECK(view.draftNameFocused());
    const MakerDraftDialogState list { .mode = MakerDraftDialogMode::Load, .names = drafts };
    CHECK(draw(list).command == Command::None);
    constexpr Vec2 secondRow { 110.0f, 191.0f };
    constexpr Vec2 loadButton { 500.0f, 419.0f };
    CHECK(draw(list, { .position = secondRow, .pressedAt = secondRow, .releasedAt = secondRow }).command ==
        Command::None);
    const auto load = draw(list, { .position = loadButton, .pressedAt = loadButton, .releasedAt = loadButton });
    CHECK(load.command == Command::Submit && load.name == drafts[1]);

    view.beginDraftDialog(MakerDraftDialogMode::Load);
    for (int i = 0; i < 13; ++i) {
        CHECK(draw(list, {}, { .navigation = { .next = true } }).command == Command::None);
    }
    const auto fromScroll = draw(list, {}, { .navigation = { .activate = true } });
    CHECK(fromScroll.command == Command::Submit && fromScroll.name == drafts[13]);

    view.beginDraftDialog(MakerDraftDialogMode::Load);
    CHECK(view.activeDraftNameEdit() != nullptr);
    if (auto* search = view.activeDraftNameEdit()) {
        search->setText("17 draFT");
        const auto filtered = draw(list, {}, { .navigation = { .activate = true } });
        CHECK(filtered.command == Command::Submit && filtered.name == drafts[16]);
        search->setText("no matching draft");
        CHECK(draw(list, {}, { .navigation = { .activate = true } }).command == Command::None);
        CHECK(draw(list, { .position = loadButton, .pressedAt = loadButton, .releasedAt = loadButton }).command ==
            Command::None);
    }
    constexpr Vec2 searchField { 180.0f, 106.0f };
    CHECK(draw(list, { .position = searchField, .pressedAt = searchField, .releasedAt = searchField }).command ==
        Command::None);
    CHECK(view.draftNameFocused());

    for (const auto mode : { MakerDraftDialogMode::Overwrite, MakerDraftDialogMode::Discard }) {
        view.beginDraftDialog(mode);
        const MakerDraftDialogState confirmation { .mode = mode, .pendingName = drafts[13] };
        CHECK(draw(confirmation, {}, { .navigation = { .activate = true } }).command == Command::Cancel);
        CHECK(draw(confirmation, {}, { .navigation = { .next = true } }).command == Command::None);
        const auto confirm = draw(confirmation, {}, { .navigation = { .activate = true } });
        CHECK(confirm.command == Command::Submit && confirm.name == drafts[13]);
    }
}

void testDraftRowActionsAndRecoveryDialogs(const FontAtlas& font)
{
    TEST("makerDraftRowActionsAndRecoveryDialogs");
    using Command = MakerDraftDialogAction::Command;
    using Mode = MakerDraftDialogMode;
    constexpr Vec2 viewport { 640.0f, 480.0f };
    UiContext ui(font);
    MakerView view;
    const auto draw = [&](const MakerDraftDialogState& state, UiPointerInput pointer = {},
                          UiNavigation navigation = {}, int rowActionStep = 0) {
        ui.beginFrame(viewport, pointer);
        const auto action = view.drawDraftDialog(ui, viewport, 1.0f, state,
            { .navigation = navigation, .pickerRowActionStep = rowActionStep });
        ui.endFrame();
        return action;
    };
    const auto click = [](Vec2 position) {
        return UiPointerInput { .position = position, .pressedAt = position, .releasedAt = position };
    };
    const std::array<std::string, 2> names { "First", "Second" };
    // The controls at the right of the second row act on it while the first is selected.
    constexpr Vec2 renameSecond { 434.0f, 196.0f };
    constexpr Vec2 deleteSecond { 504.0f, 196.0f };
    for (bool overworld : { false, true }) {
        const MakerDraftDialogState load { .mode = Mode::Load, .names = names, .overworld = overworld };
        view.beginDraftDialog(Mode::Load, names[0]);
        CHECK(draw(load).command == Command::None);
        const auto rename = draw(load, click(renameSecond));
        CHECK(rename.command == Command::Rename && rename.name == names[1]);
        view.beginDraftDialog(Mode::RenameDraft, rename.name);
        CHECK(view.draftNameFocused());
        CHECK(view.submitDraftName().name == names[1]);

        view.beginDraftDialog(Mode::Load, names[0]);
        CHECK(draw(load).command == Command::None);
        const auto remove = draw(load, click(deleteSecond));
        CHECK(remove.command == Command::Delete && remove.name == names[1]);
        view.beginDraftDialog(Mode::DeleteDraft);
        const MakerDraftDialogState confirm { .mode = Mode::DeleteDraft, .pendingName = remove.name, .overworld = overworld };
        CHECK(draw(confirm, {}, { .activate = true }).command == Command::Cancel);
        CHECK(draw(confirm, {}, { .next = true }).command == Command::None);
        const auto accepted = draw(confirm, {}, { .activate = true });
        CHECK(accepted.command == Command::Submit && accepted.name == names[1]);
    }

    const MakerDraftDialogState load { .mode = Mode::Load, .names = names };
    view.beginDraftDialog(Mode::Load, names[1]);
    CHECK(draw(load).command == Command::None);
    CHECK(draw(load, {}, {}, 1).command == Command::None);
    CHECK(draw(load, {}, {}, 1).command == Command::None);
    const auto keyboardDelete = draw(load, {}, { .activate = true });
    CHECK(keyboardDelete.command == Command::Delete && keyboardDelete.name == names[1]);

    view.beginDraftDialog(Mode::Load);
    auto* search = view.activeDraftNameEdit();
    CHECK(search != nullptr);
    if (search) {
        search->setText(names[1]);
        CHECK(draw(load).command == Command::None);
        const auto filteredDelete = draw(load, click({ deleteSecond.x, deleteSecond.y - 41.0f }));
        CHECK(filteredDelete.command == Command::Delete && filteredDelete.name == names[1]);
    }

    view.beginDraftDialog(Mode::RecoverAutosave);
    const MakerDraftDialogState recovery { .mode = Mode::RecoverAutosave, .pendingName = "Workshop" };
    CHECK(draw(recovery, {}, { .activate = true }).command == Command::Submit);
    const auto recoverDialog = UiDialogLayout::centered(viewport, 1.0f, { 510.0f, 286.0f }, 316.0f);
    const Vec2 discard { recoverDialog.content.position.x + 20.0f, recoverDialog.footerButton(132.0f).position.y + 10.0f };
    CHECK(draw(recovery, { .position = discard, .pressedAt = discard, .releasedAt = discard }).command == Command::Discard);
    view.beginDraftDialog(Mode::DiscardAutosave);
    const MakerDraftDialogState confirm { .mode = Mode::DiscardAutosave, .pendingName = "Workshop" };
    CHECK(draw(confirm, {}, { .activate = true }).command == Command::Cancel);
    view.beginDraftDialog(Mode::RecoverAutosave);
    CHECK(draw({ .mode = Mode::RecoverAutosave, .canRecoverAutosave = false }, {}, { .activate = true }).command != Command::Submit);
}

void testCampaignManagementOnSmallViewport(const FontAtlas& font)
{
    TEST("campaignManagementOnSmallViewport");
    using Command = MakerDraftDialogAction::Command;
    using Mode = MakerDraftDialogMode;
    constexpr Vec2 viewport { 360.0f, 240.0f };
    UiContext ui(font);
    MakerView view;
    const auto draw = [&](const MakerDraftDialogState& state, UiPointerInput pointer, UiNavigation navigation = {}) {
        ui.beginFrame(viewport, pointer);
        const auto action = view.drawDraftDialog(ui, viewport, 1.0f, state, { .navigation = navigation });
        ui.endFrame();
        return action.command;
    };
    const auto click = [](Vec2 p) { return UiPointerInput { .position = p, .pressedAt = p, .releasedAt = p }; };
    const auto manager = UiDialogLayout::centered(viewport, 1.0f, { 500, 589 }, 617);
    const Vec2 rename = manager.content.position + Vec2 { 120, 51 + 41 * 6 } * manager.scale;
    const Vec2 remove = manager.content.position + Vec2 { 120, 51 + 41 * 7 } * manager.scale;
    view.beginDraftDialog(Mode::Campaigns);
    CHECK(draw({ .mode = Mode::Campaigns }, click(rename)) == Command::None);
    CHECK(draw({ .mode = Mode::Campaigns }, click(remove)) == Command::None);
    for (bool bundled : { false, true }) {
        const std::string_view name = bundled ? "Official Campaign" : "Moon Garden";
        view.beginDraftDialog(Mode::Campaigns);
        CHECK(draw({ .mode = Mode::Campaigns, .campaignName = name, .bundledCampaign = bundled },
                   click(rename)) == Command::Rename);
        view.beginDraftDialog(Mode::RenameCampaign, name);
        auto* field = view.activeDraftNameEdit();
        CHECK(field && field->text() == name);
        if (!field) return;
        field->setText("");
        CHECK(view.submitDraftName().command == Command::None);
        view.beginDraftDialog(Mode::Campaigns);
        CHECK(draw({ .mode = Mode::Campaigns, .campaignName = name, .bundledCampaign = bundled },
                   click(remove)) == Command::Delete);
        const MakerDraftDialogState confirmation {
            .mode = Mode::ConfirmRemoveCampaign, .pendingName = name, .bundledCampaign = bundled
        };
        view.beginDraftDialog(Mode::ConfirmRemoveCampaign);
        CHECK(draw(confirmation, {}, { .activate = true }) == Command::Cancel);
        view.beginDraftDialog(Mode::ConfirmRemoveCampaign);
        const auto dialog = UiDialogLayout::centered(viewport, 1.0f, { 510, 286 }, 316);
        const auto button = dialog.footerButton(166);
        CHECK(draw(confirmation, click(button.position + button.size * 0.5f)) == Command::Submit);
    }
}

void testSelectorBrowsesSharedPuzzleTabs(const FontAtlas& font)
{
    TEST("selectorBrowsesSharedPuzzleTabs");
    using Command = MakerDraftDialogAction::Command;
    using Mode = MakerDraftDialogMode;
    constexpr Vec2 viewport { 360, 280 };
    UiContext ui(font);
    MakerView view;
    std::vector<MakerPuzzleRow> puzzles {
        { "one", "Garden" },
        { "shipped", "Gatehouse", true, true },
        { "two", "Frozen Lake", true, false },
    };
    auto mode = Mode::SelectorTarget;
    std::string_view attached;
    const auto draw = [&](UiNavigation nav = {}, UiPointerInput pointer = {}, int horizontal = 0) {
        ui.beginFrame(viewport, pointer);
        const auto action = view.drawDraftDialog(ui, viewport, 1.0f,
            { .mode = mode, .pendingName = attached, .campaignName = "Harbor", .puzzles = puzzles },
            { .navigation = nav, .pickerRowActionStep = horizontal });
        ui.endFrame();
        return action;
    };
    const auto click = [&](Vec2 point) {
        return draw({}, { .position = point, .pressedAt = point, .releasedAt = point });
    };
    const auto layout = UiDialogLayout::centered(viewport, 1.0f, {510, 530}, 560);
    const Vec2 firstTab = layout.content.position + Vec2 { 120, 14 } * layout.scale;
    const Vec2 secondTab = layout.content.position + Vec2 { 330, 14 } * layout.scale;
    const auto apply = layout.footerButton(126);
    const Vec2 applyCenter = apply.position + apply.size * 0.5f;

    view.beginDraftDialog(mode);
    (void)draw();
    auto result = click(applyCenter);
    CHECK(result.command == Command::Submit && result.puzzleId == "one");
    (void)click(secondTab);
    result = draw({ .activate = true });
    CHECK(result.command == Command::Submit && result.puzzleId == "shipped");
    CHECK(view.focusDraftSearch());
    view.activeDraftNameEdit()->setText("lake");
    result = draw({ .activate = true });
    CHECK(result.command == Command::Submit && result.puzzleId == "two");

    attached = "Garden";
    view.beginDraftDialog(mode, attached);
    (void)draw();
    (void)click(secondTab);
    result = draw({ .activate = true });
    CHECK(result.command == Command::Submit && result.puzzleId == "shipped");

    // A fresh library opens Default Puzzles when there are no other saved drafts.
    attached = {};
    puzzles.erase(puzzles.begin());
    view.beginDraftDialog(mode);
    result = draw({ .activate = true });
    CHECK(result.command == Command::Submit && result.puzzleId == "shipped");
    // Both tabs remain accessible from an empty tab using keyboard navigation.
    (void)click(firstTab);
    CHECK(click(applyCenter).command == Command::None);
    (void)draw({ .next = true, .activate = true });
    result = draw({ .activate = true });
    CHECK(result.command == Command::Submit && result.puzzleId == "shipped");

    attached = "Gatehouse";
    view.beginDraftDialog(mode, attached);
    (void)draw();
    (void)click(firstTab);
    result = draw({ .activate = true });
    CHECK(result.command == Command::Submit && result.name.empty() && result.puzzleId.empty());

    attached = {};
    mode = Mode::Load;
    view.beginDraftDialog(mode, "Gatehouse");
    result = draw({ .activate = true });
    CHECK(result.command == Command::Submit && result.puzzleId == "shipped");
    (void)draw({}, {}, 1); // Rename
    result = draw({ .activate = true }, {}, 1); // The shipped row has no Delete action.
    CHECK(result.command == Command::Rename && result.puzzleId == "shipped");
    (void)draw({ .next = true });
    result = draw({ .activate = true }, {}, 1);
    CHECK(result.command == Command::Delete && result.puzzleId == "two");
}

void testLoadShowsPuzzleNumbers(const FontAtlas& font)
{
    TEST("Load shows the number of a campaign puzzle below the start of its name");
    constexpr Vec2 viewport { 1280, 720 };
    UiContext ui(font);
    MakerView view;
    const std::array puzzles {
        MakerPuzzleRow { .id = "draft", .name = "Garden" },
        MakerPuzzleRow { .id = "campaign", .name = "Gatehouse", .number = PuzzleId { 60 } },
        MakerPuzzleRow { .id = "unnamed", .name = "Puzzle 7", .number = PuzzleId { 7 } },
    };
    view.beginDraftDialog(MakerDraftDialogMode::Load);
    ui.beginFrame(viewport, {});
    (void)view.drawDraftDialog(ui, viewport, 1.0f, { .mode = MakerDraftDialogMode::Load, .puzzles = puzzles });
    ui.endFrame();
    const auto unnumbered = uiTextSearch::find(ui, font, "Garden");
    const auto name = uiTextSearch::find(ui, font, "Gatehouse");
    const auto number = uiTextSearch::find(ui, font, "Puzzle 60");
    CHECK(unnumbered && name && number);
    if (!unnumbered || !name || !number) return;
    CHECK(number->y > name->y + 8.0f && number->y < name->y + 24.0f);
    CHECK(std::abs(name->y - unnumbered->y - 41.0f) < 1.0f);
    // A name that is the number is not said twice. The last one drawn is its name.
    const auto unnamed = uiTextSearch::find(ui, font, "Puzzle 7");
    CHECK(unnamed && std::abs(unnamed->y - name->y - 41.0f) < 1.0f);
}

void testDoubleClickLoadsOnlyTheSamePuzzle(const FontAtlas& font)
{
    TEST("Double-click loads only the same puzzle in the Load dialog");
    using Command = MakerDraftDialogAction::Command;
    using Mode = MakerDraftDialogMode;
    constexpr Vec2 viewport { 360, 280 };
    UiContext ui(font);
    MakerView view;
    const std::array puzzles {
        MakerPuzzleRow { "saved", "Garden" },
        MakerPuzzleRow { "first", "Gatehouse", true, true },
        MakerPuzzleRow { "second", "Frozen Lake", true, true },
    };
    auto mode = Mode::Load;
    const auto click = [&](Vec2 point, std::uint8_t clicks) {
        ui.beginFrame(viewport, { .position = point, .pressedAt = point, .releasedAt = point });
        const auto action = view.drawDraftDialog(ui, viewport, 1.0f,
            { .mode = mode, .puzzles = puzzles }, { .primaryReleaseClicks = clicks });
        ui.endFrame();
        return action;
    };

    view.beginDraftDialog(mode);
    const auto load = UiDialogLayout::centered(viewport, 1.0f, { 510, 472 }, 502);
    const auto defaults = load.content.position + Vec2 { 330, 14 } * load.scale;
    const auto first = load.content.position + Vec2 { 120, 106 } * load.scale;
    const auto second = first + Vec2 { 0, 41 } * load.scale;
    CHECK(click(first, 1).command == Command::None);
    CHECK(click(defaults, 1).command == Command::None);
    CHECK(click(first, 2).command == Command::None); // Same row, different tab.
    CHECK(click(first, 1).command == Command::None);
    CHECK(click(second, 2).command == Command::None); // Adjacent rows can be within SDL's click radius.
    CHECK(click(first, 1).command == Command::None);
    const auto result = click(first, 2);
    CHECK(result.command == Command::Submit && result.puzzleId == "first" && result.name == "Gatehouse");

    mode = Mode::SelectorTarget;
    view.beginDraftDialog(mode);
    const auto choose = UiDialogLayout::centered(viewport, 1.0f, { 510, 530 }, 560);
    const auto row = choose.content.position + Vec2 { 120, 130 } * choose.scale;
    CHECK(click(row, 1).command == Command::None);
    CHECK(click(row, 2).command == Command::None);
}

void testPuzzleTileFilter(const FontAtlas& font)
{
    TEST("Maker filters both puzzle tabs by all or any of the selected tiles");
    using Command = MakerDraftDialogAction::Command;
    constexpr auto mode = MakerDraftDialogMode::SelectorTarget;
    constexpr Vec2 viewport { 360, 280 };
    const auto layout = UiDialogLayout::centered(viewport, 1.0f, { 510, 530 }, 560);
    const auto center = [](UiRect rect) { return rect.position + rect.size * 0.5f; };
    const auto apply = center(layout.footerButton(126));
    const auto clear = center(layout.footerButton(150, 242));
    const auto filter = layout.content.position + Vec2 { 410, 82 } * layout.scale;
    const auto defaults = layout.content.position + Vec2 { 330, 14 } * layout.scale;
    const auto saved = layout.content.position + Vec2 { 110, 14 } * layout.scale;
    const std::array puzzles {
        MakerPuzzleRow { "ice", "Glacier", false, false, makerPuzzleTiles({ .layers = { { "I" } } }) },
        MakerPuzzleRow { "rock", "Peak", false, false, makerPuzzleTiles({ .layers = { { "R" } } }) },
        MakerPuzzleRow { "both", "Avalanche", true, true, makerPuzzleTiles({ .layers = { { "RI" } } }) },
    };
    UiContext ui(font);
    MakerView view;
    view.beginDraftDialog(mode, "Glacier");
    const auto draw = [&](UiNavigation nav = {}, UiPointerInput pointer = {}) {
        ui.beginFrame(viewport, pointer);
        const auto action = view.drawDraftDialog(ui, viewport, 1.0f,
            { .mode = mode, .pendingName = "Glacier", .puzzles = puzzles },
            { .navigation = nav });
        ui.endFrame();
        return action;
    };
    const auto click = [&](Vec2 p) {
        return draw({}, { .position = p, .pressedAt = p, .releasedAt = p });
    };
    // From the attached puzzle, move past Detach and into the filter.
    (void)draw();
    (void)draw({ .previous = true });
    CHECK(draw({ .previous = true, .activate = true }).command == Command::FilterPuzzleTiles);
    view.beginPuzzleTileFilter();
    auto* edit = view.activeDraftNameEdit();
    CHECK(edit);
    if (!edit) return;
    edit->setText("ice");
    (void)draw();
    const auto firstTile = layout.content.position + Vec2 { 120, 152 } * layout.scale;
    CHECK(click(firstTile).command == Command::None);
    CHECK(view.focusDraftSearch());
    edit->setText("rock");
    (void)draw({ .activate = true });
    edit->setText("no such tile");
    (void)draw({ .activate = true });
    CHECK(click(apply).command == Command::None);
    // Neither single-tile puzzle matches. Detach must not become the default.
    CHECK(click(apply).command == Command::None);
    (void)click(defaults);
    CHECK(draw({ .activate = true }).puzzleId == "both");

    // Any one of the tiles brings back the puzzles with only one of them.
    CHECK(click(filter).command == Command::FilterPuzzleTiles);
    view.beginPuzzleTileFilter();
    (void)click(defaults);
    (void)click(apply);
    CHECK(view.filtersPuzzleTiles());
    (void)click(saved);
    CHECK(draw({ .activate = true }).puzzleId == "ice");
    (void)click(defaults);
    CHECK(draw({ .activate = true }).puzzleId == "both");
    CHECK(click(filter).command == Command::FilterPuzzleTiles);
    view.beginPuzzleTileFilter();
    (void)click(saved); // All of the tiles again.
    (void)click(apply);

    CHECK(click(filter).command == Command::FilterPuzzleTiles);
    view.beginPuzzleTileFilter();
    (void)click(clear);
    CHECK(view.closePuzzleTileFilter());
    (void)click(saved);
    CHECK(click(apply).command == Command::None);
    CHECK(click(filter).command == Command::FilterPuzzleTiles);
    view.beginPuzzleTileFilter();
    (void)click(clear);
    (void)click(apply);
    CHECK(draw({ .activate = true }).puzzleId == "ice");
}

void testNewDraftDialog(const FontAtlas& font)
{
    TEST("makerNewDraftSelectsBoardSizeAndSafelyConfirms");
    using Command = MakerDraftDialogAction::Command;
    constexpr Vec2 viewport { 640.0f, 480.0f };
    const MakerLayout layout = MakerView::layout(viewport);
    UiContext ui(font);
    MakerView view;
    const auto click = [](Vec2 position) {
        return UiPointerInput { .position = position, .pressedAt = position, .releasedAt = position };
    };
    constexpr Vec2 toolbarNewDraft { 174.0f, 31.0f };
    ui.beginFrame(viewport, click(toolbarNewDraft));
    CHECK(view.draw(ui, layout, {}).command == MakerCommand::NewDraft);
    ui.endFrame();

    const auto draw = [&](MakerDraftDialogMode mode, UiPointerInput pointer = {}, UiNavigation navigation = {}) {
        ui.beginFrame(viewport, pointer);
        const auto editor = view.draw(ui, layout, {}, { .interactive = false });
        CHECK(editor.command == MakerCommand::None && !editor.tile);
        const auto action = view.drawDraftDialog(ui, viewport, layout.scale, { .mode = mode }, { .navigation = navigation });
        ui.endFrame();
        return action;
    };
    constexpr auto picker = MakerDraftDialogMode::NewDraft;
    constexpr auto discard = MakerDraftDialogMode::DiscardNew;
    constexpr Vec2 widthUp { 537.0f, 182.0f };
    constexpr Vec2 heightDown { 453.0f, 229.0f };
    constexpr Vec2 create { 500.0f, 341.0f };
    view.beginDraftDialog(picker);
    CHECK(!view.draftNameFocused());
    CHECK(draw(picker, click(toolbarNewDraft)).command == Command::None);
    CHECK(draw(picker, click(widthUp)).command == Command::None);
    CHECK(draw(picker, click(heightDown)).command == Command::None);
    const auto requested = draw(picker, click(create));
    CHECK(requested.command == Command::Submit);
    CHECK(requested.width == MakerSession::defaultDraftWidth + 1);
    CHECK(requested.height == MakerSession::defaultDraftHeight - 1);

    view.beginDraftDialog(discard);
    CHECK(draw(discard, {}, { .activate = true }).command == Command::Cancel);
    view.resumeBoardSizeDialog();
    const auto resumed = draw(picker, {}, { .activate = true });
    CHECK(resumed.command == Command::Submit);
    CHECK(resumed.width == requested.width && resumed.height == requested.height);

    view.beginDraftDialog(discard);
    CHECK(draw(discard, {}, { .next = true }).command == Command::None);
    const auto confirmed = draw(discard, {}, { .activate = true });
    CHECK(confirmed.command == Command::Submit);
    CHECK(confirmed.width == requested.width && confirmed.height == requested.height);

    view.beginDraftDialog(picker);
    CHECK(draw(picker, {}, { .next = true, .activate = true }).command == Command::None);
    CHECK(draw(picker, {}, { .next = true }).command == Command::None);
    CHECK(draw(picker, {}, { .next = true }).command == Command::None);
    CHECK(draw(picker, {}, { .next = true, .activate = true }).command == Command::None);
    const auto keyboard = draw(picker, click(create));
    CHECK(keyboard.command == Command::Submit);
    CHECK(keyboard.width == MakerSession::defaultDraftWidth - 1);
    CHECK(keyboard.height == MakerSession::defaultDraftHeight + 1);

    constexpr Vec2 widthSliderEnd { 414.0f, 181.0f };
    CHECK(draw(picker, click(widthSliderEnd)).command == Command::None);
    CHECK(draw(picker, click(widthUp)).command == Command::None);
    const auto maximum = draw(picker, click(create));
    CHECK(maximum.command == Command::Submit);
    CHECK(maximum.width == MakerSession::maxDraftDimension);
}

void testNewCampaignScreenDimensions(const FontAtlas& font)
{
    TEST("makerNewCampaignCombinesNameAndScreenDimensions");
    using Mode = MakerDraftDialogMode;
    using Command = MakerDraftDialogAction::Command;
    constexpr Vec2 viewport { 360.0f, 240.0f };
    UiContext ui(font);
    MakerView view;
    const auto layout = UiDialogLayout::centered(viewport, 1.0f, { 510, 370 }, 400);
    const auto draw = [&](UiPointerInput pointer = {}, UiNavigation navigation = {}, std::string_view error = {}) {
        ui.beginFrame(viewport, pointer);
        const auto action = view.drawDraftDialog(ui, viewport, 1.0f,
            { .mode = Mode::NewCampaign, .error = error }, { .navigation = navigation });
        ui.endFrame();
        return action;
    };
    const auto click = [](Vec2 p) { return UiPointerInput { .position = p, .pressedAt = p, .releasedAt = p }; };
    view.beginDraftDialog(Mode::NewCampaign);
    auto* field = view.activeDraftNameEdit();
    CHECK(field);
    if (!field) return;
    const UiRect create = layout.footerButton(110);
    const auto pressCreate = click(create.position + create.size * 0.5f);
    CHECK(draw(pressCreate).command == Command::None);
    const Vec2 nameField = layout.panel.position + Vec2 { 50, 103 } * layout.scale;
    (void)draw(click(nameField));
    CHECK(view.activeDraftNameEdit() == field);
    field->setText("My campaign");
    const auto initial = view.submitDraftName();
    CHECK(initial.width == CampaignLibrary::defaultScreenWidth && initial.height == CampaignLibrary::defaultScreenHeight);

    const auto point = [&](float xFromRight, float yFromTop) {
        return Vec2 { layout.content.position.x + layout.content.size.x - xFromRight * layout.scale,
                      layout.panel.position.y + yFromTop * layout.scale };
    };
    CHECK(draw(click(point(18, 182))).command == Command::None);  // Width +
    CHECK(draw(click(point(102, 228))).command == Command::None); // Height -
    const auto selected = draw(pressCreate);
    CHECK(selected.command == Command::Submit && selected.name == "My campaign");
    CHECK(selected.width == initial.width + 1 && selected.height == initial.height - 1);
    (void)draw({}, {}, "A campaign with this name already exists.");
    (void)draw(click(nameField));
    CHECK(view.draftNameFocused());
    field->setText("Another name");
    const auto retried = view.submitDraftName();
    CHECK(retried.command == Command::Submit && retried.name == "Another name");
    CHECK(retried.width == selected.width && retried.height == selected.height);

    view.beginDraftDialog(Mode::NewCampaign, "Gamepad");
    (void)draw({}, { .next = true, .activate = true }); // Name -> Width -
    CHECK(!view.draftNameFocused());
    (void)draw({}, { .next = true }); // Width +
    (void)draw({}, { .next = true }); // Height -
    (void)draw({}, { .next = true, .activate = true }); // Height +
    (void)draw({}, { .next = true }); // Cancel
    const auto gamepad = draw({}, { .next = true, .activate = true }); // Create
    CHECK(gamepad.command == Command::Submit && gamepad.name == "Gamepad");
    CHECK(gamepad.width == initial.width - 1 && gamepad.height == initial.height + 1);
    (void)draw({}, { .next = true }); // Return to Name
    CHECK(view.draftNameFocused());

    view.beginDraftDialog(Mode::CampaignFromOverworld, "Copy");
    const auto copy = view.submitDraftName();
    CHECK(copy.command == Command::Submit && copy.name == "Copy" && copy.width == 0 && copy.height == 0);
}

void testResizeBoardDialog(const FontAtlas& font)
{
    TEST("makerResizeBoardKeepsSizeThroughCropConfirmation");
    using Command = MakerDraftDialogAction::Command;
    constexpr auto resize = MakerDraftDialogMode::ResizeBoard;
    constexpr auto crop = MakerDraftDialogMode::ConfirmCrop;
    constexpr Vec2 viewport { 640.0f, 480.0f };
    const MakerLayout layout = MakerView::layout(viewport);
    UiContext ui(font);
    MakerView view;
    const auto click = [](Vec2 position) {
        return UiPointerInput { .position = position, .pressedAt = position, .releasedAt = position };
    };
    constexpr Vec2 compactResize { 568.0f, 69.0f };
    ui.beginFrame(viewport, click(compactResize));
    CHECK(view.draw(ui, layout, {}).command == MakerCommand::ResizeBoard);
    ui.endFrame();

    constexpr Vec2 wideViewport { 1440.0f, 900.0f };
    ui.beginFrame(wideViewport, click({ 841.0f, 31.0f }));
    CHECK(view.draw(ui, MakerView::layout(wideViewport), {}).command == MakerCommand::ResizeBoard);
    ui.endFrame();

    const auto draw = [&](MakerDraftDialogMode mode, UiPointerInput pointer = {}, UiNavigation navigation = {}) {
        ui.beginFrame(viewport, pointer);
        const auto editor = view.draw(ui, layout, { .showViewportControls = false }, { .interactive = false });
        CHECK(editor.command == MakerCommand::None && !editor.tile);
        const auto action = view.drawDraftDialog(ui, viewport, layout.scale,
            { .mode = mode, .removedTileCount = 9, .resizePreviewPanel = layout.palette },
            { .navigation = navigation });
        ui.endFrame();
        CHECK(std::ranges::none_of(ui.drawData().commands, [&](const UiDrawCommand& command) {
            return intersects(command.rect, layout.board) &&
                (!command.clip || intersects(*command.clip, layout.board));
        }));
        return action;
    };
    view.beginResizeBoardDialog(70, 12);
    CHECK(!view.draftNameFocused());
    CHECK((view.boardResize().size == (GridPosition { 70, 12 })));
    const auto initial = draw(resize, {}, { .activate = true });
    CHECK(initial.command == Command::Submit);
    CHECK(initial.width == 70 && initial.height == 12);
    // Spots in the panel: across its content, and down from its top.
    const float scale = std::min({ layout.scale, layout.palette.size.x / 190.0f, layout.palette.size.y / 400.0f });
    const auto at = [&](float across, float down) {
        const float inset = 14.0f * scale;
        return layout.palette.position +
            Vec2 { inset + across * (layout.palette.size.x - 2.0f * inset), down * scale };
    };
    const auto press = [&](Vec2 position) { CHECK(draw(resize, click(position)).command == Command::None); };
    const Vec2 widthLess = at(1.0f, 78.0f) - Vec2 { 90.0f * scale, 0.0f };
    const Vec2 widthMore = at(0.92f, 78.0f);
    const Vec2 heightLess = at(1.0f, 180.0f) - Vec2 { 90.0f * scale, 0.0f };
    const Vec2 heightMore = at(0.92f, 180.0f);
    press(widthMore);
    CHECK((view.boardResize().size == (GridPosition { 70, 12 })));
    press(widthLess);
    CHECK((view.boardResize() == (BoardResize { {}, { 69, 12 } })));
    press(heightMore);
    CHECK((view.boardResize() == (BoardResize { {}, { 69, 13 } })));
    const auto requested = draw(resize, click(at(0.75f, 363.0f)));
    CHECK(requested.command == Command::Submit);
    CHECK(requested.width == 69 && requested.height == 13);

    view.beginDraftDialog(crop);
    CHECK((view.boardResize().size == (GridPosition { 69, 13 })));
    CHECK(draw(crop, {}, { .activate = true }).command == Command::Cancel);
    view.resumeBoardSizeDialog();
    const auto resumed = draw(resize, {}, { .activate = true });
    CHECK(resumed.command == Command::Submit);
    CHECK(resumed.width == requested.width && resumed.height == requested.height);

    view.beginDraftDialog(crop);
    CHECK(draw(crop, {}, { .next = true }).command == Command::None);
    const auto confirmed = draw(crop, {}, { .activate = true });
    CHECK(confirmed.command == Command::Submit);
    CHECK(confirmed.width == requested.width && confirmed.height == requested.height);

    view.beginResizeBoardDialog(10, 8);
    const Vec2 widthSlider = at(0.5f, 107.0f);
    CHECK(draw(resize, { .position = widthSlider, .down = true, .pressedAt = widthSlider }).command == Command::None);
    CHECK(view.boardResize().size.x > 10);
    const Vec2 sliderEnd = at(1.6f, 107.0f);
    CHECK(draw(resize, { .position = sliderEnd, .releasedAt = sliderEnd }).command == Command::None);
    CHECK((view.boardResize().size == (GridPosition { static_cast<int>(MakerSession::maxDraftDimension), 8 })));

    // Choosing a side moves the whole change to it, and lasts through the
    // crop question. The next resize starts from the right and bottom again.
    const auto left = at(0.15f, 138.0f), bothColumns = at(0.5f, 138.0f), right = at(0.85f, 138.0f);
    const auto top = at(0.15f, 240.0f), bothRows = at(0.5f, 240.0f), bottom = at(0.85f, 240.0f);
    view.beginResizeBoardDialog(10, 8);
    press(left);
    CHECK((view.boardResize() == (BoardResize { {}, { 10, 8 } })));
    press(widthMore);
    CHECK((view.boardResize() == (BoardResize { { -1, 0 }, { 11, 8 } })));
    press(top);
    press(heightLess);
    press(heightLess);
    CHECK((view.boardResize() == (BoardResize { { -1, 2 }, { 11, 6 } })));
    press(right);
    CHECK((view.boardResize() == (BoardResize { { 0, 2 }, { 11, 6 } })));
    press(bottom);
    CHECK((view.boardResize() == (BoardResize { {}, { 11, 6 } })));

    // Both sides change together, so the size goes by two and an odd change
    // is made even.
    press(bothRows);
    CHECK((view.boardResize() == (BoardResize { { 0, 1 }, { 11, 6 } })));
    press(bothColumns);
    CHECK((view.boardResize() == (BoardResize { { -1, 1 }, { 12, 6 } })));
    press(widthMore);
    CHECK((view.boardResize() == (BoardResize { { -2, 1 }, { 14, 6 } })));
    press(heightLess);
    CHECK((view.boardResize() == (BoardResize { { -2, 2 }, { 14, 4 } })));
    press(heightLess);
    press(heightLess);
    CHECK(view.boardResize().size.y == 2); // One row cannot be reached from eight.
    view.beginDraftDialog(crop);
    view.resumeBoardSizeDialog();
    CHECK((view.boardResize() == (BoardResize { { -2, 3 }, { 14, 2 } })));
    for (float across = 0.05f; across < 1.0f; across += 0.043f) {
        const Vec2 thumb = at(across, 107.0f);
        CHECK((draw(resize, { .position = thumb, .down = true, .pressedAt = thumb }).command == Command::None));
        const auto board = view.boardResize();
        CHECK(board.size.x % 2 == 0 && board.size.x >= 2 && board.size.x <= 64);
        CHECK(board.origin.x == (10 - board.size.x) / 2);
        (void)draw(resize, { .position = thumb, .releasedAt = thumb });
    }
    view.beginResizeBoardDialog(10, 8);
    press(widthMore);
    CHECK((view.boardResize() == (BoardResize { {}, { 11, 8 } })));

    // The size stays inside the limits when an odd change is made even.
    view.beginResizeBoardDialog(63, 1);
    press(widthMore);
    press(bothColumns);
    CHECK((view.boardResize() == (BoardResize { {}, { 63, 1 } })));
    press(widthMore);
    CHECK(view.boardResize().size.x == 63);
    press(bothRows);
    press(heightLess);
    CHECK(view.boardResize().size.y == 1);
    press(heightMore);
    CHECK((view.boardResize() == (BoardResize { { 0, -1 }, { 63, 3 } })));

    // The choices work without a pointer too.
    view.beginResizeBoardDialog(10, 8);
    (void)draw(resize, {}, { .next = true }); // Resize -> Width -
    (void)draw(resize, {}, { .next = true }); // Width +
    (void)draw(resize, {}, { .next = true, .activate = true }); // Left
    (void)draw(resize, {}, { .previous = true, .activate = true }); // Width +
    CHECK((view.boardResize() == (BoardResize { { -1, 0 }, { 11, 8 } })));
}

void testLinkInspectorNativeControls(const FontAtlas& font)
{
    TEST("makerLinkInspectorNativeControls");
    constexpr Vec2 viewport { 640.0f, 480.0f };
    const MakerLayout layout = MakerView::layout(viewport);
    UiContext ui(font);
    MakerView view;
    const auto click = [](Vec2 position) {
        return UiPointerInput { .position = position, .pressedAt = position, .releasedAt = position };
    };
    constexpr Vec2 connectButton { 130.0f, 69.0f };
    ui.beginFrame(viewport, click(connectButton));
    CHECK(view.draw(ui, layout, {}).command == MakerCommand::Connect);
    ui.endFrame();
    CHECK(std::ranges::count_if(ui.drawData().commands, [&](const UiDrawCommand& command) {
        return command.kind == UiDrawKind::FontGlyph && command.clip &&
            ui.contains(*command.clip, connectButton);
    }) == 7);

    const std::array groups { std::string_view("Entrance"), std::string_view("Exit") };
    const std::array members { std::string_view("Lever"), std::string_view("Gate") };
    const UiRect scene { layout.board.position + Vec2 { 16.0f, 14.0f },
        layout.board.size - Vec2 { 32.0f, 28.0f } };
    constexpr Vec4 linkColor { 0.25f, 0.85f, 0.93f, 1.0f };
    const Vec2 from = scene.position + Vec2 { 5.0f, 20.0f };
    const Vec2 to = scene.position + Vec2 { 150.0f, 105.0f };
    const std::array lines { MakerLinkLine { from, to, linkColor, "Entrance" } };
    const std::array markers { MakerLinkMarker { from, linkColor, true }, MakerLinkMarker { to, linkColor } };
    const MakerViewState state {
        .linkInspector = MakerLinkInspector {
            .kind = MakerLinkInspector::Kind::Device,
            .title = "Lever",
            .detail = "Connect to a gate.",
            .members = members,
            .groups = groups,
            .activeGroup = 0,
            .canDisconnect = true,
            .canClear = true,
            .canRename = true,
            .canCreate = true,
        },
        .linkLines = lines,
        .linkMarkers = markers,
        .linkViewport = scene,
    };
    const auto draw = [&](UiPointerInput pointer = {}, bool interactive = true) {
        ui.beginFrame(viewport, pointer);
        const auto action = view.draw(ui, layout, state, { .interactive = interactive });
        ui.endFrame();
        return action;
    };
    CHECK(draw().command == MakerCommand::None);
    CHECK(!view.focusTileSearch());
    const auto visibleLines = [&] {
        return std::ranges::count_if(ui.drawData().commands, [&](const UiDrawCommand& command) {
            return command.kind == UiDrawKind::Solid && command.color == linkColor &&
                command.clip == scene;
        });
    };
    CHECK(visibleLines() > 2);
    CHECK(!draw(click(to)).tile);
    CHECK(draw(click({ 56.0f, 211.0f })).command == MakerCommand::NewLinkGroup);
    CHECK(draw(click({ 153.0f, 211.0f })).command == MakerCommand::RenameLinkGroup);
    CHECK(draw(click({ 56.0f, 247.0f })).command == MakerCommand::Disconnect);
    CHECK(draw(click({ 153.0f, 247.0f })).command == MakerCommand::ClearLinkSelection);
    CHECK(draw(click({ 70.0f, 323.0f })).command == MakerCommand::None);
    const auto assign = draw(click({ 70.0f, 352.0f }));
    CHECK(assign.command == MakerCommand::AssignLinkGroup && assign.linkGroup == 1);
    CHECK(draw(click({ 56.0f, 211.0f }), false).command == MakerCommand::None);
    CHECK(visibleLines() == 0);

    const std::array colors { Vec3 { 0.14f, 0.46f, 0.22f }, Vec3 { 0.9f, 0.21f, 0.31f } };
    auto colored = state;
    colored.linkInspector->groupColor = colors.front();
    colored.linkInspector->groupColors = colors;
    colored.linkInspector->canSelectOther = true;
    ui.beginFrame(viewport, click({ 56.0f, 247.0f }));
    CHECK(view.draw(ui, layout, colored).command == MakerCommand::EditLinkGroupColor);
    ui.endFrame();
    const auto linear = ui::color::displayLinear(colors.front());
    CHECK(std::ranges::any_of(ui.drawData().commands, [&](const UiDrawCommand& command) {
        return command.kind == UiDrawKind::Solid &&
            command.color == Vec4 { linear.x, linear.y, linear.z, 1.0f } &&
            command.clip && ui.contains(*command.clip, { 56.0f, 247.0f });
    }));

    // The production inspector includes Color, moving Disconnect to the
    // second column and Deselect to the next row. Use real pointer phases:
    // a held press cannot activate, release activates once, and idle stays
    // quiet so the controller can keep its newly cleared selection.
    const auto drawColored = [&](UiPointerInput pointer) {
        ui.beginFrame(viewport, pointer);
        const auto action = view.draw(ui, layout, colored);
        ui.endFrame();
        return action;
    };
    const auto clickColored = [&](Vec2 position, MakerCommand expected) {
        CHECK(drawColored({ .position = position, .down = true,
                  .pressedAt = position }).command == MakerCommand::None);
        CHECK(drawColored({ .position = position, .down = true }).command == MakerCommand::None);
        CHECK(drawColored({ .position = position,
                  .releasedAt = position }).command == expected);
        CHECK(drawColored({ .position = position }).command == MakerCommand::None);
    };
    clickColored({ 153.0f, 247.0f }, MakerCommand::Disconnect);
    clickColored({ 56.0f, 282.0f }, MakerCommand::ClearLinkSelection);
    clickColored({ 153.0f, 282.0f }, MakerCommand::SelectOtherLinkEndpoint);

    std::vector<MakerLinkLine> crowdedLines(200, lines.front());
    std::vector<MakerLinkMarker> crowdedMarkers(400, markers.front());
    MakerViewState crowded = state;
    crowded.linkLines = crowdedLines;
    crowded.linkMarkers = crowdedMarkers;
    ui.beginFrame(viewport, UiPointerInput {});
    (void)view.draw(ui, layout, crowded);
    ui.endFrame();
    CHECK(ui.droppedCommands() == 0);

    view.beginDraftDialog(MakerDraftDialogMode::RenameLinkGroup, "Entrance");
    CHECK(view.draftNameFocused());
    auto* edit = view.activeDraftNameEdit();
    CHECK(edit != nullptr);
    if (!edit) return;
    CHECK(edit->selectedText() == "Entrance");
    CHECK(edit->insert("Front door"));
    CHECK(view.submitDraftName().name == "Front door");
    view.beginDraftDialog(MakerDraftDialogMode::NameLinkGroup);
    CHECK(view.draftNameFocused());
    CHECK(view.submitDraftName().command == MakerDraftDialogAction::Command::None);
}

void testLinkLayerControls(const FontAtlas& font)
{
    TEST("makerLinkLayerControls");
    constexpr Vec2 viewport { 640.0f, 480.0f };
    const MakerLayout layout = MakerView::layout(viewport);
    UiContext ui(font);
    MakerView view;
    MakerViewState state;
    const auto click = [&](Vec2 position) {
        ui.beginFrame(viewport, UiPointerInput { .position = position, .pressedAt = position, .releasedAt = position });
        const auto command = view.draw(ui, layout, state).command;
        ui.endFrame();
        return command;
    };
    constexpr Vec2 layerButton { 179.0f, 69.0f };
    CHECK(click(layerButton) == MakerCommand::Rotate);
    state.linkInspector = MakerLinkInspector {
        .kind = MakerLinkInspector::Kind::Device,
        .title = "Gate",
        .detail = "Connect to a lever.",
    };
    CHECK(click(layerButton) == MakerCommand::None);
    state.layerCount = 2;
    CHECK(click(layerButton) == MakerCommand::ToggleLinkLayer);
    state.linkLayerIsolated = true;
    CHECK(click(layerButton) == MakerCommand::ToggleLinkLayer);
}

void testElevatorPlacementWithHiddenShaft(const FontAtlas& font)
{
    TEST("choose the other stop when projected layers overlap or leave the viewport");
    constexpr Vec2 viewport{360, 400};
    const auto layout = MakerView::layout(viewport);
    UiContext ui(font);
    MakerView view;
    using Command = MakerElevatorPlacementAction::Command;
    std::array<std::optional<Vec2>, 5> projected{};
    MakerElevatorPlacementState state{
        .scene = layout.board, .cell = {2, 3, 1}, .layerCount = 5,
        .projectedLayers = projected, .selectedLayer = 3,
    };
    const auto click = [&](Vec2 point) {
        ui.beginFrame(viewport, {.position = point, .pressedAt = point, .releasedAt = point});
        const auto action = view.drawElevatorPlacement(ui, layout, state);
        ui.endFrame();
        return action;
    };
    const auto sideLayer = [&](int layer) {
        return layout.board.position + Vec2{
            std::min(0.38f * layout.board.size.x, 100.0f),
            layout.board.size.y - 20.0f - 26.0f * static_cast<float>(layer)};
    };
    view.beginElevatorPlacement();
    CHECK(click(sideLayer(1)).command == Command::None); // The start cannot move.
    const auto choose = click(sideLayer(4));
    CHECK(choose.command == Command::ChooseLayer && choose.layer == 4);
    // A straight-down view projects every elevation to the same pixel.
    projected.fill(layout.board.position + layout.board.size * 0.5f);
    const auto relocate = click(sideLayer(2));
    CHECK(relocate.command == Command::ChooseLayer && relocate.layer == 2);

    // A tall shaft opens at the other stop. Both labels jump between stops.
    state.layerCount = 64;
    state.selectedLayer = 63;
    state.projectedLayers = {};
    view.beginElevatorPlacement();
    const auto lastPage = click(sideLayer(0));
    CHECK(lastPage.command == Command::ChooseLayer && lastPage.layer > 0);
    CHECK(click(layout.palette.position + Vec2{60, 44}).command == Command::None);
    CHECK(click(sideLayer(0)).layer == 0);
    CHECK(click(layout.board.position + Vec2{layout.board.size.x * 0.75f, 41}).command == Command::None);
    const auto nextPage = click(sideLayer(0));
    CHECK(nextPage.command == Command::ChooseLayer && nextPage.layer > 0 && nextPage.layer < 63);
    CHECK(click(layout.board.position + Vec2{layout.board.size.x * 0.25f, 41}).command == Command::None);
    CHECK(click(sideLayer(0)).layer == 0);
    CHECK(click(layout.palette.position + Vec2{60, 78}).command == Command::None);
    CHECK(click(sideLayer(0)).layer == lastPage.layer);
    const auto cancel = layout.toolbar.position + Vec2{layout.toolbar.size.x - 126.0f, layout.toolbar.size.y * 0.5f};
    CHECK(click(cancel).command == Command::Cancel);
}

void testKeyboardElevatorPlacement(const FontAtlas& font)
{
    TEST("keyboard navigation skips the fixed elevator stop");
    constexpr Vec2 viewport{360, 400};
    const auto layout = MakerView::layout(viewport);
    UiContext ui(font);
    MakerView view;
    using Command = MakerElevatorPlacementAction::Command;
    MakerElevatorPlacementState state{
        .scene = layout.board, .cell = {2, 3, 1}, .layerCount = 3, .selectedLayer = 2,
    };
    const auto draw = [&](UiNavigation navigation) {
        ui.beginFrame(viewport, UiPointerInput {});
        const auto action = view.drawElevatorPlacement(ui, layout, state, {.navigation = navigation});
        ui.endFrame();
        return action;
    };
    view.beginElevatorPlacement();
    CHECK(draw({.previous = true}).command == Command::None);
    const auto lower = draw({.activate = true});
    CHECK(lower.command == Command::ChooseLayer && lower.layer == 0);
    state.selectedLayer = 0;
    CHECK(draw({.next = true}).command == Command::None);
    const auto higher = draw({.activate = true});
    CHECK(higher.command == Command::ChooseLayer && higher.layer == 2);
}

void testOverworldMakerControls(const FontAtlas& font)
{
    TEST("makerOverworldControlsAndPalette");
    constexpr Vec2 viewport { 640.0f, 480.0f };
    const auto layout = MakerView::layout(viewport);
    UiContext ui(font);
    MakerView view;
    MakerViewState state;
    const auto draw = [&](UiPointerInput pointer = {}) {
        ui.beginFrame(viewport, pointer);
        const auto action = view.draw(ui, layout, state);
        ui.endFrame();
        return action;
    };
    const auto click = [&](Vec2 position) {
        return draw({ .position = position, .pressedAt = position, .releasedAt = position });
    };
    const Vec2 modeButton = layout.palette.position + Vec2 { layout.palette.size.x - 55.0f, 23.0f };
    const Vec2 fullOverworldButton { viewport.x - 75.0f, 70.0f };
    const Vec2 boundariesButton = layout.footer.position + Vec2 { 210.0f, 17.0f };
    const Vec2 firstTile = layout.palette.position + Vec2 { 100.0f, 132.0f };
    const Vec2 previous = layout.footer.position + Vec2 { 25.0f, 17.0f };
    const Vec2 next = layout.footer.position + Vec2 { 55.0f, 17.0f };

    CHECK(click(modeButton).command == MakerCommand::ToggleOverworldMode);
    CHECK(click(fullOverworldButton).command == MakerCommand::ResizeBoard);
    CHECK(click(boundariesButton).command == MakerCommand::None);
    CHECK(state.showFullOverworld);
    state.overworld = true;
    CHECK(!state.showScreenBoundaries);
    CHECK(click(boundariesButton).command == MakerCommand::ToggleOverworldScreenBoundaries);
    CHECK(click(fullOverworldButton).command == MakerCommand::ToggleFullOverworld);
    state.showFullOverworld = false;
    CHECK(click(fullOverworldButton).command == MakerCommand::ToggleFullOverworld);
    state.showScreenBoundaries = true;
    CHECK(click(boundariesButton).command == MakerCommand::ToggleOverworldScreenBoundaries);
    CHECK(click(previous).command == MakerCommand::None);
    state.hasMultipleOverworldScreens = true;
    CHECK(click(previous).command == MakerCommand::PreviousOverworldScreen);
    CHECK(click(next).command == MakerCommand::NextOverworldScreen);
    CHECK(click(modeButton).command == MakerCommand::ToggleOverworldMode);

    const auto search = [&](std::string_view query) {
        if (!view.focusTileSearch()) return MakerViewAction {};
        view.activeTextEdit()->setText(query);
        (void)draw();
        view.blurTileSearch();
        return click(firstTile);
    };
    CHECK(search("lorekeeper player").tile == TileType::Player);
    CHECK(search("terrain fence").tile == TileType::FenceNorth);
    CHECK(search("terrain crumbling floor").tile == TileType::CrumblingFloor);
    const auto checkWardrobes = [&] {
        for (const auto& character : characterRoster) {
            const std::string wardrobeName = "Wardrobe " + std::string(character.displayName);
            CHECK(makerTileGuide::name(character.wardrobeTile, state.overworld) == wardrobeName);
            CHECK_MESSAGE(search(wardrobeName).tile == character.wardrobeTile, wardrobeName.c_str());
        }
    };
    checkWardrobes();
    state.brush = TileType::WardrobeLorekeeper;
    CHECK(search(" wardrobe WITCH ").tile == TileType::WardrobeWitch);
    state.brush = TileType::Ground;
    CHECK(search("lectern message").tile == TileType::LecternNorth);
    const auto selector = search("puzzle selector");
    CHECK(selector.command == MakerCommand::PaintSelector && !selector.tile);
    CHECK(!search("objective").tile);
    CHECK(!search("swaps witch").tile);
    state.overworld = false;
    for (const auto& character : characterRoster) {
        const auto match = search("Characters " + std::string(character.displayName));
        if (character.type == CharacterType::Lorekeeper) {
            CHECK(!match.tile);
        } else {
            CHECK(makerTileGuide::name(character.startTile) == character.displayName);
            CHECK_MESSAGE(match.tile == character.startTile, character.displayName.data());
        }
    }
    CHECK(search("puzzle selector").command == MakerCommand::None);
    CHECK(search("Objects lectern message").tile == TileType::LecternNorth);
    CHECK(search("Objects wardrobe ranger").tile == TileType::WardrobeRanger);
    checkWardrobes();
    CHECK(search("objective").tile == TileType::End);
    CHECK(search("fence").tile == TileType::FenceNorth);
    CHECK(search("fence east").tile == TileType::FenceEast);
    CHECK(search("cracked platform").tile == TileType::CrumblingFloor);
    CHECK(search("carry collect pickup").tile == TileType::Engineer);
    CHECK(search("powerup force push").tile == TileType::PowerupForcePush);
    CHECK(search("powerup rotator").tile == TileType::PowerupRotator);
    CHECK(search("powerup color").tile == TileType::PowerupPrism);
    CHECK(search("lantern downward").tile == TileType::BeamEmitterGreenDown);
    CHECK(search("orange distance").tile == TileType::BeamEmitterOrangeNorth);
    CHECK(search("purple endpoint").tile == TileType::BeamEmitterPinkNorth);
    CHECK(search("cyan push").tile == TileType::BeamEmitterBlueNorth);
    CHECK(search("cyan strength").tile == TileType::BeamEmitterBlueNorth);
    CHECK(search("yellow break").tile == TileType::BeamEmitterYellowNorth);
    CHECK(search("crimson beam").tile == TileType::BeamEmitterRedNorth);
    CHECK(makerTileGuide::forTile(TileType::BeamEmitterPinkWest).description.find(
        "pink-purple beam") != std::string_view::npos);
    CHECK(makerTileGuide::forTile(TileType::BeamEmitterOrangeWest).description.find(
        "lighting an organic unit doubles how far it moves") != std::string_view::npos);
}

void testMakerAreaToolControls(const FontAtlas& font)
{
    TEST("makerAreaToolControls");
    constexpr Vec2 viewport { 640.0f, 480.0f };
    const auto layout = MakerView::layout(viewport);
    UiContext ui(font);
    MakerView view;
    MakerViewState state;
    const auto draw = [&](UiPointerInput pointer = {}) {
        ui.beginFrame(viewport, pointer);
        const auto action = view.draw(ui, layout, state);
        ui.endFrame();
        return action.command;
    };
    const auto click = [&](float x, float y) {
        const Vec2 position = layout.palette.position + Vec2 { x, y };
        return draw({ .position = position, .pressedAt = position, .releasedAt = position });
    };
    CHECK(click(78.0f, 23.0f) == MakerCommand::SelectArea);
    state.area.mode = MakerAreaViewState::Mode::Rectangle;
    CHECK(click(54.0f, 102.0f) == MakerCommand::FloodFill);
    CHECK(click(145.0f, 102.0f) == MakerCommand::None);
    state.area.hasClipboard = true;
    CHECK(click(145.0f, 102.0f) == MakerCommand::PasteArea);
    state.area.hasSelection = true;
    CHECK(click(33.0f, 137.0f) == MakerCommand::FillSelection);
    CHECK(click(80.0f, 137.0f) == MakerCommand::CopySelection);
    CHECK(click(125.0f, 137.0f) == MakerCommand::CutSelection);
    CHECK(click(168.0f, 137.0f) == MakerCommand::EraseSelection);

    constexpr Vec4 outlineColor { 1.0f, 0.78f, 0.35f, 1.0f };
    const Vec2 base = layout.board.position + Vec2 { 30.0f, 30.0f };
    state.area.outline = MakerAreaViewState::Outline {
        { base, base + Vec2 { 80.0f, 0.0f }, base + Vec2 { 95.0f, 40.0f }, base + Vec2 { 12.0f, 40.0f } },
        outlineColor,
    };
    (void)draw();
    CHECK(std::ranges::any_of(ui.drawData().commands, [&](const UiDrawCommand& command) {
        return command.kind == UiDrawKind::Solid && command.color == outlineColor && command.clip == layout.board;
    }));
}

void testMakerLayersAndProperties(const FontAtlas& font)
{
    TEST("makerLayersAndProperties");
    constexpr Vec2 viewport { 640.0f, 480.0f };
    const MakerLayout layout = MakerView::layout(viewport);
    UiContext ui(font);
    MakerView view;
    MakerViewState state { .layer = 1, .layerCount = 3 };
    const auto click = [&](Vec2 at, bool interactive = true) {
        ui.beginFrame(viewport, { .position = at, .pressedAt = at, .releasedAt = at });
        const auto action = view.draw(ui, layout, state, { .interactive = interactive });
        ui.endFrame();
        return action;
    };
    CHECK(click({ 72.0f, 414.0f }).command == MakerCommand::ShowLayers);
    CHECK(click({ 122.0f, 414.0f }).command == MakerCommand::ShowLevelProperties);
    state.panel = MakerPanel::Layers;
    state.layerPanel = { .waterLayer = 1, .canAdd = true, .canDelete = true, .canSetWater = true };
    CHECK(click({ 66.0f, 162.0f }).command == MakerCommand::AddLayerAbove);
    CHECK(click({ 157.0f, 162.0f }).command == MakerCommand::AddLayerBelow);
    CHECK(click({ 104.0f, 196.0f }).command == MakerCommand::ToggleWaterLayer);
    CHECK(click({ 104.0f, 232.0f }).command == MakerCommand::ToggleLayerLock);
    CHECK(!state.showDebugView);
    CHECK(click({ 104.0f, 266.0f }).command == MakerCommand::ToggleDebugView);
    state.showDebugView = true;
    state.overworld = true;
    ui.beginFrame(viewport, {});
    const auto hideDebug = view.draw(ui, layout, state, { .navigation = { .activate = true } });
    ui.endFrame();
    CHECK(hideDebug.command == MakerCommand::ToggleDebugView);
    state.overworld = false;
    CHECK(click({ 104.0f, 303.0f }).command == MakerCommand::DeleteLayer);
    const auto selectLayer = click({ 104.0f, 338.0f });
    CHECK(selectLayer.command == MakerCommand::SelectLayer && selectLayer.layer == 2);
    state.layerPanel.canDelete = false;
    CHECK(click({ 104.0f, 303.0f }).command == MakerCommand::None);
    CHECK(click({ 33.0f, 414.0f }).command == MakerCommand::ShowPalette);
    CHECK(!view.focusTileSearch());

    state.panel = MakerPanel::TileProperties;
    state.tilePanel = { .cell = GridPosition3 { 2, 4, 1 }, .tile = TileType::Gate, .gateStartOpen = false };
    CHECK(click({ 104.0f, 232.0f }).command == MakerCommand::ToggleGateStartOpen);
    CHECK(click({ 104.0f, 232.0f }, false).command == MakerCommand::None);
    state.tilePanel = { .cell = GridPosition3 { 2, 4, 1 }, .tile = TileType::LockPlate, .lockPlateStartEnabled = true };
    CHECK(click({ 104.0f, 232.0f }).command == MakerCommand::ToggleLockPlateStartEnabled);
    constexpr std::array<uint8_t, 2> directions { 0, 2 };
    state.tilePanel = { .cell = GridPosition3 { 2, 4, 1 }, .tile = TileType::Minecart,
        .minecartDirection = 0, .minecartDirections = directions, .minecartRoute = "Two stops" };
    CHECK(click({ 157.0f, 232.0f }).command == MakerCommand::None);
    const auto direction = click({ 66.0f, 267.0f });
    CHECK(direction.command == MakerCommand::SetMinecartDirection && direction.minecartDirection == 2);
}

void testTilePropertyChoices(const FontAtlas& font)
{
    TEST("properties edit the inspected tile independently of the paint brush");
    constexpr Vec2 viewport { 1280, 720 };
    const auto layout = MakerView::layout(viewport);
    UiContext ui(font);
    MakerView view;
    MakerViewState state { .layerCount = 6, .panel = MakerPanel::TileProperties };
    auto& panel = state.tilePanel;
    const auto textureFor = [](TileType tile) { return RenderTexture { static_cast<uint32_t>(tile) + 1 }; };
    const auto draw = [&](UiPointerInput pointer = {}, MakerViewInput input = {}) {
        ui.beginFrame(viewport, pointer);
        input.tileThumbnail = textureFor;
        const auto action = view.draw(ui, layout, state, input);
        ui.endFrame();
        return action;
    };
    const auto click = [&](float x, float y) {
        const auto point = layout.palette.position + Vec2 { x, y };
        return draw({ .position = point, .pressedAt = point, .releasedAt = point });
    };
    const auto selected = [&](float x, float y) {
        const auto point = layout.palette.position + Vec2 { x, y };
        return std::ranges::any_of(ui.drawData().commands, [&](const auto& command) {
            return command.paper == UiPaper::Selected && ui.contains(command.rect, point);
        });
    };
    const auto choose = [&](TileType tile) {
        (void)draw();
        const auto& commands = ui.drawData().commands;
        const auto thumbnail = std::ranges::find_if(commands, [&](const auto& command) {
            return command.kind == UiDrawKind::TextureImage && command.texture == textureFor(tile);
        });
        CHECK(thumbnail != commands.end());
        if (thumbnail == commands.end()) return;
        const auto at = thumbnail->rect.position + thumbnail->rect.size * 0.5f - layout.palette.position;
        const auto action = click(at.x, at.y);
        CHECK(action.command == MakerCommand::SetTileVariant && action.tile == tile);
    };

    constexpr GridPosition3 cell { 3, 2, 3 };
    const auto beams = makerPaletteVariants::tileVariants(TileType::BeamEmitterOrangeWest);
    panel = { .cell = cell, .tile = TileType::BeamEmitterOrangeWest, .variants = beams };
    (void)draw();
    CHECK(selected(180, 125)); // Orange
    CHECK(selected(180, 289)); // West
    const auto red = click(180, 195);
    CHECK(red.command == MakerCommand::SetTileVariant && red.tile == TileType::BeamEmitterRedWest);
    choose(TileType::BeamEmitterOrangeSouth);

    const auto walls = makerPaletteVariants::tileVariants(TileType::Wall);
    panel = { .cell = cell, .tile = TileType::WallStone03, .variants = walls, .rotationQuarterTurns = 1 };
    choose(TileType::WallStone08);
    const auto turn = click(156, 219);
    CHECK(turn.command == MakerCommand::SetTileRotation && turn.quarterTurns == 2);
    // A wardrobe leads one way or the other, whichever quarter it was turned by.
    for (const uint32_t turns : { 0U, 1U, 2U, 3U }) {
        panel = { .cell = cell, .tile = TileType::WardrobeKnight, .rotationQuarterTurns = turns };
        for (const uint32_t choice : { 0U, 1U }) {
            const float x = choice == 0 ? 66.0f : 156.0f;
            float y = 60.0f;
            while (y < 400.0f && click(x, y).command != MakerCommand::SetTileRotation) y += 8.0f;
            CHECK(click(x, y).command == MakerCommand::SetTileRotation && click(x, y).quarterTurns == choice);
            (void)draw();
            CHECK(selected(x, y) == (turns % 2 == choice));
        }
    }
    const auto grounds = makerPaletteVariants::tileVariants(TileType::Ground);
    panel = { .cell = cell, .tile = TileType::Ground, .variants = grounds };
    choose(TileType::GroundRock10);
    constexpr std::array heroes { TileType::Rogue, TileType::Engineer };
    panel = { .cell = cell, .tile = TileType::Rogue, .variants = heroes };
    choose(TileType::Engineer);
    constexpr std::array edges { TileType::FenceEast, TileType::FenceWest };
    panel = { .cell = cell, .tile = TileType::FenceEast, .variants = edges };
    choose(TileType::FenceWest);

    // The two panels must stay independent even if both snapshots have data.
    panel = { .cell = cell, .tile = TileType::Elevator, .elevatorOtherLayer = 4 };
    state.levelPanel.hasBoardLighting = true;
    CHECK(click(65, 242).command == MakerCommand::None); // No lighting below the stops.
    state.panel = MakerPanel::LevelProperties;
    const auto type = click(187, 78);
    CHECK(type.command == MakerCommand::SetLevelType && type.levelType == LevelType::Grounded);
    CHECK(click(65, 78).levelType == LevelType::Floating);
    CHECK(click(65, 218).command == MakerCommand::SetLighting);
    // A floating level's islands: a row that steps along the biomes, round
    // from the last to the first.
    const auto islands = [&](float x, IslandBiome expected) {
        const auto action = click(x, 136.5f);
        CHECK(action.command == MakerCommand::SetIslandBiome && action.islandBiome == expected);
    };
    islands(24, IslandBiome::Marble);
    islands(120, IslandBiome::Meadow);
    islands(235, IslandBiome::Meadow);
    state.levelPanel.islandBiome = IslandBiome::Snow;
    islands(24, IslandBiome::Highland);
    islands(235, IslandBiome::Frozen);
    state.levelPanel.islandBiome = IslandBiome::Marble;
    islands(235, IslandBiome::Woodland);
    // A grounded level has no islands to choose. Its note takes their place,
    // and the lighting still begins below it.
    state.levelPanel.levelType = LevelType::Grounded;
    CHECK(click(65, 78).command == MakerCommand::SetLevelType);
    CHECK(click(65, 136.5f).command != MakerCommand::SetIslandBiome);
    CHECK(click(65, 159.5f).command != MakerCommand::SetLighting);
    state.levelPanel.levelType = LevelType::Floating;
    CHECK(click(100, 160).command != MakerCommand::SetElevatorStop);
    state.panel = MakerPanel::TileProperties;
    CHECK(click(100, 160).command == MakerCommand::SetElevatorStop);

    constexpr std::array stack { TileType::Elevator, TileType::Rock };
    panel = { .cell = cell, .tile = TileType::Elevator, .elevatorOtherLayer = 4, .stack = stack };
    const auto lower = click(24, 160);
    CHECK(lower.command == MakerCommand::SetElevatorLayer && lower.layer == 2); // Skip start.
    const auto higher = click(235, 160);
    CHECK(higher.command == MakerCommand::SetElevatorLayer && higher.layer == 5);
    panel.elevatorOtherLayer = 5;
    CHECK(click(235, 160).command == MakerCommand::None);
    CHECK(click(100, 195).command == MakerCommand::SetElevatorStop);
    const auto focus = click(180, 101);
    CHECK(focus.command == MakerCommand::SetInspectionFocus && focus.inspectionFocus == 1);

    panel = { .cell = cell, .tile = TileType::Air, .selector = true, .selectorTarget = "The Garden" };
    CHECK(click(100, 101).command == MakerCommand::EditSelectorTarget);
    panel = { .cell = cell, .tile = TileType::LecternEast, .lectern = true, .lecternText = "Hello\nSecond line" };
    CHECK(click(100, 101).command == MakerCommand::EditLecternText);

    // A long list scrolls as part of the inspector. A new tile and a new
    // focus within the same cell both bring the controls back into view.
    const std::vector<std::string_view> connections(80, "Gate on layer 2");
    panel = { .cell = cell, .tile = TileType::PressurePlate, .rotationQuarterTurns = 0,
              .canEditConnections = true, .connections = connections };
    CHECK(click(100, 184).command == MakerCommand::EditConnections);
    const MakerViewInput scroll { .wheelY = -12, .wheelPosition = layout.palette.position + Vec2 { 30, 90 } };
    (void)draw({}, scroll);
    CHECK(click(100, 184).command == MakerCommand::None);
    panel.cell = GridPosition3 { 5, 2, 3 };
    CHECK(click(100, 184).command == MakerCommand::EditConnections);
    (void)draw({}, scroll);
    panel = { .cell = panel.cell, .tile = TileType::Rock, .stack = stack, .focus = 1 };
    const auto returnToLift = click(55, 101);
    CHECK(returnToLift.command == MakerCommand::SetInspectionFocus && returnToLift.inspectionFocus == 0);
}

void testBulkVariationPaletteActions(const FontAtlas& font)
{
    TEST("makerBulkVariationPaletteActions");
    constexpr Vec2 viewport { 1280, 900 };
    const auto layout = MakerView::layout(viewport);
    const auto firstResult = layout.palette.position + Vec2 { 70, 132 } * layout.scale;
    UiContext ui(font);
    MakerView view;
    MakerViewState state;
    const auto draw = [&](UiPointerInput pointer = {}, UiNavigation navigation = {}) {
        ui.beginFrame(viewport, pointer);
        const auto action = view.draw(ui, layout, state, { .navigation = navigation });
        ui.endFrame();
        return action;
    };
    for (const bool overworld : { false, true }) {
        state.overworld = overworld;
        (void)draw();
        for (const auto& [query, command] : std::array {
                 std::pair { "bulk rocks", MakerCommand::RandomizeRocks },
                 std::pair { "randomize walls", MakerCommand::RandomizeWalls },
                 std::pair { "randomize fences", MakerCommand::RandomizeFences },
             }) {
            CHECK(view.focusTileSearch());
            view.activeTextEdit()->setText(query);
            CHECK(draw({ .position = firstResult }).command == MakerCommand::None);
            const auto action = draw({ .position = firstResult, .pressedAt = firstResult, .releasedAt = firstResult });
            CHECK(action.command == command && !action.tile && !action.tileDecoration);
            view.blurTileSearch();
            CHECK(draw({}, { .activate = true }).command == command);
        }
    }
}

void testMakerGroundPaint(const FontAtlas& font)
{
    TEST("makerGroundPaint");
    using Command = MakerGroundPaintAction::Command;
    constexpr Vec2 viewport { 640, 480 };
    const auto layout = MakerView::layout(viewport);
    UiContext ui(font);
    MakerView view;
    MakerViewState state;
    const auto draw = [&](UiPointerInput pointer = {}, UiNavigation navigation = {}) {
        ui.beginFrame(viewport, pointer);
        const auto action = view.draw(ui, layout, state, { .navigation = navigation });
        ui.endFrame();
        return action;
    };
    const auto click = [&](Vec2 at) {
        return draw({ .position = at, .pressedAt = at, .releasedAt = at });
    };
    (void)draw();
    CHECK(view.focusTileSearch());
    view.activeTextEdit()->setText("splat mask");
    (void)draw();
    const auto paletteResult = layout.palette.position + Vec2 { 90, 132 } * layout.scale;
    CHECK(click(paletteResult).command == MakerCommand::ShowGroundPaint);
    state.panel = MakerPanel::GroundPaint;
    const auto addPoint = layout.palette.position + Vec2 { 90, 54 } * layout.scale;
    auto action = click(addPoint);
    CHECK(action.command == MakerCommand::GroundPaint && action.ground.command == Command::AddMap);

    const std::array maps {
        Puzzle::GroundSplat { .name = "Meadow", .base = "Grass", .detail = "Rock" },
        Puzzle::GroundSplat { .name = "Path", .base = "Clay", .detail = "Gravel",
            .body = GroundBodySet::Crags },
    };
    state.groundPaint.maps = maps;
    state.groundPaint.selected = 1;
    state.groundPaint.paintingMask = true;
    SplatBrushPreview stroke;
    state.groundPaint.stroke = stroke.stroke({});
    state.groundPaint.showBrushOptions = true;
    state.canUndo = state.unsavedChanges = true;
    std::array<bool, 5> textureSlots {};
    std::array<bool, 4> paintChannels {};
    std::array<bool, splatBrushFields.size()> numericFields {};
    std::array<bool, SplatBrush::toolCount> tools {};
    std::array<bool, splatBrushPresets.size()> presets {};
    uint8_t protectedLayers = 0;
    bool sawUndo = false, sawSave = false, sawRemove = false;
    for (int i = 0; i < 120 && !sawRemove; ++i) {
        action = draw({}, { .next = true, .activate = true });
        if (action.command != MakerCommand::GroundPaint) continue;
        const auto& ground = action.ground;
        switch (ground.command) {
        case Command::ChooseTexture: textureSlots.at(ground.index) = true; break;
        case Command::SetBrush:
            paintChannels.at(static_cast<std::size_t>(ground.brush.color)) = true;
            tools.at(static_cast<std::size_t>(ground.brush.tool)) = true;
            protectedLayers |= ground.brush.protectedLayers;
            for (std::size_t preset = 0; preset < presets.size(); ++preset)
                presets[preset] |= ground.brush == withSplatPreset({}, splatBrushPresets[preset]);
            break;
        case Command::EditBrushValue: numericFields.at(ground.index) = true; break;
        case Command::UndoStroke: sawUndo = true; break;
        case Command::SaveMask: sawSave = true; break;
        case Command::RemoveMap: sawRemove = true; break;
        default: break;
        }
    }
    CHECK(std::ranges::all_of(textureSlots, std::identity {}));
    CHECK(std::ranges::all_of(paintChannels, std::identity {}));
    CHECK(std::ranges::all_of(numericFields, std::identity {}));
    CHECK(std::ranges::all_of(tools, std::identity {}));
    CHECK(std::ranges::all_of(presets, std::identity {}));
    CHECK(protectedLayers == 0xf);
    CHECK(sawUndo && sawSave && sawRemove);

    // The drag range stays usable at ordinary radii; exact entry can reach 64 tiles.
    constexpr Vec2 tallViewport {1280, 1080};
    const auto tallLayout = MakerView::layout(tallViewport);
    MakerView sliderView;
    state.groundPaint.brush.radiusTiles = 20;
    const auto slide = [&](UiPointerInput pointer = {}) {
        ui.beginFrame(tallViewport, pointer);
        const auto result = sliderView.draw(ui, tallLayout, state);
        ui.endFrame();
        return result;
    };
    CHECK(slide().command == MakerCommand::None);
    const auto radiusLabel = uiTextSearch::find(ui, font, "Radius (tiles)");
    CHECK(radiusLabel.has_value());
    const Vec2 middle { tallLayout.palette.position.x + tallLayout.palette.size.x * 0.5f,
        radiusLabel.value_or(Vec2 {}).y + 40.0f };
    const auto radius = slide({ .position = middle, .down = true, .pressedAt = middle });
    CHECK(radius.command == MakerCommand::GroundPaint && radius.ground.command == Command::SetBrush);
    CHECK(radius.ground.brush.radiusTiles > 3.0f && radius.ground.brush.radiusTiles < 6.0f);
    (void)slide({ .position = middle, .releasedAt = middle });

    view.beginDraftDialog(MakerDraftDialogMode::GroundTexture, "Gravel");
    std::vector<std::string> textures { "Grass", "Gravel" };
    CHECK(view.focusDraftSearch());
    view.activeDraftNameEdit()->setText("grass");
    ui.beginFrame(viewport, {});
    const auto texture = view.drawDraftDialog(ui, viewport, layout.scale,
        { .mode = MakerDraftDialogMode::GroundTexture, .names = textures },
        { .navigation = { .activate = true } });
    ui.endFrame();
    CHECK(texture.command == MakerDraftDialogAction::Command::Submit && texture.name == "Grass");

    view.beginDraftDialog(MakerDraftDialogMode::GroundBrushValue, "1");
    view.activeDraftNameEdit()->setText("12.75");
    CHECK(view.submitDraftName().name == "12.75");
}

void testMakerMeshDecorations(const FontAtlas& font)
{
    TEST("makerMeshDecorations");
    using Command = MakerMeshDecorationAction::Command;
    using Field = MakerMeshField;
    using Mode = DecorationGizmo::Mode;
    constexpr Vec2 viewport { 640, 480 };
    const auto layout = MakerView::layout(viewport);
    UiContext ui(font);
    MakerView view;
    MakerViewState state;
    const auto draw = [&](UiPointerInput pointer = {}, UiNavigation navigation = {}) {
        ui.beginFrame(viewport, pointer);
        const auto action = view.draw(ui, layout, state, { .navigation = navigation });
        ui.endFrame();
        return action;
    };
    const auto click = [&](Vec2 position) {
        return draw({ .position = position, .pressedAt = position, .releasedAt = position });
    };
    (void)draw();
    CHECK(view.focusTileSearch());
    view.activeTextEdit()->setText("mesh point light");
    (void)draw();
    CHECK(click(layout.palette.position + Vec2 { 90, 132 } * layout.scale).command == MakerCommand::ShowMeshDecorations);
    const std::array decorations {
        Puzzle::Decoration { .model = std::string(TileDecorations::catalog[0].model) },
        Puzzle::Decoration { .model = "Lamp", .pointLight = Puzzle::Decoration::PointLight {} },
        Puzzle::Decoration { .model = "Statue", .position = { 0, 0, 3 } },
    };
    state.panel = MakerPanel::MeshDecorations;
    state.layerLocked = true;
    state.meshDecorations = { .decorations = decorations, .selected = 1, .model = "Lamp" };
    auto action = click(layout.palette.position + Vec2 { 85, 54 } * layout.scale);
    CHECK(action.command == MakerCommand::MeshDecoration && action.mesh.command == Command::BrowseModels);
    std::array<bool, static_cast<std::size_t>(Field::ShadowOpacity) + 1> fields {};
    std::array<bool, static_cast<std::size_t>(Command::Delete) + 1> commands {};
    commands[static_cast<std::size_t>(action.mesh.command)] = true;
    for (const auto mode : { Mode::Translate, Mode::Rotate, Mode::Scale }) {
        state.meshDecorations.gizmo = mode;
        for (int i = 0; i < 120; ++i) {
            action = draw({}, { .next = true, .activate = true });
            if (action.command != MakerCommand::MeshDecoration) continue;
            const auto& mesh = action.mesh;
            commands[static_cast<std::size_t>(mesh.command)] = true;
            if (mesh.command == Command::EditValue) fields[static_cast<std::size_t>(mesh.field)] = true;
            if (mesh.command == Command::SetValue) {
                const auto& info = makerMeshFieldInfo(mesh.field);
                CHECK(mesh.value >= info.minimum && mesh.value <= info.maximum);
                CHECK(mesh.value != makerMeshFieldValue(decorations[1], mesh.field));
            }
            if (mesh.command == Command::Select) {
                CHECK(mesh.index == 1); // Tile decorations and meshes on other locked layers are hidden.
                break;
            }
        }
    }
    CHECK(std::ranges::all_of(fields, std::identity {}));
    CHECK(std::ranges::all_of(commands, std::identity {}));
    view.beginDraftDialog(MakerDraftDialogMode::MeshModel);
    const std::vector<std::string> models { "Lamp", "Statue" };
    CHECK(view.focusDraftSearch());
    view.activeDraftNameEdit()->setText("stat");
    ui.beginFrame(viewport, {});
    const auto choice = view.drawDraftDialog(ui, viewport, layout.scale,
        { .mode = MakerDraftDialogMode::MeshModel, .names = models },
        { .navigation = { .activate = true } });
    ui.endFrame();
    CHECK(choice.command == MakerDraftDialogAction::Command::Submit && choice.name == "Statue");
    view.beginDraftDialog(MakerDraftDialogMode::MeshValue, "1");
    view.activeDraftNameEdit()->setText("1.875");
    CHECK(view.submitDraftName().name == "1.875");
}

void testEditPlacedTileDecorations(const FontAtlas& font)
{
    TEST("makerEditPlacedTileDecorations");
    using Command = MakerMeshDecorationAction::Command;
    constexpr Vec2 viewport { 640, 480 };
    const auto layout = MakerView::layout(viewport);
    UiContext ui(font);
    MakerView view;
    MakerViewState state;
    const auto draw = [&](UiPointerInput pointer = {}, UiNavigation navigation = {}) {
        ui.beginFrame(viewport, pointer);
        const auto action = view.draw(ui, layout, state, { .navigation = navigation });
        ui.endFrame();
        return action;
    };
    const auto clickRow = [&](float y) {
        const auto at = layout.palette.position + Vec2 { 70, y } * layout.scale;
        return draw({ .position = at, .pressedAt = at, .releasedAt = at });
    };
    (void)draw();
    CHECK(view.focusTileSearch());
    view.activeTextEdit()->setText("edit placed decorations");
    (void)draw();
    CHECK(clickRow(132).command == MakerCommand::EditTileDecorations);

    const std::array decorations {
        Puzzle::Decoration { .model = "Lamp" },
        Puzzle::Decoration { .model = std::string(TileDecorations::modelName({ .style = TileDecorations::Style::Leaves })) },
        Puzzle::Decoration { .model = std::string(TileDecorations::fencePostModels[0]), .position = { 0, 0, 3 } },
        Puzzle::Decoration { .model = std::string(TileDecorations::fencePostModels[1]) },
        Puzzle::Decoration { .model = std::string(TileDecorations::modelName({ .style = TileDecorations::Style::Fence })) },
    };
    state.panel = MakerPanel::TileDecorations;
    state.layerLocked = true;
    state.meshDecorations = { .decorations = decorations, .model = "Lamp" };
    float y = 78;
    for (const std::size_t index : { 1U, 3U, 4U }) {
        const auto action = clickRow(y);
        CHECK(action.command == MakerCommand::MeshDecoration && action.mesh.command == Command::Select);
        CHECK(action.mesh.index == index);
        y += 35;
    }

    state.meshDecorations.selected = 3;
    state.meshDecorations.gizmo = DecorationGizmo::Mode::Scale;
    (void)draw();
    const auto first = draw({}, { .activate = true });
    CHECK(first.command == MakerCommand::MeshDecoration && first.mesh.command == Command::SetGizmo);
    std::array<bool, static_cast<std::size_t>(Command::Delete) + 1> commands {};
    bool sawScaleX = false;
    for (int i = 0; i < 80; ++i) {
        const auto action = draw({}, { .next = true, .activate = true });
        if (action.command != MakerCommand::MeshDecoration) continue;
        commands[static_cast<std::size_t>(action.mesh.command)] = true;
        if (action.mesh.command == Command::EditValue && action.mesh.field == MakerMeshField::ScaleX) sawScaleX = true;
        if (action.mesh.command == Command::Select) break;
    }
    CHECK(!commands[static_cast<std::size_t>(Command::BrowseModels)]);
    CHECK(!commands[static_cast<std::size_t>(Command::TogglePlacement)]);
    CHECK(commands[static_cast<std::size_t>(Command::ToggleScaleLock)] && sawScaleX);
    CHECK(commands[static_cast<std::size_t>(Command::Duplicate)]);
    CHECK(commands[static_cast<std::size_t>(Command::ToggleLight)]);
}

void testMakerProblems(const FontAtlas& font)
{
    TEST("makerProblems");
    constexpr Vec2 viewport { 640.0f, 480.0f };
    const MakerLayout layout = MakerView::layout(viewport);
    UiContext ui(font);
    MakerView view;
    MakerViewState state;
    const auto draw = [&](UiPointerInput pointer = {}, MakerViewInput input = {}) {
        ui.beginFrame(viewport, pointer);
        const auto action = view.draw(ui, layout, state, input);
        ui.endFrame();
        return action;
    };
    const auto click = [&](Vec2 at, bool interactive = true) {
        return draw({ .position = at, .pressedAt = at, .releasedAt = at }, { .interactive = interactive });
    };
    CHECK(click({ 182.0f, 414.0f }).command == MakerCommand::ShowProblems);
    state.panel = MakerPanel::Problems;
    const Vec2 firstRow = layout.palette.position + Vec2 { 80.0f, 60.0f };
    CHECK(click(firstRow).command == MakerCommand::None);
    CHECK(!view.focusTileSearch());

    using Kind = MakerSession::ProblemKind;
    std::array<MakerSession::Problem, 12> problems;
    std::ranges::fill(problems, MakerSession::Problem {
        Kind::UnpairedPortal, 2, GridPosition3 { 4, 3, 1 }, "Portal has no partner.",
    });
    problems.front() = { Kind::MissingPlayerStart, 1, {}, "Place a Lorekeeper to set the player start." };
    problems.back() = { Kind::BrokenPuzzleSelector, 6, GridPosition3 { 9, 7, 0 }, "Puzzle Selector has no assigned puzzle." };
    state.problems = problems;
    state.linkInspector = MakerLinkInspector {};
    const Vec2 marker = layout.board.position + Vec2 { 150.0f, 140.0f };
    state.problemMarker = marker;
    const auto first = click(firstRow);
    CHECK(first.command == MakerCommand::JumpToProblem && first.problem == 0);
    CHECK(std::ranges::any_of(ui.drawData().commands, [&](const UiDrawCommand& command) {
        return command.kind == UiDrawKind::Solid && command.clip == layout.board &&
            command.rect.position + command.rect.size * 0.5f == marker;
    }));
    CHECK(click(firstRow, false).command == MakerCommand::None);
    for (std::size_t index = 1; index < 9; ++index) {
        const auto keyboard = draw({}, { .navigation = { .next = true, .activate = true } });
        CHECK(keyboard.command == MakerCommand::JumpToProblem && keyboard.problem == index);
    }
    (void)draw({ .position = firstRow }, { .wheelY = -20.0f, .wheelPosition = firstRow });
    const auto last = click({ firstRow.x, 370.0f });
    CHECK(last.command == MakerCommand::JumpToProblem && last.problem == problems.size() - 1);
    state.problems = {};
    CHECK(click(firstRow).command == MakerCommand::None);
}

void testMakerViewportAndOverworldMapControls(const FontAtlas& font)
{
    TEST("makerViewportAndOverworldMapControls");
    constexpr Vec2 viewport { 800.0f, 700.0f };
    const MakerLayout layout = MakerView::layout(viewport);
    UiContext ui(font);
    MakerView view;
    const auto editorClick = [&](Vec2 at, bool overworld = false) {
        ui.beginFrame(viewport, { .position = at, .pressedAt = at, .releasedAt = at });
        const auto action = view.draw(ui, layout, { .overworld = overworld });
        ui.endFrame();
        return action.command;
    };
    CHECK(editorClick(layout.board.position + Vec2 { 50.0f, 24.0f }) == MakerCommand::ToggleTopDown);
    CHECK(editorClick(layout.board.position + Vec2 { 170.0f, 24.0f }) == MakerCommand::FrameSelection);
    CHECK(editorClick(layout.board.position + Vec2 { 308.0f, 24.0f }) == MakerCommand::ToggleBoardCursor);
    CHECK(editorClick(layout.footer.position + Vec2 { 100.0f, 17.0f }) == MakerCommand::None);
    CHECK(editorClick(layout.footer.position + Vec2 { 100.0f, 17.0f }, true) == MakerCommand::OverworldMap);

    using Command = MakerOverworldMapAction::Command;
    std::array screens {
        OverworldScreenSpec { .id = 1, .slot = { 0, 0 } },
        OverworldScreenSpec { .id = 2, .slot = { 1, 0 } },
    };
    MakerOverworldMapState state { .screens = screens, .activeScreen = 1, .canUndo = true, .canRedo = true };
    const auto click = [&](Vec2 at) {
        ui.beginFrame(viewport, { .position = at, .pressedAt = at, .releasedAt = at });
        const auto action = view.drawOverworldMap(ui, viewport, 1.0f, state);
        ui.endFrame();
        return action;
    };
    constexpr Vec2 first { 366.0f, 355.0f };
    constexpr Vec2 second { 434.0f, 355.0f };
    constexpr Vec2 empty { 502.0f, 355.0f };
    constexpr Vec2 move { 96.0f, 626.0f };
    constexpr Vec2 remove { 238.0f, 626.0f };
    constexpr Vec2 confirm { 538.0f, 408.0f };
    view.beginOverworldMap();
    CHECK(click(empty).command == Command::None);
    const auto jump = click(second);
    CHECK(jump.command == Command::Jump && jump.screen == 2);
    state.activeScreen = jump.screen;
    CHECK(click(move).command == Command::None);
    CHECK(click(first).command == Command::None);
    const auto changed = click(empty);
    CHECK((changed.command == Command::Move && changed.screen == 2 && changed.slot == OverworldSlot { 2, 0 }));
    screens[1].slot = changed.slot;
    CHECK(click({ 380.0f, 626.0f }).command == Command::Undo);
    CHECK(click({ 522.0f, 626.0f }).command == Command::Redo);
    CHECK(click(move).command == Command::None);
    CHECK(view.cancelOverworldMapAction());
    CHECK(!view.cancelOverworldMapAction());
    CHECK(click(remove).command == Command::None);
    CHECK(click(first).command == Command::None);
    const auto deleted = click(confirm);
    CHECK(deleted.command == Command::Delete && deleted.screen == 2);
    state.screens = std::span(screens).first(1);
    state.activeScreen = 1;
    CHECK(click(remove).command == Command::None);
    CHECK(!view.cancelOverworldMapAction());
    CHECK(click({ 710.0f, 68.0f }).command == Command::Close);
}

void testSolutionTimeline(const FontAtlas& font)
{
    TEST("the timeline of a solution reaches every move at any size");
    UiContext ui(font);
    MakerView view;
    const std::string moves(300, 'R');
    for (const Vec2 viewport : { Vec2 { 1920.0f, 1080.0f }, Vec2 { 1280.0f, 720.0f }, Vec2 { 480.0f, 600.0f } }) {
        const auto layout = MakerView::playtestLayout(viewport, 1.0f, true);
        CHECK(layout.board.position.y + layout.board.size.y == layout.footer.position.y);
        CHECK(layout.footer.position.y + layout.footer.size.y == viewport.y);
        CHECK(layout.board.size.y > 300.0f);
        for (const std::size_t count : { std::size_t { 1 }, std::size_t { 76 }, moves.size() }) {
            MakerTimeline timeline { .moves = std::string_view(moves).substr(0, count) };
            const auto draw = [&](UiPointerInput pointer) {
                ui.beginFrame(viewport, pointer);
                const auto action = view.drawPlaytest(ui, layout, { .timeline = timeline });
                ui.endFrame();
                CHECK(std::ranges::all_of(ui.drawData().commands, [&](const UiDrawCommand& command) {
                    return !intersects(command.rect, layout.board) ||
                        (command.clip && !intersects(*command.clip, layout.board));
                }));
                return action;
            };
            const auto click = [&](Vec2 at) {
                return draw({ .position = at, .pressedAt = at, .releasedAt = at });
            };
            // Pressed in the middle and dragged beyond both ends, over every
            // move in turn.
            const Vec2 middle { viewport.x * 0.5f, layout.footer.position.y + 25.0f };
            (void)draw({ .position = middle, .down = true, .pressedAt = middle });
            const auto drag = [&](float x) {
                const auto action = draw({ .position = { x, 5.0f }, .down = true });
                if (action.command == MakerCommand::ShowSolutionMove) timeline.made = action.made;
                return timeline.made;
            };
            CHECK(drag(-50.0f) == 0);
            std::size_t last = 0;
            for (float x = 0.0f; x < viewport.x; x += viewport.x / 480.0f) {
                const std::size_t made = drag(x);
                CHECK(made == last || made == last + 1);
                last = made;
            }
            CHECK(last == count);
            const Vec2 away { 5.0f, 300.0f };
            CHECK(draw({ .position = away, .releasedAt = away }).made == 0);
            CHECK(draw({ .position = away }).command == MakerCommand::None);

            const auto button = [&](int index) {
                return click({ viewport.x * 0.5f + static_cast<float>(index - 2) * 50.0f,
                                 layout.footer.position.y + 63.0f }).command;
            };
            timeline.made = 0;
            CHECK(button(0) == MakerCommand::None && button(1) == MakerCommand::None);
            CHECK(button(2) == MakerCommand::PlayOrPauseSolution);
            CHECK(button(3) == MakerCommand::StepSolutionForward && button(4) == MakerCommand::ShowSolutionEnd);
            timeline.made = count;
            CHECK(button(0) == MakerCommand::ShowSolutionStart && button(1) == MakerCommand::StepSolutionBack);
            CHECK(button(3) == MakerCommand::None && button(4) == MakerCommand::None);
        }
    }
}

void testPlaySolutionButton(const FontAtlas& font)
{
    TEST("the toolbar has room for Play Solution where there is a solution to play");
    UiContext ui(font);
    MakerView view;
    // One row, two rows, two rows with nothing to spare, and a menu.
    for (const float width : { 1920.0f, 1410.0f, 1409.0f, 762.0f, 480.0f }) {
        const Vec2 viewport { width, 700.0f };
        for (const bool shown : { true, false }) {
            const auto layout = MakerView::layout(viewport, 1.0f, shown);
            const auto click = [&](Vec2 at) {
                ui.beginFrame(viewport, { .position = at, .pressedAt = at, .releasedAt = at });
                const auto action = view.draw(ui, layout, {}, { .interactive = true });
                ui.endFrame();
                return action.command;
            };
            const auto has = [&](MakerCommand command, UiRect area) {
                for (float y = area.position.y + 6.0f; y < area.position.y + area.size.y; y += 12.0f) {
                    for (float x = area.position.x + 6.0f; x < area.position.x + area.size.x; x += 12.0f) {
                        if (click({ x, y }) == command) return true;
                    }
                }
                return false;
            };
            if (width >= 762.0f) {
                CHECK(has(MakerCommand::PlaySolution, layout.toolbar) == shown);
                for (const auto command : { MakerCommand::NewDraft, MakerCommand::Save, MakerCommand::Load,
                         MakerCommand::TestPlay, MakerCommand::Campaigns, MakerCommand::Erase, MakerCommand::ResizeBoard })
                    CHECK(has(command, layout.toolbar));
                continue;
            }
            bool listed = false;
            for (float y = 60.0f; y < viewport.y && !listed; y += 12.0f) {
                if (!view.toolbarOverflowOpen()) (void)click({ 264.0f, 31.0f });
                CHECK(view.toolbarOverflowOpen());
                listed = click({ 230.0f, y }) == MakerCommand::PlaySolution;
            }
            CHECK(listed == shown);
            (void)view.closeToolbarOverflow();
        }
    }
}

void testMakerToolbarOverflow(const FontAtlas& font)
{
    TEST("makerToolbarOverflowOwnsInputAndRevealsCommands");
    constexpr Vec2 viewport { 480.0f, 360.0f };
    const auto layout = MakerView::layout(viewport);
    UiContext ui(font);
    MakerView view;
    const auto click = [&](Vec2 at, bool interactive = true) {
        ui.beginFrame(viewport, { .position = at, .pressedAt = at, .releasedAt = at });
        const auto action = view.draw(ui, layout, { .layerCount = 2 }, { .interactive = interactive });
        const bool boardClick = ui.clicked(layout.board);
        ui.endFrame();
        return std::pair { action, boardClick };
    };
    constexpr Vec2 more { 264.0f, 31.0f };
    CHECK(click({ 190.0f, 31.0f }).first.command == MakerCommand::TestPlay);
    CHECK(click(more, false).first.command == MakerCommand::None && !view.toolbarOverflowOpen());
    CHECK(click(more).first.command == MakerCommand::None && view.toolbarOverflowOpen());
    CHECK(click({ 230.0f, 77.0f }).first.command == MakerCommand::None && view.toolbarOverflowOpen());
    CHECK(click({ 230.0f, 145.0f }).first.command == MakerCommand::Camera && !view.toolbarOverflowOpen());
    CHECK(click(more).first.command == MakerCommand::None && view.toolbarOverflowOpen());
    const auto outside = click({ 465.0f, 210.0f });
    CHECK(outside.first.command == MakerCommand::None && !outside.first.tile && !outside.second);
    CHECK(!view.toolbarOverflowOpen());
    CHECK(click(more).first.command == MakerCommand::None && view.closeToolbarOverflow());
    CHECK(!view.closeToolbarOverflow());

    constexpr Vec2 narrow { 360.0f, 240.0f };
    const auto narrowLayout = MakerView::layout(narrow);
    MakerViewState narrowState;
    const auto navigate = [&](UiPointerInput pointer, UiNavigation navigation = {}) {
        ui.beginFrame(narrow, pointer);
        const auto action = view.draw(ui, narrowLayout, narrowState, { .navigation = navigation });
        ui.endFrame();
        return action.command;
    };
    constexpr Vec2 narrowMore { 184.0f, 31.0f };
    CHECK(navigate({ .position = narrowMore, .pressedAt = narrowMore, .releasedAt = narrowMore }) == MakerCommand::None);
    CHECK(view.toolbarOverflowOpen());
    CHECK(navigate({}) == MakerCommand::None);
    for (int i = 0; i < 7; ++i) CHECK(navigate({}, { .next = true }) == MakerCommand::None);
    CHECK(navigate({}, { .activate = true }) == MakerCommand::ToggleBoardCursor);
    CHECK(!view.toolbarOverflowOpen());
    CHECK(
        navigate({ .position = narrowMore,
                   .pressedAt = narrowMore,
                   .releasedAt = narrowMore }) == MakerCommand::None);
    CHECK(navigate({}) == MakerCommand::None);
    for (int i = 0; i < 8; ++i)
        CHECK(navigate({}, { .next = true }) == MakerCommand::None);
    CHECK(navigate({}, { .activate = true }) == MakerCommand::Campaigns);
    CHECK(!view.toolbarOverflowOpen());
    narrowState.overworld = true;
    // The overworld's own controls are at the end.
    for (const auto& [back, command] :
         { std::pair { 2, MakerCommand::TileUsage },
           std::pair { 3, MakerCommand::ToggleOverworldScreenBoundaries } }) {
        CHECK(navigate({ .position = narrowMore,
                         .pressedAt = narrowMore,
                         .releasedAt = narrowMore }) == MakerCommand::None);
        CHECK(navigate({}) == MakerCommand::None);
        for (int i = 0; i < back; ++i)
            CHECK(navigate({}, { .previous = true }) == MakerCommand::None);
        CHECK(navigate({}, { .activate = true }) == command);
        CHECK(!view.toolbarOverflowOpen());
    }
}

void testOverworldItemDialogs(const FontAtlas& font)
{
    TEST("makerOverworldItemDialogs");
    using Command = MakerDraftDialogAction::Command;
    constexpr auto selector = MakerDraftDialogMode::SelectorTarget;
    constexpr auto lectern = MakerDraftDialogMode::LecternText;
    constexpr Vec2 viewport { 800.0f, 600.0f };
    const std::array names { std::string("Clockwork Hall"), std::string("Moonlit Rails"),
        std::string("Rail Bridge") };
    UiContext ui(font);
    MakerView view;
    const auto accept = [&](MakerDraftDialogMode mode, std::string_view current = {}) {
        ui.beginFrame(viewport, UiPointerInput {});
        const auto result = view.drawDraftDialog(ui, viewport, 1.0f,
            { .mode = mode, .names = names, .pendingName = current },
            { .navigation = { .activate = true } });
        ui.endFrame();
        return result;
    };
    view.beginDraftDialog(selector, names[2]);
    const auto target = accept(selector);
    CHECK(target.command == Command::Submit && target.name == names[2]);
    view.beginDraftDialog(selector);
    const auto currentTarget = accept(selector, names[1]);
    CHECK(currentTarget.command == Command::Submit && currentTarget.name == names[1]);
    view.beginDraftDialog(selector);
    ui.beginFrame(viewport, UiPointerInput {});
    const auto missing = view.drawDraftDialog(ui, viewport, 1.0f,
        { .mode = selector, .names = names, .pendingName = names[0], .missingSelectorTarget = true },
        { .navigation = { .activate = true }, .pickerRowActionStep = 1 });
    ui.endFrame();
    CHECK(missing.command == Command::Submit && missing.name.empty());
    view.beginDraftDialog(selector, names[0]);
    ui.beginFrame(viewport, UiPointerInput {});
    const auto detach = view.drawDraftDialog(ui, viewport, 1.0f,
        { .mode = selector, .names = names, .pendingName = names[0] },
        { .navigation = { .previous = true, .activate = true } });
    ui.endFrame();
    CHECK(detach.command == Command::Submit && detach.name.empty());
    view.beginDraftDialog(selector);
    auto* search = view.activeDraftNameEdit();
    CHECK(search != nullptr);
    if (search) {
        search->setText("rAiLs moon");
        const auto filtered = accept(selector);
        CHECK(filtered.command == Command::Submit && filtered.name == names[1]);
        search->setText("no matching puzzle");
        CHECK(accept(selector).command == Command::None);
    }

    view.beginDraftDialog(lectern, R"(First line\nSecond line)");
    CHECK(view.draftNameFocused());
    const auto initial = accept(lectern);
    CHECK(initial.command == Command::Submit && initial.name == R"(First line\nSecond line)");
    auto* edit = view.activeDraftNameEdit();
    CHECK(edit != nullptr);
    if (!edit) return;
    edit->setText("");
    const auto cleared = view.submitDraftName();
    CHECK(cleared.command == Command::Submit && cleared.name.empty());
}

// The help, tile guide and palette tables are built before a language is
// chosen, so they must look their text up when it is read.
void testMakerTextFollowsLanguage()
{
    TEST("maker language");
    std::vector<LanguageCatalog> languages;
    languages.push_back(pseudoLanguageCatalog());
    localization::installLanguages(std::move(languages));

    const std::string section(std::string_view(makerHelp::sections[0].title));
    const std::string action(std::string_view(makerHelp::boardRows[0].action));
    const std::string ground(makerTileGuide::forTile(TileType::Ground).description);
    const std::string rock(makerTileGuide::name(TileType::Rock));
    const auto* conveyor = editorTilePalette::groupFor(TileType::ConveyorUp);
    CHECK(conveyor != nullptr);
    if (conveyor == nullptr) return;
    CHECK(!section.empty() && !action.empty() && !ground.empty() && !rock.empty());
    CHECK(editorTilePalette::localizedName(*conveyor) == conveyor->name);
    CHECK(makerTileGuide::puzzleSelectorName() == "Puzzle Selector");
    {
        const localization::ScopedLanguage language(pseudoLanguageTag);
        CHECK(std::string_view(makerHelp::sections[0].title) != section);
        CHECK(std::string_view(makerHelp::boardRows[0].action) != action);
        CHECK(makerTileGuide::forTile(TileType::Ground).description != ground);
        CHECK(makerTileGuide::name(TileType::Rock) != rock);
        CHECK(makerTileGuide::puzzleSelectorName() != "Puzzle Selector");
        CHECK(makerTileGuide::puzzleSelector().description !=
            makerTileGuide::puzzleSelector().aliases);
        // A group's name identifies it to tools, so only its label changes.
        CHECK(conveyor->name == "Conveyor");
        CHECK(editorTilePalette::localizedName(*conveyor) != conveyor->name);
        CHECK(makerPaletteVariants::tileFamilyLabel(TileType::ConveyorUp) ==
            editorTilePalette::localizedName(*conveyor));
    }
    CHECK(std::string_view(makerHelp::sections[0].title) == section);
    CHECK(makerTileGuide::name(TileType::Rock) == rock);
    localization::installLanguages({});
}

} // namespace

int main()
{
    const auto font = sokoban::FontAtlas::loadDefault(
        std::filesystem::path(SOKOBAN_TEST_ASSET_DIR));
    testMakerTextFollowsLanguage();
    testBoardStaysOpen(font);
    testPalettePointerOwnership(font);
    testDisplayScale(font);
    testContiguousPaletteRows(font);
    testMakerButtonFeedback(font);
    testPlaytestControls(font);
    testMakerOptionsButton(font);
    testHelpDialog(font);
    testCameraDialog(font);
    testPaletteSearchFiltersWithinGroups(font);
    testDecorationPalette(font);
    testPaletteVariationMenus(font);
    testCompactVariationMenuScrolling(font);
    testBeamColorMenuFitsEverySwatch(font);
    testPaletteVariantCatalog();
    testRotationOnlyTileHasNoSubmenu(font);
    testPaletteGroupCollapse(font);
    testPaletteSelectsDistinctObjectsAndRotators(font);
    testPaletteThumbnailsAndBoardGuide(font);
    testCompactTileGuideSlide(font);
    testPaletteKeyboardRevealsRows(font);
    testPaletteSearchPressOwnsGesture(font);
    testDraftSaveDialog(font);
    testDraftLoadDialog(font);
    testDraftRowActionsAndRecoveryDialogs(font);
    testCampaignManagementOnSmallViewport(font);
    testSelectorBrowsesSharedPuzzleTabs(font);
    testLoadShowsPuzzleNumbers(font);
    testDoubleClickLoadsOnlyTheSamePuzzle(font);
    testPuzzleTileFilter(font);
    testNewDraftDialog(font);
    testNewCampaignScreenDimensions(font);
    testResizeBoardDialog(font);
    testLinkInspectorNativeControls(font);
    testLinkLayerControls(font);
    testElevatorPlacementWithHiddenShaft(font);
    testKeyboardElevatorPlacement(font);
    testOverworldMakerControls(font);
    testMakerAreaToolControls(font);
    testMakerLayersAndProperties(font);
    testTilePropertyChoices(font);
    testBulkVariationPaletteActions(font);
    testMakerGroundPaint(font);
    testMakerMeshDecorations(font);
    testEditPlacedTileDecorations(font);
    testMakerProblems(font);
    testMakerViewportAndOverworldMapControls(font);
    testPlaySolutionButton(font);
    testSolutionTimeline(font);
    testMakerToolbarOverflow(font);
    testOverworldItemDialogs(font);
    std::cout << "MakerViewTests: " << checks - failures << " of " << checks
              << " checks passed\n";
    return failures != 0 ? 1 : 0;
}
