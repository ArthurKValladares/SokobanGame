#include "TestHarness.hpp"

#include "engine/ElevatorVisuals.hpp"
#include "engine/GameplayLoop.hpp"
#include "engine/PhysicalAudio.hpp"
#include "engine/render/WaterGeometry.hpp"

#include <algorithm>
#include <array>
#include <iostream>

namespace {

using namespace sokoban;

Puzzle makePuzzle(std::vector<std::vector<std::string>> layers)
{
    Puzzle::Definition definition { .layers = std::move(layers) };
    return Puzzle::loadFromDefinition(definition, "physical audio test");
}

constexpr EntityTarget rock { EntityKind::Movable, 9 };
constexpr EntityTarget hero { EntityKind::Player, 7 };

ActionPlan droppingObject(TileType type)
{
    ActionPlan action;
    action.before.movables.push_back(
        { .id = rock.id, .type = type, .cell = { 1, 0, 3 } });
    action.after = action.before;
    action.after.movables[0].cell.z = 1;
    action.presentation.motions.push_back({
        .target = rock,
        .from = { 1, 0, 3 },
        .to = { 1, 0, 1 },
        .startSeconds = 0.25f,
        .durationSeconds = 0.5f,
    });
    return action;
}

std::vector<GameplaySoundCue> sounds(
    const Puzzle& puzzle,
    const ActionPlan& action)
{
    std::vector<GameplaySoundCue> cues;
    appendPhysicalSoundCues(cues, puzzle, action,
        actionLegs(&puzzle, action, {}, action.durationSeconds));
    return cues;
}

std::size_t countSound(
    const GameplayLoop::UpdateResult& result,
    GameplaySound sound)
{
    return static_cast<std::size_t>(
        std::ranges::count(result.sounds, sound, &GameplaySoundEvent::sound));
}

void testSplashSharesLeadingEdgeTimingAndDeliversOnce()
{
    TEST("splashSharesLeadingEdgeTimingAndDeliversOnce");
    const Puzzle puzzle = makePuzzle({ { "..W." }, { "CR  " } });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.25f);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    const auto first = GameplayLoop::update(
        puzzle,
        session,
        presentation,
        { .right = { .pressed = true } },
        0.01f,
        true);
    CHECK(countSound(first, GameplaySound::WaterSplashHeavy) == 0);
    // It goes out over the water in the step, and into it after that.
    const auto fall = GameplayLoop::update(puzzle, session, presentation, {}, 0.25f, true);
    CHECK(countSound(fall, GameplaySound::WaterSplashHeavy) == 0);
    CHECK(!session.inFlight().empty());
    if (session.inFlight().empty()) return;
    const auto& flight = session.inFlight().front();
    const auto contacts = waterEntryContacts(
        puzzle,
        flight.plan,
        actionLegs(&puzzle, flight.plan, flight.legs,
            flight.mechanicalDurationSeconds, session.stepDurationSeconds()));
    CHECK(contacts.size() == 1);
    if (contacts.empty()) return;
    const float contactSeconds = contacts[0].triggerSeconds;
    checkNear(
        contactSeconds,
        config::fallSecondsPerLayer * config::waterDepthBelowGround,
        "block water contact");
    CHECK(contacts[0].heavy);
    const auto impact = GameplayLoop::update(
        puzzle,
        session,
        presentation,
        {},
        contactSeconds - 0.01f + 0.001f,
        true);
    CHECK(countSound(impact, GameplaySound::WaterSplashHeavy) == 1);
    const auto splash = std::ranges::find(
        impact.sounds,
        GameplaySound::WaterSplashHeavy,
        &GameplaySoundEvent::sound);
    CHECK(splash != impact.sounds.end());
    if (splash != impact.sounds.end()) {
        CHECK(splash->source.entity == contacts[0].target);
        CHECK(splash->source.material == SoundMaterial::Water);
        CHECK(
            splash->source.position ==
            contacts[0].position - Vec3({ 0.5f, 0.5f, 0.0f }));
    }
    RenderFrameData frame;
    presentation.appendWaterRippleRenderData(frame);
    CHECK(frame.waterRippleCount == 1);
    if (frame.waterRippleCount == 1) {
        CHECK(frame.waterRipples[0].position == contacts[0].position);
        checkNear(
            frame.waterRipples[0].ageSeconds,
            0.001f,
            "sound and ripple share impact time");
    }
    const auto after =
        GameplayLoop::update(puzzle, session, presentation, {}, 0.5f, true);
    CHECK(countSound(after, GameplaySound::WaterSplashHeavy) == 0);
    const auto undo = GameplayLoop::update(
        puzzle, session, presentation, { .undoPressed = true }, 0.01f, true);
    CHECK(undo.sounds.size() == 1 && undo.sounds.front().sound == GameplaySound::Undo);
    CHECK(countSound(undo, GameplaySound::WaterSplashHeavy) == 0);
}

