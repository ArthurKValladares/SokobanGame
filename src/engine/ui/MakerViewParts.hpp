#pragma once

#include "engine/ui/MakerView.hpp"
#include "engine/ui/UiTheme.hpp"

#include <array>

// What the parts of the Maker's view share. Only the MakerView*.cpp files
// include this.
namespace sokoban::makerView {

inline constexpr float margin = 12.0f;
inline constexpr float wideToolbarHeight = 62.0f;
inline constexpr float timelineHeight = 88.0f;
inline constexpr float solutionButtonWidth = 116.0f;
inline constexpr float toolbarControlGap = 6.0f;
// How wide the toolbar has to be for one row, and for all of its controls.
[[nodiscard]] constexpr float wideToolbarWidth(bool solutionButton)
{
    // Most of the room comes from a shorter Resize button.
    return solutionButton ? 1410.0f : 1370.0f;
}
[[nodiscard]] constexpr float toolbarOverflowWidth(bool solutionButton)
{
    return 640.0f + (solutionButton ? solutionButtonWidth + toolbarControlGap : 0.0f);
}
[[nodiscard]] inline bool toolbarOverflows(const MakerLayout& layout)
{
    return layout.toolbar.size.x < toolbarOverflowWidth(layout.solutionButton) * layout.scale;
}
inline constexpr float screenBoundariesWidth = 160.0f;
inline constexpr float tileUsageWidth = 84.0f;
inline constexpr float searchTop = 48.0f;
inline constexpr float searchHeight = 32.0f;
inline constexpr float listTop = searchTop + searchHeight + 8.0f;
inline constexpr float areaRowHeight = 28.0f;
inline constexpr float areaRowGap = 6.0f;
inline constexpr float sidebarTabHeight = 27.0f;
inline constexpr float sidebarTabInset = 6.0f;

using uiTheme::ink;
using uiTheme::mutedInk;
inline constexpr Vec4 background = uiTheme::paperShade;
inline constexpr Vec4 chrome = uiTheme::paper;
inline constexpr Vec4 divider = uiTheme::rule;
inline constexpr Vec4 accentInk = uiTheme::accent;
inline constexpr Vec4 errorInk = uiTheme::danger;

constexpr UiControlId commandId(MakerCommand command)
{
    return static_cast<UiControlId>(command);
}

// The controls of an inspected tile, which can be told apart from every other
// control of the view. The keyboard focus moves to the first when a tile is
// chosen, and the same for a placed decoration.
inline constexpr UiControlId firstPropertyControlId = UiControlId { 1 } << 32;
inline constexpr UiControlId firstDecorationControlId = 200;
// The first choice of the variation menu.
inline constexpr UiControlId firstVariationId = 100;

// What a number of the ground paint brush is called.
[[nodiscard]] std::string_view splatBrushFieldName(SplatBrushField field);

// Text and pictures.

// The size at which `label` fits, no larger than `textSize`.
[[nodiscard]] float fitLabel(
    UiContext& ui,
    std::string_view label,
    float textSize,
    float availableWidth,
    TextLayoutPurpose purpose = TextLayoutPurpose::Display);
void drawFittedHeading(
    UiContext& ui,
    Vec2 position,
    std::string_view title,
    Vec4 color,
    float size,
    float availableWidth);
// Returns the height of the lines that were drawn.
float drawWrappedText(
    UiContext& ui,
    UiRect bounds,
    std::string_view text,
    Vec4 color,
    float size);
void drawColorSwatch(UiContext& ui, UiRect bounds, Vec3 color, float scale);
// The kinds of tiles, named as the palette's sections. Ground, walls and ends
// are Basics, and unlike there rocks are Objects.
enum class TileKind : std::uint8_t {
    Basics, Terrain, Characters, Overworld, Objects, Mechanisms, Rails, Powerups,
};
inline constexpr std::size_t tileKindCount = 8;
[[nodiscard]] TileKind tileKind(TileType tile);
[[nodiscard]] std::string_view tileKindName(TileKind kind);
void drawTileThumbnail(
    UiContext& ui,
    UiRect bounds,
    TileType tile,
    float fallbackSize,
    const MakerViewInput& input,
    float cornerRadius = 0.0f);
void drawSelectorThumbnail(UiContext& ui, UiRect bounds);
void drawDecorationThumbnail(
    UiContext& ui,
    UiRect bounds,
    TileDecorations::Style style);

// The frame around the board, and the controls in it.

// Paints everything but the board, which the scene is drawn under.
void drawChrome(UiContext& ui, const MakerLayout& layout);

struct ToolbarControl {
    MakerCommand command = MakerCommand::None;
    UiRect bounds;
    std::string_view label;
    bool enabled = true;
    bool accented = false;
    std::optional<Vec3> swatch {};
    bool inOverflow = false;
};

// The controls around the board, in the order that Tab visits them. One that
// does not apply or does not fit has empty bounds.
class Toolbar {
public:
    static constexpr std::size_t capacity = 41;

