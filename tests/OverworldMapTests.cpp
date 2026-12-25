#include "TestHarness.hpp"

#include "engine/CampaignSession.hpp"
#include "engine/GameplaySession.hpp"
#include "engine/MakerPuzzleProgress.hpp"
#include "engine/OverworldMap.hpp"
#include "engine/OverworldView.hpp"
#include "engine/Rules.hpp"
#include "engine/TileTypes.hpp"
#include "engine/render/FogOfWarConfig.hpp"
#include "engine/render/IsoScenePreparer.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace sokoban;

void checkThrowsContaining(
    const std::function<void()>& operation,
    std::string_view expected)
{
    try {
        operation();
        CHECK(false);
    } catch (const std::runtime_error& error) {
        CHECK(std::string_view(error.what()).find(expected) !=
            std::string_view::npos);
    } catch (...) {
        CHECK(false);
    }
}

class TestProject {
public:
    explicit TestProject(std::string_view name)
    {
        const auto unique =
            std::chrono::steady_clock::now().time_since_epoch().count();
        root = std::filesystem::temp_directory_path() /
            ("sokoban_overworld_map_" + std::string(name) + "_" +
                std::to_string(unique));
        std::filesystem::create_directories(root);
    }

    ~TestProject()
    {
        std::error_code error;
        std::filesystem::remove_all(root, error);
    }

    void writeScreen(
        OverworldScreenId id,
        const Puzzle::Definition& definition) const
    {
        const std::filesystem::path path =
            root / ("screen" + std::to_string(id) + ".scr");
        std::ofstream file(path, std::ios::trunc);
        if (!file) {
            throw std::runtime_error("cannot write test screen");
        }
        for (const std::string& line :
             Puzzle::serializeDefinition(definition)) {
            file << line << '\n';
        }
    }

    void writeLayout(const OverworldLayout& layout) const
    {
        writeOverworldLayout(root / "layout.json", layout);
    }

    std::filesystem::path root;
};

Puzzle::Definition westDefinition(
    std::vector<Puzzle::PuzzleSelector> selectors = {})
{
    return {
        .layers = {
            { "...", "..." },
            { "  #", " C " },
        },
        .selectors = std::move(selectors),
    };
}

Puzzle::Definition eastDefinition(
    std::vector<Puzzle::PuzzleSelector> selectors = {})
{
    return {
        .layers = {
            { "...", "..." },
            { "#  ", "   " },
        },
        .selectors = std::move(selectors),
    };
}

OverworldLayout eastWestLayout()
{
    return {
        .format = 3,
        .screenWidth = 3,
        .screenHeight = 2,
        .screens = {
            { .id = 1, .file = "screen1.scr", .slot = { 0, 0 } },
            { .id = 2, .file = "screen2.scr", .slot = { 1, 0 } },
        },
    };
}

void finishAction(GameplaySession& session)
{
    session.advanceActiveAction(session.activeActionDuration());
    CHECK(session.activeActionComplete());
    session.completeActiveAction();
}

void move(GameplaySession& session, const Puzzle& level, MoveDirection direction)
{
    session.queueMove(direction);
    CHECK(session.tryStartNextAction(level, {}));
    finishAction(session);
}

void testCameraAndLightingRemainSpecificToEachOverworldScreen()
{
    TEST("cameraAndLightingRemainSpecificToEachOverworldScreen");
    TestProject project("camera_angles");
    auto west = westDefinition();
    auto east = eastDefinition();
    west.cameraAngles = CameraAngles { 45.0f, 90.0f };
    east.cameraAngles = CameraAngles { 60.0f, -90.0f };
    west.lighting = BoardLighting { 50.0f, 60.0f, LightingMood::Moonlight };
    east.lighting = BoardLighting { -10.0f, 70.0f, LightingMood::GoldenHour };
    west.waterLook = BoardWater { { 0.1f, 0.4f, 0.5f }, 0.6f };
    project.writeLayout(eastWestLayout());
    project.writeScreen(1, west);
    project.writeScreen(2, east);
    const auto map = OverworldMap::load(project.root);
    CHECK(map.screen(1)->definition.cameraAngles == west.cameraAngles);
    CHECK(map.screen(2)->definition.cameraAngles == east.cameraAngles);
    CHECK(!map.board().cameraAngles());
    CHECK(map.screen(1)->definition.lighting == west.lighting);
    CHECK(map.screen(2)->definition.lighting == east.lighting);
    CHECK(!map.board().lighting());
    CHECK(map.screen(1)->definition.waterLook == west.waterLook);
    CHECK(!map.screen(2)->definition.waterLook && !map.board().waterLook());

    east.cameraAngles.reset();
    east.lighting.reset();
    const auto draft = OverworldMap::load(project.root, OverworldDraftOverride {
        .definitions = { { .screen = 2, .definition = east } },
    });
    CHECK(draft.screen(1)->definition.cameraAngles == west.cameraAngles);
    CHECK(!draft.screen(2)->definition.cameraAngles);
    CHECK(map.screen(2)->definition.cameraAngles.has_value());
    CHECK(draft.screen(1)->definition.lighting == west.lighting);
    CHECK(!draft.screen(2)->definition.lighting);
}

