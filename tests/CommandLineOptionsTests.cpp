#include "TestHarness.hpp"

#include "engine/CommandLineOptions.hpp"

#include <array>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {

sokoban::CommandLineOptions parse(
    std::initializer_list<std::string_view> arguments)
{
    const std::vector<std::string_view> values(arguments);
    return sokoban::parseCommandLine(values);
}

void testBoardPictures()
{
    const auto options = parse({ "--board", "one.txt", "--pictures", "shots", "--play", "RR*D" });
    CHECK_MESSAGE(!options.malformed, options.error.c_str());
    CHECK(options.boardFile == "one.txt" && options.boardMoves == "RR*D" &&
        options.evidenceOutputDirectory == "shots");
    CHECK_MESSAGE(options.smokeRun(), "taking pictures opens no window and writes nothing of the player's");
    CHECK(options.saveDirectory == "shots/run");
    CHECK(parse({ "--board", "one.txt", "--pictures", "shots", "--save-directory", "mine" }).saveDirectory == "mine");

    CHECK(parse({ "--board" }).malformed && parse({ "--board", "" }).malformed);
    CHECK(parse({ "--board", "one.txt" }).malformed);
    CHECK(parse({ "--pictures", "shots" }).malformed);
    CHECK(parse({ "--play", "RR" }).malformed);
    CHECK(parse({ "--board", "--pictures", "shots" }).malformed);
    for (const std::string_view other : { "--title", "--continue", "--evidence-disable-ao" })
        CHECK(parse({ "--board", "one.txt", "--pictures", "shots", other }).malformed);
    CHECK(parse({ "--board", "one.txt", "--pictures", "shots", "--smoke-frames", "9" }).malformed);
}

void testEmptyIsANormalRun()
{
    const sokoban::CommandLineOptions options = parse({});
    CHECK_MESSAGE(!options.malformed, "no arguments parses");
    CHECK_MESSAGE(!options.smokeRun(), "no arguments is not a smoke run");
    CHECK_MESSAGE(options.smokeFrames == 0, "no frame count without the flag");
    CHECK_MESSAGE(!options.requireValidation, "validation not required by default");
    CHECK_MESSAGE(!options.bakeTileThumbnails, "no bake by default");
    CHECK_MESSAGE(options.saveDirectory.empty(), "no save override by default");
    CHECK_MESSAGE(options.evidenceOutputDirectory.empty(),
        "no evidence output by default");
    CHECK_MESSAGE(options.evidenceRenderScalePercent == 100,
        "evidence scale defaults to 100 percent");
    CHECK_MESSAGE(options.evidenceAntiAliasingSamples == 4,
        "evidence MSAA defaults to the product default");
    CHECK_MESSAGE(options.evidenceVsyncEnabled,
        "evidence uses product-default vsync unless explicitly disabled");
    CHECK_MESSAGE(options.evidenceAmbientOcclusionEnabled,
        "ambient occlusion is enabled in evidence runs by default");
    CHECK_MESSAGE(options.evidenceFrustumCullingEnabled,
        "frustum culling is enabled in evidence runs by default");
    CHECK_MESSAGE(!options.evidenceWaterEnabled,
        "evidence water fixture is disabled by default");
    CHECK_MESSAGE(options.parallelScenePreparationEnabled,
        "scene preparation is parallel by default");
    CHECK_MESSAGE(!options.evidencePointLightEnabled,
        "evidence point light is disabled by default");
    CHECK_MESSAGE(options.pointShadowOptimizationsEnabled,
        "point-shadow optimizations are enabled by default");
    CHECK_MESSAGE(options.recorderScratchReuseEnabled,
        "recorder scratch reuse is enabled by default");
    CHECK_MESSAGE(options.waterCellCacheEnabled,
        "water cell cache is enabled by default");
    CHECK_MESSAGE(options.groundGeometryProcessingEnabled,
        "ground geometry processing is enabled by default");
    CHECK_MESSAGE(options.groundRimEnabled,
        "smooth ground rims are enabled by default");
    CHECK_MESSAGE(!options.groundChunksEnabled,
        "ground chunk rendering is opt-in");
    CHECK_MESSAGE(options.groundChunkMeshoptimizerEnabled,
        "ground chunk mesh optimization is enabled by default");
    CHECK_MESSAGE(options.textureResidencyBudgetKiB == 0,
        "texture residency uses its production default");
}

