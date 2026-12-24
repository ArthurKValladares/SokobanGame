#include "engine/ui/MakerViewParts.hpp"

#include "engine/ArenaText.hpp"
#include "engine/ArenaVector.hpp"
#include "engine/text/CommonText.hpp"
#include "engine/ui/MakerHelp.hpp"
#include "engine/ui/UiControls.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace sokoban {

using namespace makerView;

namespace {

struct HelpLine {
    std::string_view text;
    Vec2 offset;
    float size;
    Vec4 color;
    TextLayoutPurpose purpose = TextLayoutPurpose::Display;
};

// The help page as lines of text, wrapped to a width.
class HelpPage {
public:
    static constexpr float lineHeight = 1.25f;

    HelpPage(
        UiContext& ui,
        float width,
        float scale,
        const InputBindings& bindings)
        : lines(ui.frameArena(), 256)
        , ui_(ui)
        , width_(width)
        , scale_(scale)
        , height_(3.0f * scale)
    {
        for (const auto& section : makerHelp::sections) {
            add(section.title,
                20.0f * scale,
                accentInk,
                TextLayoutPurpose::Heading);
            height_ += 8.0f * scale;
            for (const auto& row : section.rows) {
                addRow(
                    row.action,
                    makerHelp::shortcutLabel(ui.frameArena(), row, bindings),
                    row.detail);
            }
            height_ += 11.0f * scale;
        }
    }

    [[nodiscard]] float height() const { return height_; }

    ArenaVector<HelpLine> lines;

private:
    void add(
        std::string_view text,
        float size,
        Vec4 color,
        TextLayoutPurpose purpose = TextLayoutPurpose::Display)
    {
        const auto addLine = [&](std::string_view line) {
            lines.push_back({ line, { 0.0f, height_ }, size, color, purpose });
            height_ += size * lineHeight;
        };
        if (ui_.layoutText(text, size, purpose).extent.x <= width_) {
            addLine(text);
            return;
        }
        for (const auto& line : ui_.wrapText(text, width_, size, purpose))
            addLine(line);
    }
    // The shortcut goes at the end of the action's line if there is room.
    void addRow(
        std::string_view action,
        std::string_view shortcut,
        std::string_view detail)
    {
        const float actionSize = 17.0f * scale_;
        const float detailSize = 15.0f * scale_;
        const float top = height_;
        add(action, actionSize, ink);
        if (!shortcut.empty()) {
            const float keyWidth = ui_.measureText(shortcut, detailSize).x;
            if (ui_.measureText(action, actionSize).x + keyWidth +
                    16.0f * scale_ <=
                width_) {
                lines.push_back({ shortcut,
                                  { width_ - keyWidth, top + scale_ },
                                  detailSize,
                                  accentInk });
            } else {
                add(shortcut, detailSize, accentInk);
            }
        }
        add(detail, detailSize, mutedInk);
        height_ += 10.0f * scale_;
    }

    UiContext& ui_;
    float width_;
    float scale_;
    float height_;
};

} // namespace

void MakerView::beginHelp()
{
    helpScroll_ = {};
}