void testLightingEditsPreserveOverworldFingerprint()
{
    TEST("lightingEditsPreserveOverworldFingerprint");
    TestProject project("lighting_checkpoint");
    project.writeLayout(eastWestLayout());
    auto west = westDefinition();
    auto east = eastDefinition();
    // This single-layer component gains an explicit @layer header only when lit.
    east.layers.resize(1);
    project.writeScreen(1, west);
    project.writeScreen(2, east);
    const auto original = OverworldMap::load(project.root).fingerprint();
    west.lighting = BoardLighting { 50.0f, 60.0f, LightingMood::Moonlight };
    east.lighting = BoardLighting { -40.0f, 30.0f, LightingMood::Overcast };
    west.waterLook = BoardWater { { 0.1f, 0.4f, 0.5f }, 0.6f };
    east.zoom = BoardZoom { .width = 2 };
    project.writeScreen(1, west);
    project.writeScreen(2, east);
    west.weather = BoardWeather::standard(WeatherKind::Fog);
    project.writeScreen(1, west);
    CHECK(OverworldMap::load(project.root).fingerprint() == original);
}

void testWeatherChangesHalfwayBetweenScreens()
{
    TEST("weatherChangesHalfwayBetweenScreens");
    TestProject project("weather_transition");
    auto west = westDefinition();
    west.weather = BoardWeather::standard(WeatherKind::Rain);
    auto east = eastDefinition();
    project.writeScreen(1, west);
    project.writeScreen(2, east);
    project.writeLayout(eastWestLayout());
    const auto map = OverworldMap::load(project.root);
    CHECK(!map.board().weather());
    GameState committed = rules::initialState(map.board());
    committed.players.front().cell = { 2, 1, 1 };
    GameState projected = committed;
    projected.players.front().cell = { 3, 1, 1 };
    const auto at = [&](float x) {
        return calculateOverworldView(map, 1, committed, projected, { x, 1.0f, 1.0f });
    };
    const auto close = [](float a, float b) { return std::abs(a - b) < 0.001f; };
    CHECK(at(2.0f).weather == west.weather && close(at(2.0f).weatherStrength, 1.0f));
    CHECK(at(2.25f).weather == west.weather && close(at(2.25f).weatherStrength, 0.5f));
    CHECK(close(at(2.5f).weatherStrength, 0.0f));
    CHECK(!at(2.75f).weather);

    // Between two screens with the same weather it goes on as it is.
    east.weather = west.weather;
    project.writeScreen(2, east);
    const auto same = OverworldMap::load(project.root);
    const auto view = calculateOverworldView(same, 1, committed, projected, { 2.5f, 1.0f, 1.0f });
    CHECK(view.weather == west.weather && view.weatherStrength == 1.0f);
}

void testLayoutRoundTripIsCanonical()
{
    TEST("layoutRoundTripIsCanonical");
    TestProject project("layout_round_trip");
    OverworldLayout authored = eastWestLayout();
    std::ranges::reverse(authored.screens);

    project.writeLayout(authored);
    const OverworldLayout loaded =
        loadOverworldLayout(project.root / "layout.json");
    CHECK(loaded.screens.size() == 2);
    CHECK(loaded.screens[0].id == 1);
    CHECK(loaded.screens[1].id == 2);

    project.writeLayout(loaded);
    CHECK(loadOverworldLayout(project.root / "layout.json") == loaded);
}

void testLayoutNumbersHaveToFit()
{
    TEST("layoutNumbersHaveToFit");
    TestProject project("layout_numbers");
    const std::filesystem::path path = project.root / "layout.json";
    project.writeLayout(eastWestLayout());
    std::ostringstream valid;
    valid << std::ifstream(path).rdbuf();

    // 2^32 + 1 used to be read as 1.
    const auto withSlotX = [&](std::string_view number) {
        std::string text = valid.str();
        const std::size_t slot = text.find("\"slot\"");
        const std::size_t digit = text.find_first_of("-0123456789", slot);
        text.replace(digit, text.find_first_not_of("-0123456789", digit) - digit, number);
        std::ofstream(path, std::ios::trunc) << text;
    };
    withSlotX("7");
    CHECK(loadOverworldLayout(path).screens.front().slot.x == 7);
    withSlotX("4294967297");
    checkThrowsContaining([&] { (void)loadOverworldLayout(path); }, "is out of range");
    withSlotX("-4294967297");
    checkThrowsContaining([&] { (void)loadOverworldLayout(path); }, "is out of range");
    withSlotX("1.5");
    checkThrowsContaining([&] { (void)loadOverworldLayout(path); }, "must be an integer");
}