void testFlags()
{
    const auto groundControl = parse({ "--disable-ground-geometry" });
    CHECK_MESSAGE(!groundControl.malformed && !groundControl.groundGeometryProcessingEnabled,
        "ground geometry can be disabled for a matched comparison");
    const sokoban::CommandLineOptions bake = parse({ "--bake-tile-thumbnails" });
    CHECK_MESSAGE(!bake.malformed && bake.bakeTileThumbnails, "bake flag parses");

    const sokoban::CommandLineOptions smoke = parse(
        { "--smoke-frames", "240", "--require-validation",
            "--save-directory", "/tmp/profile" });
    CHECK_MESSAGE(!smoke.malformed, "full smoke invocation parses");
    CHECK_MESSAGE(smoke.smokeFrames == 240, "frame count is read");
    CHECK_MESSAGE(smoke.smokeRun(), "a non-zero count is a smoke run");
    CHECK_MESSAGE(smoke.requireValidation, "validation requirement is read");
    CHECK_MESSAGE(smoke.saveDirectory == "/tmp/profile", "save directory is read");

    const sokoban::CommandLineOptions residency = parse(
        { "--smoke-frames", "120", "--texture-residency-kib", "64" });
    CHECK_MESSAGE(!residency.malformed, "residency stress invocation parses");
    CHECK_MESSAGE(residency.textureResidencyBudgetKiB == 64,
        "texture residency override is read");

    const sokoban::CommandLineOptions serialPreparation = parse(
        { "--smoke-frames", "120", "--serial-scene-preparation" });
    CHECK_MESSAGE(!serialPreparation.malformed,
        "serial scene preparation invocation parses");
    CHECK_MESSAGE(!serialPreparation.parallelScenePreparationEnabled,
        "serial scene preparation override is read");

    const sokoban::CommandLineOptions pointShadowEvidence = parse(
        { "--smoke-frames", "120", "--evidence-output", "/tmp/evidence",
            "--evidence-point-light",
            "--disable-point-shadow-optimizations" });
    CHECK_MESSAGE(!pointShadowEvidence.malformed,
        "point-shadow evidence invocation parses");
    CHECK_MESSAGE(pointShadowEvidence.evidencePointLightEnabled,
        "point-shadow evidence light is enabled");
    CHECK_MESSAGE(!pointShadowEvidence.pointShadowOptimizationsEnabled,
        "point-shadow legacy control is read");

    const sokoban::CommandLineOptions pointShadowStress = parse(
        { "--smoke-frames", "120", "--evidence-output", "/tmp/evidence",
            "--evidence-point-light-stress" });
    CHECK_MESSAGE(!pointShadowStress.malformed,
        "point-shadow stress invocation parses");
    CHECK_MESSAGE(pointShadowStress.evidencePointLightStressEnabled,
        "point-shadow stress lights are enabled");

    const sokoban::CommandLineOptions transientRecorderScratch = parse(
        { "--smoke-frames", "120", "--disable-recorder-scratch-reuse" });
    CHECK_MESSAGE(!transientRecorderScratch.malformed,
        "transient recorder scratch invocation parses");
    CHECK_MESSAGE(!transientRecorderScratch.recorderScratchReuseEnabled,
        "recorder scratch control is read");
    const auto uncachedWater = parse(
        { "--smoke-frames", "120", "--disable-water-cell-cache" });
    CHECK_MESSAGE(!uncachedWater.malformed, "uncached water invocation parses");
    CHECK_MESSAGE(!uncachedWater.waterCellCacheEnabled, "water cell cache control is read");

    const sokoban::CommandLineOptions evidence = parse(
        { "--smoke-frames", "180", "--evidence-output", "/tmp/evidence",
            "--evidence-render-scale", "50", "--evidence-msaa", "2" });
    CHECK_MESSAGE(!evidence.malformed, "evidence invocation parses");
    CHECK_MESSAGE(evidence.evidenceOutputDirectory == "/tmp/evidence",
        "evidence directory is read");
    CHECK_MESSAGE(evidence.evidenceRenderScalePercent == 50,
        "evidence scale is read");
    CHECK_MESSAGE(evidence.evidenceAntiAliasingSamples == 2,
        "evidence MSAA is read");

    const sokoban::CommandLineOptions uncappedEvidence = parse(
        { "--smoke-frames", "180", "--evidence-output", "/tmp/evidence",
            "--evidence-disable-vsync" });
    CHECK_MESSAGE(!uncappedEvidence.malformed,
        "non-vsync evidence invocation parses");
    CHECK_MESSAGE(!uncappedEvidence.evidenceVsyncEnabled,
        "non-vsync evidence invocation overrides presentation policy");

    for (const std::string_view samples : { "1", "2", "4", "8" }) {
        const sokoban::CommandLineOptions supported = parse(
            { "--smoke-frames", "3", "--evidence-output", "/tmp/evidence",
                "--evidence-msaa", samples });
        CHECK_MESSAGE(!supported.malformed,
            "each supported evidence MSAA sample count parses");
    }

    const sokoban::CommandLineOptions noAoEvidence = parse(
        { "--smoke-frames", "180", "--evidence-output", "/tmp/evidence",
            "--evidence-disable-ao" });
    CHECK_MESSAGE(!noAoEvidence.malformed, "AO-off evidence invocation parses");
    CHECK_MESSAGE(!noAoEvidence.evidenceAmbientOcclusionEnabled,
        "AO-off evidence invocation disables ambient occlusion");

    const sokoban::CommandLineOptions noCullingEvidence = parse(
        { "--smoke-frames", "180", "--evidence-output", "/tmp/evidence",
            "--evidence-disable-frustum-culling" });
    CHECK_MESSAGE(!noCullingEvidence.malformed,
        "culling-off evidence invocation parses");
    CHECK_MESSAGE(!noCullingEvidence.evidenceFrustumCullingEnabled,
        "culling-off evidence invocation disables frustum culling");

    const sokoban::CommandLineOptions waterEvidence = parse(
        { "--smoke-frames", "180", "--evidence-output", "/tmp/evidence",
            "--evidence-water" });
    CHECK_MESSAGE(!waterEvidence.malformed, "water evidence invocation parses");
    CHECK_MESSAGE(waterEvidence.evidenceWaterEnabled,
        "water evidence invocation enables the fixture");

    // Order must not matter: CI writes these in whatever order reads best.
    const sokoban::CommandLineOptions reordered = parse(
        { "--save-directory", "/tmp/profile", "--require-validation",
            "--smoke-frames", "240" });
    CHECK_MESSAGE(!reordered.malformed, "argument order does not matter");
    CHECK_MESSAGE(reordered.smokeFrames == 240, "reordered frame count is read");
    CHECK_MESSAGE(reordered.saveDirectory == "/tmp/profile",
        "reordered save directory is read");

    // A path that looks like a flag is still a path. Rejecting it would make
    // any directory starting with two dashes unusable.
    const sokoban::CommandLineOptions oddPath =
        parse({ "--save-directory", "--strange" });
    CHECK_MESSAGE(!oddPath.malformed, "a flag-shaped path is accepted as a value");
    CHECK_MESSAGE(oddPath.saveDirectory == "--strange", "flag-shaped path is read");
}