void testWaterDropLightHeavyAndStableIdentity()
{
    TEST("waterDropLightHeavyAndStableIdentity");
    const Puzzle puzzle =
        makePuzzle({ { ".W.." }, { "C   " }, { "    " }, { "    " } });
    ActionPlan action;
    action.before.players.push_back({ .id = hero.id, .cell = { 1, 0, 3 } });
    action.before.movables.push_back(
        { .id = rock.id, .type = TileType::Rock, .cell = { 1, 0, 3 } });
    action.after = action.before;
    action.after.players[0].cell.z = 1;
    action.after.players[0].dead = true;
    action.after.players[0].drowned = true;
    action.after.movables[0].cell.z = 1;
    action.after.movables[0].fallen = true;
    action.durationSeconds = 1.0f;
    action.presentation.motions = {
        { .target = hero,
          .from = { 1, 0, 3 },
          .to = { 1, 0, 0 },
          .durationSeconds = 1 },
        { .target = rock,
          .from = { 1, 0, 3 },
          .to = { 1, 0, 0 },
          .durationSeconds = 1 },
    };
    const auto contacts = waterEntryContacts(
        puzzle, action, actionLegs(&puzzle, action, {}, 1.0f));
    CHECK(contacts.size() == 2);
    if (contacts.size() != 2) return;
    checkNear(
        contacts[0].triggerSeconds,
        (2.0f + config::waterDepthBelowGround) / 3.0f,
        "drop meets actual water surface");
    CHECK(!contacts[0].heavy && contacts[1].heavy);
    CHECK(contacts[0].intensity < contacts[1].intensity);
    const auto cues = sounds(puzzle, action);
    CHECK(
        std::ranges::count(
            cues, GameplaySound::WaterSplashLight, &GameplaySoundCue::sound) ==
        1);
    CHECK(
        std::ranges::count(
            cues, GameplaySound::WaterSplashHeavy, &GameplaySoundCue::sound) ==
        1);
    // An already submerged id reordered by an entity insertion is no new entry.
    action.before = action.after;
    action.after.movables.insert(
        action.after.movables.begin(),
        { .id = 42, .type = TileType::Rock, .cell = { 3, 0, 1 } });
    CHECK(waterEntryContacts(
        puzzle, action, actionLegs(&puzzle, action, {}, 1.0f)).empty());
    action.reversed = true;
    CHECK(sounds(puzzle, action).empty());
}