void testOneTileScreenCanEnterItsStartingPuzzle()
{
    TEST("oneTileScreenCanEnterItsStartingPuzzle");
    TestProject project("one_tile");
    const PuzzleId puzzle { 0 };
    project.writeLayout({ .screenWidth = 1, .screenHeight = 1,
        .screens = { { .id = 1, .file = "screen1.scr" } } });
    project.writeScreen(1, {
        .layers = { { "." }, { "C" } },
        .selectors = { { .id = 1, .cell = { 0, 0, 1 }, .target = puzzle } },
    });
    const OverworldMap map = OverworldMap::load(project.root);
    GameplaySession session;
    session.reset(map.board());
    const auto* flag = CampaignSession::selectorForInteraction(map.board(), session);
    CHECK(flag && flag->target == puzzle);
}

void testCompositionAndGameplayCrossASeam()
{
    TEST("compositionAndGameplayCrossASeam");
    TestProject project("composition");
    project.writeScreen(1, westDefinition({
        {
            .id = 7,
            .cell = { 1, 0, 1 },
            .target = PuzzleId { 0 },
        },
    }));
    project.writeScreen(2, eastDefinition());
    project.writeLayout(eastWestLayout());

    const OverworldMap map = OverworldMap::load(project.root);
    CHECK(map.board().width() == 6);
    CHECK(map.board().height() == 2);
    CHECK(map.board().depth() == 2);
    CHECK(map.board().character() == CharacterType::Lorekeeper);
    CHECK(map.board().playerStart() == GridPosition3({ 1, 1, 1 }));
    CHECK(map.screenAt({ 2, 1, 1 }) ==
        std::optional<OverworldScreenId> { 1 });
    CHECK(map.screenAt({ 3, 1, 1 }) ==
        std::optional<OverworldScreenId> { 2 });
    CHECK(map.toGlobal(2, { 0, 1, 1 }) ==
        std::optional<GridPosition3>({ 3, 1, 1 }));
    CHECK(map.toLocal(2, { 3, 1, 1 }) ==
        std::optional<GridPosition3>({ 0, 1, 1 }));
    CHECK(map.selectors().size() == 1);
    CHECK(map.selectors()[0].screen == 1);
    CHECK(map.selectors()[0].localId == 7);
    CHECK(map.selectors()[0].runtimeId == 1);
    CHECK(map.selectors()[0].globalCell == GridPosition3({ 1, 0, 1 }));
    CHECK(map.visibleNeighborhood(1) ==
        std::vector<OverworldScreenId>({ 1, 2 }));
    CHECK(map.fingerprint() != 0);
    CHECK(OverworldMap::load(project.root).fingerprint() == map.fingerprint());

    GameplaySession session;
    session.reset(map.board());
    CHECK(session.state().players[0].character == CharacterType::Lorekeeper);
    session.setStepDurationSeconds(0.01f);
    move(session, map.board(), MoveDirection::Right);
    CHECK(session.state().players[0].cell == GridPosition3({ 2, 1, 1 }));
    move(session, map.board(), MoveDirection::Right);
    CHECK(session.state().players[0].cell == GridPosition3({ 3, 1, 1 }));
    CHECK(map.screenAt(session.state().players[0].cell) ==
        std::optional<OverworldScreenId> { 2 });

    CampaignSession campaign;
    campaign.setOverworldTopology(
        map.fingerprint(), { 1, 2 }, map.startScreen());
    PlayerProfile profile;
    campaign.startNewGame(profile);
    CHECK(CampaignSession::sharedPlayerScreen(map, session.state()) ==
        std::optional<OverworldScreenId> { 2 });
    CHECK(campaign.transitionOverworldScreen(profile, 2));
    CHECK(campaign.activeOverworldScreen() == 2);
    GameState splitPlayers = session.state();
    splitPlayers.players.push_back(splitPlayers.players.front());
    splitPlayers.players.back().cell = { 2, 1, 1 };
    CHECK(!CampaignSession::sharedPlayerScreen(map, splitPlayers));

    session.queueUndo();
    CHECK(session.tryStartNextAction(map.board(), {}));
    finishAction(session);
    CHECK(session.state().players[0].cell == GridPosition3({ 2, 1, 1 }));
    CHECK(map.screenAt(session.state().players[0].cell) ==
        std::optional<OverworldScreenId> { 1 });
}

void testNegativeSlotsNormalizeWithoutChangingIdentity()
{
    TEST("negativeSlotsNormalizeWithoutChangingIdentity");
    TestProject project("negative_slots");
    project.writeScreen(1, westDefinition());
    project.writeScreen(2, eastDefinition());
    OverworldLayout layout = eastWestLayout();
    layout.screens[0].slot = { -5, -3 };
    layout.screens[1].slot = { -4, -3 };
    project.writeLayout(layout);

    const OverworldMap map = OverworldMap::load(project.root);
    CHECK(map.normalizationOffset() == GridPosition({ 15, 6 }));
    CHECK(map.screen(1)->origin == GridPosition({ 0, 0 }));
    CHECK(map.screen(2)->origin == GridPosition({ 3, 0 }));
    CHECK(map.board().playerStart() == GridPosition3({ 1, 1, 1 }));
}