void testMalformedInput()
{
    // Each of these once produced a run that silently did nothing useful,
    // which is the failure mode a validation gate can least afford.
    CHECK_MESSAGE(parse({ "--smoke-frames" }).malformed,
        "missing frame count is rejected");
    CHECK_MESSAGE(parse({ "--save-directory" }).malformed,
        "missing save directory is rejected");
    CHECK_MESSAGE(parse({ "--evidence-output" }).malformed,
        "missing evidence directory is rejected");
    CHECK_MESSAGE(parse({ "--evidence-output", "" }).malformed,
        "empty evidence directory is rejected");
    CHECK_MESSAGE(parse({ "--evidence-render-scale" }).malformed,
        "missing evidence scale is rejected");
    CHECK_MESSAGE(parse({ "--evidence-msaa" }).malformed,
        "missing evidence MSAA sample count is rejected");
    CHECK_MESSAGE(parse({ "--texture-residency-kib" }).malformed,
        "missing residency budget is rejected");
    CHECK_MESSAGE(parse({ "--texture-residency-kib", "0" }).malformed,
        "zero residency budget is rejected");
    CHECK_MESSAGE(parse({ "--texture-residency-kib", "12x" }).malformed,
        "malformed residency budget is rejected");
    CHECK_MESSAGE(parse({ "--smoke-frames", "0" }).malformed,
        "zero frames is rejected");
    CHECK_MESSAGE(parse({ "--smoke-frames", "-1" }).malformed,
        "a negative frame count is rejected");
    CHECK_MESSAGE(parse({ "--smoke-frames", "abc" }).malformed,
        "a non-numeric frame count is rejected");
    CHECK_MESSAGE(parse({ "--smoke-frames", "12x" }).malformed,
        "trailing garbage after the count is rejected");
    CHECK_MESSAGE(parse({ "--smoke-frames", "" }).malformed,
        "an empty frame count is rejected");
    CHECK_MESSAGE(parse({ "--unknown-flag" }).malformed,
        "an unknown flag is rejected rather than ignored");
    CHECK_MESSAGE(parse({ "--smoke-frames", "2", "--evidence-output", "/tmp/e" })
            .malformed,
        "evidence capture requires two distinct capture frames");
    CHECK_MESSAGE(parse({ "--smoke-frames", "3", "--evidence-output", "/tmp/e",
                    "--evidence-render-scale", "24" })
            .malformed,
        "evidence scale below the renderer range is rejected");
    CHECK_MESSAGE(parse({ "--smoke-frames", "3", "--evidence-output", "/tmp/e",
                    "--evidence-render-scale", "101" })
            .malformed,
        "evidence scale above the renderer range is rejected");
    CHECK_MESSAGE(parse({ "--evidence-render-scale", "50" }).malformed,
        "evidence scale without an output directory is rejected");
    CHECK_MESSAGE(parse({ "--evidence-render-scale", "100" }).malformed,
        "explicit default evidence scale still requires an output directory");
    CHECK_MESSAGE(parse({ "--evidence-msaa", "4" }).malformed,
        "explicit default evidence MSAA still requires an output directory");
    CHECK_MESSAGE(parse({ "--smoke-frames", "3", "--evidence-output", "/tmp/e",
                    "--evidence-msaa", "0" })
            .malformed,
        "zero evidence MSAA is rejected");
    CHECK_MESSAGE(parse({ "--smoke-frames", "3", "--evidence-output", "/tmp/e",
                    "--evidence-msaa", "3" })
            .malformed,
        "unsupported evidence MSAA is rejected");
    CHECK_MESSAGE(parse({ "--smoke-frames", "3", "--evidence-output", "/tmp/e",
                    "--evidence-msaa", "8x" })
            .malformed,
        "malformed evidence MSAA is rejected");
    CHECK_MESSAGE(parse({ "--evidence-disable-ao" }).malformed,
        "AO-off evidence mode requires an output directory");
    CHECK_MESSAGE(parse({ "--evidence-disable-vsync" }).malformed,
        "non-vsync evidence mode requires an output directory");
    CHECK_MESSAGE(parse({ "--evidence-disable-frustum-culling" }).malformed,
        "culling-off evidence mode requires an output directory");
    CHECK_MESSAGE(parse({ "--evidence-water" }).malformed,
        "water evidence mode requires an output directory");
    CHECK_MESSAGE(parse({ "--evidence-point-light" }).malformed,
        "point-light evidence mode requires an output directory");
    CHECK_MESSAGE(parse({ "--evidence-point-light-stress" }).malformed,
        "point-light stress mode requires an output directory");
    CHECK_MESSAGE(parse({ "--smoke-frames", "3", "--evidence-output", "/tmp/e",
                    "--evidence-point-light", "--evidence-point-light-stress" })
            .malformed,
        "point-light evidence modes are mutually exclusive");

    const sokoban::CommandLineOptions rejected = parse({ "--smoke-frames", "abc" });
    CHECK_MESSAGE(!rejected.error.empty(), "a rejection explains itself");
    CHECK_MESSAGE(rejected.smokeFrames == 0, "a rejected run has no frame count");
}

