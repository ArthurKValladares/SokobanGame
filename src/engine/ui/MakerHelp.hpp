#pragma once

#include "engine/InputBindings.hpp"
#include "engine/text/CommonText.hpp"
#include "engine/text/MakerHelpText.hpp"

#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace sokoban::makerHelp {

// The tables below fill rows positionally, most of them with only the first
// three fields, so the order is the order a row is written in rather than
// the one with the least padding.
struct Row { // NOLINT(clang-analyzer-optin.performance.Padding)
    Text action;
    Text detail;
    std::optional<InputAction> shortcut {};
    Text fixedShortcut {};
    bool usesRecentSlots = false;
    bool usesBoardCursorDirections = false;
};

struct Section {
    Text title;
    std::span<const Row> rows;
};

inline constexpr Row boardRows[] {
    { MakerHelpText::FindATile,
      MakerHelpText::SearchThePaletteAndClickA,
      {},
      Text::fixed("Ctrl+F") },
    { MakerHelpText::ChooseAVariation, MakerHelpText::ClickTheDotAtTheBottom },
    { MakerHelpText::VaryPlacedTerrain,
      MakerHelpText::InTerrainChooseRandomizeGroundOr },
    { MakerHelpText::Paint, MakerHelpText::ChooseATileAndClickThe },
    { MakerHelpText::Rotate,
      MakerHelpText::PressToTurnTheSelectedTile,
      InputAction::EditorRotateTile },
    { MakerHelpText::Move,
      MakerHelpText::HoldTheKeyAndClickA,
      InputAction::EditorMoveTile },
    { CommonText::Delete,
      MakerHelpText::HoldTheKeyWhileClickingOr,
      InputAction::EditorDeleteTile },
    { MakerHelpText::Replace,
      MakerHelpText::HoldTheKeyWhileClickingOrDraggingTo,
      InputAction::EditorReplaceTile },
    { MakerHelpText::PickUpATile,
      MakerHelpText::HoldTheKeyAndClickATileTo,
      InputAction::EditorPickTile },
    { MakerHelpText::DrawAStraightLine,
      MakerHelpText::HoldTheKeyWhileDraggingTo,
      InputAction::EditorStraightLine },
    { MakerHelpText::CycleTools,
      MakerHelpText::CycleThroughPaintEraseConnectArea,
      InputAction::EditorCycleTool },
    { MakerHelpText::RecentTiles,
      MakerHelpText::RecallABrushFromOneOf,
      {},
      {},
      true },
    { MakerHelpText::LecternsAndWardrobes,
      MakerHelpText::FindThemInObjectsWhenEditing },
    { MakerHelpText::FenceEdges, MakerHelpText::ChooseFenceInTerrain },
};

inline constexpr Row groundPaintRows[] {
    { MakerHelpText::RockTypeAndTint, MakerHelpText::ClickTheSquareBesideGround },
    { MakerHelpText::GroundPaint,
      MakerHelpText::ChooseGroundPaintInTheTerrain },
    { MakerHelpText::TileAssignments, MakerHelpText::SelectAMapTurnOnPaint },
    { MakerHelpText::BlendMask, MakerHelpText::ChoosePaintBlendMaskAndSelect },
};

inline constexpr Row decorationRows[] {
    { MakerHelpText::MeshDecorations,
      MakerHelpText::OpenMeshDecorationsInTheDecorations },
    { MakerHelpText::EditPlacedTileDecorations,
      MakerHelpText::ChooseEditPlacedDecorationsInThe },
    { MakerHelpText::MoveADecoration,
      MakerHelpText::DragAnAxisHandleToMove,
      InputAction::EditorGizmoTranslate },
    { MakerHelpText::RotateADecoration,
      MakerHelpText::DragAColoredRingOrEnter,
      InputAction::EditorGizmoRotate },
    { MakerHelpText::ScaleADecoration,
      MakerHelpText::DragAScaleHandleOrEnter,
      InputAction::EditorGizmoScale },
    { MakerHelpText::PointLights,
      MakerHelpText::SelectADecorationAndChooseAttach },
    { MakerHelpText::ChooseADecoration,
      MakerHelpText::OpenDecorationsInThePaletteAnd },
    { MakerHelpText::LayoutAndVariation,
      MakerHelpText::ClickTheBrushSVariationDot },
    { MakerHelpText::PaintDecorations,
      MakerHelpText::ClickASurfaceOrDragAcross },
    { MakerHelpText::Fences, MakerHelpText::PaintAnExposedStoneOrCliff },
    { MakerHelpText::VaryPlacedFences,
      MakerHelpText::ChooseRandomizeFencesInDecorationsTo },
    { MakerHelpText::EraseDecorations,
      MakerHelpText::WithADecorationBrushSelectedUse },
};