void testObjectLinkColorsStayLocalToTheirAuthoredScreen()
{
    TEST("objectLinkColorsStayLocalToTheirAuthoredScreen");
    TestProject project("object_link_scopes");
    const Vec3 blue { 0.2f, 0.4f, 1.0f };
    project.writeScreen(1, {
        .layers = { { "...", "..." }, { "CR ", "   " } },
        .objectLinks = {
            { .cell = { 1, 0, 1 }, .color = blue },
        },
    });
    project.writeScreen(2, {
        .layers = { { "...", "..." }, { " R ", "   " } },
        .objectLinks = {
            { .cell = { 1, 0, 1 }, .color = blue },
        },
    });
    project.writeLayout(eastWestLayout());

    const OverworldMap map = OverworldMap::load(project.root);
    CHECK(map.board().movableTiles().size() == 2);
    CHECK(!map.board().movablesAreLinked(0, 1));
    const GameState moved = rules::step(
        map.board(),
        rules::initialState(map.board()),
        MoveDirection::Right);
    CHECK(moved.movables[0].cell == GridPosition3({ 2, 0, 1 }));
    CHECK(moved.movables[1].cell == GridPosition3({ 4, 0, 1 }));
}

void testActionAdmissionAndCameraTransition()
{
    TEST("actionAdmissionAndCameraTransition");
    TestProject project("view_transition");
    auto west = westDefinition();
    west.lighting = BoardLighting { .mood = LightingMood::Moonlight };
    west.waterLook = BoardWater { { 0.1f, 0.4f, 0.5f }, 0.6f };
    project.writeScreen(1, west);
    project.writeScreen(2, eastDefinition());
    project.writeLayout(eastWestLayout());
    const OverworldMap map = OverworldMap::load(project.root);

    GameState committed = rules::initialState(map.board());
    committed.players.front().cell = { 2, 1, 1 };
    GameState projected = committed;
    projected.players.front().cell = { 3, 1, 1 };

    const OverworldView halfway = calculateOverworldView(
        map, 1, committed, projected, { 2.5f, 1.0f, 1.0f });
    CHECK(halfway.sourceScreen == 1);
    CHECK(halfway.lighting == west.lighting);
    CHECK(halfway.waterLook == west.waterLook);
    const auto arrived = calculateOverworldView(
        map, 2, projected, projected, { 3.0f, 1.0f, 1.0f });
    CHECK(!arrived.lighting);
    CHECK(halfway.destinationScreen ==
        std::optional<OverworldScreenId> { 2 });
    CHECK(std::abs(halfway.transitionProgress - 0.5f) < 0.0001f);
    CHECK(halfway.cameraExtent.originX == 0);
    CHECK(halfway.cameraExtent.originY == 0);
    CHECK(halfway.cameraExtent.width == 3);
    CHECK(halfway.cameraExtent.height == 2);
    CHECK(halfway.cameraExtent.depth == map.screen(1)->depth);
    CHECK(std::abs(halfway.cameraOffset.x - 1.5f) < 0.0001f);
    CHECK(std::abs(halfway.cameraOffset.y) < 0.0001f);
    CHECK(halfway.visibleScreens ==
        std::vector<OverworldScreenId>({ 1, 2 }));

    const OverworldView overview = calculateOverworldView(
        map, 1, committed, committed, { 2.0f, 1.0f, 1.0f }, 1.0f);
    CHECK(overview.overviewProgress == 1.0f);
    CHECK(overview.overviewCameraExtent.originX == 0);
    CHECK(overview.overviewCameraExtent.originY == 0);
    CHECK(overview.overviewCameraExtent.width == 6);
    CHECK(overview.overviewCameraExtent.height == 2);
    CHECK(overview.visibleScreens ==
        std::vector<OverworldScreenId>({ 1, 2 }));

    const std::array visibleScreens { OverworldScreenId { 1 },
        OverworldScreenId { 2 } };
    const std::array firstScreenDiscovered { OverworldScreenId { 1 } };
    const std::vector<RenderFrameData::OverworldFogVolume> hiddenFog =
        calculateOverworldFogVolumes(
            map, visibleScreens, firstScreenDiscovered);
    CHECK(hiddenFog.size() == 1);
    CHECK(hiddenFog[0].minimum.x + config::fogOfWarEdgeFadeDistance ==
        3.0f);
    CHECK(hiddenFog[0].maximum.x - config::fogOfWarEdgeFadeDistance ==
        6.0f);
    CHECK(hiddenFog[0].minimum.y + config::fogOfWarEdgeFadeDistance ==
        0.0f);
    CHECK(hiddenFog[0].maximum.y - config::fogOfWarEdgeFadeDistance ==
        2.0f);
    CHECK(hiddenFog[0].minimum.z == config::fogOfWarMinimumHeight);
    CHECK(hiddenFog[0].maximum.z == config::fogOfWarHeight);
    CHECK(hiddenFog[0].revealRadius < 0.0f);

    const std::array bothScreensDiscovered { OverworldScreenId { 1 },
        OverworldScreenId { 2 } };
    const OverworldFogReveal beginningReveal {
        .screen = 2,
        .origin = { 3.5f, 1.5f },
        .progress = 0.0f,
    };
    const std::vector<RenderFrameData::OverworldFogVolume> beginningFog =
        calculateOverworldFogVolumes(
            map, visibleScreens, bothScreensDiscovered, beginningReveal);
    CHECK(beginningFog.size() == 1);
    CHECK(beginningFog[0].revealOrigin == Vec2({ 3.5f, 1.5f }));
    CHECK(beginningFog[0].revealRadius > 0.0f);
    const std::vector<RenderFrameData::OverworldFogVolume> halfwayFog =
        calculateOverworldFogVolumes(
            map,
            visibleScreens,
            bothScreensDiscovered,
            OverworldFogReveal {
                .screen = 2,
                .origin = { 3.5f, 1.5f },
                .progress = 0.5f,
            });
    CHECK(halfwayFog.size() == 1);
    CHECK(halfwayFog[0].revealRadius > beginningFog[0].revealRadius);
    CHECK(calculateOverworldFogVolumes(
        map,
        visibleScreens,
        bothScreensDiscovered,
        OverworldFogReveal {
            .screen = 2,
            .origin = { 3.5f, 1.5f },
            .progress = 1.0f,
        }).empty());

    RenderFrameData settledFrame;
    settledFrame.viewMode = RenderViewMode::Isometric3D;
    settledFrame.boardWidth = map.board().width();
    settledFrame.boardHeight = map.board().height();
    settledFrame.boardDepth = map.board().depth();
    settledFrame.cameraExtent = halfway.cameraExtent;
    RenderFrameData movingFrame = settledFrame;
    movingFrame.cameraOffset = halfway.cameraOffset;
    RenderFrameData overviewFrame = settledFrame;
    overviewFrame.cameraExtentTransitionTarget =
        overview.overviewCameraExtent;
    overviewFrame.cameraExtentTransitionProgress = 1.0f;
    IsoScenePreparer preparer;
    PreparedRenderScene settledScene;
    PreparedRenderScene movingScene;
    PreparedRenderScene overviewScene;
    preparer.prepare(settledFrame, { 1280.0f, 720.0f }, settledScene);
    preparer.prepare(movingFrame, { 1280.0f, 720.0f }, movingScene);
    preparer.prepare(overviewFrame, { 1280.0f, 720.0f }, overviewScene);
    CHECK(std::abs(
        movingScene.isoLayout.cameraPosition.x -
        settledScene.isoLayout.cameraPosition.x - 1.5f) < 0.0001f);
    CHECK(std::abs(
        movingScene.isoLayout.cameraPosition.y -
        settledScene.isoLayout.cameraPosition.y) < 0.0001f);
    CHECK(std::abs(overviewScene.isoLayout.cameraPosition.x - 3.0f) < 0.0001f);
    CHECK(overviewScene.isoLayout.cameraPosition.z >
        settledScene.isoLayout.cameraPosition.z);

    GameState split = projected;
    split.players.push_back(split.players.front());
    split.players.back().cell = { 2, 1, 1 };
    CHECK(!overworldActionStateAllowed(map, split));
    split.players.back().dead = true;
    CHECK(overworldActionStateAllowed(map, split));

    GameplaySession session;
    session.reset(map.board());
    session.setActionAdmissionPolicy(
        [](const GameState&) { return false; });
    session.queueMove(MoveDirection::Right);
    CHECK(!session.tryStartNextAction(map.board(), {}));
    CHECK(!session.moving());
    CHECK(session.state().players.front().cell == GridPosition3({ 1, 1, 1 }));
    session.clearActionAdmissionPolicy();
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(map.board(), {}));
    finishAction(session);
    CHECK(session.state().players.front().cell == GridPosition3({ 2, 1, 1 }));
}