void testLaunchShortcuts()
{
    TEST("launch shortcuts");
    const auto defaults = parse({});
    CHECK(!defaults.continueGame && !defaults.showTitle);
    CHECK(!defaults.startLocationRequested() && defaults.editDocument.empty());

    CHECK(parse({ "--continue" }).continueGame);
    CHECK(parse({ "--title" }).showTitle);

    const auto puzzle = parse({ "--puzzle", "17" });
    CHECK(!puzzle.malformed && puzzle.startLocationRequested());
    CHECK(puzzle.startPuzzle == 17);

    const auto edit = parse({ "--edit", "campaign/puzzles/puzzle17.scr" });
    CHECK(!edit.malformed);
    CHECK(edit.editDocument == "campaign/puzzles/puzzle17.scr");

    CHECK(parse({ "--screen", "1" }).malformed);
    CHECK(parse({ "--level", "0" }).malformed);
    CHECK(defaults.startPuzzle < 0 && defaults.evidencePuzzle < 0);
    const sokoban::LaunchOptions& shared = puzzle;
    CHECK(shared.startPuzzle == 17);
    CHECK(parse({ "--puzzle" }).malformed);
    CHECK(parse({ "--puzzle", "-1" }).malformed);
    CHECK(parse({ "--puzzle", "2x" }).malformed);
    CHECK(parse({ "--edit" }).malformed);
    CHECK(parse({ "--title", "--continue" }).malformed);
    CHECK(parse({ "--title", "--edit", "a.scr" }).malformed);
    CHECK(parse({ "--puzzle", "1", "--edit", "a.scr" }).malformed);
    CHECK(parse({ "--smoke-frames", "3", "--continue" }).malformed);
    CHECK(!parse({ "--continue", "--save-directory", "x" }).malformed);
}