inline constexpr Row layerRows[] {
    { MakerHelpText::LayersPanel, MakerHelpText::OpenLayersBelowThePaletteTo },
    { MakerHelpText::WaterLayer, MakerHelpText::SelectALayerInLayersThen },
    { MakerHelpText::LayerUp,
      MakerHelpText::MoveTheActiveLayerUpThe,
      InputAction::EditorLayerUp },
    { MakerHelpText::LayerDown,
      MakerHelpText::MoveTheActiveLayerDownThe,
      InputAction::EditorLayerDown },
    { MakerHelpText::LockToLayer,
      MakerHelpText::ShowAndEditOnlyTheActive,
      InputAction::EditorToggleLayerLock },
    { MakerHelpText::ShowDebugView,
      MakerHelpText::OpenLayersToRevealHiddenPieces },
    { MakerHelpText::Undo,
      MakerHelpText::UndoTheLastEditMovingA,
      InputAction::Undo },
    { MakerHelpText::Redo,
      MakerHelpText::ReapplyTheLastEditYouUndid,
      InputAction::EditorRedo },
};

inline constexpr Row propertyRows[] {
    { MakerHelpText::Lighting, MakerHelpText::InPropertiesChooseAMoodAnd },
    { MakerHelpText::CustomMoods, MakerHelpText::ChooseEditMoodToPreviewSun },
    { MakerHelpText::WaterColorAndClarity, MakerHelpText::OnABoardWithWaterLevel },
    { MakerHelpText::InspectATile,
      MakerHelpText::OpenPropertiesBelowThePaletteAnd },
    { MakerHelpText::GatesAndLockPlates,
      MakerHelpText::ChooseWhetherAGateStartsOpen },
    { MakerHelpText::Minecarts,
      MakerHelpText::ChooseAnAvailableLaunchDirectionAnd },
    { MakerHelpText::ElevatorStops,
      MakerHelpText::SelectAnElevatorInPropertiesAnd },
};

inline constexpr Row areaRows[] {
    { MakerHelpText::RectangleSelect,
      MakerHelpText::ChooseAreaAndDragOverThe,
      InputAction::MakerSelectArea },
    { MakerHelpText::FillSelection,
      MakerHelpText::ChooseAPaletteTileThenClick },
    { MakerHelpText::FloodFill,
      MakerHelpText::ClickFloodFillThenACell,
      InputAction::MakerFloodFill },
    { MakerHelpText::Copy,
      MakerHelpText::CopyTheRectangleToTheMaker,
      InputAction::MakerCopySelection },
    { MakerHelpText::Cut,
      MakerHelpText::CopyTheRectangleThenEraseIt,
      InputAction::MakerCutSelection },
    { MakerHelpText::Paste,
      MakerHelpText::PreviewTheCopiedAreaOnThe,
      InputAction::MakerPasteArea },
    { MakerHelpText::EraseSelection,
      MakerHelpText::EraseTheTilesInTheSelected,
      InputAction::MakerEraseSelection },
    { MakerHelpText::CancelOrDeselect,
      MakerHelpText::CancelAPastePreviewOrClear,
      {},
      Text::fixed("Esc") },
};