void testLayoutValidationAndIndependentScreens()
{
    TEST("layoutValidationAndIndependentScreens");

    {
        TestProject project("duplicate_slot");
        project.writeScreen(1, westDefinition());
        project.writeScreen(2, eastDefinition());
        OverworldLayout layout = eastWestLayout();
        layout.screens[1].slot = layout.screens[0].slot;
        checkThrowsContaining(
            [&] { project.writeLayout(layout); },
            "duplicate slot");
    }

    {
        TestProject project("diagonal_screen");
        project.writeScreen(1, westDefinition());
        project.writeScreen(2, eastDefinition());
        OverworldLayout layout = eastWestLayout();
        layout.screens[1].slot = { 1, 1 };
        project.writeLayout(layout);
        const OverworldMap map = OverworldMap::load(project.root);
        CHECK(map.screens().size() == 2);
        CHECK(map.screen(2)->slot == OverworldSlot({ 1, 1 }));
    }

    {
        TestProject project("blocked_seam");
        Puzzle::Definition blockedWest = westDefinition();
        Puzzle::Definition blockedEast = eastDefinition();
        blockedEast.layers[1][1][0] = '#';
        project.writeScreen(1, blockedWest);
        project.writeScreen(2, blockedEast);
        project.writeLayout(eastWestLayout());
        const OverworldMap map = OverworldMap::load(project.root);
        CHECK(map.screens().size() == 2);

        GameplaySession session;
        session.reset(map.board());
        move(session, map.board(), MoveDirection::Right);
        CHECK(session.state().players[0].cell == GridPosition3({ 2, 1, 1 }));
        session.queueMove(MoveDirection::Right);
        CHECK(!session.tryStartNextAction(map.board(), {}));
        CHECK(session.state().players[0].cell == GridPosition3({ 2, 1, 1 }));
    }

    {
        TestProject project("component_end");
        Puzzle::Definition invalid = westDefinition();
        invalid.layers[1][0][0] = 'E';
        project.writeScreen(1, invalid);
        project.writeScreen(2, eastDefinition());
        project.writeLayout(eastWestLayout());
        checkThrowsContaining(
            [&] { (void)OverworldMap::load(project.root); },
            "may not contain 'E'");
    }

    {
        TestProject project("missing_player");
        Puzzle::Definition noPlayer = westDefinition();
        noPlayer.layers[1][1][1] = ' ';
        project.writeScreen(1, noPlayer);
        project.writeScreen(2, eastDefinition());
        project.writeLayout(eastWestLayout());
        checkThrowsContaining(
            [&] { (void)OverworldMap::load(project.root); },
            "exactly one Player tile; found 0");
    }

    {
        TestProject project("multiple_players");
        Puzzle::Definition secondPlayer = eastDefinition();
        secondPlayer.layers[1][1][1] = 'C';
        project.writeScreen(1, westDefinition());
        project.writeScreen(2, secondPlayer);
        project.writeLayout(eastWestLayout());
        checkThrowsContaining(
            [&] { (void)OverworldMap::load(project.root); },
            "exactly one Player tile; found 2");
    }

    {
        TestProject project("knight_overworld");
        Puzzle::Definition knight = westDefinition();
        knight.character = CharacterType::Knight;
        project.writeScreen(1, knight);
        project.writeScreen(2, eastDefinition());
        project.writeLayout(eastWestLayout());
        checkThrowsContaining(
            [&] { (void)OverworldMap::load(project.root); },
            "must use character lorekeeper");
    }
}

