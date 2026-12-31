#include "engine/Application.hpp"

#include "engine/ApplicationTools.hpp"
#include "engine/AtomicFile.hpp"
#include "engine/ContentPipeline.hpp"
#include "engine/DebugUi.hpp"
#include "engine/DevSession.hpp"
#include "engine/Log.hpp"
#include "engine/Lookup.hpp"
#include "engine/MakerDraftStore.hpp"
#include "engine/PathText.hpp"
#include "engine/Paths.hpp"
#include "engine/PuzzleProjectStore.hpp"
#include "engine/SolutionStore.hpp"
#include "engine/UserSettingsConfig.hpp"
#include "engine/render/BackgroundIslandBake.hpp"
#include "engine/render/CompressedTextureArtifact.hpp"
#include "engine/render/ImageData.hpp"

#include <SDL3/SDL.h>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <exception>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

// The developer tools' side of the application: their tabs, the document
// being edited and played, and what changes on disk while the game runs. Only
// builds with developer tools compile this file.

namespace sokoban {
namespace {

// Copies an edited source file over its staged copy, so a later load (and
// the next launch) sees it without a content build.
void mirrorIntoRuntime(
    const std::filesystem::path& source,
    const std::filesystem::path& runtime)
{
    std::ifstream stream(source, std::ios::binary);
    if (!stream) {
        throw std::runtime_error("cannot read " + source.string());
    }
    std::ostringstream contents;
    contents << stream.rdbuf();
    std::filesystem::create_directories(runtime.parent_path());
    atomicFile::write(runtime, contents.str());
}

// As the developer session names the editor's tools.
struct SessionTool {
    PuzzleEditor::Tool tool;
    const char* name;
};
constexpr std::array sessionTools {
    SessionTool { PuzzleEditor::Tool::Tiles, "tiles" },
    SessionTool { PuzzleEditor::Tool::Decorations, "decorations" },
    SessionTool { PuzzleEditor::Tool::TileDecorations, "tile-decorations" },
    SessionTool { PuzzleEditor::Tool::Selectors, "selectors" },
};

// How the solution store's messages call the open document: its path inside
// the campaign, or the whole path of one from elsewhere.
std::string draftSolveName(const PuzzleEditor& editor)
{
    const auto& path = editor.loadedDocumentPath();
    if (path.empty()) {
        return "the editor draft";
    }
    const auto root = normalizedPath(editor.sourceCampaignRoot());
    return pathText(isInFolder(path, root) ? path.lexically_relative(root) : path) + " (draft)";
}

} // namespace

void Application::initializeDeveloperTools()
{
    DebugUi::initialize();
    tools_->puzzleEditor.setMoodLibrary(&maker_.moodLibrary());
    // A puzzle saved from the developer editor keeps its islands in step
    // with its board, as one saved from the Maker does.
    tools_->puzzleEditor.setBackgroundIslandBaker(
        [this](const Puzzle::Definition& definition, uint32_t seed) {
            return bakeBackgroundIslands(definition, assetManifest_, seed);
        });
    tools_->overworldMapEditor.setMoodLibrary(&maker_.moodLibrary());
    tools_->initialize(SOKOBAN_SOURCE_CAMPAIGN_DIR, campaign_.currentPuzzle(), animationCatalog_);
    if (const std::optional<DevSession> session = loadDevSession(devSessionPath())) {
        tools_->resumeOnLaunch = session->resumeOnLaunch;
    }
}

void Application::addDeveloperTabs()
{
    DebugUi::addTab("Engine", [this] {
        int completedTargets = 0;
        for (PuzzleId target : campaign_.overworldTargets()) {
            completedTargets += playerProfile_.puzzleCompleted(target) ? 1 : 0;
        }
        tools_->applicationDebugUi.draw({
            .currentPuzzle = campaign_.currentPuzzle().value,
            .inOverworld = campaign_.inOverworld(),
            .completedSelectorTargets = completedTargets,
            .selectorTargetCount = static_cast<int>(
                campaign_.overworldTargets().size()),
            .puzzle = played_.puzzle,
            .gameplaySession = played_.session,
            .input = input_,
            .renderer = renderer_,
            .settings = presentationSettings_,
            .audio = *audioSystem_,
            .saveDiagnostics = saveSlots_.progressDiagnostics(),
            .audioSettings = playerProfile_.settings.audio,
            .updateAudioSettings = [this](
                PlayerProfile::AudioSettings settings,
                bool persist) {
                applySettingsEffects(
                    settingsCoordinator_.applyAudioSettings(settings, persist));
            },
        });
    });
    DebugUi::addTab("Profiler", [this] {
        drawPerformanceSessionControls();
        tools_->profilerDebugUi.draw(renderer_.debugRenderStats());
    });
    DebugUi::addTab("Performance Routes", [this] {
        const bool unsaved = tools_->puzzleEditor.hasUnsavedDocuments() || tools_->overworldMapEditor.dirty() ||
            tools_->splatPainter.dirty() || tools_->assetManifestEditor.dirty() || tools_->animationCatalogEditor.dirty();
        const std::filesystem::path* run = tools_->solutionRouteDebugUi.draw({
            .animations = animationCatalog_,
            .runPending = !requestedSolutionRoute_.empty(),
            .runUnavailable = unsaved
                ? "Save or discard unsaved editor changes before starting an isolated route run." : "",
        });
        if (run != nullptr) requestedSolutionRoute_ = *run;
    });
    DebugUi::addTab("Demo", [this] {
        tools_->demoListDebugUi.draw([this] {
            const auto numbers = campaignLibrary_.defaultPuzzleNumbers();
            std::vector<DemoListDebugUi::Level> levels;
            for (auto& puzzle : MakerDraftStore(saveDirectory_ / "maker-drafts").listPuzzles()) {
                const auto number = numbers.find(puzzle.id);
                levels.push_back({
                    .puzzle = std::move(puzzle.id),
                    .name = std::move(puzzle.name),
                    .number = number == numbers.end() ? std::nullopt : std::optional(number->second.value),
                });
            }
            return levels;
        });
    });
    DebugUi::addMenu("Session", [this] {
        if (ImGui::MenuItem("Demo Levels...")) DebugUi::requestTabFocus("Demo");
        if (ImGui::MenuItem("Performance Routes...")) DebugUi::requestTabFocus("Performance Routes");
        const PuzzleEditor& editor = tools_->puzzleEditor;
        if ((editor.editingDocument() || editor.playingDraft()) &&
            ImGui::MenuItem("Resume Campaign")) {
            resumeCampaign();
        }
        tools_->drawSessionMenu();
    });
    DebugUi::addMenu("Camera", [this] {
        tools_->drawDetachedCameraMenu(window_.nativeHandle(), shownFrame());
    });
    DebugUi::addTopBarControl([this] {
        float speed = settingsCoordinator_.userSettings()
                          .gameplay.simulationSpeed;
        ImGui::SetNextItemWidth(180.0f);
        const bool changed = ImGui::SliderFloat(
            "Simulation speed",
            &speed,
            config::simulationSpeedSliderMinimum,
            config::simulationSpeedSliderMaximum,
            "%.3fx");
        const bool committed = ImGui::IsItemDeactivatedAfterEdit();
        if (changed || committed) {
            applySettingsEffects(
                settingsCoordinator_.applySimulationSpeed(
                    speed, committed));
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
                "Ctrl-click to type any non-negative value, including above "
                "10x. Rendering and editor input remain at normal speed.");
        }
    });
    DebugUi::addTab("Tuning", [this] {
        tools_->tuningDebugUi.draw();
    });
    DebugUi::addTab("Shaders", [this] {
        tools_->shaderReload.draw(renderer_);
    });
    DebugUi::addTab("Log", [this] {
        tools_->logDebugUi.draw();
    });
    DebugUi::addTab("Asset Manifest", [this] {
        tools_->assetManifestDebugUi.draw(
            tools_->assetManifestEditor, *audioSystem_, window_.nativeHandle());
        tools_->drawManifestReloadStatus();
    });
    DebugUi::addTab("Puzzle Editor", [this] {
        tools_->puzzleEditorDebugUi.draw(
            tools_->puzzleEditor,
            tools_->overworldMapEditor,
            tools_->splatPainter,
            settingsCoordinator_.userSettings().input,
            {
            .playDraft = [this](Puzzle puzzleBoard) {
                startEditorDraft(std::move(puzzleBoard), true);
            },
            .resumeCampaign = [this] { resumeCampaign(); },
            .openGroundPainting = [this] { return tools_->openGroundPainting(); },
            .createGroundSplatMap = [this] { return tools_->createGroundSplatMap(); },
            .createGroundBlendMask = [this] { return tools_->createGroundBlendMask(); },
            .prepareGroundBlendMask = [this](std::string_view textureName) {
                return tools_->prepareGroundBlendMask(textureName);
            },
            .assetManifest = [this]() -> const AssetManifest& { return assetManifest_; },
            .tileThumbnail = [this](TileType tile) {
                // VkDescriptorSet is what ImGui's Vulkan backend uses as a
                // texture id; null means "no thumbnail, draw the swatch".
                return reinterpret_cast<uint64_t>(
                    renderer_.tileThumbnail(tile));
            },
            .bakeTileThumbnails = [this] {
                // Deferred, not run here: this callback executes inside the
                // debug UI's ImGui frame, and the bake begins ImGui and UI
                // frames of its own. Nesting them would trip ImGui's
                // frame-scope assertion.
                tools_->bakeThumbnailsRequested = true;
                return true;
            },
            .decorationMeshes = [this]()
                -> const std::vector<DecorationMeshCatalog::Entry>& {
                return tools_->decorationMeshes().entries();
            },
            .decorationMeshStatus = [this]() -> const std::string& {
                return tools_->decorationMeshes().status();
            },
            .refreshDecorationMeshes = [this] { tools_->refreshDecorationMeshes(); },
            .registerDecorationMesh = [this](const std::filesystem::path& relativePath) {
                return tools_->registerDecorationMesh(relativePath);
            },
            }, {
                .sunAzimuthDegrees = presentationSettings_.lighting.sunAzimuthDegrees,
                .sunTiltDegrees = presentationSettings_.lighting.sunTiltDegrees,
            }, &maker_.moodLibrary(), presentationSettings_.lightingPalette());
        tools_->solutions.drawPanel();
    });
    DebugUi::addTab("Animation", [this] {
        if (tools_->animationCatalogDebugUi.draw(
                tools_->animationCatalogEditor,
                assetManifest_,
                tools_->animationPreviewDebugUi,
                renderer_)) {
            animationCatalog_ = tools_->animationCatalogEditor.catalog();
        }
    });
    if (options_.evidenceDebugUi) {
        DebugUi::requestTabFocus("Puzzle Editor");
    }
}