inline constexpr Row viewportRows[] {
    { MakerHelpText::Pan,
      MakerHelpText::DragTheBoardToMoveThe,
      {},
      MakerHelpText::MiddleMouse },
    { MakerHelpText::Zoom,
      MakerHelpText::ScrollOverTheBoardToZoom,
      {},
      MakerHelpText::MouseWheel },
    { MakerHelpText::TopDown,
      MakerHelpText::SwitchBetweenTheOverheadViewAnd,
      InputAction::ShowTopDownView },
    { MakerHelpText::FrameSelection,
      MakerHelpText::FitTheSelectedAreaOrInspected,
      InputAction::MakerFrameSelection },
    { MakerHelpText::BoardCursor,
      MakerHelpText::FocusTheBoardToEditWithout,
      InputAction::MakerBoardFocus },
    { MakerHelpText::MoveTheBoardCursor,
      MakerHelpText::StepOneCellAtATime,
      {},
      {},
      false,
      true },
    { MakerHelpText::UseTheTool,
      MakerHelpText::ConfirmOrPressEnterToApply,
      InputAction::MenuConfirm },
    { MakerHelpText::InspectAtCursor,
      MakerHelpText::OpenPropertiesAtCursor,
      InputAction::MakerBoardContext },
};

inline constexpr Row connectionRows[] {
    { MakerHelpText::PowerBeams, MakerHelpText::PushAGemOntoEveryGem },
    { MakerHelpText::WireADevice,
      MakerHelpText::ChooseConnectClickADeviceSuch },
    { MakerHelpText::ColorARedGate, MakerHelpText::InConnectClickARegularGate },
    { MakerHelpText::PairPortals,
      MakerHelpText::InConnectClickTwoUnpairedPortals },
    { MakerHelpText::SynchronizeObjects,
      MakerHelpText::InConnectClickTwoMovableObjects },
    { MakerHelpText::InspectLinks,
      MakerHelpText::SelectAConnectedTileToHighlight },
    { MakerHelpText::GroupColors, MakerHelpText::ChooseColorToPreviewANew },
};

inline constexpr Row draftRows[] {
    { MakerHelpText::Powerups, MakerHelpText::PlacePowerupsOnAPathHeroes },
    { MakerHelpText::Problems, MakerHelpText::OpenProblemsBelowThePaletteTo },
    { MakerHelpText::NewDraft, MakerHelpText::ChooseTheBoardSWidthAnd },
    { MakerHelpText::Campaigns, MakerHelpText::ChooseTheWidthAndHeightIn },
    { MakerHelpText::PublishToRepository,
      MakerHelpText::InADeveloperCheckoutOpenThe },
    { MakerHelpText::StartFromAnOverworld,
      MakerHelpText::InAStandaloneOverworldChooseCampaigns },
    { MakerHelpText::DeleteACampaign,
      MakerHelpText::OpenTheCampaignInMakerThen },
    { MakerHelpText::ResizeBoard, MakerHelpText::BlueShowsAddedCellsRedShows },
    { MakerHelpText::BoardCamera, MakerHelpText::UseCameraToPreviewTiltAnd },
    { MakerHelpText::ZoomSize, MakerHelpText::UseCameraToSetTheZoom },
    { MakerHelpText::DetachedCamera,
      MakerHelpText::ChooseDetachCameraAndClickThe },
    { CommonText::Save,
      MakerHelpText::NameYourDraftSoYouCan,
      InputAction::EditorSave },
    { MakerHelpText::Load, MakerHelpText::ChooseASavedDraftBothNew },
    { MakerHelpText::RenameOrDeleteADraft,
      MakerHelpText::OpenLoadAndUseRenameOr },
    { MakerHelpText::RecoverAPuzzle,
      MakerHelpText::OpenArchivedPuzzlesFromThePuzzle },
    { MakerHelpText::RecoverAnAutosave,
      MakerHelpText::MakerSavesWorkingEditsAsYou },
    { MakerHelpText::TestPlay,
      MakerHelpText::PlayTheCurrentDraftReturnTo,
      InputAction::EditorPlayDraft },
};