void testSelectorOwnershipAndCoverage()
{
    TEST("selectorOwnershipAndCoverage");
    const std::vector<PuzzleId> puzzles { {0}, {1}, {2} };

    {
        TestProject project("selector_valid");
        project.writeScreen(1, westDefinition({
            { .id = 1, .cell = { 0, 0, 1 },
              .target = PuzzleId { 0 } },
            { .id = 2, .cell = { 1, 0, 1 },
              .target = PuzzleId { 2 } },
            { .id = 3, .cell = { 1, 1, 1 },
              .target = PuzzleId { 1 } },
            { .id = 4, .cell = { 0, 1, 1 }, .target = std::nullopt },
        }));
        project.writeScreen(2, eastDefinition());
        project.writeLayout(eastWestLayout());
        const OverworldMap map = OverworldMap::load(project.root);
        map.validatePuzzleSelectors(
            puzzles, OverworldValidationMode::Production);
    }

    {
        TestProject project("selector_split");
        project.writeScreen(1, westDefinition({
            { .id = 1, .cell = { 0, 0, 1 },
              .target = PuzzleId { 0 } },
        }));
        project.writeScreen(2, eastDefinition({
            { .id = 1, .cell = { 1, 0, 1 },
              .target = PuzzleId { 2 } },
        }));
        project.writeLayout(eastWestLayout());
        const OverworldMap map = OverworldMap::load(project.root);
        map.validatePuzzleSelectors(puzzles, OverworldValidationMode::Structural);
    }

    {
        TestProject project("selector_incomplete");
        project.writeScreen(1, westDefinition({
            { .id = 1, .cell = { 0, 0, 1 },
              .target = PuzzleId { 0 } },
            { .id = 2, .cell = { 1, 0, 1 }, .target = std::nullopt },
        }));
        project.writeScreen(2, eastDefinition());
        project.writeLayout(eastWestLayout());
        const OverworldMap map = OverworldMap::load(project.root);
        map.validatePuzzleSelectors(
            puzzles, OverworldValidationMode::Structural);
        checkThrowsContaining(
            [&] {
                map.validatePuzzleSelectors(
                    puzzles,
                    OverworldValidationMode::Production);
            },
            "puzzles without a selector");
    }
}