bool MakerView::drawHelp(
    UiContext& ui,
    Vec2 viewport,
    float scale,
    const InputBindings& bindings,
    const MakerViewInput& input)
{
    const UiContext::PlainStyle plain(ui);
    const float inset = 18.0f * scale;
    const Vec2 panelSize {
        std::max(
            0.0f, std::min(704.0f * scale, viewport.x - 2.0f * margin * scale)),
        std::max(
            0.0f, std::min(620.0f * scale, viewport.y - 2.0f * margin * scale)),
    };
    const UiRect panel { (viewport - panelSize) * 0.5f, panelSize };
    const float headerHeight = 56.0f * scale;
    const float right = panel.position.x + panel.size.x - inset;
    const float trackWidth = 10.0f * scale;
    const UiRect body {
        panel.position + Vec2 { inset, headerHeight + 10.0f * scale },
        { std::max(
              0.0f, panel.size.x - 2.0f * inset - trackWidth - 8.0f * scale),
          std::max(0.0f, panel.size.y - headerHeight - 10.0f * scale - inset) },
    };
    const UiRect scrollbar { { right - trackWidth, body.position.y },
                             { trackWidth, body.size.y } };
    const float closeWidth =
        std::clamp(panel.size.x - 2.0f * inset, 0.0f, 74.0f * scale);
    const UiRect closeButton {
        { right - closeWidth, panel.position.y + 11.0f * scale },
        { closeWidth, 34.0f * scale },
    };
    const UiContext::Popup popup(ui, UiPopup::MakerHelp);
    ui.rect({ {}, viewport }, uiTheme::veil);
    ui.panel(panel, UiPanelPattern::Diamonds);
    ui.pushClip(panel);
    ui.divider({ { panel.position.x, panel.position.y + headerHeight },
                 { panel.size.x, scale } });
    ui.pushClip({ panel.position + Vec2 { inset, 0.0f },
                  { std::max(
                        0.0f,
                        panel.size.x - 2.0f * inset - closeButton.size.x -
                            8.0f * scale),
                    headerHeight } });
    ui.heading(
        panel.position + Vec2 { inset, 13.0f * scale },
        tr(MakerText::MakerHelp),
        ink,
        25.0f * scale);
    ui.popClip();

    float height = 3.0f * scale;
    std::optional<HelpPage> page;
    if (body.size.x > 0.0f && body.size.y > 0.0f)
        height = page.emplace(ui, body.size.x, scale, bindings).height();
    helpScroll_.setExtents(body.size.y / scale, height / scale);
    helpScroll_.scrollWheel(
        ui,
        { body.position, { right - body.position.x, body.size.y } },
        input.wheelY,
        input.wheelPosition);
    const int scrollDirection = static_cast<int>(input.navigation.next) -
        static_cast<int>(input.navigation.previous);
    helpScroll_.scrollBy(46.0f * static_cast<float>(scrollDirection));
    helpScroll_.drawScrollbar(ui, "maker.help.scroll", scrollbar);
    if (page) {
        const float scroll = helpScroll_.offset() * scale;
        ui.pushClip(body);
        for (const auto& line : page->lines) {
            const float top = line.offset.y - scroll;
            if (top >= body.size.y ||
                top + line.size * HelpPage::lineHeight <= 0.0f)
                continue;
            ui.drawTextLayout(
                body.position + Vec2 { line.offset.x, top },
                ui.layoutText(line.text, line.size, line.purpose),
                line.color,
                line.size);
        }
        ui.popClip();
    }
    constexpr UiControlId closeId = 1;
    const std::array regions { UiControlRegion { closeId, closeButton } };
    const auto interaction = ui.resolveControls(
        tr(MakerText::MakerHelp),
        regions,
        closeId,
        { .activate = input.navigation.activate && !ui.mousePressPosition() });
    const bool close = uiControls::button(
        ui,
        interaction,
        closeId,
        closeButton,
        tr(MakerText::Close),
        uiControls::ButtonTone::Normal,
        0.76f * scale);
    ui.popClip();
    return close;
}

void MakerView::beginCameraDialog()
{
    cameraDialogFocus_ = 0;
}