inline constexpr Row overworldRows[] {
    { MakerHelpText::SwitchEditors,
      MakerHelpText::UseOverworldInThePaletteHeader },
    { MakerHelpText::GrowTheMap, MakerHelpText::WithShowFullOverworldOnPaint },
    { MakerHelpText::ShowFullOverworld,
      MakerHelpText::SeeAndPaintAcrossEveryScreen },
    { MakerHelpText::ShowScreenBoundaries,
      MakerHelpText::OutlineEachVisibleOverworldScreenUse },
    { MakerHelpText::OverworldMap, MakerHelpText::OpenMapInTheFooterAnd },
    { MakerHelpText::RecoverAScreen,
      MakerHelpText::OpenMapAndChooseRecoverScreen },
    { MakerHelpText::Lorekeeper, MakerHelpText::TheOverworldHasOnePlayerStart },
    { MakerHelpText::PuzzleSelectors, MakerHelpText::PlaceAPuzzleSelectorOnA },
    { MakerHelpText::UnlockOrder,
      MakerHelpText::ChooseOrderClickThePrerequisiteFirst },
};

inline constexpr Section sections[] {
    { MakerHelpText::EditingTheBoard, boardRows },
    { MakerHelpText::GroundPaintTitle, groundPaintRows },
    { MakerHelpText::Decorations, decorationRows },
    { MakerHelpText::Viewport, viewportRows },
    { MakerHelpText::AreaTools, areaRows },
    { MakerHelpText::LayersAndHistory, layerRows },
    { MakerHelpText::BoardAndTileProperties, propertyRows },
    { MakerHelpText::Connections, connectionRows },
    { MakerHelpText::DraftsAndTestPlay, draftRows },
    { MakerHelpText::OverworldEditing, overworldRows },
};

// The four board-cursor directions on one device as a single label: a short
// name while they are the defaults, otherwise each direction's bindings in
// the order up, down, left, right.
[[nodiscard]] inline std::string boardCursorDirectionsLabel(
    const InputBindings& bindings,
    BindingDeviceClass device)
{
    constexpr std::array directions {
        InputAction::MakerBoardUp,
        InputAction::MakerBoardDown,
        InputAction::MakerBoardLeft,
        InputAction::MakerBoardRight,
    };
    static const InputBindings defaults = defaultInputBindings();
    std::string labels;
    bool usesDefaults = true;
    for (const InputAction direction : directions) {
        const auto label = actionBindingsDisplay(bindings, direction, device);
        usesDefaults = usesDefaults &&
            label == actionBindingsDisplay(defaults, direction, device);
        if (!labels.empty()) labels += ", ";
        labels += label;
    }
    if (!usesDefaults) return labels;
    return device == BindingDeviceClass::Keyboard
        ? std::string(tr(MakerHelpText::ArrowKeys))
        : std::string(tr(MakerHelpText::DPadOrLeftStick));
}

[[nodiscard]] inline std::string shortcutLabel(
    const Row& row,
    const InputBindings& bindings)
{
    if (row.usesBoardCursorDirections) {
        return boardCursorDirectionsLabel(
                   bindings, BindingDeviceClass::Keyboard) +
            " / " +
            boardCursorDirectionsLabel(bindings, BindingDeviceClass::Gamepad);
    }
    if (row.usesRecentSlots) {
        std::string labels;
        bool usesDefaultKeys = true;
        for (int slot = 0; slot < editorRecentTileActionCount; ++slot) {
            const auto label =
                actionBindingsDisplay(bindings, editorRecentTileAction(slot));
            usesDefaultKeys =
                usesDefaultKeys && label == std::to_string(slot + 1);
            if (slot != 0) labels += ", ";
            labels += label;
        }
        return usesDefaultKeys ? "1\xe2\x80\x93"
                                 "9"
                               : labels;
    }
    return row.shortcut ? actionBindingsDisplay(bindings, *row.shortcut)
                        : std::string(row.fixedShortcut);
}

} // namespace sokoban::makerHelp
