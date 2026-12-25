#include "engine/Application.hpp"

#include "engine/EffectLights.hpp"
#include "engine/Lookup.hpp"
#include "engine/PerformanceFixtures.hpp"
#include "engine/RenderFrameBuilder.hpp"
#if SOKOBAN_ENABLE_DEBUG_UI
#include "engine/ApplicationTools.hpp"
#endif

#include <utility>

// Building the frame that shows whatever is on screen: the board being
// played, the developer editor's document, a Maker board, or the preview of a
// puzzle at its selector.

namespace sokoban {
namespace {

// Points a frame at the part of an overworld in view. The frame's input keeps
// referring to `map` and `view`.
void showOverworldView(RenderFrameBuilder::GameplayInput& input,
    const OverworldMap& map, const OverworldView& view, FrameArena& arena)
{
    input.overworldLighting = view.lighting;
    input.overworldWaterLook = view.waterLook;
    input.overworldWeather = view.weather;
    input.overworldWeatherStrength = view.weatherStrength;
    input.overworldLevelType = view.levelType;
    input.overworldIslandBiome = view.islandBiome;
    input.worldGridBackgroundIslands = true;
    input.cameraExtent = view.cameraExtent;
    input.cameraExtentTransitionTarget = view.overviewCameraExtent;
    input.cameraExtentTransitionProgress = view.overviewProgress;
    input.cameraOffset = view.cameraOffset;
    input.visibleCell = [&map, &view](GridPosition3 cell) {
        const auto owner = map.screenAt(cell);
        return owner && contains(view.visibleScreens, *owner);
    };
    ArenaArray<RenderFrameBuilder::GameplayInput::GroundSplatRegion> regions(
        arena, view.visibleScreens.size());
    for (const OverworldScreenId id : view.visibleScreens) {
        if (const auto* screen = map.screen(id)) {
            regions.push_back({
                .screenId = id,
                .origin = screen->origin,
                .width = map.layout().screenWidth,
                .height = map.layout().screenHeight,
                .definition = &screen->definition,
            });
        }
    }
    input.groundSplatRegions = regions;
}

} // namespace

FrameArena& Application::beginRenderFrameArena()
{
    renderFrameArenaIndex_ =
        (renderFrameArenaIndex_ + 1) % renderFrameArenas_.size();
    FrameArena& arena = renderFrameArenas_[renderFrameArenaIndex_];
    arena.reset();
    return arena;
}

RenderFrameData Application::buildRenderFrame(const InputRouter::Frame& input, FrameArena& arena)
{
    frameEffectMetrics_.reset();
    if (maker_.playing()) {
        return buildMakerPlaytestFrame(arena);
    }
    if (ui_.drawData().sceneViewport && maker_.hasSession()) {
        RenderFrameData frame = maker_.buildEditFrame(input, arena, {
            .animations = &animationCatalog_,
            .worldAnimationTimeSeconds = played_.presentation.worldAnimationTimeSeconds(),
            .animationTransitionTimeSeconds = played_.presentation.animationTransitionTimeSeconds(),
            .selectorState = [this](PuzzleId target) {
                return PuzzleSelectorViewState {
                    .status = puzzleCatalog_.find(target) ? PuzzleSelectorStatus::Playable
                                                          : PuzzleSelectorStatus::Unavailable,
                };
            },
            .groundGeometryCache = &editorGroundGeometryCache_,
        });
        warmEditedModuleBodies(frame);
        return frame;
    }
    if (options_.evidenceEffects == "rock-scratches" || options_.evidenceGroundRimFixture) {
        return buildEvidenceBoard(arena);
    }
#if SOKOBAN_ENABLE_DEBUG_UI
    if (std::optional<RenderFrameData> preview =
            tools_->animationPreviewDebugUi.previewFrame(
                assetManifest_, presentationSettings_, &arena)) {
        tools_->detachedCamera.apply(*preview);
        return std::move(*preview);
    }
    if (editingDocument()) {
        RenderFrameData frame = buildEditorRenderFrame(input.editor, arena);
        tools_->detachedCamera.apply(frame);
        warmEditedModuleBodies(frame);
        return frame;
    }
#endif
    return played_.puzzle.width() == 0 ? RenderFrameData {} : buildGameplayFrame(arena);
}

void Application::warmEditedModuleBodies(const RenderFrameData& frame)
{
    // A played puzzle asks only for the ground and cliff bodies it draws. An
    // edit can change which body any neighbouring cell selects, and one that
    // is not loaded yet would leave its cell empty for a few frames, so an
    // edited board keeps every body of the variants it uses loaded. Hover
    // previews are tiles of the frame too, which warms a variant as soon as
    // the brush shows it.
    const uint64_t variants = moduleBodyVariantsInFrame(frame);
    const uint64_t unwarmed = variants & ~editedModuleVariantsWarmed_;
    if (unwarmed == 0) {
        return;
    }
    editedModuleVariantsWarmed_ |= unwarmed;
    renderer_.warmAssets(
        renderAssetRequirementsForModuleVariants(unwarmed, assetManifest_));
}

RenderFrameBuilder::GameplayInput Application::playedBoardInput(PlayedBoard& board) const
{
    const GameplaySession& session = board.session;
    const GameplayPresentation& presentation = board.presentation;
    const bool moving = session.moving();
    const auto& activation = session.activationPreview(board.puzzle);
    const auto& projectedActivation = session.activationPreview(board.puzzle, true);
    return {
        .manifest = assetManifest_,
        .puzzle = board.puzzle,
        .state = session.state(),
        .activeHeroController = session.activeHeroController(),
        .moving = moving,
        .projectedState = session.projectedStateView(),
        .presentation = presentation,
        .settings = presentationSettings_,
        .ambientLife = true,
        .animations = &animationCatalog_,
        .conveyorBeltScrollOffset =
            presentation.conveyorBeltScrollOffset(session.stepDurationSeconds()),
        .cameraPitchDegrees = presentation.cameraPitchDegrees(),
        .cameraYawDegrees = presentation.cameraYawDegrees(),
        .cachedActivationPreviews = true,
        .activationPreview = activation ? &*activation : nullptr,
        .projectedActivationPreview = moving && projectedActivation ? &*projectedActivation : nullptr,
        .invalidMirrorBeams = session.invalidMirrorBeams(board.puzzle),
        .projectedInvalidMirrorBeams = session.invalidMirrorBeams(board.puzzle, true),
        .invalidMirrorEntities = session.invalidMirrorPreview(board.puzzle).entities,
        .projectedInvalidMirrorEntities = session.invalidMirrorPreview(board.puzzle, true).entities,
        .groundGeometryCache = &board.groundGeometry,
        .moodLibrary = &maker_.moodLibrary(),
    };
}

// The ground a content build processed for this board, for a frame that shows
// its smooth rim.
void Application::attachBuiltGround(RenderFrameData& frame, const PlayedBoard& board, BuiltGround& ground)
{
    const auto& geometry = presentationSettings_.geometry;
    if (!ground.source.empty() && geometry.smoothGroundRim && geometry.processGroundGeometry) {
        frame.processedGroundArtifact = ground.store.get(ground.source, board.puzzle,
            assetManifest_, board.groundGeometry.rebuildCount(), assetRoot_);
    }
}

// Everything that flies, burns and glows around a board being played.
void Application::addBoardEffects(RenderFrameData& frame, PlayedBoard& board, FrameArena& arena)
{
    presentFootfalls(frame, board, arena);
    board.particles.appendRenderData(frame);
    board.turretFlames.appendRenderData(frame, turretParticleEffects_);
    board.beams.appendRenderData(frame, beamEffectTextures_);
    if (options_.evidenceEffects.empty()) {
        frameEffectMetrics_ = board.effectMetrics();
    }
    // Once everything that glows is in the frame, the flames last.
    appendEffectLights(frame, presentationSettings_);
}

Application::PlayedOverworld Application::playedOverworld() const
{
#if SOKOBAN_ENABLE_DEBUG_UI
    if (const OverworldMap* draft = tools_->puzzleEditor.draftOverworldMap()) {
        return { .map = draft,
            .screen = CampaignSession::sharedPlayerScreen(*draft, played_.session.state()) };
    }
#endif
    // Playing a puzzle draft leaves the campaign where it is. An overworld
    // underneath it lends the draft neither its camera nor its screens.
    if (playingEditorDraft() || !campaign_.inOverworld() || !overworldMap_) {
        return {};
    }
    return { .map = &*overworldMap_, .campaign = true, .screen = campaign_.activeOverworldScreen() };
}

CameraAngles Application::gameplayCameraAngles() const
{
#if SOKOBAN_ENABLE_DEBUG_UI
    if (editingDocument()) {
        return tools_->puzzleEditor.cameraAngles().value_or(CameraAngles {});
    }
#endif
    const PlayedOverworld overworld = playedOverworld();
    if (overworld.map && overworld.screen) {
        if (const auto* screen = overworld.map->screen(*overworld.screen)) {
            return screen->definition.cameraAngles.value_or(CameraAngles {});
        }
    }
    return played_.puzzle.cameraAngles().value_or(CameraAngles {});
}

RenderFrameData Application::buildGameplayFrame(FrameArena& arena)
{
    const bool draft = playingEditorDraft();
    const auto& players = played_.presentation.players();
    const PlayedOverworld overworld = playedOverworld();
    RenderFrameBuilder::GameplayInput input = playedBoardInput(played_);
    // The input refers to the view, which has to outlive the build.
    std::optional<OverworldView> view;
    if (overworld.map && overworld.screen && !players.empty()) {
        view = calculateOverworldView(*overworld.map, *overworld.screen,
            input.state, input.projectedState, players.front().motion.renderPosition,
            overworldOverviewProgress_, &arena);
        showOverworldView(input, *overworld.map, *view, arena);
    }
    if (draft) {
#if SOKOBAN_ENABLE_DEBUG_UI
        // Draft play does not move the campaign. Select the map belonging to
        // the edited puzzle even when the campaign is in the overworld or on
        // another screen, as the editor's own frame does.
        input.puzzleId = puzzleIdFromPath(tools_->puzzleEditor.loadedDocumentPath());
#endif
    } else if (!campaign_.inOverworld()) {
        input.puzzleId = campaign_.currentPuzzle();
    }
    input.useNumberedGroundMaps = draft || shippedPuzzles_;
    input.selectorState = [this](PuzzleId target) {
        return campaign_.selectorViewState(playerProfile_, target);
    };
    if (overworld.map) {
        input.selectorInstanceState = [this](const Puzzle::PuzzleSelector& selector)
            -> std::optional<PuzzleSelectorViewState> {
            if (!selector.target) return std::nullopt;
            return campaign_.selectorViewState(playerProfile_, *selector.target, selector.id);
        };
    }
    RenderFrameData frame = RenderFrameBuilder::buildGameplay(input, arena);

    const auto& geometry = presentationSettings_.geometry;
    frame.groundChunksRequested = !draft && geometry.groundChunks &&
        geometry.processGroundGeometry && geometry.smoothGroundRim;
    frame.groundChunkMeshoptimizer = geometry.groundChunkMeshoptimizer;
    if (!draft) attachBuiltGround(frame, played_, playedGround_);
    if (overworld.campaign && view) {
        appendOverworldFogVolumes(frame.overworldFogVolumes, *overworld.map, view->visibleScreens,
            playerProfile_.overworldDiscovery.screens, overworldFogReveal_);
    }
    addBoardEffects(frame, played_, arena);
    frame.worldTransitionAmount = worldTransition_.amount();
    appendEvidenceFixtures(frame);
#if SOKOBAN_ENABLE_DEBUG_UI
    tools_->detachedCamera.apply(frame);
#endif
    return frame;
}

RenderFrameData Application::buildMakerPlaytestFrame(FrameArena& arena)
{
    auto& playtest = *maker_.playtest();
    PlayedBoard& board = playtest.activeBoard();
    const auto& players = board.presentation.players();
    const OverworldMap* world = playtest.activeOverworld();
    RenderFrameBuilder::GameplayInput input = playedBoardInput(board);
    std::optional<OverworldView> view;
    if (world && !players.empty()) {
        view = calculateOverworldView(*world, makerPlaytestScreen(*world, input.state),
            input.state, input.projectedState, players.front().motion.renderPosition, 0.0f, &arena);
        showOverworldView(input, *world, *view, arena);
    }
    input.useNumberedGroundMaps = false;
    if (world) {
        input.selectorInstanceState = [this, world](const Puzzle::PuzzleSelector& selector)
            -> std::optional<PuzzleSelectorViewState> {
            const auto* runtime = MakerPuzzleProgress::findSelector(world->selectors(), selector.id);
            return runtime ? PuzzleSelectorViewState { .status = maker_.playtestSelectorStatus(*runtime) }
                           : PuzzleSelectorViewState {};
        };
    }
    RenderFrameData frame = RenderFrameBuilder::buildGameplay(input, arena);
    addBoardEffects(frame, board, arena);
    return frame;
}

std::optional<RenderFrameData> Application::buildPuzzlePreviewRenderFrame(FrameArena& arena)
{
    if (!previewActive_ || !previewTarget_) {
        return std::nullopt;
    }
    RenderFrameBuilder::GameplayInput input = playedBoardInput(preview_);
    // A picture of the puzzle from its authored camera, where nothing lives.
    input.ambientLife = false;
    input.cameraPitchDegrees.reset();
    input.cameraYawDegrees.reset();
    input.puzzleId = previewTarget_;
    input.useNumberedGroundMaps = shippedPuzzles_;
    input.selectorState = [this](PuzzleId target) {
        return campaign_.selectorViewState(playerProfile_, target);
    };
    RenderFrameData frame = RenderFrameBuilder::buildGameplay(input, arena);
    attachBuiltGround(frame, preview_, previewGround_);
    // The preview and live world can contain the same stable actor IDs. Keep
    // their GPU animation instances independent so one idle pose cannot
    // overwrite the other's skinning buffers.
    constexpr uint64_t previewInstanceNamespace = uint64_t { 1 } << 63;
    for (RenderFrameData::Tile& tile : frame.tiles) {
        if (tile.animationInstanceId != 0) {
            tile.animationInstanceId |= previewInstanceNamespace;
        }
    }
    return frame;
}

#if SOKOBAN_ENABLE_DEBUG_UI
// Builds the editor-only frame from the open document, pending move,
// neighbouring overworld screens, and palette selector state.
RenderFrameData Application::buildEditorRenderFrame(
    const InputRouter::EditorInput& editorInput, FrameArena& arena)
{
    const PuzzleEditor& editor = tools_->puzzleEditor;
    const auto& editorPuzzles = editor.puzzleBrowserSnapshot();
    const std::optional<PuzzleEditor::MoveObject>& pendingMove = editor.pendingMove();
    const bool selectingMoveSource = editorInput.moving && !pendingMove;
    const bool movingTile = editorInput.moving && pendingMove &&
        pendingMove->kind == PuzzleEditor::MoveObject::Kind::Tile;
    const std::optional<OverworldScreenId> editedScreen = editor.overworldScreenId();

    // The screens around the edited one, itself left out.
    ArenaArray<RenderFrameBuilder::EditorInput::OverworldNeighbor> neighbors(arena, 8);
    const OverworldMapEditor& topology = tools_->overworldMapEditor;
    const OverworldScreenSpec* active =
        editor.showOverworldNeighbors() && editedScreen && topology.loaded() &&
            tools_->matchingOverworldEditorRoot()
        ? topology.screen(*editedScreen) : nullptr;
    if (active) {
        const auto& layout = topology.layout();
        for (const OverworldScreenSpec& candidate : layout.screens) {
            if (candidate.id == active->id || !slotsMeet(candidate.slot, active->slot)) {
                continue;
            }
            if (const Puzzle::Definition* definition =
                    tools_->groundPaintingNeighborDefinition(candidate.id)) {
                neighbors.push_back({
                    .screen = candidate.id,
                    .origin = layout.screenOrigin(candidate.slot, active->slot),
                    .width = layout.screenWidth,
                    .height = layout.screenHeight,
                    .definition = definition,
                });
            }
        }
    }
    const GameplayPresentation& presentation = played_.presentation;
    return RenderFrameBuilder::buildEditor({
        .manifest = assetManifest_,
        .editor = editor,
        .settings = presentationSettings_,
        .ambientLife = true,
        .animations = &animationCatalog_,
        .showDebugView = tools_->puzzleEditorDebugUi.showDebugView(),
        .hoverCell = tools_->hoverCell,
        .hoverDecoration = tools_->hoverDecoration,
        .deleting = selectingMoveSource ||
            (editorInput.deleting && editor.tool() == PuzzleEditor::Tool::Tiles),
        .selectingMoveSource = selectingMoveSource,
        .editorPreviewTile = movingTile ? std::optional { pendingMove->tile } : std::nullopt,
        .worldAnimationTimeSeconds = presentation.worldAnimationTimeSeconds(),
        .animationTransitionTimeSeconds = presentation.animationTransitionTimeSeconds(),
        .conveyorBeltScrollOffset =
            presentation.conveyorBeltScrollOffset(played_.session.stepDurationSeconds()),
        .puzzleId = puzzleIdFromPath(editor.loadedDocumentPath()),
        .overworldScreen = editedScreen,
        .overworldNeighbors = neighbors,
        .selectorState = [this, &editorPuzzles](PuzzleId target) {
            const bool targetExists = contains(editorPuzzles, target,
                &PuzzleEditor::PuzzleFile::id);
            return PuzzleSelectorViewState {
                .status = targetExists
                    ? playerProfile_.selectorStatus(target)
                    : PuzzleSelectorStatus::Unavailable,
            };
        },
        .groundGeometryCache = &editorGroundGeometryCache_,
        .lightingPreview = tools_->puzzleEditorDebugUi.lightingPreview(tools_->puzzleEditor),
        .moodLibrary = &maker_.moodLibrary(),
    }, arena);
}
#endif

} // namespace sokoban
