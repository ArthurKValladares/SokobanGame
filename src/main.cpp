#include "engine/Application.hpp"
#include "engine/AssetManifest.hpp"
#include "engine/CommandLineOptions.hpp"
#include "engine/CrashDiagnostics.hpp"
#include "engine/DemoMode.hpp"
#include "engine/Log.hpp"
#include "engine/render/BackgroundIslandBake.hpp"
#include "engine/render/VulkanDebugUtils.hpp"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_init.h>

#include <cstdint>
#include <chrono>
#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifndef SOKOBAN_ENABLE_DEBUG_UI
// Deliberately fatal rather than defaulting to 0. This flag decides whether
// Application and DebugUi declare some of their members, so a translation unit
// that quietly assumed a value would disagree with the rest of the program
// about those class layouts - and link anyway. CMake defines it PUBLIC on
// sokoban_core, so anything linking a Sokoban library already has it.
#error "SOKOBAN_ENABLE_DEBUG_UI must be defined by the build (see CMakeLists.txt)"
#endif

namespace {

std::filesystem::path reserveRouteReplayState(const std::filesystem::path& parent)
{
    std::filesystem::create_directories(parent);
    const auto stamp = std::chrono::system_clock::now().time_since_epoch().count();
    for (unsigned int attempt = 0; attempt < 1000; ++attempt) {
        const auto directory = parent / ("replay-" + std::to_string(stamp) + "-" + std::to_string(attempt));
        if (std::filesystem::create_directory(directory)) return std::filesystem::absolute(directory);
    }
    throw std::runtime_error("Could not reserve an isolated route replay save directory");
}

// Owns the application lifetime so every return destroys the renderer before
// main reads process-wide validation diagnostics or shuts logging down.
int runApplication(const sokoban::CommandLineOptions& options,
    std::span<const std::string_view> arguments,
    std::shared_ptr<const sokoban::GameplayRoute> routeReplay,
    std::filesystem::path& requestedRoute,
    std::optional<sokoban::UserSettings>& routeSettings)
{
    // The shared launch switches are copied as one block; only the fields
    // main converts or derives are set by hand.
    sokoban::ApplicationOptions applicationOptions;
    static_cast<sokoban::LaunchOptions&>(applicationOptions) = options;
    applicationOptions.showFailureDialogs = !options.smokeRun() && !routeReplay && options.routeFrames == 0 && options.solutionRoute.empty();
    applicationOptions.solutionRouteSettings = routeSettings;
    applicationOptions.routeReplay = std::move(routeReplay);
    applicationOptions.saveDirectoryOverride = options.saveDirectory;
    applicationOptions.evidenceOutputDirectory =
        options.evidenceOutputDirectory;
    applicationOptions.editDocument = options.editDocument;
    for (const auto argument : arguments) {
        applicationOptions.launchArguments.emplace_back(argument);
    }
    sokoban::Application app { std::move(applicationOptions) };
#if SOKOBAN_ENABLE_DEBUG_UI
    // Renders every tile through the normal frame path and saves the result as
    // a PNG, then exits. Run it after changing tile models, materials or
    // lighting; the editor palette loads what it produced.
    if (options.bakeTileThumbnails) {
        sokoban::log::info(sokoban::log::Category::Application)
            << "Starting in tile thumbnail bake mode; the game will not run "
               "and the process exits when the bake finishes.";
        return app.bakeTileThumbnails() ? 0 : 1;
    }
#endif
    if (options.requireValidation &&
        !sokoban::vulkanDebug::validationActive()) {
        sokoban::log::error(sokoban::log::Category::Rendering)
            << "--require-validation was passed but the Vulkan validation "
               "layer is not active. Build a Debug configuration with "
               "SOKOBAN_ENABLE_VALIDATION=ON and make sure "
               "VK_LAYER_KHRONOS_validation is installed and reachable "
               "through VK_LAYER_PATH.";
        return 4;
    }

    // Said plainly, because "I passed the flag and it just opened the game"
    // is otherwise indistinguishable from the flag not arriving.
    if (!options.smokeRun()) {
        sokoban::log::info(sokoban::log::Category::Application)
            << "Starting normally. Pass --bake-tile-thumbnails to re-bake "
               "the editor's tile palette pictures instead.";
    }
    const bool success = app.run();
    requestedRoute = app.requestedSolutionRoute();
    if (!requestedRoute.empty()) routeSettings = app.routeLaunchSettings();
    return success ? 0 : 1;
}

} // namespace