void testLargeCountFits()
{
    const sokoban::CommandLineOptions options =
        parse({ "--smoke-frames", "4294967296" });
    CHECK_MESSAGE(!options.malformed, "a count past 32 bits parses");
    CHECK_MESSAGE(options.smokeFrames == 4294967296ULL, "the count is not truncated");
}

void testPerformanceScenarios()
{
    CHECK(parse({}).groundRimEnabled);
    CHECK(!parse({ "--ground-rim" }).malformed);
    CHECK(parse({ "--ground-rim" }).groundRimEnabled);
    CHECK(parse({ "--evidence-ground-rim-fixture" }).malformed);
    const auto rim = parse({ "--smoke-frames", "240", "--evidence-output", "x",
        "--ground-rim", "--evidence-ground-rim-fixture" });
    CHECK(!rim.malformed && rim.groundRimEnabled && rim.evidenceGroundRimFixture);
    const auto options = parse({ "--smoke-frames", "420", "--evidence-output", "x",
        "--evidence-puzzle", "39", "--evidence-debug-ui",
        "--evidence-animate", "--evidence-effects", "mixed-stress",
        "--evidence-disable-water-reflections", "--evidence-disable-profiler" });
    CHECK(!options.malformed);
    CHECK(options.evidencePuzzle == 39);
    CHECK(options.evidenceDebugUi && options.evidenceAnimate);
    CHECK(options.evidenceEffects == "mixed-stress");
    CHECK(options.evidenceWaterReflectionsDisabled && !options.evidenceProfilerEnabled);
    const auto quality = parse({ "--smoke-frames", "240", "--evidence-output", "x",
        "--evidence-weather", "off", "--evidence-shadows", "low", "--evidence-fog", "medium" });
    CHECK(!quality.malformed && quality.evidenceWeatherQuality == sokoban::GraphicsQuality::Off);
    CHECK(quality.evidenceShadowQuality == sokoban::GraphicsQuality::Low);
    CHECK(quality.evidenceFogQuality == sokoban::GraphicsQuality::Medium);
    CHECK(parse({ "--evidence-weather", "off" }).malformed);
    CHECK(parse({ "--smoke-frames", "240", "--evidence-output", "x", "--evidence-weather", "ultra" }).malformed);
    CHECK(parse({ "--smoke-frames", "240", "--evidence-output", "x", "--evidence-fog" }).malformed);
    for (const auto flag : { "--evidence-debug-ui", "--evidence-animate",
             "--evidence-disable-water", "--evidence-disable-water-reflections",
             "--evidence-disable-profiler" }) {
        CHECK(parse({ flag }).malformed);
    }
    CHECK(parse({ "--evidence-puzzle", "5" }).malformed);
    CHECK(parse({ "--evidence-puzzle" }).malformed);
    CHECK(parse({ "--evidence-puzzle", "-1" }).malformed);
    CHECK(parse({ "--smoke-frames", "420", "--evidence-output", "x",
        "--evidence-screen", "2" }).malformed);
    CHECK(parse({ "--evidence-effects" }).malformed);
    CHECK(parse({ "--smoke-frames", "420", "--evidence-output", "x",
        "--evidence-effects", "typo" }).malformed);
    CHECK(parse({ "--smoke-frames", "420", "--evidence-output", "x",
        "--evidence-water", "--evidence-disable-water" }).malformed);
    for (const auto scenario : { "mirror-swap", "witch-swap", "turret-volley",
             "portals", "special-blocks", "mixed-stress", "rock-scratches" }) {
        CHECK(!parse({ "--smoke-frames", "420", "--evidence-output", "x",
            "--evidence-effects", scenario }).malformed);
        CHECK(parse({ "--evidence-effects", scenario }).malformed);
    }
}

