#pragma once

#include "engine/ArenaVector.hpp"
#include "engine/Geometry.hpp"
#include "engine/MakerController.hpp"

#include <array>

// What the source files of MakerController share. Nothing else includes this.
namespace sokoban::makerController {

using AreaMode = MakerAreaViewState::Mode;
using LinkEndpoint = PuzzleEditor::LinkEndpoint;
using LinkKind = PuzzleEditor::LinkEndpointKind;

// Everything at one cell that can be linked, in the order it is offered.
inline constexpr std::array linkKinds { LinkKind::Object,
                                        LinkKind::Source,
                                        LinkKind::Device,
                                        LinkKind::Portal,
                                        LinkKind::GateColor };

// Where the detached camera stops drawing what is close to it.
[[nodiscard]] std::optional<Plane> nearPlane(
    MakerHost& host,
    const DetachedCamera& detached);

// The dialogs that show the board as it would be after a resize.
[[nodiscard]] constexpr bool showsResizePreview(MakerDraftDialogMode mode)
{
    return mode == MakerDraftDialogMode::ResizeBoard ||
        mode == MakerDraftDialogMode::ConfirmCrop;
}

[[nodiscard]] MakerSession::StrokeMode strokeModeFor(
    const InputRouter::EditorInput& input);
[[nodiscard]] bool strokeErases(
    const MakerSession& maker,
    MakerSession::StrokeMode mode);
[[nodiscard]] std::optional<AreaMode> areaModeFor(MakerSession::Tool tool);

[[nodiscard]] bool screenContains(
    const PuzzleEditor& editor,
    GridPosition3 cell);

// A cell of an overworld, on whichever screen it falls. The coordinates of the
// cell it was found by are those of the screen being edited.
struct OverworldCell {
    const Puzzle::Definition& definition;
    GridPosition3 local;
    OverworldScreenId screen;
};
[[nodiscard]] std::optional<OverworldCell> overworldCellAt(
    const MakerSession& maker,
    GridPosition3 cell);
// On the screen being edited, or on another one that is shown around it.
[[nodiscard]] bool cellVisible(const MakerSession& maker, GridPosition3 cell);

[[nodiscard]] constexpr MakerRecoveryKind recoveryKind(
    const MakerSession& maker)
{
    return maker.overworld() ? MakerRecoveryKind::Overworld
                             : MakerRecoveryKind::Puzzle;
}

[[nodiscard]] constexpr Puzzle::LinkGroupKind groupKind(LinkKind kind)
{
    return kind == LinkKind::Object ? Puzzle::LinkGroupKind::Object
                                    : Puzzle::LinkGroupKind::Device;
}
// The first other thing at the cell of `current` that can be linked.
[[nodiscard]] std::optional<LinkEndpoint> otherLinkEndpoint(
    const PuzzleEditor& editor,
    LinkEndpoint current);

// Which of the fixed arrow keys walk through a view's controls, on top of what
// the player has bound to it.
enum class ArrowKeys : uint8_t { None, Vertical, All };
void addNavigationKeys(
    UiNavigation& navigation,
    const InputRouter::NavigationKeys& keys,
    ArrowKeys arrows);

// What a dialog's field for one number starts with.
[[nodiscard]] std::string numberText(float number);
// The number typed into one. Nothing, and `error` set, when it is not a number
// from `minimum` to `maximum`.
[[nodiscard]] std::optional<float> readNumber(
    std::string_view text,
    float minimum,
    float maximum,
    std::string& error);

// What is linked to the selected thing. Lives in the UI's frame arena with the
// text it names.
struct LinkPresentation {
    explicit LinkPresentation(FrameArena& frameArena)
        : arena(frameArena)
        , groupNames(frameArena)
        , groupColors(frameArena)
        , members(frameArena)
        , peers(frameArena)
        , lines(frameArena)
        , markers(frameArena)
    {
    }

    FrameArena& arena;
    MakerLinkInspector inspector;
    std::string_view connectionLabel;
    ArenaVector<std::string_view> groupNames;
    ArenaVector<Vec3> groupColors;
    ArenaVector<std::string_view> members;
    ArenaVector<LinkEndpoint> peers;
    ArenaVector<MakerLinkLine> lines;
    ArenaVector<MakerLinkMarker> markers;
};

} // namespace sokoban::makerController

namespace sokoban {

// What one workspace frame works out before it draws and acts on the result.
//
// The steps of drawWorkspace fill this in order. The view state borrows the
// spans kept here, so it has to live for the whole frame. Its text and arrays
// are in the UI's frame arena.
struct MakerController::WorkspaceFrame {
    const InputRouter::Frame& input;
    Vec2 viewport;
    float scale = 1.0f;
    std::optional<Vec2> wheelPosition;

    MakerLayout layout {};
    UiRect scene {};
    // The frame on screen was drawn with this layout, so picks and
    // projections against it are valid.
    bool projectionReady = false;
    bool modalOpen = false;
    bool toolbarOverflowOpen = false;
    bool variationMenuOpen = false;
    bool boardAvailable = false;
    bool showingProblems = false;
    bool navigating = false;
    bool canPick = false;
    bool inspecting = false;

    std::optional<GridPosition3> cursorCell;
    std::optional<GridPosition3> pointerCell;
    std::optional<Vec3> groundPoint;
    std::optional<GridPosition3> hovered;
    std::optional<Vec2> problemMarker;
    std::optional<MakerSession::TileProperties> properties;

    std::optional<MakerSession::Region> areaSelection;
    MakerAreaViewState area {};
    std::optional<GridPosition3> areaHovered;
    std::optional<MakerSession::Region> validPaste;
    std::optional<MakerAreaViewState::Outline> cursorOutline;

    bool moving = false;
    MakerSession::StrokeMode strokeMode = MakerSession::StrokeMode::Brush;
    TileType boardTile = TileType::Air;
    bool painting = false;
    bool connecting = false;
    bool ordering = false;
    std::optional<makerController::LinkEndpoint> selectedLink;

    makerController::LinkPresentation wiring;
    std::string_view coveredLinkHint;
    const Puzzle::PuzzleSelector* hoveredSelector = nullptr;

    TileType brush = TileType::Air;
    bool showPlacementHint = false;
    bool newOverworldScreen = false;
    std::string_view placementError;
    std::string_view selectorHint;

    MakerTilePropertyPanel tilePanel {};
    MakerLevelPropertyPanel levelPanel {};
    std::array<uint8_t, 4> minecartDirections {};

    std::optional<MakerSession::Region> frameRegion;
    MakerViewInput viewInput {};
    MakerViewAction action {};

    // The pointer is where the clipboard cannot go.
    [[nodiscard]] bool pasteBlocked() const
    {
        return area.mode == makerController::AreaMode::Paste && areaHovered &&
            !validPaste;
    }
};

} // namespace sokoban