void Application::saveDevSession() const
{
    const PuzzleEditor& editor = tools_->puzzleEditor;
    try {
        sokoban::saveDevSession(devSessionPath(), {
            .resumeOnLaunch = tools_->resumeOnLaunch,
            .editorDocument = editor.loadedDocumentPath(),
            .editingDocument = editor.editingDocument(),
            .activeLayer = static_cast<int>(editor.activeLayer()),
            .tool = std::ranges::find(sessionTools, editor.tool(), &SessionTool::tool)->name,
        });
    } catch (const std::exception& error) {
        log::warning(log::Category::Editor)
            << "Could not save the developer session: " << error.what();
    }
}

std::filesystem::path Application::devSessionPath() const
{
    return saveSlots_.directory() / "dev-session.json";
}

// Opens the document --edit names, with the tool and layer it was left with.
void Application::openLaunchDocument()
{
    PuzzleEditor& editor = tools_->puzzleEditor;
    std::filesystem::path path = options_.editDocument;
    if (path.is_relative() && !std::filesystem::exists(path)) {
        // Accept paths relative to the repository as well as the
        // working directory: campaign/puzzles/puzzle17.scr.
        path = std::filesystem::path(SOKOBAN_SOURCE_CAMPAIGN_DIR).parent_path() / path;
    }
    editor.selectDocument(path);
    if (!editor.openDocument(path)) {
        log::warning(log::Category::Editor)
            << "Could not open " << path.string()
            << " for editing: " << editor.status();
        return;
    }
    const auto session = loadDevSession(devSessionPath());
    if (session && session->resumeOnLaunch && session->editorDocument == editor.loadedDocumentPath()) {
        const auto tool = std::ranges::find(sessionTools, session->tool, &SessionTool::name);
        editor.setTool(tool == sessionTools.end() ? PuzzleEditor::Tool::Tiles : tool->tool);
        editor.setActiveLayer(session->activeLayer);
    }
    editor.setEditingDocument(true);
    tools_->puzzleEditorDebugUi.initialize(editor);
    log::info(log::Category::Editor)
        << "Editing " << path.string() << " (layer "
        << editor.activeLayer() << ")";
}

