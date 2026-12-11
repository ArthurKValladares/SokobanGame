#include "TestHarness.hpp"

#include "engine/GameplayAudioMotion.hpp"
#include "engine/GameplayPresentation.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <array>
#include <iostream>

namespace {

using namespace sokoban;

constexpr EntityTarget hero { EntityKind::Player, 7 };
constexpr EntityTarget object { EntityKind::Movable, 8 };

Puzzle groundLevel(
    std::optional<TileType> surface = std::nullopt,
    std::optional<TileType> support = std::nullopt)
{
    Puzzle::Definition definition {
        .layers = { { "......" }, { "C     " }, { "      " } },
    };
    if (surface) definition.layers[1][0][1] = tileTypeToChar(*surface);
    if (support) definition.layers[0][0][1] = tileTypeToChar(*support);
    return Puzzle::loadFromDefinition(definition, "audio contact test");
}

struct Scene {
    GameplayPresentation presentation;
    std::array<ActionScheduler::InFlight, 1> actions;

    Scene(TileType objectType = TileType::Rock)
    {
        auto& plan = actions[0].plan;
        plan.before.players.push_back({ .id = hero.id, .cell = { 0, 0, 1 } });
        plan.before.movables.push_back(
            {
                .id = object.id,
                .type = objectType,
                .cell = { 1, 0, 1 },
            });
        plan.after = plan.before;
        plan.durationSeconds = 1.0f;
        plan.presentation.durationSeconds = 1.0f;
        plan.presentation.motions = {
            { .target = hero,
              .from = { 0, 0, 1 },
              .to = { 1, 0, 1 },
              .durationSeconds = 1 },
            { .target = object,
              .from = { 1, 0, 1 },
              .to = { 2, 0, 1 },
              .durationSeconds = 1 },
        };
        plan.presentation.animations.push_back(
            {
                .target = hero,
                .initialUse = AnimationUse::PlayerMove,
            });
    }

    void sample(float seconds = 0.25f)
    {
        auto& action = actions[0];
        action.elapsedSeconds = seconds;
        presentation.resetEntities(action.plan.before);
        presentation.beginAction(action.plan, action.plan.before);
        presentation.seekAction(action.plan, std::max(seconds, 0.0f));
    }

    std::vector<uint64_t> walkers(const Puzzle& puzzle) const
    {
        std::vector<uint64_t> result;
        walkingHeroesOnGround(puzzle, presentation, actions, result);
        return result;
    }