void testSkipsShareRippleTimeAndExcludeMouthsAndMountedLandings()
{
    TEST("skipsShareRippleTimeAndExcludeMouthsAndMountedLandings");
    const Puzzle puzzle = makePuzzle({ { ".WW." }, { "C   " }, { "    " } });
    ActionPlan action;
    action.before.movables.push_back(
        { .id = rock.id, .type = TileType::RoundRock, .cell = { 1, 0, 1 } });
    action.after = action.before;
    action.presentation.motions = {
        { .target = rock,
          .from = { 1, 0, 1 },
          .to = { 2, 0, 1 },
          .startSeconds = 0.25f,
          .durationSeconds = 0.5f,
          .arcHeight = 0.2f },
        // A portal mouth ends at the edge rather than a water-cell centre.
        { .target = rock,
          .from = { 1, 0, 1 },
          .to = { 1.5f, 0, 1 },
          .durationSeconds = 0.25f,
          .arcHeight = 0.2f },
        // A rock landing on a lily pad is one layer above exposed water.
        { .target = rock,
          .from = { 1, 0, 2 },
          .to = { 2, 0, 2 },
          .durationSeconds = 0.5f,
          .arcHeight = 0.2f },
    };
    const auto contacts = waterSkipContacts(puzzle, action);
    CHECK(contacts.size() == 1);
    if (contacts.empty()) return;
    CHECK(contacts[0].skip);
    checkNear(contacts[0].triggerSeconds, 0.75f, "skip lands at hop end");
    const auto cues = sounds(puzzle, action);
    CHECK(cues.size() == 1 && cues[0].sound == GameplaySound::WaterSkip);
    GameplayPresentation presentation;
    presentation.scheduleRoundRockSkips(puzzle, action, 0.8f);
    RenderFrameData frame;
    presentation.appendWaterRippleRenderData(frame);
    CHECK(frame.waterRippleCount == 1);
    if (frame.waterRippleCount == 1) {
        CHECK(frame.waterRipples[0].position == contacts[0].position);
        checkNear(
            frame.waterRipples[0].ageSeconds,
            0.05f,
            "skip sound and ring time");
    }
    action.reversed = true;
    CHECK(waterSkipContacts(puzzle, action).empty());

    // A hop that orange light lengthens arrives halfway through its jump. A
    // Force Push jump is no hop.
    action.reversed = false;
    action.presentation.motions = {
        { .target = rock, .from = { 0, 0, 1 }, .to = { 2, 0, 1 },
          .startSeconds = 0.25f, .durationSeconds = 0.5f, .teleport = true,
          .teleportBeam = BeamColor::Orange },
        { .target = rock, .from = { 0, 0, 1 }, .to = { 2, 0, 1 },
          .durationSeconds = 0.5f, .teleport = true, .teleportBeam = BeamColor::Blue },
    };
    const auto leaps = waterSkipContacts(puzzle, action);
    CHECK(leaps.size() == 1);
    if (!leaps.empty()) checkNear(leaps[0].triggerSeconds, 0.5f, "skip lands mid-jump");
}

void testWaterEntryIncludesEarlierPlatformLegTravel()
{
    TEST("waterEntryIncludesEarlierPlatformLegTravel");
    const Puzzle puzzle =
        makePuzzle({ { ".W.." }, { "C   " }, { "    " }, { "    " } });
    ActionPlan action;
    action.before.movables.push_back(
        { .id = rock.id, .type = TileType::Rock, .cell = { 0, 0, 1 } });
    action.before.elevators.push_back({ .cell = { 3, 0, 0 } });
    GameState first = action.before;
    first.elevators[0].cell.z = 2;
    action.after = first;
    action.after.movables[0].cell.x = 1;
    action.after.movables[0].fallen = true;
    const std::vector<GameState> states { first, action.after };
    const float platformSeconds =
        0.25f * config::elevatorSecondsPerLayerPerStep * 2.0f;
    const float secondStart = 0.25f + platformSeconds;
    action.presentation.motions.push_back({
        .target = rock,
        .from = { 0, 0, 1 },
        .to = { 1, 0, 0 },
        .startSeconds = secondStart,
        .durationSeconds = 0.25f,
    });
    const auto legs = actionLegs(&puzzle, action, states, 0.5f, 0.25f);
    CHECK(legs.size() == 2);
    if (legs.size() == 2)
        checkNear(
            legs[1].endSeconds, 0.5f + platformSeconds, "platform travel shifts next leg");
    const auto contacts = waterEntryContacts(puzzle, action, legs);
    CHECK(contacts.size() == 1);
    if (!contacts.empty())
        checkNear(
            contacts[0].triggerSeconds,
            secondStart + 0.0625f,
            "water contact follows earlier platform travel");
}