int main(int argc, char** argv)
{
    // SDL uses this before its video subsystem starts to provide the platform
    // integration points with a stable product identity and version.
    if (!SDL_SetAppMetadata("Sokoban 3D", SOKOBAN_GAME_VERSION,
            "com.sokoban3d.game")) {
        sokoban::log::warning(sokoban::log::Category::Application)
            << "Could not set SDL application metadata: " << SDL_GetError();
    }

    std::filesystem::path diagnosticDirectory;
    std::filesystem::path logPath;
    sokoban::CommandLineOptions options;
    bool nonInteractive = false;
    int exitCode = 0;
    try {
        // Parse before selecting diagnostic storage. An automated smoke run
        // keeps its logs and dumps beside its isolated save data, where the
        // caller can capture them without reading a player's profile.
        const std::vector<std::string_view> arguments(argv + 1, argv + argc);
        options = sokoban::parseCommandLine(arguments);
        nonInteractive = options.smokeRun() || !options.replayRoute.empty() || options.routeFrames != 0 || !options.solutionRoute.empty();
        std::shared_ptr<const sokoban::GameplayRoute> routeReplay;
        if (!options.malformed) {
            if (!options.recordRoute.empty() && std::filesystem::exists(options.recordRoute)) {
                throw std::runtime_error("Route output already exists; choose a new --record-route file");
            }
            if (!options.replayRoute.empty()) {
                routeReplay = std::make_shared<sokoban::GameplayRoute>(sokoban::loadGameplayRoute(options.replayRoute));
            }
            if (routeReplay || !options.solutionRoute.empty()) {
                const auto sessions = options.performanceSessionDirectory.empty()
                    ? std::filesystem::current_path() / "profiling" / "route-sessions"
                    : std::filesystem::path(options.performanceSessionDirectory);
                // A check measures nothing.
                if (!options.checkSolutions) options.performanceSessionDirectory = sessions.string();
                const auto scratchParent = options.saveDirectory.empty()
                    ? sessions / "replay-state"
                    : std::filesystem::path(options.saveDirectory);
                options.saveDirectory = reserveRouteReplayState(scratchParent).string();
            }
        }
        diagnosticDirectory = options.saveDirectory.empty()
            ? sokoban::defaultSaveDirectory()
            : std::filesystem::path(options.saveDirectory);
        logPath = diagnosticDirectory / "log.txt";
        sokoban::log::addFileSink(logPath);
        sokoban::crash::install(diagnosticDirectory / "crashes");
#if SOKOBAN_ENABLE_DEBUG_UI
        sokoban::log::setHistoryEnabled(true);
        sokoban::log::setMinimumLevel(sokoban::log::Level::Debug);
#endif
        sokoban::log::info(sokoban::log::Category::Application)
            << "Session started: Sokoban 3D " << SOKOBAN_GAME_VERSION;

        if (options.malformed) {
            sokoban::log::error(sokoban::log::Category::Application)
                << options.error << ". " << sokoban::commandLineUsage;
            sokoban::log::shutdown();
            return 2;
        }

#if !SOKOBAN_ENABLE_DEBUG_UI
        // Recognised everywhere so the flag reports a policy rather than
        // looking like a typo, but only a developer build can do the work.
        if (options.bakeTileThumbnails || options.bakeBackgroundIslands) {
            sokoban::log::error(sokoban::log::Category::Application)
                << (options.bakeTileThumbnails ? "--bake-tile-thumbnails" : "--bake-background-islands")
                << " is unavailable in a shipping build";
            sokoban::log::shutdown();
            return 2;
        }
#else
        // Places the islands under every shipped puzzle and writes them
        // into the puzzle's source file. No window and no renderer: the
        // bake reads the boards and the manifest and nothing else. Run it
        // after changing a shipped board outside the editors, or the bake.
        if (options.bakeBackgroundIslands) {
            const sokoban::AssetManifest manifest = sokoban::AssetManifest::loadFromFile(
                std::filesystem::path(SOKOBAN_SOURCE_ASSET_DIR) / "manifest.json");
            const sokoban::BackgroundIslandBakeReport report =
                sokoban::bakeCampaignBackgroundIslands(SOKOBAN_SOURCE_CAMPAIGN_DIR, manifest);
            for (const std::string& failure : report.failures) {
                sokoban::log::error(sokoban::log::Category::Application) << failure;
            }
            sokoban::log::info(sokoban::log::Category::Application)
                << "Baked background islands: " << report.puzzles << " puzzles, "
                << report.written << " files rewritten, " << report.islands << " islands in "
                << SOKOBAN_SOURCE_CAMPAIGN_DIR;
            sokoban::log::shutdown();
            return report.failures.empty() ? 0 : 1;
        }
#endif
        std::optional<sokoban::UserSettings> routeSettings;
        for (;;) {
            std::filesystem::path requestedRoute;
            exitCode = runApplication(options, arguments, routeReplay, requestedRoute, routeSettings);
            if (exitCode != 0 || requestedRoute.empty()) break;
            // The previous Application, renderer and save queues have been
            // destroyed before reserving the benchmark's isolated state.
            options.solutionRoute = requestedRoute.string();
            options.continueGame = false;
            options.showTitle = false;
            options.startPuzzle = -1;
            options.editDocument.clear();
            nonInteractive = true;
            if (options.performanceSessionDirectory.empty()) {
                options.performanceSessionDirectory =
                    (std::filesystem::current_path() / "profiling" / "route-sessions").string();
            }
            options.saveDirectory = reserveRouteReplayState(
                std::filesystem::path(options.performanceSessionDirectory) / "replay-state").string();
            diagnosticDirectory = options.saveDirectory;
            logPath = diagnosticDirectory / "log.txt";
            sokoban::log::flush();
            sokoban::log::addFileSink(logPath);
            sokoban::crash::install(diagnosticDirectory / "crashes");
        }
    } catch (const sokoban::ApplicationStartupCancelled&) {
        sokoban::log::info(sokoban::log::Category::Application)
            << "Startup cancelled by a window close request.";
        if (!options.recordRoute.empty() || !options.replayRoute.empty() || !options.solutionRoute.empty()) exitCode = 1;
    } catch (const std::exception& error) {
        sokoban::log::error(sokoban::log::Category::Application)
            << "Fatal error: " << error.what();
        sokoban::log::flush();
        const auto dumpPath = sokoban::crash::writeMinidump();
        if (dumpPath) {
            sokoban::log::info(sokoban::log::Category::Application)
                << "Wrote crash dump: " << dumpPath->string();
            sokoban::log::flush();
        }
        if (!nonInteractive) {
            sokoban::crash::showFatalErrorDialog(
                error.what(), logPath, dumpPath);
        }
        exitCode = 1;
    } catch (...) {
        constexpr std::string_view unknownError = "An unknown exception escaped the game loop.";
        sokoban::log::error(sokoban::log::Category::Application)
            << "Fatal error: " << unknownError;
        sokoban::log::flush();
        const auto dumpPath = sokoban::crash::writeMinidump();
        if (!nonInteractive) {
            sokoban::crash::showFatalErrorDialog(
                unknownError, logPath, dumpPath);
        }
        exitCode = 1;
    }

    // A clean frame loop is not the same as a clean renderer lifetime. Read
    // the process-wide counter only after Application destruction, including
    // destruction during exception unwinding. Preserve a more specific
    // failure if the run already has one.
    const std::uint64_t validationErrors =
        sokoban::vulkanDebug::validationErrorCount();
    if (validationErrors != 0) {
        sokoban::log::error(sokoban::log::Category::Rendering)
            << "Vulkan validation reported " << validationErrors
            << " error(s); see the messages above.";
        if (exitCode == 0) {
            exitCode = 3;
        }
    }
    sokoban::log::shutdown();
    return exitCode;
}