// The draft-override guard in load(): every override names a real screen, and
// names it once.
//
// This existed and threw for four cases, and nothing tested any of them. It
// was found by mutation: deleting the whole check left all 82 checks passing.
void testSavedPuzzleSelectorsUnlockFromComposedPrerequisites()
{
    TEST("savedPuzzleSelectorsUnlockFromComposedPrerequisites");
    TestProject project("saved_puzzle_selectors");
    project.writeLayout(eastWestLayout());
    project.writeScreen(1, westDefinition({
        { .id = 5, .cell = { 1, 1, 1 }, .draftName = "First", .draftId = "stable-first" },
        { .id = 8, .cell = { 1, 0, 1 }, .draftName = "Second" },
    }));
    project.writeScreen(2, eastDefinition({
        { .id = 5, .cell = { 0, 1, 1 }, .draftName = "Final",
          .prerequisites = { { .screen = 1, .id = 5 }, { .screen = 1, .id = 8 } } },
        { .id = 8, .cell = { 1, 1, 1 }, .draftName = "New name for First", .draftId = "stable-first" },
    }));
    const auto world = OverworldMap::load(project.root);
    const auto& selectors = world.selectors();
    CHECK(selectors.size() == 4);
    if (selectors.size() != 4) return;

    GameplaySession overworldSession;
    overworldSession.reset(world.board());
    const auto* placed = CampaignSession::selectorForInteraction(world.board(), overworldSession);
    CHECK(placed && placed->id == selectors[0].runtimeId);
    MakerPuzzleProgress progress;
    CHECK(!progress.unsolvedPrerequisite(selectors[0], selectors));
    CHECK(!progress.unsolvedPrerequisite(selectors[1], selectors));
    CHECK(progress.unsolvedPrerequisite(selectors[2], selectors) == selectors[0].runtimeId);

    const auto level = Puzzle::loadFromDefinition({
        .layers = { { ".." }, { std::string { tileTypeToChar(TileType::Rogue), tileTypeToChar(TileType::End) } } },
    }, "saved Maker puzzle");
    GameplaySession puzzleSession;
    puzzleSession.reset(level);
    CHECK(!rules::isAtUnlockedEnd(level, puzzleSession.state()));
    move(puzzleSession, level, MoveDirection::Right);
    CHECK(rules::isAtUnlockedEnd(level, puzzleSession.state()));

    progress.recordCompletion("First");
    CHECK(progress.unsolvedPrerequisite(selectors[2], selectors) == selectors[0].runtimeId);
    progress.recordCompletion("stable-first");
    CHECK(selectors[3].draftId && progress.solved(*selectors[3].draftId));
    CHECK(progress.unsolvedPrerequisite(selectors[2], selectors) == selectors[1].runtimeId);
    progress.recordCompletion("Second");
    CHECK(!progress.unsolvedPrerequisite(selectors[2], selectors));
    CHECK(!progress.solved("Final"));
    CHECK(CampaignSession::selectorForInteraction(world.board(), overworldSession) == placed);
    CHECK(MakerPuzzleProgress {}.unsolvedPrerequisite(selectors[2], selectors) == selectors[0].runtimeId);
}

void testDraftOverridesMustNameEachScreenOnce()
{
    TEST("draftOverridesMustNameEachScreenOnce");
    TestProject project("draft-overrides");
    project.writeScreen(1, westDefinition());
    project.writeScreen(2, eastDefinition());
    project.writeLayout(eastWestLayout());

    // A screen id of zero is not a screen.
    checkThrowsContaining(
        [&] {
            (void)OverworldMap::load(
                project.root,
                OverworldDraftOverride {
                    .definitions = { { .screen = 0,
                        .definition = westDefinition() } },
                });
        },
        "missing or duplicate screen override");

    // The same screen twice: the second would silently win.
    checkThrowsContaining(
        [&] {
            (void)OverworldMap::load(
                project.root,
                OverworldDraftOverride {
                    .definitions = {
                        { .screen = 1, .definition = westDefinition() },
                        { .screen = 1, .definition = westDefinition() },
                    },
                });
        },
        "missing or duplicate screen override");

    // A duplicate anywhere in the list, not just adjacent to its twin.
    checkThrowsContaining(
        [&] {
            (void)OverworldMap::load(
                project.root,
                OverworldDraftOverride {
                    .definitions = {
                        { .screen = 1, .definition = westDefinition() },
                        { .screen = 2, .definition = eastDefinition() },
                        { .screen = 1, .definition = westDefinition() },
                    },
                });
        },
        "missing or duplicate screen override");

    // Distinct, non-zero ids are accepted, and the override is what loads:
    // the two screens swap shapes, so the composition has the same extent as
    // the file-backed one and a different identity.
    const OverworldMap overridden = OverworldMap::load(
        project.root,
        OverworldDraftOverride {
            .definitions = {
                { .screen = 1, .definition = eastDefinition() },
                { .screen = 2, .definition = westDefinition() },
            },
        });
    const OverworldMap plain = OverworldMap::load(project.root);
    CHECK(overridden.board().width() == plain.board().width());
    CHECK(overridden.board().height() == plain.board().height());
    CHECK(overridden.fingerprint() != plain.fingerprint());

    // An override naming a screen the layout does not contain is deliberately
    // *not* this guard's job, and says so with a different message: the guard
    // only rejects ids that are zero or repeated, and the screen loop is what
    // notices an override nothing consumed.
    checkThrowsContaining(
        [&] {
            (void)OverworldMap::load(
                project.root,
                OverworldDraftOverride {
                    .definitions = { { .screen = 9,
                        .definition = westDefinition() } },
                });
        },
        "references a missing screen");
}

} // namespace