bool Application::bakeTileThumbnails()
{
    // The offline bake requests each icon's assets separately. Startup world
    // prefetches would also drain here and exhaust the shared upload ring.
    renderer_.cancelQueuedAssetPrefetches();
    return tools_->bakeTileThumbnails(ui_, presentationSettings_, animationCatalog_, window_.sizeInPixels());
}

// Serviced between frames, where no ImGui or UI frame is open.
void Application::serviceDeveloperTools(std::uint64_t renderedFrames)
{
    if (gameplayRouteMode()) return;
    if (tools_->bakeThumbnailsRequested) {
        tools_->bakeThumbnailsRequested = false;
        (void)bakeTileThumbnails();
        // The bake drives its own frames. Do not use an older gameplay
        // frame for editor picking or gizmo projection afterward.
        preparedRenderFrame_.reset();
        // The files on disk changed, so drop what the palette already
        // loaded; it would otherwise keep showing the old pictures until
        // the next launch.
        renderer_.invalidateTileThumbnails();
    }
    tools_->shaderReload.service(renderer_);
    observeEditorPuzzlePublications();
    if (renderedFrames > 0) {
        serviceSourceWatcher();
    }
    tools_->solutions.service();
}

void Application::resumeCampaign()
{
    tools_->splatPainter.close();
    tools_->draftExitConfirmationOpen = false;
    if (draftWorldLoaded_ || puzzleCatalogStale_) {
        if (!draftWorldLoaded_) {
            checkpointCurrentWorld(false);
        }
        loadCurrentWorld();
    } else {
        tools_->puzzleEditor.setEditingDocument(false);
        tools_->hoverCell.reset();
        tools_->pickedCell.reset();
        upcomingAssetPrefetchPending_ = true;
    }
    DebugUi::requestGameViewportFocus();
}