void testEvidenceMoves()
{
    TEST("scripted evidence moves");
    using sokoban::EvidenceMove;
    CHECK(parse({}).evidenceMoves.empty());
    const auto played = parse({ "--smoke-frames", "140", "--evidence-output", "x",
        "--evidence-puzzle", "5", "--evidence-animate",
        "--evidence-moves", "40:R,55:U*30,120:Z" });
    CHECK(!played.malformed);
    CHECK((played.evidenceMoves == std::vector<EvidenceMove> {
        { .frame = 40, .key = 'R' },
        { .frame = 55, .key = 'U', .heldFrames = 30 },
        { .frame = 120, .key = 'Z' } }));
    CHECK((sokoban::parseEvidenceMoves("0:L") ==
        std::vector<EvidenceMove> { { .frame = 0, .key = 'L' } }));
    CHECK((sokoban::parseEvidenceMoves("7:D*2") ==
        std::vector<EvidenceMove> { { .frame = 7, .key = 'D', .heldFrames = 2 } }));
    CHECK((sokoban::parseEvidenceMoves("20:G") ==
        std::vector<EvidenceMove> { { .frame = 20, .key = 'G' } }));
    CHECK((sokoban::parseEvidenceMoves("40:A") ==
        std::vector<EvidenceMove> { { .frame = 40, .key = 'A' } }));
    for (const std::string_view script : { "", "40", "40:", ":R", "40:X", "40:r",
             "40R", "-1:R", "40:R*", "40:R*0", "40:R*x", "40:R30", "40:R,",
             ",40:R", "40:R,,41:L", "40:R 41:L", " 40:R" }) {
        CHECK_MESSAGE(!sokoban::parseEvidenceMoves(script), std::string(script).c_str());
        CHECK_MESSAGE(parse({ "--smoke-frames", "140", "--evidence-output", "x",
            "--evidence-animate", "--evidence-moves", script }).malformed,
            std::string(script).c_str());
    }
    CHECK(parse({ "--smoke-frames", "140", "--evidence-output", "x",
        "--evidence-animate", "--evidence-moves" }).malformed);
    // A frozen scene plays nothing, and a run that captures nothing has
    // nothing to play for.
    CHECK(parse({ "--smoke-frames", "140", "--evidence-output", "x",
        "--evidence-moves", "40:R" }).malformed);
    CHECK(parse({ "--evidence-moves", "40:R" }).malformed);
    CHECK(sokoban::commandLineUsage.find("[--evidence-animate [--evidence-moves <script>]]")
        != std::string_view::npos);
}

void testGroundChunkControls()
{
    TEST("ground chunk controls");
    const auto chunks = parse({ "--ground-chunks" });
    CHECK(!chunks.malformed && chunks.groundChunksEnabled);
    CHECK(chunks.groundChunkMeshoptimizerEnabled);
    CHECK(chunks.groundGeometryProcessingEnabled && chunks.groundRimEnabled);

    const auto unoptimized = parse({ "--disable-ground-meshoptimizer" });
    CHECK(!unoptimized.malformed && !unoptimized.groundChunkMeshoptimizerEnabled);
    CHECK(!unoptimized.groundChunksEnabled);

    for (const auto arguments : {
             std::array<std::string_view, 2>{ "--ground-chunks",
                 "--disable-ground-meshoptimizer" },
             std::array<std::string_view, 2>{ "--disable-ground-meshoptimizer",
                 "--ground-chunks" } }) {
        const auto controls = parse({ arguments[0], arguments[1] });
        CHECK(!controls.malformed && controls.groundChunksEnabled);
        CHECK(!controls.groundChunkMeshoptimizerEnabled);
    }

    const auto evidence = parse({ "--smoke-frames", "240", "--evidence-output", "x",
        "--ground-chunks", "--disable-ground-meshoptimizer", "--ground-rim",
        "--evidence-ground-rim-fixture", "--disable-ground-geometry" });
    CHECK(!evidence.malformed && evidence.groundChunksEnabled);
    CHECK(!evidence.groundChunkMeshoptimizerEnabled);
    CHECK(evidence.groundRimEnabled && evidence.evidenceGroundRimFixture);
    CHECK(!evidence.groundGeometryProcessingEnabled);
    CHECK(sokoban::commandLineUsage.find("[--ground-chunks]") != std::string_view::npos);
    CHECK(sokoban::commandLineUsage.find("[--disable-ground-meshoptimizer]")
        != std::string_view::npos);
}

void testGroundRimControls()
{
    TEST("ground rim controls");
    const auto flat = parse({ "--disable-ground-rim" });
    CHECK(!flat.malformed && !flat.groundRimEnabled);
    CHECK(flat.groundGeometryProcessingEnabled);
    CHECK(!flat.groundChunksEnabled && flat.groundChunkMeshoptimizerEnabled);

    const auto enabledLast = parse({ "--disable-ground-rim", "--ground-rim" });
    CHECK(!enabledLast.malformed && enabledLast.groundRimEnabled);
    const auto disabledLast = parse({ "--ground-rim", "--disable-ground-rim" });
    CHECK(!disabledLast.malformed && !disabledLast.groundRimEnabled);

    const auto flatChunks = parse({ "--ground-chunks", "--disable-ground-rim" });
    CHECK(!flatChunks.malformed && flatChunks.groundChunksEnabled);
    CHECK(!flatChunks.groundRimEnabled && flatChunks.groundChunkMeshoptimizerEnabled);
    CHECK(sokoban::commandLineUsage.find("[--disable-ground-rim]") != std::string_view::npos);
}

