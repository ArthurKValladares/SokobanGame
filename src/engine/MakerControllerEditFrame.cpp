#include "engine/MakerControllerParts.hpp"

#include "engine/ArenaArray.hpp"
#include "engine/LinkColors.hpp"
#include "engine/Lookup.hpp"
#include "engine/RenderFrameBuilder.hpp"
#include "engine/render/BackgroundIslandBake.hpp"

#include <algorithm>
#include <span>
#include <utility>

// The scene of the board being edited.
namespace sokoban {

using namespace makerController;

using EditorInput = RenderFrameBuilder::EditorInput;

MakerSession& MakerController::islandBaking(MakerSession& maker)
{
    maker.setBackgroundIslandBaker(
        [this](const Puzzle::Definition& definition, uint32_t seed) {
            return bakeBackgroundIslands(definition, assetManifest_, seed);
        });
    return maker;
}

std::span<const BackgroundIsland> MakerController::previewedIslands(
    MakerSession& maker)
{
    // The seed tells one puzzle from another where a new session has taken
    // the last one's place. A stroke changes the board with every cell it
    // crosses; the islands wait for it to end.
    const uint32_t seed = maker.backgroundIslandSeed();
    const bool sameDraft =
        islandPreview_.session == &maker && islandPreview_.seed == seed;
    const bool current =
        sameDraft && islandPreview_.revision == maker.editRevision();
    if (!current && !(sameDraft && maker.strokeActive())) {
        islandPreview_.session = &maker;
        islandPreview_.revision = maker.editRevision();
        islandPreview_.seed = seed;
        islandPreview_.islands.clear();
        const Puzzle::Definition definition =
            maker.editor().documentDefinition();
        if (definition.levelType == LevelType::Floating) {
            if (auto islands =
                    bakeBackgroundIslands(definition, assetManifest_, seed)) {
                islandPreview_.islands = std::move(*islands);
            }
        }
    }
    return islandPreview_.islands;
}

// The cell the brush is over, unless nothing would be placed there.
std::optional<GridPosition3> MakerController::editFrameHover(
    bool erasing,
    bool moving,
    bool linking) const
{
    const auto& maker = *session_;
    const auto& editor = maker.editor();
    if (!hover_ || linking || isMakerPropertyPanel(panel_) ||
        panel_ == MakerPanel::GroundPaint || view_.tileSearchFocused() ||
        view_.variationMenuOpen() ||
        (!moving && areaModeFor(maker.tool()))) {
        return std::nullopt;
    }
    if (isMakerDecorationPanel(panel_)) {
        return maker.placingMeshDecoration() && !meshGizmo_.dragging()
            ? hover_
            : std::nullopt;
    }
    const bool placingTile = !erasing && !moving &&
        !maker.placingSelector() && !maker.placingTileDecoration();
    if (placingTile && screenContains(editor, *hover_) &&
        !editor.tilePlacementError(*hover_, editor.selectedTile()).empty()) {
        return std::nullopt;
    }
    return hover_;
}

DecorationPickFilter MakerController::decorationPickFilter() const
{
    if (draftDialog_ && showsResizePreview(draftDialog_->mode))
        return DecorationPickFilter::All;
    if (panel_ == MakerPanel::MeshDecorations)
        return DecorationPickFilter::Mesh;
    if (panel_ == MakerPanel::TileDecorations ||
        (panel_ == MakerPanel::Palette && session_->placingTileDecoration())) {
        return DecorationPickFilter::Tile;
    }
    return DecorationPickFilter::All;
}

// UI input is processed before this frame is built, so a drag or valid text
// edit reaches the scene on the same frame as the picker.
std::optional<RenderFrameBuilder::EditorInput::LinkColorPreview>
MakerController::linkColorPreview() const
{
    using Preview = EditorInput::LinkColorPreview;
    const auto* link = colorDialog_
        ? std::get_if<LinkEndpoint>(&colorDialog_->target)
        : nullptr;
    if (!link) return std::nullopt;
    const Vec3 initial = colorDialog_->initial;
    const Vec3 color = colorPicker_.color();
    if (linkColors::same(initial, color)) return std::nullopt;

    const auto& maker = *session_;
    const auto endpoint = *link;
    if (endpoint.kind != LinkKind::Portal) {
        return Preview {
            endpoint.kind == LinkKind::Object ? Preview::Kind::Object
                                              : Preview::Kind::Device,
            initial,
            color,
        };
    }
    if (maker.overworld()) {
        const auto location = overworldCellAt(maker, endpoint.cell);
        const auto* portal = maker.overworldPortalAt(endpoint.cell);
        if (!portal || !location) return std::nullopt;
        return Preview {
            .kind = Preview::Kind::Portal,
            .original = initial,
            .color = color,
            .portalScope = portal->scope,
            .overworldPortalPair = portal->overworldPair,
            .overworldPortalScreen = location->screen,
        };
    }
    const auto* portal = findIn(
        maker.editor().portals(), endpoint.cell, &Puzzle::Portal::cell);
    if (!portal) return std::nullopt;
    return Preview { Preview::Kind::Portal, initial, color, portal->scope };
}

RenderFrameData MakerController::buildEditFrame(
    const InputRouter::Frame& input,
    FrameArena& arena,
    const MakerEditFrameEnvironment& environment)
{
    const auto& maker = *session_;
    const auto& editor = maker.editor();
    const auto& keys = input.makerEditor;
    const auto mode =
        maker.strokeActive() ? maker.strokeMode() : strokeModeFor(keys);
    const bool inspecting = isMakerPropertyPanel(panel_);
    const bool editingDecorations = isMakerDecorationPanel(panel_);
    const bool editingTiles = !inspecting && !editingDecorations;
    const bool moving = editingTiles && keys.moving && !keys.pickModifier;
    const bool selectingMoveSource = moving && !editor.pendingMove();
    const bool erasing = selectingMoveSource ||
        (editingTiles && !moving && strokeErases(maker, mode));
    const bool linking = !moving && mode == MakerSession::StrokeMode::Brush &&
        (maker.tool() == MakerSession::Tool::Connect ||
         maker.tool() == MakerSession::Tool::ConnectSelectors);
    const auto hoverCell = editFrameHover(erasing, moving, linking);

    const bool fullOverworld = maker.overworld() && maker.showFullOverworld();
    const auto& world = maker.overworldLayout();
    BoardFootprint bounds {
        .right = static_cast<int>(editor.documentWidth()),
        .bottom = static_cast<int>(editor.documentHeight()),
    };
    uint32_t depth = editor.documentDepth();
    ArenaArray<EditorInput::OverworldNeighbor> neighbors(
        arena, fullOverworld ? world.screens.size() : 0);
    if (fullOverworld) {
        const OverworldSlot active = maker.currentScreenSlot();
        for (const auto& screen : world.screens) {
            if (screen.id == maker.currentScreenId()) continue;
            const auto* definition = maker.overworldDefinition(screen.id);
            if (!definition) continue;
            const GridPosition origin = world.screenOrigin(screen.slot, active);
            neighbors.push_back({
                .screen = screen.id,
                .origin = origin,
                .width = world.screenWidth,
                .height = world.screenHeight,
                .definition = definition,
            });
            bounds.left = std::min(bounds.left, origin.x);
            bounds.top = std::min(bounds.top, origin.y);
            bounds.right = std::max(
                bounds.right, origin.x + static_cast<int>(world.screenWidth));
            bounds.bottom = std::max(
                bounds.bottom, origin.y + static_cast<int>(world.screenHeight));
            depth = std::max(
                depth, static_cast<uint32_t>(definition->layers.size()));
        }
    }

    EditorInput scene {
        .manifest = assetManifest_,
        .editor = editor,
        .settings = presentationSettings_,
        .ambientLife = true,
        .animations = environment.animations,
        .showDebugView = showDebugView_,
        .hoverCell = hoverCell,
        .hoverDecoration = editingDecorations ? hoveredMesh_ : std::nullopt,
        .deleting = erasing &&
            (!maker.placingTileDecoration() || selectingMoveSource),
        .selectingMoveSource = selectingMoveSource,
        .allowBoardExpansion = false,
        .worldAnimationTimeSeconds = environment.worldAnimationTimeSeconds,
        .animationTransitionTimeSeconds =
            environment.animationTransitionTimeSeconds,
        .useNumberedGroundMaps = false,
        .overworldNeighbors = neighbors,
        .selectorState = environment.selectorState,
        .groundGeometryCache = environment.groundGeometryCache,
        .isolateActiveLayer = !elevatorPlacement_ && !inspecting &&
            maker.tool() == MakerSession::Tool::Connect &&
            maker.linkLayerIsolated(),
        .linkColorPreview = linkColorPreview(),
        .allowOverworldScreenExpansion = fullOverworld &&
            !maker.placingTileDecoration() && !editingDecorations,
        .previewOverworldSelector =
            !inspecting && maker.placingSelector() && !moving && !erasing,
        .pickOverworldPortals = maker.overworld(),
        .pickOverworldSelectors = maker.overworld(),
        .decorationPreviews = std::span<const Puzzle::Decoration> {},
        .moodLibrary = &moodLibrary_,
        .groundMaskPreviews = maker.groundMaskTargets(),
        .decorationPickFilter = decorationPickFilter(),
    };
    if (maker.overworld())
        scene.overworldScreen = maker.currentScreenId();
    else
        scene.backgroundIslands = previewedIslands(*session_);
    if (draftDialog_ && showsResizePreview(draftDialog_->mode))
        scene.resizePreview = view_.boardResize();
    if (hoverCell && !erasing && !moving &&
        (maker.placingTileDecoration() || maker.placingMeshDecoration())) {
        scene.decorationPreviews =
            maker.decorationPlacementPreviewsView(*hoverCell);
    }
    if (levelDrag_) {
        scene.lightingPreview = levelDrag_->lighting;
        scene.waterLookPreview = levelDrag_->water;
        scene.weatherPreview = levelDrag_->weather;
        if (auto& lighting = scene.lightingPreview;
            lighting && lighting->customMood) {
            lighting->customMood = moodLibrary_.resolve(*lighting->customMood);
        }
    }
    if (moodDialog_) scene.lightingPreview = moodDialog_->preview();
    if (elevatorPlacement_) {
        scene.elevatorRoutePreview = EditorInput::ElevatorRoutePreview {
            elevatorPlacement_->cell, elevatorPlacement_->stops
        };
    }
    RenderFrameData frame = RenderFrameBuilder::buildEditor(scene, arena);
    previewLightColor(frame);
    frame.gridOverlay = { { 0.10f, 0.12f, 0.14f, 0.78f }, 2.0f };
    boardFootprint_ = bounds;
    frameEditCamera(frame, depth);
    return frame;
}

void MakerController::previewLightColor(RenderFrameData& frame) const
{
    const auto* edited = colorDialog_
        ? std::get_if<ColorDialog::MeshLight>(&colorDialog_->target)
        : nullptr;
    if (!edited) return;
    for (std::size_t i = 0; i < frame.lighting.pointLightCount; ++i) {
        auto& light = frame.lighting.pointLights[i];
        if (light.emitterTileIndex &&
            frame.tiles[*light.emitterTileIndex].editorDecorationIndex ==
                edited->decoration) {
            light.color = colorPicker_.color();
        }
    }
}

void MakerController::frameEditCamera(RenderFrameData& frame, uint32_t depth)
{
    const auto& maker = *session_;
    const auto& editor = maker.editor();
    const bool resizing =
        draftDialog_ && showsResizePreview(draftDialog_->mode);
    if (cameraDialog_) {
        const CameraAngles preview =
            cameraDialog_->angles.value_or(CameraAngles {});
        frame.cameraPitchDegrees = preview.pitchDegrees;
        frame.cameraYawDegrees = preview.yawDegrees;
    }
    if (maker.overworld()) {
        // Keep the projection stable under the cursor until the brush is
        // released.
        if (!maker.strokeActive() || !overworldCameraExtent_) {
            const auto& bounds = *boardFootprint_;
            overworldCameraExtent_ = RenderFrameData::CameraExtent {
                .originX = bounds.left - 1,
                .originY = bounds.top - 1,
                .originZ = -1,
                .width = static_cast<uint32_t>(bounds.right - bounds.left + 2),
                .height =
                    static_cast<uint32_t>(bounds.bottom - bounds.top + 2),
                .depth = depth + 1,
            };
        }
        frame.cameraExtent = overworldCameraExtent_;
    } else if (!resizing) {
        // The camera panel previews what players will see. Otherwise a board
        // without a set zoom keeps a cell of space around it to work in.
        const auto zoom = !cameraDialog_ ? editor.zoom()
            : cameraDialog_->zoom        ? cameraDialog_->zoom
                                  : std::optional { editor.automaticZoom() };
        frame.cameraExtent = zoom
            ? RenderFrameBuilder::cameraExtent(*zoom)
            : RenderFrameData::CameraExtent {
                  .originX = -1,
                  .originY = -1,
                  .originZ = -1,
                  .width = frame.boardWidth + 2,
                  .height = frame.boardHeight + 2,
                  .depth = frame.boardDepth + 1,
              };
    }
    if (!cameraDialog_ && !resizing) viewportCamera_.apply(frame);
    detachedCamera_.apply(frame);
}

} // namespace sokoban