    void add(const ToolbarControl& control) { controls_[size_++] = control; }
    // The command must be one of the toolbar's.
    [[nodiscard]] ToolbarControl& operator[](MakerCommand command);
    [[nodiscard]] const ToolbarControl& operator[](MakerCommand command) const;

    [[nodiscard]] std::size_t size() const { return size_; }
    [[nodiscard]] auto begin() { return controls_.begin(); }
    [[nodiscard]] auto end() { return controls_.begin() + size_; }
    [[nodiscard]] auto begin() const { return controls_.begin(); }
    [[nodiscard]] auto end() const { return controls_.begin() + size_; }

private:
    std::array<ToolbarControl, capacity> controls_;
    std::size_t size_ = 0;
};

// `guideOnly` leaves out the area tools, which an open tile guide covers.
[[nodiscard]] Toolbar toolbarControls(
    UiContext& ui,
    const MakerLayout& layout,
    const MakerViewState& state,
    bool guideOnly = false);
// Returns whether the control was used.
bool drawToolbarControl(
    UiContext& ui,
    const ToolbarControl& control,
    const UiInteraction& interaction,
    bool showFocus,
    float scale);
MakerCommand drawToolbar(
    UiContext& ui,
    const MakerLayout& layout,
    const MakerViewState& state,
    const Toolbar& toolbar,
    const UiInteraction& interaction,
    bool showFocus,
    std::optional<UiRect> paletteClip = {});
void drawTitle(
    UiContext& ui,
    const MakerLayout& layout,
    float right,
    std::string_view title,
    Vec4 color = ink,
    bool stacked = false);
[[nodiscard]] UiRect tileGuideButton(const MakerLayout& layout);

// Shares the height of the palette between the list and the guide below it. A
// short window has no room for both, so there the open guide covers the list,
// the area tools and the search field.
struct PaletteSplit {
    float listTop;
    // How far the guide has slid up.
    float reveal;
    bool compact;

    [[nodiscard]] bool guideOnly() const { return compact && reveal == 1.0f; }
};

// The buttons to go through a solution, from left to right.
struct TimelineButton {
    MakerCommand command = MakerCommand::None;
    std::string_view icon;
    UiRect bounds;
    bool enabled = true;
};
using TimelineButtons = std::array<TimelineButton, 5>;
[[nodiscard]] TimelineButtons timelineButtons(const MakerLayout& layout, const MakerTimeline& timeline);
[[nodiscard]] MakerPlaytestAction drawTimeline(
    UiContext& ui,
    const MakerLayout& layout,
    const MakerTimeline& timeline,
    const TimelineButtons& buttons,
    const UiInteraction& interaction);

// Marks over the board.

void drawPlacementHint(
    UiContext& ui,
    UiRect board,
    float scale,
    std::string_view hint,
    bool blocked);
void drawLinkOverlay(
    UiContext& ui,
    UiRect viewport,
    float scale,
    std::span<const MakerLinkLine> lines,
    std::span<const MakerLinkMarker> markers);
void drawAreaOutline(
    UiContext& ui,
    UiRect viewport,
    float scale,
    const MakerAreaViewState::Outline& outline);

// The panels that take the palette's place.

struct PanelFrame {
    UiContext& ui;
    const MakerLayout& layout;
    const MakerViewState& state;
    const MakerViewInput& input;
    const Toolbar& toolbar;
    UiControlId& focus;
    UiScroll& scroll;
};

[[nodiscard]] MakerViewAction drawLinkInspector(const PanelFrame& frame);
[[nodiscard]] MakerViewAction drawDetailsPanel(const PanelFrame& frame);
[[nodiscard]] MakerViewAction drawProblemsPanel(const PanelFrame& frame);

// Keyboard focus.

// Whether Tab or its reverse should move the focus now.
[[nodiscard]] bool movesFocus(
    const UiContext& ui,
    const UiNavigation& navigation);
// The control after or before `focus`, going around at the ends. A focus that
// is not in the list counts as its first control.
[[nodiscard]] UiControlId steppedFocus(
    std::span<const UiControlId> order,
    UiControlId focus,
    bool forward);

// What a brush of `style` paints next, keeping the rest of the current brush.
[[nodiscard]] TileDecorations::Brush decorationBrush(
    const MakerViewState& state,
    TileDecorations::Style style);

} // namespace sokoban::makerView