void testGameplayRoutes()
{
    TEST("gameplay route launch options");
    const auto ordinary = parse({});
    CHECK(ordinary.recordRoute.empty() && ordinary.replayRoute.empty());
    CHECK(ordinary.routeFrames == 0 && ordinary.routeMoves.empty());

    const auto recording = parse({ "--record-route", "route folder/route.json" });
    CHECK(!recording.malformed && recording.recordRoute == "route folder/route.json");
    CHECK(recording.continueGame && recording.routeFrames == 0 && recording.routeMoves.empty());
    CHECK(recording.smokeFrames == 0 && recording.evidenceOutputDirectory.empty());
    const auto bounded = parse({ "--route-frames", "216000", "--puzzle", "39",
        "--record-route", "route.json", "--continue", "--performance-session", "captures",
        "--save-directory", "scratch-parent", "--require-validation", "--serial-scene-preparation" });
    CHECK(!bounded.malformed && bounded.routeFrames == 216'000);
    CHECK(bounded.continueGame && bounded.startPuzzle == 39);
    CHECK(bounded.saveDirectory == "scratch-parent" && bounded.performanceSessionDirectory == "captures");
    CHECK(bounded.requireValidation && !bounded.parallelScenePreparationEnabled);
    const auto scripted = parse({ "--record-route", "route.json", "--route-frames", "10",
        "--route-moves", "0:U,1:D*3,4:L,5:R*4,9:Z" });
    CHECK(!scripted.malformed && scripted.routeMoves.size() == 5);
    CHECK(scripted.routeMoves.front() == sokoban::EvidenceMove({ 0, 'U', 1 }));
    CHECK(scripted.routeMoves.back() == sokoban::EvidenceMove({ 9, 'Z', 1 }));
    const auto single = parse({ "--record-route", "route.json", "--route-frames", "1",
        "--route-moves", "0:R" });
    CHECK(!single.malformed && single.routeFrames == 1);
    const auto replay = parse({ "--replay-route", "route folder/route.json",
        "--performance-session", "captures", "--save-directory", "scratch-parent" });
    CHECK(!replay.malformed && replay.replayRoute == "route folder/route.json");
    CHECK(!replay.continueGame && replay.recordRoute.empty() && replay.routeFrames == 0);

    for (const auto flag : { "--record-route", "--replay-route" }) {
        CHECK(parse({ flag }).malformed);
        CHECK(parse({ flag, "" }).malformed);
        CHECK(parse({ flag, "--continue" }).malformed);
    }
    CHECK(parse({ "--record-route", "a", "--replay-route", "b" }).malformed);
    CHECK(parse({ "--route-frames", "10" }).malformed);
    CHECK(parse({ "--record-route", "route.json", "--route-frames" }).malformed);
    for (const auto count : { "", "0", "-1", "+2", "216001", "12x", "18446744073709551616" }) {
        CHECK(parse({ "--record-route", "route.json", "--route-frames", count }).malformed);
    }
    CHECK(parse({ "--route-moves", "0:R" }).malformed);
    CHECK(parse({ "--record-route", "route.json", "--route-moves", "0:R" }).malformed);
    CHECK(parse({ "--record-route", "route.json", "--route-frames", "10", "--route-moves" }).malformed);
    for (const auto script : { "", "0:I", "0:R,", "0:R*0", "10:R", "9:R*2",
            "18446744073709551615:R", "1:R*18446744073709551615", "0:R*18446744073709551616" }) {
        CHECK(parse({ "--record-route", "route.json", "--route-frames", "10", "--route-moves", script }).malformed);
    }
    for (const auto routeFlag : { "--record-route", "--replay-route" }) {
        for (const auto incompatible : { "--title", "--bake-tile-thumbnails",
                "--evidence-disable-ao", "--evidence-disable-vsync", "--evidence-disable-frustum-culling",
                "--evidence-water", "--evidence-debug-ui", "--evidence-disable-profiler", "--evidence-animate",
                "--evidence-disable-water", "--evidence-disable-water-reflections", "--evidence-point-light",
                "--evidence-point-light-stress", "--evidence-ground-rim-fixture" }) {
            CHECK(parse({ routeFlag, "route.json", incompatible }).malformed);
        }
        for (const auto& arguments : {
                std::vector<std::string_view> { "--smoke-frames", "10" },
                { "--edit", "puzzle.scr" }, { "--evidence-output", "evidence" },
                { "--evidence-render-scale", "50" }, { "--evidence-msaa", "1" },
                { "--evidence-puzzle", "5" }, { "--evidence-screen", "3" },
                { "--evidence-effects", "portals" }, { "--evidence-moves", "0:R" } }) {
            std::vector<std::string_view> combined { routeFlag, "route.json" };
            combined.insert(combined.end(), arguments.begin(), arguments.end());
            CHECK(sokoban::parseCommandLine(combined).malformed);
        }
    }
    CHECK(parse({ "--replay-route", "route.json", "--continue" }).malformed);
    CHECK(parse({ "--replay-route", "route.json", "--puzzle", "5" }).malformed);
    CHECK(parse({ "--replay-route", "route.json", "--screen", "3" }).malformed);
    CHECK(parse({ "--replay-route", "route.json", "--route-frames", "10" }).malformed);
    CHECK(parse({ "--replay-route", "route.json", "--route-moves", "0:R" }).malformed);
    CHECK(sokoban::commandLineUsage.find("--record-route") != std::string_view::npos);
    CHECK(sokoban::commandLineUsage.find("--replay-route") != std::string_view::npos);
}

void testSolutionRoutes()
{
    TEST("solution route launch options");
    const auto run = parse({ "--solution-route", "routes/short.json", "--solutions-directory", "solutions",
        "--performance-session", "captures", "--save-directory", "scratch", "--serial-scene-preparation" });
    CHECK(!run.malformed && run.solutionRoute == "routes/short.json" && run.solutionsDirectory == "solutions");
    CHECK(!run.continueGame && run.smokeFrames == 0 && !run.parallelScenePreparationEnabled);
    for (const auto flag : { "--solution-route", "--solutions-directory" }) {
        CHECK(parse({ flag }).malformed);
        CHECK(parse({ flag, "" }).malformed);
        CHECK(parse({ flag, "--continue" }).malformed);
    }
    CHECK(parse({ "--solutions-directory", "solutions" }).malformed);
    CHECK(!run.checkSolutions);
    CHECK(parse({ "--solution-route", "route.json", "--check-solutions" }).checkSolutions);
    CHECK(parse({ "--check-solutions" }).malformed);
    CHECK(parse({ "--replay-route", "tape.json", "--check-solutions" }).malformed);
    CHECK(parse({ "--solution-route", "route.json", "--check-solutions", "--performance-session", "captures" }).malformed);
    for (const auto flag : { "--continue", "--title", "--bake-tile-thumbnails", "--evidence-animate" }) {
        CHECK(parse({ "--solution-route", "route.json", flag }).malformed);
    }
    for (const auto& arguments : {
            std::vector<std::string_view> { "--record-route", "tape.json" },
            { "--replay-route", "tape.json" }, { "--route-frames", "3" }, { "--route-moves", "0:R" },
            { "--smoke-frames", "10" }, { "--puzzle", "0" }, { "--screen", "0" },
            { "--edit", "puzzle.scr" }, { "--evidence-output", "capture" } }) {
        std::vector<std::string_view> combined { "--solution-route", "route.json" };
        combined.insert(combined.end(), arguments.begin(), arguments.end());
        CHECK(sokoban::parseCommandLine(combined).malformed);
    }
}

} // namespace