void Application::startEditorDraft(Puzzle puzzleBoard, bool fromAuthoredStart)
{
    // F5 can return to the editor while the draft still owns the gameplay
    // session. Save the campaign before the first draft replaces that session.
    if (!draftWorldLoaded_) {
        checkpointCurrentWorld(true);
        draftWorldLoaded_ = true;
    }
    // A puzzle draft keeps the campaign wherever it currently is,
    // so derive its render assets from the edited document rather
    // than from the unrelated campaign location. Composed
    // overworld drafts select maps through their per-screen
    // regions instead.
    const std::optional<PuzzleId> draftLocation =
        tools_->puzzleEditor.draftOverworldMap()
        ? std::nullopt
        : puzzleIdFromPath(
              tools_->puzzleEditor.loadedDocumentPath());
    // Playing a draft leaves the document view; a half-finished
    // paint session would otherwise keep painting on the puzzle
    // being played.
    tools_->splatPainter.close();
    (void)applyPuzzle(
        std::move(puzzleBoard), nullptr, draftLocation);
    campaign_.markWorldLoaded();
    if (tools_->puzzleEditor.draftOverworldMap()) {
        played_.session.setActionAdmissionPolicy(
            [this](const GameState& state) {
                const OverworldMap* map =
                    tools_->puzzleEditor.draftOverworldMap();
                return map &&
                    overworldActionStateAllowed(*map, state);
            });
    } else if (fromAuthoredStart && !tools_->puzzleEditor.editingOverworld() &&
        developerFilesWritable()) {
        solveCapture_ = std::make_unique<solution::SolveToStore>(solution::SolveToStore {
            .name = draftSolveName(tools_->puzzleEditor),
            .definition = tools_->puzzleEditor.documentDefinition(),
            .playingDraft = true,
        });
    }
}