MakerCameraDialogAction MakerView::drawCameraDialog(
    UiContext& ui,
    const MakerLayout& layout,
    const MakerCameraDialogState& state,
    const MakerViewInput& input)
{
    const UiContext::PlainStyle plain(ui);
    using Command = MakerCameraDialogAction::Command;
    MakerCameraDialogAction action { .angles = state.angles, .zoom = state.zoom };
    const UiRect panel = layout.palette;
    // The zoom has its own block between the angles and the detached camera.
    const float zoomHeight = state.canZoom ? 131.0f : 0.0f;
    const float scale = std::min({ layout.scale, panel.size.x / 190.0f,
        panel.size.y / (350.0f + zoomHeight) });
    if (scale <= 0.0f) return action;

    const float inset = 12.0f * scale;
    const float width = panel.size.x - 2.0f * inset;
    const float gap = 6.0f * scale;
    const float half = (width - gap) * 0.5f;
    const Vec2 content = panel.position + Vec2 { inset, 0.0f };
    const auto position = [&](float y) {
        return content + Vec2 { 0.0f, y * scale };
    };
    const auto bounds =
        [&](float offset, float y, float buttonWidth, float height) {
            return UiRect { position(y) + Vec2 { offset, 0.0f },
                            { buttonWidth, height * scale } };
        };
    const UiContext::Popup popup(ui, UiPopup::MakerCamera);
    ui.panel(panel, UiPanelPattern::Lattice);
    ui.pushClip(panel);
    drawFittedHeading(
        ui,
        position(12.0f),
        tr(MakerText::BoardCamera),
        ink,
        24.0f * scale,
        width);
    ui.divider({ position(45.0f), { width, scale } });

    constexpr UiControlId tiltMinus = 1;
    constexpr UiControlId tiltPlus = 2;
    constexpr UiControlId rotationMinus = 3;
    constexpr UiControlId rotationPlus = 4;
    constexpr UiControlId resetAngles = 5;
    constexpr UiControlId detach = 6;
    constexpr UiControlId resetPose = 7;
    constexpr UiControlId cancel = 8;
    constexpr UiControlId apply = 9;
    constexpr UiControlId zoomMinus = 10;
    constexpr UiControlId zoomPlus = 11;
    constexpr UiControlId automaticZoom = 12;
    constexpr UiControlId fixedZoom = 13;
    constexpr UiControlId fitSelection = 14;
    constexpr float tiltY = 74.0f;
    constexpr float rotateY = 119.0f;
    constexpr float zoomY = 219.0f;
    const float detachY = 199.0f + zoomHeight;
    const float confirmY = 309.0f + zoomHeight;
    const float stepWidth = 28.0f * scale;
    const bool canEdit = !state.detached && !state.mouseCaptured;
    CameraAngles angles = state.angles.value_or(state.defaults);
    bool changed = uiControls::slider(
        ui,
        "maker.camera.tilt",
        bounds(stepWidth + gap, tiltY, width - 2.0f * (stepWidth + gap), 24.0f),
        angles.pitchDegrees,
        0.0f,
        CameraAngles::maximumPitchDegrees,
        false,
        canEdit,
        scale);
    changed |= uiControls::slider(
        ui,
        "maker.camera.rotation",
        bounds(
            stepWidth + gap, rotateY, width - 2.0f * (stepWidth + gap), 24.0f),
        angles.yawDegrees,
        -180.0f,
        180.0f,
        false,
        canEdit,
        scale);

    BoardZoom zoom = state.zoom.value_or(state.automaticZoom);
    float zoomTiles = zoom.framedTiles();
    const auto zoomRange = zoom.tileRange(state.automaticZoom);
    const auto setZoomTiles = [&](float tiles) {
        zoom.setFramedTiles(std::clamp(tiles, zoomRange.least, zoomRange.most));
        action.zoom = zoom;
    };
    if (state.canZoom && uiControls::slider(
            ui,
            "maker.camera.zoom",
            bounds(stepWidth + gap, zoomY, width - 2.0f * (stepWidth + gap), 24.0f),
            zoomTiles,
            zoomRange.least,
            zoomRange.most,
            false,
            canEdit,
            scale)) {
        setZoomTiles(zoomTiles);
    }
    const auto zoomBounds = [&](float offset, float y, float buttonWidth, float height) {
        return state.canZoom ? bounds(offset, y, buttonWidth, height) : UiRect {};
    };
    const bool canZoom = canEdit && state.canZoom;

    struct Control {
        UiControlRegion region;
        std::string_view label;
        // Set for the two choices, of which one is in force.
        std::optional<bool> chosen {};
    };
    const std::array controls {
        Control { { tiltMinus,
                    bounds(0.0f, tiltY, stepWidth, 24.0f),
                    canEdit && angles.pitchDegrees > 0.0f },
                  "-" },
        Control {
            { tiltPlus,
              bounds(width - stepWidth, tiltY, stepWidth, 24.0f),
              canEdit &&
                  angles.pitchDegrees < CameraAngles::maximumPitchDegrees },
            "+" },
        Control { { rotationMinus,
                    bounds(0.0f, rotateY, stepWidth, 24.0f),
                    canEdit && angles.yawDegrees > -180.0f },
                  "-" },
        Control { { rotationPlus,
                    bounds(width - stepWidth, rotateY, stepWidth, 24.0f),
                    canEdit && angles.yawDegrees < 180.0f },
                  "+" },
        Control { { resetAngles,
                    bounds(0.0f, 154.0f, width, 28.0f),
                    canEdit && state.angles.has_value() },
                  tr(MakerText::ResetAngles) },
        Control { { zoomMinus,
                    zoomBounds(0.0f, zoomY, stepWidth, 24.0f),
                    canZoom && zoomTiles > zoomRange.least },
                  "-" },
        Control { { zoomPlus,
                    zoomBounds(width - stepWidth, zoomY, stepWidth, 24.0f),
                    canZoom && zoomTiles < zoomRange.most },
                  "+" },
        Control { { automaticZoom,
                    zoomBounds(0.0f, 252.0f, half, 28.0f),
                    canZoom },
                  tr(MakerText::AutomaticZoom), !action.zoom },
        Control { { fixedZoom,
                    zoomBounds(half + gap, 252.0f, half, 28.0f),
                    canZoom },
                  tr(MakerText::FixedZoom), action.zoom.has_value() },
        Control { { fitSelection,
                    zoomBounds(0.0f, 286.0f, width, 28.0f),
                    canZoom && state.selectionZoom },
                  tr(MakerText::FitZoomToSelection) },
        Control {
            { detach,
              bounds(0.0f, detachY, state.detached ? half : width, 30.0f),
              !state.mouseCaptured && (state.canDetach || state.detached) },
            state.detached ? tr(MakerText::Reattach)
                           : tr(MakerText::DetachCamera) },
        Control { { resetPose,
                    state.detached ? bounds(half + gap, detachY, half, 30.0f)
                                   : UiRect {},
                    state.detached && !state.mouseCaptured },
                  tr(MakerText::ResetView) },
        Control {
            { cancel, bounds(0.0f, confirmY, half, 30.0f), !state.mouseCaptured },
            tr(CommonText::Cancel) },
        Control { { apply,
                    bounds(half + gap, confirmY, half, 30.0f),
                    !state.mouseCaptured },
                  tr(CommonText::Apply) },
    };
    std::array<UiControlRegion, controls.size()> regions;
    std::ranges::transform(controls, regions.begin(), &Control::region);
    const UiInteraction interaction = ui.resolveControls(
        "Maker Camera",
        regions,
        cameraDialogFocus_,
        state.mouseCaptured ? UiNavigation {} : input.navigation);
    cameraDialogFocus_ = interaction.focused;
    for (const auto& [region, label, chosen] : controls) {
        if (region.bounds.size.x <= 0.0f) continue;
        const auto tone = region.id == apply ? uiControls::ButtonTone::Accent : uiControls::ButtonTone::Normal;
        const auto face = uiControls::drawButtonSurface(ui, interaction, region.id,
            region.bounds, { .tone = tone, .selected = chosen.value_or(false),
                .enabled = region.enabled, .choice = chosen.has_value() }, scale);
        const auto labelBounds = uiControls::buttonLabelBounds(region.bounds, scale);
        ui.centeredText(labelBounds, label, face.ink,
            fitLabel(ui, label, 16.0f * scale, labelBounds.size.x));
    }

    const auto activated = interaction.activated;
    constexpr float step = 5.0f;
    const auto stepAngle = [&](float& angle,
                               float minimum,
                               float maximum,
                               UiControlId minus,
                               UiControlId plus) {
        if (activated != minus && activated != plus) return;
        angle = std::clamp(
            angle + (activated == plus ? step : -step), minimum, maximum);
        changed = true;
    };
    stepAngle(
        angles.pitchDegrees,
        0.0f,
        CameraAngles::maximumPitchDegrees,
        tiltMinus,
        tiltPlus);
    stepAngle(angles.yawDegrees, -180.0f, 180.0f, rotationMinus, rotationPlus);
    if (changed) action.angles = angles;
    if (activated == resetAngles) action.angles.reset();
    if (activated == zoomMinus) setZoomTiles(zoom.previousWholeTile());
    if (activated == zoomPlus) setZoomTiles(zoom.nextWholeTile());
    if (activated == automaticZoom) action.zoom.reset();
    if (activated == fixedZoom) action.zoom = zoom;
    if (activated == fitSelection) action.zoom = state.selectionZoom;
    if (activated == detach) action.command = Command::ToggleDetached;
    if (activated == resetPose) action.command = Command::ResetPose;
    if (activated == cancel) action.command = Command::Cancel;
    if (activated == apply) action.command = Command::Apply;

    const auto drawValue = [&](float y, std::string_view label, std::string_view value) {
        ui.text(position(y), label, ink, 16.0f * scale);
        const float labelWidth = ui.measureText(label, 16.0f * scale).x;
        const float size = fitLabel(ui, value, 15.0f * scale, std::max(1.0f, width - labelWidth - gap));
        ui.text(
            position(y) + Vec2 { width - ui.measureText(value, size).x, 0.0f },
            value,
            mutedInk,
            size);
    };
    const auto drawAngle = [&](float y, std::string_view label, float value) {
        char number[24];
        std::snprintf(
            number, sizeof(number), "%.1f\xc2\xb0", static_cast<double>(value));
        drawValue(y, label, number);
    };
    const CameraAngles current = action.angles.value_or(state.defaults);
    drawAngle(54.0f, tr(MakerText::Tilt), current.pitchDegrees);
    drawAngle(99.0f, tr(MakerText::Rotation), current.yawDegrees);
    ui.divider({ position(190.0f), { width, scale } });
    if (state.canZoom) {
        const BoardZoom framed = action.zoom.value_or(state.automaticZoom);
        const auto tiles = [&](float value) {
            char number[16];
            std::snprintf(number, sizeof(number), "%.4g",
                std::round(static_cast<double>(value) * 10.0) / 10.0);
            return joinText(ui.frameArena(), { number });
        };
        drawValue(199.0f, tr(MakerText::BoardZoom), trf(ui.frameArena(), MakerText::BoardZoomTiles,
            { { "width", tiles(framed.framedWidth()) }, { "height", tiles(framed.framedHeight()) } }));
        ui.divider({ position(190.0f + zoomHeight), { width, scale } });
    }
    const std::string_view hint = state.detached
        ? (state.mouseCaptured
               ? "Esc releases the mouse. WASD moves, Space/E goes up, Ctrl/Q "
                 "goes down, and Shift moves faster."
               : "Click the board to fly. WASD moves, Space/E goes up, Ctrl/Q "
                 "goes down, and Shift moves faster.")
        : state.canZoom
        ? tr(MakerText::BoardZoomHint)
        : "Tilt 0\xc2\xb0 looks straight down. The draft stores these angles "
          "when saved.";
    drawWrappedText(
        ui, bounds(0.0f, 240.0f + zoomHeight, width, 65.0f), hint, mutedInk, 13.0f * scale);
    ui.popClip();
    return action;
}

} // namespace sokoban