void testLandingMaterialWeightAndSharedDustTiming()
{
    TEST("landingMaterialWeightAndSharedDustTiming");
    const Puzzle puzzle =
        makePuzzle({ { "...." }, { "C   " }, { "    " }, { "    " } });
    constexpr std::array cases {
        std::pair { TileType::Rock, GameplaySound::StoneImpact },
        std::pair { TileType::Crystal, GameplaySound::StoneImpact },
        std::pair { TileType::RobotNorth, GameplaySound::MetalImpact },
        std::pair { TileType::TurretNorth, GameplaySound::MetalImpact },
        std::pair { TileType::MagicMirrorNorthWest, GameplaySound::WoodImpact },
        std::pair { TileType::LilyPad, GameplaySound::WoodImpact },
        std::pair { TileType::Ice, GameplaySound::IceImpact },
    };
    GameplayPresentation presentation;
    for (const auto& [type, sound] : cases) {
        const auto action = droppingObject(type);
        const auto cues = sounds(puzzle, action);
        const auto dust = presentation.buildActionFeedbackCues(puzzle, action);
        CHECK(cues.size() == 1 && cues[0].sound == sound);
        CHECK(dust.size() == 1 && dust[0].kind == GameplayFeedback::Landing);
        if (cues.empty() || dust.empty()) continue;
        checkNear(cues[0].triggerSeconds, 0.75f, "landing at exact track end");
        CHECK(cues[0].triggerSeconds == dust[0].triggerSeconds);
        CHECK(cues[0].source.intensity == dust[0].strength);
        CHECK(cues[0].source.entity == rock);
        CHECK(cues[0].source.position == Vec3({ 1, 0, 1 }));
        if (type == TileType::Crystal)
            CHECK(cues[0].source.material == SoundMaterial::Crystal);
        if (type == TileType::Ice)
            CHECK(cues[0].source.material == SoundMaterial::Ice);
    }
    ActionPlan action;
    action.before.players.push_back({ .id = hero.id, .cell = { 1, 0, 3 } });
    action.after = action.before;
    action.after.players[0].cell.z = 1;
    action.presentation.motions.push_back({
        .target = hero,
        .from = { 1, 0, 3 },
        .to = { 1, 0, 1 },
        .durationSeconds = 0.5f,
    });
    const auto cues = sounds(puzzle, action);
    CHECK(cues.size() == 1 && cues[0].sound == GameplaySound::HeroLanding);
    if (!cues.empty()) CHECK(cues[0].source.intensity < 1.0f);
}

void testCarriedLadderAndVoidArrivalsDoNotImpactGround()
{
    TEST("carriedLadderAndVoidArrivalsDoNotImpactGround");
    const Puzzle puzzle =
        makePuzzle({ { "...." }, { "C   " }, { "    " }, { "    " } });
    auto action = droppingObject(TileType::Rock);
    action.presentation.motions.push_back({
        .target = { EntityKind::Elevator, 11 },
        .from = { 1, 0, 2 },
        .to = { 1, 0, 0 },
        .startSeconds = 0.25f,
        .durationSeconds = 0.5f,
    });
    CHECK(sounds(puzzle, action).empty());
    action.presentation.motions.back().from.x = 3;
    action.presentation.motions.back().to.x = 3;
    CHECK(sounds(puzzle, action).size() == 1);
    action.presentation.motions.resize(1);
    action.presentation.motions[0].to.z = -1;
    CHECK(sounds(puzzle, action).empty());
    const Puzzle ladder =
        makePuzzle({ { "...." }, { "C L." }, { "    " }, { "    " } });
    action = droppingObject(TileType::Rock);
    action.presentation.motions[0].to = { 2, 0, 1 };
    CHECK(sounds(ladder, action).empty());
    action = droppingObject(TileType::Rock);
    action.reversed = true;
    CHECK(physicalFeedbackCues(puzzle, action).empty());
    CHECK(sounds(puzzle, action).empty());
}

void testProductionLandingTimelineDeliversOnce()
{
    TEST("productionLandingTimelineDeliversOnce");
    const Puzzle puzzle = makePuzzle({ { "...." }, { ".   " }, { "C   " } });
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.25f);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    const auto result = GameplayLoop::update(
        puzzle,
        session,
        presentation,
        { .right = { .pressed = true } },
        0.5f,
        true);
    CHECK(countSound(result, GameplaySound::HeroLanding) == 1);
    const auto later =
        GameplayLoop::update(puzzle, session, presentation, {}, 0.5f, true);
    CHECK(countSound(later, GameplaySound::HeroLanding) == 0);
}