void Application::playEditorDraft(std::optional<GridPosition3> heroStart)
{
    if (std::optional<Puzzle> puzzleBoard =
            tools_->puzzleEditor.beginDraftPlayback(
                &tools_->overworldMapEditor, heroStart)) {
        startEditorDraft(std::move(*puzzleBoard), !heroStart);
    }
}

void Application::configureSourceWatcher()
{
    const std::filesystem::path sourceAssets = SOKOBAN_SOURCE_ASSET_DIR;
    SourceWatcher& watcher = tools_->sourceWatcher;
    watcher.watchTree(SOKOBAN_SOURCE_CAMPAIGN_DIR, { ".scr", ".json" }, true);
    std::vector<std::filesystem::path> files {
        sourceAssets / "manifest.json",
        sourceAssets / "animation_catalog.json",
    };
    for (const AssetManifest::Texture& texture : assetManifest_.textures()) {
        files.push_back(sourceAssets / texture.path);
    }
    watcher.setWatchedFiles(files);
    (void)watcher.poll();
    log::info(log::Category::Assets)
        << "Watching " << watcher.watchedCount()
        << " source files for edits made outside the game.";
}

void Application::observeEditorPuzzleSaves()
{
    const auto revision = tools_->puzzleEditor.sourcePuzzleSaveRevision();
    if (developerFilesWritable() && revision != editorSourcePuzzleSaveRevision_) {
        editorSourcePuzzleSaveRevision_ = revision;
        tools_->solutions.requestReconcile();
    }
}

void Application::observeEditorPuzzlePublications()
{
    observeEditorPuzzleSaves();
    const auto puzzleRevision = tools_->puzzleEditor.runtimePublicationRevision();
    const auto overworldRevision = tools_->overworldMapEditor.runtimePublicationRevision();
    if (puzzleRevision == editorPuzzlePublicationRevision_ &&
        overworldRevision == editorOverworldPublicationRevision_) {
        return;
    }
    editorPuzzlePublicationRevision_ = puzzleRevision;
    editorOverworldPublicationRevision_ = overworldRevision;
    if (activeCampaign_.contentRoot == assetRoot_ / "campaign") invalidatePuzzleCatalog();
}

void Application::invalidatePuzzleCatalog()
{
    // The active world still uses the old topology until a world load.
    puzzleCatalogStale_ = true;
    clearPuzzlePreview();
    playedGround_.store.invalidate();
    previewGround_.store.invalidate();
    renderer_.cancelQueuedAssetPrefetches();
}

