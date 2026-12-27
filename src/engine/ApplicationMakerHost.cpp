#include "engine/Application.hpp"

#include "engine/render/CameraConfig.hpp"
#include "engine/render/ImageData.hpp"
#if SOKOBAN_ENABLE_DEBUG_UI
#include "engine/ApplicationTools.hpp"
#endif

#include <SDL3/SDL.h>

#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// The application as the Maker sees it: the renderer, the window, the shell
// and the game systems a Test Play borrows.

namespace sokoban {

std::optional<MakerSceneCamera> Application::sceneCamera()
{
    if (!preparedRenderFrame_) return std::nullopt;
    const auto& frame = *preparedRenderFrame_;
    return MakerSceneCamera {
        .position = frame.cameraPosition,
        .forward = frame.cameraForward,
        .right = frame.cameraRight,
        .verticalFovDegrees = frame.cameraVerticalFovDegrees,
        .valid = frame.cameraValid,
    };
}

std::optional<GridPosition3> Application::pickCell(Vec2 position, UiRect scene)
{
    if (!preparedRenderFrame_) return std::nullopt;
    return renderer_.pickIsoGridCell(*preparedRenderFrame_, position, scene);
}

std::optional<Vec3> Application::pickGroundPoint(Vec2 position, UiRect scene)
{
    if (!preparedRenderFrame_) return std::nullopt;
    return renderer_.pickIsoGroundPoint(*preparedRenderFrame_, position, scene);
}

std::optional<ImageData> Application::loadGroundMask(std::string_view name)
{
    const auto texture = assetManifest_.findTextureIdByName(name);
    if (texture.isNone()) return std::nullopt;
    const auto& entry = assetManifest_.textures().at(texture.index());
    return loadRgbaImage(assetRoot_ / entry.path);
}

std::optional<std::size_t> Application::pickMeshDecoration(Vec2 position, UiRect scene)
{
    if (!preparedRenderFrame_) return std::nullopt;
    return renderer_.pickDecoration(*preparedRenderFrame_, position, scene);
}

std::optional<GridPosition3> Application::pickPortalCell(Vec2 position, UiRect scene)
{
    if (!preparedRenderFrame_) return std::nullopt;
    return renderer_.pickIsoPortalCell(*preparedRenderFrame_, position, scene);
}

std::optional<GridPosition3> Application::pickCellOnPlane(Vec2 position, UiRect scene, int layer)
{
    if (!preparedRenderFrame_) return std::nullopt;
    return renderer_.pickIsoGridCellOnPlane(*preparedRenderFrame_, position, scene, layer);
}

std::optional<Vec2> Application::projectToScene(Vec3 worldPoint, UiRect scene)
{
    if (!preparedRenderFrame_) return std::nullopt;
    return renderer_.projectToPixels(*preparedRenderFrame_, worldPoint, scene);
}

std::optional<UiRect> Application::primaryPlayerBounds()
{
    if (!preparedRenderFrame_) return std::nullopt;
    return renderer_.primaryPlayerBoundsToPixels(*preparedRenderFrame_);
}

bool Application::boardAssetsLoading()
{
    // Background warming is not the board loading: only what the frame on
    // screen is still missing.
    return renderer_.assetLoadingStats().visiblePendingAssets != 0;
}

std::filesystem::path Application::sourceCampaignPublishRoot() const
{
#if SOKOBAN_ENABLE_DEBUG_UI
    if (developerFilesWritable()) return SOKOBAN_SOURCE_CAMPAIGN_DIR;
#endif
    return {};
}

#if SOKOBAN_ENABLE_DEBUG_UI
void Application::publishSourceCampaign(const CampaignLibrary& library, const CampaignInfo& campaign,
    const std::filesystem::path& root)
{
    // A verification job may still be reading the campaign tree we are about to replace.
    tools_->solutions.flush();
    MakerHost::publishSourceCampaign(library, campaign, root);
    tools_->solutions.requestReconcile();
}
#endif

bool Application::recordsSolutions() const
{
#if SOKOBAN_ENABLE_DEBUG_UI
    return developerFilesWritable();
#else
    return false;
#endif
}

void Application::savePlaytestSolution(solution::SolveToStore solve)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    if (developerFilesWritable()) tools_->solutions.save(std::move(solve));
#else
    (void)solve;
#endif
}

std::vector<solution::Solution> Application::recordedSolutions(
    const Puzzle::Definition& definition, std::string_view name)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    return tools_->solutions.find(definition, name);
#else
    (void)definition;
    (void)name;
    return {};
#endif
}