    bool scrapes(const Puzzle& puzzle) const
    {
        return stonesScrapingGround(puzzle, presentation, actions);
    }
};

void testGroundedWalkingAndStoneMotion()
{
    TEST("groundedWalkingAndStoneMotion");
    Scene scene;
    scene.sample();
    const Puzzle puzzle = groundLevel();
    CHECK(scene.walkers(puzzle) == std::vector<uint64_t> { hero.id });
    // No pushing flag or pushing animation: autonomous stone contact counts.
    CHECK(scene.scrapes(puzzle));
    scene.sample(1.0f);
    CHECK(!scene.scrapes(puzzle));
}

void testNonStonePushesDoNotScrape()
{
    TEST("nonStonePushesDoNotScrape");
    const Puzzle puzzle = groundLevel();
    for (const auto type : { TileType::RobotNorth,
                             TileType::MagicMirrorNorthWest,
                             TileType::Ice,
                             TileType::LilyPad,
                             TileType::TurretNorth }) {
        Scene scene(type);
        scene.actions[0].plan.playerPushing = true;
        scene.actions[0].plan.presentation.animations[0].initialUse =
            AnimationUse::PlayerPush;
        scene.sample();
        CHECK(!scene.scrapes(puzzle));
    }
    for (const auto type : { TileType::Rock,
                             TileType::RoundRock,
                             TileType::Crystal,
                             TileType::SkippingCrystal }) {
        Scene scene(type);
        scene.sample();
        CHECK(scene.scrapes(puzzle));
    }
}

void testIceBeltsWaterAndUnsupportedContact()
{
    TEST("iceBeltsWaterAndUnsupportedContact");
    Scene scene;
    scene.sample(0.75f);
    for (const auto surface : { TileType::ConveyorRight }) {
        const Puzzle puzzle = groundLevel(surface);
        CHECK(scene.walkers(puzzle).empty());
    }
    scene.sample(0.25f);
    for (const auto surface : { TileType::ConveyorRight }) {
        CHECK(!scene.scrapes(groundLevel(surface)));
    }
    for (const auto support : { TileType::Water, TileType::Air }) {
        CHECK(!scene.scrapes(groundLevel(std::nullopt, support)));
    }
    // Fallen ice is a dynamic floor in the unit's cell, rather than a
    // static tile remaining in the authored board grid.
    scene.actions[0].plan.before.movables.push_back(
        {
            .id = 9,
            .type = TileType::Ice,
            .cell = { 1, 0, 1 },
            .fallen = true,
        });
    scene.sample(0.75f);
    CHECK(scene.walkers(groundLevel()).empty());
    scene.sample(0.25f);
    CHECK(!scene.scrapes(groundLevel()));
}

void testGroundContactEndsWhenFallingBegins()
{
    TEST("groundContactEndsWhenFallingBegins");
    Scene scene;
    auto& track = scene.actions[0].plan.presentation.motions[1];
    track.to = { 2, 0, -1 };
    track.durationSeconds = 3.0f;
    scene.actions[0].plan.presentation.durationSeconds = 3.0f;
    const Puzzle puzzle = groundLevel();
    scene.sample(0.2f);
    CHECK(scene.scrapes(puzzle));
    scene.sample(1.5f);
    CHECK(!scene.scrapes(puzzle));
}

void testPlatformAndRobotRidersStaySilent()
{
    TEST("platformAndRobotRidersStaySilent");
    const Puzzle puzzle = groundLevel();
    for (const auto kind : { EntityKind::Elevator,
                             EntityKind::Minecart,
                             EntityKind::Movable,
                             EntityKind::Player }) {
        Scene scene;
        const float carrierZ = kind == EntityKind::Minecart ? 1.0f : 0.0f;
        auto& motions = scene.actions[0].plan.presentation.motions;
        motions[0].from = { 1, 0, 1 };
        motions[0].to = { 2, 0, 1 };
        motions.push_back(
            {
                .target = { kind, 99 },
                .from = { 1, 0, carrierZ },
                .to = { 2, 0, carrierZ },
                .durationSeconds = 1,
            });
        scene.sample();
        CHECK(scene.walkers(puzzle).empty());
        CHECK(!scene.scrapes(puzzle));
    }
}

void testReverseDeferredAndAirborneMotionStaySilent()
{
    TEST("reverseDeferredAndAirborneMotionStaySilent");
    const Puzzle puzzle = groundLevel();
    Scene reverse;
    reverse.actions[0].plan.reversed = true;
    reverse.sample();
    CHECK(reverse.walkers(puzzle).empty());
    CHECK(!reverse.scrapes(puzzle));
    Scene deferred;
    deferred.sample(-0.25f);
    CHECK(deferred.walkers(puzzle).empty());
    CHECK(!deferred.scrapes(puzzle));
    Scene airborne;
    for (auto& motion : airborne.actions[0].plan.presentation.motions)
        motion.arcHeight = 0.2f;
    airborne.sample();
    CHECK(airborne.walkers(puzzle).empty());
    CHECK(!airborne.scrapes(puzzle));
}

void testSlidingHeroDoesNotWalkOnArrivalGround()
{
    TEST("slidingHeroDoesNotWalkOnArrivalGround");
    Scene scene;
    scene.actions[0].plan.before.players[0].sliding = MoveDirection::Right;
    scene.sample();
    CHECK(scene.walkers(groundLevel()).empty());
}

void testBeltDepartureStaysSilentOnArrivalGround()
{
    TEST("beltDepartureStaysSilentOnArrivalGround");
    Scene scene;
    scene.actions[0].plan.presentation.motions[0].from = { 1, 0, 1 };
    scene.actions[0].plan.presentation.motions[0].to = { 2, 0, 1 };
    scene.actions[0].plan.before.players[0].cell = { 1, 0, 1 };
    scene.sample(0.75f);
    CHECK(scene.walkers(groundLevel(TileType::ConveyorRight)).empty());
}

void testIndependentLowerFloorMotionDoesNotCarryAStone()
{
    TEST("independentLowerFloorMotionDoesNotCarryAStone");
    Scene scene;
    scene.actions[0].plan.presentation.motions.push_back(
        {
            .target = { EntityKind::Elevator, 99 },
            .from = { 1, 0, -1 },
            .to = { 2, 0, -1 },
            .durationSeconds = 1,
        });
    scene.sample();
    CHECK(scene.scrapes(groundLevel()));
}

void testStationaryGesturesCannotExtendFootsteps()
{
    TEST("stationaryGesturesCannotExtendFootsteps");
    Scene scene;
    scene.actions[0].plan.presentation.motions.erase(
        scene.actions[0].plan.presentation.motions.begin());
    auto& animation = scene.actions[0].plan.presentation.animations[0];
    animation.initialUse = AnimationUse::PlayerPush;
    scene.sample();
    CHECK(scene.walkers(groundLevel()).empty());
    animation.initialUse = AnimationUse::PlayerIdle;
    scene.sample();
    // The pose tracker can retain the last contact of a previously tracked
    // walk fading to idle. Application rejects idle heroes it never followed.
    CHECK(scene.walkers(groundLevel()) == std::vector<uint64_t> { hero.id });
}

void testPlatformLoopsRequireForwardActiveTravel()
{
    TEST("platformLoopsRequireForwardActiveTravel");
    const Puzzle puzzle = groundLevel();
    for (const auto kind : { EntityKind::Minecart, EntityKind::Elevator }) {
        std::array<ActionScheduler::InFlight, 1> actions;
        auto& flight = actions[0];
        auto& plan = flight.plan;
        const EntityTarget platform { kind, resolvedEntityId(kind, invalidEntityId, 0) };
        if (kind == EntityKind::Minecart) {
            plan.before.minecarts.push_back({ .cell = { 0, 0, 1 } });
        } else {
            plan.before.elevators.push_back({ .cell = { 0, 0, 0 } });
        }
        plan.after = plan.before;
        if (kind == EntityKind::Minecart) {
            plan.after.minecarts[0].cell.x = 2;
        } else {
            plan.after.elevators[0].cell.z = 2;
        }
        plan.durationSeconds = 1.0f;
        plan.presentation.durationSeconds = 1.0f;
        plan.presentation.motions.push_back({
            .target = platform,
            .from = kind == EntityKind::Minecart ? Vec3 { 0, 0, 1 } : Vec3 { 0, 0, 0 },
            .to = kind == EntityKind::Minecart ? Vec3 { 2, 0, 1 } : Vec3 { 0, 0, 2 },
            .startSeconds = 0.25f,
            .durationSeconds = 0.5f,
        });
        GameplayPresentation presentation;
        const auto sample = [&](float seconds) {
            flight.elapsedSeconds = seconds;
            presentation.resetEntities(plan.before);
            presentation.beginAction(plan, plan.before);
            presentation.seekAction(plan, std::max(seconds, 0.0f));
            return movementLoopState(puzzle, presentation, actions);
        };
        const auto checkSilent = [&](const MovementLoopState& loops) {
            CHECK(!loops.minecartTravel);
            CHECK(!loops.elevatorTravel);
        };

        const auto moving = sample(0.5f);
        CHECK(moving.minecartTravel == (kind == EntityKind::Minecart));
        CHECK(moving.elevatorTravel == (kind == EntityKind::Elevator));
        if (kind == EntityKind::Elevator) {
            CHECK(presentation.elevators()[0].renderPosition.z > 0.0f);
            CHECK(presentation.elevators()[0].renderPosition.z < 2.0f);
        }
        // A visible moving sample without an owning admitted action cannot
        // request a loop; neither can a deferred or stationary track.
        checkSilent(movementLoopState(puzzle, presentation, {}));
        checkSilent(sample(-0.1f));
        checkSilent(sample(0.1f));
        checkSilent(sample(0.8f));
        plan.reversed = true;
        checkSilent(sample(0.5f));
        plan.reversed = false;
        flight.silentReset = true;
        checkSilent(sample(0.5f));
        flight.silentReset = false;
        const auto resumed = sample(0.5f);
        CHECK(resumed.minecartTravel == (kind == EntityKind::Minecart));
        CHECK(resumed.elevatorTravel == (kind == EntityKind::Elevator));
    }
}

} // namespace

int main()
{
    testGroundedWalkingAndStoneMotion();
    testNonStonePushesDoNotScrape();
    testIceBeltsWaterAndUnsupportedContact();
    testGroundContactEndsWhenFallingBegins();
    testPlatformAndRobotRidersStaySilent();
    testReverseDeferredAndAirborneMotionStaySilent();
    testSlidingHeroDoesNotWalkOnArrivalGround();
    testBeltDepartureStaysSilentOnArrivalGround();
    testIndependentLowerFloorMotionDoesNotCarryAStone();
    testStationaryGesturesCannotExtendFootsteps();
    testPlatformLoopsRequireForwardActiveTravel();
    if (failures == 0) {
        std::cout << "GameplayAudioMotionTests: " << checks
                  << " checks passed\n";
        return 0;
    }
    std::cerr << "GameplayAudioMotionTests: " << failures << " of " << checks
              << " checks failed\n";
    return 1;
}