void Application::serviceSourceWatcher()
{
    // Smoke and evidence runs must see exactly the staged content.
    if (!developerFilesWritable()) {
        return;
    }
    const std::uint64_t now = SDL_GetTicks();
    if (now - tools_->lastSourcePollTicks < 500) {
        return;
    }
    tools_->lastSourcePollTicks = now;
    if (!tools_->sourceWatcherConfigured) {
        tools_->sourceWatcherConfigured = true;
        configureSourceWatcher();
        // Puzzles may have changed while the game was closed.
        tools_->solutions.requestReconcile();
        return;
    }
    static const std::filesystem::path sourceCampaign = SOKOBAN_SOURCE_CAMPAIGN_DIR;
    static const std::filesystem::path sourceAssets = SOKOBAN_SOURCE_ASSET_DIR;
    std::vector<std::filesystem::path> changedPuzzles;
    for (const std::filesystem::path& changed : tools_->sourceWatcher.poll()) {
        try {
            const std::filesystem::path relativeToCampaign =
                changed.lexically_relative(sourceCampaign);
            if (!relativeToCampaign.empty() &&
                *relativeToCampaign.begin() != "..") {
                if (*relativeToCampaign.begin() != "Deleted") {
                    changedPuzzles.push_back(changed);
                }
                continue;
            }
            if (changed == (sourceAssets / "manifest.json").lexically_normal()) {
                reloadSourceManifest(changed);
                continue;
            }
            if (changed ==
                (sourceAssets / "animation_catalog.json").lexically_normal()) {
                reloadSourceAnimationCatalog(changed);
                continue;
            }
            for (const AssetManifest::Texture& texture :
                 assetManifest_.textures()) {
                if ((sourceAssets / texture.path).lexically_normal() ==
                    changed) {
                    reloadSourceTexture(changed, texture.name, texture.path);
                    break;
                }
            }
        } catch (const std::exception& error) {
            log::error(log::Category::Assets)
                << "Could not reload " << changed.string() << ": "
                << error.what();
        }
    }
    if (!changedPuzzles.empty()) {
        try {
            reloadSourcePuzzles(changedPuzzles);
        } catch (const std::exception& error) {
            log::error(log::Category::Assets)
                << "Could not reload source puzzles: " << error.what();
        }
    }
}

void Application::reloadSourcePuzzles(
    const std::vector<std::filesystem::path>& sources)
{
    const std::filesystem::path sourceCampaign = SOKOBAN_SOURCE_CAMPAIGN_DIR;
    const std::filesystem::path runtimeCampaign = assetRoot_ / "campaign";
    const auto result = PuzzleProjectStore::publishRuntime(sourceCampaign, runtimeCampaign);
    if (!result.succeeded) {
        throw std::runtime_error(result.message);
    }
    if (activeCampaign_.contentRoot == runtimeCampaign) invalidatePuzzleCatalog();
    // A saved draft may now match a recording waiting in solutions/drafts/.
    tools_->solutions.requestReconcile();

    PuzzleEditor& editor = tools_->puzzleEditor;
    const std::filesystem::path& document = editor.loadedDocumentPath();
    if (contains(sources, document)) {
        if (editor.dirty()) {
            log::warning(log::Category::Editor)
                << document.filename().string()
                << " changed on disk; the editor keeps your unsaved draft.";
        } else if (std::filesystem::is_regular_file(document) && editor.reloadFromDisk()) {
            log::info(log::Category::Editor)
                << "Reloaded " << document.filename().string()
                << " in the editor after it changed on disk.";
        }
    }

    if (activeCampaign_.contentRoot != runtimeCampaign || !campaign_.gameLoaded() || campaign_.inOverworld() ||
        editor.editingDocument() || editor.playingDraft() || worldTransition_.active()) {
        return;
    }
    const auto currentScreen = puzzlePath(campaign_.currentPuzzle());
    const auto currentSource = sourceCampaign / currentScreen.lexically_relative(runtimeCampaign);
    if (!contains(sources, currentSource.lexically_normal())) {
        return;
    }
    campaign_.writeCheckpoint(playerProfile_, played_.session.snapshot());
    loadCurrentWorld();
    log::info(log::Category::Gameplay)
        << "Reloaded gameplay after its source puzzles changed.";
}