std::vector<std::filesystem::path> Application::unregisteredDecorationMeshes()
{
    std::vector<std::filesystem::path> paths;
#if SOKOBAN_ENABLE_DEBUG_UI
    tools_->refreshDecorationMeshes();
    for (const auto& mesh : tools_->decorationMeshes().entries())
        if (!mesh.registered()) paths.emplace_back(mesh.relativePath);
#endif
    return paths;
}

std::optional<std::string> Application::registerDecorationMesh(const std::filesystem::path& path)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    return tools_->registerDecorationMesh(path);
#else
    (void)path;
    return std::nullopt;
#endif
}

RenderTexture Application::tileThumbnail(TileType tile)
{
    return renderer_.makerTileThumbnail(tile);
}

RenderTexture Application::rockThumbnail(GroundBodySet rock)
{
    return renderer_.makerRockThumbnail(rock);
}

SDL_Window* Application::window()
{
    return window_.nativeHandle();
}

Vec2 Application::windowSize()
{
    return window_.size();
}

Vec2 Application::windowPixelSize()
{
    return window_.sizeInPixels();
}

float Application::displayScale()
{
    return SDL_GetWindowDisplayScale(window_.nativeHandle());
}

bool Application::optionsOpen()
{
    return optionsMenu_.isOpen();
}

void Application::saveMakerUiScale(int percent)
{
    auto settings = settingsCoordinator_.userSettings();
    settings.video.makerUiScalePercent = percent;
    applySettingsEffects(settingsCoordinator_.applyUserSettings(settings));
}

void Application::requestBack()
{
    handleShellEvent(ShellBackPressed {});
}

void Application::configurePlaytest(GameplaySession& session, GameplayPresentation& presentation)
{
    session.setStepDurationSeconds(played_.session.stepDurationSeconds());
    session.setStepRates(played_.session.stepRates());
    presentation.setAnimationCatalog(&animationCatalog_);
    // A new board: its heroes' feet are wherever they are, not where the
    // last board's were.
    footfalls_.forget();
}

void Application::ensurePuzzleAssets(const Puzzle& puzzleBoard)
{
    // The frame asks for what it draws; this covers the rest of the board.
    renderer_.warmAssets(renderAssetRequirementsForPuzzle(
        puzzleBoard, assetManifest_, std::nullopt, &animationCatalog_));
}

void Application::setAtmosphere(const Puzzle& puzzleBoard)
{
    footfalls_.forget();
    audioSystem_->setAtmosphericBoard(puzzleBoard);
}

void Application::restoreAtmosphere()
{
    footfalls_.forget();
    audioSystem_->setAtmosphericBoard(played_.puzzle);
}

void Application::updateMakerPlaytest(float wallSeconds, const InputRouter::Frame& input)
{
    if (optionsMenu_.isOpen() ||
        (input.gameplay.interactPressed && maker_.tryEnterPlaytestSelector())) {
        audioSystem_->update(wallSeconds);
        return;
    }

    GameplayLoop::InputFrame gameplay = input.gameplay;
    float dt = wallSeconds;
    maker_.playSolution(gameplay, input.navigationKeys, dt);
    auto& playtest = *maker_.playtest();
    auto& board = playtest.activeBoard();
    auto& session = board.session;
    const CameraAngles angles = makerPlaytestAngles(
        board.puzzle, playtest.activeOverworld(), session.state());
    board.presentation.advanceClocks(dt, session.moving() && session.activeAction().reversed);
    board.presentation.updateCameraPitch(input.showTopDownView ? 0.0f : angles.pitchDegrees,
        wallSeconds, config::cameraPitchTransitionSeconds);
    board.presentation.updateCameraYaw(angles.yawDegrees, wallSeconds, config::cameraPitchTransitionSeconds);

    const auto reading = session.readingLectern();
    const auto result = maker_.updatePlaytestGameplay(gameplay, dt);
    if (reading && (gameplay.interactPressed || gameplay.dismissPressed)) {
        playGameplaySounds(result.sounds);
        audioSystem_->update(wallSeconds);
        return;
    }
    const auto nowReading = session.readingLectern();
    if (nowReading && nowReading != reading) {
        board.lecternDialog.reset();
    }
    if (!reading || !nowReading || session.moving() || result.stateCommitted) {
        board.particles.update(dt);
    }
    if (gameplay.restartPressed && !reading) {
        board.solved = false;
    }
    if (result.draftSolved && playtest.puzzle) playtest.progress.recordCompletion(playtest.puzzle->id);
    board.solved |= result.draftSolved;
    presentGameplayEffects(board, result, gameplay, dt);
    updateGameplayAudio(wallSeconds, board);
}

} // namespace sokoban