int main()
{
    {
        TEST("ordinary gameplay session recording");
        const auto normal = parse({ "--performance-session", "capture folder" });
        CHECK(!normal.malformed);
        CHECK(normal.performanceSessionDirectory == "capture folder");
        CHECK(normal.smokeFrames == 0 && normal.evidenceOutputDirectory.empty());
        CHECK(parse({ "--performance-session" }).malformed);
        CHECK(parse({ "--performance-session", "" }).malformed);
        CHECK(parse({ "--performance-session", "--continue" }).malformed);
        const auto bounded = parse({ "--performance-session", "captures", "--smoke-frames", "12" });
        CHECK(!bounded.malformed && bounded.smokeFrames == 12);
    }
    testEmptyIsANormalRun();
    testBoardPictures();
    testFlags();
    testMalformedInput();
    testLargeCountFits();
    testLaunchShortcuts();
    testPerformanceScenarios();
    testEvidenceMoves();
    testGroundChunkControls();
    testGroundRimControls();
    testGameplayRoutes();
    testSolutionRoutes();
    if (failures != 0) {
        std::cerr << "CommandLineOptionsTests: " << failures
                  << " CHECK_MESSAGE(s) failed\n";
        return 1;
    }
    std::cout << "CommandLineOptionsTests passed\n";
    return 0;
}