void testTurretReactionWaitsForElevatorRiderArrival()
{
    TEST("turretReactionWaitsForElevatorRiderArrival");
    const Puzzle puzzle = Puzzle::loadFromDefinition(
        {
            .layers = { { "......" },
                        { "   C=." },
                        { "     ." },
                        { "     w" } },
            .elevators = { { .cell = { 4, 0, 1 }, .levels = { 1, 3 } } },
        },
        "turret reaction after elevator arrival");
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.25f);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    // The boarding step precedes the ride into the turret's line of sight.
    const auto walking = GameplayLoop::update(
        puzzle,
        session,
        presentation,
        { .right = { .pressed = true } },
        0.3f,
        true);
    CHECK(countSound(walking, GameplaySound::TurretFire) == 0);
    CHECK(walking.turretShots.empty());
    CHECK(session.inFlight().empty());
    const auto departing = GameplayLoop::update(
        puzzle, session, presentation, { .interactPressed = true }, 0.001f, true);
    CHECK(countSound(departing, GameplaySound::TurretFire) == 0);
    CHECK(!session.inFlight().empty());
    if (session.inFlight().empty()) return;
    const auto& action = session.inFlight().front();
    CHECK(!action.turretShots.empty());
    CHECK(action.presentationLegEnds.size() == 1);
    const float arrival =
        0.25f * config::elevatorSecondsPerLayerPerStep * 2.0f;
    if (!action.presentationLegEnds.empty())
        checkNear(
            action.presentationLegEnds[0],
            arrival,
            "turret readiness includes elevator travel");
    const auto riding = GameplayLoop::update(
        puzzle, session, presentation, {}, arrival - 0.002f, true);
    CHECK(countSound(riding, GameplaySound::TurretFire) == 0);
    CHECK(riding.turretShots.empty());
    const auto arrived =
        GameplayLoop::update(puzzle, session, presentation, {}, 0.002f, true);
    CHECK(countSound(arrived, GameplaySound::TurretFire) == 1);
    CHECK(arrived.turretShots.size() == 1);
    if (!arrived.turretShots.empty())
        checkNear(
            arrived.turretShots[0].impactDelaySeconds,
            0.0f,
            "arrival reaction starts without a second wind-up");
    const auto settled =
        GameplayLoop::update(puzzle, session, presentation, {}, 2.0f, true);
    CHECK(countSound(settled, GameplaySound::TurretFire) == 0);
    const auto undo = GameplayLoop::update(
        puzzle, session, presentation, { .undoPressed = true }, 2.0f, true);
    CHECK(undo.sounds.size() == 1 && undo.sounds.front().sound == GameplaySound::Undo);
    CHECK(countSound(undo, GameplaySound::TurretFire) == 0);
    CHECK(undo.turretShots.empty());
}

} // namespace

int main()
{
    try {
        testSplashSharesLeadingEdgeTimingAndDeliversOnce();
        testWaterDropLightHeavyAndStableIdentity();
        testSkipsShareRippleTimeAndExcludeMouthsAndMountedLandings();
        testWaterEntryIncludesEarlierPlatformLegTravel();
        testLandingMaterialWeightAndSharedDustTiming();
        testCarriedLadderAndVoidArrivalsDoNotImpactGround();
        testProductionLandingTimelineDeliversOnce();
        testTurretReactionWaitsForElevatorRiderArrival();
    } catch (const std::exception& error) {
        std::cerr << "FAIL [" << currentTest << "]: " << error.what() << '\n';
        return 1;
    }
    if (failures == 0) {
        std::cout << "PhysicalAudioTests: " << checks << " checks passed\n";
        return 0;
    }
    std::cerr << "PhysicalAudioTests: " << failures << " of " << checks
              << " checks failed\n";
    return 1;
}
