#pragma once

#include "engine/ArenaText.hpp"
#include "engine/InputBindings.hpp"
#include "engine/text/CommonText.hpp"
#include "engine/text/MakerHelpText.hpp"

#include <array>
#include <optional>
#include <span>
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
    { MakerHelpText::BrushTools, MakerHelpText::CycleBrushSmoothAndFill, InputAction::EditorCycleTool },
    { MakerHelpText::BrushesAndOptions, MakerHelpText::PickABrushThenOpenBrushOptions },
    { MakerHelpText::ChooseAPaintTexture, MakerHelpText::TheFirstFourSlotsPickTextures, {}, {}, true },
    { MakerHelpText::LastPaintTexture, MakerHelpText::SwapBetweenTwoTextures, InputAction::BrushSwapTexture },
    { MakerHelpText::PickATextureFromTheGround, MakerHelpText::HoldAndClickToPickTheTexture,
      InputAction::EditorPickTile },
    { MakerHelpText::StraightBrushStroke, MakerHelpText::HoldAndClickForALine, InputAction::EditorStraightLine },
    { MakerHelpText::PaintBackTheFirstTexture, MakerHelpText::HoldToPaintWithTheFirstTexture,
      InputAction::EditorDeleteTile },
    { MakerHelpText::BrushSmaller, MakerHelpText::AdjustTheBrushWhilePainting, InputAction::BrushSmaller },
    { MakerHelpText::BrushLarger, MakerHelpText::AdjustTheBrushWhilePainting, InputAction::BrushLarger },
    { MakerHelpText::BrushSofter, MakerHelpText::AdjustTheBrushWhilePainting, InputAction::BrushSofter },
    { MakerHelpText::BrushHarder, MakerHelpText::AdjustTheBrushWhilePainting, InputAction::BrushHarder },
    { MakerHelpText::TurnTheBrush, MakerHelpText::TurnTheBrushTip, InputAction::EditorRotateTile },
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
    { MakerHelpText::PlaySolution,
      MakerHelpText::WatchTheRecordedSolution },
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
    { MakerHelpText::TileUsage, MakerHelpText::OpenTileUsageInTheFooter },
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
[[nodiscard]] inline std::string_view boardCursorDirectionsLabel(
    FrameArena& arena,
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
    std::array<std::string_view, directions.size()> labels;
    bool usesDefaults = true;
    for (std::size_t index = 0; index < directions.size(); ++index) {
        labels[index] = actionBindingsDisplay(bindings, directions[index], device, arena);
        usesDefaults = usesDefaults &&
            labels[index] == actionBindingsDisplay(defaults, directions[index], device, arena);
    }
    if (usesDefaults) {
        return device == BindingDeviceClass::Keyboard ? tr(MakerHelpText::ArrowKeys)
                                                      : tr(MakerHelpText::DPadOrLeftStick);
    }
    return joinText(arena, { labels[0], ", ", labels[1], ", ", labels[2], ", ", labels[3] });
}

[[nodiscard]] inline std::string_view shortcutLabel(
    FrameArena& arena,
    const Row& row,
    const InputBindings& bindings)
{
    if (row.usesBoardCursorDirections) {
        return joinText(arena,
            { boardCursorDirectionsLabel(arena, bindings, BindingDeviceClass::Keyboard),
              " / ",
              boardCursorDirectionsLabel(arena, bindings, BindingDeviceClass::Gamepad) });
    }
    if (row.usesRecentSlots) {
        std::string_view labels;
        bool usesDefaultKeys = true;
        for (int slot = 0; slot < editorRecentTileActionCount; ++slot) {
            const auto label = actionBindingsDisplay(bindings, editorRecentTileAction(slot), arena);
            usesDefaultKeys = usesDefaultKeys && label == joinText(arena, { slot + 1 });
            labels = joinText(arena, { labels, slot == 0 ? "" : ", ", label });
        }
        return usesDefaultKeys ? "1\xe2\x80\x93"
                                 "9"
                               : labels;
    }
    return row.shortcut ? actionBindingsDisplay(bindings, *row.shortcut, arena)
                        : std::string_view(row.fixedShortcut);
}

} // namespace sokoban::makerHelp
