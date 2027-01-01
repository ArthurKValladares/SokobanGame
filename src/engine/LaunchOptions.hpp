#pragma once

#include "engine/EvidenceScenarios.hpp"
#include "engine/UserSettingsConfig.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace sokoban {

// Launch switches that travel from the command line to Application unchanged.
//
// Declared once and inherited by both CommandLineOptions and
// ApplicationOptions, so a new switch is added here, parsed in
// parseCommandLine and read by Application, with no field-by-field copy in
// between and no second default to keep in step. Free of platform headers so
// the parser stays testable headlessly.
struct LaunchOptions {
    // Render this many frames through the ordinary loop, start a game so the
    // scene pass is actually exercised, and exit. Zero runs until quit.
    std::uint64_t smokeFrames = 0;
    // Opt-in capture of the ordinary gameplay loop. A unique session folder
    // is created under this root; does not change simulation or presentation.
    std::string performanceSessionDirectory;
    // Portable ordinary-gameplay route. Recording uses the normal selected save;
    // replay restores the route's own initial profile in a fresh scratch child.
    std::string recordRoute;
    std::string replayRoute;
    // Zero records until stopped. A bounded recording exits after this count.
    std::uint64_t routeFrames = 0;
    std::vector<EvidenceMove> routeMoves;
    // A small saved selection of puzzle solutions, replayed in listed order.
    std::string solutionRoute;
    std::string solutionsDirectory;
    // Plays the route to see that it still solves its puzzles, not to measure
    // it: every recorded step runs, and only a few of them are drawn.
    bool checkSolutions = false;
    // Evidence runs archive the last normal frame, a filtered SSAO debug
    // frame, and timing statistics after a smoke run. The scale override
    // keeps separate runs comparable without reading or rewriting a user
    // profile.
    int evidenceRenderScalePercent = 100;
    // Evidence must not inherit a workstation's saved profile. Keep the
    // product default unless the run explicitly selects another supported
    // sample count.
    int evidenceAntiAliasingSamples = config::antiAliasingSamples;
    // The player's quality settings, for the same reason.
    GraphicsQuality evidenceShadowQuality = config::shadowQuality;
    GraphicsQuality evidenceWeatherQuality = config::weatherQuality;
    GraphicsQuality evidenceFogQuality = config::fogQuality;
    // Uses the product's non-vsync policy for an evidence A/B run. The actual
    // selected mode is still hardware-dependent and is written to the report.
    bool evidenceVsyncEnabled = true;
    bool evidenceAmbientOcclusionEnabled = true;
    bool evidenceFrustumCullingEnabled = true;
    bool evidenceWaterEnabled = false;
    bool evidencePointLightEnabled = false;
    bool evidencePointLightStressEnabled = false;
    // Negative means the evidence run uses its default scene.
    int evidencePuzzle = -1;
    bool evidenceDebugUi = false;
    bool evidenceProfilerEnabled = true;
    bool evidenceAnimate = false;
    std::string evidenceEffects;
    // Scripted play for an animated evidence run: keys pressed on given
    // frames, so that a capture can catch a push, a landing or a bump while
    // it happens. See parseEvidenceMoves.
    std::vector<EvidenceMove> evidenceMoves;
    bool evidenceWaterDisabled = false;
    bool evidenceWaterReflectionsDisabled = false;
    // --board, --play and --pictures: plays a list of moves (MoveScript) on
    // any board file or drawing and saves what the game's camera sees.
    std::string boardFile;
    std::string boardMoves;
    // Diagnostic A/B switches for frame-preparation profiling.
    bool parallelScenePreparationEnabled = true;
    bool pointShadowOptimizationsEnabled = true;
    bool recorderScratchReuseEnabled = true;
    bool waterCellCacheEnabled = true;
    bool groundGeometryProcessingEnabled = true;
    bool groundRimEnabled = true;
    bool groundChunksEnabled = false;
    bool groundChunkMeshoptimizerEnabled = true;
    bool evidenceGroundRimFixture = false;
    // Diagnostic override for exercising residency pressure. Zero keeps the
    // normal renderer budget.
    std::uint64_t textureResidencyBudgetKiB = 0;
    // --continue explicitly requests the usual gameplay launch. --title opens
    // the start menu over the world. --puzzle enters a puzzle in developer builds.
    // A negative ID leaves the saved location in use.
    bool continueGame = false;
    bool showTitle = false;
    int startPuzzle = -1;
};

} // namespace sokoban