int main()
{
    TEST("tileRotationsTranslateWithOverworldScreens");
    {
        TestProject project("tile_rotations");
        auto west = westDefinition();
        auto east = eastDefinition();
        west.tileRotations = { { .cell = { 2, 0, 1 }, .quarterTurns = 1 } };
        east.tileRotations = { { .cell = { 0, 0, 1 }, .quarterTurns = 3 } };
        project.writeScreen(1, west);
        project.writeScreen(2, east);
        project.writeLayout(eastWestLayout());
        const auto map = OverworldMap::load(project.root);
        CHECK(map.board().tileRotationQuarterTurns({ 2, 0, 1 }) == 1);
        CHECK(map.board().tileRotationQuarterTurns({ 3, 0, 1 }) == 3);
        CHECK(map.board().tileRotationQuarterTurns({ 0, 0, 1 }) == 0);
        const auto originalFingerprint = map.fingerprint();
        east.tileRotations.front().quarterTurns = 2;
        const auto draft = OverworldMap::load(project.root, OverworldDraftOverride {
            .definitions = { { .screen = 2, .definition = east } },
        });
        CHECK(draft.board().tileRotationQuarterTurns({ 3, 0, 1 }) == 2);
        CHECK(draft.fingerprint() != originalFingerprint);
    }
    TEST("one shared fence at a screen boundary and one translated interior edge");
    {
        TestProject project("fences");
        auto west = westDefinition();
        auto east = eastDefinition();
        west.fences = { { { 2, 1, 1 }, TileType::FenceEast } };
        east.fences = { { { 0, 1, 1 }, TileType::FenceWest },
            { { 1, 1, 1 }, TileType::FenceNorth } };
        project.writeScreen(1, west);
        project.writeScreen(2, east);
        project.writeLayout(eastWestLayout());
        const auto map = OverworldMap::load(project.root);
        CHECK(map.board().fences().size() == 2);
        CHECK(map.board().hasFenceBetween({ 2, 1, 1 }, { 3, 1, 1 }));
        CHECK(map.board().hasFenceBetween({ 4, 0, 1 }, { 4, 1, 1 }));
    }
    TEST("lecternTextTranslatesWithOverworldScreens");
    {
        TestProject project("lectern");
        auto east = eastDefinition();
        east.layers[1][1][1] = tileTypeToChar(TileType::LecternWest);
        east.lecterns = { { .cell = { 1, 1, 1 }, .text = "Explore the next island." } };
        project.writeScreen(1, westDefinition());
        project.writeScreen(2, east);
        project.writeLayout(eastWestLayout());
        const auto map = OverworldMap::load(project.root);
        CHECK(map.board().lecternAt({ 4, 1, 1 }) != nullptr);
        CHECK(map.board().lecternAt({ 4, 1, 1 })->text == east.lecterns[0].text);
        CHECK(map.board().tileAt({ 4, 1, 1 }) == TileType::LecternWest);
    }
    testCameraAndLightingRemainSpecificToEachOverworldScreen();
    testWeatherChangesHalfwayBetweenScreens();
    testLightingEditsPreserveOverworldFingerprint();
    testLayoutRoundTripIsCanonical();
    testLayoutNumbersHaveToFit();
    testOneTileScreenCanEnterItsStartingPuzzle();
    testCompositionAndGameplayCrossASeam();
    testNegativeSlotsNormalizeWithoutChangingIdentity();
    testObjectLinkColorsStayLocalToTheirAuthoredScreen();
    testActionAdmissionAndCameraTransition();
    testLayoutValidationAndIndependentScreens();
    testSelectorOwnershipAndCoverage();
    testSavedPuzzleSelectorsUnlockFromComposedPrerequisites();
    testDraftOverridesMustNameEachScreenOnce();

    if (failures != 0) {
        std::cerr << failures << " of " << checks << " checks failed\n";
        return 1;
    }
    std::cout << checks << " checks passed\n";
    return 0;
}