void Application::reloadSourceTexture(
    const std::filesystem::path& source,
    const std::string& textureName,
    const std::string& relativePath)
{
    const std::filesystem::path runtime = assetRoot_ / relativePath;
    mirrorIntoRuntime(source, runtime);
    // Prepared (BC7) copies of the old pixels would otherwise win on the
    // next load.
    invalidateCompressedTextureArtifactsForSource(assetRoot_, relativePath);
    (void)refreshContentPackageIndex(assetRoot_);
    const RenderTexture texture =
        assetManifest_.findTextureIdByName(textureName);
    // A texture that is not resident yet picks the file up when it loads.
    const bool updated = !texture.isNone() &&
        renderer_.updateTexture(texture, loadRgbaImage(runtime));
    log::info(log::Category::Assets)
        << "Reloaded texture " << textureName
        << (updated ? "" : " (loads on first use)");
}

void Application::reloadSourceManifest(const std::filesystem::path& source)
{
    AssetManifest updated = AssetManifest::loadFromFile(source);
    if (assetManifest_ == updated) {
        // An edit that needed a restart may have been reverted.
        if (!tools_->manifestReloadStatus.empty()) {
            tools_->manifestReloadStatus =
                "manifest.json matches the running game again.";
        }
        return;
    }
    if (!assetManifest_.adoptLiveFields(updated)) {
        tools_->manifestReloadStatus =
            "manifest.json changed in a way that needs a restart (a model, "
            "texture, animation, role or tile model). Tile scales and "
            "volumes apply live.";
        log::warning(log::Category::Assets) << tools_->manifestReloadStatus;
        return;
    }
    mirrorIntoRuntime(source, assetRoot_ / "manifest.json");
    (void)refreshContentPackageIndex(assetRoot_);
    presentationSettings_.applyTileScales(assetManifest_);
    playedGround_.store.invalidate();
    previewGround_.store.invalidate();
    // A scale decides whether a ground cell draws a native body, which the
    // overworld planner resolved with the old ones.
    overworldTransitionPlanner_.reset();
    upcomingAssetPrefetchPending_ = true;
    audioSystem_->applyManifestVolumes();
    tools_->manifestReloadStatus =
        "Applied manifest.json live (tile scales and volumes).";
    log::info(log::Category::Assets) << tools_->manifestReloadStatus;
}

void Application::reloadSourceAnimationCatalog(
    const std::filesystem::path& source)
{
    AnimationCatalogEditor& editor = tools_->animationCatalogEditor;
    if (editor.dirty()) {
        log::warning(log::Category::Assets)
            << "animation_catalog.json changed on disk; the Animation tab "
               "keeps your unsaved edits.";
        return;
    }
    if (!editor.reload(assetManifest_)) {
        log::warning(log::Category::Assets) << editor.status();
        return;
    }
    mirrorIntoRuntime(source, assetRoot_ / "animation_catalog.json");
    (void)refreshContentPackageIndex(assetRoot_);
    animationCatalog_ = editor.catalog();
    log::info(log::Category::Assets)
        << "Reloaded animation_catalog.json after it changed on disk.";
}

void Application::handleDraftPlaybackShortcuts(const InputRouter::Frame& input)
{
    if (worldTransition_.active()) {
        return;
    }
    if (input.toggleDraftPlaybackPressed && playingEditorDraft()) {
        tools_->stopDraftPlayback();
    } else if (!editingDocument()) {
        return;
    } else if (input.toggleDraftPlaybackPressed) {
        playEditorDraft(std::nullopt);
    } else if (input.playDraftFromCursorPressed) {
        // Off the board, the editor reports that the cursor must be on it.
        playEditorDraft(
            tools_->pickedCell.value_or(GridPosition3 { -1, -1, 0 }));
    }
}

} // namespace sokoban
