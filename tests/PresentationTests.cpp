// Headless tests for mutable presentation settings, entity interpolation, and
// render-frame construction.

#include "BeamPower.hpp"
#include "TestHarness.hpp"

#include "engine/AmbientMotesConfig.hpp"
#include "engine/AnimationCatalog.hpp"
#include "engine/AnimationPreviewScene.hpp"
#include "engine/AssetManifest.hpp"
#include "engine/BeamConfig.hpp"
#include "engine/BeamEffects.hpp"
#include "engine/ElevatorVisuals.hpp"
#include "engine/LinkColors.hpp"
#include "engine/MinecartGateVisuals.hpp"
#include "engine/MoodLibrary.hpp"
#include "engine/GameplayConfig.hpp"
#include "engine/GameplayLoop.hpp"
#include "engine/GameplayPresentation.hpp"
#include "engine/ParticleConfig.hpp"
#include "engine/RockScratchConfig.hpp"
#include "engine/RobotVisuals.hpp"
#include "engine/PresentationTransactionBuilder.hpp"
#include "engine/PresentationSettings.hpp"
#include "engine/render/SongAreaConfig.hpp"
#include "engine/render/CloudLightConfig.hpp"
#include "engine/render/GroundSeamConfig.hpp"
#include "engine/render/IslandMistConfig.hpp"
#include "engine/render/IslandShadowConfig.hpp"
#include "engine/render/LightingConfig.hpp"
#include "engine/render/SkyCloudLayer.hpp"
#include "engine/Rules.hpp"
#include "engine/StateDelta.hpp"
#include "engine/render/SceneConfig.hpp"
#include "engine/render/WaterConfig.hpp"
#include "engine/render/WaterContactGeometry.hpp"
#include "engine/render/WindConfig.hpp"
#include "engine/RenderFrameBuilder.hpp"
#include "engine/RenderFrameParts.hpp"
#include "engine/render/RenderAssetRequirements.hpp"
#include "engine/RotatorVisuals.hpp"
#include "engine/render/CameraConfig.hpp"
#include "engine/render/IsoScenePreparer.hpp"
#include "engine/render/MirrorConfig.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <ranges>
#include <span>

namespace {

using namespace sokoban;

struct TemporaryEditorProject {
    TemporaryEditorProject()
    {
        const auto unique =
            std::chrono::steady_clock::now().time_since_epoch().count();
        root = std::filesystem::temp_directory_path() /
            ("sokoban_presentation_tests_" + std::to_string(unique));
        source = root / "source";
        runtime = root / "runtime";
        std::filesystem::create_directories(source);
        std::filesystem::create_directories(runtime);
    }

    ~TemporaryEditorProject()
    {
        std::error_code error;
        std::filesystem::remove_all(root, error);
    }

    std::filesystem::path root;
    std::filesystem::path source;
    std::filesystem::path runtime;
};

const AssetManifest& testManifest()
{
    static const AssetManifest manifest = AssetManifest::parse(R"json({
      "format": 1,
      "textures": [
        { "name": "Tex", "path": "t.png" },
        { "name": "GroundGrass", "path": "grass.png" },
        { "name": "GroundRock", "path": "rock.png" },
        { "name": "GroundRockSide", "path": "rock_side.png" },
        { "name": "GroundSplatMap", "path": "splat.png" },
        { "name": "GroundSplatMapOverworld7", "path": "overworld7.png" },
        { "name": "ParticleGlow", "path": "glow.png" }
      ],
      "models": [
        { "name": "Stone", "path": "stone.gltf" },
        { "name": "PowerupForcePush", "path": "force-push.glb", "preserveSourceScale": true },
        { "name": "PowerupRotator", "path": "rotator.glb", "preserveSourceScale": true },
        { "name": "EdgeFence", "path": "edge_fence.glb", "preserveSourceScale": true },
        { "name": "RoundRock", "path": "round-rock.glb" },
        { "name": "Ladder", "path": "ladder.glb", "preserveSourceScale": true },
        { "name": "Glass", "path": "glass.gltf" },
        { "name": "Bricks", "path": "bricks.gltf" },
        {
          "name": "Conveyor",
          "path": "conveyor.gltf",
          "material": {
            "mode": "primitive-materials",
            "slots": [
              { "texture": "Tex", "scrollV": true }
            ]
          }
        },
        { "name": "Mirror", "path": "mirror.gltf" },
        { "name": "Turret", "path": "turret.gltf" },
        { "name": "Robot", "path": "robot.glb", "preserveSourceScale": true },
        { "name": "Lectern", "path": "lectern.glb" },
        {
          "name": "Decoration",
          "path": "decoration.gltf",
          "preserveSourceScale": true
        },
        {
          "name": "PuzzleSelectorAPlayable",
          "path": "PuzzleSelectorAPlayable.glb",
          "preserveSourceScale": true
        },
        {
          "name": "PuzzleSelectorASolved",
          "path": "PuzzleSelectorASolved.glb",
          "preserveSourceScale": true
        },
        {
          "name": "PuzzleSelectorAUnavailable",
          "path": "PuzzleSelectorAUnavailable.glb",
          "preserveSourceScale": true
        },
        {
          "name": "PuzzleSelectorBPlayable",
          "path": "PuzzleSelectorBPlayable.glb",
          "preserveSourceScale": true
        },
        {
          "name": "PuzzleSelectorBSolved",
          "path": "PuzzleSelectorBSolved.glb",
          "preserveSourceScale": true
        },
        {
          "name": "PuzzleSelectorBUnavailable",
          "path": "PuzzleSelectorBUnavailable.glb",
          "preserveSourceScale": true
        },
        {
          "name": "Hero",
          "path": "hero.glb",
          "geometry": "skinned",
          "material": { "mode": "texture", "texture": "Tex" },
          "role": "player"
        },
        {
          "name": "Knight",
          "path": "knight.glb",
          "geometry": "skinned",
          "material": { "mode": "texture", "texture": "Tex" }
        },
        {
          "name": "Bard",
          "path": "bard.glb",
          "geometry": "skinned",
          "material": { "mode": "texture", "texture": "Tex" }
        },
        { "name": "Cleric", "path": "cleric.glb", "geometry": "skinned" },
        { "name": "Engineer", "path": "engineer.glb", "geometry": "skinned" },
        {
          "name": "Enemy",
          "path": "enemy.glb",
          "geometry": "skinned",
          "material": { "mode": "texture", "texture": "Tex" },
          "role": "enemy"
        },
        { "name": "RotatorClockwise", "path": "rotator-cw.glb", "preserveSourceScale": true },
        { "name": "RotatorCounterClockwise", "path": "rotator-ccw.glb", "preserveSourceScale": true },
        { "name": "RotatorGear", "path": "rotator-gear.glb", "preserveSourceScale": true },
        { "name": "LockPlate", "path": "lock.glb", "preserveSourceScale": true },
        { "name": "RotatorIconClockwise", "path": "rotator-icon-cw.glb", "preserveSourceScale": true },
        { "name": "RotatorIconCounterClockwise", "path": "rotator-icon-ccw.glb", "preserveSourceScale": true },
        { "name": "ElevatorPlatform", "path": "platform.glb" },
        { "name": "CrumblingFloor", "path": "slab.glb" },
        { "name": "TreeRoots", "path": "roots.glb" },
        { "name": "CrumblingFloorShards", "path": "slab.glb", "geometry": "skinned" },
        { "name": "MinecartRailStraight", "path": "rail-straight.glb", "preserveSourceScale": true },
        { "name": "MinecartRailStop", "path": "rail-stop.glb", "preserveSourceScale": true },
        { "name": "MinecartRailCorner", "path": "rail-corner.glb", "preserveSourceScale": true },
        { "name": "MinecartHandcar", "path": "minecart.glb", "preserveSourceScale": true }
      ],
      "animations": [
        { "name": "Idle", "path": "a.glb", "role": "player-idle" },
        { "name": "Move", "path": "a.glb", "role": "player-move" },
        { "name": "Push", "path": "a.glb", "role": "player-push" },
        { "name": "Death", "path": "a.glb", "role": "player-death" },
        { "name": "DeadIdle", "path": "a.glb", "role": "player-dead-idle" },
        { "name": "EnemyAttack", "path": "a.glb", "role": "enemy-attack" },
        { "name": "RobotDrive", "path": "robot.glb", "clip": 0 },
        { "name": "Dance", "path": "dance.glb", "clip": 1 },
        { "name": "DanceMove", "path": "dance.glb", "clip": 2 },
        { "name": "FloorCrumble", "path": "slab.glb" }
      ],
      "tiles": [
        { "tile": "Wall", "model": "Bricks" },
        { "tile": "Ladder", "model": "Ladder" },
        { "tile": "Rock", "model": "Stone" },
        { "tile": "Force Push", "model": "PowerupForcePush" },
        { "tile": "Rotator", "model": "PowerupRotator" },
        { "tile": "Fence North", "model": "EdgeFence" },
        { "tile": "Fence East", "model": "EdgeFence" },
        { "tile": "Fence South", "model": "EdgeFence" },
        { "tile": "Fence West", "model": "EdgeFence" },
        { "tile": "Round Rock", "model": "RoundRock" },
        { "tile": "Ice", "model": "Glass" },
        { "tile": "Conveyor Up", "model": "Conveyor" },
        { "tile": "Conveyor Down", "model": "Conveyor" },
        { "tile": "Conveyor Right", "model": "Conveyor" },
        { "tile": "Conveyor Left", "model": "Conveyor" },
        { "tile": "Mirror North-West", "model": "Mirror" },
        { "tile": "Mirror North-East", "model": "Mirror" },
        { "tile": "Mirror South-West", "model": "Mirror" },
        { "tile": "Mirror South-East", "model": "Mirror" },
        { "tile": "Turret North", "model": "Turret" },
        { "tile": "Turret East", "model": "Turret" },
        { "tile": "Turret South", "model": "Turret" },
        { "tile": "Turret West", "model": "Turret" },
        { "tile": "Robot North", "model": "Robot" },
        { "tile": "Robot East", "model": "Robot" },
        { "tile": "Robot South", "model": "Robot" },
        { "tile": "Robot West", "model": "Robot" },
        { "tile": "Player", "model": "Hero" },
        { "tile": "Enemy", "model": "Enemy" },
        { "tile": "Rotator Clockwise", "model": "RotatorClockwise" },
        { "tile": "Lock Plate", "model": "LockPlate" },
        { "tile": "Rotator Counter-Clockwise", "model": "RotatorCounterClockwise" },
        { "tile": "Elevator", "model": "ElevatorPlatform" },
        { "tile": "Crumbling Floor", "model": "CrumblingFloor" },
        { "tile": "Rail Straight North-South", "model": "MinecartRailStraight" },
        { "tile": "Rail Straight East-West", "model": "MinecartRailStraight" },
        { "tile": "Rail Corner North-East", "model": "MinecartRailCorner" },
        { "tile": "Rail Corner South-East", "model": "MinecartRailCorner" },
        { "tile": "Rail Corner South-West", "model": "MinecartRailCorner" },
        { "tile": "Rail Corner North-West", "model": "MinecartRailCorner" },
        { "tile": "Rail Stop North-South", "model": "MinecartRailStop" },
        { "tile": "Rail Stop East-West", "model": "MinecartRailStop" },
        { "tile": "Minecart", "model": "MinecartHandcar" },
        { "tile": "Lectern", "model": "Lectern" },
        { "tile": "Lectern North", "model": "Lectern" },
        { "tile": "Lectern East", "model": "Lectern" },
        { "tile": "Lectern West", "model": "Lectern" }
      ]
    })json");
    return manifest;
}

AnimationCatalog testAnimationCatalog()
{
    return AnimationCatalog::parse(R"json({
      "format": 2,
      "clips": [
        { "animation": "Idle", "speed": 1.0, "duration": 2.0 },
        { "animation": "Move", "speed": 1.0, "duration": 1.0 },
        { "animation": "Push", "speed": 1.0, "duration": 1.0 },
        { "animation": "Death", "speed": 1.0, "duration": 1.0 },
        { "animation": "DeadIdle", "speed": 1.0, "duration": 0.0 },
        { "animation": "EnemyAttack", "speed": 1.0, "duration": 1.0 },
        { "animation": "RobotDrive", "speed": 1.0, "duration": 2.0 },
        { "animation": "Dance", "speed": 1.0, "duration": 1.8 },
        { "animation": "DanceMove", "speed": 1.0, "duration": 0.9 },
        { "animation": "FloorCrumble", "speed": 1.0, "duration": 0.6 }
      ],
      "uses": [
        { "id": "player.idle", "animation": "Idle", "speed": 1.0 },
        { "id": "player.move", "animation": "Move", "speed": 1.0 },
        { "id": "player.push", "animation": "Push", "speed": 1.0 },
        { "id": "player.pull", "animation": "Push", "speed": 1.0 },
        { "id": "player.death", "animation": "Death", "speed": 1.0,
          "startAfter": { "use": "enemy.attack", "event": "attack-connected" } },
        { "id": "player.dead-idle", "animation": "DeadIdle", "speed": 1.0 },
        { "id": "enemy.idle", "animation": "Idle", "speed": 1.0 },
        { "id": "enemy.attack", "animation": "EnemyAttack", "speed": 1.0,
          "events": [{ "id": "attack-connected", "at": 0.9 }] },
        { "id": "song.dance", "animation": "Dance", "speed": 1.0 },
        { "id": "song.dance-move", "animation": "DanceMove", "speed": 1.0 },
        { "id": "mirror-preview.player-idle", "animation": "Idle", "speed": 1.0 },
        { "id": "mirror-preview.player-dead-idle", "animation": "DeadIdle", "speed": 1.0 },
        { "id": "editor.player-idle", "animation": "Idle", "speed": 1.0 },
        { "id": "editor.enemy-idle", "animation": "Idle", "speed": 1.0 },
        { "id": "thumbnail.player-idle", "animation": "Idle", "speed": 1.0 },
        { "id": "thumbnail.enemy-idle", "animation": "Idle", "speed": 1.0 }
      ]
    })json", testManifest());
}

bool near(float left, float right)
{
    return std::abs(left - right) < 0.0001f;
}

GameState stateWithPlayer(GridPosition3 player)
{
    GameState state;
    state.players.push_back({ .cell = player });
    return state;
}

void testPresentationTransactionResolvesActorIndependentDependencies()
{
    TEST("presentationTransactionResolvesActorIndependentDependencies");
    AnimationCatalog animations = testAnimationCatalog();
    animations.setGlobalSpeed(testManifest().enemyAttackAnimation(), 2.0f);

    const EntityTarget sourceTarget { EntityKind::Enemy, 41 };
    const EntityTarget dependentTarget { EntityKind::Player, 73 };
    PresentationTransactionBuilder builder(&animations);
    builder.setInitialAnimation(sourceTarget, AnimationUse::EnemyIdle, 0.25f);
    builder.setInitialAnimation(dependentTarget, AnimationUse::PlayerIdle, 0.5f);
    builder.addMotion({
        .target = dependentTarget,
        .from = { 0.0f, 0.0f, 1.0f },
        .to = { 1.0f, 0.0f, 1.0f },
        .durationSeconds = 0.2f,
    });
    const auto source = builder.addAnimation({
        .target = sourceTarget,
        .use = AnimationUse::EnemyAttack,
        .completionUse = AnimationUse::EnemyIdle,
    });
    const auto dependent = builder.addAnimation({
        .target = dependentTarget,
        .use = AnimationUse::PlayerDeath,
        .completionUse = AnimationUse::PlayerDeadIdle,
    });
    CHECK(builder.startAfterCatalogEvent(dependent, source));

    const ActionPresentationTimeline timeline = builder.build();
    CHECK(timeline.motions.size() == 1);
    CHECK(timeline.motions[0].target == dependentTarget);
    CHECK(timeline.animations.size() == 2);

    const auto dependentTrack = std::ranges::find(
        timeline.animations,
        dependentTarget,
        &ActionAnimationTrack::target);
    CHECK(dependentTrack != timeline.animations.end());
    if (dependentTrack != timeline.animations.end()) {
        CHECK(dependentTrack->segments.size() == 1);
        CHECK(near(dependentTrack->initialClipTimeSeconds, 0.5f));
        CHECK(near(dependentTrack->segments[0].startSeconds, 0.45f));
        CHECK(dependentTrack->segments[0].completionUse ==
            AnimationUse::PlayerDeadIdle);
    }
    CHECK(near(timeline.durationSeconds, 1.45f));
}

void testPresentationTransactionRejectsDependencyCycles()
{
    TEST("presentationTransactionRejectsDependencyCycles");
    AnimationCatalog animations = testAnimationCatalog();
    PresentationTransactionBuilder builder(&animations);
    const auto first = builder.addAnimation({
        .target = { EntityKind::Player, 1 },
        .use = AnimationUse::PlayerMove,
        .completionUse = AnimationUse::PlayerIdle,
    });
    const auto second = builder.addAnimation({
        .target = { EntityKind::Movable, 2 },
        .use = AnimationUse::PlayerPush,
        .completionUse = AnimationUse::PlayerIdle,
    });
    CHECK(builder.startAfterEvent(first, second, "first-ready"));
    CHECK(builder.startAfterEvent(second, first, "second-ready"));

    bool threw = false;
    try {
        (void)builder.build();
    } catch (const std::runtime_error&) {
        threw = true;
    }
    CHECK(threw);
}

void testButtonPulseTracksSurviveIdenticalEndpoints()
{
    TEST("buttonPulseTracksSurviveIdenticalEndpoints");
    const GridPosition3 button { 0, 0, 1 }, gate { 3, 0, 1 };
    const auto puzzle = Puzzle::loadFromDefinition({
        .layers = { { "...." }, { "C  G" } },
        .gates = { { .cell = gate, .pressurePlates = { button } } },
        .plates = { { .cell = button, .tile = TileType::Button } },
    }, "transient button controls");
    const auto before = rules::initialState(puzzle);
    const auto preview = rules::previewActivation(puzzle, before);
    CHECK(preview.has_value());
    if (!preview) return;
    CHECK(preview->after == before);
    CHECK(preview->pulsedButtons == std::vector<GridPosition3> { button });
    auto action = plans::fromMirrorPreview(before, *preview, 0.1f);
    GameplayPresentation presentation;
    presentation.resetEntities(before);
    action.presentation = presentation.buildActionPresentation(action, std::vector<GameState> {},
        &puzzle, nullptr, 0.1f, {}, {}, preview->pulsedButtons);
    CHECK(std::ranges::count(action.presentation.controls, button, &ActionControlTrack::cell) == 2);
    CHECK(std::ranges::count(action.presentation.controls, gate, &ActionControlTrack::cell) == 2);
    CHECK(action.presentation.durationSeconds >= 0.22f);
    action.durationSeconds = action.presentation.durationSeconds;
    presentation.beginAction(action, before);
    presentation.seekAction(action, 0.035f);
    CHECK(near(presentation.controlActivation(button).value_or(-1.0f), 0.5f));
    CHECK(near(presentation.controlActivation(gate).value_or(-1.0f), 0.5f));
    presentation.seekAction(action, action.durationSeconds);
    CHECK(near(presentation.controlActivation(button).value_or(-1.0f), 0.0f));
    CHECK(near(presentation.controlActivation(gate).value_or(-1.0f), 0.0f));
}

void testUnlinkedButtonPulseIsUndoableAndRestorable()
{
    TEST("unlinkedButtonPulseIsUndoableAndRestorable");
    const GridPosition3 button { 0, 0, 1 };
    const auto puzzle = Puzzle::loadFromDefinition({
        .layers = { { "...." }, { "C   " } },
        .plates = { { .cell = button, .tile = TileType::Button } },
    }, "unlinked button presentation");
    GameplaySession session;
    session.reset(puzzle);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    const auto before = session.state();
    (void)GameplayLoop::update(puzzle, session, presentation, { .interactPressed = true }, 0.035f, false);
    CHECK(session.moving());
    CHECK(session.activeAction().before == session.activeAction().after);
    CHECK(session.inFlight().front().pulsedButtons == std::vector<GridPosition3> { button });
    CHECK(near(presentation.controlActivation(button).value_or(-1.0f), 0.5f));
    (void)GameplayLoop::update(puzzle, session, presentation, {}, 0.5f, false);
    CHECK(!session.moving() && session.state() == before);
    CHECK(session.undoCount() == 1);
    const auto snapshot = session.snapshot();
    if (snapshot.undoStack.empty()) return;
    CHECK(snapshot.undoStack.front().presentation.controls.size() == 2);
    GameplaySession restored;
    CHECK(restored.restore(puzzle, snapshot));
    CHECK(restored.state() == before && restored.undoCount() == 1);
    (void)GameplayLoop::update(puzzle, session, presentation, { .undoPressed = true }, 0.5f, false);
    CHECK(session.state() == before && session.undoCount() == 0);
}

void testControlTracksComposeSeekAndReverse()
{
    TEST("controlTracksComposeSeekAndReverse");
    const GridPosition3 button { 1, 0, 1 };
    const GridPosition3 lever { 2, 0, 1 };
    GameState state;
    GameplaySession::Action pulse {
        .before = state, .after = state,
        .presentation = {
            .durationSeconds = 0.22f,
            .controls = {
                { button, 0.0f, 1.0f, 0.0f, 0.07f },
                { button, 1.0f, 0.0f, 0.10f, 0.12f },
            },
        },
    };
    GameplaySession::Action toggle {
        .before = state, .after = state,
        .presentation = {
            .durationSeconds = 1.0f,
            .controls = { { lever, 0.0f, 1.0f, 0.0f, 1.0f } },
        },
    };
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    CHECK(!presentation.controlActivation(button));
    presentation.beginAction(pulse, state);
    presentation.seekAction(pulse, 0.035f);
    CHECK(near(presentation.controlActivation(button).value_or(-1.0f), 0.5f));
    presentation.beginAction(toggle, state);
    presentation.seekAction(toggle, 0.5f);
    CHECK(near(presentation.controlActivation(lever).value_or(-1.0f), 0.5f));
    CHECK(near(presentation.controlActivation(button).value_or(-1.0f), 0.5f));
    presentation.seekAction(pulse, 0.085f);
    CHECK(near(presentation.controlActivation(button).value_or(-1.0f), 1.0f));
    presentation.seekAction(pulse, 0.16f);
    CHECK(near(presentation.controlActivation(button).value_or(-1.0f), 0.5f));
    presentation.seekAction(pulse, 0.22f);
    CHECK(near(presentation.controlActivation(button).value_or(-1.0f), 0.0f));

    GameplaySession::Action joined = toggle;
    joined.presentation = concatenateTimelines(toggle.presentation,
        ActionPresentationTimeline {
            .durationSeconds = 1.0f,
            .controls = { { lever, 1.0f, 0.0f, 0.0f, 1.0f } },
        }, 1.0f);
    presentation.beginAction(joined, state);
    presentation.seekAction(joined, 0.25f);
    CHECK(near(presentation.controlActivation(lever).value_or(-1.0f), 0.15625f));
    presentation.seekAction(joined, 1.5f);
    CHECK(near(presentation.controlActivation(lever).value_or(-1.0f), 0.5f));
    joined.reversed = true;
    presentation.beginAction(joined, state);
    presentation.seekAction(joined, 1.75f);
    CHECK(near(presentation.controlActivation(lever).value_or(-1.0f), 0.15625f));
    presentation.finishAction(state);
    CHECK(!presentation.controlActivation(lever));
    presentation.seekAction(pulse, 0.035f);
    presentation.resetEntities(state);
    CHECK(!presentation.controlActivation(button));
}

void testPressureControlsFollowLegsOccupantsAndBoarding()
{
    TEST("pressureControlsFollowLegsOccupantsAndBoarding");
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({ { "....." }, { "CP P " } }, "control legs");
    GameState start = rules::initialState(puzzleBoard);
    std::vector<GameState> legs;
    for (int x = 1; x <= 4; ++x) {
        GameState leg = start;
        leg.players[0].cell.x = x;
        legs.push_back(leg);
    }
    GameplayPresentation presentation;
    presentation.resetEntities(start);
    GameplaySession::Action walk {
        .before = start, .after = legs.back(), .durationSeconds = 2.0f,
    };
    walk.presentation = presentation.buildActionPresentation(walk, legs, &puzzleBoard);
    CHECK(walk.presentation.controls.size() == 4);
    presentation.beginAction(walk, start);
    presentation.seekAction(walk, 0.44f);
    CHECK(near(presentation.controlActivation({ 1, 0, 1 }).value_or(-1.0f), 0.5f));
    CHECK(near(presentation.controlActivation({ 3, 0, 1 }).value_or(-1.0f), 0.0f));
    presentation.seekAction(walk, 0.56f);
    CHECK(near(presentation.controlActivation({ 1, 0, 1 }).value_or(-1.0f), 0.5f));
    presentation.seekAction(walk, 1.44f);
    CHECK(near(presentation.controlActivation({ 3, 0, 1 }).value_or(-1.0f), 0.5f));

    // These are the same occupancy rules used by gate signals: living heroes,
    // blocks and enemies press; dead/fallen units and empty carts do not.
    for (int occupant = 0; occupant < 7; ++occupant) {
        GameState after = start;
        if (occupant == 0 || occupant == 3) {
            after.players[0].cell = { 1, 0, 1 };
            after.players[0].dead = occupant == 3;
        } else if (occupant == 1 || occupant == 4) {
            after.movables.push_back({ .cell = { 1, 0, 1 }, .fallen = occupant == 4 });
        } else if (occupant == 2 || occupant == 5) {
            after.enemies.push_back({ .cell = { 1, 0, 1 }, .dead = occupant == 5 });
        } else {
            after.minecarts.push_back({ .cell = { 1, 0, 1 } });
        }
        GameplaySession::Action action { .before = start, .after = after, .durationSeconds = 1.0f };
        const auto timeline = presentation.buildActionPresentation(action, &puzzleBoard);
        CHECK(timeline.controls.size() == (occupant < 3 ? 1 : 0));
    }

    // Boarding presses the plate, and the ride takes the hero off it again.
    constexpr GridPosition3 gate { 0, 0, 1 };
    const Puzzle elevator = Puzzle::loadFromDefinition({
        .layers = { { "....." }, { "G CP." }, { "    ." }, { "   = " } },
        .gates = { { .cell = gate, .pressurePlates = { { 3, 0, 1 } } } },
        .elevators = { { .cell = { 3, 0, 3 }, .levels = { 1, 3 } } },
    }, "control boarding");
    const GameState before =
        rules::step(elevator, rules::initialState(elevator), MoveDirection::Right);
    CHECK(before.players[0].cell == GridPosition3({ 3, 0, 1 }));
    CHECK(rules::isPressurePlateActive(elevator, before, { 3, 0, 1 }));
    const auto after = rules::activate(elevator, before);
    CHECK(after && after->players[0].cell == GridPosition3({ 3, 0, 3 }));
    if (!after) return;
    GameplaySession::Action ride { .before = before, .after = *after, .durationSeconds = 0.0f };
    ride.presentation = presentation.buildActionPresentation(ride, &elevator);
    CHECK(ride.presentation.controls.size() == 2);
    CHECK(near(ride.presentation.durationSeconds,
        2.0f * config::stepDurationSeconds * config::elevatorSecondsPerLayerPerStep));
    presentation.resetEntities(before);
    presentation.beginAction(ride, before);
    presentation.seekAction(ride, 0.06f);
    CHECK(near(presentation.controlActivation({ 3, 0, 1 }).value_or(-1.0f), 0.5f));
    CHECK(near(presentation.controlActivation(gate).value_or(-1.0f), 0.5f));
    CHECK(presentation.elevators()[0].moving);
    CHECK(presentation.elevators()[0].renderPosition.z > 1.0f);
    CHECK(presentation.elevators()[0].renderPosition.z < 3.0f);
    ride.reversed = true;
    presentation.beginAction(ride, *after);
    presentation.seekAction(ride, ride.presentation.durationSeconds - 0.06f);
    CHECK(near(presentation.controlActivation({ 3, 0, 1 }).value_or(-1.0f), 0.5f));
}

void testCameraPitchTransition()
{
    TEST("cameraPitchTransition");
    GameplayPresentation presentation;
    CHECK(near(
        presentation.cameraPitchDegrees(),
        config::cameraPitchDegrees));

    presentation.updateCameraPitch(
        0.0f,
        config::cameraPitchTransitionSeconds * 0.5f,
        config::cameraPitchTransitionSeconds);
    CHECK(near(
        presentation.cameraPitchDegrees(),
        config::cameraPitchDegrees * 0.5f));
    presentation.updateCameraPitch(
        0.0f,
        config::cameraPitchTransitionSeconds * 0.5f,
        config::cameraPitchTransitionSeconds);
    CHECK(near(presentation.cameraPitchDegrees(), 0.0f));

    presentation.updateCameraPitch(
        config::cameraPitchDegrees,
        config::cameraPitchTransitionSeconds * 0.5f,
        config::cameraPitchTransitionSeconds);
    CHECK(near(
        presentation.cameraPitchDegrees(),
        config::cameraPitchDegrees * 0.5f));
    presentation.updateCameraPitch(
        config::cameraPitchDegrees,
        config::cameraPitchTransitionSeconds * 0.5f,
        config::cameraPitchTransitionSeconds);
    CHECK(near(
        presentation.cameraPitchDegrees(),
        config::cameraPitchDegrees));

    presentation.updateCameraPitch(0.0f, 0.0f, 0.0f);
    CHECK(near(presentation.cameraPitchDegrees(), 0.0f));
}

void testCameraYawTransitionTakesShortestTurn()
{
    TEST("cameraYawTransitionTakesShortestTurn");
    GameplayPresentation presentation;
    CHECK(near(presentation.cameraYawDegrees(), config::cameraYawDegrees));
    presentation.updateCameraYaw(170.0f, 0.0f, 0.0f);
    presentation.updateCameraYaw(-170.0f, 0.5f, 1.0f);
    CHECK(near(std::abs(presentation.cameraYawDegrees()), 180.0f));
    presentation.updateCameraYaw(-170.0f, 0.5f, 1.0f);
    CHECK(near(presentation.cameraYawDegrees(), -170.0f));
    presentation.updateCameraYaw(170.0f, 0.5f, 1.0f);
    CHECK(near(std::abs(presentation.cameraYawDegrees()), 180.0f));
    presentation.updateCameraYaw(170.0f, 0.5f, 1.0f);
    CHECK(near(presentation.cameraYawDegrees(), 170.0f));
    presentation.updateCameraYaw(90.0f, 0.5f, 1.0f);
    CHECK(near(presentation.cameraYawDegrees(), 130.0f));
    presentation.updateCameraYaw(0.0f, 0.5f, 1.0f);
    CHECK(near(presentation.cameraYawDegrees(), 65.0f));
    presentation.updateCameraYaw(0.0f, 0.5f, 1.0f);
    CHECK(near(presentation.cameraYawDegrees(), 0.0f));
}

void testUnitsInsideRockAreMarked()
{
    TEST("units inside rock are marked, and those on it or beside it are not");
    const Puzzle puzzleBoard = Puzzle::loadFromDefinition({
        .layers = { { "..." }, { ".. " }, { "C R" } },
    }, "inside rock");
    GameState state = rules::initialState(puzzleBoard);
    const PresentationSettings settings;
    const auto marked = [&](GridPosition3 rock, GridPosition3 hero) {
        state.movables[0].cell = rock;
        state.players[0].cell = hero;
        GameplayPresentation presentation;
        presentation.resetEntities(state);
        const auto frame = RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(), .puzzle = puzzleBoard, .state = state, .projectedState = state,
            .presentation = presentation, .settings = settings,
        });
        const auto inside = [&](EntityId id) {
            return std::ranges::any_of(frame.tiles, [&](const auto& tile) {
                return tile.renderableId == id && tile.insideTerrain;
            });
        };
        return std::pair { inside(state.movables[0].id), inside(state.players[0].id) };
    };
    CHECK((marked({ 0, 0, 1 }, { 0, 0, 2 }) == std::pair { true, false }));
    CHECK((marked({ 2, 0, 1 }, { 1, 0, 1 }) == std::pair { false, true }));
    CHECK((marked({ 1, 0, 2 }, { 0, 0, 2 }) == std::pair { false, false }));
}

void testAuthoredCameraAnglesReachGameplayAndEditorFrames()
{
    TEST("authoredCameraAnglesReachGameplayAndEditorFrames");
    const CameraAngles angles { 55.0f, -90.0f };
    const Puzzle puzzleBoard = Puzzle::loadFromDefinition({
        .layers = { { "C." } },
        .cameraAngles = angles,
    }, "authored camera");
    GameplaySession session;
    session.reset(puzzleBoard);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    const PresentationSettings settings;
    const RenderFrameBuilder::GameplayInput input {
        .manifest = testManifest(),
        .puzzle = puzzleBoard,
        .state = session.state(),
        .projectedState = session.state(),
        .presentation = presentation,
        .settings = settings,
    };
    const auto frame = RenderFrameBuilder::buildGameplay(input);
    CHECK(frame.cameraPitchDegrees == angles.pitchDegrees);
    CHECK(frame.cameraYawDegrees == angles.yawDegrees);
    auto overheadInput = input;
    overheadInput.cameraPitchDegrees = 0.0f;
    const auto overhead = RenderFrameBuilder::buildGameplay(overheadInput);
    CHECK(overhead.cameraPitchDegrees == 0.0f);
    CHECK(overhead.cameraYawDegrees == angles.yawDegrees);
    overheadInput.cameraYawDegrees = 45.0f;
    CHECK(RenderFrameBuilder::buildGameplay(overheadInput).cameraYawDegrees == 45.0f);

    TemporaryEditorProject project;
    PuzzleEditor editor;
    editor.initialize(project.source, project.runtime, {});
    editor.newDocument(4, 3, false);
    editor.setCameraAngles(angles);
    const RenderFrameBuilder::EditorInput editorInput {
        .manifest = testManifest(),
        .editor = editor,
        .settings = settings,
    };
    const auto edited = RenderFrameBuilder::buildEditor(editorInput);
    CHECK(edited.cameraPitchDegrees == frame.cameraPitchDegrees);
    CHECK(edited.cameraYawDegrees == frame.cameraYawDegrees);
    editor.setCameraAngles(std::nullopt);
    const auto reset = RenderFrameBuilder::buildEditor(editorInput);
    CHECK(reset.cameraPitchDegrees == config::cameraPitchDegrees);
    CHECK(reset.cameraYawDegrees == config::cameraYawDegrees);
}

void testWaterKnowsHowFarTheShoreIs()
{
    TEST("waterKnowsHowFarTheShoreIs");
    // Land in one corner of a board of open water and again near its other
    // end, on a board wider than the squares it is measured in.
    constexpr int columns = 41;
    constexpr int farLand = 34;
    std::string start(columns, '.'), bed(columns, '.'), shore(columns, ' '), sea(columns, ' ');
    start.front() = 'C';
    shore.front() = '#';
    shore[farLand] = '#';
    const Puzzle::Definition definition {
        .layers = { { start, bed, bed, bed }, { shore, sea, sea, sea } },
        .waterLayer = 1,
    };
    const Puzzle puzzleBoard = Puzzle::loadFromDefinition(definition, "offshore");
    GameplaySession session;
    session.reset(puzzleBoard);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    PresentationSettings settings;
    const auto frame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(), .puzzle = puzzleBoard, .state = session.state(),
        .projectedState = session.state(), .presentation = presentation, .settings = settings,
    });
    const float limit = static_cast<float>(config::waterOffshoreLimitTiles);
    const auto fromLand = [](float x, float y) {
        const float down = std::max({ -y, y - 1.0f, 0.0f });
        return std::min(std::hypot(std::max({ -x, x - 1.0f, 0.0f }), down),
            std::hypot(std::max({ farLand - x, x - farLand - 1.0f, 0.0f }), down));
    };
    std::map<std::pair<int, int>, float> corners;
    std::size_t strips = 0;
    for (const auto& water : frame.waterSurfaces) {
        if (water.size.x != 1.0f || water.size.y != 1.0f) {
            ++strips;
            for (const float offshore : water.offshore) CHECK(offshore == limit);
            // No land is nearer than the limit to a strip.
            for (const float landX : { 0.5f, farLand + 0.5f }) {
                CHECK(fromLand(std::clamp(landX, water.position.x, water.position.x + water.size.x),
                          std::clamp(0.5f, water.position.y, water.position.y + water.size.y)) >= limit);
            }
            continue;
        }
        const std::array<std::pair<int, int>, 4> at {{
            { water.cell.x, water.cell.y }, { water.cell.x + 1, water.cell.y },
            { water.cell.x + 1, water.cell.y + 1 }, { water.cell.x, water.cell.y + 1 },
        }};
        for (std::size_t corner = 0; corner < at.size(); ++corner) {
            const auto [x, y] = at[corner];
            const float expected = std::min(limit,
                fromLand(static_cast<float>(x), static_cast<float>(y)));
            CHECK(near(water.offshore[corner], expected));
            // Neighbours agree on the corner they share.
            const auto [known, added] = corners.emplace(at[corner], water.offshore[corner]);
            CHECK(added || known->second == water.offshore[corner]);
        }
    }
    CHECK(strips == 4);
    CHECK(corners.contains({ -5, -5 }) && corners.contains({ columns + 5, 9 }));
}

void testBoardWeatherReachesGameplayAndEditorFrames()
{
    TEST("boardWeatherReachesGameplayAndEditorFrames");
    const auto rain = BoardWeather::standard(WeatherKind::Rain);
    const auto fog = BoardWeather::standard(WeatherKind::Fog);
    const Puzzle puzzleBoard = Puzzle::loadFromDefinition(
        { .layers = { { "C." } }, .weather = rain }, "weather");
    GameplaySession session;
    session.reset(puzzleBoard);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    const PresentationSettings settings;
    RenderFrameBuilder::GameplayInput input {
        .manifest = testManifest(), .puzzle = puzzleBoard, .state = session.state(),
        .projectedState = session.state(), .presentation = presentation, .settings = settings,
    };
    const auto weather = [&] { return RenderFrameBuilder::buildGameplay(input).lighting.weather; };
    CHECK(weather().board == rain && weather().strength == 1.0f && !weather().roaming);
    // In the overworld the screen in view decides.
    input.worldGridBackgroundIslands = true;
    CHECK(!weather().board);
    input.overworldWeather = fog;
    input.overworldWeatherStrength = 0.25f;
    CHECK(weather().board == fog && weather().strength == 0.25f && weather().roaming);

    TemporaryEditorProject project;
    PuzzleEditor editor;
    editor.initialize(project.source, project.runtime, {});
    editor.newDocument(4, 3, false);
    RenderFrameBuilder::EditorInput editorInput {
        .manifest = testManifest(), .editor = editor, .settings = settings,
    };
    const auto edited = [&] { return RenderFrameBuilder::buildEditor(editorInput).lighting.weather.board; };
    CHECK(!edited());
    editor.setWeather(rain);
    CHECK(edited() == rain);
    editorInput.weatherPreview = fog;
    CHECK(edited() == fog && editor.weather() == rain);
}

void testBoardWaterReachesGameplayAndEditorFrames()
{
    TEST("boardWaterReachesGameplayAndEditorFrames");
    const BoardWater bog { { 0.20f, 0.26f, 0.03f }, 0.56f };
    const Puzzle puzzleBoard = Puzzle::loadFromDefinition({
        .layers = { { "C." }, { "  " } },
        .waterLayer = 1,
        .waterLook = bog,
    }, "board water");
    GameplaySession session;
    session.reset(puzzleBoard);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    PresentationSettings settings;
    settings.water.rippleSpeed = 0.25f;
    RenderFrameBuilder::GameplayInput input {
        .manifest = testManifest(), .puzzle = puzzleBoard, .state = session.state(),
        .projectedState = session.state(), .presentation = presentation, .settings = settings,
    };
    const auto played = RenderFrameBuilder::buildGameplay(input);
    CHECK(played.waterRendering.surfaceColor == bog.surfaceColor());
    CHECK(near(played.waterRendering.surfaceColor.w, 0.44f));
    CHECK(played.waterRendering.depthFade == bog.depth);
    // Only its look is the board's; the rest stays the game's.
    CHECK(played.waterRendering.rippleSpeed == 0.25f);

    const BoardWater lagoon { { 0.02f, 0.42f, 0.5f }, 0.6f, 0.9f };
    input.overworldWaterLook = lagoon;
    CHECK(RenderFrameBuilder::buildGameplay(input).waterRendering.depthFade == 0.9f);
    CHECK(RenderFrameBuilder::buildGameplay(input).waterRendering.surfaceColor ==
        lagoon.surfaceColor());

    TemporaryEditorProject project;
    PuzzleEditor editor;
    editor.initialize(project.source, project.runtime, {});
    editor.newDocument(4, 3, false);
    RenderFrameBuilder::EditorInput editorInput {
        .manifest = testManifest(), .editor = editor, .settings = settings,
    };
    const auto color = [&] {
        return RenderFrameBuilder::buildEditor(editorInput).waterRendering.surfaceColor;
    };
    CHECK(color() == settings.water.surfaceColor);
    editor.setWaterLook(bog);
    CHECK(color() == bog.surfaceColor());
    editorInput.waterLookPreview = lagoon;
    CHECK(color() == lagoon.surfaceColor() && editor.waterLook() == bog);
}

void testBoardLightingReachesGameplayAndEditorFrames()
{
    TEST("boardLightingReachesGameplayAndEditorFrames");
    const BoardLighting moonlight {
        .sunAzimuthDegrees = 90.0f, .sunTiltDegrees = 30.0f, .mood = LightingMood::Moonlight,
    };
    const Puzzle puzzleBoard = Puzzle::loadFromDefinition({
        .layers = { { "C." } },
        .lighting = moonlight,
    }, "board lighting");
    GameplaySession session;
    session.reset(puzzleBoard);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    PresentationSettings settings;
    settings.lighting.shadowsEnabled = false;
    RenderFrameBuilder::GameplayInput input {
        .manifest = testManifest(), .puzzle = puzzleBoard, .state = session.state(),
        .projectedState = session.state(), .presentation = presentation, .settings = settings,
    };
    const auto played = RenderFrameBuilder::buildGameplay(input).lighting;
    CHECK(near(played.sun.direction.x, 0.0f));
    CHECK(near(played.sun.direction.y, 0.5f));
    CHECK(near(played.sun.direction.z, std::sqrt(0.75f)));
    CHECK(played.sun.color.z > played.sun.color.x);
    CHECK(played.sun.intensity < config::sunIntensity);
    CHECK(played.skyTint.z > played.skyTint.x);
    CHECK(played.skySunDirection == played.sun.direction);
    CHECK(played.groundFog == 0.0f);
    CHECK(!played.shadows.enabled);

    input.overworldLighting = BoardLighting { .mood = LightingMood::GoldenHour };
    const auto golden = RenderFrameBuilder::buildGameplay(input).lighting;
    CHECK(golden.sun.color.x > golden.sun.color.z);
    CHECK(golden.sun.intensity > played.sun.intensity);
    CHECK(golden.sun.direction != played.sun.direction);

    TemporaryEditorProject project;
    PuzzleEditor editor;
    editor.initialize(project.source, project.runtime, {});
    editor.newDocument(4, 3, false);
    const RenderFrameBuilder::EditorInput editorInput {
        .manifest = testManifest(), .editor = editor, .settings = settings,
    };
    editor.setLighting(moonlight);
    const auto preview = RenderFrameBuilder::buildEditor(editorInput).lighting;
    CHECK(preview.sun.direction == played.sun.direction);
    CHECK(preview.sun.color == played.sun.color);
    CHECK(preview.ambient.color == played.ambient.color);
    CHECK(preview.atmosphere.color == played.atmosphere.color);
    CHECK(preview.skyTint == played.skyTint);
    const NamedLightingMood custom { "Rose haze", {
        .sunColor = { 0.85f, 0.50f, 0.43f }, .sunIntensity = 0.7f,
        .ambientColor = { 0.40f, 0.48f, 0.90f }, .ambientIntensity = 0.38f,
        .atmosphereColor = { 0.70f, 0.53f, 0.76f }, .skyTint = { 1.35f, 0.82f, 0.92f },
        .groundFog = 0.45f, .groundFogColor = { 0.22f, 0.70f, 0.45f },
    } };
    auto customLight = moonlight;
    customLight.customMood = custom;
    auto customInput = editorInput;
    customInput.lightingPreview = customLight;
    const auto live = RenderFrameBuilder::buildEditor(customInput).lighting;
    CHECK(editor.lighting() == moonlight);
    input.overworldLighting = customLight;
    const auto saved = RenderFrameBuilder::buildGameplay(input).lighting;
    for (const auto* frame : { &live, &saved }) {
        CHECK(frame->sun.direction == played.sun.direction);
        CHECK(frame->sun.color == custom.palette.sunColor);
        CHECK(frame->sun.intensity == custom.palette.sunIntensity);
        CHECK(frame->ambient.color == custom.palette.ambientColor);
        CHECK(frame->ambient.intensity == custom.palette.ambientIntensity);
        CHECK(frame->atmosphere.color == custom.palette.atmosphereColor);
        CHECK(frame->skyTint == custom.palette.skyTint);
        CHECK(frame->groundFog == custom.palette.groundFog);
        CHECK(frame->groundFogColor == custom.palette.groundFogColor);
    }
    editor.setLighting(BoardLighting { .mood = LightingMood::Overcast });
    const auto overcast = RenderFrameBuilder::buildEditor(editorInput).lighting;
    CHECK(overcast.ambient.intensity > played.ambient.intensity);
    CHECK(overcast.sun.intensity < golden.sun.intensity);
    editor.setLighting(BoardLighting {});
    const auto daylight = RenderFrameBuilder::buildEditor(editorInput).lighting;
    CHECK(daylight.sun.color == config::sunColor);
    CHECK(daylight.ambient.color == config::ambientLightColor);

    settings.lighting.sunColor = { 0.3f, 0.8f, 0.5f };
    editor.setLighting(std::nullopt);
    const auto inherited = RenderFrameBuilder::buildEditor(editorInput).lighting;
    CHECK(inherited.sun.color == settings.lighting.sunColor);
    CHECK(inherited.sun.direction == settings.sunDirection());
    CHECK(inherited.skyTint == daylight.skyTint);
}

void testUpdatingNamedMoodRelightsLoadedScreens()
{
    TEST("updatingNamedMoodRelightsLoadedScreens");
    TemporaryEditorProject project;
    MoodLibrary library(project.root / "moods.json");
    const LightingPalette embedded = paletteFor(LightingMood::Daylight);
    const BoardLighting eastLighting { .sunAzimuthDegrees = 0.0f, .sunTiltDegrees = 45.0f,
        .customMood = NamedLightingMood { "Winter sky", embedded } };
    const BoardLighting westLighting { .sunAzimuthDegrees = 180.0f, .sunTiltDegrees = 60.0f,
        .customMood = NamedLightingMood { "WINTER SKY", embedded } };
    const auto puzzle = [](const BoardLighting& lighting) {
        return Puzzle::loadFromDefinition({ .layers = { { "C." } }, .lighting = lighting }, "named mood");
    };
    const Puzzle east = puzzle(eastLighting);
    const Puzzle west = puzzle(westLighting);
    GameplaySession session;
    session.reset(east);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    const PresentationSettings settings;
    const auto play = [&](const Puzzle& puzzleBoard) {
        return RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(), .puzzle = puzzleBoard, .state = session.state(),
            .projectedState = session.state(), .presentation = presentation, .settings = settings,
            .moodLibrary = &library,
        }).lighting;
    };
    PuzzleEditor editor;
    editor.initialize(project.source, project.runtime, {});
    editor.newDocument(4, 3, false);
    editor.setLighting(westLighting);
    RenderFrameBuilder::EditorInput edit {
        .manifest = testManifest(), .editor = editor, .settings = settings, .moodLibrary = &library,
    };
    const auto checkScreens = [&](const LightingPalette& expected) {
        const auto eastFrame = play(east);
        const auto westFrame = play(west);
        const auto editorFrame = RenderFrameBuilder::buildEditor(edit).lighting;
        CHECK(eastFrame.sun.direction == settings.renderLighting(eastLighting).sun.direction);
        CHECK(westFrame.sun.direction == settings.renderLighting(westLighting).sun.direction);
        CHECK(eastFrame.sun.direction != westFrame.sun.direction);
        CHECK(editorFrame.sun.direction == westFrame.sun.direction);
        for (const auto* frame : { &eastFrame, &westFrame, &editorFrame }) {
            CHECK(frame->sun.color == expected.sunColor);
            CHECK(frame->sun.intensity == expected.sunIntensity);
            CHECK(frame->ambient.color == expected.ambientColor);
            CHECK(frame->ambient.intensity == expected.ambientIntensity);
            CHECK(frame->atmosphere.color == expected.atmosphereColor);
            CHECK(frame->skyTint == expected.skyTint);
            CHECK(frame->groundFog == expected.groundFog);
            CHECK(frame->groundFogColor == expected.groundFogColor);
        }
    };
    checkScreens(embedded);
    LightingPalette first = paletteFor(LightingMood::GoldenHour);
    first.groundFog = 0.25f;
    CHECK(library.save({ "Winter sky", first }));
    checkScreens(first);
    LightingPalette updated = paletteFor(LightingMood::Moonlight);
    updated.groundFog = 1.0f;
    CHECK(library.save({ "Winter sky", updated }));
    checkScreens(updated);
    updated.groundFogColor = { 0.75f, 0.18f, 0.42f };
    CHECK(library.save({ "Winter sky", updated }));
    checkScreens(updated);

    // A draft using the same name previews its local values until applied.
    edit.lightingPreview = westLighting;
    edit.lightingPreview->customMood->palette = paletteFor(LightingMood::Overcast);
    const auto preview = RenderFrameBuilder::buildEditor(edit).lighting;
    CHECK(preview.skyTint == edit.lightingPreview->customMood->palette.skyTint);
    CHECK(preview.groundFog == 0.0f);
    CHECK(preview.groundFogColor == edit.lightingPreview->customMood->palette.groundFogColor);
    CHECK(play(east).groundFog == updated.groundFog);
    CHECK(play(east).skyTint == updated.skyTint);
    CHECK(play(west).skyTint == updated.skyTint);
    edit.lightingPreview.reset();
    checkScreens(updated);
    CHECK(east.lighting() == eastLighting && west.lighting() == westLighting);
    CHECK(editor.lighting() == westLighting);
}

void testAnimationPreviewBuildsIsolatedStage()
{
    TEST("animationPreviewBuildsIsolatedStage");
    const RenderModel model = testManifest().enemyModel();
    const PresentationSettings settings;
    const RenderFrameData frame = animationPreviewScene::build(
        model, testManifest(), settings);

    CHECK(frame.viewMode == RenderViewMode::Isometric3D);
    CHECK(frame.boardWidth == animationPreviewScene::bedSize);
    CHECK(frame.boardHeight == animationPreviewScene::bedSize);
    // A studio stage: no clouds under the bed, and no mist either, whatever
    // the session's lighting says.
    CHECK(!frame.skyCloudsEnabled);
    CHECK(!frame.lighting.islandMist.enabled);
    CHECK(!frame.lighting.cloudLight.enabled);
    CHECK(frame.boardDepth == 2);
    CHECK(frame.cameraDistanceMultiplier.has_value());
    if (frame.cameraDistanceMultiplier) {
        CHECK(near(
            *frame.cameraDistanceMultiplier,
            animationPreviewScene::cameraDistanceMultiplier));
    }
    CHECK(frame.tiles.size() == 10);
    CHECK(std::ranges::count_if(
        frame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.model.isCube() && tile.showGrid;
        }) == 9);

    const auto actor = std::ranges::find_if(
        frame.tiles,
        [model](const RenderFrameData::Tile& tile) {
            return tile.model == model;
        });
    CHECK(actor != frame.tiles.end());
    if (actor != frame.tiles.end()) {
        const GridPosition3 expectedCell {
            static_cast<int>(animationPreviewScene::bedCenter),
            static_cast<int>(animationPreviewScene::bedCenter),
            1,
        };
        CHECK(actor->cell == expectedCell);
        CHECK(actor->animationInstanceId ==
            animationPreviewScene::animationInstanceId);
        CHECK(actor->animation.isNone());
        CHECK(actor->affectsCameraFit);
    }
}

void testIslandMistFollowsItsSwitchAndItsTunables()
{
    TEST("islandMistFollowsItsSwitchAndItsTunables");
    PresentationSettings settings;
    CHECK(settings.lighting.islandMistEnabled == config::islandMistEnabled);
    const RenderFrameData::Lighting::IslandMist mist =
        settings.renderLighting().islandMist;
    CHECK(mist.enabled == config::islandMistEnabled);
    CHECK(near(mist.color.x, config::islandMistColor.x));
    CHECK(near(mist.color.y, config::islandMistColor.y));
    CHECK(near(mist.color.z, config::islandMistColor.z));
    CHECK(near(mist.density, config::islandMistDensity));
    CHECK(near(mist.scatteringStrength, config::islandMistScatteringStrength));
    CHECK(near(mist.anisotropy, config::islandMistAnisotropy));
    CHECK(near(mist.ambientStrength, config::islandMistAmbientStrength));
    CHECK(near(mist.topHeight, config::islandMistTopHeight));
    CHECK(near(mist.depth, config::islandMistDepth));
    CHECK(near(mist.depthFalloff, config::islandMistDepthFalloff));
    CHECK(near(mist.reach, config::islandMistReach));
    CHECK(near(mist.shadowSoftening, config::islandMistShadowSoftening));
    CHECK(near(mist.noiseScale, config::islandMistNoiseScale));
    CHECK(near(mist.noiseStrength, config::islandMistNoiseStrength));
    CHECK(near(mist.noiseSpeed, config::islandMistNoiseSpeed));
    CHECK(near(mist.colorNoiseScale, config::islandMistColorNoiseScale));
    CHECK(near(mist.colorNoiseStrength, config::islandMistColorNoiseStrength));
    CHECK(near(mist.colorNoiseSpeed, config::islandMistColorNoiseSpeed));
    CHECK(mist.sampleCount == config::islandMistSampleCount);
    // The shipped values describe a medium the renderer will actually march.
    CHECK(mist.density > 0.0f && mist.depth > 0.0f &&
        mist.scatteringStrength > 0.0f && mist.sampleCount > 0);

    settings.lighting.islandMistEnabled = false;
    CHECK(!settings.renderLighting().islandMist.enabled);
    // The mist is independent of the atmosphere's own switch.
    settings.lighting.islandMistEnabled = true;
    settings.lighting.atmosphereEnabled = false;
    CHECK(settings.renderLighting().islandMist.enabled);
    CHECK(!settings.renderLighting().atmosphere.enabled);
    // A frame that builds its own lighting has no mist unless it asks.
    CHECK(!RenderFrameData::Lighting {}.islandMist.enabled);
}

void testCloudLightFollowsItsSwitchAndItsTunables()
{
    TEST("cloudLightFollowsItsSwitchAndItsTunables");
    PresentationSettings settings;
    CHECK(settings.lighting.cloudLightEnabled == config::cloudLightEnabled);
    const RenderFrameData::Lighting::CloudLight clouds =
        settings.renderLighting().cloudLight;
    CHECK(clouds.enabled == config::cloudLightEnabled);
    CHECK(near(clouds.surfaceStrength, config::cloudLightSurfaceStrength));
    CHECK(near(clouds.mediumStrength, config::cloudLightMediumStrength));
    CHECK(near(clouds.mediumGain, config::cloudLightMediumGain));
    CHECK(near(clouds.mediumOpenSky, config::cloudLightMediumOpenSky));
    // The board is a puzzle first: a cloud never takes most of its sun, and
    // never as much as it takes from the air.
    CHECK(clouds.surfaceStrength <= 0.5f);
    CHECK(clouds.surfaceStrength <= clouds.mediumStrength);

    settings.lighting.cloudLightEnabled = false;
    CHECK(!settings.renderLighting().cloudLight.enabled);
    // Independent of the mist it lights.
    settings.lighting.cloudLightEnabled = true;
    settings.lighting.islandMistEnabled = false;
    CHECK(settings.renderLighting().cloudLight.enabled);
    CHECK(!settings.renderLighting().islandMist.enabled);
    // A frame that builds its own lighting has none unless it asks.
    CHECK(!RenderFrameData::Lighting {}.cloudLight.enabled);
}

void testIslandShadowFollowsItsSwitchAndItsTunables()
{
    TEST("islandShadowFollowsItsSwitchAndItsTunables");
    PresentationSettings settings;
    CHECK(settings.lighting.islandShadowEnabled == config::islandShadowEnabled);
    const RenderFrameData::Lighting::IslandShadow shadow =
        settings.renderLighting().islandShadow;
    CHECK(shadow.enabled == config::islandShadowEnabled);
    CHECK(near(shadow.strength, config::islandShadowStrength));
    CHECK(near(shadow.below, config::islandShadowBelow));
    CHECK(near(shadow.drop, config::islandShadowDrop));
    CHECK(near(shadow.softness, config::islandShadowSoftness));
    // The clouds under the nearest bank take a share of the shadow, never
    // more than the bank it lies on.
    CHECK(shadow.below <= 1.0f);
    // The drop is what keeps the shadow in the picture: at the nearest
    // bank's own depth no camera of the game's sees it.
    CHECK(shadow.drop < -skyClouds::banks.back().height);

    settings.lighting.islandShadowEnabled = false;
    CHECK(!settings.renderLighting().islandShadow.enabled);
    // Independent of the board's own shadows and of the cloud light.
    settings.lighting.islandShadowEnabled = true;
    settings.lighting.shadowsEnabled = false;
    settings.lighting.cloudLightEnabled = false;
    CHECK(settings.renderLighting().islandShadow.enabled);
    // A frame that builds its own lighting has none unless it asks.
    CHECK(!RenderFrameData::Lighting {}.islandShadow.enabled);
}

void testWindFollowsItsSwitchAndItsTunables()
{
    TEST("windFollowsItsSwitchAndItsTunables");
    PresentationSettings settings;
    CHECK(settings.lighting.windEnabled == config::windEnabled);
    const RenderFrameData::Lighting::Wind wind = settings.renderLighting().wind;
    CHECK(wind.enabled == config::windEnabled);
    CHECK(near(wind.swayAmplitude, config::windSwayAmplitude));
    CHECK(near(wind.gustLength, config::windGustLength));
    CHECK(near(wind.gustSpeed, config::windGustSpeed));
    CHECK(near(wind.flutter, config::windFlutter));
    // One wind: the grass leans the way the clouds under the island drift,
    // which is against the way their bank's own places slide.
    const skyClouds::Bank& nearest = skyClouds::banks[skyClouds::nearestBank];
    CHECK(near(
        std::atan2(wind.direction.y, wind.direction.x),
        std::atan2(-nearest.wind.y, -nearest.wind.x)));
    CHECK(near(
        wind.direction.x * wind.direction.x + wind.direction.y * wind.direction.y, 1.0f));
    // The board is a puzzle first: a tip never travels far enough to be
    // mistaken for something moving on the tile.
    CHECK(wind.swayAmplitude <= 0.12f);

    settings.lighting.windEnabled = false;
    CHECK(!settings.renderLighting().wind.enabled);
    // Independent of the clouds it shares a heading with.
    settings.lighting.windEnabled = true;
    settings.lighting.cloudLightEnabled = false;
    CHECK(settings.renderLighting().wind.enabled);
    // A frame that builds its own lighting has still air unless it asks.
    CHECK(!RenderFrameData::Lighting {}.wind.enabled);
}

void testGroundSeamsFollowTheirSwitchAndTheirTunables()
{
    TEST("groundSeamsFollowTheirSwitchAndTheirTunables");
    PresentationSettings settings;
    CHECK(settings.grid.seams == config::groundSeamsEnabled);
    const RenderFrameData::GridOverlay overlay = settings.renderGridOverlay();
    const RenderFrameData::GridOverlay::Seams& seams = overlay.seams;
    CHECK(seams.enabled == config::groundSeamsEnabled);
    CHECK(near(seams.width, config::groundSeamWidth));
    CHECK(near(seams.wobble, config::groundSeamWobble));
    CHECK(near(seams.softness, config::groundSeamSoftness));
    CHECK(near(seams.tint.x, config::groundSeamTint.x));
    CHECK(near(seams.tint.y, config::groundSeamTint.y));
    CHECK(near(seams.tint.z, config::groundSeamTint.z));
    CHECK(near(seams.wornEdge, config::groundSeamWornEdge));
    // The lines stay beside them, for the faces that are not painted ground.
    CHECK(near(overlay.width, config::tileGridLineWidth));
    CHECK(near(overlay.color.w, config::tileGridLineColor.w));
    // The board is a puzzle first: a joint never strays or widens far enough
    // to put the edge of a cell in doubt, and it only ever darkens.
    CHECK(seams.wobble <= 0.15f);
    CHECK(seams.width <= 0.06f);
    CHECK(seams.tint.x <= 1.0f && seams.tint.y <= 1.0f && seams.tint.z <= 1.0f);

    settings.grid.seams = false;
    CHECK(!settings.renderGridOverlay().seams.enabled);
    CHECK(near(settings.renderGridOverlay().width, config::tileGridLineWidth));
    // A frame that sets its own grid has plain lines unless it asks.
    CHECK(!RenderFrameData::GridOverlay {}.seams.enabled);
}

void testSettingsNormalizeAndConvert()
{
    TEST("settingsNormalizeAndConvert");
    PresentationSettings settings;
    settings.lighting.sunAzimuthDegrees = 999.0f;
    settings.lighting.sunTiltDegrees = -999.0f;
    settings.lighting.sunIntensity = -2.0f;
    settings.lighting.ambientIntensity = 9.0f;
    settings.lighting.specularStrength = 2.0f;
    settings.lighting.modelShadowReceive = -1.0f;
    settings.lighting.ambientOcclusionStrength = 4.0f;
    settings.lighting.atmosphereColor = { -1.0f, 0.5f, 2.0f };
    settings.lighting.atmosphereDensity = 9.0f;
    settings.lighting.atmosphereHeightFalloff = 9.0f;
    settings.lighting.atmosphereBaseHeight = 99.0f;
    settings.lighting.atmosphereMaxDistance = 999.0f;
    settings.lighting.atmosphereScatteringStrength = 9.0f;
    settings.lighting.atmosphereAnisotropy = -9.0f;
    settings.lighting.shadowOpacity = 2.0f;
    settings.lighting.shadowBias = -1.0f;
    settings.grid.color.w = 4.0f;
    settings.grid.lineWidth = -2.0f;
    settings.geometry.surfaceEntityHeight = 8.0f;
    settings.geometry.surfaceEntityWidthDepth = 0.0f;
    settings.water.surfaceColor = { -1.0f, 2.0f, 0.5f, 2.0f };
    settings.water.primaryRippleOpacity = 2.0f;
    settings.water.secondaryRippleOpacity = -1.0f;
    settings.water.rippleSpatialFrequency = 99.0f;
    settings.water.rippleSpeed = -1.0f;
    settings.water.refractionStrength = 1.0f;
    settings.water.reflectionStrength = 2.0f;
    settings.water.reflectionMaxDistance = -1.0f;
    settings.water.rippleCrestHalfWidth = 0.4f;
    settings.water.rippleHaloWidth = 0.1f;
    settings.water.underwaterCausticStrength = 2.0f;
    settings.outputTransform.exposureEv = 99.0f;
    settings.setTileScale(TileType::Wall, 99.0f);
    settings.normalize();

    CHECK(near(settings.lighting.sunAzimuthDegrees, 180.0f));
    CHECK(near(settings.lighting.sunTiltDegrees, -90.0f));
    CHECK(near(settings.lighting.sunIntensity, 0.0f));
    CHECK(near(settings.lighting.ambientIntensity, 2.0f));
    CHECK(near(settings.lighting.specularStrength, 1.0f));
    CHECK(near(settings.lighting.modelShadowReceive, 0.0f));
    CHECK(near(settings.lighting.ambientOcclusionStrength, 1.0f));
    CHECK(near(settings.lighting.atmosphereColor.x, 0.0f));
    CHECK(near(settings.lighting.atmosphereColor.z, 2.0f));
    CHECK(near(settings.lighting.atmosphereDensity,
        config::maximumAtmosphereDensity));
    CHECK(near(settings.lighting.atmosphereHeightFalloff,
        config::maximumAtmosphereHeightFalloff));
    CHECK(near(settings.lighting.atmosphereBaseHeight,
        config::maximumAtmosphereBaseHeight));
    CHECK(near(settings.lighting.atmosphereMaxDistance,
        config::maximumAtmosphereMaxDistance));
    CHECK(near(settings.lighting.atmosphereScatteringStrength,
        config::maximumAtmosphereScatteringStrength));
    CHECK(near(settings.lighting.atmosphereAnisotropy,
        config::minimumAtmosphereAnisotropy));
    CHECK(near(settings.lighting.shadowOpacity, 0.85f));
    CHECK(near(settings.lighting.shadowBias, 0.0f));
    CHECK(near(settings.grid.color.w, 1.0f));
    CHECK(near(settings.grid.lineWidth, 0.0f));
    CHECK(near(settings.geometry.surfaceEntityHeight, 0.5f));
    CHECK(near(settings.geometry.surfaceEntityWidthDepth, 0.1f));
    CHECK(near(settings.water.surfaceColor.x, 0.0f));
    CHECK(near(settings.water.surfaceColor.y, 1.0f));
    CHECK(near(settings.water.surfaceColor.w, 0.95f));
    CHECK(near(settings.water.primaryRippleOpacity, 1.0f));
    CHECK(near(settings.water.secondaryRippleOpacity, 0.0f));
    CHECK(near(
        settings.water.rippleSpatialFrequency,
        config::maximumWaterRippleSpatialFrequency));
    CHECK(near(
        settings.water.rippleSpeed,
        config::minimumWaterRippleSpeed));
    CHECK(near(
        settings.water.refractionStrength,
        config::maximumWaterRefractionStrength));
    CHECK(near(
        settings.water.reflectionStrength,
        config::maximumWaterReflectionStrength));
    CHECK(near(
        settings.water.reflectionMaxDistance,
        config::minimumWaterReflectionMaxDistance));
    CHECK(near(
        settings.water.rippleHaloWidth,
        settings.water.rippleCrestHalfWidth));
    CHECK(near(settings.water.underwaterCausticStrength, 1.0f));
    CHECK(near(settings.outputTransform.exposureEv, maximumExposureEv));
    CHECK(near(settings.tileScale(TileType::Wall), config::maxTileScale));

    settings.lighting.sunAzimuthDegrees = 0.0f;
    settings.lighting.sunTiltDegrees = 90.0f;
    settings.lighting.ambientOcclusionDebug =
        sokoban::RenderFrameData::Lighting::AmbientOcclusion::Debug::
            AmbientMask;
    const Vec3 direction = settings.sunDirection();
    CHECK(near(direction.x, 1.0f));
    CHECK(near(direction.y, 0.0f));
    CHECK(near(direction.z, 0.0f));

    const RenderFrameData::Lighting lighting = settings.renderLighting();
    CHECK(lighting.ambientOcclusion.debug ==
        sokoban::RenderFrameData::Lighting::AmbientOcclusion::Debug::
            AmbientMask);
    CHECK(lighting.atmosphere.enabled == settings.lighting.atmosphereEnabled);
    CHECK(near(lighting.atmosphere.density,
        config::maximumAtmosphereDensity));
    CHECK(near(lighting.shadows.opacity, 0.85f));
    CHECK(near(settings.renderGridOverlay().width, 0.0f));
    CHECK(settings.renderOutputTransform().curve ==
        TonemapCurve::PbrNeutral);
    // The game asks for the bloom's wide skirt; a frame that builds its own
    // output transform does not get it unasked.
    CHECK(settings.renderOutputTransform().bloomWideEnabled);
    CHECK(!RenderFrameData::OutputTransform {}.bloomWideEnabled);
    CHECK(near(exposureMultiplier(0.0f), 1.0f));
    CHECK(near(exposureMultiplier(1.0f), 2.0f));
    CHECK(near(exposureMultiplier(-1.0f), 0.5f));
}

void testStylizationNormalizationAndFrameSnapshot()
{
    TEST("stylizationNormalizationAndFrameSnapshot");
    PresentationSettings settings;
    settings.lighting.stylization = {
        .diffuseSoftness = -0.5f,
        .normalDetail = 1.5f,
        .roughnessFloor = -0.5f,
    };
    settings.normalize();
    CHECK(near(settings.lighting.stylization.diffuseSoftness, 0.0f));
    CHECK(near(settings.lighting.stylization.normalDetail, 1.0f));
    CHECK(near(settings.lighting.stylization.roughnessFloor, 0.0f));

    settings.lighting.stylization = {
        .diffuseSoftness = 1.5f,
        .normalDetail = -0.5f,
        .roughnessFloor = 1.5f,
    };
    settings.normalize();
    CHECK(near(settings.lighting.stylization.diffuseSoftness, 1.0f));
    CHECK(near(settings.lighting.stylization.normalDetail, 0.0f));
    CHECK(near(settings.lighting.stylization.roughnessFloor, 1.0f));

    settings.lighting.stylization = {
        .diffuseSoftness = std::numeric_limits<float>::quiet_NaN(),
        .normalDetail = std::numeric_limits<float>::infinity(),
        .roughnessFloor = -std::numeric_limits<float>::infinity(),
    };
    settings.normalize();
    const RenderFrameData::Lighting::Stylization neutral;
    CHECK(near(settings.lighting.stylization.diffuseSoftness,
        neutral.diffuseSoftness));
    CHECK(near(settings.lighting.stylization.normalDetail,
        neutral.normalDetail));
    CHECK(near(settings.lighting.stylization.roughnessFloor,
        neutral.roughnessFloor));

    settings.lighting.stylization = {
        .diffuseSoftness = 0.2f,
        .normalDetail = 0.8f,
        .roughnessFloor = 0.4f,
    };
    settings.normalize();
    const RenderFrameData::Lighting frameLighting = settings.renderLighting();
    settings.lighting.stylization = {};
    CHECK(near(frameLighting.stylization.diffuseSoftness, 0.2f));
    CHECK(near(frameLighting.stylization.normalDetail, 0.8f));
    CHECK(near(frameLighting.stylization.roughnessFloor, 0.4f));
}

void testPresentationResetClocksAndFallenTargets()
{
    TEST("presentationResetClocksAndFallenTargets");
    GameState state = stateWithPlayer({ 1, 2, 3 });
    state.players[0].dead = true;
    state.players[0].drowned = true;
    state.movables.push_back({
        .type = TileType::Rock,
        .cell = { 4, 5, 2 },
        .fallen = true,
    });

    GameplayPresentation presentation;
    presentation.resetEntities(state);
    CHECK(near(presentation.players()[0].motion.renderPosition.x, 1.0f));
    CHECK(near(presentation.players()[0].motion.renderPosition.y, 2.0f));
    CHECK(near(
        presentation.players()[0].motion.renderPosition.z,
        3.0f - config::drownedPlayerDepthBelowGround));
    CHECK(presentation.players()[0].animationUse ==
        AnimationUse::PlayerDeadIdle);
    CHECK(presentation.movables().size() == 1);
    CHECK(near(
        presentation.movables()[0].renderPosition.z,
        2.0f - config::sunkenMovableDepthBelowGround));

    presentation.advanceClocks(0.5f, false);
    CHECK(near(presentation.worldAnimationTimeSeconds(), 0.5f));
    CHECK(near(presentation.animationTransitionTimeSeconds(), 0.5f));
    CHECK(near(presentation.players()[0].clipTimeSeconds, 0.5f));
    presentation.advanceClocks(0.25f, true);
    CHECK(near(presentation.worldAnimationTimeSeconds(), 0.25f));
    CHECK(near(presentation.animationTransitionTimeSeconds(), 0.75f));
    CHECK(near(presentation.players()[0].clipTimeSeconds, 0.75f));
    CHECK(near(presentation.conveyorBeltScrollOffset(0.25f), 0.0f));
    CHECK(near(presentation.conveyorBeltScrollOffset(0.0f), 0.0f));
}

void testPresentationClocksKeepTheirRateInALongSession()
{
    TEST("presentationClocksKeepTheirRateInALongSession");
    const float period =
        static_cast<float>(GameplayPresentation::clockWrapSeconds);
    // Seconds from `earlier` to `later` on a clock that wraps at `period`.
    const auto elapsed = [&](float earlier, float later) {
        const float difference = later - earlier;
        return difference < 0.0f ? difference + period : difference;
    };

    GameplayPresentation presentation;
    // Forty hours in. As a float this clock would resolve 15.6 ms here, more
    // than twice a 144 Hz frame, so every frame added below would round away
    // and the clocks would stand still.
    for (int hour = 0; hour < 40; ++hour) {
        presentation.advanceClocks(3600.0f, false);
    }
    CHECK(presentation.worldAnimationTimeSeconds() >= 0.0f);
    CHECK(presentation.worldAnimationTimeSeconds() < period);
    CHECK(presentation.animationTransitionTimeSeconds() < period);

    const float frame = 1.0f / 144.0f;
    const float stepDuration = 0.2f;
    const float worldBefore = presentation.worldAnimationTimeSeconds();
    const float transitionBefore = presentation.animationTransitionTimeSeconds();
    const float beltBefore = presentation.conveyorBeltScrollOffset(stepDuration);
    presentation.advanceClocks(frame, false);
    // One frame moves the belt by exactly its share of a step.
    float beltStep =
        presentation.conveyorBeltScrollOffset(stepDuration) - beltBefore;
    if (beltStep < 0.0f) {
        beltStep += 1.0f;
    }
    CHECK(std::abs(beltStep - frame / stepDuration) < 0.0001f);
    for (int index = 1; index < 1440; ++index) {
        presentation.advanceClocks(frame, false);
    }
    // Ten seconds of frames advance both clocks by ten seconds, to within the
    // 4 ms the wrapped float resolves.
    CHECK(std::abs(elapsed(worldBefore,
                       presentation.worldAnimationTimeSeconds()) -
              10.0f) < 0.01f);
    CHECK(std::abs(elapsed(transitionBefore,
                       presentation.animationTransitionTimeSeconds()) -
              10.0f) < 0.01f);

    // Undo runs the world clock backward, through zero if need be. The wrap
    // keeps the sign, so the float is continuous there.
    GameplayPresentation rewound;
    rewound.advanceClocks(0.5f, false);
    rewound.advanceClocks(0.75f, true);
    CHECK(near(rewound.worldAnimationTimeSeconds(), -0.25f));
    CHECK(near(rewound.animationTransitionTimeSeconds(), 1.25f));
}

void testPresentationInterpolatesActionsAndClips()
{
    TEST("presentationInterpolatesActionsAndClips");
    GameplayPresentation presentation;
    GameState before = stateWithPlayer({ 0, 0, 0 });
    before.movables.push_back({
        .type = TileType::Rock,
        .cell = { 1, 0, 0 },
    });
    presentation.resetEntities(before);

    GameState after = before;
    after.players[0].cell = { 1, 1, 1 };
    after.movables[0].cell = { 2, 0, 0 };
    GameplaySession::Action action {
        .before = before,
        .after = after,
        .durationSeconds = 3.0f,
        .playerPushing = true,
        .facingDirection = MoveDirection::Left,
    };
    action.presentation = presentation.buildActionPresentation(action);
    presentation.beginAction(action, action.before);
    presentation.seekAction(action, 0.0f);

    CHECK(presentation.players()[0].motion.moving);
    CHECK(presentation.players()[0].animationUse == AnimationUse::PlayerPush);
    CHECK(near(presentation.players()[0].clipPlaybackRate, 1.0f));
    CHECK(presentation.players()[0].facingQuarterTurns == 1);
    CHECK(presentation.movables()[0].moving);

    presentation.seekAction(action, 0.5f);
    CHECK(near(presentation.players()[0].motion.renderPosition.x, 0.0f));
    CHECK(near(presentation.players()[0].motion.renderPosition.y, 0.0f));
    CHECK(near(presentation.players()[0].motion.renderPosition.z, 0.5f));
    CHECK(near(presentation.movables()[0].renderPosition.x, 1.0f + 1.0f / 6.0f));

    presentation.seekAction(action, 1.5f);
    CHECK(near(presentation.players()[0].motion.renderPosition.z, 1.0f));
    CHECK(near(presentation.players()[0].motion.renderPosition.x, 0.5f));
    CHECK(near(presentation.players()[0].motion.renderPosition.y, 0.0f));

    presentation.seekAction(action, 3.0f);
    CHECK(!presentation.players()[0].motion.moving);
    CHECK(near(presentation.players()[0].motion.renderPosition.x, 1.0f));
    CHECK(near(presentation.players()[0].motion.renderPosition.y, 1.0f));
    CHECK(near(presentation.players()[0].motion.renderPosition.z, 1.0f));

    presentation.finishAction(after);
    CHECK(near(presentation.players()[0].clipPlaybackRate, 1.0f));

    GameplaySession::Action pullAction = action;
    pullAction.playerPushing = false;
    pullAction.playerPulling = true;
    pullAction.presentation =
        presentation.buildActionPresentation(pullAction);
    presentation.resetEntities(before);
    presentation.beginAction(pullAction, pullAction.before);
    presentation.seekAction(pullAction, 0.0f);
    CHECK(presentation.players()[0].animationUse == AnimationUse::PlayerPull);
}

void testLoopedAnimationPhasesContinueAcrossActionsAndLegs()
{
    TEST("loopedAnimationPhasesContinueAcrossActionsAndLegs");

    const auto moved = [](GameState state, int x) {
        state.players[0].cell.x = x;
        return state;
    };
    const auto onlySegment = [](const ActionPresentationTimeline& timeline)
        -> const ActionAnimationSegment& {
        return timeline.animations.front().segments.front();
    };

    GameplayPresentation presentation;
    const GameState start = stateWithPlayer({ 0, 0, 0 });
    const GameState first = moved(start, 1);
    const GameState second = moved(first, 2);
    presentation.resetEntities(start);

    GameplaySession::Action firstMove {
        .before = start,
        .after = first,
        .durationSeconds = 0.25f,
    };
    firstMove.presentation =
        presentation.buildActionPresentation(firstMove);
    CHECK(near(onlySegment(firstMove.presentation).clipStartSeconds, 0.0f));
    presentation.beginAction(firstMove, firstMove.before);
    presentation.seekAction(firstMove, firstMove.durationSeconds);
    presentation.finishAction(first);
    CHECK(near(
        presentation.players()[0].clipTimeFor(AnimationUse::PlayerMove),
        0.25f));

    GameplaySession::Action secondMove {
        .before = first,
        .after = second,
        .durationSeconds = 0.25f,
    };
    secondMove.presentation =
        presentation.buildActionPresentation(secondMove);
    CHECK(near(
        onlySegment(secondMove.presentation).clipStartSeconds,
        0.25f));
    presentation.beginAction(secondMove, secondMove.before);
    presentation.seekAction(secondMove, secondMove.durationSeconds);
    presentation.finishAction(second);
    CHECK(near(
        presentation.players()[0].clipTimeFor(AnimationUse::PlayerMove),
        0.5f));

    const GameplaySession::Action undoSecondMove {
        .before = second,
        .after = first,
        .durationSeconds = 0.25f,
        .reversed = true,
        .presentation = secondMove.presentation,
    };
    presentation.beginAction(undoSecondMove, undoSecondMove.before);
    presentation.seekAction(undoSecondMove, undoSecondMove.durationSeconds);
    presentation.finishAction(first);
    CHECK(near(
        presentation.players()[0].clipTimeFor(AnimationUse::PlayerMove),
        0.25f));

    // Other looping action clips get independent persistent phases through
    // the same mechanism; adding another AnimationUse automatically gives it
    // another clock.
    GameplaySession::Action firstPush {
        .before = second,
        .after = moved(second, 3),
        .durationSeconds = 0.25f,
        .playerPushing = true,
    };
    firstPush.presentation = presentation.buildActionPresentation(firstPush);
    CHECK(near(onlySegment(firstPush.presentation).clipStartSeconds, 0.0f));
    presentation.beginAction(firstPush, firstPush.before);
    presentation.seekAction(firstPush, firstPush.durationSeconds);
    presentation.finishAction(firstPush.after);

    GameplaySession::Action secondPush {
        .before = firstPush.after,
        .after = moved(firstPush.after, 4),
        .durationSeconds = 0.25f,
        .playerPushing = true,
    };
    secondPush.presentation = presentation.buildActionPresentation(secondPush);
    CHECK(near(
        onlySegment(secondPush.presentation).clipStartSeconds,
        0.25f));

    GameplaySession::Action firstPull {
        .before = firstPush.after,
        .after = moved(firstPush.after, 4),
        .durationSeconds = 0.25f,
        .playerPulling = true,
    };
    firstPull.presentation = presentation.buildActionPresentation(firstPull);
    CHECK(near(onlySegment(firstPull.presentation).clipStartSeconds, 0.0f));
    presentation.beginAction(firstPull, firstPull.before);
    presentation.seekAction(firstPull, firstPull.durationSeconds);
    presentation.finishAction(firstPull.after);

    GameplaySession::Action secondPull {
        .before = firstPull.after,
        .after = moved(firstPull.after, 5),
        .durationSeconds = 0.25f,
        .playerPulling = true,
    };
    secondPull.presentation = presentation.buildActionPresentation(secondPull);
    CHECK(near(
        onlySegment(secondPull.presentation).clipStartSeconds,
        0.25f));

    // Multi-leg actions are built all at once, before a visual can commit its
    // intermediate phase. Concatenation must therefore stitch adjacent loops.
    presentation.resetEntities(start);
    GameplaySession::Action slide {
        .before = start,
        .after = moved(start, 3),
        .durationSeconds = 0.75f,
    };
    const std::vector<GameState> legs {
        moved(start, 1), moved(start, 2), moved(start, 3)
    };
    slide.presentation = presentation.buildActionPresentation(slide, legs);
    CHECK(slide.presentation.animations.size() == 1);
    if (slide.presentation.animations.size() == 1) {
        const auto& segments = slide.presentation.animations[0].segments;
        CHECK(segments.size() == 3);
        if (segments.size() == 3) {
            CHECK(near(segments[0].clipStartSeconds, 0.0f));
            CHECK(near(segments[1].clipStartSeconds, 0.25f));
            CHECK(near(segments[2].clipStartSeconds, 0.5f));
        }
    }
}

void testGameplayFrameUsesSettingsAndPresentation()
{
    TEST("gameplayFrameUsesSettingsAndPresentation");
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({
        { "..." },
        { "C>R" },
    }, "presentation frame");

    GameState state;
    state.players.push_back({ .cell = puzzleBoard.playerStart() });
    for (const Puzzle::MovableTile& movable : puzzleBoard.movableTiles()) {
        state.movables.push_back({
            .type = movable.type,
            .cell = movable.position,
        });
    }
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    presentation.advanceClocks(0.375f, false);

    PresentationSettings settings;
    settings.lighting.sunColor = { 0.1f, 0.2f, 0.3f };
    settings.grid.lineWidth = 4.0f;
    settings.outputTransform.exposureEv = -1.25f;
    settings.setTileScale(TileType::Player, 2.0f);
    GameplaySession::Action action;
    const RenderFrameData frame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(),
        .puzzle = puzzleBoard,
        .state = state,
        .moving = false,
        .projectedState = action.after,
        .presentation = presentation,
        .settings = settings,
        .conveyorBeltScrollOffset = 0.75f,
    });
    CHECK(near(frame.outputTransform.exposureEv, -1.25f));
    CHECK(frame.outputTransform.curve == TonemapCurve::PbrNeutral);
    CHECK(near(frame.animationTransitionTimeSeconds, 0.375f));

    CHECK(frame.viewMode == RenderViewMode::Isometric3D);
    const RenderFrameData overheadFrame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(),
        .puzzle = puzzleBoard,
        .state = state,
        .moving = false,
        .projectedState = action.after,
        .presentation = presentation,
        .settings = settings,
        .cameraPitchDegrees = 0.0f,
    });
    CHECK(overheadFrame.viewMode == RenderViewMode::Isometric3D);
    CHECK(overheadFrame.cameraPitchDegrees == 0.0f);
    CHECK(frame.boardWidth == 3);
    CHECK(frame.boardHeight == 1);
    CHECK(frame.boardDepth == 2);
    CHECK(near(frame.playerPosition.x,
        presentation.players().front().motion.renderPosition.x));
    CHECK(near(frame.playerPosition.y,
        presentation.players().front().motion.renderPosition.y));
    CHECK(near(frame.lighting.sun.color.x, 0.1f));
    CHECK(near(frame.gridOverlay.width, 4.0f));

    const RenderFrameData::Tile* player = nullptr;
    const RenderFrameData::Tile* conveyor = nullptr;
    const RenderFrameData::Tile* rock = nullptr;
    for (const RenderFrameData::Tile& tile : frame.tiles) {
        if (tile.model == testManifest().playerModel()) {
            player = &tile;
        } else if (tile.model == testManifest().modelIdByName("Conveyor")) {
            conveyor = &tile;
        } else if (tile.model == testManifest().modelIdByName("Stone")) {
            rock = &tile;
        }
    }
    CHECK(player != nullptr);
    CHECK(conveyor != nullptr);
    CHECK(rock != nullptr);
    CHECK(player->isPrimaryPlayer);
    CHECK(std::ranges::count_if(
        frame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.isPrimaryPlayer;
        }) == 1);
    CHECK(near(player->size.x, 2.0f));
    CHECK(near(player->position.x, -0.5f));
    CHECK(player->animation == testManifest().playerIdleAnimation());
    CHECK(near(conveyor->beltScrollOffset, 0.75f));
}

void testGameplayFrameUsesThePuzzlesCharacterModel()
{
    TEST("gameplayFrameUsesThePuzzlesCharacterModel");
    const Puzzle puzzleBoard = Puzzle::loadFromDefinition({
        .layers = {
            { "." },
            { "C" },
        },
        .character = CharacterType::Knight,
    }, "knight presentation frame");
    const GameState state = rules::initialState(puzzleBoard);
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    PresentationSettings settings;
    GameplaySession::Action action;

    const RenderFrameData frame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(),
        .puzzle = puzzleBoard,
        .state = state,
        .projectedState = action.after,
        .presentation = presentation,
        .settings = settings,
    });
    const auto player = std::ranges::find_if(
        frame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.isPrimaryPlayer;
        });
    CHECK(player != frame.tiles.end());
    if (player != frame.tiles.end()) {
        CHECK(player->model == testManifest().modelIdByName("Knight"));
        CHECK(player->animation == testManifest().playerIdleAnimation());
    }
}

void testClericFrameShowsActiveImmunityOnClericAndAllies()
{
    TEST("Cleric frame shows animated gold immunity on cardinal allies only");
    const Puzzle puzzleBoard = Puzzle::loadFromDefinition({
        .layers = { { ".....", ".....", "....." },
            { "  N  ", " QC  ", "   Q " } },
        .character = CharacterType::Cleric,
    }, "Cleric presentation");
    auto state = rules::initialState(puzzleBoard);
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    const auto build = [&] {
        return RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(), .puzzle = puzzleBoard, .state = state,
            .projectedState = state, .presentation = presentation, .settings = {},
        });
    };
    const auto frame = build();
    CHECK(frame.particles.size() == 196);
    const auto cleric = std::ranges::find_if(frame.tiles, [&](const auto& tile) {
        return tile.model == testManifest().modelIdByName("Cleric");
    });
    CHECK(cleric != frame.tiles.end());
    CHECK(std::ranges::all_of(frame.particles, [](const auto& particle) {
        return particle.color.x == 1.0f && particle.color.y > particle.color.z &&
            particle.emissiveStrength > 1.0f && !particle.drawOnTop;
    }));
    presentation.advanceClocks(0.4f, false);
    const auto animated = build();
    CHECK(animated.particles.size() == frame.particles.size());
    CHECK(animated.particles[80].position != frame.particles[80].position);
    state.enemies[0].dead = true;
    presentation.resetEntities(state);
    CHECK(build().particles.empty());

    const Puzzle combat = Puzzle::loadFromDefinition({
        .layers = { { "...." }, { "C N " } }, .character = CharacterType::Cleric,
    }, "protected attack animation");
    const auto before = rules::initialState(combat);
    const auto after = rules::step(combat, before, MoveDirection::Right);
    const auto animations = testAnimationCatalog();
    presentation.setAnimationCatalog(&animations);
    presentation.resetEntities(before);
    GameplaySession::Action action { .before = before, .after = after, .durationSeconds = 0.25f };
    action.presentation = presentation.buildActionPresentation(action, &combat);
    presentation.beginAction(action, before);
    presentation.seekAction(action, 0.1f);
    CHECK(presentation.enemies()[0].animationUse == AnimationUse::EnemyAttack);
    CHECK(!after.players[0].dead);
}

void testAttackedAllyActivatesClericAura()
{
    TEST("an attacked ally activates the immunity effect on its Cleric too");
    const auto puzzleBoard = Puzzle::loadFromDefinition({
        .layers = { { ".....", ".....", ".....", ".....", "....." },
            { "     ", "  C  ", "e    ", "  K  ", "     " } },
        .character = CharacterType::Cleric,
    }, "Knight protected by idle Cleric");
    const auto before = rules::initialState(puzzleBoard);
    const auto after = rules::scopedStep(puzzleBoard, before, MoveDirection::Up,
        {}, { .actors = { before.players[1].id } });
    CHECK(!after.players[1].dead);
    GameplayPresentation presentation;
    presentation.resetEntities(after);
    const auto frame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(), .puzzle = puzzleBoard, .state = after,
        .projectedState = after, .presentation = presentation, .settings = {},
    });
    CHECK(frame.particles.size() == 196);
    CHECK(rules::clericGravityProtection(puzzleBoard, after)[0]);
    CHECK(rules::clericGravityProtection(puzzleBoard, after)[1]);
    CHECK(std::ranges::any_of(frame.particles, [](const auto& particle) {
        return particle.position.y > 1.0f && particle.position.y < 2.0f;
    }));
    CHECK(std::ranges::any_of(frame.particles, [](const auto& particle) {
        return particle.position.y > 2.0f && particle.position.y < 3.0f;
    }));

    const auto gap = Puzzle::loadFromDefinition({
        .layers = { { "....   ..." }, { "e KC      " } },
        .character = CharacterType::Cleric,
    }, "shared Cleric push presentation");
    GameplaySession session;
    session.reset(gap);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(gap, {}));
    auto action = session.activeAction();
    CHECK(action.playerPushing);
    const auto animations = testAnimationCatalog();
    presentation.setAnimationCatalog(&animations);
    presentation.resetEntities(action.before);
    action.presentation = presentation.buildActionPresentation(action, &gap);
    presentation.beginAction(action, action.before);
    presentation.seekAction(action, 0.05f);
    CHECK(presentation.players()[0].animationUse == AnimationUse::PlayerPush);
    CHECK(presentation.players()[1].animationUse == AnimationUse::PlayerMove);
    CHECK(near(presentation.players()[1].motion.renderPosition.z, 1.0f));
}

void testShovedHeroWalksWhileItsPusherPushes()
{
    TEST("a hero shoved by another hero walks while the pusher plays the push");
    // The Knight has push power of its own, but this push is the Paladin's.
    for (const int distance : { 1, 2 }) {
        std::vector<std::vector<std::string>> layers {
            { ".....", "....." }, { "     ", "Q    " },
        };
        layers[1][1][distance] = tileTypeToChar(TileType::Knight);
        if (distance == 2) {
            layers[1][0][0] = tileTypeToChar(TileType::BeamEmitterOrangeSouth);
        }
        const auto puzzleBoard = loadWithBeamPower(
            { .layers = layers }, "shoved Knight presentation");
        GameplaySession session;
        session.reset(puzzleBoard);
        session.queueMove(MoveDirection::Right);
        CHECK(session.tryStartNextAction(puzzleBoard, {}));
        auto action = session.activeAction();
        CHECK(action.playerPushing);
        CHECK((action.after.players[1].cell == GridPosition3 { distance + 1, 1, 1 }));
        const auto animations = testAnimationCatalog();
        GameplayPresentation presentation;
        presentation.setAnimationCatalog(&animations);
        presentation.resetEntities(action.before);
        action.presentation = presentation.buildActionPresentation(action, &puzzleBoard);
        presentation.beginAction(action, action.before);
        presentation.seekAction(action, 0.05f);
        CHECK(presentation.players()[0].animationUse ==
            (distance == 2 ? AnimationUse::PlayerIdle : AnimationUse::PlayerPush));
        CHECK(presentation.players()[1].animationUse == AnimationUse::PlayerMove);
    }
}

void testBluePoweredHeroPlaysThePushAnimation()
{
    TEST("bluePoweredHeroPlaysThePushAnimation");
    std::vector<std::vector<std::string>> layers {
        { ".....", "....." }, { "     ", " CR  " },
    };
    layers[1][0][1] = tileTypeToChar(TileType::BeamEmitterBlueSouth);
    const auto puzzleBoard = loadWithBeamPower(
        { .layers = layers, .character = CharacterType::Cleric },
        "blue powered Cleric presentation");
    GameplaySession session;
    session.reset(puzzleBoard);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzleBoard, {}));
    auto action = session.activeAction();
    CHECK(action.playerPushing);
    CHECK((action.after.players[0].cell == GridPosition3 { 2, 1, 1 }));
    const auto animations = testAnimationCatalog();
    GameplayPresentation presentation;
    presentation.setAnimationCatalog(&animations);
    presentation.resetEntities(action.before);
    action.presentation = presentation.buildActionPresentation(action, &puzzleBoard);
    presentation.beginAction(action, action.before);
    presentation.seekAction(action, 0.05f);
    CHECK(presentation.players()[0].animationUse == AnimationUse::PlayerPush);
}

void testBardFrameBuildsAnimatedMusicalAura()
{
    TEST("bardFrameBuildsAnimatedMusicalAura");
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({
        { "...", "...", "..." },
        { "   ", " B ", "   " },
    }, "bard presentation frame");
    const GameState state = rules::initialState(puzzleBoard);
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    presentation.advanceClocks(0.75f, false);

    const RenderFrameData frame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(),
        .puzzle = puzzleBoard,
        .state = state,
        .projectedState = state,
        .presentation = presentation,
        .settings = {},
    });
    const auto bard = std::ranges::find_if(
        frame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.isPrimaryPlayer;
        });
    CHECK(bard != frame.tiles.end());
    if (bard != frame.tiles.end()) {
        CHECK(bard->model == testManifest().modelIdByName("Bard"));
    }

    // One 5x5 carpet, and along its border a piece for each side and a few for
    // each rounded corner. Each piece is a sheet of music over light that hangs.
    constexpr std::size_t pieces = 4 * (1 + config::songCornerSegments);
    CHECK(frame.isoFaces.size() == 1 + 2 * pieces);
    if (frame.isoFaces.size() != 1 + 2 * pieces) return;
    CHECK(std::ranges::all_of(frame.isoFaces, [](const RenderFrameData::IsoFace& face) {
        return face.translucent && !face.castsShadows;
    }));
    const RenderFrameData::IsoFace& carpet = frame.isoFaces[0];
    CHECK(carpet.effect == RenderSurfaceEffect::SongCarpet);
    CHECK(near(carpet.vertices[0].x, -1.0f));
    CHECK(near(carpet.vertices[0].y, -1.0f));
    CHECK(near(carpet.vertices[2].x, 4.0f));
    CHECK(near(carpet.vertices[2].y, 4.0f));
    const float ground = carpet.vertices[0].z;
    for (std::size_t index = 0; index < pieces; ++index) {
        const RenderFrameData::IsoFace& sheet = frame.isoFaces[1 + 2 * index];
        const RenderFrameData::IsoFace& veil = frame.isoFaces[2 + 2 * index];
        const RenderFrameData::IsoFace& next = frame.isoFaces[1 + 2 * ((index + 1) % pieces)];
        CHECK(sheet.effect == RenderSurfaceEffect::SongSheet);
        CHECK(veil.effect == RenderSurfaceEffect::SongVeil);
        CHECK(near(sheet.vertices[0].z, ground));
        CHECK(near(sheet.vertices[2].z, ground + config::songSheetHeight));
        CHECK(near(veil.vertices[0].z, ground - config::songVeilDepth));
        CHECK(distance(veil.vertices[3], sheet.vertices[0]) < 0.001f);
        // The pieces close the border without a gap, at the top as well.
        CHECK(distance(sheet.vertices[1], next.vertices[0]) < 0.001f);
        CHECK(distance(sheet.vertices[2], next.vertices[3]) < 0.001f);
        CHECK(std::abs(sheet.songPath.y - (index + 1 < pieces ? next.songPath.x : config::songBorderLength)) < 0.001f);
        // They stand on the carpet, whose corners are round.
        const Vec2 from { std::abs(sheet.vertices[0].x - 1.5f), std::abs(sheet.vertices[0].y - 1.5f) };
        CHECK(std::max(from.x, from.y) < 2.501f);
        CHECK(distance(from, Vec2 { 2.5f, 2.5f }) > 0.2f);
    }
}

void testSongMakesHeroesDanceAndObjectsBop()
{
    TEST("songMakesHeroesDanceAndObjectsBop");
    const auto& manifest = testManifest();
    const AnimationCatalog catalog = testAnimationCatalog();
    // A hero on a rock, an enemy, a mirror, and a hero and a rock out of reach.
    std::vector<std::vector<std::string>> layers {
        { "........", "........", "........" }, { " BR   KR", "N  1    ", "        " }, { "  K     ", "        ", "        " },
    };
    const Puzzle board = Puzzle::loadFromLayers(layers, "dancing");
    const GameState state = rules::initialState(board);
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    const auto bard = std::ranges::find(state.players, std::optional { CharacterType::Bard }, &GameState::Player::character);
    CHECK(bard != state.players.end());
    if (bard == state.players.end()) return;
    const EntityId singer = bard->controller;
    const auto build = [&](EntityId played) {
        return RenderFrameBuilder::buildGameplay({
            .manifest = manifest,
            .puzzle = board,
            .state = state,
            .activeHeroController = played,
            .projectedState = state,
            .presentation = presentation,
            .settings = {},
            .animations = &catalog,
        });
    };
    const auto tileOf = [](const RenderFrameData& frame, EntityId id) {
        const auto tile = std::ranges::find(frame.tiles, id, &RenderFrameData::Tile::renderableId);
        CHECK(tile != frame.tiles.end());
        return tile == frame.tiles.end() ? RenderFrameData::Tile {} : *tile;
    };
    const auto carpets = [](const RenderFrameData& frame) {
        return std::ranges::count(frame.isoFaces, RenderSurfaceEffect::SongCarpet, &RenderFrameData::IsoFace::effect);
    };
    const auto movableAt = [&](GridPosition3 cell) {
        return std::ranges::find(state.movables, cell, &GameState::Movable::cell)->id;
    };
    const auto heroAt = [&](GridPosition3 cell) {
        return std::ranges::find(state.players, cell, &GameState::Player::cell)->id;
    };
    const EntityId nearRock = movableAt({ 2, 0, 1 });
    const EntityId farRock = movableAt({ 7, 0, 1 });
    const EntityId mirror = movableAt({ 3, 1, 1 });
    const EntityId onRock = heroAt({ 2, 0, 2 });
    const EntityId farHero = heroAt({ 6, 0, 1 });
    const EntityId farController = std::ranges::find(state.players, farHero, &GameState::Player::id)->controller;

    const RenderFrameData quiet = build(farController);
    CHECK(carpets(quiet) == 0);
    const RenderAnimation idle = catalog.animation(AnimationUse::PlayerIdle);
    const RenderAnimation dance = catalog.animation(AnimationUse::SongDance);
    CHECK(tileOf(quiet, bard->id).animation == idle);
    CHECK(tileOf(quiet, onRock).animation == idle);

    float lowest = 10.0f;
    float highest = 0.0f;
    float shortest = 10.0f;
    float tallest = 0.0f;
    constexpr int samples = 16;
    for (int sample = 0; sample < samples; ++sample) {
        const RenderFrameData sung = build(singer);
        CHECK(carpets(sung) == 1);
        for (const EntityId id : { bard->id, onRock, state.enemies[0].id }) {
            CHECK(tileOf(sung, id).animation == dance);
        }
        CHECK(near(tileOf(sung, bard->id).animationTimeSeconds, tileOf(sung, onRock).animationTimeSeconds));
        CHECK(tileOf(sung, farHero).animation == idle);
        for (const EntityId id : { farRock, mirror }) {
            CHECK(near(tileOf(sung, id).baseElevation, tileOf(quiet, id).baseElevation));
            CHECK(near(tileOf(sung, id).height, tileOf(quiet, id).height));
        }
        const auto rock = tileOf(sung, nearRock);
        const auto still = tileOf(quiet, nearRock);
        lowest = std::min(lowest, rock.baseElevation - still.baseElevation);
        highest = std::max(highest, rock.baseElevation - still.baseElevation);
        shortest = std::min(shortest, rock.height / still.height);
        tallest = std::max(tallest, rock.height / still.height);
        // It stays in the middle of its cell, and its rider on top of it.
        CHECK(near(rock.position.x + rock.size.x * 0.5f, still.position.x + still.size.x * 0.5f));
        CHECK((rock.size.x < still.size.x) == (rock.height > still.height));
        const float lifted = tileOf(sung, onRock).baseElevation - tileOf(quiet, onRock).baseElevation;
        CHECK(std::abs(lifted - (rock.baseElevation + rock.height - still.baseElevation - still.height)) < 0.01f);
        presentation.advanceClocks(1.0f / config::songBeatsPerSecond / samples, false);
    }
    CHECK(near(lowest, 0.0f));
    CHECK(near(highest, config::songBopRise));
    CHECK(shortest < 1.0f - 0.9f * config::songBopStretch);
    CHECK(tallest > 1.0f + 0.9f * config::songBopStretch);

    // With the loop keeping watch, the song fades out behind another hero.
    presentation.followPlayedHero(singer, 0.0f);
    CHECK(near(presentation.songStrength(singer, singer), 1.0f));
    presentation.followPlayedHero(farController, config::songFadeSeconds * 0.5f);
    CHECK(near(presentation.songStrength(singer, farController), 0.5f));
    CHECK(carpets(build(farController)) == 1);
    presentation.followPlayedHero(farController, config::songFadeSeconds);
    CHECK(near(presentation.songStrength(singer, farController), 0.0f));
    CHECK(carpets(build(farController)) == 0);
}

void testYellowBreakingHeroShowsEffortWithoutPushMetadata()
{
    TEST("yellowBreakingHeroShowsEffortWithoutPushMetadata");
    std::vector<std::vector<std::string>> layers {
        { ".....", "....." }, { "     ", " CR# " },
    };
    layers[1][0][1] = tileTypeToChar(TileType::BeamEmitterYellowSouth);
    const auto puzzleBoard = loadWithBeamPower(
        { .layers = layers, .character = CharacterType::Cleric }, "yellow breaking effort");
    GameplaySession session;
    session.reset(puzzleBoard);
    session.queueMove(MoveDirection::Right);
    CHECK(session.tryStartNextAction(puzzleBoard, {}));
    auto action = session.activeAction();
    CHECK(!action.playerPushing);
    CHECK(action.after.players[0].cell == action.before.players[0].cell);
    const auto animations = testAnimationCatalog();
    GameplayPresentation presentation;
    presentation.setAnimationCatalog(&animations);
    presentation.resetEntities(action.before);
    action.presentation = presentation.buildActionPresentation(action, &puzzleBoard);
    const EntityTarget hero { EntityKind::Player, action.before.players[0].id };
    CHECK(std::ranges::none_of(action.presentation.motions, [&](const auto& motion) {
        return motion.target == hero;
    }));
    presentation.beginAction(action, action.before);
    presentation.seekAction(action, 0.05f);
    CHECK(presentation.players()[0].animationUse == AnimationUse::PlayerPush);
    CHECK(presentation.players()[0].motion.renderPosition == Vec3({ 1, 1, 1 }));
    CHECK(presentation.stepBumpOffset(hero.id) == Vec2());
}

void testRedUnlockShowsStationaryEffortAndAReversibleGateFade()
{
    TEST("redUnlockShowsStationaryEffortAndAReversibleGateFade");
    for (const bool longStep : { false, true }) {
        std::vector<std::vector<std::string>> layers {
            { "......", "......", "......" },
            { "      ", longStep ? " C G  " : " CG   ", "      " },
        };
        const GridPosition3 gateCell { longStep ? 3 : 2, 1, 1 };
        layers[1][0][1] = tileTypeToChar(TileType::BeamEmitterRedSouth);
        if (longStep) layers[1][2][1] = tileTypeToChar(TileType::BeamEmitterOrangeNorth);
        const auto puzzleBoard = loadWithBeamPower({
            .layers = layers,
            .gates = { { .cell = gateCell, .color = { 1, 0, 0 } } },
            .character = CharacterType::Cleric,
        }, "stationary red gate fade");
        GameplaySession session;
        session.reset(puzzleBoard);
        session.setStepDurationSeconds(0.25f);
        session.queueMove(MoveDirection::Right);
        CHECK(session.tryStartNextAction(puzzleBoard, {}));
        CHECK(session.takeBlockedSteps().empty());
        auto action = session.activeAction();
        const auto animations = testAnimationCatalog();
        GameplayPresentation presentation;
        presentation.setAnimationCatalog(&animations);
        presentation.resetEntities(action.before);
        const auto opacity = [&](const GameState& before, const GameState& after, bool moving) {
            const auto frame = RenderFrameBuilder::buildGameplay({
                .manifest = testManifest(), .puzzle = puzzleBoard, .state = before,
                .moving = moving, .projectedState = after,
                .presentation = presentation, .settings = {},
            });
            const auto energy = std::ranges::find_if(frame.tiles, [&](const auto& tile) {
                // The body, not the frame that an open gate keeps.
                return tile.cell == gateCell && tile.effect == RenderSurfaceEffect::GateEnergy &&
                    tile.size.x > 0.9f && tile.size.y > 0.9f && tile.height > 0.9f;
            });
            return energy == frame.tiles.end() ? 0.0f : energy->color.w;
        };
        const float closed = opacity(action.before, action.before, false);
        CHECK(closed > 0.0f);
        action.presentation = presentation.buildActionPresentation(action, &puzzleBoard);
        const EntityTarget hero { EntityKind::Player, action.before.players[0].id };
        CHECK(std::ranges::none_of(action.presentation.motions, [&](const auto& motion) {
            return motion.target == hero;
        }));
        presentation.beginAction(action, action.before);
        presentation.seekAction(action, action.durationSeconds * 0.5f);
        CHECK(presentation.players()[0].animationUse == AnimationUse::PlayerPush);
        CHECK(presentation.players()[0].motion.renderPosition == Vec3({ 1, 1, 1 }));
        CHECK(presentation.stepBumpOffset(hero.id) == Vec2());
        CHECK(near(presentation.controlActivation(gateCell).value_or(-1.0f), 0.5f));
        CHECK(near(opacity(action.before, action.after, true), closed * 0.5f));
        CHECK(presentation.buildActionFeedbackCues(puzzleBoard, action).empty());
        presentation.seekAction(action, action.durationSeconds);
        CHECK(near(opacity(action.before, action.after, true), 0.0f));

        auto undo = plans::inverted(action);
        presentation.resetEntities(undo.before);
        presentation.beginAction(undo, undo.before);
        presentation.seekAction(undo, undo.durationSeconds * 0.5f);
        CHECK(near(presentation.controlActivation(gateCell).value_or(-1.0f), 0.5f));
        CHECK(near(opacity(undo.before, undo.after, true), closed * 0.5f));
        presentation.seekAction(undo, undo.durationSeconds);
        CHECK(near(opacity(undo.before, undo.after, true), closed));
    }
}

void testSelectorReflectsTargetCompletion()
{
    TEST("selectorReflectsTargetCompletion");
    constexpr GridPosition3 selectorCell { 1, 0, 1 };
    const Puzzle puzzleBoard = Puzzle::loadFromDefinition({
        .layers = {
            { ".." },
            { "C " },
        },
        .selectors = { Puzzle::PuzzleSelector {
            .id = 1,
            .cell = selectorCell,
            .target = PuzzleId { 0 },
        } },
    }, "puzzle selector");
    GameState state;
    state.players.push_back({ .cell = puzzleBoard.playerStart() });
    GameplayPresentation presentation;
    presentation.resetEntities(state);

    auto build = [&](PuzzleSelectorViewState selectorState) {
        return RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(),
            .puzzle = puzzleBoard,
            .state = state,
            .moving = false,
            .projectedState = state,
            .presentation = presentation,
            .settings = PresentationSettings {},
            .selectorState = [selectorState](PuzzleId) {
                return selectorState;
            },
        });
    };

    const auto checkState = [&](PuzzleSelectorViewState view, std::string_view name) {
        const RenderFrameData frame = build(view);
        const RenderModel model = testManifest().modelIdByName(name);
        const auto matchesModel = [model](const auto& tile) { return tile.model == model; };
        CHECK(std::ranges::count_if(frame.tiles, matchesModel) == 1);
        const auto tile = std::ranges::find_if(frame.tiles, matchesModel);
        if (tile == frame.tiles.end()) return;
        CHECK(tile->modelTransform.has_value());
        if (!tile->modelTransform) return;

        // The star meshes are centered at (0.5, 0.5) in local tile units.
        // The transform anchors them at the tile origin at authored scale.
        const auto& transform = *tile->modelTransform;
        CHECK(near(transform.translation.x, static_cast<float>(selectorCell.x)));
        CHECK(near(transform.translation.y, static_cast<float>(selectorCell.y)));
        CHECK(near(transform.translation.z, static_cast<float>(selectorCell.z)));
        CHECK(near(transform.scale.x, 1.0f));
        CHECK(near(transform.scale.y, 1.0f));
        CHECK(near(transform.scale.z, 1.0f));
        const float diameter = .70f;
        CHECK(near(tile->size.x, diameter));
        CHECK(near(tile->size.y, diameter));
        CHECK(near(tile->position.x + tile->size.x * .5f, transform.translation.x + .5f));
        CHECK(near(tile->position.y + tile->size.y * .5f, transform.translation.y + .5f));
    };

    checkState(
        { .status = PuzzleSelectorStatus::Playable },
        "PuzzleSelectorAPlayable");
    checkState(
        { .status = PuzzleSelectorStatus::Solved },
        "PuzzleSelectorASolved");
    checkState(
        { .status = PuzzleSelectorStatus::Unavailable },
        "PuzzleSelectorAUnavailable");
}

void testSetZoomFramesTheBoardWhileTilesSurroundIt()
{
    TEST("setZoomFramesTheBoardWhileTilesSurroundIt");
    const Puzzle::Definition definition {
        .layers = {
            { "...  " },
            { "C    " },
            { "     " },
            { "    ." },
        },
        .zoom = BoardZoom { .width = 3, .height = 1, .depth = 2, .scale = 1.25f },
    };
    const Puzzle puzzleBoard = Puzzle::loadFromDefinition(definition, "zoomed presentation");
    const GameState state = rules::initialState(puzzleBoard);
    GameplayPresentation presentation;
    presentation.resetEntities(state);

    const RenderFrameData frame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(),
        .puzzle = puzzleBoard,
        .state = state,
        .moving = false,
        .projectedState = {},
        .presentation = presentation,
        .settings = {},
    });

    CHECK(frame.boardWidth == 5);
    CHECK(frame.boardDepth == 4);
    CHECK(frame.cameraExtent.has_value());
    if (frame.cameraExtent) {
        CHECK(frame.cameraExtent->originX == 0);
        CHECK(frame.cameraExtent->originY == 0);
        CHECK(frame.cameraExtent->originZ == 0);
        CHECK(frame.cameraExtent->width == 3);
        CHECK(frame.cameraExtent->height == 1);
        CHECK(frame.cameraExtent->depth == 2);
        CHECK(near(frame.cameraExtent->scale, 1.25f));
    }
    // The grid lines drawn on water belong to the box, whatever its scale.
    CHECK(frame.waterGridBounds.originX == 0);
    CHECK(frame.waterGridBounds.originY == 0);
    CHECK(frame.waterGridBounds.width == 3);
    CHECK(frame.waterGridBounds.height == 1);
    const auto scenery = std::ranges::find_if(
        frame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.cell == GridPosition3 { 4, 0, 3 };
        });
    CHECK(scenery != frame.tiles.end());
    if (scenery != frame.tiles.end()) CHECK(near(scenery->height, 1.0f));

    // The editor frames its document the same way.
    const auto sameExtent = [](const RenderFrameData& first, const RenderFrameData& second) {
        if (!first.cameraExtent || !second.cameraExtent) return false;
        const auto& a = *first.cameraExtent;
        const auto& b = *second.cameraExtent;
        return a.originX == b.originX && a.originY == b.originY && a.originZ == b.originZ &&
            a.width == b.width && a.height == b.height && a.depth == b.depth && a.scale == b.scale;
    };
    const auto game = [&](const Puzzle& board) {
        const GameState start = rules::initialState(board);
        GameplayPresentation visuals;
        visuals.resetEntities(start);
        return RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(),
            .puzzle = board,
            .state = start,
            .moving = false,
            .projectedState = {},
            .presentation = visuals,
            .settings = {},
        });
    };
    PuzzleEditor editor;
    const auto edited = [&] {
        return RenderFrameBuilder::buildEditor({
            .manifest = testManifest(), .editor = editor, .settings = {} });
    };
    editor.loadDraft(definition);
    CHECK(sameExtent(frame, edited()));

    // Without a zoom, everything on the board is framed, and what the
    // editors offer to fix is exactly that.
    editor.setZoom(std::nullopt);
    const auto automatic = game(editor.documentToPuzzle());
    CHECK(automatic.cameraExtent && automatic.cameraExtent->width == 5 && automatic.cameraExtent->depth == 4);
    CHECK(sameExtent(automatic, edited()));
    editor.setZoom(editor.automaticZoom());
    CHECK(sameExtent(automatic, game(editor.documentToPuzzle())));
    CHECK(sameExtent(automatic, edited()));
    const Puzzle::Definition everyKind {
        .layers = {
            { "        ", " .....  ", "        " },
            { "        ", " CRN=I  ", "        " },
            { "        ", "        ", "        " },
        },
        .waterLayer = 0,
        .elevators = { { .cell = { 4, 1, 1 }, .levels = { 1, 2 } } },
        .fences = { { { 6, 2, 0 }, TileType::FenceNorth } },
    };
    editor.loadDraft(everyKind);
    CHECK(sameExtent(game(editor.documentToPuzzle()), edited()));
    const auto fitted = game(editor.documentToPuzzle());
    editor.setZoom(editor.automaticZoom());
    CHECK(sameExtent(fitted, game(editor.documentToPuzzle())));
}

void testGameplayCameraExtentComesOnlyFromAuthoredLayout()
{
    TEST("gameplayCameraExtentComesOnlyFromAuthoredLayout");
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({
        { "...." },
        { "CR  " },
    }, "stable authored camera extent");
    GameState state = rules::initialState(puzzleBoard);
    state.players[0].cell = { 40, 20, 8 };
    CHECK(!state.movables.empty());
    if (!state.movables.empty()) {
        state.movables.front().cell = { 60, 30, 12 };
    }
    GameplayPresentation presentation;
    presentation.resetEntities(state);

    const RenderFrameData frame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(),
        .puzzle = puzzleBoard,
        .state = state,
        .moving = false,
        .projectedState = {},
        .presentation = presentation,
        .settings = {},
    });

    CHECK(frame.cameraExtent.has_value());
    if (frame.cameraExtent) {
        CHECK(frame.cameraExtent->originX == 0);
        CHECK(frame.cameraExtent->originY == 0);
        CHECK(frame.cameraExtent->originZ == 0);
        CHECK(frame.cameraExtent->width == 4);
        CHECK(frame.cameraExtent->height == 1);
        CHECK(frame.cameraExtent->depth == 2);
    }
}

void testGameplayVisibleCellFiltersComposedWorldFrame()
{
    TEST("gameplayVisibleCellFiltersComposedWorldFrame");
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({
        { "...." },
        { "C  R" },
    }, "visible composed neighborhood");
    const GameState state = rules::initialState(puzzleBoard);
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    const std::array overworldRegions {
        RenderFrameBuilder::GameplayInput::GroundSplatRegion {
            .screenId = 77,
            .origin = { 0, 0 },
            .width = 2,
            .height = 1,
        },
    };

    const RenderFrameData frame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(),
        .puzzle = puzzleBoard,
        .state = state,
        .moving = false,
        .projectedState = state,
        .presentation = presentation,
        .settings = {},
        .cameraExtent = RenderFrameData::CameraExtent {
            .originX = -2,
            .width = 6,
            .height = 3,
            .depth = 2,
        },
        .cameraOffset = { 0.5f, 0.0f },
        .visibleCell = [](GridPosition3 cell) { return cell.x < 2; },
        .groundSplatRegions = overworldRegions,
    });

    CHECK(frame.cameraExtent.has_value());
    CHECK(frame.cameraExtent->originX == -2);
    CHECK(near(frame.cameraOffset.x, 0.5f));
    CHECK(frame.groundSplatRegionCount == 1);
    CHECK(frame.groundSplatRegions[0].origin == GridPosition({ 0, 0 }));
    CHECK(frame.groundSplatRegions[0].textures.splatMap ==
        frame.groundSplat.splatMap);
    CHECK(std::ranges::none_of(frame.tiles, [](const RenderFrameData::Tile& tile) {
        return tile.cell.x >= 2;
    }));
    CHECK(std::ranges::none_of(frame.tiles, [](const RenderFrameData::Tile& tile) {
        return tile.model == testManifest().modelForTile(TileType::Rock);
    }));
}

void testLadderSectionsJoinAndFaceEveryAdjacentGroundWall()
{
    TEST("ladderSectionsJoinAndFaceEveryAdjacentGroundWall");
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({
        { "...", "...", "..." },
        { "C. ", ".L.", " . " },
        { " . ", ".L.", " . " },
        { " . ", ".L.", " . " },
    }, "stacked ladders");
    const auto state = rules::initialState(puzzleBoard);
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    PresentationSettings settings;
    // A generic tile scale must never open gaps in a vertical ladder run.
    settings.setTileScale(TileType::Ladder, 0.5f);
    const auto frame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(), .puzzle = puzzleBoard, .state = state,
        .projectedState = state, .presentation = presentation,
        .settings = settings,
    });
    const auto ladder = testManifest().modelForTile(TileType::Ladder);
    CHECK(!ladder.isCube());
    CHECK(renderAssetRequirementsForPuzzle(puzzleBoard, testManifest()).contains(ladder));
    CHECK(std::ranges::count(frame.tiles, ladder, &RenderFrameData::Tile::model) == 12);
    for (int z = 1; z <= 3; ++z) {
        for (uint32_t turn = 0; turn < 4; ++turn) {
            const auto segment = std::ranges::find_if(frame.tiles, [&](const auto& tile) {
                return tile.model == ladder && tile.cell.z == z &&
                    tile.modelRotationQuarterTurns == turn;
            });
            CHECK(segment != frame.tiles.end());
            if (segment == frame.tiles.end()) {
                continue;
            }
            CHECK(segment->cell == GridPosition3({ 1, 1, z }));
            CHECK(segment->position == Vec2({ 1.0f, 1.0f }));
            CHECK(segment->size == Vec2({ 1.0f, 1.0f }));
            CHECK(segment->height == 1.0f);
            CHECK(segment->baseElevation == static_cast<float>(z));
            CHECK(segment->color == Vec4({ 1, 1, 1, 1 }));
            CHECK(!segment->showGrid);
            const auto transform = IsoScenePreparer::modelTransformPoints(*segment);
            CHECK(near(transform.zPoint.z - transform.origin.z, 1.0f));
        }
    }
    PuzzleEditor editor;
    editor.newDocument(3, 3, false);
    for (int z = 1; z <= 3; ++z) {
        while (static_cast<int>(editor.documentLayers().size()) <= z) {
            editor.setActiveLayer(static_cast<uint32_t>(editor.documentLayers().size() - 1));
            editor.addLayerAbove();
        }
        for (GridPosition neighbor : { GridPosition { 1, 0 }, { 2, 1 }, { 1, 2 }, { 0, 1 } }) {
            CHECK(editor.setCell({ neighbor.x, neighbor.y, z }, TileType::Ground));
        }
        CHECK(editor.setCell({ 1, 1, z }, TileType::Ladder));
    }
    const auto edited = RenderFrameBuilder::buildEditor({
        .manifest = testManifest(), .editor = editor, .settings = settings,
    });
    CHECK(std::ranges::count(edited.tiles, ladder, &RenderFrameData::Tile::model) == 12);
    for (const auto& tile : frame.tiles) {
        if (tile.model == ladder) {
            CHECK(std::ranges::find(edited.tiles, tile) != edited.tiles.end());
        }
    }
    editor.setActiveLayer(3);
    const auto preview = RenderFrameBuilder::buildEditor({
        .manifest = testManifest(), .editor = editor, .settings = settings,
        .hoverCell = GridPosition3 { 1, 1, 3 },
        .editorPreviewTile = TileType::Ladder,
    });
    CHECK(std::ranges::count_if(preview.tiles, [&](const auto& tile) {
        return tile.model == ladder && tile.isEditorPreview && near(tile.color.w, 0.62f);
    }) == 4);
}

void testGateEnergyCubeFadesAndPressurePlateMatchesColor()
{
    TEST("gateEnergyCubeFadesAndPressurePlateMatchesColor");
    const Vec3 gateColor { 0.2f, 0.7f, 1.0f };
    const Puzzle puzzleBoard = Puzzle::loadFromDefinition({
        .layers = {
            { "..." },
            { "CPG" },
        },
        .gates = { Puzzle::Gate {
            .cell = { 2, 0, 1 },
            .pressurePlates = { { 1, 0, 1 } },
            .color = gateColor,
        } },
    }, "gate presentation");
    const GameState closed = rules::initialState(puzzleBoard);
    GameplayPresentation presentation;
    presentation.resetEntities(closed);
    const RenderFrameData closedFrame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(),
        .puzzle = puzzleBoard,
        .state = closed,
        .moving = false,
        .projectedState = closed,
        .presentation = presentation,
        .settings = {},
    });
    CHECK(closedFrame.particles.size() ==
        config::gateCornerParticleCount);
    // Ambient life is asked for, never assumed: the frame above has none.
    // Asked for, the motes come after the effects' own particles, small,
    // faint and never drawn on top, and the session's switch removes them.
    PresentationSettings airySettings;
    CHECK(airySettings.lighting.ambientMotesEnabled == config::ambientMotesEnabled);
    airySettings.lighting.ambientMotesEnabled = true;
    const auto airyFrame = [&] {
        return RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(),
            .puzzle = puzzleBoard,
            .state = closed,
            .moving = false,
            .projectedState = closed,
            .presentation = presentation,
            .settings = airySettings,
            .ambientLife = true,
        });
    };
    const RenderFrameData airy = airyFrame();
    CHECK(airy.particles.size() > closedFrame.particles.size());
    for (std::size_t index = closedFrame.particles.size();
         index < airy.particles.size(); ++index) {
        const auto& mote = airy.particles[index];
        CHECK(mote.size.x <= config::ambientMotesSize);
        CHECK(mote.color.w <= config::ambientMotesOpacity);
        CHECK(!mote.drawOnTop);
    }
    airySettings.lighting.ambientMotesEnabled = false;
    CHECK(airyFrame().particles.size() == closedFrame.particles.size());
    // The editors ask the same way, so a puzzle opened for editing has the
    // air it has in play.
    airySettings.lighting.ambientMotesEnabled = true;
    PuzzleEditor airyEditor;
    airyEditor.newDocument(3, 3, false);
    const std::size_t stillAir = RenderFrameBuilder::buildEditor({
        .manifest = testManifest(), .editor = airyEditor, .settings = airySettings,
    }).particles.size();
    CHECK(RenderFrameBuilder::buildEditor({
        .manifest = testManifest(), .editor = airyEditor, .settings = airySettings,
        .ambientLife = true,
    }).particles.size() > stillAir);
    CHECK(std::ranges::count_if(
        closedFrame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.cell == GridPosition3 { 2, 0, 1 } &&
                tile.effect == RenderSurfaceEffect::GateEnergy;
        }) == config::gateEnergyTileCount);
    const auto closedEnergy = std::ranges::find_if(
        closedFrame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.cell == GridPosition3 { 2, 0, 1 } &&
                tile.effect == RenderSurfaceEffect::GateEnergy;
        });
    CHECK(closedEnergy != closedFrame.tiles.end());
    CHECK(closedEnergy != closedFrame.tiles.end() &&
        closedEnergy->model == cubeModel);
    CHECK(closedEnergy != closedFrame.tiles.end() &&
        near(closedEnergy->color.x, gateColor.x));
    const auto closedPlate = std::ranges::find_if(
        closedFrame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.cell == GridPosition3 { 1, 0, 1 };
        });
    CHECK(closedPlate != closedFrame.tiles.end());
    CHECK(near(closedPlate->color.x, gateColor.x * 0.42f));
    CHECK(closedPlate->effect == RenderSurfaceEffect::PlateEnergy);

    GameState open = closed;
    open.players[0].cell = { 1, 0, 1 };
    GameplaySession::Action action {
        .before = closed,
        .after = open,
        .durationSeconds = 1.0f,
        .facingDirection = MoveDirection::Right,
    };
    action.presentation = presentation.buildActionPresentation(action, &puzzleBoard);
    presentation.beginAction(action, action.before);
    presentation.seekAction(action, 0.94f); // Halfway through the plate's 0.12 s press.
    const RenderFrameData fadingFrame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(),
        .puzzle = puzzleBoard,
        .state = closed,
        .moving = true,
        .projectedState = open,
        .presentation = presentation,
        .settings = {},
    });
    CHECK(fadingFrame.particles.size() == closedFrame.particles.size());
    CHECK(fadingFrame.particles[0].color.w < closedFrame.particles[0].color.w);
    CHECK(fadingFrame.particles[0].color.w > 0.0f);
    const auto fadingEnergy = std::ranges::find_if(
        fadingFrame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.cell == GridPosition3 { 2, 0, 1 } &&
                tile.effect == RenderSurfaceEffect::GateEnergy;
        });
    CHECK(fadingEnergy != fadingFrame.tiles.end());
    if (fadingEnergy != fadingFrame.tiles.end() &&
        closedEnergy != closedFrame.tiles.end()) {
        CHECK(fadingEnergy->color.w < closedEnergy->color.w);
        CHECK(fadingEnergy->color.w > 0.0f);
    }

    GameplayPresentation openPresentation;
    openPresentation.resetEntities(open);
    const RenderFrameData openFrame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(),
        .puzzle = puzzleBoard,
        .state = open,
        .moving = false,
        .projectedState = open,
        .presentation = openPresentation,
        .settings = {},
    });
    // Its thin frame stays, so the player can see that there is a gate.
    CHECK(openFrame.particles.empty());
    const auto isEnergy = [](const RenderFrameData::Tile& tile) {
        return tile.cell == GridPosition3 { 2, 0, 1 } && tile.effect == RenderSurfaceEffect::GateEnergy;
    };
    CHECK(std::ranges::count_if(openFrame.tiles, isEnergy) == config::gateOpenFrameTileCount);
    CHECK(std::ranges::none_of(openFrame.tiles, [&](const RenderFrameData::Tile& tile) {
        return isEnergy(tile) && std::min({ tile.size.x, tile.size.y, tile.height }) > 0.1f;
    }));
    const auto openPlate = std::ranges::find_if(
        openFrame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.cell == GridPosition3 { 1, 0, 1 };
        });
    CHECK(openPlate != openFrame.tiles.end());
    CHECK(near(openPlate->color.x, gateColor.x));

    PuzzleEditor editor;
    editor.newDocument(3, 2, false);
    editor.setActiveLinkColor(gateColor);
    CHECK(editor.setCell({ 1, 0, 1 }, TileType::PressurePlate));
    CHECK(editor.setCell({ 2, 0, 1 }, TileType::Gate));
    const RenderFrameData editorFrame = RenderFrameBuilder::buildEditor({
        .manifest = testManifest(),
        .editor = editor,
        .settings = {},
    });
    CHECK(editorFrame.particles.size() ==
        config::gateCornerParticleCount);
    CHECK(std::ranges::count_if(
        editorFrame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.cell == GridPosition3 { 2, 0, 1 } &&
                tile.effect == RenderSurfaceEffect::GateEnergy;
        }) == config::gateEnergyTileCount);
    CHECK(std::ranges::any_of(
        editorFrame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.cell == GridPosition3 { 2, 0, 1 } && tile.pickOnly;
        }));
}

void testGateWaitsForSlidingRockToPressPlate()
{
    TEST("gateWaitsForSlidingRockToPressPlate");
    constexpr GridPosition3 plate { 5, 0, 1 };
    constexpr GridPosition3 gate { 6, 0, 1 };
    for (const bool startOpen : { false, true }) {
        const Puzzle board = Puzzle::loadFromDefinition({
            .layers = { { "..WWW.." }, { "CRIIIPG" } },
            .gates = { { .cell = gate, .pressurePlates = { plate }, .startOpen = startOpen } },
        }, "rock sliding over sunken ice");
        auto initial = rules::initialState(board);
        for (auto& block : initial.movables) {
            if (block.type == TileType::Ice) block.fallen = true;
        }
        GameplaySession session;
        session.resetToState(initial, initial.players[0].controller);
        session.setStepDurationSeconds(0.25f);
        GameplayPresentation presentation;
        presentation.resetEntities(initial);
        int gateSounds = 0;
        const auto update = [&](float dt, GameplayLoop::InputFrame input = {}) {
            const auto result = GameplayLoop::update(board, session, presentation, input, dt, false);
            for (const auto& event : result.sounds) {
                if (event.sound == GameplaySound::GateOpen || event.sound == GameplaySound::GateClose) {
                    CHECK(event.sound == (startOpen ? GameplaySound::GateClose : GameplaySound::GateOpen));
                    ++gateSounds;
                }
            }
            const auto frame = RenderFrameBuilder::buildGameplay({
                .manifest = testManifest(), .puzzle = board, .state = session.state(),
                .moving = session.moving(), .projectedState = session.projectedStateView(),
                .presentation = presentation, .settings = {},
            });
            const auto shell = std::ranges::find_if(frame.tiles, [&](const auto& tile) {
                return tile.cell == gate && tile.effect == RenderSurfaceEffect::GateEnergy &&
                    tile.size.x > 0.9f && tile.size.y > 0.9f && tile.height > 0.9f;
            });
            const float opacity = shell == frame.tiles.end() ? 0.0f
                : shell->color.w / config::gateEnergyShellAlpha;
            const float press = presentation.controlActivation(plate).value_or(
                rules::isPressurePlateActive(board, session.state(), plate) ? 1.0f : 0.0f);
            CHECK(near(opacity, startOpen ? press : 1.0f - press));
            return press;
        };

        // The deferred slide already projects a pressed plate during the push.
        CHECK(near(update(0.125f, { .right = { .pressed = true } }), 0.0f));
        CHECK(rules::isPressurePlateActive(board, session.projectedStateView(), plate));
        for (int step = 0; step < 3; ++step) {
            CHECK(near(update(0.25f), 0.0f));
        }
        CHECK(gateSounds == 0);
        const float pressing = update(0.0625f);
        CHECK(pressing > 0.0f && pressing < 1.0f);
        CHECK(gateSounds == 1);
        CHECK(near(update(0.0625f), 1.0f));
        CHECK(!session.moving());

        CHECK(near(update(0.0625f, { .undoPressed = true }), pressing));
        CHECK(near(update(0.25f), 0.0f));
        CHECK(near(update(0.6875f), 0.0f));
        CHECK(!session.moving());
        CHECK(gateSounds == 1);
    }
}

void testLockPlateRendersUnderOccupantsAndDimsWhenDisabled()
{
    TEST("lockPlateRendersUnderOccupantsAndDimsWhenDisabled");
    const Vec3 color { 0.8f, 0.3f, 0.6f };
    const GridPosition3 cell { 2, 0, 1 };
    const Puzzle puzzleBoard = Puzzle::loadFromDefinition({
        .layers = { { "...." }, { "CPR " } },
        .lockPlates = { { .cell = cell, .pressurePlates = { { 1, 0, 1 } },
            .color = color, .startEnabled = true } },
        .plates = { { .cell = cell, .tile = TileType::LockPlate } },
    }, "lock visuals");
    const auto& manifest = testManifest();
    auto state = rules::initialState(puzzleBoard);
    GameplayPresentation presentation;
    const auto build = [&] {
        presentation.resetEntities(state);
        return RenderFrameBuilder::buildGameplay({
            .manifest = manifest, .puzzle = puzzleBoard, .state = state,
            .moving = false, .projectedState = state,
            .presentation = presentation, .settings = {},
        });
    };
    const auto plate = [&](const auto& frame) {
        return std::ranges::find_if(frame.tiles, [&](const auto& tile) {
            return tile.cell == cell && tile.model == manifest.modelForTile(TileType::LockPlate);
        });
    };
    const auto enabled = build();
    CHECK(std::ranges::count_if(enabled.tiles, [&](const auto& tile) {
        return tile.cell == cell && tile.model == manifest.modelForTile(TileType::LockPlate);
    }) == 1);
    const auto enabledPlate = plate(enabled);
    CHECK(enabledPlate != enabled.tiles.end());
    if (enabledPlate != enabled.tiles.end()) {
        CHECK(enabledPlate->effect == RenderSurfaceEffect::PlateEnergy);
        CHECK(near(enabledPlate->color.x, color.x));
        CHECK(near(enabledPlate->height, config::rotatorPlateHeight));
    }
    state.players[0].cell = { 1, 0, 1 };
    const auto disabled = build();
    const auto disabledPlate = plate(disabled);
    CHECK(disabledPlate != disabled.tiles.end());
    if (disabledPlate != disabled.tiles.end()) {
        CHECK(disabledPlate->effect == RenderSurfaceEffect::PlateEnergy);
        CHECK(near(disabledPlate->color.x, color.x * 0.45f));
    }
    PuzzleEditor editor;
    editor.newDocument(4, 2, false);
    editor.setActiveLinkColor(color);
    CHECK(editor.setCell(cell, TileType::LockPlate));
    CHECK(editor.setCell(cell, TileType::Rock));
    const auto editorFrame = RenderFrameBuilder::buildEditor({
        .manifest = manifest, .editor = editor, .settings = {},
    });
    const auto editorPlate = plate(editorFrame);
    CHECK(editorPlate != editorFrame.tiles.end());
    if (editorPlate != editorFrame.tiles.end()) {
        CHECK(editorPlate->effect == RenderSurfaceEffect::PlateEnergy);
        CHECK(near(editorPlate->color.x, color.x));
        CHECK(near(editorPlate->size.x, config::rotatorPlateWidthDepth));
    }
}

void testRotatorPlateSpinsWithTheUnitItTurns()
{
    TEST("rotatorPlateSpinsWithTheUnitItTurns");
    const Vec3 rotatorColor { 0.9f, 0.4f, 0.1f };
    const Puzzle puzzleBoard = Puzzle::loadFromDefinition({
        .layers = {
            { "....." },
            { "PC )R" },
        },
        .rotators = { Puzzle::Rotator {
            .cell = { 3, 0, 1 },
            .pressurePlates = { { 0, 0, 1 } },
            .color = rotatorColor,
        } },
    }, "rotator presentation");
    const AssetManifest& manifest = testManifest();
    const RenderModel gearModel = manifest.modelIdByName("RotatorGear");
    const RenderModel iconModel =
        manifest.modelIdByName("RotatorIconClockwise");
    const GridPosition3 rotatorCell { 3, 0, 1 };
    GameState idle = rules::initialState(puzzleBoard);
    idle.movables[0].cell = rotatorCell;
    GameplayPresentation presentation;
    presentation.resetEntities(idle);
    const RenderFrameData idleFrame = RenderFrameBuilder::buildGameplay({
        .manifest = manifest,
        .puzzle = puzzleBoard,
        .state = idle,
        .moving = false,
        .projectedState = idle,
        .presentation = presentation,
        .settings = {},
    });
    const auto tileWithModel = [&](const RenderFrameData& frame, RenderModel model) {
        return std::ranges::find_if(frame.tiles, [&](const RenderFrameData::Tile& tile) {
            return tile.cell == rotatorCell && tile.model == model;
        });
    };
    const auto idleGear = tileWithModel(idleFrame, gearModel);
    const auto idleIcon = tileWithModel(idleFrame, iconModel);
    CHECK(idleGear != idleFrame.tiles.end());
    CHECK(idleIcon != idleFrame.tiles.end());
    CHECK(std::ranges::none_of(idleFrame.tiles, [&](const RenderFrameData::Tile& tile) {
        return tile.model == manifest.modelForTile(TileType::RotatorClockwise);
    }));
    if (idleGear != idleFrame.tiles.end() && idleIcon != idleFrame.tiles.end()) {
        CHECK(idleGear->effect == RenderSurfaceEffect::PlateEnergy);
        CHECK(idleIcon->effect == RenderSurfaceEffect::PlateEnergy);
        CHECK(near(idleGear->color.x,
            rotatorColor.x * config::rotatorIdleBrightness));
        CHECK(near(idleGear->modelRotationOffsetRadians, 0.0f));
        CHECK(!idleIcon->pickable);
    }
    const auto plateTile = std::ranges::find_if(idleFrame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.cell == GridPosition3 { 0, 0, 1 };
        });
    CHECK(plateTile != idleFrame.tiles.end() &&
        near(plateTile->color.x, rotatorColor.x * 0.42f));

    // Halfway through the press, the gear and the rock are both part-way
    // through their quarter turn and the icon stays still.
    const GameState pressed = rules::step(puzzleBoard, idle, MoveDirection::Left);
    CHECK(pressed.movables[0].quarterTurns == 1);
    GameplaySession::Action action {
        .before = idle,
        .after = pressed,
        .durationSeconds = 1.0f,
        .facingDirection = MoveDirection::Left,
    };
    action.presentation = presentation.buildActionPresentation(action);
    presentation.beginAction(action, action.before);
    presentation.seekAction(action, 0.5f);
    const RenderFrameData turningFrame = RenderFrameBuilder::buildGameplay({
        .manifest = manifest,
        .puzzle = puzzleBoard,
        .state = idle,
        .moving = true,
        .projectedState = pressed,
        .presentation = presentation,
        .settings = {},
    });
    const auto turningGear = tileWithModel(turningFrame, gearModel);
    const auto turningIcon = tileWithModel(turningFrame, iconModel);
    const auto turningRock = tileWithModel(
        turningFrame, manifest.modelForTile(TileType::Rock));
    CHECK(turningGear != turningFrame.tiles.end() &&
        turningGear->modelRotationOffsetRadians > 0.1f &&
        turningGear->modelRotationOffsetRadians < pi * 0.5f);
    CHECK(turningIcon != turningFrame.tiles.end() &&
        near(turningIcon->modelRotationOffsetRadians, 0.0f));
    CHECK(turningRock != turningFrame.tiles.end() &&
        turningGear != turningFrame.tiles.end() &&
        near(turningRock->modelRotationOffsetRadians,
            turningGear->modelRotationOffsetRadians));

    GameplayPresentation settled;
    settled.resetEntities(pressed);
    const RenderFrameData pressedFrame = RenderFrameBuilder::buildGameplay({
        .manifest = manifest,
        .puzzle = puzzleBoard,
        .state = pressed,
        .moving = false,
        .projectedState = pressed,
        .presentation = settled,
        .settings = {},
    });
    const auto pressedGear = tileWithModel(pressedFrame, gearModel);
    const auto pressedRock = tileWithModel(
        pressedFrame, manifest.modelForTile(TileType::Rock));
    CHECK(pressedGear != pressedFrame.tiles.end() &&
        near(pressedGear->color.x, rotatorColor.x) &&
        near(pressedGear->modelRotationOffsetRadians, 0.0f));
    CHECK(pressedRock != pressedFrame.tiles.end() &&
        pressedRock->modelRotationQuarterTurns == 1 &&
        near(pressedRock->modelRotationOffsetRadians, 0.0f));

    // The editor draws the complete model with link color on its arrow.
    PuzzleEditor editor;
    editor.newDocument(4, 2, false);
    editor.setActiveLinkColor(rotatorColor);
    CHECK(editor.setCell({ 1, 0, 1 }, TileType::PressurePlate));
    CHECK(editor.setCell({ 2, 0, 1 }, TileType::RotatorCounterClockwise));
    const RenderFrameData editorFrame = RenderFrameBuilder::buildEditor({
        .manifest = manifest,
        .editor = editor,
        .settings = {},
    });
    const auto editorPlate = std::ranges::find_if(editorFrame.tiles,
        [&](const RenderFrameData::Tile& tile) {
            return tile.cell == GridPosition3 { 2, 0, 1 } &&
                tile.model ==
                    manifest.modelForTile(TileType::RotatorCounterClockwise);
        });
    CHECK(editorPlate != editorFrame.tiles.end() &&
        editorPlate->effect == RenderSurfaceEffect::PlateEnergy &&
        near(editorPlate->color.x, rotatorColor.x) &&
        near(editorPlate->size.x, config::rotatorPlateWidthDepth));
    const auto editorPressure = std::ranges::find_if(editorFrame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.cell == GridPosition3 { 1, 0, 1 } && !tile.pickOnly;
        });
    CHECK(editorPressure != editorFrame.tiles.end() &&
        near(editorPressure->color.x, rotatorColor.x));
}

void testATreeInTheAirIsDrawnWithItsRoots()
{
    TEST("a tree without ground under it has roots down to the ground, through a grate");
    const auto& manifest = testManifest();
    const auto roots = manifest.modelIdByName("TreeRoots");
    // The left tree is over a grate and an enemy, the right one on the ground.
    auto layers = Puzzle::LayerRows { { "..." }, { "N  " }, { "  ." }, { "   " }, { " C " } };
    layers[2][0][1] = '.';
    layers[3][0][0] = tileTypeToChar(TileType::GrateFloor);
    layers[3][0][1] = '.';
    layers[4][0][0] = layers[3][0][2] = tileTypeToChar(TileType::Tree);
    const auto board = Puzzle::loadFromDefinition({ .layers = layers }, "roots");
    CHECK(renderAssetRequirementsForPuzzle(board, manifest).contains(roots));
    auto state = rules::initialState(board);
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    const auto drawn = [&] {
        const auto frame = RenderFrameBuilder::buildGameplay({ .manifest = manifest, .puzzle = board,
            .state = state, .projectedState = state, .presentation = presentation, .settings = {} });
        std::vector<GridPosition3> cells;
        for (const auto& tile : frame.tiles) {
            if (tile.model == roots) cells.push_back(tile.cell);
        }
        return cells;
    };
    CHECK(drawn() == std::vector<GridPosition3>({ { 0, 0, 3 }, { 0, 0, 2 }, { 0, 0, 1 } }));
    for (auto& tree : state.movables) tree.type = TileType::Crystal;
    CHECK(drawn().empty());
}

void testCrumblingFloorPresentation()
{
    TEST("cracked slab stays underfoot, breaks on departure and rewinds on undo");
    const auto& manifest = testManifest();
    const auto slab = manifest.modelForTile(TileType::CrumblingFloor);
    const auto shards = manifest.modelIdByName("CrumblingFloorShards");
    const auto crumble = manifest.animationIdByName("FloorCrumble");
    constexpr GridPosition3 cell { 1, 0, 0 };
    auto layers = Puzzle::LayerRows { { "...." }, { "C   " } };
    layers[0][0][1] = tileTypeToChar(TileType::CrumblingFloor);
    const auto board = Puzzle::loadFromDefinition({ .layers = layers }, "one-use bridge");
    const auto requirements = renderAssetRequirementsForPuzzle(board, manifest);
    CHECK(requirements.contains(slab));
    CHECK(requirements.contains(shards));
    CHECK(requirements.contains(crumble));
    const auto brush = tileVisual(TileType::CrumblingFloor, cell, manifest, {});
    CHECK(brush.height > 0.0f && brush.height < 0.25f);
    CHECK(near(brush.baseElevation + brush.height, 1.0f));

    GameplaySession session;
    const auto initial = rules::initialState(board);
    session.resetToState(initial, initial.players[0].controller);
    session.setStepDurationSeconds(0.2f);
    GameplayPresentation presentation;
    presentation.resetEntities(initial);
    const auto update = [&](float dt, GameplayLoop::InputFrame input = {}) {
        (void)GameplayLoop::update(board, session, presentation, input, dt, false);
        const auto frame = RenderFrameBuilder::buildGameplay({
            .manifest = manifest, .puzzle = board, .state = session.state(),
            .moving = session.moving(), .projectedState = session.projectedStateView(),
            .presentation = presentation, .settings = {},
        });
        RenderFrameData::Tile result;
        for (const auto& tile : frame.tiles) {
            if (tile.cell != cell || (tile.model != slab && tile.model != shards)) continue;
            CHECK(result.model.isCube());
            CHECK(near(tile.baseElevation, brush.baseElevation));
            CHECK(near(tile.height, brush.height));
            result = tile;
        }
        return result;
    };
    const GameplayLoop::InputFrame right { .right = { .pressed = true } };
    CHECK(update(0.25f, right).model == slab);
    CHECK(update(1.0f).model == slab);
    CHECK(update(0.08f, right).model == slab);
    const auto breaking = update(0.10f);
    CHECK(breaking.model == shards && breaking.animation == crumble);
    CHECK(!breaking.animationLoops && !breaking.animationCrossfades && !breaking.pickable);
    const auto falling = update(0.20f);
    CHECK(!session.moving());
    CHECK(falling.model == shards && falling.animationTimeSeconds > breaking.animationTimeSeconds);
    CHECK(update(0.60f).model.isCube());
    CHECK(update(0.04f, { .undoPressed = true }).model == shards);
    CHECK(update(0.20f).model == slab);
    CHECK(!presentation.floorBreakAge(cell));
    CHECK(update(0.23f, right).model == shards);
    CHECK(update(0.25f, { .restartPressed = true }).model == slab);

    TEST("a rock that leaves sets the break time");
    for (const auto* row : { " RB " }) {
        const auto pushBoard = Puzzle::loadFromDefinition(
            { .layers = { layers[0], { row } } }, "push off a cracked slab");
        const auto before = rules::initialState(pushBoard);
        const auto planned = plans::planPlayerStep(pushBoard, before, MoveDirection::Right, {}, 1.0f);
        CHECK(planned.has_value());
        if (!planned) continue;
        auto push = planned->action;
        CHECK(push.after.movables[0].cell == GridPosition3({ 2, 0, 1 }));
        presentation.resetEntities(before);
        push.presentation = presentation.buildActionPresentation(push, &pushBoard);
        presentation.beginAction(push, before);
        presentation.advanceWorldEffects(0.50f);
        CHECK(presentation.floorBreakAge(cell).value_or(0.0f) < 0.0f);
        presentation.advanceWorldEffects(0.10f);
        CHECK(near(presentation.floorBreakAge(cell).value_or(0.0f), 0.05f));

        auto undo = plans::inverted(push);
        undo.durationSeconds = presentation.reverseDuration(undo);
        presentation.beginAction(undo, push.after);
        presentation.advanceWorldEffects(undo.durationSeconds);
        CHECK(!presentation.floorBreakAge(cell));

        push.durationSeconds = config::stepDurationSeconds;
        push.presentation = presentation.buildActionPresentation(push, &pushBoard);
        presentation.beginAction(push, before);
        presentation.advanceWorldEffects(0.18f);
        presentation.seekAction(push, 0.18f);
        CHECK(presentation.floorBreakAge(cell).value_or(0.0f) > 0.0f);
    }

    TEST("fast walking staggers breaks and spent slabs stay hidden through the whole action");
    layers[0][0][0] = layers[0][0][2] = tileTypeToChar(TileType::CrumblingFloor);
    const auto bridge = Puzzle::loadFromDefinition({ .layers = layers }, "three slabs");
    ActionPlan stride;
    stride.before = rules::initialState(bridge);
    stride.after = rules::step(bridge, stride.before, MoveDirection::Right, { .playerMove = 3 });
    stride.durationSeconds = 1.5f;
    presentation.resetEntities(stride.before);
    stride.presentation = presentation.buildActionPresentation(stride, &bridge);
    presentation.beginAction(stride, stride.before);
    presentation.advanceWorldEffects(1.0f);
    const auto partial = RenderFrameBuilder::buildGameplay({
        .manifest = manifest, .puzzle = bridge, .state = stride.before,
        .moving = true, .projectedState = stride.after, .presentation = presentation,
        .settings = {},
    });
    const auto count = [&](int x, RenderModel model) {
        return std::ranges::count_if(partial.tiles, [&](const auto& tile) {
            return tile.cell == GridPosition3 { x, 0, 0 } && tile.model == model;
        });
    };
    CHECK(count(0, slab) == 0 && count(0, shards) == 0);
    CHECK(count(1, shards) == 1);
    CHECK(count(2, slab) == 1);
}

void testElevatorSurfaceCarriesItsRider()
{
    TEST("elevatorSurfaceCarriesItsRider");
    const Vec3 elevatorColor { 0.2f, 0.5f, 0.9f };
    // The hero boards the elevator on the same layer as the floor surface.
    const Puzzle puzzleBoard = Puzzle::loadFromDefinition({
        .layers = {
            { "......" },
            { "  C =." },
            { "     ." },
            { "      " },
        },
        .elevators = { Puzzle::Elevator {
            .cell = { 4, 0, 1 },
            .color = elevatorColor,
            .levels = { 1, 3 },
        } },
    }, "elevator presentation");
    const AssetManifest& manifest = testManifest();
    const RenderModel platformModel = manifest.modelForTile(TileType::Elevator);
    CHECK(platformModel == manifest.modelIdByName("ElevatorPlatform"));
    const auto platformTiles = [&](const RenderFrameData& frame) {
        std::vector<RenderFrameData::Tile> tiles;
        for (const RenderFrameData::Tile& tile : frame.tiles) {
            if (tile.model == platformModel) {
                tiles.push_back(tile);
            }
        }
        return tiles;
    };

    GameState start = rules::initialState(puzzleBoard);
    start.players[0].cell = { 4, 0, 1 };
    GameplayPresentation presentation;
    presentation.resetEntities(start);
    CHECK(presentation.elevators().size() == 1);
    const RenderFrameData idleFrame = RenderFrameBuilder::buildGameplay({
        .manifest = manifest,
        .puzzle = puzzleBoard,
        .state = start,
        .moving = false,
        .projectedState = start,
        .presentation = presentation,
        .settings = {},
    });
    // The lift sits on the floor and is drawn only once.
    const std::vector<RenderFrameData::Tile> idlePlatforms =
        platformTiles(idleFrame);
    CHECK(idlePlatforms.size() == 1);
    CHECK(std::ranges::count_if(idleFrame.tiles, [&](const auto& tile) {
        return tile.cell == GridPosition3 { 4, 0, 3 } && !tile.pickable &&
            xyz(tile.color) == elevatorColor;
    }) == 8);
    if (!idlePlatforms.empty()) {
        const RenderFrameData::Tile& platform = idlePlatforms.front();
        CHECK(near(platform.baseElevation, 1.0f));
        CHECK(near(platform.height, config::elevatorPlatformHeight));
        CHECK(near(platform.position.x, 4.0f));
        CHECK(near(platform.size.x, 1.0f));
        CHECK(platform.cell == (GridPosition3 { 4, 0, 1 }));
        CHECK(platform.effect == RenderSurfaceEffect::PlateEnergy);
        CHECK(xyz(platform.color) == elevatorColor);
    }

    const GameState arrived = rules::activate(puzzleBoard, start).value_or(start);
    CHECK(arrived.elevators[0].cell == (GridPosition3 { 4, 0, 3 }));
    CHECK(arrived.players[0].cell == (GridPosition3 { 4, 0, 3 }));
    GameplaySession::Action action {
        .before = start,
        .after = arrived,
        .durationSeconds = 0.0f,
    };
    action.presentation = presentation.buildActionPresentation(action, &puzzleBoard, nullptr, 1.0f);
    const EntityTarget elevatorTarget {
        EntityKind::Elevator,
        resolvedEntityId(EntityKind::Elevator, invalidEntityId, 0),
    };
    CHECK(std::ranges::any_of(action.presentation.motions,
        [&](const ActionMotionTrack& track) {
            return track.target == elevatorTarget &&
                near(track.from.z, 1.0f) && near(track.to.z, 3.0f);
        }));
    // The platform climbs two layers at 0.6 steps per layer, carrying the hero.
    CHECK(near(action.presentation.durationSeconds,
        2.0f * config::elevatorSecondsPerLayerPerStep));
    const auto platformTopAt = [&](float seconds) {
        presentation.seekAction(action, seconds);
        const RenderFrameData frame = RenderFrameBuilder::buildGameplay({
            .manifest = manifest,
            .puzzle = puzzleBoard,
            .state = start,
            .moving = true,
            .projectedState = arrived,
            .presentation = presentation,
            .settings = {},
        });
        const std::vector<RenderFrameData::Tile> platforms =
            platformTiles(frame);
        CHECK(platforms.size() == 1);
        return platforms.empty()
            ? -1.0f
            : platforms.front().baseElevation + platforms.front().height;
    };
    presentation.beginAction(action, action.before);
    CHECK(near(platformTopAt(0.0f), 1.0f + config::elevatorPlatformHeight));
    const float ridingTop = platformTopAt(config::elevatorSecondsPerLayerPerStep);
    CHECK(presentation.elevators()[0].moving);
    CHECK(near(ridingTop, 2.0f + config::elevatorPlatformHeight));
    // The rider stands on the platform the whole way up.
    CHECK(near(presentation.players()[0].motion.renderPosition.x, 4.0f));
    CHECK(near(presentation.players()[0].motion.renderPosition.z + config::elevatorPlatformHeight, ridingTop));

    GameplayPresentation settled;
    settled.resetEntities(arrived);
    const RenderFrameData arrivedFrame = RenderFrameBuilder::buildGameplay({
        .manifest = manifest,
        .puzzle = puzzleBoard,
        .state = arrived,
        .moving = false,
        .projectedState = arrived,
        .presentation = settled,
        .settings = {},
    });
    const std::vector<RenderFrameData::Tile> arrivedPlatforms =
        platformTiles(arrivedFrame);
    CHECK(arrivedPlatforms.size() == 1 &&
        near(arrivedPlatforms.front().baseElevation, 3.0f));

    // The editor draws the platform flush on its own layer and a dithered,
    // unpickable platform at each other stop.
    PuzzleEditor editor;
    editor.newDocument(4, 2, false);
    editor.setActiveLinkColor(elevatorColor);
    CHECK(editor.setCell({ 1, 0, 1 }, TileType::PressurePlate));
    CHECK(editor.setCell({ 2, 0, 0 }, TileType::Elevator));
    CHECK(editor.setCell({ 3, 1, 2 }, TileType::Wall));
    CHECK(editor.setElevatorLevels(0, { 0, 2 }));
    const RenderFrameData editorFrame = RenderFrameBuilder::buildEditor({
        .manifest = manifest,
        .editor = editor,
        .settings = {},
    });
    const std::vector<RenderFrameData::Tile> editorPlatforms =
        platformTiles(editorFrame);
    const auto authored = std::ranges::find_if(editorPlatforms,
        [](const RenderFrameData::Tile& tile) { return !tile.isEditorPreview; });
    const auto ghost = std::ranges::find_if(editorPlatforms,
        [](const RenderFrameData::Tile& tile) { return tile.isEditorPreview; });
    CHECK(authored != editorPlatforms.end() &&
        near(authored->baseElevation, 0.0f));
    CHECK(ghost != editorPlatforms.end() &&
        near(ghost->baseElevation, 2.0f) && !ghost->pickable);

    CHECK(editor.setCell({ 3, 0, 0 }, TileType::Elevator));
    CHECK(editor.setElevatorLevels(1, { 0, 2 }));
    editor.setActiveLayer(2);
    editor.setLayerLocked(true);
    const std::array pendingStops { 1, 0 };
    const auto preview = RenderFrameBuilder::buildEditor({
        .manifest = manifest, .editor = editor, .settings = {}, .showDebugView = true,
        .elevatorRoutePreview = RenderFrameBuilder::EditorInput::ElevatorRoutePreview {
            { 2, 0, 0 }, pendingStops },
    });
    std::vector<GridPosition3> ghostCells;
    for (const auto& tile : platformTiles(preview)) {
        if (tile.isEditorPreview) ghostCells.push_back(tile.cell);
    }
    CHECK((ghostCells == std::vector<GridPosition3> { { 2, 0, 1 }, { 3, 0, 2 } }));
    CHECK(std::ranges::any_of(preview.debugItemLinks, [](const auto& link) {
        return link.style == RenderFrameData::DebugItemLink::Style::BidirectionalArrows &&
            link.from == Vec3 { 2.5f, 0.5f, 1.0f + config::elevatorPlatformHeight } &&
            near(link.to.z, config::elevatorPlatformHeight);
    }));
    CHECK((editor.elevators()[0].levels == std::vector<int> { 0, 2 }));
    CHECK(editor.layerLocked() && editor.activeLayer() == 2);
}

void testMinecartRendersOnItsStopAndCarriesItsRider()
{
    TEST("minecartRendersOnItsStopAndCarriesItsRider");
    const Vec3 cartColor { 0.85f, 0.3f, 0.15f };
    const Puzzle puzzleBoard = Puzzle::loadFromDefinition({
        .layers = {
            { "....." },
            { "CPM-_" },
            { "  R  " },
        },
        .plates = {
            { .cell = { 2, 0, 1 }, .tile = TileType::RailStopEastWest },
        },
        .minecarts = { Puzzle::Minecart {
            .cell = { 2, 0, 1 },
            .pressurePlates = { { 1, 0, 1 } },
            .color = cartColor,
            .initialDirection = 1,
        } },
        .character = CharacterType::Rogue,
    }, "minecart presentation");
    const AssetManifest& manifest = testManifest();
    const RenderModel cartModel = manifest.modelForTile(TileType::Minecart);
    const RenderModel stopModel =
        manifest.modelForTile(TileType::RailStopEastWest);

    const GameState start = rules::initialState(puzzleBoard);
    GameplayPresentation presentation;
    presentation.resetEntities(start);
    CHECK(presentation.minecarts().size() == 1);
    const RenderFrameData idleFrame = RenderFrameBuilder::buildGameplay({
        .manifest = manifest,
        .puzzle = puzzleBoard,
        .state = start,
        .moving = false,
        .projectedState = start,
        .presentation = presentation,
        .settings = {},
    });
    CHECK(std::ranges::count_if(idleFrame.tiles,
        [&](const RenderFrameData::Tile& tile) {
            return tile.model == cartModel &&
                tile.cell == GridPosition3 { 2, 0, 1 };
        }) == 1);
    const auto coveredStop = std::ranges::find_if(idleFrame.tiles,
        [&](const RenderFrameData::Tile& tile) {
            return tile.model == stopModel &&
                tile.cell == GridPosition3 { 2, 0, 1 };
        });
    CHECK(coveredStop != idleFrame.tiles.end());
    if (coveredStop != idleFrame.tiles.end()) {
        // The covered stop must keep the same east-west orientation it had
        // in the editor when gameplay begins.
        CHECK(coveredStop->modelRotationQuarterTurns == 1);
    }

    const GameState arrived =
        rules::step(puzzleBoard, start, MoveDirection::Right);
    CHECK(arrived.minecarts[0].cell == (GridPosition3 { 4, 0, 1 }));
    CHECK(arrived.movables[0].cell == (GridPosition3 { 4, 0, 2 }));
    GameplaySession::Action action {
        .before = start,
        .after = arrived,
        .durationSeconds = 1.0f,
        .facingDirection = MoveDirection::Right,
    };
    action.presentation = presentation.buildActionPresentation(action, &puzzleBoard);
    const EntityTarget cartTarget {
        EntityKind::Minecart,
        resolvedEntityId(EntityKind::Minecart, invalidEntityId, 0),
    };
    CHECK(std::ranges::any_of(action.presentation.motions,
        [&](const ActionMotionTrack& track) {
            return track.target == cartTarget &&
                near(track.from.x, 2.0f) && near(track.to.x, 3.0f);
        }));
    CHECK(std::ranges::any_of(action.presentation.motions,
        [&](const ActionMotionTrack& track) {
            return track.target == cartTarget &&
                near(track.from.x, 3.0f) && near(track.to.x, 4.0f);
        }));
    CHECK(near(action.presentation.durationSeconds,
        1.0f + 2.0f * config::elevatorSecondsPerLayerPerStep));

    presentation.beginAction(action, action.before);
    presentation.seekAction(
        action,
        1.0f + config::elevatorSecondsPerLayerPerStep);
    CHECK(presentation.minecarts()[0].moving);
    CHECK(near(presentation.minecarts()[0].renderPosition.x, 3.0f));
    CHECK(near(presentation.movables()[0].renderPosition.x, 3.0f));
    CHECK(near(presentation.movables()[0].renderPosition.z, 2.0f));

    const RenderFrameData movingFrame = RenderFrameBuilder::buildGameplay({
        .manifest = manifest,
        .puzzle = puzzleBoard,
        .state = start,
        .moving = true,
        .projectedState = arrived,
        .presentation = presentation,
        .settings = {},
    });
    const auto movingCart = std::ranges::find_if(
        movingFrame.tiles,
        [&](const RenderFrameData::Tile& tile) {
            return tile.model == cartModel;
        });
    CHECK(movingCart != movingFrame.tiles.end());
    if (movingCart != movingFrame.tiles.end()) {
        CHECK(near(movingCart->position.x, 3.0f));
        CHECK(movingCart->color.x > movingCart->color.y);
    }

    // On a bend, the timeline follows each rail cell instead of cutting
    // diagonally from one stop to the next.
    const Puzzle cornerPuzzle = Puzzle::loadFromDefinition({
        .layers = {
            { "....", "....", "...." },
            { "6M7C", "| !P", "5_8." },
        },
        .plates = {
            { .cell = { 1, 0, 1 }, .tile = TileType::RailStopEastWest },
        },
        .minecarts = { Puzzle::Minecart {
            .cell = { 1, 0, 1 },
            .pressurePlates = { { 3, 1, 1 } },
            .initialDirection = 1,
        } },
        .character = CharacterType::Rogue,
    }, "corner minecart presentation");
    const GameState cornerStart = rules::initialState(cornerPuzzle);
    const GameState cornerEnd =
        rules::step(cornerPuzzle, cornerStart, MoveDirection::Down);
    GameplaySession::Action cornerAction {
        .before = cornerStart,
        .after = cornerEnd,
        .durationSeconds = 1.0f,
        .facingDirection = MoveDirection::Down,
    };
    cornerAction.presentation =
        presentation.buildActionPresentation(cornerAction, &cornerPuzzle);
    std::vector<ActionMotionTrack> cornerTracks;
    for (const ActionMotionTrack& track : cornerAction.presentation.motions) {
        if (track.target == cartTarget) {
            cornerTracks.push_back(track);
        }
    }
    CHECK(cornerTracks.size() == 2);
    if (cornerTracks.size() == 2) {
        CHECK(near(cornerTracks[0].from.x, 1.0f) &&
            near(cornerTracks[0].from.y, 0.0f) &&
            near(cornerTracks[0].to.x, 2.0f) &&
            near(cornerTracks[0].to.y, 0.0f));
        CHECK(near(cornerTracks[1].from.x, 2.0f) &&
            near(cornerTracks[1].from.y, 0.0f) &&
            near(cornerTracks[1].to.x, 2.0f) &&
            near(cornerTracks[1].to.y, 1.0f));
    }
    GameplayPresentation cornerPresentation;
    cornerPresentation.resetEntities(cornerStart);
    cornerPresentation.beginAction(cornerAction, cornerAction.before);
    cornerPresentation.seekAction(
        cornerAction,
        1.0f + 1.5f * config::elevatorSecondsPerLayerPerStep);
    const RenderFrameData cornerFrame = RenderFrameBuilder::buildGameplay({
        .manifest = manifest,
        .puzzle = cornerPuzzle,
        .state = cornerStart,
        .moving = true,
        .projectedState = cornerEnd,
        .presentation = cornerPresentation,
        .settings = {},
    });
    const auto cornerCart = std::ranges::find_if(
        cornerFrame.tiles,
        [&](const RenderFrameData::Tile& tile) {
            return tile.model == cartModel;
        });
    CHECK(cornerCart != cornerFrame.tiles.end());
    if (cornerCart != cornerFrame.tiles.end()) {
        CHECK(near(cornerCart->position.x, 2.0f));
        CHECK(cornerCart->position.y > 0.0f && cornerCart->position.y < 1.0f);
        CHECK(cornerCart->modelRotationQuarterTurns == 0);
    }
}

void testTurnedHeroFacesItsNewDirectionSmoothly()
{
    TEST("turnedHeroFacesItsNewDirectionSmoothly");
    GameState before;
    before.players.push_back({ .id = 1, .cell = { 1, 1, 1 } });
    GameState after = before;
    after.players[0].quarterTurns = 1;
    GameplayPresentation presentation;
    presentation.resetEntities(before);
    const uint32_t facingBefore = presentation.players()[0].facingQuarterTurns;
    GameplaySession::Action action {
        .before = before,
        .after = after,
        .durationSeconds = 1.0f,
    };
    action.presentation = presentation.buildActionPresentation(action);
    presentation.beginAction(action, before);
    CHECK(presentation.players()[0].facingQuarterTurns ==
        (facingBefore + 1) % 4);

    GameplaySession::Action undo = plans::inverted(action);
    undo.presentation = presentation.buildActionPresentation(undo);
    presentation.beginAction(undo, after);
    CHECK(presentation.players()[0].facingQuarterTurns == facingBefore);
}

void testMirrorOnPlatesDrawsPlateAndTurns()
{
    TEST("mirrorOnPlatesDrawsPlateAndTurns");
    const Vec3 gateColor { 0.2f, 0.8f, 0.4f };
    const Puzzle puzzleBoard = Puzzle::loadFromDefinition({
        .layers = {
            { "......" },
            { "PC 1G1" },
        },
        .gates = { Puzzle::Gate {
            .cell = { 4, 0, 1 },
            .pressurePlates = { { 3, 0, 1 } },
            .color = gateColor,
        } },
        .rotators = { Puzzle::Rotator {
            .cell = { 5, 0, 1 },
            .pressurePlates = { { 0, 0, 1 } },
        } },
        .plates = {
            Puzzle::Plate { .cell = { 3, 0, 1 }, .tile = TileType::PressurePlate },
            Puzzle::Plate { .cell = { 5, 0, 1 }, .tile = TileType::RotatorClockwise },
        },
    }, "mirrors on plates");
    const AssetManifest& manifest = testManifest();
    const GameState idle = rules::initialState(puzzleBoard);
    GameplayPresentation presentation;
    presentation.resetEntities(idle);
    const RenderFrameData idleFrame = RenderFrameBuilder::buildGameplay({
        .manifest = manifest,
        .puzzle = puzzleBoard,
        .state = idle,
        .moving = false,
        .projectedState = idle,
        .presentation = presentation,
        .settings = {},
    });
    const auto tileAt = [](const RenderFrameData& frame, GridPosition3 cell, RenderModel model) {
        return std::ranges::find_if(frame.tiles, [&](const RenderFrameData::Tile& tile) {
            return tile.cell == cell && tile.model == model;
        });
    };
    // The pressure plate under the mirror is drawn, pressed, in its gate's
    // color; the rotator under the other mirror draws its gear.
    const auto coveredPlate = tileAt(
        idleFrame, { 3, 0, 1 }, manifest.modelForTile(TileType::PressurePlate));
    CHECK(coveredPlate != idleFrame.tiles.end() &&
        near(coveredPlate->color.y, gateColor.y));
    CHECK(tileAt(idleFrame, { 3, 0, 1 }, manifest.modelForTile(
        TileType::MagicMirrorNorthWest)) != idleFrame.tiles.end());
    CHECK(tileAt(idleFrame, { 5, 0, 1 }, manifest.modelIdByName("RotatorGear")) !=
        idleFrame.tiles.end());

    // Pressing the rotator's plate turns the mirror on it: mid-action the
    // mirror is part-way round, and afterwards it faces the next corner.
    const GameState pressed = rules::step(puzzleBoard, idle, MoveDirection::Left);
    CHECK(rules::mirrorQuarterTurnsAt(pressed, { 5, 0, 1 }) == 1);
    GameplaySession::Action action {
        .before = idle,
        .after = pressed,
        .durationSeconds = 1.0f,
        .facingDirection = MoveDirection::Left,
    };
    action.presentation = presentation.buildActionPresentation(action);
    presentation.beginAction(action, action.before);
    presentation.seekAction(action, 0.5f);
    const RenderFrameData turningFrame = RenderFrameBuilder::buildGameplay({
        .manifest = manifest,
        .puzzle = puzzleBoard,
        .state = idle,
        .moving = true,
        .projectedState = pressed,
        .presentation = presentation,
        .settings = {},
    });
    const RenderModel mirrorModel =
        manifest.modelForTile(TileType::MagicMirrorNorthWest);
    const auto idleMirror = tileAt(idleFrame, { 5, 0, 1 }, mirrorModel);
    const auto turningMirror = tileAt(turningFrame, { 5, 0, 1 }, mirrorModel);
    const auto untouchedMirror = tileAt(turningFrame, { 3, 0, 1 }, mirrorModel);
    CHECK(idleMirror != idleFrame.tiles.end() &&
        turningMirror != turningFrame.tiles.end() &&
        untouchedMirror != turningFrame.tiles.end());
    if (idleMirror != idleFrame.tiles.end() &&
        turningMirror != turningFrame.tiles.end() &&
        untouchedMirror != turningFrame.tiles.end()) {
        CHECK(turningMirror->modelRotationOffsetRadians >
            idleMirror->modelRotationOffsetRadians + 0.1f);
        CHECK(near(untouchedMirror->modelRotationOffsetRadians,
            idleMirror->modelRotationOffsetRadians));
    }
    const auto turningGear = tileAt(
        turningFrame, { 5, 0, 1 }, manifest.modelIdByName("RotatorGear"));
    CHECK(turningGear != turningFrame.tiles.end() &&
        turningGear->modelRotationOffsetRadians > 0.1f);

    GameplayPresentation settled;
    settled.resetEntities(pressed);
    const RenderFrameData pressedFrame = RenderFrameBuilder::buildGameplay({
        .manifest = manifest,
        .puzzle = puzzleBoard,
        .state = pressed,
        .moving = false,
        .projectedState = pressed,
        .presentation = settled,
        .settings = {},
    });
    const auto turnedMirror = tileAt(pressedFrame, { 5, 0, 1 }, mirrorModel);
    CHECK(turnedMirror != pressedFrame.tiles.end() &&
        turnedMirror->modelRotationQuarterTurns ==
            *tileTypeQuarterTurns(TileType::MagicMirrorNorthEast));
}

void testGameplayEndsStayActiveAcrossPressurePlateChanges()
{
    TEST("gameplayEndsStayActiveAcrossPressurePlateChanges");
    const Puzzle puzzleBoard = Puzzle::loadFromDefinition({
        .layers = { { "......" }, { "CPE R " } },
        .plates = { { .cell = { 4, 0, 1 }, .tile = TileType::End } },
    }, "active end presentation");
    const AssetManifest& manifest = testManifest();
    for (const bool plateOccupied : { false, true }) {
        GameState state = rules::initialState(puzzleBoard);
        if (plateOccupied) {
            state.players[0].cell = { 1, 0, 1 };
        }
        CHECK(rules::isPressurePlateActive(puzzleBoard, state, { 1, 0, 1 }) ==
            plateOccupied);
        GameplayPresentation presentation;
        presentation.resetEntities(state);
        const RenderFrameData frame = RenderFrameBuilder::buildGameplay({
            .manifest = manifest,
            .puzzle = puzzleBoard,
            .state = state,
            .moving = false,
            .projectedState = state,
            .presentation = presentation,
            .settings = {},
        });
        // Both the uncovered End and the one beneath the rock keep their
        // normal color and energy effect, regardless of plate occupancy.
        for (const GridPosition3 cell :
             { GridPosition3 { 2, 0, 1 }, GridPosition3 { 4, 0, 1 } }) {
            const auto end = std::ranges::find_if(frame.tiles, [&](const auto& tile) {
                return tile.cell == cell && !tile.pickOnly &&
                    near(tile.height, config::surfaceEntityHeight);
            });
            CHECK(end != frame.tiles.end());
            if (end != frame.tiles.end()) {
                CHECK(end->color == tileColor(TileType::End));
                CHECK(end->effect == RenderSurfaceEffect::PlateEnergy);
            }
        }
    }
}

void testFencePreviewsAndGameplayShareEdges()
{
    TEST("Fence pick volumes follow the same edges as gameplay and preserve the plate");
    constexpr GridPosition3 cell { 1, 1, 1 };
    Puzzle::Definition definition {
        .layers = { { "...", "...", "..." }, { "Q  ", " E ", "   " } },
        .tileRotations = { { cell, 3 } },
        .fences = { { cell, TileType::FenceNorth }, { cell, TileType::FenceEast } },
    };
    const auto& manifest = testManifest();
    const auto model = manifest.modelIdByName("EdgeFence");
    PuzzleEditor editor;
    editor.loadDraft(definition);
    editor.setLayerLocked(false);
    editor.setSelectedTile(TileType::FenceWest);
    const auto frame = RenderFrameBuilder::buildEditor({
        .manifest = manifest, .editor = editor, .settings = {}, .hoverCell = cell,
    });
    CHECK(std::ranges::count(frame.tiles, model, &RenderFrameData::Tile::model) == 3);
    for (const auto& tile : frame.tiles) {
        if (tile.model != model) continue;
        CHECK(tile.cell == cell);
        CHECK(tile.isEditorPreview == (tile.modelRotationQuarterTurns == 3));
        CHECK(tile.modelRotationQuarterTurns != 2);
        CHECK(near(tile.size.x * tile.size.y, 0.10f));
        CHECK(!tile.showGrid && tile.pickable);
    }
    const auto erasing = RenderFrameBuilder::buildEditor({
        .manifest = manifest, .editor = editor, .settings = {},
        .hoverCell = GridPosition3 { 2, 1, 1 }, .deleting = true,
    });
    CHECK(std::ranges::count_if(erasing.tiles, [&](const auto& tile) {
        return tile.model == model && tile.isEditorPreview && tile.modelRotationQuarterTurns == 1;
    }) == 1);
    const auto puzzle = Puzzle::loadFromDefinition(definition, "edge rendering");
    const auto state = rules::initialState(puzzle);
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    const auto play = RenderFrameBuilder::buildGameplay({
        .manifest = manifest, .puzzle = puzzle, .state = state, .projectedState = state,
        .presentation = presentation, .settings = {},
    });
    CHECK(std::ranges::count(play.tiles, model, &RenderFrameData::Tile::model) == 2);
    for (const auto& tile : play.tiles) {
        if (tile.model != model) continue;
        CHECK(near(tile.baseElevation, 1.0f));
        CHECK(std::ranges::find(frame.tiles, tile) != frame.tiles.end());
    }
    CHECK(std::ranges::any_of(play.tiles, [&](const auto& tile) {
        return tile.cell == cell && tile.effect == RenderSurfaceEffect::PlateEnergy;
    }));
}

void testEditorDrawsPlatesBeneathTheirOccupants()
{
    TEST("editorDrawsPlatesBeneathTheirOccupants");
    PuzzleEditor editor;
    editor.newDocument(4, 2, false);
    CHECK(editor.setCell({ 1, 0, 1 }, TileType::End));
    CHECK(editor.setCell({ 1, 0, 1 }, TileType::Rock));
    const AssetManifest& manifest = testManifest();
    const RenderFrameData frame = RenderFrameBuilder::buildEditor({
        .manifest = manifest,
        .editor = editor,
        .settings = {},
    });
    const auto rock = std::ranges::find_if(frame.tiles, [&](const RenderFrameData::Tile& tile) {
        return tile.cell == GridPosition3 { 1, 0, 1 } &&
            tile.model == manifest.modelForTile(TileType::Rock) && !tile.pickOnly;
    });
    const auto end = std::ranges::find_if(frame.tiles, [&](const RenderFrameData::Tile& tile) {
        return tile.cell == GridPosition3 { 1, 0, 1 } &&
            tile.model == manifest.modelForTile(TileType::End) &&
            near(tile.height, config::surfaceEntityHeight);
    });
    CHECK(rock != frame.tiles.end() && rock->pickable);
    CHECK(end != frame.tiles.end() && !end->pickable);
    CHECK(end != frame.tiles.end() && end->effect == RenderSurfaceEffect::PlateEnergy);
}

void testEditorLinkColorPreviewTintsSceneByGroupAndScope()
{
    TEST("editorLinkColorPreviewTintsSceneByGroupAndScope");
    using Preview = RenderFrameBuilder::EditorInput::LinkColorPreview;
    using Kind = Preview::Kind;
    using Effect = RenderSurfaceEffect;
    constexpr Vec3 original { 0.2f, 0.6f, 0.9f };
    constexpr Vec3 previewColor { 0.8f, 0.25f, 0.4f };
    constexpr Vec3 otherColor { 0.4f, 0.8f, 0.25f };
    constexpr GridPosition3 coveredPlate { 0, 1, 1 };
    constexpr GridPosition3 linkedRock { 1, 1, 1 };
    constexpr GridPosition3 gate { 2, 1, 1 };
    constexpr GridPosition3 otherGate { 3, 1, 1 };
    constexpr GridPosition3 rotator { 4, 1, 1 };
    constexpr uint32_t selectedScope = 9;
    constexpr uint32_t otherScope = 3;
    constexpr std::array portalCells {
        GridPosition3 { 5, 0, 1 }, GridPosition3 { 5, 1, 1 },
        GridPosition3 { 8, 0, 1 }, GridPosition3 { 8, 1, 1 },
    };
    Puzzle::Definition definition {
        .layers = { { ".........", "........." }, { "C        ", "         " } },
        .gates = {
            { .cell = gate, .pressurePlates = { coveredPlate }, .color = original },
            { .cell = otherGate, .color = otherColor },
        },
        .rotators = {
            { .cell = rotator, .pressurePlates = { coveredPlate }, .color = original },
        },
        .plates = { { .cell = coveredPlate, .tile = TileType::PressurePlate } },
        .objectLinks = {
            { .cell = coveredPlate, .color = original },
            { .cell = linkedRock, .color = original },
        },
        .portals = {
            { .cell = portalCells[0], .color = original, .scope = selectedScope },
            { .cell = portalCells[1], .color = original, .scope = selectedScope },
            { .cell = portalCells[2], .color = original, .scope = otherScope },
            { .cell = portalCells[3], .color = original, .scope = otherScope },
        },
        .linkColors = { { .cell = coveredPlate, .color = original } },
    };
    const auto setTile = [&](GridPosition3 cell, TileType tile) {
        definition.layers[1][static_cast<std::size_t>(cell.y)]
            [static_cast<std::size_t>(cell.x)] = tileTypeToChar(tile);
    };
    for (auto cell : { coveredPlate, linkedRock }) setTile(cell, TileType::Rock);
    for (auto cell : { gate, otherGate }) setTile(cell, TileType::Gate);
    setTile(rotator, TileType::RotatorClockwise);
    for (auto cell : portalCells) setTile(cell, TileType::PortalEast);

    PuzzleEditor editor;
    editor.enableExplicitLinkEditing();
    editor.loadDraft(std::move(definition));
    editor.setLayerLocked(false);
    const auto saved = editor.documentDefinition();
    const AssetManifest& manifest = testManifest();
    const auto checkFrame = [&](std::optional<Preview> preview, Vec3 deviceColor, Vec3 objectColor, Vec3 portalColor) {
        const auto frame = RenderFrameBuilder::buildEditor({
            .manifest = manifest, .editor = editor, .settings = {},
            .allowBoardExpansion = false, .linkColorPreview = preview,
        });
        const auto checkTiles = [&](GridPosition3 cell, Effect effect, Vec3 color) {
            const auto matching = [&](const auto& tile) {
                return tile.cell == cell && tile.effect == effect && !tile.pickOnly;
            };
            CHECK(std::ranges::any_of(frame.tiles, matching));
            for (const auto& tile : frame.tiles | std::views::filter(matching)) {
                CHECK(xyz(tile.color) == color);
            }
        };
        checkTiles(coveredPlate, Effect::PlateEnergy, deviceColor);
        checkTiles(coveredPlate, Effect::LinkedObjectAura, objectColor);
        checkTiles(linkedRock, Effect::LinkedObjectAura, objectColor);
        checkTiles(gate, Effect::GateEnergy, deviceColor);
        checkTiles(otherGate, Effect::GateEnergy, otherColor);
        checkTiles(rotator, Effect::PlateEnergy, deviceColor);

        const auto gateSpark = [](const auto& particle) {
            return particle.position.x > 2.0f && particle.position.x < 3.0f;
        };
        CHECK(std::ranges::any_of(frame.particles, gateSpark));
        for (const auto& particle : frame.particles | std::views::filter(gateSpark)) {
            CHECK(xyz(particle.color) == deviceColor);
        }
        CHECK(std::ranges::count(frame.isoFaces, Effect::PortalEnergy, &RenderFrameData::IsoFace::effect) == 4);
        for (const auto& face : frame.isoFaces) {
            if (face.effect == Effect::PortalEnergy || face.effect == Effect::PortalBeam) {
                CHECK(xyz(face.color) == (face.vertices[0].x < 7.0f ? portalColor : original));
            }
        }
        CHECK(editor.documentDefinition() == saved);
    };
    checkFrame(std::nullopt, original, original, original);
    checkFrame(Preview { Kind::Device, original, previewColor }, previewColor, original, original);
    checkFrame(Preview { Kind::Object, original, previewColor }, original, previewColor, original);
    checkFrame(Preview { Kind::Portal, original, previewColor, selectedScope }, original, original, previewColor);
    checkFrame(std::nullopt, original, original, original);
    CHECK(!editor.canUndo());
}

void testEditorOccludedEntityVisualization()
{
    TEST("editorOccludedEntityVisualization");
    PuzzleEditor editor;
    editor.newDocument(3, 2, false);
    editor.addLayerAbove();
    editor.setLayerLocked(false);
    const GridPosition3 end { 0, 0, 1 };
    const GridPosition3 wall { 1, 0, 1 };
    CHECK(editor.setCell(end, TileType::End));
    CHECK(editor.setCell(end, TileType::Knight));
    CHECK(editor.setCell(wall, TileType::Ground));

    const auto build = [&](bool enabled) {
        return RenderFrameBuilder::buildEditor({
            .manifest = testManifest(), .editor = editor, .settings = {},
            .showDebugView = enabled,
        });
    };
    const auto disabled = build(false);
    const auto enabled = build(true);
    CHECK(disabled.occludedPieces == RenderFrameData::OccludedPieces::Outlined);
    CHECK(enabled.occludedPieces == RenderFrameData::OccludedPieces::Highlighted);
    CHECK(std::ranges::equal(disabled.tiles, enabled.tiles));
    CHECK(std::ranges::count_if(enabled.tiles, [&](const auto& tile) {
        return tile.cell == end && tile.interactionOutline;
    }) == 2);
    CHECK(std::ranges::none_of(enabled.tiles, [&](const auto& tile) {
        return tile.cell == wall && tile.interactionOutline;
    }));

    editor.setActiveLayer(2);
    editor.setLayerLocked(true);
    CHECK(std::ranges::none_of(build(true).tiles, [&](const auto& tile) {
        return tile.cell == end;
    }));
}

void testEditorLinkedItemVisualization()
{
    TEST("editorLinkedItemVisualization");
    PuzzleEditor editor;
    editor.newDocument(6, 2, false);
    editor.addLayerAbove();
    editor.setLayerLocked(false);
    const Vec3 color { 0.2f, 0.6f, 0.9f };
    const Vec3 otherColor { 0.9f, 0.3f, 0.1f };
    editor.setActiveLinkColor(color);
    CHECK(editor.setCell({ 0, 0, 1 }, TileType::PressurePlate));
    CHECK(editor.setCell({ 0, 0, 1 }, TileType::Rock));
    CHECK(editor.setCell({ 1, 0, 1 }, TileType::PressurePlate));
    CHECK(editor.setCell({ 2, 0, 1 }, TileType::Gate));
    CHECK(editor.setCell({ 3, 0, 1 }, TileType::RotatorClockwise));
    CHECK(editor.setCell({ 3, 0, 1 }, TileType::Rock));
    CHECK(editor.setCell({ 4, 0, 1 }, TileType::LockPlate));
    CHECK(editor.setCell({ 0, 1, 1 }, TileType::Rock));
    CHECK(editor.setCell({ 1, 1, 1 }, TileType::Rock));
    CHECK(editor.setLinkColor({ 0, 1, 1 }, color));
    CHECK(editor.setLinkColor({ 1, 1, 1 }, color));
    editor.setActiveLinkColor(otherColor);
    CHECK(editor.setCell({ 4, 1, 1 }, TileType::Gate));
    CHECK(editor.setCell({ 5, 1, 1 }, TileType::PressurePlate));
    CHECK(editor.setLinkColor({ 5, 1, 1 }, { 0.3f, 0.9f, 0.3f }));

    const AssetManifest& manifest = testManifest();
    const auto build = [&](bool enabled) {
        return RenderFrameBuilder::buildEditor({
            .manifest = manifest, .editor = editor, .settings = {},
            .showDebugView = enabled,
        });
    };
    const auto disabled = build(false);
    CHECK(disabled.debugItemOutlines.empty());
    CHECK(disabled.debugItemLinks.empty());
    const auto enabled = build(true);
    CHECK(std::ranges::equal(disabled.tiles, enabled.tiles));
    CHECK(enabled.debugItemOutlines.size() == 7);
    CHECK(enabled.debugItemLinks.size() == 7);
    for (const auto& outline : enabled.debugItemOutlines) {
        CHECK(linkColors::same(xyz(outline.color), color));
        CHECK(!outline.pickable && !outline.affectsCameraFit);
    }
    const auto covered = std::ranges::find(
        enabled.debugItemOutlines, GridPosition3 { 0, 0, 1 },
        &RenderFrameData::Tile::cell);
    CHECK(covered != enabled.debugItemOutlines.end());
    CHECK(covered->model == manifest.modelForTile(TileType::PressurePlate));
    const auto rotator = std::ranges::find(
        enabled.debugItemOutlines, GridPosition3 { 3, 0, 1 },
        &RenderFrameData::Tile::cell);
    CHECK(rotator != enabled.debugItemOutlines.end());
    CHECK(rotator->model == manifest.modelForTile(TileType::RotatorClockwise));
    CHECK(std::ranges::count_if(enabled.debugItemLinks, [](const auto& link) {
        return link.to.z > 2.5f;
    }) == 0);
    const auto gate = std::ranges::find(
        enabled.debugItemOutlines, GridPosition3 { 2, 0, 1 },
        &RenderFrameData::Tile::cell);
    CHECK(gate != enabled.debugItemOutlines.end());
    CHECK(near(gate->height, 1.0f));
    CHECK(std::ranges::count_if(enabled.debugItemLinks, [](const auto& link) {
        return near(link.to.x, 2.5f) && near(link.to.y, 0.5f) && near(link.to.z, 2.0f);
    }) == 2);
    for (const auto& link : enabled.debugItemLinks) {
        CHECK(linkColors::same(xyz(link.color), color));
        for (Vec3 endpoint : { link.from, link.to }) {
            CHECK(std::ranges::any_of(enabled.debugItemOutlines, [&](const auto& outline) {
                return near(endpoint.x, outline.position.x + outline.size.x * 0.5f) &&
                    near(endpoint.y, outline.position.y + outline.size.y * 0.5f) &&
                    near(endpoint.z, outline.baseElevation + outline.height);
            }));
        }
    }
    IsoScenePreparer preparer;
    PreparedRenderScene scene;
    preparer.prepare(enabled, { 1280.0f, 720.0f }, scene);
    CHECK(scene.hasTranslucentContent);
    const auto picks = scene.pickFaceIndices.size();
    preparer.prepare(disabled, { 1280.0f, 720.0f }, scene);
    CHECK(scene.pickFaceIndices.size() == picks);

    FrameArena arena("linked item visualization test", renderFrameArenaBytes());
    const auto arenaFrame = RenderFrameBuilder::buildEditor({
        .manifest = manifest, .editor = editor, .settings = {},
        .showDebugView = true,
    }, arena);
    CHECK(std::ranges::equal(arenaFrame.debugItemLinks, enabled.debugItemLinks,
        [](const auto& left, const auto& right) {
            return left.from == right.from && left.to == right.to && left.color == right.color;
        }));
    editor.setActiveLayer(1);
    editor.setLayerLocked(true);
    CHECK(build(true).debugItemLinks.size() == 7);
    editor.setLayerLocked(false);
    CHECK(editor.setLinkColor({ 2, 0, 1 }, otherColor));
    CHECK(build(true).debugItemLinks.size() == 5);
}

void testEditorDebugCoordinateLabels()
{
    TEST("editorDebugCoordinateLabels");
    PuzzleEditor editor;
    editor.newDocument(8, 3, false);
    editor.addLayerAbove();
    editor.setLayerLocked(false);
    CHECK(editor.setCell({ 0, 0, 1 }, TileType::Gate));
    CHECK(editor.setCell({ 1, 0, 1 }, TileType::PressurePlate));
    CHECK(editor.setCell({ 1, 0, 1 }, TileType::Rock));
    CHECK(editor.setCell({ 2, 0, 1 }, TileType::Button));
    CHECK(editor.setCell({ 2, 0, 1 }, TileType::Rogue));
    CHECK(editor.setCell({ 3, 0, 1 }, TileType::Lectern));
    CHECK(editor.setCell({ 4, 0, 1 }, TileType::LockPlate));
    CHECK(editor.setCell({ 5, 0, 1 }, TileType::RotatorClockwise));
    CHECK(editor.setCell({ 6, 0, 1 }, TileType::Elevator));
    CHECK(editor.setCell({ 7, 0, 1 }, TileType::RailStraightEastWest));
    CHECK(editor.setCell({ 7, 0, 1 }, TileType::MinecartGate));
    CHECK(editor.setCell({ 0, 1, 1 }, TileType::PortalNorth));
    CHECK(editor.setCell({ 1, 1, 1 }, TileType::TurretEast));
    CHECK(editor.setCell({ 2, 1, 1 }, TileType::Rock));
    CHECK(editor.setLinkColor({ 2, 1, 1 }, { 0.2f, 0.4f, 0.6f }));
    CHECK(editor.setCell({ 3, 1, 1 }, TileType::Rock));
    CHECK(editor.setCell({ 4, 1, 1 }, TileType::Ground));
    CHECK(editor.setCell({ 5, 1, 1 }, TileType::End));
    CHECK(editor.setCell({ 6, 1, 1 }, TileType::ConveyorRight));
    CHECK(editor.setCell({ 7, 1, 1 }, TileType::RailStopEastWest));
    CHECK(editor.setCell({ 7, 1, 1 }, TileType::Minecart));
    CHECK(editor.setCell({ 3, 0, 2 }, TileType::Lectern));
    const RenderFrameBuilder::EditorInput input {
        .manifest = testManifest(), .editor = editor, .settings = {},
        .showDebugView = true,
    };
    const auto frame = RenderFrameBuilder::buildEditor(input);
    CHECK(frame.debugItemLabels.size() == 13);
    for (int x = 0; x < 8; ++x) {
        CHECK(std::ranges::count(frame.debugItemLabels, GridPosition3 { x, 0, 1 },
            &RenderFrameData::DebugItemLabel::cell) == 1);
    }
    CHECK(std::ranges::none_of(frame.debugItemLabels, [](const auto& label) {
        return label.cell.y == 1 && label.cell.x >= 3 && label.cell.x <= 6;
    })); // ordinary terrain, unlinked rock, End and conveyor need no configuration label
    const auto rock = std::ranges::find_if(frame.tiles, [](const auto& tile) {
        return tile.cell == GridPosition3 { 1, 0, 1 } && tile.height > 0.5f;
    });
    const auto covered = std::ranges::find(frame.debugItemLabels, GridPosition3 { 1, 0, 1 },
        &RenderFrameData::DebugItemLabel::cell);
    CHECK(rock != frame.tiles.end() && covered != frame.debugItemLabels.end());
    CHECK(near(covered->position.z, rock->baseElevation + rock->height));
    const auto gate = std::ranges::find(frame.debugItemLabels, GridPosition3 { 0, 0, 1 },
        &RenderFrameData::DebugItemLabel::cell);
    CHECK(gate != frame.debugItemLabels.end());
    CHECK(gate->position == (Vec3 { 0.5f, 0.5f, 2.0f }));
    const auto cartGate = std::ranges::find(frame.debugItemLabels, GridPosition3 { 7, 0, 1 },
        &RenderFrameData::DebugItemLabel::cell);
    CHECK(cartGate != frame.debugItemLabels.end() && near(cartGate->position.z, 2.0f));
    FrameArena arena("coordinate label test", renderFrameArenaBytes());
    const auto arenaFrame = RenderFrameBuilder::buildEditor(input, arena);
    CHECK(std::ranges::equal(frame.debugItemLabels, arenaFrame.debugItemLabels));
    auto disabledInput = input;
    disabledInput.showDebugView = false;
    const auto disabled = RenderFrameBuilder::buildEditor(disabledInput);
    CHECK(disabled.debugItemLabels.empty());
    CHECK(std::ranges::equal(frame.tiles, disabled.tiles));
    IsoScenePreparer preparer;
    PreparedRenderScene scene;
    preparer.prepare(frame, { 1280.0f, 720.0f }, scene);
    const auto picks = scene.pickFaceIndices.size();
    preparer.prepare(disabled, { 1280.0f, 720.0f }, scene);
    CHECK(scene.pickFaceIndices.size() == picks);
    editor.setActiveLayer(2);
    editor.setLayerLocked(true);
    const auto locked = RenderFrameBuilder::buildEditor(input);
    CHECK(locked.debugItemLabels.size() == 1);
    CHECK(locked.debugItemLabels[0].cell == (GridPosition3 { 3, 0, 2 }));
}

void testEditorDebugRoutesAndSightlines()
{
    TEST("editorDebugRoutesAndSightlines");
    using Style = RenderFrameData::DebugItemLink::Style;
    PuzzleEditor editor;
    editor.newDocument(8, 5, false);
    editor.addLayerAbove();
    editor.addLayerAbove();
    editor.setLayerLocked(false);
    const Vec3 cycleColor { 0.2f, 0.8f, 0.4f };
    editor.setActiveLinkColor(cycleColor);
    CHECK(editor.setCell({ 7, 4, 1 }, TileType::Elevator));
    CHECK(editor.setElevatorLevels(0, { 1, 3 }));
    CHECK(editor.setCell({ 1, 0, 1 }, TileType::RailStopEastWest));
    CHECK(editor.setCell({ 1, 0, 1 }, TileType::Minecart));
    CHECK(editor.minecarts()[0].initialDirection == 1);
    CHECK(editor.setCell({ 0, 0, 1 }, TileType::RailStopEastWest));
    CHECK(editor.setCell({ 2, 0, 1 }, TileType::RailStraightEastWest));
    CHECK(editor.setCell({ 3, 0, 1 }, TileType::RailStopEastWest));
    CHECK(editor.setCell({ 4, 0, 1 }, TileType::RailStraightEastWest));
    CHECK(editor.setCell({ 5, 0, 1 }, TileType::RailStraightEastWest));
    CHECK(editor.setCell({ 1, 2, 1 }, TileType::RailStopEastWest));
    CHECK(editor.setCell({ 1, 2, 1 }, TileType::Minecart));
    CHECK(editor.minecarts()[1].initialDirection == 1);
    CHECK(editor.setCell({ 2, 2, 1 }, TileType::RailCornerSouthWest));
    CHECK(editor.setCell({ 2, 3, 1 }, TileType::RailStopNorthSouth));
    CHECK(editor.setCell({ 2, 4, 1 }, TileType::RailCornerNorthWest));
    CHECK(editor.setCell({ 1, 4, 1 }, TileType::RailStopEastWest));
    CHECK(editor.setCell({ 0, 4, 1 }, TileType::RailCornerNorthEast));
    CHECK(editor.setCell({ 0, 3, 1 }, TileType::RailStraightNorthSouth));
    CHECK(editor.setCell({ 0, 2, 1 }, TileType::RailCornerSouthEast));
    editor.setActiveLinkColor({ 0.8f, 0.2f, 0.9f });
    CHECK(editor.setCell({ 3, 2, 1 }, TileType::TurretEast));
    CHECK(editor.setCell({ 4, 2, 1 }, TileType::PortalEast));
    CHECK(editor.setCell({ 6, 3, 1 }, TileType::PortalSouth));
    CHECK(editor.setCell({ 6, 1, 1 }, TileType::Rock));
    CHECK(editor.setCell({ 5, 4, 1 }, TileType::ConveyorLeft));
    const auto build = [&] {
        return RenderFrameBuilder::buildEditor({
            .manifest = testManifest(), .editor = editor, .settings = {},
            .showDebugView = true,
        });
    };
    const auto frame = build();
    CHECK(std::ranges::count(frame.debugItemLinks, Style::Stop,
        &RenderFrameData::DebugItemLink::style) == 7);
    CHECK(std::ranges::count(frame.debugItemLinks, Style::BidirectionalArrows,
        &RenderFrameData::DebugItemLink::style) == 3);
    CHECK(std::ranges::count(frame.debugItemLinks, Style::Arrows,
        &RenderFrameData::DebugItemLink::style) == 9); // eight loop edges + conveyor
    const auto elevatorLeg = std::ranges::find_if(frame.debugItemLinks, [](const auto& link) {
        return link.style == Style::BidirectionalArrows && near(link.from.x, 7.5f);
    });
    CHECK(elevatorLeg != frame.debugItemLinks.end());
    CHECK(near(elevatorLeg->from.z, 1.0f + config::elevatorPlatformHeight) &&
        near(elevatorLeg->to.z, 3.0f + config::elevatorPlatformHeight));
    CHECK(std::ranges::none_of(frame.debugItemLinks, [](const auto& link) {
        return link.style == Style::BidirectionalArrows && near(link.from.y, 0.5f) &&
            (link.from.x < 1.5f || link.to.x > 3.5f);
    })); // selected branch only, no travel past the final stop
    CHECK(editor.setMinecartInitialDirection(0, 3));
    const auto west = build();
    CHECK(std::ranges::count(west.debugItemLinks, Style::BidirectionalArrows,
        &RenderFrameData::DebugItemLink::style) == 2);
    CHECK(std::ranges::any_of(west.debugItemLinks, [](const auto& link) {
        return link.style == Style::BidirectionalArrows && near(link.from.y, 0.5f) &&
            near(link.from.x, 1.5f) && near(link.to.x, 0.5f);
    }));
    CHECK(editor.setMinecartInitialDirection(0, 1));
    std::vector<RenderFrameData::DebugItemLink> rays;
    for (const auto& link : frame.debugItemLinks) {
        if (link.style == Style::Sightline) { rays.push_back(link); }
    }
    CHECK(rays.size() == 2);
    CHECK(near(rays[0].from.x, 3.5f + config::turretMuzzleForwardOffset));
    CHECK(near(rays[0].to.x, 5.0f) && near(rays[0].to.y, 2.5f));
    CHECK(near(rays[1].from.x, 6.5f) && near(rays[1].from.y, 4.0f));
    CHECK(near(rays[1].to.x, 6.5f) && near(rays[1].to.y, 1.5f));
    CHECK(editor.setCell({ 4, 2, 1 }, TileType::Rock)); // covered entrance blocks traversal
    auto blocked = build();
    CHECK(std::ranges::count(blocked.debugItemLinks, Style::Sightline,
        &RenderFrameData::DebugItemLink::style) == 1);
    CHECK(editor.setCell({ 4, 2, 1 }, TileType::Air)); // uncover portal
    CHECK(editor.setCell({ 6, 1, 1 }, TileType::Wall));
    blocked = build();
    const auto wallRay = std::ranges::find_if(blocked.debugItemLinks, [](const auto& link) {
        return link.style == Style::Sightline && near(link.from.x, 6.5f);
    });
    CHECK(wallRay != blocked.debugItemLinks.end());
    CHECK(near(wallRay->to.y, 2.0f)); // stop at the near wall face
    editor.setActiveLayer(1);
    editor.setLayerLocked(true);
    const auto locked = build();
    CHECK(std::ranges::count(locked.debugItemLinks, Style::Stop,
        &RenderFrameData::DebugItemLink::style) == 6);
    CHECK(std::ranges::all_of(locked.debugItemLinks, [](const auto& link) {
        return link.from.z <= 2.0f && link.to.z <= 2.0f;
    }));
}

void testRotatedEnemyFacesHeroAgainOnNextAction()
{
    TEST("rotatedEnemyFacesHeroAgainOnNextAction");
    GameState before;
    before.players.push_back({ .id = 1, .cell = { 1, 3, 1 } });
    before.enemies.push_back({ .id = 2, .cell = { 1, 1, 1 } });
    GameState turned = before;
    turned.enemies[0].quarterTurns = 1;
    GameplayPresentation presentation;
    presentation.resetEntities(before);
    const auto yaw = [&] {
        const Quat orientation = presentation.enemies()[0].orientation;
        return 2.0f * std::atan2(orientation.z, orientation.w);
    };
    const auto settle = [&](const GameState& state) {
        for (int frame = 0; frame < 120; ++frame) {
            presentation.advanceAnimations(1.0f / 60.0f, state);
        }
    };
    settle(before);
    const float tracking = yaw();

    GameplaySession::Action rotate {
        .before = before,
        .after = turned,
        .durationSeconds = 0.2f,
    };
    rotate.presentation = presentation.buildActionPresentation(rotate);
    presentation.beginAction(rotate, before);
    CHECK(near(presentation.enemies()[0].rotatorYawOffsetRadians, pi * 0.5f));
    settle(turned);
    CHECK(std::abs(std::remainder(yaw() - tracking - pi * 0.5f, 2.0f * pi)) < 0.01f);

    // The next action, whatever it is, releases the turn.
    GameState moved = turned;
    moved.players[0].cell = { 2, 3, 1 };
    GameplaySession::Action step {
        .before = turned,
        .after = moved,
        .durationSeconds = 0.2f,
        .facingDirection = MoveDirection::Right,
    };
    step.presentation = presentation.buildActionPresentation(step);
    presentation.beginAction(step, turned);
    CHECK(near(presentation.enemies()[0].rotatorYawOffsetRadians, 0.0f));
    presentation.finishAction(moved);
    settle(moved);
    const float dx = 2.0f - 1.0f;
    const float dy = 3.0f - 1.0f;
    CHECK(std::abs(std::remainder(yaw() - std::atan2(-dx, dy), 2.0f * pi)) < 0.01f);

    // Undoing a turn never adds one.
    GameplaySession::Action undo = plans::inverted(rotate);
    undo.presentation = presentation.buildActionPresentation(undo);
    presentation.beginAction(undo, turned);
    CHECK(near(presentation.enemies()[0].rotatorYawOffsetRadians, 0.0f));
}

void testScaledEditorEdgeBlocksRemainPickable()
{
    TEST("scaledEditorEdgeBlocksRemainPickable");
    PuzzleEditor editor;
    editor.newDocument(9, 7, false);
    PresentationSettings settings;
    // Wall visuals can be slightly larger than their logical cells.
    settings.setTileScale(TileType::Wall, 1.025f);
    constexpr Vec2 extent { 1600.0f, 900.0f };
    constexpr std::array<GridPosition3, 4> edgeCells {
        GridPosition3 { 8, 0, 1 }, GridPosition3 { 0, 0, 1 },
        GridPosition3 { 0, 6, 1 }, GridPosition3 { 8, 6, 1 },
    };
    for (const GridPosition3 cell : edgeCells) {
        CHECK(editor.setCell(cell, TileType::Wall));
    }
    for (const float yaw : { 0.0f, 45.0f, -90.0f, 180.0f }) {
        editor.setCameraAngles(CameraAngles { 30.0f, yaw });
        for (const GridPosition3 cell : edgeCells) {
            for (const bool deleting : { false, true }) {
                const RenderFrameData frame = RenderFrameBuilder::buildEditor({
                    .manifest = testManifest(),
                    .editor = editor,
                    .settings = settings,
                    .hoverCell = deleting
                        ? std::optional<GridPosition3> { cell }
                        : std::nullopt,
                    .deleting = deleting,
                });
                PreparedRenderScene scene;
                const IsoScenePreparer preparer;
                preparer.prepare(frame, extent, scene);
                // Cover the far edge, middle and near edge of the block's top,
                // including the invisible proxy used while deleting it.
                for (const float yOffset : { 0.1f, 0.5f, 0.9f }) {
                    const Vec3 clip = IsoScenePreparer::projectIsoPoint(
                        scene.isoLayout, extent,
                        { static_cast<float>(cell.x) + 0.5f,
                            static_cast<float>(cell.y) + yOffset,
                            static_cast<float>(cell.z) + 1.025f });
                    const Vec2 pixel {
                        (clip.x + 1.0f) * 0.5f * extent.x,
                        (1.0f - clip.y) * 0.5f * extent.y,
                    };
                    // Fixed-size overworld screens have no expansion border.
                    CHECK((preparer.pickGridCell(scene, pixel, extent,
                        frame.boardWidth, frame.boardHeight, 0) == cell));
                    CHECK((preparer.pickGridCell(scene, pixel, extent,
                        frame.boardWidth, frame.boardHeight, 1) == cell));
                }
            }
        }
    }
}

void testEditorFrameProvidesInvisibleExpansionBorderAndPreview()
{
    TEST("editorFrameProvidesInvisibleExpansionBorderAndPreview");
    PuzzleEditor editor;
    editor.newDocument(2, 2, false);
    editor.setZoom(editor.automaticZoom());
    editor.setSelectedTile(TileType::Wall);

    const RenderFrameData frame = RenderFrameBuilder::buildEditor({
        .manifest = testManifest(),
        .editor = editor,
        .settings = {},
        .hoverCell = GridPosition3 { -1, 0, 0 },
        .worldAnimationTimeSeconds = 1.25f,
        .animationTransitionTimeSeconds = 2.5f,
        .overworldScreen = 7,
    });

    CHECK(frame.boardWidth == 2);
    CHECK(frame.boardHeight == 2);
    CHECK(frame.gridPickBorder == 1);
    CHECK(near(frame.effectAnimationTimeSeconds, 1.25f));
    CHECK(near(frame.animationTransitionTimeSeconds, 2.5f));
    CHECK(frame.groundSplat.splatMap ==
        testManifest().findTextureIdByName("GroundSplatMapOverworld7"));
    const auto pickCell = std::ranges::find_if(
        frame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.cell == GridPosition3 { -1, 0, 0 } &&
                tile.pickOnly;
        });
    CHECK(pickCell != frame.tiles.end());
    if (pickCell != frame.tiles.end()) {
        CHECK(pickCell->affectsCameraFit);
        CHECK(near(pickCell->baseElevation, 1.0f));
    }

    const auto preview = std::ranges::find_if(
        frame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.cell == GridPosition3 { -1, 0, 0 } &&
                tile.isEditorPreview;
        });
    CHECK(preview != frame.tiles.end());
    if (preview != frame.tiles.end()) {
        CHECK(preview->model == testManifest().modelForTile(
            TileType::Wall));
    }

    // The zoom stays on the cells it was set for as the board grows.
    editor.setCell({ -1, 0, 0 }, TileType::Wall);
    const RenderFrameData expandedFrame = RenderFrameBuilder::buildEditor({
        .manifest = testManifest(),
        .editor = editor,
        .settings = {},
    });
    CHECK(expandedFrame.boardWidth == 3);
    CHECK(expandedFrame.cameraExtent.has_value());
    if (expandedFrame.cameraExtent) {
        CHECK(expandedFrame.cameraExtent->originX == 1);
        CHECK(expandedFrame.cameraExtent->originY == 0);
        CHECK(expandedFrame.cameraExtent->width == 2);
        CHECK(expandedFrame.cameraExtent->height == 2);
    }
    CHECK(expandedFrame.waterGridBounds.originX == 1);
    CHECK(expandedFrame.waterGridBounds.originY == 0);
    CHECK(expandedFrame.waterGridBounds.width == 2);
    CHECK(expandedFrame.waterGridBounds.height == 2);
    const auto expandedWall = std::ranges::find_if(
        expandedFrame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.cell == GridPosition3 { 0, 0, 0 } &&
                !tile.isEditorPreview && !tile.pickOnly;
        });
    CHECK(expandedWall != expandedFrame.tiles.end());

    editor.setActiveLayer(1);
    editor.setLayerLocked(true);
    const GridPosition3 emptyHover { 2, 1, 1 };
    const RenderFrameData lockedFrame = RenderFrameBuilder::buildEditor({
        .manifest = testManifest(),
        .editor = editor,
        .settings = {},
        .hoverCell = emptyHover,
    });
    const auto stablePickSurface = std::ranges::find_if(
        lockedFrame.tiles,
        [&](const RenderFrameData::Tile& tile) {
            return tile.cell == emptyHover && tile.pickOnly &&
                !tile.isEditorPreview;
        });
    const auto lockedPreview = std::ranges::find_if(
        lockedFrame.tiles,
        [&](const RenderFrameData::Tile& tile) {
            return tile.cell == emptyHover && tile.isEditorPreview;
        });
    CHECK(stablePickSurface != lockedFrame.tiles.end());
    CHECK(lockedPreview != lockedFrame.tiles.end());
    if (stablePickSurface != lockedFrame.tiles.end()) {
        CHECK(near(stablePickSurface->baseElevation, 2.0f));
    }

    editor.setActiveLayer(0);
    const GridPosition3 occupiedHover { 1, 0, 0 };
    const RenderFrameData replacementFrame = RenderFrameBuilder::buildEditor({
        .manifest = testManifest(),
        .editor = editor,
        .settings = {},
        .hoverCell = occupiedHover,
    });
    const auto stableOccupiedTile = std::ranges::find_if(
        replacementFrame.tiles,
        [&](const RenderFrameData::Tile& tile) {
            return tile.cell == occupiedHover && !tile.pickOnly &&
                !tile.isEditorPreview;
        });
    const auto replacementPreview = std::ranges::find_if(
        replacementFrame.tiles,
        [&](const RenderFrameData::Tile& tile) {
            return tile.cell == occupiedHover && tile.isEditorPreview;
        });
    CHECK(stableOccupiedTile != replacementFrame.tiles.end());
    CHECK(replacementPreview != replacementFrame.tiles.end());

    const RenderFrameData deletionFrame = RenderFrameBuilder::buildEditor({
        .manifest = testManifest(),
        .editor = editor,
        .settings = {},
        .hoverCell = occupiedHover,
        .deleting = true,
    });
    const auto deletionPickProxy = std::ranges::find_if(
        deletionFrame.tiles,
        [&](const RenderFrameData::Tile& tile) {
            return tile.cell == occupiedHover && tile.pickOnly &&
                !tile.isEditorPreview;
        });
    const auto deletionPreview = std::ranges::find_if(
        deletionFrame.tiles,
        [&](const RenderFrameData::Tile& tile) {
            return tile.cell == occupiedHover && tile.isEditorPreview;
        });
    const auto drawableDeletedTile = std::ranges::find_if(
        deletionFrame.tiles,
        [&](const RenderFrameData::Tile& tile) {
            return tile.cell == occupiedHover && !tile.pickOnly &&
                !tile.isEditorPreview;
        });
    CHECK(deletionPickProxy != deletionFrame.tiles.end());
    CHECK(deletionPreview != deletionFrame.tiles.end());
    CHECK(drawableDeletedTile == deletionFrame.tiles.end());

    PuzzleEditor moveEditor;
    moveEditor.newDocument(2, 2, false);
    const GridPosition3 moveSource { 1, 0, 1 };
    const GridPosition3 moveDestination { 0, 1, 1 };
    moveEditor.setCell(moveSource, TileType::Wall);
    CHECK(moveEditor.beginMove(moveSource));
    const RenderFrameData moveFrame = RenderFrameBuilder::buildEditor({
        .manifest = testManifest(),
        .editor = moveEditor,
        .settings = {},
        .hoverCell = moveDestination,
        .editorPreviewTile = moveEditor.pendingMove()
            ? std::optional<TileType> { moveEditor.pendingMove()->tile }
            : std::nullopt,
    });
    const auto ditheredMoveSource = std::ranges::find_if(
        moveFrame.tiles,
        [&](const RenderFrameData::Tile& tile) {
            return tile.cell == moveSource && tile.isEditorPreview;
        });
    const auto ditheredMoveDestination = std::ranges::find_if(
        moveFrame.tiles,
        [&](const RenderFrameData::Tile& tile) {
            return tile.cell == moveDestination && tile.isEditorPreview;
        });
    const auto drawableMoveSource = std::ranges::find_if(
        moveFrame.tiles,
        [&](const RenderFrameData::Tile& tile) {
            return tile.cell == moveSource && !tile.pickOnly &&
                !tile.isEditorPreview;
        });
    CHECK(ditheredMoveSource != moveFrame.tiles.end());
    CHECK(ditheredMoveDestination != moveFrame.tiles.end());
    CHECK(drawableMoveSource == moveFrame.tiles.end());

    PuzzleEditor actorEditor;
    actorEditor.newDocument(2, 2, false);
    actorEditor.setCell({ 0, 0, 0 }, TileType::Enemy);
    actorEditor.setSelectedTile(TileType::Enemy);
    const RenderFrameData actorFrame = RenderFrameBuilder::buildEditor({
        .manifest = testManifest(),
        .editor = actorEditor,
        .settings = {},
        .hoverCell = GridPosition3 { 1, 1, 0 },
        .worldAnimationTimeSeconds = 1.25f,
    });
    const auto placedEnemy = std::ranges::find_if(
        actorFrame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.cell == GridPosition3 { 0, 0, 0 } &&
                !tile.isEditorPreview && !tile.pickOnly;
        });
    const auto enemyPreview = std::ranges::find_if(
        actorFrame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.cell == GridPosition3 { 1, 1, 0 } &&
                tile.isEditorPreview;
        });
    CHECK(placedEnemy != actorFrame.tiles.end());
    CHECK(enemyPreview != actorFrame.tiles.end());
    if (placedEnemy != actorFrame.tiles.end()) {
        CHECK(placedEnemy->model == testManifest().enemyModel());
        CHECK(placedEnemy->animation == testManifest().playerIdleAnimation());
        CHECK(placedEnemy->animationInstanceId != 0);
        CHECK(near(placedEnemy->animationTimeSeconds, 1.25f));
    }
    if (enemyPreview != actorFrame.tiles.end()) {
        CHECK(enemyPreview->model == testManifest().enemyModel());
        CHECK(enemyPreview->animation == testManifest().playerIdleAnimation());
        CHECK(enemyPreview->animationInstanceId != 0);
        CHECK(near(enemyPreview->animationTimeSeconds, 1.25f));
    }
}

void testEditorFrameShowsReadOnlyOverworldNeighbors()
{
    TEST("editorFrameShowsReadOnlyOverworldNeighbors");
    PuzzleEditor editor;
    editor.newDocument(2, 2, false);
    CHECK(!editor.showOverworldNeighbors());
    editor.setShowOverworldNeighbors(true);
    CHECK(editor.showOverworldNeighbors());

    const RenderFrameData activeOnly = RenderFrameBuilder::buildEditor({
        .manifest = testManifest(),
        .editor = editor,
        .settings = {},
        .overworldScreen = 7,
    });
    Puzzle::Definition easternDefinition;
    easternDefinition.layers = {{
        std::string {
            tileTypeToChar(TileType::Rock),
            tileTypeToChar(TileType::Air),
        },
        std::string(2, tileTypeToChar(TileType::Air)),
    }};
    const std::array neighbors {
        RenderFrameBuilder::EditorInput::OverworldNeighbor {
            .screen = 8,
            .origin = { 2, 0 },
            .width = 2,
            .height = 2,
            .definition = &easternDefinition,
        },
    };
    const RenderFrameData withNeighbor = RenderFrameBuilder::buildEditor({
        .manifest = testManifest(),
        .editor = editor,
        .settings = {},
        .overworldScreen = 7,
        .overworldNeighbors = neighbors,
    });

    CHECK(withNeighbor.boardWidth == 2);
    CHECK(withNeighbor.boardHeight == 2);
    CHECK(withNeighbor.cameraExtent.has_value());
    CHECK(activeOnly.cameraExtent.has_value());
    if (withNeighbor.cameraExtent && activeOnly.cameraExtent) {
        CHECK(withNeighbor.cameraExtent->originX ==
            activeOnly.cameraExtent->originX);
        CHECK(withNeighbor.cameraExtent->originY ==
            activeOnly.cameraExtent->originY);
        CHECK(withNeighbor.cameraExtent->originZ ==
            activeOnly.cameraExtent->originZ);
        CHECK(withNeighbor.cameraExtent->width ==
            activeOnly.cameraExtent->width);
        CHECK(withNeighbor.cameraExtent->height ==
            activeOnly.cameraExtent->height);
        CHECK(withNeighbor.cameraExtent->depth ==
            activeOnly.cameraExtent->depth);
    }
    CHECK(withNeighbor.groundSplatRegionCount == 1);
    CHECK(withNeighbor.groundSplatRegions[0].origin ==
        GridPosition({ 2, 0 }));
    CHECK(withNeighbor.groundSplatRegions[0].width == 2);
    CHECK(withNeighbor.groundSplatRegions[0].height == 2);
    const auto neighborRock = std::ranges::find_if(
        withNeighbor.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.cell == GridPosition3 { 2, 0, 0 } &&
                tile.model == testManifest().modelForTile(TileType::Rock) &&
                !tile.pickOnly;
        });
    CHECK(neighborRock != withNeighbor.tiles.end());
    if (neighborRock != withNeighbor.tiles.end()) {
        CHECK(!neighborRock->pickable);
        CHECK(!neighborRock->affectsCameraFit);
    }
}

void testEditorSelectorMoveUsesFlagPreviews()
{
    TEST("editorSelectorMoveUsesFlagPreviews");
    TemporaryEditorProject project;
    PuzzleEditor editor;
    editor.initialize(project.source, project.runtime, {});
    editor.newDocument(2, 2, false);
    CHECK(editor.saveDocument(project.source / "overworld.scr"));

    const GridPosition3 source { 1, 0, 1 };
    const GridPosition3 destination { 0, 1, 1 };
    CHECK(editor.placeSelector(source));
    editor.setTool(PuzzleEditor::Tool::Tiles);
    editor.setSelectedTile(TileType::Rock);

    const RenderModel flagModel =
        testManifest().modelIdByName("PuzzleSelectorAUnavailable");
    const RenderModel rockModel = testManifest().modelForTile(TileType::Rock);
    const RenderFrameData hoverFrame = RenderFrameBuilder::buildEditor({
        .manifest = testManifest(),
        .editor = editor,
        .settings = {},
        .hoverCell = source,
        .deleting = true,
        .selectingMoveSource = true,
    });
    const auto ditheredHoveredFlag = std::ranges::find_if(
        hoverFrame.tiles,
        [&](const RenderFrameData::Tile& tile) {
            return tile.cell == source && tile.model == flagModel &&
                tile.isEditorPreview;
        });
    const auto hoveredFlagPickProxy = std::ranges::find_if(
        hoverFrame.tiles,
        [&](const RenderFrameData::Tile& tile) {
            return tile.cell == source && tile.pickOnly &&
                !tile.isEditorPreview;
        });
    CHECK(ditheredHoveredFlag != hoverFrame.tiles.end());
    CHECK(hoveredFlagPickProxy != hoverFrame.tiles.end());

    CHECK(editor.beginMove(source));
    const RenderFrameData moveFrame = RenderFrameBuilder::buildEditor({
        .manifest = testManifest(),
        .editor = editor,
        .settings = {},
        .hoverCell = destination,
    });
    const auto ditheredSourceFlag = std::ranges::find_if(
        moveFrame.tiles,
        [&](const RenderFrameData::Tile& tile) {
            return tile.cell == source && tile.model == flagModel &&
                tile.isEditorPreview;
        });
    const auto destinationFlag = std::ranges::find_if(
        moveFrame.tiles,
        [&](const RenderFrameData::Tile& tile) {
            return tile.cell == destination && tile.model == flagModel &&
                tile.isEditorPreview;
        });
    const auto destinationRock = std::ranges::find_if(
        moveFrame.tiles,
        [&](const RenderFrameData::Tile& tile) {
            return tile.cell == destination && tile.model == rockModel &&
                tile.isEditorPreview;
        });
    CHECK(ditheredSourceFlag != moveFrame.tiles.end());
    CHECK(destinationFlag != moveFrame.tiles.end());
    CHECK(destinationRock == moveFrame.tiles.end());
}

void testMirrorTilesUseTheirModelAndOrientation()
{
    TEST("mirrorTilesUseTheirModelAndOrientation");
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({
        { "....." },
        { "C1234" },
    }, "mirror presentation frame");
    const GameState state = rules::initialState(puzzleBoard);
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    const PresentationSettings settings;

    const RenderFrameData frame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(),
        .puzzle = puzzleBoard,
        .state = state,
        .moving = false,
        .projectedState = {},
        .presentation = presentation,
        .settings = settings,
    });

    std::array<const RenderFrameData::Tile*, 4> mirrors {};
    for (const RenderFrameData::Tile& tile : frame.tiles) {
        if (tile.model == testManifest().modelIdByName("Mirror") &&
            tile.cell.x >= 1 && tile.cell.x <= 4) {
            mirrors[static_cast<std::size_t>(tile.cell.x - 1)] = &tile;
        }
    }
    constexpr std::array<uint32_t, 4> expectedRotations { 0, 1, 3, 2 };
    for (std::size_t i = 0; i < mirrors.size(); ++i) {
        CHECK(mirrors[i] != nullptr);
        if (mirrors[i]) {
            CHECK(near(mirrors[i]->height, 1.0f));
            CHECK(mirrors[i]->modelRotationQuarterTurns == expectedRotations[i]);
            CHECK(near(
                mirrors[i]->modelRotationOffsetRadians,
                config::mirrorModelRotationOffsetRadians));
        }
    }
}

void testTurretMovablesUseTheirModelAndOrientation()
{
    TEST("turretMovablesUseTheirModelAndOrientation");
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({
        { "....." },
        { "Cnesw" },
    }, "turret presentation frame");
    GameState state = rules::initialState(puzzleBoard);
    // They stand in each other's line.
    for (auto& turret : state.movables) turret.dead = false;
    GameplayPresentation presentation;
    presentation.resetEntities(state);

    const RenderFrameData frame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(),
        .puzzle = puzzleBoard,
        .state = state,
        .moving = false,
        .projectedState = {},
        .presentation = presentation,
        .settings = PresentationSettings {},
    });

    std::array<const RenderFrameData::Tile*, 4> turrets {};
    for (const RenderFrameData::Tile& tile : frame.tiles) {
        if (tile.model == testManifest().modelIdByName("Turret") &&
            tile.cell.x >= 1 && tile.cell.x <= 4) {
            turrets[static_cast<std::size_t>(tile.cell.x - 1)] = &tile;
        }
    }
    constexpr std::array<uint32_t, 4> expectedRotations { 2, 3, 0, 1 };
    for (std::size_t i = 0; i < turrets.size(); ++i) {
        CHECK(turrets[i] != nullptr);
        if (turrets[i]) {
            CHECK(turrets[i]->modelRotationQuarterTurns ==
                expectedRotations[i]);
            CHECK(turrets[i]->color.x == 1.0f);
            CHECK(turrets[i]->color.y == 1.0f);
            CHECK(turrets[i]->color.z == 1.0f);
        }
    }

    presentation.triggerTurretShot(
        state.movables[0].id, MoveDirection::Up);
    presentation.advanceClocks(
        config::turretRecoilDurationSeconds * 0.18f, false);
    const RenderFrameData recoilFrame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(),
        .puzzle = puzzleBoard,
        .state = state,
        .moving = false,
        .projectedState = {},
        .presentation = presentation,
        .settings = PresentationSettings {},
    });
    const auto recoiling = std::ranges::find_if(
        recoilFrame.tiles,
        [&](const RenderFrameData::Tile& tile) {
            return tile.renderableId == state.movables[0].id;
        });
    CHECK(recoiling != recoilFrame.tiles.end());
    if (recoiling != recoilFrame.tiles.end()) {
        // North fires toward -Y, so recoil moves the model toward +Y.
        CHECK(recoiling->position.y > 0.0f);
    }

    GameState destroyed = state;
    destroyed.movables[0].dead = true;
    presentation.resetEntities(destroyed);
    const RenderFrameData destroyedFrame =
        RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(),
            .puzzle = puzzleBoard,
            .state = destroyed,
            .moving = false,
            .projectedState = {},
            .presentation = presentation,
            .settings = PresentationSettings {},
        });
    CHECK(std::ranges::none_of(
        destroyedFrame.tiles,
        [&](const RenderFrameData::Tile& tile) {
            return tile.renderableId == destroyed.movables[0].id;
        }));
}

void testRobotModelsFollowRuntimeHeadingAndEditorOrientation()
{
    TEST("robot models follow runtime heading and editor orientation");
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({
        { "....." },
        { "C{}:;" },
    }, "robot presentation frame");
    GameState state = rules::initialState(puzzleBoard);
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    const auto build = [&](bool moving, const GameState& projected) {
        return RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(),
            .puzzle = puzzleBoard,
            .state = state,
            .moving = moving,
            .projectedState = projected,
            .presentation = presentation,
            .settings = {},
        });
    };
    const auto checkRobots = [&](const RenderFrameData& frame,
                                 std::array<uint32_t, 4> expected) {
        uint64_t previousInstance = 0;
        for (std::size_t index = 0; index < expected.size(); ++index) {
            const auto found = std::ranges::find_if(frame.tiles, [&](const auto& tile) {
                return tile.cell == GridPosition3 { static_cast<int>(index) + 1, 0, 1 } &&
                    tile.model == testManifest().modelIdByName("Robot") &&
                    !tile.pickOnly;
            });
            CHECK(found != frame.tiles.end());
            if (found != frame.tiles.end()) {
                CHECK(found->modelRotationQuarterTurns == expected[index]);
                CHECK(found->color == Vec4(1.0f, 1.0f, 1.0f, 1.0f));
                CHECK(near(found->height, 1.0f));
                CHECK(found->animation == robotDriveAnimation(testManifest()));
                CHECK(found->animationInstanceId != 0);
                CHECK(found->animationInstanceId != previousInstance);
                previousInstance = found->animationInstanceId;
                CHECK(found->animationLoops);
                CHECK(!found->animationCrossfades);
                CHECK(near(found->animationTimeSeconds, 0.0f));
            }
        }
    };
    checkRobots(build(false, {}), { 2, 3, 0, 1 });
    GameState reversed = state;
    reversed.movables[0].quarterTurns = 2;
    // Leading lamps update during the reversal beat, before translation.
    checkRobots(build(true, reversed), { 0, 3, 0, 1 });
    state = reversed;
    presentation.resetEntities(state);
    checkRobots(build(false, {}), { 0, 3, 0, 1 });

    PuzzleEditor editor;
    editor.newDocument(5, 1, false);
    constexpr std::array<TileType, 4> variants {
        TileType::RobotNorth, TileType::RobotEast,
        TileType::RobotSouth, TileType::RobotWest,
    };
    for (std::size_t i = 0; i < variants.size(); ++i) {
        CHECK(editor.setCell({ static_cast<int>(i) + 1, 0, 1 }, variants[i]));
    }
    checkRobots(RenderFrameBuilder::buildEditor({
        .manifest = testManifest(), .editor = editor, .settings = {},
    }), { 2, 3, 0, 1 });
}

void testRobotDrivePhaseTracksDistanceAcrossSeeksCommitsAndUndo()
{
    TEST("robot drive phase tracks distance across seeks commits and undo");
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({ { "........" }, { "C}    } " } }, "robot drive phase");
    GameState state = rules::initialState(puzzleBoard);
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    const auto motion = [&](const GameState& before, std::size_t index, Vec3 from, Vec3 to) {
        GameplaySession::Action action { .before = before, .after = before, .durationSeconds = 1.0f };
        action.after.movables[index].cell = { static_cast<int>(to.x), static_cast<int>(to.y), static_cast<int>(to.z) };
        action.presentation = { .durationSeconds = 1.0f,
            .motions = { { .target = { EntityKind::Movable, before.movables[index].id },
                .from = from, .to = to, .durationSeconds = 1.0f } } };
        return action;
    };
    const auto forward = motion(state, 0, { 1, 0, 1 }, { 2, 0, 1 });
    presentation.beginAction(forward, state);
    presentation.seekAction(forward, 0.25f);
    CHECK(near(presentation.movables()[0].robotDriveTimeSeconds, 0.25f));
    presentation.seekAction(forward, 0.25f);
    CHECK(near(presentation.movables()[0].robotDriveTimeSeconds, 0.25f));
    presentation.seekAction(forward, 0.75f);
    presentation.seekAction(forward, 0.5f);
    CHECK(near(presentation.movables()[0].robotDriveTimeSeconds, 0.5f));
    presentation.syncToGameState(state);
    presentation.seekAction(forward, 0.75f);
    CHECK(near(presentation.movables()[0].robotDriveTimeSeconds, 0.75f));
    const auto frame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(), .puzzle = puzzleBoard, .state = state, .moving = true,
        .projectedState = forward.after, .presentation = presentation, .settings = {},
    });
    const auto robotTile = std::ranges::find(frame.tiles, state.movables[0].id,
        &RenderFrameData::Tile::renderableId);
    CHECK(robotTile != frame.tiles.end());
    if (robotTile != frame.tiles.end()) {
        CHECK(robotTile->animation == robotDriveAnimation(testManifest()));
        CHECK(near(robotTile->animationTimeSeconds, 0.75f));
        CHECK(robotTile->animationInstanceId == state.movables[0].id);
    }
    presentation.advanceClocks(100.0f, false);
    CHECK(near(presentation.movables()[0].robotDriveTimeSeconds, 0.75f));
    presentation.seekAction(forward, 1.0f);
    state = forward.after;
    presentation.finishAction(state);
    CHECK(near(presentation.movables()[0].robotDriveTimeSeconds, 1.0f));
    CHECK(presentation.movables()[0].robotDriveSamples.empty());
    GameplaySession::Action turn { .before = state, .after = state, .durationSeconds = 1.0f };
    turn.after.movables[0].quarterTurns = 2;
    turn.presentation.durationSeconds = 1.0f;
    presentation.beginAction(turn, state);
    presentation.seekAction(turn, 1.0f);
    CHECK(near(presentation.movables()[0].robotDriveTimeSeconds, 1.0f));

    const auto backward = motion(state, 0, { 2, 0, 1 }, { 1, 0, 1 });
    presentation.beginAction(backward, state);
    presentation.seekAction(backward, 0.5f);
    CHECK(near(presentation.movables()[0].robotDriveTimeSeconds, 0.5f));
    presentation.seekAction(backward, 1.0f);
    state = backward.after;
    presentation.finishAction(state);
    CHECK(near(presentation.movables()[0].robotDriveTimeSeconds, 0.0f));
    auto undo = plans::inverted(backward);
    undo.durationSeconds = 1.0f;
    presentation.beginAction(undo, state);
    presentation.seekAction(undo, 0.5f);
    CHECK(near(presentation.movables()[0].robotDriveTimeSeconds, 0.5f));
    presentation.seekAction(undo, 1.0f);
    state = undo.after;
    presentation.finishAction(state);
    CHECK(near(presentation.movables()[0].robotDriveTimeSeconds, 1.0f));

    const auto cause = motion(state, 0, { 2, 0, 1 }, { 3, 0, 1 });
    const auto deferred = motion(cause.after, 0, { 3, 0, 1 }, { 4, 0, 1 });
    presentation.beginAction(cause, state);
    presentation.beginAction(deferred, state);
    CHECK(presentation.movables()[0].robotDriveSamples.size() == 2);
    presentation.seekAction(cause, 1.0f);
    state = cause.after;
    presentation.finishAction(state);
    CHECK(presentation.movables()[0].robotDriveSamples.size() == 1);
    presentation.seekAction(deferred, 0.0f);
    CHECK(near(presentation.movables()[0].robotDriveTimeSeconds, 2.0f));
    presentation.seekAction(deferred, 0.5f);
    const auto unrelated = motion(state, 1, { 6, 0, 1 }, { 7, 0, 1 });
    presentation.beginAction(unrelated, state);
    presentation.seekAction(unrelated, 1.0f);
    state.movables[1] = unrelated.after.movables[1];
    presentation.finishAction(state);
    presentation.seekAction(deferred, 0.75f);
    CHECK(near(presentation.movables()[0].robotDriveTimeSeconds, 2.75f));
    CHECK(near(presentation.movables()[1].robotDriveTimeSeconds, 1.0f));
    presentation.seekAction(deferred, 1.0f);
    state.movables[0] = deferred.after.movables[0];
    presentation.finishAction(state);
    CHECK(near(presentation.movables()[0].robotDriveTimeSeconds, 3.0f));
    CHECK(presentation.movables()[0].robotDriveSamples.empty());
    presentation.resetEntities(state);
    CHECK(near(presentation.movables()[0].robotDriveTimeSeconds, 0.0f));
}

void testRobotDriveIgnoresElevatorsAndPortalJumps()
{
    TEST("robot drive ignores elevators and portal jumps");
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({ { "........" }, { "C}      " } }, "robot drive portal");
    const GameState state = rules::initialState(puzzleBoard);
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    const EntityTarget target { EntityKind::Movable, state.movables[0].id };
    GameplaySession::Action action { .before = state, .after = state, .durationSeconds = 2.0f };
    action.presentation = { .durationSeconds = 2.0f,
        .motions = { { .target = target, .from = { 1, 0, 1 }, .to = { 1.5f, 0, 1 }, .durationSeconds = 0.5f },
            { .target = target, .from = { 7, 4, 1 }, .to = { 7, 3.5f, 1 }, .startSeconds = 0.5f, .durationSeconds = 0.5f },
            { .target = target, .from = { 7, 3.5f, 1 }, .to = { 7, 3.5f, 4 }, .startSeconds = 1.0f, .durationSeconds = 1.0f } } };
    presentation.beginAction(action, state);
    presentation.seekAction(action, 0.75f);
    CHECK(near(presentation.movables()[0].robotDriveTimeSeconds, 0.75f));
    presentation.seekAction(action, 1.5f);
    CHECK(near(presentation.movables()[0].robotDriveTimeSeconds, 1.0f));
    presentation.seekAction(action, 2.0f);
    CHECK(near(presentation.movables()[0].robotDriveTimeSeconds, 1.0f));
    presentation.finishAction(state);
    action.presentation.motions[0].from = { 1, 0, 1 };
    action.presentation.motions[0].to = { 0.5f, 0, 1 };
    action.presentation.motions[1].to = { 7, 4.5f, 1 };
    action.presentation.motions.resize(2);
    action.presentation.durationSeconds = 1.0f;
    presentation.beginAction(action, state);
    presentation.seekAction(action, 0.75f);
    CHECK(near(presentation.movables()[0].robotDriveTimeSeconds, 0.25f));
}

void testLinkedMovablesRenderScaledColorMatchedAuras()
{
    TEST("linkedMovablesRenderScaledColorMatchedAuras");
    const Vec3 blue { 0.2f, 0.4f, 1.0f };
    const Puzzle puzzleBoard = Puzzle::loadFromDefinition({
        .layers = { { "....." }, { "CR I " } },
        .objectLinks = {
            { .cell = { 1, 0, 1 }, .color = blue },
            { .cell = { 3, 0, 1 }, .color = blue },
        },
    }, "linked aura frame");
    const GameState state = rules::initialState(puzzleBoard);
    GameplayPresentation presentation;
    presentation.resetEntities(state);

    const RenderFrameData frame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(),
        .puzzle = puzzleBoard,
        .state = state,
        .moving = false,
        .projectedState = {},
        .presentation = presentation,
        .settings = PresentationSettings {},
    });
    CHECK(std::ranges::count_if(
        frame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.effect == RenderSurfaceEffect::LinkedObjectAura;
        }) == 2);
    for (const GameState::Movable& movable : state.movables) {
        const auto object = std::ranges::find_if(
            frame.tiles,
            [&](const RenderFrameData::Tile& tile) {
                return tile.cell == movable.cell &&
                    tile.effect == RenderSurfaceEffect::Standard &&
                    tile.model == testManifest().modelForTile(movable.type);
            });
        const auto aura = std::ranges::find_if(
            frame.tiles,
            [&](const RenderFrameData::Tile& tile) {
                return tile.cell == movable.cell &&
                    tile.effect == RenderSurfaceEffect::LinkedObjectAura;
            });
        CHECK(object != frame.tiles.end());
        CHECK(aura != frame.tiles.end());
        if (object == frame.tiles.end() || aura == frame.tiles.end()) {
            continue;
        }
        CHECK(aura->model == object->model);
        CHECK(near(aura->size.x, object->size.x * config::linkedObjectAuraScale));
        CHECK(near(aura->size.y, object->size.y * config::linkedObjectAuraScale));
        CHECK(near(aura->height, object->height * config::linkedObjectAuraScale));
        CHECK(near(
            aura->position.x + aura->size.x * 0.5f,
            object->position.x + object->size.x * 0.5f));
        CHECK(near(
            aura->position.y + aura->size.y * 0.5f,
            object->position.y + object->size.y * 0.5f));
        CHECK(near(aura->color.x, blue.x));
        CHECK(near(aura->color.y, blue.y));
        CHECK(near(aura->color.z, blue.z));
        CHECK(near(aura->color.w, config::linkedObjectAuraOpacity));
        CHECK(!aura->pickable);
        CHECK(!aura->showGrid);
        CHECK(!aura->affectsCameraFit);
        CHECK(object->interactionOutline);
        CHECK(!aura->interactionOutline);
    }
}

void testMirrorActivationBuildsBeamAndDestinationGhost()
{
    TEST("mirrorActivationBuildsBeamAndDestinationGhost");
    Puzzle::Definition definition { .layers = {
        {
            ".....",
            ".....",
            ".....",
            ".....",
            ".....",
        },
        {
            "     ",
            "     ",
            "  3  ",
            "     ",
            "  C  ",
        },
    } };
    definition.layers[1][2][0] = tileTypeToChar(TileType::PressurePlate);
    definition.tileRotations.push_back({ .cell = { 0, 2, 1 }, .quarterTurns = 1 });
    const Puzzle puzzleBoard = Puzzle::loadFromDefinition(definition, "mirror visualization");
    const GameState state = rules::initialState(puzzleBoard);
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    presentation.advanceClocks(0.75f, false);

    auto buildFrame = [&](bool moving) {
        return RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(),
            .puzzle = puzzleBoard,
            .state = state,
            .moving = moving,
            .projectedState = {},
            .presentation = presentation,
            .settings = {},
        });
    };
    const RenderFrameData frame = buildFrame(false);
    CHECK(near(frame.effectAnimationTimeSeconds, 0.75f));
    auto sameColor = [](Vec4 left, Vec4 right) {
        return near(left.x, right.x) &&
            near(left.y, right.y) &&
            near(left.z, right.z) &&
            near(left.w, right.w);
    };

    const auto ghost = std::ranges::find_if(
        frame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.effect == RenderSurfaceEffect::MirrorEnergy;
        });
    CHECK(ghost != frame.tiles.end());
    if (ghost != frame.tiles.end()) {
        CHECK(ghost->cell == (GridPosition3 { 0, 2, 1 }));
        CHECK(near(ghost->position.x, 0.0f));
        CHECK(near(ghost->position.y, 2.0f));
        CHECK(ghost->model == testManifest().playerModel());
        CHECK(ghost->animation == testManifest().playerIdleAnimation());
        CHECK(ghost->animationInstanceId != uint64_t { 0 });
        // The destination plate's appearance must not turn the reflected hero.
        CHECK(ghost->modelRotationQuarterTurns == presentation.players().front().facingQuarterTurns);
        CHECK(ghost->authoredRotationQuarterTurns == 0);
        CHECK(sameColor(ghost->color, config::mirrorGhostColor));
        CHECK(!ghost->interactionOutline);
    }

    const std::size_t energyFaceCount = std::ranges::count_if(
        frame.isoFaces,
        [&](const RenderFrameData::IsoFace& face) {
            return face.effect == RenderSurfaceEffect::MirrorEnergy;
        });
    // Two reflection legs, each with crossed halo and core ribbons.
    CHECK(energyFaceCount == 8);
    for (const RenderFrameData::IsoFace& face : frame.isoFaces) {
        if (face.effect != RenderSurfaceEffect::MirrorEnergy) {
            continue;
        }
        CHECK(face.translucent);
        CHECK(!face.castsShadows);
        // The beam shader relies on U following the entire reflection leg,
        // with matching endpoints on both sides and V across its width.
        const Vec3 along {
            face.vertices[1].x - face.vertices[0].x,
            face.vertices[1].y - face.vertices[0].y,
            face.vertices[1].z - face.vertices[0].z,
        };
        const Vec3 across {
            face.vertices[3].x - face.vertices[0].x,
            face.vertices[3].y - face.vertices[0].y,
            face.vertices[3].z - face.vertices[0].z,
        };
        CHECK(near(along.x, face.vertices[2].x - face.vertices[3].x));
        CHECK(near(along.y, face.vertices[2].y - face.vertices[3].y));
        CHECK(near(along.z, face.vertices[2].z - face.vertices[3].z));
        CHECK(along.x * along.x + along.y * along.y > 1.0f);
        CHECK(across.x * across.x + across.y * across.y +
            across.z * across.z > 0.0f);
        CHECK(near(along.x * across.x + along.y * across.y +
            along.z * across.z, 0.0f));
        CHECK(near((face.vertices[0].z + face.vertices[3].z) * 0.5f,
            1.0f + config::mirrorBeamElevation));
    }
    CHECK(std::ranges::any_of(
        frame.isoFaces,
        [&](const RenderFrameData::IsoFace& face) {
            return face.effect == RenderSurfaceEffect::MirrorEnergy &&
                sameColor(face.color, config::mirrorBeamHaloColor);
        }));
    CHECK(std::ranges::any_of(
        frame.isoFaces,
        [&](const RenderFrameData::IsoFace& face) {
            return face.effect == RenderSurfaceEffect::MirrorEnergy &&
                sameColor(face.color, config::mirrorBeamCoreColor);
        }));

    GameState moved = state;
    moved.players[0].cell = { 2, 3, 1 };
    GameplaySession::Action moveAction {
        .before = state,
        .after = moved,
        .durationSeconds = 1.0f,
        .facingDirection = MoveDirection::Up,
    };
    moveAction.presentation = presentation.buildActionPresentation(moveAction);
    presentation.beginAction(moveAction, moveAction.before);
    presentation.seekAction(moveAction, 0.5f);
    const RenderFrameData movingFrame =
        RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(),
            .puzzle = puzzleBoard,
            .state = state,
            .moving = true,
            .projectedState = moveAction.after,
            .presentation = presentation,
            .settings = {},
        });
    const auto movingGhost = std::ranges::find_if(
        movingFrame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.effect == RenderSurfaceEffect::MirrorEnergy;
        });
    CHECK(movingGhost != movingFrame.tiles.end());
    if (movingGhost != movingFrame.tiles.end()) {
        CHECK(near(movingGhost->position.x, 0.5f));
        CHECK(near(movingGhost->position.y, 2.0f));
    }
    CHECK(std::ranges::any_of(
        movingFrame.isoFaces,
        [](const RenderFrameData::IsoFace& face) {
            return face.effect == RenderSurfaceEffect::MirrorEnergy;
        }));

    presentation.resetEntities(state);
    GameState movedSideways = state;
    movedSideways.players[0].cell = { 3, 4, 1 };
    GameplaySession::Action sidewaysAction {
        .before = state,
        .after = movedSideways,
        .durationSeconds = 1.0f,
        .facingDirection = MoveDirection::Right,
    };
    sidewaysAction.presentation =
        presentation.buildActionPresentation(sidewaysAction);
    presentation.beginAction(sidewaysAction, sidewaysAction.before);
    presentation.seekAction(sidewaysAction, 0.1f);
    const RenderFrameData sidewaysFrame =
        RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(),
            .puzzle = puzzleBoard,
            .state = state,
            .moving = true,
            .projectedState = sidewaysAction.after,
            .presentation = presentation,
            .settings = {},
        });
    const auto sidewaysGhost = std::ranges::find_if(
        sidewaysFrame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.effect == RenderSurfaceEffect::MirrorEnergy;
        });
    CHECK(sidewaysGhost != sidewaysFrame.tiles.end());
    if (sidewaysGhost != sidewaysFrame.tiles.end()) {
        CHECK(near(sidewaysGhost->position.x, 0.0f));
        CHECK(near(sidewaysGhost->position.y, 2.0f));
        CHECK(sidewaysGhost->color.w > 0.0f);
        CHECK(sidewaysGhost->color.w < config::mirrorGhostColor.w);
    }

    const auto verticalBeam = std::ranges::find_if(
        sidewaysFrame.isoFaces,
        [&](const RenderFrameData::IsoFace& face) {
            if (face.effect != RenderSurfaceEffect::MirrorEnergy ||
                !near(face.color.x, config::mirrorBeamCoreColor.x) ||
                !near(face.color.y, config::mirrorBeamCoreColor.y) ||
                !near(face.color.z, config::mirrorBeamCoreColor.z) ||
                face.color.w <= 0.0f ||
                face.color.w >= config::mirrorBeamCoreColor.w) {
                return false;
            }
            float minX = face.vertices[0].x;
            float maxX = face.vertices[0].x;
            float minY = face.vertices[0].y;
            float maxY = face.vertices[0].y;
            for (Vec3 vertex : face.vertices) {
                minX = std::min(minX, vertex.x);
                maxX = std::max(maxX, vertex.x);
                minY = std::min(minY, vertex.y);
                maxY = std::max(maxY, vertex.y);
            }
            return maxY - minY > 1.0f && maxX - minX < 0.2f;
        });
    CHECK(verticalBeam != sidewaysFrame.isoFaces.end());
    if (verticalBeam != sidewaysFrame.isoFaces.end()) {
        float centerX = 0.0f;
        for (Vec3 vertex : verticalBeam->vertices) {
            centerX += vertex.x;
        }
        CHECK(near(centerX * 0.25f, 2.5f));
    }

    presentation.seekAction(sidewaysAction, 0.5f);
    const RenderFrameData fadedOutFrame =
        RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(),
            .puzzle = puzzleBoard,
            .state = state,
            .moving = true,
            .projectedState = sidewaysAction.after,
            .presentation = presentation,
            .settings = {},
        });
    CHECK(std::ranges::none_of(
        fadedOutFrame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.effect == RenderSurfaceEffect::MirrorEnergy;
        }));
    CHECK(std::ranges::none_of(
        fadedOutFrame.isoFaces,
        [](const RenderFrameData::IsoFace& face) {
            return face.effect == RenderSurfaceEffect::MirrorEnergy;
        }));

    // Movable previews retain the source object's authored appearance too.
    definition.layers[1][4][2] = tileTypeToChar(TileType::Crystal);
    definition.layers[1][0][4] = tileTypeToChar(TileType::Player);
    definition.tileRotations.push_back({ .cell = { 2, 4, 1 }, .quarterTurns = 3 });
    const Puzzle rockPuzzle = Puzzle::loadFromDefinition(definition, "rotated mirror movable");
    const GameState rockState = rules::initialState(rockPuzzle);
    presentation.resetEntities(rockState);
    const auto rockFrame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(), .puzzle = rockPuzzle, .state = rockState,
        .projectedState = rockState, .presentation = presentation, .settings = {},
    });
    const auto rockGhost = std::ranges::find_if(rockFrame.tiles, [](const auto& tile) {
        return tile.effect == RenderSurfaceEffect::MirrorEnergy &&
            tile.model == testManifest().modelForTile(TileType::Crystal);
    });
    CHECK(rockGhost != rockFrame.tiles.end());
    if (rockGhost != rockFrame.tiles.end()) CHECK(rockGhost->modelRotationQuarterTurns == 3);
}

void testMirrorPreviewOnlyShowsClosestUnitAcrossBothRays()
{
    TEST("mirrorPreviewOnlyShowsClosestUnitAcrossBothRays");
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({
        { ".....", ".....", ".....", ".....", "....." },
        { "     ", "     ", " \x01\x01 3", "    C", "     " },
    }, "closest mirror preview");
    GameState state = rules::initialState(puzzleBoard);
    GameplayPresentation presentation;
    const auto buildFrame = [&] {
        presentation.resetEntities(state);
        return RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(), .puzzle = puzzleBoard, .state = state,
            .projectedState = state, .presentation = presentation, .settings = {},
        });
    };
    const RenderFrameData frame = buildFrame();
    CHECK(std::ranges::count_if(frame.tiles, [](const auto& tile) {
        return tile.effect == RenderSurfaceEffect::MirrorEnergy;
    }) == 1);
    const auto ghost = std::ranges::find_if(frame.tiles, [](const auto& tile) {
        return tile.effect == RenderSurfaceEffect::MirrorEnergy;
    });
    CHECK(ghost != frame.tiles.end());
    if (ghost != frame.tiles.end()) {
        CHECK(ghost->model == testManifest().playerModel());
        CHECK(ghost->cell == (GridPosition3 { 3, 2, 1 }));
    }
    CHECK(std::ranges::count_if(frame.isoFaces, [](const auto& face) {
        return face.effect == RenderSurfaceEffect::MirrorEnergy;
    }) == 8);
    for (const auto& face : frame.isoFaces) {
        if (face.effect != RenderSurfaceEffect::MirrorEnergy) {
            continue;
        }
        // Ribbon centers must end at the hero, mirror or hero destination;
        // the more distant rocks must not extend either light-path leg.
        const Vec2 from {
            (face.vertices[0].x + face.vertices[3].x) * 0.5f,
            (face.vertices[0].y + face.vertices[3].y) * 0.5f,
        };
        const Vec2 to {
            (face.vertices[1].x + face.vertices[2].x) * 0.5f,
            (face.vertices[1].y + face.vertices[2].y) * 0.5f,
        };
        CHECK((near(from.x, 4.5f) && near(from.y, 3.5f) &&
                  near(to.x, 4.5f) && near(to.y, 2.5f)) ||
            (near(from.x, 4.5f) && near(from.y, 2.5f) &&
                near(to.x, 3.5f) && near(to.y, 2.5f)));
    }

    // Moving a rock closer and the hero farther reverses the selected model.
    for (auto& movable : state.movables) {
        if (movable.cell == (GridPosition3 { 2, 2, 1 })) {
            movable.cell = { 3, 2, 1 };
        }
    }
    state.players[0].cell = { 4, 4, 1 };
    const RenderFrameData rockFrame = buildFrame();
    CHECK(std::ranges::count_if(rockFrame.tiles, [](const auto& tile) {
        return tile.effect == RenderSurfaceEffect::MirrorEnergy;
    }) == 1);
    CHECK(std::ranges::any_of(rockFrame.tiles, [](const auto& tile) {
        return tile.effect == RenderSurfaceEffect::MirrorEnergy &&
            tile.model == testManifest().modelForTile(TileType::Crystal) &&
            tile.cell == (GridPosition3 { 4, 3, 1 });
    }));
}

void testInvalidMirrorPreviewsUseRedRaysAndGhosts()
{
    TEST("invalidMirrorPreviewsUseRedRaysAndGhosts");
    const std::vector<std::vector<std::string>> unitLayers {
        { "     ", "     ", "\x01 3  ", "     ", "  C  " },
        { "     ", "     ", "  3  ", "  #  ", "  C  " },
        { "     ", "     ", " #3  ", "     ", "  C  " },
        { "     ", "     ", "  3  ", "     ", "  C  " },
    };
    const auto sameColor = [](Vec4 left, Vec4 right) {
        return near(left.x, right.x) && near(left.y, right.y) &&
            near(left.z, right.z) && near(left.w, right.w);
    };
    for (std::size_t index = 0; index < unitLayers.size(); ++index) {
        std::vector<std::string> ground(5, ".....");
        if (index == 3) {
            ground[2][0] = ' ';
        }
        const Puzzle puzzleBoard = Puzzle::loadFromLayers({
            ground, unitLayers[index],
        }, "invalid mirror ray preview");
        const GameState state = rules::initialState(puzzleBoard);
        GameplayPresentation presentation;
        presentation.resetEntities(state);
        const RenderFrameData frame = RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(), .puzzle = puzzleBoard, .state = state,
            .projectedState = state, .presentation = presentation, .settings = {},
        });
        if (index == 1) {
            // The wall hides the source entirely; neither live nor cached
            // previews may show a ghost or beam through it.
            CHECK(std::ranges::none_of(frame.tiles, [](const auto& tile) {
                return tile.effect == RenderSurfaceEffect::MirrorEnergy;
            }));
            CHECK(std::ranges::none_of(frame.isoFaces, [](const auto& face) {
                return face.effect == RenderSurfaceEffect::MirrorEnergy;
            }));
            GameplaySession session;
            session.reset(puzzleBoard);
            CHECK(session.invalidMirrorPreview(puzzleBoard).entities.empty());
            CHECK(session.invalidMirrorBeams(puzzleBoard).empty());
            continue;
        }
        const int expectedGhosts = index == 0 ? 2 : 1;
        CHECK(std::ranges::count_if(frame.tiles, [](const auto& tile) {
            return tile.effect == RenderSurfaceEffect::MirrorEnergy;
        }) == expectedGhosts);
        CHECK(std::ranges::any_of(frame.tiles, [&](const auto& tile) {
            return tile.effect == RenderSurfaceEffect::MirrorEnergy &&
                tile.model == testManifest().playerModel() &&
                tile.cell == (GridPosition3 { 0, 2, 1 }) &&
                sameColor(tile.color, config::mirrorInvalidGhostColor) &&
                near(tile.baseElevation, 1.0f) &&
                tile.modelRotationQuarterTurns == presentation.players()[0].facingQuarterTurns;
        }));
        if (index == 0) {
            CHECK(std::ranges::any_of(frame.tiles, [&](const auto& tile) {
                return tile.effect == RenderSurfaceEffect::MirrorEnergy &&
                    tile.model == testManifest().modelForTile(TileType::Crystal) &&
                    tile.cell == (GridPosition3 { 2, 4, 1 }) &&
                    sameColor(tile.color, config::mirrorInvalidGhostColor);
            }));
        }
        for (const auto& tile : frame.tiles) {
            if (tile.effect != RenderSurfaceEffect::MirrorEnergy) {
                continue;
            }
            CHECK(sameColor(tile.color, config::mirrorInvalidGhostColor));
            CHECK(tile.color.w > 0.0f && tile.color.w < 1.0f);
            CHECK(!tile.showGrid);
            CHECK(!tile.affectsCameraFit);
            CHECK(!tile.interactionOutline);
        }
        CHECK(std::ranges::any_of(frame.isoFaces, [&](const auto& face) {
            return face.effect == RenderSurfaceEffect::MirrorEnergy &&
                sameColor(face.color, config::mirrorInvalidBeamCoreColor);
        }));
        CHECK(std::ranges::any_of(frame.isoFaces, [&](const auto& face) {
            return face.effect == RenderSurfaceEffect::MirrorEnergy &&
                sameColor(face.color, config::mirrorInvalidBeamHaloColor);
        }));
        for (const auto& face : frame.isoFaces) {
            if (face.effect != RenderSurfaceEffect::MirrorEnergy) {
                continue;
            }
            CHECK(face.translucent);
            CHECK(!face.castsShadows);
            CHECK(sameColor(face.color, config::mirrorInvalidBeamCoreColor) ||
                sameColor(face.color, config::mirrorInvalidBeamHaloColor));
        }

        // Live gameplay supplies owning previews cached by the session.
        // It must show the same invalid paths as the uncached builder.
        GameplaySession session;
        session.reset(puzzleBoard);
        const auto& cachedActivation = session.activationPreview(puzzleBoard);
        const auto& cachedInvalidBeams = session.invalidMirrorBeams(puzzleBoard);
        const auto& cachedInvalid = session.invalidMirrorPreview(puzzleBoard);
        const RenderFrameData cachedFrame = RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(), .puzzle = puzzleBoard, .state = session.state(),
            .projectedState = session.state(), .presentation = presentation, .settings = {},
            .cachedActivationPreviews = true,
            .activationPreview = cachedActivation ? &*cachedActivation : nullptr,
            .invalidMirrorBeams = cachedInvalidBeams,
            .invalidMirrorEntities = cachedInvalid.entities,
        });
        CHECK(std::ranges::count_if(cachedFrame.tiles, [](const auto& tile) {
            return tile.effect == RenderSurfaceEffect::MirrorEnergy;
        }) == expectedGhosts);
        CHECK(std::ranges::any_of(cachedFrame.tiles, [&](const auto& tile) {
            return tile.effect == RenderSurfaceEffect::MirrorEnergy &&
                tile.model == testManifest().playerModel() &&
                tile.cell == (GridPosition3 { 0, 2, 1 }) &&
                sameColor(tile.color, config::mirrorInvalidGhostColor);
        }));
        for (const auto& tile : cachedFrame.tiles) {
            if (tile.effect == RenderSurfaceEffect::MirrorEnergy) {
                CHECK(sameColor(tile.color, config::mirrorInvalidGhostColor));
            }
        }
        CHECK(std::ranges::any_of(cachedFrame.isoFaces, [&](const auto& face) {
            return face.effect == RenderSurfaceEffect::MirrorEnergy &&
                sameColor(face.color, config::mirrorInvalidBeamCoreColor);
        }));
        CHECK(std::ranges::count_if(cachedFrame.isoFaces, [](const auto& face) {
            return face.effect == RenderSurfaceEffect::MirrorEnergy;
        }) == std::ranges::count_if(frame.isoFaces, [](const auto& face) {
            return face.effect == RenderSurfaceEffect::MirrorEnergy;
        }));
    }
}

void testOpenGatesInWaterDrawWater()
{
    TEST("an open gate in water draws a level surface, and a closed one none");
    for (const bool open : { false, true }) {
        const auto puzzle = Puzzle::loadFromDefinition({
            .layers = { { "....", "....", "...." }, { "....", ".GW.", "...." }, { "C   ", "    ", "    " } },
            .gates = { { .cell = { 1, 1, 1 }, .startOpen = open } },
        }, "gate in water");
        const GameState state = rules::initialState(puzzle);
        GameplayPresentation presentation;
        presentation.resetEntities(state);
        const PresentationSettings settings;
        const GameplaySession::Action action;
        const auto frame = RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(),
            .puzzle = puzzle,
            .state = state,
            .moving = false,
            .projectedState = action.after,
            .presentation = presentation,
            .settings = settings,
        });
        CHECK(frame.waterSurfaces.size() == (open ? 2 : 1));
        // The water has a side at the closed gate alone.
        for (const auto& water : frame.waterSurfaces) {
            CHECK((water.exposedSides != 0) != open);
            CHECK(water.elevation == frame.waterSurfaces.front().elevation);
        }
    }
}

void testGameplayFrameBuildsProceduralWaterSurface()
{
    TEST("gameplayFrameBuildsProceduralWaterSurface");
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({
        { ".W#" },
        { "C  " },
    }, "procedural water frame");
    GameState state = stateWithPlayer(puzzleBoard.playerStart());

    GameplayPresentation presentation;
    presentation.resetEntities(state);
    presentation.advanceClocks(0.75f, false);

    PresentationSettings settings;
    settings.water.surfaceColor = { 0.12f, 0.24f, 0.36f, 0.48f };
    settings.water.underwaterCausticStrength = 0.61f;
    settings.water.refractionStrength = 0.0042f;
    settings.water.reflectionStrength = 0.73f;
    settings.water.reflectionMaxDistance = 9.5f;
    settings.water.visualizeCausticsOnly = true;
    const GameplaySession::Action action;
    const RenderFrameData frame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(),
        .puzzle = puzzleBoard,
        .state = state,
        .moving = false,
        .projectedState = action.after,
        .presentation = presentation,
        .settings = settings,
    });

    CHECK(frame.waterSurfaces.size() == 1);
    if (!frame.waterSurfaces.empty()) {
        const RenderFrameData::WaterSurface& water =
            frame.waterSurfaces.front();
        CHECK((water.cell == GridPosition3 { 1, 0, 0 }));
        CHECK(near(water.position.x, 1.0f));
        CHECK(near(water.position.y, 0.0f));
        CHECK(near(
            water.elevation,
            1.0f - config::waterDepthBelowGround));
        CHECK(near(water.color.x, settings.water.surfaceColor.x));
        CHECK(near(water.color.w, settings.water.surfaceColor.w));
        const uint32_t expectedShorelineMask =
            waterShorelineBit(WaterShorelineEdge::NegativeX) |
            waterShorelineBit(WaterShorelineEdge::PositiveX);
        CHECK(water.shorelineMask == expectedShorelineMask);
        CHECK(water.exposedSides == (waterShorelineBit(WaterShorelineEdge::NegativeY) |
            waterShorelineBit(WaterShorelineEdge::PositiveY)));
        CHECK(near(water.sideBaseElevation, 0.0f));
    }
    // Only the two banks have ground-colored lips above the waterline.
    CHECK(frame.isoFaces.size() == 2);
    for (const auto& face : frame.isoFaces) {
        CHECK(std::abs(face.normal.x) == 1.0f);
        CHECK(near(face.vertices[0].z, 1.0f - config::waterDepthBelowGround));
        CHECK(near(face.vertices[2].z, 1.0f));
    }
    CHECK(near(
        frame.waterRendering.underwaterCausticStrength,
        settings.water.underwaterCausticStrength));
    CHECK(near(
        frame.waterRendering.refractionStrength,
        settings.water.refractionStrength));
    CHECK(near(
        frame.waterRendering.reflectionStrength,
        settings.water.reflectionStrength));
    CHECK(near(
        frame.waterRendering.reflectionMaxDistance,
        settings.water.reflectionMaxDistance));
    CHECK(frame.waterRendering.visualizeCausticsOnly);
    CHECK(near(frame.waterAnimationTimeSeconds, 0.75f));
    CHECK(std::ranges::none_of(
        frame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.cell == GridPosition3 { 1, 0, 0 };
        }));

    state.movables.push_back({
        .type = TileType::Rock,
        .cell = { 1, 0, 1 },
        .fallen = true,
    });
    const RenderFrameData filledFrame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(),
        .puzzle = puzzleBoard,
        .state = state,
        .moving = false,
        .projectedState = action.after,
        .presentation = presentation,
        .settings = settings,
    });
    CHECK(filledFrame.waterSurfaces.size() == frame.waterSurfaces.size());
    CHECK(filledFrame.waterSurfaces[0].shorelineMask == frame.waterSurfaces[0].shorelineMask);
    CHECK(filledFrame.waterSurfaces[0].exposedSides == frame.waterSurfaces[0].exposedSides);
}

void testRaisedWaterHasOnlyExteriorSides()
{
    TEST("raisedWaterHasOnlyExteriorSides");
    constexpr GridPosition3 left { 1, 1, 1 };
    constexpr GridPosition3 right { 2, 1, 1 };
    const auto board = Puzzle::loadFromLayers({
        { "....", "....", "...." },
        { "C   ", " WW ", "    " },
    }, "raised pool");
    const auto state = rules::initialState(board);
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    auto frame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(), .puzzle = board, .state = state,
        .projectedState = state, .presentation = presentation, .settings = {},
    });
    const auto checkPool = [&](const RenderFrameData& data) {
        CHECK(data.waterSurfaces.size() == 2);
        CHECK(data.isoFaces.empty());
        for (const auto& water : data.waterSurfaces) {
            const auto shared = water.cell == left
                ? WaterShorelineEdge::PositiveX : WaterShorelineEdge::NegativeX;
            CHECK(water.exposedSides == (15U ^ waterShorelineBit(shared)));
            CHECK(near(water.sideBaseElevation, 1.0f));
        }
    };
    checkPool(frame);
    // Look from opposite corners to exercise the winding of all four sides.
    for (const float sign : { -1.0f, 1.0f }) {
        frame.cameraOverride = RenderFrameData::CameraOverride {
            .position = { 2.0f + sign * 4.0f, 1.5f + sign * 4.0f, 5.0f },
            .forward = { -sign * 4.0f, -sign * 4.0f, -3.5f },
        };
        PreparedRenderScene scene;
        IsoScenePreparer().prepare(frame, { 1280, 720 }, scene);
        int sides = 0;
        for (const auto index : scene.translucentFaceIndices) {
            const auto& face = scene.isoFaces[index];
            if (face.material != PreparedSurfaceMaterial::Water || face.normal.z != 0) continue;
            ++sides;
            CHECK(!face.pickable);
            CHECK(face.normal.x == sign || face.normal.y == sign);
            CHECK(near(face.worldVertices[0].z, 1.0f));
            CHECK(near(face.worldVertices[3].z, 2.0f - config::waterDepthBelowGround));
        }
        CHECK(sides == 3);
        for (const auto& item : scene.renderables) {
            if (item.kind == PreparedRenderable::Kind::WaterSurface) {
                CHECK(near(item.worldBounds.minimum.z, 1.0f));
                CHECK(near(item.worldBounds.maximum.z, 2.0f - config::waterDepthBelowGround));
            }
        }
    }
    PuzzleEditor editor;
    editor.newDocument(4, 3, false);
    CHECK(editor.setCell(left, TileType::Water));
    CHECK(editor.setCell(right, TileType::Water));
    CHECK(editor.setCell(right, TileType::StreamRight));
    checkPool(RenderFrameBuilder::buildEditor({
        .manifest = testManifest(), .editor = editor, .settings = {},
    }));

    // A raised cell over more water reaches the lower waterline.
    CHECK(editor.setCell({ 1, 1, 0 }, TileType::Water));
    const auto stacked = RenderFrameBuilder::buildEditor({
        .manifest = testManifest(), .editor = editor, .settings = {},
    });
    const auto upper = std::ranges::find(stacked.waterSurfaces, left,
        &RenderFrameData::WaterSurface::cell);
    CHECK(upper != stacked.waterSurfaces.end() &&
        near(upper->sideBaseElevation, 1.0f - config::waterDepthBelowGround));
}

void testWaterStreamCornersAndConnectedBoundaries()
{
    TEST("waterStreamCornersAndConnectedBoundaries");
    using renderFrameParts::streamBoundaryMaskForWaterCell;
    using renderFrameParts::waterStreamFlowForCell;
    constexpr std::array<TileType, 4> streams {
        TileType::StreamUp, TileType::StreamRight,
        TileType::StreamDown, TileType::StreamLeft,
    };
    constexpr std::array<GridPosition, 4> offsets {
        GridPosition { 0, -1 }, GridPosition { 1, 0 },
        GridPosition { 0, 1 }, GridPosition { -1, 0 },
    };
    constexpr GridPosition3 center { 1, 1, 0 };
    std::array<TileType, 9> cells;
    const auto tileAt = [&](GridPosition3 cell) {
        return cell.z == 0 && cell.x >= 0 && cell.x < 3 && cell.y >= 0 && cell.y < 3
            ? cells[static_cast<std::size_t>(cell.y * 3 + cell.x)] : TileType::Air;
    };
    const auto put = [&](GridPosition3 cell, TileType tile) {
        cells[static_cast<std::size_t>(cell.y * 3 + cell.x)] = tile;
    };
    const auto adjacent = [&](uint32_t edge) {
        return GridPosition3 { center.x + offsets[edge].x,
            center.y + offsets[edge].y, center.z };
    };
    struct Corner { uint32_t incoming; uint32_t outgoing; uint32_t flow; };
    constexpr std::array corners {
        Corner { 0, 1, 5 }, Corner { 1, 2, 6 },
        Corner { 2, 3, 7 }, Corner { 3, 0, 8 },
        Corner { 0, 3, 9 }, Corner { 1, 0, 10 },
        Corner { 2, 1, 11 }, Corner { 3, 2, 12 },
    };
    for (const Corner corner : corners) {
        cells.fill(TileType::Water);
        const uint32_t entrance = (corner.incoming + 2) % 4;
        const GridPosition3 feeder = adjacent(entrance);
        const GridPosition3 receiver = adjacent(corner.outgoing);
        put(feeder, streams[corner.incoming]);
        put(center, streams[corner.outgoing]);
        put(receiver, streams[corner.outgoing]);
        const uint32_t expectedMask = 15U ^ (1U << entrance) ^ (1U << corner.outgoing);
        CHECK(waterStreamFlowForCell(center, tileAt) == corner.flow);
        CHECK(streamBoundaryMaskForWaterCell(center, tileAt(center), tileAt) == expectedMask);
        CHECK((streamBoundaryMaskForWaterCell(feeder, tileAt(feeder), tileAt) &
            (1U << corner.incoming)) == 0);
        CHECK((streamBoundaryMaskForWaterCell(receiver, tileAt(receiver), tileAt) &
            (1U << ((corner.outgoing + 2) % 4))) == 0);

        std::vector<std::string> rows(3, std::string(3, 'W'));
        PuzzleEditor editor;
        editor.newDocument(3, 3, false);
        for (int y = 0; y < 3; ++y) {
            for (int x = 0; x < 3; ++x) {
                const TileType tile = tileAt({ x, y, 0 });
                rows[static_cast<std::size_t>(y)][static_cast<std::size_t>(x)] = tileTypeToChar(tile);
                if (tileTypeIsWaterStream(tile)) {
                    CHECK(editor.setCell({ x, y, 0 }, TileType::Water));
                }
                CHECK(editor.setCell({ x, y, 0 }, tile));
            }
        }
        const Puzzle puzzleBoard = Puzzle::loadFromLayers({ rows, { "C  ", "   ", "   " } },
            "all water stream corners");
        const GameState state = rules::initialState(puzzleBoard);
        GameplayPresentation presentation;
        presentation.resetEntities(state);
        const auto checkFrame = [&](const RenderFrameData& frame, bool preview = false) {
            const auto water = std::ranges::find_if(frame.waterSurfaces, [&](const auto& surface) {
                return surface.cell == center && surface.isEditorPreview == preview;
            });
            CHECK(water != frame.waterSurfaces.end());
            if (water != frame.waterSurfaces.end()) {
                CHECK(water->streamDirection == corner.flow);
                CHECK(water->streamBoundaryMask == expectedMask);
            }
        };
        checkFrame(RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(), .puzzle = puzzleBoard, .state = state,
            .projectedState = state, .presentation = presentation, .settings = {},
        }));
        checkFrame(RenderFrameBuilder::buildEditor({
            .manifest = testManifest(), .editor = editor, .settings = {},
        }));
        CHECK(editor.setCell(center, TileType::Water));
        checkFrame(RenderFrameBuilder::buildEditor({
            .manifest = testManifest(), .editor = editor, .settings = {},
            .hoverCell = center, .editorPreviewTile = streams[corner.outgoing],
        }), true);
    }

    for (uint32_t outgoing = 0; outgoing < streams.size(); ++outgoing) {
        cells.fill(TileType::Water);
        put(center, streams[outgoing]);
        // Two side feeders are ambiguous, so neither receives a curved join.
        for (const uint32_t incoming : { (outgoing + 1) % 4, (outgoing + 3) % 4 }) {
            put(adjacent((incoming + 2) % 4), streams[incoming]);
        }
        CHECK(waterStreamFlowForCell(center, tileAt) == outgoing + 1);
        CHECK(streamBoundaryMaskForWaterCell(center, tileAt(center), tileAt) == 15U);
        // A straight feeder takes precedence over both side feeders.
        put(adjacent((outgoing + 2) % 4), streams[outgoing]);
        put(adjacent(outgoing), streams[outgoing]);
        CHECK(waterStreamFlowForCell(center, tileAt) == outgoing + 1);
        CHECK(streamBoundaryMaskForWaterCell(center, tileAt(center), tileAt) ==
            (15U ^ (1U << outgoing) ^ (1U << ((outgoing + 2) % 4))));
    }
    cells.fill(TileType::Water);
    CHECK(waterStreamFlowForCell(center, tileAt) == 0);
    CHECK(streamBoundaryMaskForWaterCell(center, TileType::Water, tileAt) == 0);
    put(center, TileType::StreamRight);
    put(adjacent(0), TileType::StreamRight);
    CHECK(streamBoundaryMaskForWaterCell(center, tileAt(center), tileAt) == 15U);
}

void testEditorWaterMechanicPreviewsRequireWater()
{
    TEST("editorWaterMechanicPreviewsRequireWater");
    PuzzleEditor editor;
    editor.newDocument(3, 3, false);
    for (int y = 0; y < 3; ++y) {
        for (int x = 0; x < 3; ++x) {
            CHECK(editor.setCell({ x, y, 0 }, TileType::Water));
        }
    }
    CHECK(editor.setCell({ 0, 0, 0 }, TileType::Ground));
    CHECK(editor.setCell({ 2, 0, 1 }, TileType::Rock));
    CHECK(editor.setCell({ 1, 2, 0 }, TileType::StreamUp));
    CHECK(editor.setCell({ 2, 1, 0 }, TileType::StreamRight));
    CHECK(editor.setCell({ 0, 1, 0 }, TileType::StreamLeft));
    constexpr GridPosition3 center { 1, 1, 0 };
    const auto build = [&](GridPosition3 hover, bool deleting = false) {
        return RenderFrameBuilder::buildEditor({
            .manifest = testManifest(), .editor = editor, .settings = {},
            .hoverCell = hover, .deleting = deleting,
        });
    };
    const auto surfaceAt = [](const RenderFrameData& frame, GridPosition3 cell) {
        return std::ranges::find(frame.waterSurfaces, cell,
            &RenderFrameData::WaterSurface::cell);
    };
    const auto hasTilePreview = [](const RenderFrameData& frame, GridPosition3 cell) {
        return std::ranges::any_of(frame.tiles, [&](const auto& tile) {
            return tile.cell == cell && tile.isEditorPreview && !tile.pickOnly;
        });
    };

    editor.setSelectedTile(TileType::StreamRight);
    const auto right = build(center);
    CHECK(std::ranges::count(right.waterSurfaces, center,
        &RenderFrameData::WaterSurface::cell) == 1);
    const auto rightCenter = surfaceAt(right, center);
    CHECK(rightCenter != right.waterSurfaces.end());
    if (rightCenter != right.waterSurfaces.end()) {
        CHECK(rightCenter->isEditorPreview);
        CHECK(rightCenter->streamDirection == 5);
        CHECK(near(rightCenter->elevation, 1.0f - config::waterDepthBelowGround));
    }
    const auto rightReceiver = surfaceAt(right, { 2, 1, 0 });
    CHECK(rightReceiver != right.waterSurfaces.end());
    if (rightReceiver != right.waterSurfaces.end()) {
        CHECK((rightReceiver->streamBoundaryMask &
            waterShorelineBit(WaterShorelineEdge::NegativeX)) == 0);
    }

    editor.rotateSelectedTile(2);
    const auto left = build(center);
    const auto leftCenter = surfaceAt(left, center);
    CHECK(leftCenter != left.waterSurfaces.end());
    if (leftCenter != left.waterSurfaces.end()) CHECK(leftCenter->streamDirection == 9);
    const auto leftReceiver = surfaceAt(left, { 0, 1, 0 });
    CHECK(leftReceiver != left.waterSurfaces.end());
    if (leftReceiver != left.waterSurfaces.end()) {
        CHECK((leftReceiver->streamBoundaryMask &
            waterShorelineBit(WaterShorelineEdge::PositiveX)) == 0);
    }
    const auto disconnectedRight = surfaceAt(left, { 2, 1, 0 });
    CHECK(disconnectedRight != left.waterSurfaces.end());
    if (disconnectedRight != left.waterSurfaces.end()) {
        CHECK((disconnectedRight->streamBoundaryMask &
            waterShorelineBit(WaterShorelineEdge::NegativeX)) != 0);
    }

    const auto dryStream = build({ 0, 0, 0 });
    CHECK(std::ranges::none_of(dryStream.waterSurfaces, [](const auto& water) {
        return water.isEditorPreview;
    }));
    CHECK(std::ranges::any_of(dryStream.tiles, [](const auto& tile) {
        return tile.cell == GridPosition3 { 0, 0, 0 } &&
            !tile.isEditorPreview && !tile.pickOnly;
    }));
    const auto untouchedCenter = surfaceAt(dryStream, center);
    CHECK(untouchedCenter != dryStream.waterSurfaces.end());
    if (untouchedCenter != dryStream.waterSurfaces.end()) {
        CHECK(!untouchedCenter->isEditorPreview && untouchedCenter->streamDirection == 0);
    }

    editor.setActiveLayer(1);
    editor.setLayerLocked(true);
    CHECK(std::ranges::none_of(build(center).waterSurfaces, [](const auto& water) {
        return water.isEditorPreview;
    }));
    editor.setActiveLayer(0);
    const auto lockedWater = build(center);
    const auto lockedSurface = surfaceAt(lockedWater, center);
    CHECK(lockedSurface != lockedWater.waterSurfaces.end());
    if (lockedSurface != lockedWater.waterSurfaces.end()) {
        CHECK(lockedSurface->isEditorPreview);
    }
    editor.setLayerLocked(false);

    // Configured water layers count as water even without an authored W.
    editor.setWaterLayer(0);
    CHECK(editor.setCell({ 2, 2, 0 }, TileType::Air));
    const auto implicitWaterStream = build({ 2, 2, 0 });
    const auto implicitSurface = surfaceAt(implicitWaterStream, { 2, 2, 0 });
    CHECK(implicitSurface != implicitWaterStream.waterSurfaces.end());
    if (implicitSurface != implicitWaterStream.waterSurfaces.end()) {
        CHECK(implicitSurface->isEditorPreview);
    }

    editor.setSelectedTile(TileType::LilyPad);
    const auto lilyPreview = build({ 2, 2, 1 });
    CHECK(hasTilePreview(lilyPreview, { 2, 2, 1 }));
    const auto pad = std::ranges::find_if(lilyPreview.tiles, [](const auto& tile) {
        return tile.cell == GridPosition3 { 2, 2, 1 } && tile.isEditorPreview;
    });
    if (pad != lilyPreview.tiles.end()) {
        CHECK(near(pad->baseElevation, 1.0f - config::waterDepthBelowGround +
            renderFrameParts::lilyPadBob({ 2.0f, 2.0f }, 0.0f)));
    }
    CHECK(!hasTilePreview(build({ 0, 0, 1 }), { 0, 0, 1 }));
    CHECK(!hasTilePreview(build({ 2, 0, 1 }), { 2, 0, 1 }));
    CHECK(editor.setCell({ 1, 1, 1 }, TileType::LilyPad));
    CHECK(editor.beginMove({ 1, 1, 1 }));
    editor.setSelectedTile(TileType::StreamRight);
    CHECK(hasTilePreview(build({ 2, 2, 1 }), { 2, 2, 1 }));
    CHECK(!hasTilePreview(build({ 0, 0, 1 }), { 0, 0, 1 }));
    editor.cancelMove();

    // A later support edit must not hide an existing leaf or prevent deleting it.
    CHECK(editor.setCell(center, TileType::Ground));
    editor.setSelectedTile(TileType::LilyPad);
    const auto unsupported = build({ 1, 1, 1 });
    CHECK(!hasTilePreview(unsupported, { 1, 1, 1 }));
    CHECK(std::ranges::any_of(unsupported.tiles, [](const auto& tile) {
        return tile.cell == GridPosition3 { 1, 1, 1 } &&
            !tile.isEditorPreview && !tile.pickOnly;
    }));
    CHECK(hasTilePreview(build({ 1, 1, 1 }, true), { 1, 1, 1 }));
}

void testWaterStreamsAndFloatingLilyPadPresentation()
{
    TEST("waterStreamsAndFloatingLilyPadPresentation");
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({
        { "\"\"'W" }, { "$   " }, { "C   " },
    }, "floating lily pad presentation");
    const GameState state = rules::initialState(puzzleBoard);
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    const auto build = [&](const GameState& projected = GameState {}) {
        return RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(), .puzzle = puzzleBoard, .state = state,
            .moving = true, .projectedState = projected,
            .presentation = presentation, .settings = {},
        });
    };
    const auto frame = build();
    CHECK(frame.waterSurfaces.size() == 4);
    if (frame.waterSurfaces.size() != 4) return;
    CHECK(frame.waterSurfaces[0].streamDirection == 2);
    CHECK(frame.waterSurfaces[1].streamDirection == 2);
    CHECK(frame.waterSurfaces[2].streamDirection == 10);
    CHECK(frame.waterSurfaces[3].streamDirection == 0);
    CHECK((frame.waterSurfaces[0].streamBoundaryMask &
        waterShorelineBit(WaterShorelineEdge::PositiveX)) == 0);
    CHECK((frame.waterSurfaces[1].streamBoundaryMask &
        waterShorelineBit(WaterShorelineEdge::NegativeX)) == 0);
    CHECK((frame.waterSurfaces[1].streamBoundaryMask &
        waterShorelineBit(WaterShorelineEdge::PositiveX)) == 0);
    CHECK((frame.waterSurfaces[2].streamBoundaryMask &
        waterShorelineBit(WaterShorelineEdge::NegativeX)) == 0);
    CHECK(std::ranges::all_of(frame.waterSurfaces, [&](const auto& water) {
        return near(water.elevation, 1.0f - config::waterDepthBelowGround);
    }));

    const auto padTile = [](const RenderFrameData& rendered) {
        return std::ranges::find_if(rendered.tiles, [](const auto& tile) {
            return tile.cell.z == 1 && tile.cell.x == 0 && !tile.pickOnly && !tile.isPrimaryPlayer;
        });
    };
    const auto heroTile = [](const RenderFrameData& rendered) {
        return std::ranges::find_if(rendered.tiles, [](const auto& tile) {
            return tile.isPrimaryPlayer;
        });
    };
    const auto pad = padTile(frame);
    const auto hero = heroTile(frame);
    CHECK(pad != frame.tiles.end());
    CHECK(hero != frame.tiles.end());
    if (pad == frame.tiles.end() || hero == frame.tiles.end()) return;
    CHECK(near(pad->baseElevation, frame.waterSurfaces[0].elevation));
    CHECK(near(hero->baseElevation - pad->baseElevation, config::lilyPadRideHeight));
    CHECK(!pad->showGrid);

    presentation.advanceClocks(0.6f, false);
    const auto bobbed = build();
    const auto bobbedPad = padTile(bobbed);
    const auto bobbedHero = heroTile(bobbed);
    CHECK(bobbedPad != bobbed.tiles.end() && bobbedHero != bobbed.tiles.end());
    if (bobbedPad != bobbed.tiles.end() && bobbedHero != bobbed.tiles.end()) {
        CHECK(!near(bobbedPad->baseElevation, pad->baseElevation));
        CHECK(near(bobbedHero->baseElevation - bobbedPad->baseElevation,
            config::lilyPadRideHeight));
        CHECK(std::abs(bobbedPad->baseElevation - frame.waterSurfaces[0].elevation) < 0.015f);
    }

    GameState arrived = state;
    arrived.movables[0].cell.x = 1;
    arrived.players[0].cell.x = 1;
    GameplaySession::Action action { .before = state, .after = arrived, .durationSeconds = 1.0f };
    action.presentation = presentation.buildActionPresentation(action, &puzzleBoard);
    presentation.beginAction(action, state);
    presentation.seekAction(action, 0.5f);
    const auto carried = build(arrived);
    const auto carriedPad = padTile(carried);
    const auto carriedHero = heroTile(carried);
    CHECK(carriedPad != carried.tiles.end() && carriedHero != carried.tiles.end());
    if (carriedPad != carried.tiles.end() && carriedHero != carried.tiles.end()) {
        CHECK(near(carriedHero->position.x, carriedPad->position.x));
        CHECK(near(carriedHero->baseElevation - carriedPad->baseElevation,
            config::lilyPadRideHeight));
    }

    IsoScenePreparer preparer;
    PreparedRenderScene scene;
    preparer.prepare(frame, { 1280.0f, 720.0f }, scene);
    bool foundLeafPickFace = false;
    for (const auto faceIndex : scene.pickFaceIndices) {
        const auto& face = scene.isoFaces[faceIndex];
        if (face.cell != GridPosition3 { 0, 0, 1 }) continue;
        // The hero on it is in the same cell.
        foundLeafPickFace |= std::ranges::all_of(face.worldVertices, [&](const auto& point) {
            return point.z <= pad->baseElevation + config::lilyPadPickHeight + 0.0001f;
        });
    }
    CHECK(foundLeafPickFace);
    const auto padTransform = IsoScenePreparer::modelTransformPoints(*pad);
    CHECK(near(padTransform.zPoint.z - padTransform.origin.z, 1.0f));
    CHECK(std::ranges::any_of(scene.isoFaces, [](const auto& face) {
        return face.material == PreparedSurfaceMaterial::Water &&
            face.streamDirection == 2;
    }));

    const Puzzle bankPuzzle = Puzzle::loadFromLayers({
        { ".W" }, { "C$" }, { "  " },
    }, "lily pad boarding height");
    const GameState bank = rules::initialState(bankPuzzle);
    GameState boarded = bank;
    boarded.players[0].cell = { 1, 0, 1 };
    GameplayPresentation bankPresentation;
    bankPresentation.resetEntities(bank);
    GameplaySession::Action boarding { .before = bank, .after = boarded, .durationSeconds = 1.0f };
    boarding.presentation = bankPresentation.buildActionPresentation(boarding, &bankPuzzle);
    bankPresentation.beginAction(boarding, bank);
    bankPresentation.seekAction(boarding, 0.5f);
    const auto boardingFrame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(), .puzzle = bankPuzzle, .state = bank, .moving = true,
        .projectedState = boarded, .presentation = bankPresentation, .settings = {},
    });
    const auto boardingHero = heroTile(boardingFrame);
    CHECK(boardingHero != boardingFrame.tiles.end());
    if (boardingHero != boardingFrame.tiles.end()) {
        CHECK(boardingHero->baseElevation >= 1.0f - config::waterDepthBelowGround +
            config::lilyPadRideHeight - 0.015f);
        CHECK(boardingHero->baseElevation <= 1.0f);
    }
}

void testAttachedEndRendersWithItsSupportingRock()
{
    TEST("attachedEndRendersWithItsSupportingRock");
    const auto board = Puzzle::loadFromLayers({
        { "....." }, { "CR   " }, { " E   " },
    }, "goal riding a pushed rock");
    const auto before = rules::initialState(board);
    const auto after = rules::step(board, before, MoveDirection::Right);
    CHECK(after.movables.front().cell == GridPosition3({ 2, 0, 1 }));
    GameplayPresentation presentation;
    presentation.resetEntities(before);
    ActionPlan action { .before = before, .after = after, .durationSeconds = 1.0f };
    action.presentation = presentation.buildActionPresentation(action, &board);
    const auto checkGoal = [&](const GameState& state, bool moving) {
        const auto frame = RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(), .puzzle = board, .state = state,
            .moving = moving, .projectedState = after,
            .presentation = presentation, .settings = {},
        });
        const auto goal = std::ranges::find_if(frame.tiles, [](const auto& tile) {
            return tile.effect == RenderSurfaceEffect::PlateEnergy;
        });
        CHECK(std::ranges::count_if(frame.tiles, [](const auto& tile) {
            return tile.effect == RenderSurfaceEffect::PlateEnergy;
        }) == 1);
        if (goal == frame.tiles.end()) return;
        const auto visual = tileVisual(TileType::End, { 0, 0, 0 }, testManifest(), {});
        const auto at = presentation.movables().front().renderPosition;
        CHECK(near(goal->position.x, at.x + visual.position.x));
        CHECK(near(goal->position.y, at.y + visual.position.y));
        CHECK(near(goal->baseElevation, at.z + 1.0f));
    };
    presentation.beginAction(action, before);
    presentation.seekAction(action, 0.5f);
    CHECK(presentation.movables().front().renderPosition.x > 1.0f);
    CHECK(presentation.movables().front().renderPosition.x < 2.0f);
    checkGoal(before, true);
    presentation.resetEntities(after);
    checkGoal(after, false);
    const auto undo = plans::inverted(action);
    presentation.beginAction(undo, after);
    presentation.seekAction(undo, 0.5f);
    checkGoal(after, true);

    // A thin floating support collapses its logical layer in the renderer.
    // Goals must keep contact with that deck, including a rock riding it.
    for (const auto& layers : std::array {
             Puzzle::LayerRows { { "W." }, { "$C" }, { "E " } },
             Puzzle::LayerRows { { "W." }, { "$C" }, { "R " }, { "E " } } }) {
        const auto floatingBoard = Puzzle::loadFromLayers(layers, "floating goal support");
        const auto floating = rules::initialState(floatingBoard);
        GameplayPresentation floatingPresentation;
        floatingPresentation.resetEntities(floating);
        const auto frame = RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(), .puzzle = floatingBoard, .state = floating,
            .projectedState = floating, .presentation = floatingPresentation, .settings = {},
        });
        const auto goal = std::ranges::find_if(frame.tiles, [](const auto& tile) {
            return tile.effect == RenderSurfaceEffect::PlateEnergy;
        });
        CHECK(goal != frame.tiles.end());
        if (goal == frame.tiles.end()) continue;
        const bool rockOnPad = layers.size() == 4;
        CHECK(near(goal->baseElevation, 1.0f - config::waterDepthBelowGround +
            config::lilyPadRideHeight + (rockOnPad ? 1.0f : 0.0f)));
    }
}

void testCarriedObjectsRenderWithTheirHeroTurn()
{
    TEST("carriedObjectsRenderWithTheirHeroTurn");
    const Puzzle puzzleBoard = Puzzle::loadFromDefinition({
        .layers = { { ".....", ".....", "....." },
            { "  )  ", "  C  ", "     " },
            { "  P  ", "  R  ", "     " },
            { "     ", "  n  ", "     " } },
        .rotators = { { .cell = { 2, 0, 1 }, .pressurePlates = { { 2, 0, 2 } } } },
        .character = CharacterType::Knight,
    }, "carried turn presentation");
    auto before = rules::initialState(puzzleBoard);
    GameplayPresentation presentation;
    presentation.resetEntities(before);
    for (const auto direction : { MoveDirection::Right, MoveDirection::Up, MoveDirection::Left }) {
        const auto after = rules::scopedStep(puzzleBoard, before, direction, {},
            { .actors = { before.players[0].id } });
        GameplaySession::Action action { .before = before, .after = after,
            .durationSeconds = 0.2f, .facingDirection = direction };
        action.presentation = presentation.buildActionPresentation(action, &puzzleBoard);
        presentation.beginAction(action, before);
        presentation.seekAction(action, 0.1f);
        const auto frame = RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(), .puzzle = puzzleBoard, .state = before, .moving = true,
            .projectedState = after, .presentation = presentation, .settings = {},
        });
        for (std::size_t i = 0; i < before.movables.size(); ++i) {
            const auto tile = std::ranges::find(frame.tiles, before.movables[i].id,
                &RenderFrameData::Tile::renderableId);
            CHECK(tile != frame.tiles.end());
            if (tile == frame.tiles.end()) continue;
            const auto expected = i == 0 ? after.movables[i].quarterTurns
                : rules::facingQuarterTurns(*rules::turretDirection(after.movables[i]));
            CHECK(tile->modelRotationQuarterTurns == expected);
            const auto hero = std::ranges::find(frame.tiles, before.players[0].id,
                &RenderFrameData::Tile::renderableId);
            CHECK(hero != frame.tiles.end());
            if (hero != frame.tiles.end()) {
                CHECK(near(tile->modelRotationOffsetRadians, hero->modelRotationOffsetRadians));
            }
        }
        auto undo = plans::inverted(action);
        GameplayPresentation reverse;
        reverse.resetEntities(after);
        reverse.beginAction(undo, after);
        reverse.seekAction(undo, 0.1f);
        CHECK(reverse.players()[0].facingQuarterTurns ==
            rules::facingQuarterTurns(rules::playerFacing(before.players[0])));
        const auto undoFrame = RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(), .puzzle = puzzleBoard, .state = after, .moving = true,
            .projectedState = before, .presentation = reverse, .settings = {},
        });
        const auto rock = std::ranges::find(undoFrame.tiles, before.movables[0].id,
            &RenderFrameData::Tile::renderableId);
        CHECK(rock != undoFrame.tiles.end());
        if (rock != undoFrame.tiles.end()) CHECK(rock->modelRotationQuarterTurns == before.movables[0].quarterTurns);
        presentation.finishAction(after);
        before = after;
    }
    GameplayPresentation restored;
    restored.resetEntities(before);
    CHECK(restored.players()[0].facingQuarterTurns == rules::facingQuarterTurns(MoveDirection::Up));
}

void testPlayerCopiesRenderAndInterpolateTogether()
{
    TEST("playerCopiesRenderAndInterpolateTogether");
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({
        { "....", "....", "...." },
        { "C   ", "    ", "    " },
    }, "player copy presentation");
    GameState before = rules::initialState(puzzleBoard);
    before.players.push_back({ .cell = { 0, 2, 1 } });

    GameplayPresentation presentation;
    presentation.resetEntities(before);
    CHECK(presentation.players().size() == 2);

    GameState after = before;
    after.players[0].cell = { 1, 0, 1 };
    after.players[1].cell = { 1, 2, 1 };
    GameplaySession::Action action {
        .before = before,
        .after = after,
        .durationSeconds = 1.0f,
        .facingDirection = MoveDirection::Right,
    };
    action.presentation = presentation.buildActionPresentation(action);
    presentation.beginAction(action, action.before);
    presentation.seekAction(action, 0.5f);
    CHECK(near(presentation.players()[0].motion.renderPosition.x, 0.5f));
    CHECK(near(
        presentation.players()[1].motion.renderPosition.x, 0.5f));

    const RenderFrameData frame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(),
        .puzzle = puzzleBoard,
        .state = before,
        .moving = true,
        .projectedState = action.after,
        .presentation = presentation,
        .settings = {},
    });
    CHECK(std::ranges::count_if(
        frame.tiles,
        [&](const RenderFrameData::Tile& tile) {
            return tile.model == testManifest().playerModel() &&
                tile.effect == RenderSurfaceEffect::Standard;
        }) == 2);
}

void testForcePushPresentationKeepsTheCasterStationary()
{
    TEST("forcePushPresentationKeepsTheCasterStationary");
    const auto puzzleBoard = Puzzle::loadFromLayers({ { "......." }, { "CR#R#  " } },
        "Force Push cast presentation");
    auto before = rules::initialState(puzzleBoard);
    before.players[0].abilityGrants.grant(CharacterAbility::ForcePush);
    before.players[0].facing = MoveDirection::Right;
    const auto preview = rules::previewActivation(puzzleBoard, before);
    CHECK(preview.has_value());
    if (!preview) return;
    auto action = plans::fromMirrorPreview(before, *preview);
    CHECK(action.durationSeconds > 0.0f);
    CHECK(action.playerPushing);
    CHECK(!action.facingDirection);
    CHECK(action.after.players[0].cell == before.players[0].cell);
    const auto animations = testAnimationCatalog();
    GameplayPresentation presentation;
    presentation.setAnimationCatalog(&animations);
    presentation.resetEntities(before);
    action.presentation = presentation.buildActionPresentation(action, &puzzleBoard);
    CHECK(std::ranges::none_of(action.presentation.motions, [&](const auto& motion) {
        return motion.target == EntityTarget { EntityKind::Player, before.players[0].id };
    }));
    CHECK(std::ranges::count_if(action.presentation.motions, [](const auto& motion) {
        return motion.target.kind == EntityKind::Movable && motion.teleport &&
            motion.teleportBeam == BeamColor::Blue;
    }) == 2);
    presentation.beginAction(action, before);
    presentation.seekAction(action, action.durationSeconds * 0.25f);
    CHECK(presentation.players()[0].animationUse == AnimationUse::PlayerPush);
    CHECK(presentation.players()[0].motion.renderPosition == Vec3({ 0, 0, 1 }));
    const auto undo = plans::inverted(action);
    CHECK(undo.presentation == action.presentation);

    // A hero in the block's place jumps the wall the same way, and does not walk.
    before.movables[0].cell = { 5, 0, 1 };
    before.players.push_back({ .id = 50, .cell = { 1, 0, 1 },
        .character = CharacterType::Rogue, .controller = 50 });
    const auto withHero = rules::previewActivation(puzzleBoard, before);
    CHECK(withHero.has_value());
    if (!withHero) return;
    auto ride = plans::fromMirrorPreview(before, *withHero);
    presentation.resetEntities(before);
    ride.presentation = presentation.buildActionPresentation(ride, &puzzleBoard);
    CHECK(std::ranges::any_of(ride.presentation.motions, [](const auto& motion) {
        return motion.target == EntityTarget { EntityKind::Player, 50 } &&
            motion.teleport && motion.teleportBeam == BeamColor::Blue;
    }));
}

void testRotatorTurnsBothEmittersAndTheirRidersTogether()
{
    TEST("rotatorTurnsBothEmittersAndTheirRidersTogether");
    auto layers = Puzzle::LayerRows {
        { "......", "......" }, { "      ", "  # C " }, { "      ", "   R  " },
    };
    layers[1][0][4] = tileTypeToChar(TileType::BeamEmitterBlueSouth);
    layers[1][1][3] = tileTypeToChar(TileType::BeamEmitterGreenEast);
    const auto board = loadWithBeamPower({ .layers = layers }, "Rotator with a stacked emitter");
    auto before = rules::initialState(board);
    before.players[0].abilityGrants.grant(CharacterAbility::Rotator);
    before.players[0].facing = MoveDirection::Left;
    for (const bool forcePush : { false, true }) {
        if (forcePush) before.players[0].abilityGrants.grant(CharacterAbility::ForcePush);
        const auto preview = rules::previewActivation(board, before);
        CHECK(preview && preview->rotatedEmitters);
        if (!preview) return;
        auto action = plans::fromMirrorPreview(before, *preview);
        CHECK(action.playerPushing == forcePush);
        GameplayPresentation presentation;
        presentation.resetEntities(before);
        action.presentation = presentation.buildActionPresentation(action, &board);
        CHECK(action.presentation.durationSeconds > 0.0f);
        const auto checkTurn = [&](const ActionPlan& plan, float sign) {
            presentation.beginAction(plan, plan.before);
            presentation.seekAction(plan, plan.presentation.durationSeconds * 0.5f);
            const auto frame = RenderFrameBuilder::buildGameplay({
                .manifest = testManifest(), .puzzle = board, .state = plan.before, .moving = true,
                .projectedState = plan.after, .presentation = presentation, .settings = {},
            });
            for (const auto& unit : plan.before.movables) {
                if (unit.type == TileType::Gem) continue;
                const auto tile = std::ranges::find(frame.tiles, unit.id, &RenderFrameData::Tile::renderableId);
                CHECK(tile != frame.tiles.end());
                if (tile == frame.tiles.end()) continue;
                // South to west is a quarter turn. East to west and the
                // rock above it take the same half turn, even in mid-jump.
                // Force Push takes the emitter from under the rock, which then stays as it is.
                const float angle = unit.type == TileType::BeamEmitterBlueSouth ? pi * 0.25f
                    : forcePush && unit.type == TileType::Rock ? 0.0f : pi * 0.5f;
                CHECK(near(tile->modelRotationOffsetRadians, sign * angle));
            }
            BeamEffectSystem beams;
            presentation.seekAction(plan, plan.presentation.durationSeconds * 0.75f);
            beams.update(board, plan.before, 0.0f, &presentation);
            CHECK(beams.runs().size() == 2);
            for (const auto& run : beams.runs()) {
                if (!plan.reversed) CHECK(run.to.x < run.from.x);
                else if (run.color == BeamColor::Blue) CHECK(run.to.y > run.from.y);
                else CHECK(run.to.x > run.from.x);
            }
            presentation.finishAction(plan.after);
        };
        checkTurn(action, 1.0f);
        checkTurn(plans::inverted(action), -1.0f);
    }
}

void testPowerupDisappearsWhenCollectedAndReturnsOnUndo()
{
    TEST("powerupDisappearsWhenCollectedAndReturnsOnUndo");
    auto layers = Puzzle::LayerRows { { "...." }, { "C   " } };
    layers[1][0][1] = tileTypeToChar(TileType::PowerupForcePush);
    layers[1][0][2] = tileTypeToChar(TileType::PowerupRotator);
    const auto puzzleBoard = Puzzle::loadFromLayers(layers, "powerup rendering");
    const auto before = rules::initialState(puzzleBoard);
    const auto after = rules::step(puzzleBoard, before, MoveDirection::Right);
    GameplayPresentation presentation;
    const auto countItems = [&](const GameState& state) {
        presentation.resetEntities(state);
        const auto frame = RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(), .puzzle = puzzleBoard, .state = state,
            .projectedState = state, .presentation = presentation, .settings = {},
        });
        return std::ranges::count_if(frame.tiles, [](const auto& tile) {
            return tile.model == testManifest().modelIdByName("PowerupForcePush") ||
                tile.model == testManifest().modelIdByName("PowerupRotator");
        });
    };
    CHECK(countItems(before) == 2);
    CHECK(after.players[0].abilities(puzzleBoard.character()).has(CharacterAbility::ForcePush));
    CHECK(countItems(after) == 1);
    const auto both = rules::step(puzzleBoard, after, MoveDirection::Right);
    CHECK(countItems(both) == 0);
    auto restored = both;
    StateDelta::between(after, both).inverted().applyTo(restored);
    CHECK(countItems(restored) == 1);
    StateDelta::between(before, after).inverted().applyTo(restored);
    CHECK(countItems(restored) == 2);
}

void testEngineerGemPlacementAppearsOnlyAtItsReceiver()
{
    TEST("engineerGemPlacementAppearsOnlyAtItsReceiver");
    const auto puzzleBoard = Puzzle::loadFromDefinition({
        .layers = { { "....." }, { "C    " } },
        .character = CharacterType::Engineer,
    }, "Engineer inventory presentation");
    GameState before = rules::initialState(puzzleBoard);
    before.players[0].cell = { 4, 0, 1 };
    before.players[0].carriedGems.push_back(7);
    before.movables.push_back({
        .id = 7, .type = TileType::Gem, .cell = { 1, 0, 1 }, .dead = true,
    });
    auto after = before;
    after.players[0].carriedGems.clear();
    after.movables[0].dead = false;
    after.movables[0].cell = after.players[0].cell;
    GameplayPresentation presentation;
    presentation.resetEntities(before);
    GameplaySession::Action place { .before = before, .after = after,
        .durationSeconds = 0.25f };
    place.presentation = presentation.buildActionPresentation(place, &puzzleBoard);
    CHECK(std::ranges::none_of(place.presentation.motions, [](const auto& motion) {
        return motion.target == EntityTarget { EntityKind::Movable, 7 };
    }));
    presentation.beginAction(place, before);
    presentation.seekAction(place, 0.125f);
    const auto frameFor = [&](const GameState& state, bool moving) {
        return RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(), .puzzle = puzzleBoard, .state = state,
            .moving = moving, .projectedState = after,
            .presentation = presentation, .settings = {},
        });
    };
    const auto during = frameFor(before, true);
    CHECK(std::ranges::none_of(during.tiles, [](const auto& tile) {
        return tile.renderableId == 7;
    }));
    presentation.finishAction(after);
    const auto settled = frameFor(after, false);
    const auto gem = std::ranges::find(settled.tiles, uint64_t { 7 },
        &RenderFrameData::Tile::renderableId);
    CHECK(gem != settled.tiles.end());
    if (gem != settled.tiles.end()) CHECK(gem->position == Vec2({ 4, 0 }));
}

void testBlockedEngineerCopyKeepsItsOwnFacing()
{
    TEST("blockedEngineerCopyKeepsItsOwnFacing");
    const auto puzzleBoard = Puzzle::loadFromDefinition({
        .layers = { { "....", "...." }, { "C   ", "  # " } },
        .character = CharacterType::Engineer,
    }, "Engineer copy facing");
    auto before = rules::initialState(puzzleBoard);
    before.players.push_back({
        .cell = { 1, 1, 1 }, .character = CharacterType::Engineer,
        .controller = before.players[0].controller,
    });
    auto after = before;
    after.players[0].cell = { 1, 0, 1 };
    GameplaySession::Action action { .before = before, .after = after,
        .durationSeconds = 0.25f, .facingDirection = MoveDirection::Right };
    GameplayPresentation presentation;
    presentation.resetEntities(before);
    action.presentation = presentation.buildActionPresentation(action, &puzzleBoard);
    presentation.beginAction(action, before);
    CHECK(presentation.players()[0].facingQuarterTurns == 3);
    CHECK(presentation.players()[1].facingQuarterTurns == 0);
}

void testPlayerCopiesShareTheInputFacing()
{
    TEST("playerCopiesShareTheInputFacing");
    // Mirror copies share a controller, so the copy that cannot move still
    // turns with the copy that can.
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({
        { "....", "....", "...." },
        { "C   ", "    ", "  # " },
    }, "player copy facing");
    GameState before = rules::initialState(puzzleBoard);
    before.players.push_back({
        .cell = { 1, 2, 1 },
        .controller = before.players[0].controller,
    });

    GameplayPresentation presentation;
    presentation.resetEntities(before);
    CHECK(presentation.players().size() == 2);

    // Only the first copy moves; the second is against the wall at { 2, 2, 1 }.
    GameState after = before;
    after.players[0].cell = { 1, 0, 1 };
    GameplaySession::Action action {
        .before = before,
        .after = after,
        .durationSeconds = 1.0f,
        .facingDirection = MoveDirection::Right,
    };
    action.presentation = presentation.buildActionPresentation(action);
    presentation.beginAction(action, action.before);

    const uint32_t right = 3;
    CHECK(presentation.players()[0].facingQuarterTurns == right);
    CHECK(presentation.players()[1].facingQuarterTurns == right);

    // An action that moves nobody does not affect either copy's facing.
    GameplaySession::Action blocked {
        .before = after,
        .after = after,
        .durationSeconds = 1.0f,
        .facingDirection = MoveDirection::Up,
    };
    presentation.beginAction(blocked, blocked.before);
    CHECK(presentation.players()[0].facingQuarterTurns == right);
    CHECK(presentation.players()[1].facingQuarterTurns == right);
}

void testInactiveHeroesKeepTheirFacing()
{
    TEST("inactiveHeroesKeepTheirFacing");
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({
        { ".....", ".....", "....." },
        { "Q    ", "K    ", "Q    " },
    }, "independent hero facing");
    const GameState initial = rules::initialState(puzzleBoard);

    GameplayPresentation presentation;
    presentation.resetEntities(initial);
    CHECK(presentation.players().size() == 3);

    GameState firstMoved = initial;
    firstMoved.players[0].cell = { 1, 0, 1 };
    GameplaySession::Action firstAction {
        .before = initial,
        .after = firstMoved,
        .durationSeconds = 1.0f,
        .facingDirection = MoveDirection::Right,
    };
    presentation.beginAction(firstAction, firstAction.before);

    const uint32_t down = 0;
    const uint32_t right = 3;
    CHECK(presentation.players()[0].facingQuarterTurns == right);
    CHECK(presentation.players()[1].facingQuarterTurns == down);
    CHECK(presentation.players()[2].facingQuarterTurns == down);

    GameState secondMoved = firstMoved;
    secondMoved.players[1].cell = { 0, 0, 1 };
    GameplaySession::Action secondAction {
        .before = firstMoved,
        .after = secondMoved,
        .durationSeconds = 1.0f,
        .facingDirection = MoveDirection::Up,
    };
    presentation.beginAction(secondAction, secondAction.before);

    const uint32_t up = 2;
    CHECK(presentation.players()[0].facingQuarterTurns == right);
    CHECK(presentation.players()[1].facingQuarterTurns == up);
    CHECK(presentation.players()[2].facingQuarterTurns == down);
}

void testMirrorDuplicationPreviewsEveryDestination()
{
    TEST("mirrorDuplicationPreviewsEveryDestination");
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({
        { ".....", ".....", ".....", ".....", "....." },
        { "  3  ", "     ", "  C  ", "     ", "  2  " },
    }, "mirror duplication presentation");
    const GameState state = rules::initialState(puzzleBoard);
    GameplayPresentation presentation;
    presentation.resetEntities(state);

    const RenderFrameData frame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(),
        .puzzle = puzzleBoard,
        .state = state,
        .projectedState = {},
        .presentation = presentation,
        .settings = {},
    });
    CHECK(std::ranges::count_if(
        frame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.effect == RenderSurfaceEffect::MirrorEnergy;
        }) == 2);
    uint64_t firstGhostInstance = 0;
    for (const RenderFrameData::Tile& tile : frame.tiles) {
        if (tile.effect != RenderSurfaceEffect::MirrorEnergy) {
            continue;
        }
        CHECK(tile.animationInstanceId != uint64_t { 0 });
        if (firstGhostInstance == 0) {
            firstGhostInstance = tile.animationInstanceId;
        }
        else {
            CHECK(tile.animationInstanceId != firstGhostInstance);
        }
    }
    CHECK(std::ranges::count_if(
        frame.isoFaces,
        [](const RenderFrameData::IsoFace& face) {
            return face.effect == RenderSurfaceEffect::MirrorEnergy;
        }) == 16);
}

void testMirrorCloneMergeShowsOneGhostAndSyncsSurvivor()
{
    TEST("mirrorCloneMergeShowsOneGhostAndSyncsSurvivor");
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({
        { ".....", ".....", ".....", ".....", "....." },
        { "  3  ", "     ", "  C  ", "     ", "  2  " },
    }, "clone merge presentation");
    const auto split = rules::activateMirrors(puzzleBoard, rules::initialState(puzzleBoard));
    CHECK(split && split->players.size() == 2);
    if (!split) return;
    GameplayPresentation presentation;
    presentation.resetEntities(*split);
    const auto frame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(), .puzzle = puzzleBoard, .state = *split,
        .projectedState = *split, .presentation = presentation, .settings = {},
    });
    CHECK(std::ranges::count_if(frame.tiles, [](const auto& tile) {
        return tile.effect == RenderSurfaceEffect::MirrorEnergy;
    }) == 1);
    CHECK(std::ranges::any_of(frame.tiles, [](const auto& tile) {
        return tile.effect == RenderSurfaceEffect::MirrorEnergy &&
            tile.cell == (GridPosition3 { 2, 2, 1 });
    }));
    CHECK(std::ranges::count_if(frame.isoFaces, [](const auto& face) {
        return face.effect == RenderSurfaceEffect::MirrorEnergy;
    }) == 16);
    const auto merged = rules::activateMirrors(puzzleBoard, *split);
    CHECK(merged && merged->players.size() == 1);
    if (merged) {
        presentation.syncToGameState(*merged);
        CHECK(presentation.players().size() == 1);
        presentation.syncToGameState(*split);
        CHECK(presentation.players().size() == 2);
    }
}

void testWaterLayerBuildsUnboundedNonPickableExterior()
{
    TEST("waterLayerBuildsUnboundedNonPickableExterior");
    const Puzzle puzzleBoard = Puzzle::loadFromDefinition({
        .layers = {
            { " . " },
            { "C  " },
        },
        .waterLayer = 0U,
    }, "unbounded water frame");
    const GameState state = stateWithPlayer(puzzleBoard.playerStart());
    GameplayPresentation presentation;
    presentation.resetEntities(state);

    const RenderFrameData frame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(),
        .puzzle = puzzleBoard,
        .state = state,
        .moving = false,
        .projectedState = {},
        .presentation = presentation,
        .settings = {},
    });

    CHECK(frame.boardWidth == 3);
    CHECK(frame.boardHeight == 1);
    CHECK(frame.boardDepth == 2);
    // The bank is at the board's edge, so cells go on for as far as the water
    // still gets deeper; the four strips past them are open sea.
    const std::size_t rings = config::waterOffshoreLimitTiles;
    CHECK(frame.waterSurfaces.size() == (3 + 2 * rings) * (1 + 2 * rings) - 1 + 4);
    CHECK(std::ranges::count_if(
              frame.waterSurfaces,
              [](const RenderFrameData::WaterSurface& water) {
                  return water.pickable;
              }) == 2);
    CHECK(std::ranges::count_if(
              frame.waterSurfaces,
              [](const RenderFrameData::WaterSurface& water) {
                  return water.size.x > 1.0f ||
                      water.size.y > 1.0f;
              }) == 4);

    const auto exteriorAboveGround = std::ranges::find_if(
        frame.waterSurfaces,
        [](const RenderFrameData::WaterSurface& water) {
            return water.cell == GridPosition3 { 1, -1, 0 };
        });
    CHECK(exteriorAboveGround != frame.waterSurfaces.end());
    if (exteriorAboveGround != frame.waterSurfaces.end()) {
        CHECK(!exteriorAboveGround->pickable);
        CHECK(
            (exteriorAboveGround->shorelineMask &
             waterShorelineBit(WaterShorelineEdge::PositiveY)) != 0);
    }

    const Puzzle allWaterPuzzle = Puzzle::loadFromDefinition({
        .layers = {
            { "  " },
            { "C " },
        },
        .waterLayer = 0U,
    }, "unbounded water without banks");
    const GameState allWaterState =
        stateWithPlayer(allWaterPuzzle.playerStart());
    GameplayPresentation allWaterPresentation;
    allWaterPresentation.resetEntities(allWaterState);
    const RenderFrameData allWaterFrame =
        RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(),
            .puzzle = allWaterPuzzle,
            .state = allWaterState,
            .moving = false,
            .projectedState = {},
            .presentation = allWaterPresentation,
            .settings = {},
        });
    // With no bank in reach one ring is enough.
    CHECK(allWaterFrame.waterSurfaces.size() == 4 * 3 + 4);
    CHECK(allWaterFrame.isoFaces.empty());
    CHECK(std::ranges::none_of(allWaterFrame.waterSurfaces,
        [](const auto& water) { return water.exposedSides != 0; }));
}

void testTransparentIceContactsFollowTheirRenderedWaterline()
{
    TEST("transparentIceContactsFollowTheirRenderedWaterline");
    RenderFrameData::Tile ice {
        .position = { 2, 3 }, .size = { 1, 1 }, .baseElevation = 0.0f,
        .height = 1.0f, .blurBehind = true,
    };
    RenderFrameData::WaterSurface water {
        .position = { 2, 3 }, .elevation = 0.82f,
    };
    const auto encode = [&](const RenderFrameData::Tile& tile,
                            const RenderFrameData::WaterSurface& surface) {
        SceneFrameUniform uniform;
        writeWaterContacts(uniform, std::span(&tile, 1), std::span(&surface, 1));
        return uniform;
    };
    const auto contact = encode(ice, water);
    CHECK(near(contact.waterContactMeta.x, 1.0f));
    CHECK(near(contact.waterContacts[0].centerAndElevation.x, 2.5f));
    CHECK(near(contact.waterContacts[0].centerAndElevation.y, 3.5f));
    CHECK(near(contact.waterContacts[0].centerAndElevation.z, 0.82f));
    CHECK(near(contact.waterContacts[0].halfExtentAndRadius.x, 0.5f));
    CHECK(near(contact.waterContacts[0].halfExtentAndRadius.z, 0.05f));
    for (const int rejected : { 0, 1, 2, 3, 4, 5 }) {
        auto tile = ice;
        if (rejected == 0) tile.blurBehind = false;
        if (rejected == 1) tile.pickOnly = true;
        if (rejected == 2) tile.isEditorPreview = true;
        if (rejected == 3) tile.baseElevation = -2.0f;
        if (rejected == 4) tile.baseElevation = 1.0f;
        if (rejected == 5) tile.position.x = 10.0f;
        CHECK(near(encode(tile, water).waterContactMeta.x, 0.0f));
    }
    auto bevelWater = water;
    bevelWater.elevation = 0.99f;
    const auto bevel = encode(ice, bevelWater);
    CHECK(near(bevel.waterContactMeta.x, 1.0f));
    CHECK(near(bevel.waterContacts[0].halfExtentAndRadius.x, 0.48f));
    CHECK(near(bevel.waterContacts[0].halfExtentAndRadius.z, 0.03f));
    auto scaled = ice;
    scaled.size = { 0.5f, 0.75f };
    scaled.modelRotationOffsetRadians = 0.4f;
    const auto rotated = encode(scaled, water);
    CHECK(near(rotated.waterContacts[0].centerAndElevation.x, 2.25f));
    CHECK(near(rotated.waterContacts[0].centerAndElevation.y, 3.375f));
    CHECK(near(rotated.waterContacts[0].halfExtentAndRadius.x, 0.25f));
    CHECK(near(rotated.waterContacts[0].halfExtentAndRadius.y, 0.375f));
    CHECK(near(rotated.waterContacts[0].halfExtentAndRadius.z, 0.025f));
    CHECK(near(rotated.waterContacts[0].halfExtentAndRadius.w, 0.4f));
    std::array waters { water, water };
    SceneFrameUniform separateView;
    writeWaterContacts(separateView, std::span(&scaled, 1), waters);
    CHECK(near(separateView.waterContactMeta.x, 1.0f));
    CHECK(near(contact.waterContacts[0].centerAndElevation.x, 2.5f));
    writeWaterContacts(separateView, {}, waters);
    CHECK(near(separateView.waterContactMeta.x, 0.0f));
    CHECK(near(separateView.waterContacts[0].centerAndElevation.x, 0.0f));
    std::vector<RenderFrameData::Tile> crowded(waterContactCapacity + 3, ice);
    for (std::size_t index = 0; index < crowded.size(); ++index)
        crowded[index].position.x += static_cast<float>(index);
    auto wideWater = water;
    wideWater.size.x = static_cast<float>(crowded.size());
    SceneFrameUniform bounded;
    writeWaterContacts(bounded, crowded, std::span(&wideWater, 1));
    CHECK(near(bounded.waterContactMeta.x, static_cast<float>(waterContactCapacity)));
}

void testFilledWaterRetainsContinuousSurfaceAndShorelines()
{
    TEST("filledWaterRetainsContinuousSurfaceAndShorelines");
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({
        { "WWWW..", "WWWW..", "WWWW.." },
        { "     C", "      ", "      " },
    }, "submerged rocks retain water");
    GameState state = stateWithPlayer(puzzleBoard.playerStart());
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    const auto buildFrame = [&] {
        return RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(), .puzzle = puzzleBoard, .state = state,
            .projectedState = state, .presentation = presentation, .settings = {},
        });
    };
    const auto openFrame = buildFrame();
    CHECK(openFrame.waterSurfaces.size() == 12);
    const auto checkContinuous = [&](const RenderFrameData& filled) {
        CHECK(filled.waterSurfaces.size() == openFrame.waterSurfaces.size());
        for (const auto& expected : openFrame.waterSurfaces) {
            const auto water = std::ranges::find(filled.waterSurfaces,
                expected.cell, &RenderFrameData::WaterSurface::cell);
            CHECK(water != filled.waterSurfaces.end());
            if (water == filled.waterSurfaces.end()) continue;
            CHECK(water->position == expected.position);
            CHECK(water->size == expected.size);
            CHECK(near(water->elevation, expected.elevation));
            CHECK(water->shorelineMask == expected.shorelineMask);
        }
    };
    state.movables.push_back({ .type = TileType::Rock,
        .cell = { 1, 1, 1 }, .fallen = true });
    presentation.resetEntities(state);
    checkContinuous(buildFrame());
    state.movables.push_back({ .type = TileType::Ice,
        .cell = { 2, 1, 1 }, .fallen = true });
    presentation.resetEntities(state);
    checkContinuous(buildFrame());
}

void testSunkenRocksKeepASmallCapAndTheirSinkPoseAfterCommit()
{
    TEST("sunkenRocksKeepASmallCapAndTheirSinkPoseAfterCommit");
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({ { ".W." }, { "Q  " } },
        "sunken rock cap and walking surface");
    for (const TileType type : { TileType::Rock, TileType::RoundRock }) {
        GameState before = rules::initialState(puzzleBoard);
        before.movables.push_back({ .id = 7, .type = type, .cell = { 1, 0, 1 } });
        GameState after = before;
        after.movables[0].fallen = true;
        GameplayPresentation presentation;
        presentation.resetEntities(before);
        GameplaySession::Action sink { .before = before, .after = after,
            .durationSeconds = 1.0f };
        sink.presentation = presentation.buildActionPresentation(sink, &puzzleBoard);
        presentation.beginAction(sink, before);
        PresentationSettings settings;
        settings.setTileScale(type, 0.93f);
        const auto frameFor = [&](const GameState& state, bool moving) {
            return RenderFrameBuilder::buildGameplay({
                .manifest = testManifest(), .puzzle = puzzleBoard, .state = state,
                .moving = moving, .projectedState = after,
                .presentation = presentation, .settings = settings,
            });
        };
        const auto rockTile = [](const RenderFrameData& frame) {
            return std::ranges::find_if(frame.tiles, [](const auto& tile) {
                return tile.renderableId == 7 && !tile.pickOnly && !tile.isEditorPreview;
            });
        };
        presentation.seekAction(sink, 0.5f);
        CHECK(frameFor(before, true).waterSurfaces.size() == 1);
        presentation.seekAction(sink, 1.0f);
        const auto landedFrame = frameFor(before, true);
        const auto landed = rockTile(landedFrame);
        CHECK(landed != landedFrame.tiles.end());
        CHECK(near(presentation.movables()[0].renderPosition.z,
            1.0f - config::sunkenMovableDepthBelowGround));
        presentation.finishAction(after);
        const auto settledFrame = frameFor(after, false);
        const auto settled = rockTile(settledFrame);
        CHECK(settled != settledFrame.tiles.end());
        CHECK(settledFrame.waterSurfaces.size() == 1);
        if (landed != landedFrame.tiles.end() && settled != settledFrame.tiles.end() &&
            !settledFrame.waterSurfaces.empty()) {
            const auto& water = settledFrame.waterSurfaces[0];
            CHECK(near(landed->baseElevation, settled->baseElevation));
            CHECK(landed->position == settled->position);
            CHECK(near(settled->baseElevation, 0.0f));
            CHECK(settled->baseElevation < water.elevation);
            // Both authored rocks use a .93-high normalized model envelope.
            const float capEnvelope = settled->baseElevation + settled->height - water.elevation;
            CHECK(near(capEnvelope, 0.11f));
            CHECK(capEnvelope > 0.0f && capEnvelope <= 0.12f);
        }
        const auto walked = rules::step(puzzleBoard, after, MoveDirection::Right);
        CHECK(walked.players[0].cell == GridPosition3({ 1, 0, 1 }));
        CHECK(!walked.players[0].dead && !walked.players[0].drowned);
        presentation.resetEntities(walked);
        const auto walkedFrame = frameFor(walked, false);
        CHECK(walkedFrame.waterSurfaces.size() == 1);
        const auto hero = std::ranges::find_if(walkedFrame.tiles, [](const auto& tile) {
            return tile.model == testManifest().playerModel() && !tile.pickOnly;
        });
        CHECK(hero != walkedFrame.tiles.end());
        if (hero != walkedFrame.tiles.end()) CHECK(near(hero->baseElevation, 1.0f));
    }
}

void testWaterRipplesFollowPlayerAndEnemySurfaceContact()
{
    TEST("waterRipplesFollowPlayerAndEnemySurfaceContact");
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({ { ".WW." }, { "C   " } },
        "water impact presentation");
    GameState before = stateWithPlayer({ 0, 0, 1 });
    before.enemies.push_back({ .cell = { 3, 0, 1 } });
    before.movables.push_back({ .type = TileType::Rock, .cell = { 3, 0, 2 } });
    GameState after = before;
    after.players[0].cell = { 1, 0, 1 };
    after.players[0].dead = true;
    after.players[0].drowned = true;
    after.enemies[0].cell = { 2, 0, 1 };
    after.enemies[0].fallen = true;
    after.movables[0].cell.z = 1;
    GameplayPresentation presentation;
    presentation.resetEntities(before);
    GameplaySession::Action action { .before = before, .after = after,
        .durationSeconds = 1.0f };
    action.presentation = presentation.buildActionPresentation(action, &puzzleBoard);
    presentation.scheduleWaterEntries(
        puzzleBoard, action, actionLegs(&puzzleBoard, action, {}, 1.0f));
    const auto frameAt = [&] {
        return RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(), .puzzle = puzzleBoard, .state = before,
            .moving = true, .projectedState = after,
            .presentation = presentation, .settings = {},
        });
    };
    CHECK(frameAt().waterRippleCount == 0);
    // Both actors travel below the surface; their rings start at the actual
    // crossing rather than waiting for the submerged endpoint.
    presentation.advanceWaterRipples(0.6f);
    const auto playerContact = frameAt();
    CHECK(playerContact.waterRippleCount == 2);
    CHECK(near(playerContact.waterRipples[0].position.x, 1.5f));
    CHECK(near(playerContact.waterRipples[0].position.z, 0.82f));
    CHECK(near(playerContact.waterRipples[0].ageSeconds, 0.01f));
    CHECK(near(playerContact.waterRipples[1].position.x, 2.5f));
    CHECK(near(playerContact.waterRipples[1].ageSeconds, 0.01f));
    presentation.advanceWaterRipples(0.5f);
    const auto both = frameAt();
    CHECK(both.waterRippleCount == 2);
    CHECK(near(both.waterRipples[1].position.x, 2.5f));
    CHECK(near(both.waterRipples[1].ageSeconds, 0.51f));
    // Render sampling is side-effect free; repeated seeks cannot duplicate an
    // emission, and finishing the action leaves its rings running.
    presentation.beginAction(action, before);
    presentation.seekAction(action, 1.0f);
    presentation.seekAction(action, 1.0f);
    presentation.finishAction(after);
    CHECK(frameAt().waterRippleCount == 2);
    presentation.advanceWaterRipples(config::waterImpactRippleLifetimeSeconds);
    CHECK(frameAt().waterRippleCount == 0);
    presentation.scheduleWaterEntries(
        puzzleBoard, action, actionLegs(&puzzleBoard, action, {}, 1.0f), 1.1f);
    CHECK(frameAt().waterRippleCount == 2);
    presentation.resetEntities(after);
    CHECK(frameAt().waterRippleCount == 0);
}

void testWaterRippleScheduleHasAFixedBudget()
{
    TEST("waterRippleScheduleHasAFixedBudget");
    const std::size_t count = RenderFrameData::waterRippleCapacity + 5;
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({
        { std::string(count, 'W') },
        { std::string("C") + std::string(count - 1, ' ') },
    }, "bounded water impacts");
    GameState before = stateWithPlayer({ 0, 0, 2 });
    for (std::size_t index = 0; index < count; ++index) {
        before.movables.push_back({ .type = TileType::Rock,
            .cell = { static_cast<int>(index), 0, 2 } });
    }
    GameState after = before;
    for (auto& movable : after.movables) {
        movable.cell.z = 1;
        movable.fallen = true;
    }
    GameplayPresentation presentation;
    presentation.resetEntities(before);
    GameplaySession::Action action { .before = before, .after = after,
        .durationSeconds = 1.0f };
    action.presentation = presentation.buildActionPresentation(action, &puzzleBoard);
    presentation.scheduleWaterEntries(
        puzzleBoard, action, actionLegs(&puzzleBoard, action, {}, 1.0f));
    presentation.advanceWaterRipples(1.1f);
    RenderFrameData frame;
    presentation.appendWaterRippleRenderData(frame);
    CHECK(frame.waterRippleCount == RenderFrameData::waterRippleCapacity);
    CHECK(near(frame.waterRipples[0].position.x, 5.5f));
    CHECK(near(frame.waterRipples[frame.waterRippleCount - 1].position.x,
        static_cast<float>(count) - 0.5f));
}

GameplaySession::Action roundRockSkipTimeline(std::size_t hops, float hopSeconds)
{
    GameState before = stateWithPlayer({ 0, 0, 1 });
    before.movables.push_back({ .id = 7, .type = TileType::RoundRock,
        .cell = { 1, 0, 1 }, .sliding = MoveDirection::Right });
    GameplaySession::Action action { .before = before, .after = before,
        .durationSeconds = static_cast<float>(hops) * hopSeconds };
    action.after.movables[0].cell.x += static_cast<int>(hops);
    action.presentation.durationSeconds = action.durationSeconds;
    for (std::size_t hop = 0; hop < hops; ++hop) {
        const float from = static_cast<float>(hop + 1);
        action.presentation.motions.push_back({
            .target = { EntityKind::Movable, 7 }, .from = { from, 0, 1 },
            .to = { from + 1, 0, 1 },
            .startSeconds = static_cast<float>(hop) * hopSeconds,
            .durationSeconds = hopSeconds, .arcHeight = 0.16f,
        });
    }
    return action;
}

void testRoundRockSkipsArcAndLilyPadRidesTakeLonger()
{
    TEST("roundRockSkipsArcAndLilyPadRidesTakeLonger");
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({ { ".WWWWW." }, { "C      " } },
        "round rock hop and ride timing");
    auto action = roundRockSkipTimeline(1, 0.25f);
    action.before.movables.push_back({ .id = 8, .type = TileType::LilyPad,
        .cell = { 3, 0, 1 } });
    action.after.movables.push_back(action.before.movables.back());
    GameState mounted = action.after;
    mounted.movables[0].cell = { 3, 0, 1 };
    mounted.movables[0].sliding.reset();
    mounted.movables[1].sliding = MoveDirection::Right;
    GameState ridden = mounted;
    ridden.movables[0].cell.x = 4;
    ridden.movables[1].cell.x = 4;
    const auto durations = plans::legDurations(&puzzleBoard, action.before,
        std::array { action.after, mounted, ridden }, 2.1f);
    CHECK(durations.size() == 3);
    CHECK(near(durations[0], 0.25f));
    CHECK(near(durations[1], 0.25f));
    CHECK(near(durations[2], 1.6f));

    GameplayPresentation presentation;
    presentation.resetEntities(action.before);
    action.presentation = presentation.buildActionPresentation(action, &puzzleBoard);
    CHECK(action.presentation.motions.size() == 1);
    CHECK(action.presentation.motions[0].arcHeight > 0.0f);
    presentation.beginAction(action, action.before);
    presentation.seekAction(action, 0.125f);
    CHECK(near(presentation.movables()[0].renderPosition.x, 1.5f));
    CHECK(presentation.movables()[0].renderPosition.z > 1.1f);
    presentation.seekAction(action, 0.25f);
    CHECK(near(presentation.movables()[0].renderPosition.z, 1.0f));

    GameplaySession::Action ride { .before = mounted, .after = ridden,
        .durationSeconds = durations[2] };
    presentation.resetEntities(mounted);
    ride.presentation = presentation.buildActionPresentation(ride, &puzzleBoard);
    CHECK(std::ranges::all_of(ride.presentation.motions, [](const auto& motion) {
        return motion.arcHeight == 0.0f;
    }));
    presentation.beginAction(ride, mounted);
    presentation.seekAction(ride, 0.8f);
    CHECK(near(presentation.movables()[0].renderPosition.x, 3.5f));
    CHECK(near(presentation.movables()[1].renderPosition.x, 3.5f));
    CHECK(near(presentation.movables()[0].renderPosition.z, 1.0f));
    presentation.scheduleRoundRockSkips(puzzleBoard, ride, 1.0f);
    RenderFrameData frame;
    presentation.appendWaterRippleRenderData(frame);
    CHECK(frame.waterRippleCount == 0);
}

void testRoundRockRenderedChainUsesEachHopsLilyPadSupport()
{
    TEST("roundRockRenderedChainUsesEachHopsLilyPadSupport");
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({ { ".WWWW." }, { "C     " } },
        "round rock rendered pickup chain");
    auto action = roundRockSkipTimeline(1, 2.1f);
    action.before.movables.push_back({ .id = 8, .type = TileType::LilyPad,
        .cell = { 3, 0, 1 } });
    GameState skipped = action.before;
    skipped.movables[0].cell.x = 2;
    GameState mounted = skipped;
    mounted.movables[0].cell = { 3, 0, 1 };
    mounted.movables[0].sliding.reset();
    mounted.movables[1].sliding = MoveDirection::Right;
    GameState ridden = mounted;
    ridden.movables[0].cell.x = 4;
    ridden.movables[1].cell.x = 4;
    action.after = ridden;
    action.after.movables[1].sliding.reset();
    GameplayPresentation presentation;
    presentation.resetEntities(action.before);
    action.presentation = presentation.buildActionPresentation(action,
        std::vector<GameState> { skipped, mounted, action.after }, &puzzleBoard);
    presentation.beginAction(action, action.before);
    const auto frameAt = [&](float seconds) {
        presentation.seekAction(action, seconds);
        return RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(), .puzzle = puzzleBoard, .state = action.before,
            .moving = true, .projectedState = action.after,
            .presentation = presentation, .settings = {},
        });
    };
    const auto tileFor = [](const RenderFrameData& frame, EntityId id) {
        return std::ranges::find_if(frame.tiles, [&](const auto& tile) {
            return tile.renderableId == id && !tile.pickOnly && !tile.isEditorPreview;
        });
    };
    const auto freeHop = frameAt(0.125f);
    const auto freeRock = tileFor(freeHop, 7);
    const auto waitingPad = tileFor(freeHop, 8);
    CHECK(freeRock != freeHop.tiles.end() && waitingPad != freeHop.tiles.end());
    if (freeRock != freeHop.tiles.end() && waitingPad != freeHop.tiles.end()) {
        CHECK(near(freeRock->baseElevation, 1.16f));
        CHECK(std::abs(waitingPad->baseElevation - 0.82f) < 0.015f);
    }
    const auto pickup = frameAt(0.375f);
    const auto pickupRock = tileFor(pickup, 7);
    const auto pickupPad = tileFor(pickup, 8);
    CHECK(pickupRock != pickup.tiles.end() && pickupPad != pickup.tiles.end());
    if (pickupRock != pickup.tiles.end() && pickupPad != pickup.tiles.end()) {
        const float linearBoardingHeight = std::lerp(1.0f,
            pickupPad->baseElevation + config::lilyPadRideHeight, 0.5f);
        CHECK(near(pickupRock->baseElevation, linearBoardingHeight + 0.16f));
    }
    for (float seconds : { 0.75f, 1.3f, 2.1f }) {
        const auto frame = frameAt(seconds);
        const auto rock = tileFor(frame, 7);
        const auto pad = tileFor(frame, 8);
        CHECK(rock != frame.tiles.end() && pad != frame.tiles.end());
        if (rock != frame.tiles.end() && pad != frame.tiles.end()) {
            CHECK(near(rock->baseElevation - pad->baseElevation,
                config::lilyPadRideHeight));
            CHECK(std::abs(pad->baseElevation - 0.82f) < 0.015f);
            CHECK(pad->position.x <= 4.0f);
        }
    }
}

void testConcurrentRoundRockSkipKeepsItsOwnSpeedBesideAPad()
{
    TEST("concurrentRoundRockSkipKeepsItsOwnSpeedBesideAPad");
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({ { ".WWW.", ".WWW." },
        { "C    ", "     " } }, "parallel round rock skip and ride");
    GameState before = stateWithPlayer({ 0, 0, 1 });
    before.movables = {
        { .id = 7, .type = TileType::RoundRock, .cell = { 1, 0, 1 },
          .sliding = MoveDirection::Right },
        { .id = 8, .type = TileType::LilyPad, .cell = { 1, 1, 1 },
          .sliding = MoveDirection::Right },
        { .id = 9, .type = TileType::RoundRock, .cell = { 1, 1, 1 } },
    };
    GameState first = before;
    for (auto& movable : first.movables) ++movable.cell.x;
    GameState after = first;
    for (auto& movable : after.movables) ++movable.cell.x;
    GameplaySession::Action action { .before = before, .after = after,
        .durationSeconds = 2.0f };
    GameplayPresentation presentation;
    presentation.resetEntities(before);
    action.presentation = presentation.buildActionPresentation(action,
        std::vector<GameState> { first, after }, &puzzleBoard);
    // The pads take a second for a tile here, and the stone half a step.
    constexpr float hopSeconds = 0.5f / config::lilyPadMovementDurationMultiplier;
    std::size_t freeTracks = 0;
    for (const auto& motion : action.presentation.motions) {
        if (motion.target != EntityTarget { EntityKind::Movable, 7 }) continue;
        CHECK(near(motion.startSeconds, hopSeconds * static_cast<float>(freeTracks)));
        CHECK(near(motion.durationSeconds, hopSeconds));
        CHECK(motion.arcHeight > 0.0f);
        ++freeTracks;
    }
    CHECK(freeTracks == 2);
    presentation.beginAction(action, before);
    const auto frameAt = [&](float seconds) {
        presentation.seekAction(action, seconds);
        return RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(), .puzzle = puzzleBoard, .state = before,
            .moving = true, .projectedState = after,
            .presentation = presentation, .settings = {},
        });
    };
    const auto tileFor = [](const RenderFrameData& frame, EntityId id) {
        return std::ranges::find_if(frame.tiles, [&](const auto& tile) {
            return tile.renderableId == id && !tile.pickOnly && !tile.isEditorPreview;
        });
    };
    for (const float seconds : { hopSeconds * 0.5f, 0.25f, 0.5f, 0.75f, 1.5f }) {
        const auto frame = frameAt(seconds);
        const auto free = tileFor(frame, 7);
        const auto pad = tileFor(frame, 8);
        const auto rider = tileFor(frame, 9);
        CHECK(free != frame.tiles.end() && pad != frame.tiles.end() && rider != frame.tiles.end());
        if (free == frame.tiles.end() || pad == frame.tiles.end() || rider == frame.tiles.end()) continue;
        CHECK(near(free->position.x, 1.0f + std::min(seconds / hopSeconds, 2.0f)));
        CHECK(near(pad->position.x, 1.0f + seconds));
        CHECK(near(rider->position.x, pad->position.x));
        CHECK(near(rider->baseElevation - pad->baseElevation, config::lilyPadRideHeight));
        CHECK(std::abs(pad->baseElevation - 0.82f) < 0.015f);
        CHECK(free->baseElevation >= 1.0f);
        if (seconds == hopSeconds * 0.5f) CHECK(near(free->baseElevation, 1.16f));
    }
}

void testRoundRockImpactRingsFollowContactsAndClearWithReset()
{
    TEST("roundRockImpactRingsFollowContactsAndClearWithReset");
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({ { ".WWWWW." }, { "C      " } },
        "round rock timed impact rings");
    const auto action = roundRockSkipTimeline(3, 0.2f);
    GameplayPresentation presentation;
    presentation.resetEntities(action.before);
    const auto ripples = [&] {
        RenderFrameData frame;
        presentation.appendWaterRippleRenderData(frame);
        return frame;
    };
    // A deferred action must retain its first contact without showing any of
    // the later contacts before the stone reaches them.
    presentation.scheduleRoundRockSkips(puzzleBoard, action, -0.3f);
    CHECK(ripples().waterRippleCount == 0);
    presentation.advanceWaterRipples(0.49f);
    CHECK(ripples().waterRippleCount == 0);
    presentation.advanceWaterRipples(0.02f);
    auto frame = ripples();
    CHECK(frame.waterRippleCount == 1);
    if (frame.waterRippleCount == 1) {
        CHECK(near(frame.waterRipples[0].position.x, 2.5f));
        CHECK(near(frame.waterRipples[0].ageSeconds, 0.01f));
        CHECK(frame.waterRipples[0].radiusScale < 1.0f);
        CHECK(frame.waterRipples[0].intensity < 1.0f);
    }
    presentation.advanceWaterRipples(0.2f);
    frame = ripples();
    CHECK(frame.waterRippleCount == 2);
    if (frame.waterRippleCount == 2) {
        CHECK(near(frame.waterRipples[0].position.x, 2.5f));
        CHECK(near(frame.waterRipples[1].position.x, 3.5f));
        CHECK(near(frame.waterRipples[0].ageSeconds, 0.21f));
        CHECK(near(frame.waterRipples[1].ageSeconds, 0.01f));
    }
    presentation.advanceWaterRipples(config::waterImpactRippleLifetimeSeconds + 0.2f);
    CHECK(ripples().waterRippleCount == 0);
    presentation.scheduleRoundRockSkips(puzzleBoard, action, 0.61f);
    CHECK(ripples().waterRippleCount == 3);
    presentation.resetEntities(action.after);
    CHECK(ripples().waterRippleCount == 0);
    presentation.scheduleRoundRockSkips(puzzleBoard, action);
    presentation.clearWaterRipples();
    presentation.advanceWaterRipples(0.7f);
    CHECK(ripples().waterRippleCount == 0);
    auto reversed = action;
    reversed.reversed = true;
    presentation.scheduleRoundRockSkips(puzzleBoard, reversed, 0.61f);
    CHECK(ripples().waterRippleCount == 0);
}

void testLongRoundRockSkipRetainsItsEarliestPendingContacts()
{
    TEST("longRoundRockSkipRetainsItsEarliestPendingContacts");
    const std::size_t hops = RenderFrameData::waterRippleCapacity + 8;
    const std::string water = "." + std::string(hops + 3, 'W');
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({ { water },
        { "C" + std::string(hops + 3, ' ') } }, "long round rock skip");
    const auto action = roundRockSkipTimeline(hops, 0.2f);
    GameplayPresentation presentation;
    presentation.resetEntities(action.before);
    presentation.scheduleRoundRockSkips(puzzleBoard, action);
    presentation.advanceWaterRipples(0.21f);
    RenderFrameData first;
    presentation.appendWaterRippleRenderData(first);
    CHECK(first.waterRippleCount == 1);
    if (first.waterRippleCount == 1) {
        CHECK(near(first.waterRipples[0].position.x, 2.5f));
        CHECK(near(first.waterRipples[0].ageSeconds, 0.01f));
    }
    presentation.advanceWaterRipples(action.durationSeconds);
    RenderFrameData last;
    presentation.appendWaterRippleRenderData(last);
    CHECK(last.waterRippleCount > 0);
    CHECK(last.waterRippleCount <= RenderFrameData::waterRippleCapacity);
    CHECK(std::ranges::any_of(std::span(last.waterRipples.data(), last.waterRippleCount),
        [&](const auto& ripple) {
            return near(ripple.position.x, static_cast<float>(hops) + 1.5f);
        }));
    presentation.advanceWaterRipples(config::waterImpactRippleLifetimeSeconds);
    RenderFrameData expired;
    presentation.appendWaterRippleRenderData(expired);
    CHECK(expired.waterRippleCount == 0);
}

void testRockScratchesClipPhysicalTracksToGround()
{
    TEST("rockScratchesClipPhysicalTracksToGround");
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({ { ".W.#.." }, { "C     " } },
        "ground scratch clipping");
    GameState before = stateWithPlayer({ 0, 0, 1 });
    before.movables.push_back({ .id = 7, .type = TileType::Rock,
        .cell = { 0, 0, 1 } });
    GameplaySession::Action action { .before = before, .after = before,
        .durationSeconds = 5.0f, .playerPushing = true };
    action.presentation.motions.push_back({
        .target = { EntityKind::Movable, 7 },
        .from = { 0, 0, 1 }, .to = { 5, 0, 1 }, .durationSeconds = 5.0f,
    });
    GameplayPresentation presentation;
    presentation.resetEntities(before);
    presentation.scheduleRockScratches(puzzleBoard, action, 5.0f);
    const auto frameAt = [&] {
        return RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(), .puzzle = puzzleBoard, .state = before,
            .moving = true, .projectedState = before,
            .presentation = presentation, .settings = {},
        });
    };
    auto frame = frameAt();
    CHECK(frame.rockScratchCount == 4);
    if (frame.rockScratchCount == 4) {
        constexpr std::array starts { 0.5f, 2.0f, 4.0f, 5.0f };
        constexpr std::array ends { 1.0f, 3.0f, 5.0f, 5.5f };
        for (std::size_t index = 0; index < starts.size(); ++index) {
            CHECK(near(frame.rockScratches[index].start.x, starts[index]));
            CHECK(near(frame.rockScratches[index].end.x, ends[index]));
            CHECK(near(frame.rockScratches[index].start.z, 1.0f));
            CHECK(near(frame.rockScratches[index].end.z, 1.0f));
        }
    }
    presentation.clearRockScratches();
    // Physical tracks on each side of a portal leave a gap between them.
    action.presentation.motions = {
        { .target = { EntityKind::Movable, 7 }, .from = { 0, 0, 1 },
          .to = { 0.4f, 0, 1 }, .durationSeconds = 0.5f },
        { .target = { EntityKind::Movable, 7 }, .from = { 4.6f, 0, 1 },
          .to = { 5, 0, 1 }, .startSeconds = 0.5f, .durationSeconds = 0.5f },
    };
    presentation.scheduleRockScratches(puzzleBoard, action, 1.0f);
    frame = frameAt();
    CHECK(frame.rockScratchCount == 2);
    if (frame.rockScratchCount == 2) {
        CHECK(near(frame.rockScratches[0].end.x, 0.9f));
        CHECK(near(frame.rockScratches[1].start.x, 5.1f));
    }
    presentation.clearRockScratches();
    action.before.movables[0].type = TileType::Ice;
    presentation.scheduleRockScratches(puzzleBoard, action, 1.0f);
    CHECK(frameAt().rockScratchCount == 0);
    action.before.movables[0].type = TileType::Rock;
    action.playerPushing = false;
    action.playerPulling = true;
    presentation.scheduleRockScratches(puzzleBoard, action, 1.0f);
    CHECK(frameAt().rockScratchCount == 2);
    presentation.clearRockScratches();
    action.playerPulling = false;
    presentation.scheduleRockScratches(puzzleBoard, action, 1.0f);
    CHECK(frameAt().rockScratchCount == 0);
    action.playerPushing = true;
    action.presentation.motions = {
        { .target = { EntityKind::Movable, 7 }, .from = { 0, 0, 2 },
          .to = { 0, 0, 1 }, .durationSeconds = 0.5f },
        { .target = { EntityKind::Movable, 7 }, .from = { 0, 0, 1 },
          .to = { 1, 0, 2 }, .durationSeconds = 0.5f },
    };
    presentation.scheduleRockScratches(puzzleBoard, action, 1.0f);
    CHECK(frameAt().rockScratchCount == 0);
}

void testFallingRockScratchesStopAtDepartureGroundEdge()
{
    TEST("fallingRockScratchesStopAtDepartureGroundEdge");
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({ { ".W ." }, { "C   " } },
        "falling rock scratches");
    GameState before = stateWithPlayer({ 0, 0, 1 });
    before.movables.push_back({ .id = 7, .type = TileType::Rock,
        .cell = { 0, 0, 1 } });
    GameplaySession::Action action { .before = before, .after = before,
        .durationSeconds = 2.0f, .playerPushing = true };
    action.presentation.motions = {
        { .target = { EntityKind::Movable, 7 }, .from = { 0, 0, 1 },
          .to = { 1, 0, 0 }, .durationSeconds = 2.0f },
        { .target = { EntityKind::Movable, 7 }, .from = { 3, 0, 1 },
          .to = { 2, 0, 0 }, .durationSeconds = 2.0f },
    };
    GameplayPresentation presentation;
    presentation.resetEntities(before);
    presentation.scheduleRockScratches(puzzleBoard, action, 2.0f);
    RenderFrameData frame;
    presentation.appendRockScratchRenderData(frame);
    CHECK(frame.rockScratchCount == 2);
    if (frame.rockScratchCount == 2) {
        CHECK(near(frame.rockScratches[0].start.x, 0.5f));
        CHECK(near(frame.rockScratches[0].end.x, 1.0f));
        CHECK(near(frame.rockScratches[0].durationSeconds, 0.5f));
        CHECK(near(frame.rockScratches[1].start.x, 3.5f));
        CHECK(near(frame.rockScratches[1].end.x, 3.0f));
        CHECK(near(frame.rockScratches[1].durationSeconds, 0.5f));
        CHECK(near(frame.rockScratches[0].end.z, 1.0f));
        CHECK(near(frame.rockScratches[1].end.z, 1.0f));
    }
}

void testRockScratchBudgetUsesDepositionOrder()
{
    TEST("rockScratchBudgetUsesDepositionOrder");
    constexpr float scratchDuration = .1f;
    constexpr float scratchLength = .1f;
    constexpr float offsetPerScratch = .25f / static_cast<float>(RenderFrameData::rockScratchCapacity);
    constexpr float scratchExpiry = config::rockScratchLifetimeSeconds + scratchDuration;
    constexpr float deferredStart = scratchExpiry + 1.0f;
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({ { "." }, { "C" } },
        "bounded ground scratches");
    GameState before = stateWithPlayer({ 0, 0, 1 });
    before.movables.push_back({ .id = 7, .type = TileType::Rock,
        .cell = { 0, 0, 1 } });
    GameplaySession::Action action { .before = before, .after = before,
        .durationSeconds = scratchDuration, .playerPushing = true };
    action.presentation.motions.push_back({
        .target = { EntityKind::Movable, 7 }, .from = { 0, 0, 1 },
        .to = { scratchLength, 0, 1 }, .durationSeconds = scratchDuration,
    });
    GameplayPresentation presentation;
    presentation.resetEntities(before);
    // This action is admitted first but deposits last. A full queue must not
    // discard it merely because it was admitted before the immediate pushes.
    presentation.scheduleRockScratches(puzzleBoard, action, -deferredStart);
    // Keep each motion inside one tile so it deposits exactly one scratch.
    for (std::size_t index = 0; index < RenderFrameData::rockScratchCapacity; ++index) {
        const float offset = offsetPerScratch * static_cast<float>(index);
        action.presentation.motions[0].from.x = offset;
        action.presentation.motions[0].to.x = offset + scratchLength;
        presentation.scheduleRockScratches(puzzleBoard, action, 0.0f);
    }
    RenderFrameData frame;
    presentation.appendRockScratchRenderData(frame);
    CHECK(frame.rockScratchCount == RenderFrameData::rockScratchCapacity - 1);
    if (frame.rockScratchCount > 0) {
        CHECK(near(frame.rockScratches[0].start.x, .5f + offsetPerScratch));
    }
    presentation.advanceRockScratches(deferredStart);
    frame = {};
    presentation.appendRockScratchRenderData(frame);
    CHECK(frame.rockScratchCount == 1);
    if (frame.rockScratchCount == 1) {
        CHECK(near(frame.rockScratches[0].start.x, 0.5f));
        CHECK(near(frame.rockScratches[0].ageSeconds, 0.0f));
    }
    presentation.advanceRockScratches(scratchExpiry);
    frame = {};
    presentation.appendRockScratchRenderData(frame);
    CHECK(frame.rockScratchCount == 0);
}

void testDrownedPlayerRemainsVisibleBelowWaterAndPlaysDeathTransition()
{
    TEST("drownedPlayerRemainsVisibleBelowWaterAndPlaysDeathTransition");
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({
        { ".W#" },
        { "C  " },
    }, "drowned player frame");
    const GameState before = stateWithPlayer(puzzleBoard.playerStart());
    GameState drowned = before;
    drowned.players[0].cell = { 1, 0, 1 };
    drowned.players[0].dead = true;
    drowned.players[0].drowned = true;

    AnimationCatalog animations = testAnimationCatalog();
    GameplayPresentation presentation;
    presentation.setAnimationCatalog(&animations);
    presentation.resetEntities(before);
    GameplaySession::Action action {
        .before = before,
        .after = drowned,
        .durationSeconds = 1.0f,
        .facingDirection = MoveDirection::Right,
    };
    action.presentation = presentation.buildActionPresentation(action);
    presentation.beginAction(action, action.before);
    presentation.seekAction(action, 0.9f);

    CHECK(presentation.players()[0].animationUse == AnimationUse::PlayerDeath);
    CHECK(presentation.players()[0].motion.renderPosition.z < 1.0f);

    const PresentationSettings settings;
    const RenderFrameData frame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(),
        .puzzle = puzzleBoard,
        .state = drowned,
        .moving = false,
        .projectedState = action.after,
        .presentation = presentation,
        .settings = settings,
    });
    CHECK(frame.waterSurfaces.size() == 1);

    const auto player = std::ranges::find_if(
        frame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.model == testManifest().playerModel();
        });
    CHECK(player != frame.tiles.end());
    if (player != frame.tiles.end()) {
        CHECK(near(
            player->baseElevation,
            presentation.players()[0].motion.renderPosition.z));
        CHECK(player->animation == testManifest().playerDeathAnimation());
        CHECK(player->animationFallback == testManifest().playerDeadIdleAnimation());
        CHECK(!player->animationLoops);
    }

    presentation.resetEntities(drowned);
    const RenderFrameData restoredFrame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(),
        .puzzle = puzzleBoard,
        .state = drowned,
        .moving = false,
        .projectedState = {},
        .presentation = presentation,
        .settings = settings,
    });
    const auto restoredPlayer = std::ranges::find_if(
        restoredFrame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.model == testManifest().playerModel();
        });
    CHECK(restoredPlayer != restoredFrame.tiles.end());
    if (restoredPlayer != restoredFrame.tiles.end()) {
        CHECK(restoredPlayer->animation == testManifest().playerDeadIdleAnimation());
        CHECK(restoredPlayer->animationFallback.isNone());
        CHECK(restoredPlayer->animationLoops);
    }
}

void testVoidDeathFallsThroughTheBoardAndRewindsFromBelow()
{
    TEST("voidDeathFallsThroughTheBoardAndRewindsFromBelow");
    const Puzzle puzzleBoard = Puzzle::loadFromLayers({ { ".. ." }, { "  C " } }, "void fall");
    const GameState hanging = rules::initialState(puzzleBoard);
    const auto down = plans::planFalls(puzzleBoard, hanging, {}, 0.5f);
    CHECK(down.has_value());
    if (!down) return;
    // Level with the lowest floor first, and then out of the board.
    const GameState before = down->action.after;
    CHECK(before.players[0].cell == GridPosition3({ 2, 0, 0 }) && !before.players[0].dead);
    const auto planned = plans::planFalls(puzzleBoard, before, {}, 1.0f);
    CHECK(planned.has_value());
    if (!planned) return;
    GameplaySession::Action action = planned->action;
    CHECK(action.after.players[0].cell == GridPosition3({ 2, 0, 0 }));
    CHECK(action.after.players[0].dead);
    CHECK(!action.after.players[0].drowned);

    AnimationCatalog animations = testAnimationCatalog();
    GameplayPresentation presentation;
    presentation.setAnimationCatalog(&animations);
    presentation.resetEntities(before);
    action.presentation = presentation.buildActionPresentation(action, &puzzleBoard);
    CHECK(near(action.presentation.durationSeconds, 1.0f));
    presentation.beginAction(action, before);

    presentation.seekAction(action, .5f);
    CHECK(near(presentation.players()[0].motion.renderPosition.x, 2.0f));
    CHECK(near(presentation.players()[0].motion.renderPosition.z, -.5f));
    CHECK(presentation.players()[0].animationUse == AnimationUse::PlayerDeath);

    const PresentationSettings settings;
    const auto heroDrawn = [&](const GameState& state, const GameState& projected, bool moving) {
        auto frame = RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(),
            .puzzle = puzzleBoard,
            .state = state,
            .moving = moving,
            .projectedState = projected,
            .presentation = presentation,
            .settings = settings,
        });
        return std::ranges::any_of(frame.tiles, [](const auto& tile) {
            return tile.model == testManifest().playerModel();
        });
    };
    CHECK(heroDrawn(before, action.after, true));
    presentation.finishAction(action.after);
    CHECK(!heroDrawn(action.after, action.after, false));

    const auto undo = plans::inverted(action);
    presentation.beginAction(undo, action.after);
    presentation.seekAction(undo, .75f);
    CHECK(near(presentation.players()[0].motion.renderPosition.x, 2.0f));
    CHECK(near(presentation.players()[0].motion.renderPosition.z, -.25f));
    CHECK(heroDrawn(action.after, before, true));
    presentation.finishAction(before);
    CHECK(near(presentation.players()[0].motion.renderPosition.z, 0.0f));
    CHECK(heroDrawn(before, before, false));

    auto onMinecart = action.after;
    onMinecart.minecarts.push_back({ .cell = onMinecart.players[0].cell });
    presentation.resetEntities(onMinecart);
    CHECK(near(presentation.players()[0].motion.renderPosition.z, 0.0f));
}

void testPushedActorsFallThroughTheBoardAndReappearOnUndo()
{
    TEST("pushedActorsFallThroughTheBoardAndReappearOnUndo");
    for (const bool enemy : { false, true }) {
        const Puzzle puzzleBoard = Puzzle::loadFromLayers(
            { { ".. ." }, { enemy ? "KN  " : "KR  " } }, "pushed into void");
        const GameState before = rules::initialState(puzzleBoard);
        const auto planned = plans::planPlayerStep(puzzleBoard, before, MoveDirection::Right, {}, 1.0f);
        CHECK(planned.has_value());
        if (!planned) continue;
        GameplaySession::Action action = planned->action;
        CHECK(action.playerPushing);
        const GameState hanging = action.after;
        CHECK((enemy ? hanging.enemies[0].cell : hanging.movables[0].cell) == GridPosition3({ 2, 0, 1 }));
        const auto down = plans::planFalls(puzzleBoard, hanging, {}, 0.5f);
        CHECK(down.has_value());
        if (!down) continue;
        const GameState edge = down->action.after;
        const auto fall = plans::planFalls(puzzleBoard, edge, {}, 1.0f);
        CHECK(fall.has_value());
        if (!fall) continue;
        action = fall->action;
        const auto fellIntoVoid = [&](const auto& actor) {
            CHECK(actor.dead && !actor.fallen);
            CHECK(actor.cell == GridPosition3({ 2, 0, 0 }));
        };
        if (enemy) fellIntoVoid(action.after.enemies[0]);
        else fellIntoVoid(action.after.movables[0]);

        GameplayPresentation presentation;
        presentation.resetEntities(edge);
        action.presentation = presentation.buildActionPresentation(action, &puzzleBoard);
        presentation.beginAction(action, edge);
        presentation.seekAction(action, .5f);
        const auto visual = [&]() -> const GameplayPresentation::EntityVisual& {
            return enemy ? presentation.enemies()[0].motion : presentation.movables()[0];
        };
        CHECK(near(visual().renderPosition.z, -.5f));

        const PresentationSettings settings;
        const auto rendered = [&](const GameState& state, const GameState& projected, bool moving) {
            const auto frame = RenderFrameBuilder::buildGameplay({
                .manifest = testManifest(),
                .puzzle = puzzleBoard,
                .state = state,
                .moving = moving,
                .projectedState = projected,
                .presentation = presentation,
                .settings = settings,
            });
            return std::ranges::any_of(frame.tiles, [&](const auto& tile) {
                return tile.renderableId == visual().target.id;
            });
        };
        CHECK(rendered(edge, action.after, true));
        presentation.finishAction(action.after);
        CHECK(!rendered(action.after, action.after, false));

        const auto undo = plans::inverted(action);
        presentation.beginAction(undo, action.after);
        presentation.seekAction(undo, .75f);
        CHECK(near(visual().renderPosition.z, -.25f));
        CHECK(rendered(action.after, edge, true));
    }
}

void testTileDecorationHoverPreviewMatchesRaisedSurfacePlacement()
{
    TEST("tileDecorationHoverPreviewMatchesRaisedSurfacePlacement");
    AssetManifest manifest = testManifest();
    const RenderModel decoration = manifest.addModel({
        .name = "TileDecorationGrassCorner03",
        .path = "tile_grass_corner_03.glb",
        .preserveSourceScale = true,
    });
    CHECK(!decoration.isCube());

    PuzzleEditor editor;
    editor.newDocument(3, 3, false);
    CHECK(editor.setCell({ 1, 1, 1 }, TileType::Wall));
    // Leave the other decoration palette populated to catch previews that
    // accidentally read its brush instead of the active tile decoration.
    editor.setSelectedDecorationModel("Decoration");
    editor.setTileDecorationBrush({
        TileDecorations::Style::Grass, TileDecorations::Layout::Corner, 2, 3,
    });
    const GridPosition3 surface =
        editor.resolveEditTarget({ 1, 1, 0 }, false, false);
    CHECK((surface == GridPosition3 { 1, 1, 2 }));
    const auto placement = editor.decorationPlacementPreview(surface);
    CHECK(placement.has_value());
    if (!placement) return;
    CHECK(placement->model == "TileDecorationGrassCorner03");

    const RenderFrameData hoverFrame = RenderFrameBuilder::buildEditor({
        .manifest = manifest,
        .editor = editor,
        .settings = {},
        .hoverCell = surface,
    });
    const auto preview = std::ranges::find_if(
        hoverFrame.tiles,
        [decoration](const RenderFrameData::Tile& tile) {
            return tile.model == decoration && tile.isEditorPreview;
        });
    CHECK(preview != hoverFrame.tiles.end());
    if (preview == hoverFrame.tiles.end()) return;
    CHECK(preview->cell == surface);
    CHECK(!preview->pickable);
    CHECK(!preview->affectsCameraFit);
    CHECK(!preview->showGrid);
    CHECK(near(preview->baseElevation, 2.0f));
    CHECK(preview->modelTransform.has_value());
    if (!preview->modelTransform) return;
    const auto& transform = *preview->modelTransform;
    CHECK((transform.translation == Vec3 { 1.5f, 1.5f, 2.0f }));
    CHECK(transform.translation == placement->position);
    CHECK(near(transform.rotationRadians.x, 0.0f));
    CHECK(near(transform.rotationRadians.y, 0.0f));
    CHECK(near(transform.rotationRadians.z, 4.71238898038f));
    CHECK((transform.scale == Vec3 { 1.0f, 1.0f, 1.0f }));
    CHECK((transform.pivot == Vec3 { 0.0f, 0.0f, 0.0f }));
    CHECK(editor.decorations().empty());

    CHECK(editor.placeDecoration(surface));
    CHECK(editor.decorations().size() == 1);
    CHECK(!editor.selectedDecorationIndex());
    if (editor.decorations().empty()) return;
    CHECK(editor.decorations().front() == *placement);
    const RenderFrameData placedFrame = RenderFrameBuilder::buildEditor({
        .manifest = manifest,
        .editor = editor,
        .settings = {},
    });
    const auto placed = std::ranges::find_if(
        placedFrame.tiles,
        [decoration](const RenderFrameData::Tile& tile) {
            return tile.model == decoration && !tile.isEditorPreview;
        });
    CHECK(placed != placedFrame.tiles.end());
    if (placed != placedFrame.tiles.end()) {
        CHECK(placed->modelTransform == preview->modelTransform);
        CHECK(placed->editorDecorationHighlight ==
            RenderFrameData::EditorDecorationHighlight::None);
    }

    CHECK(editor.selectDecoration(0));
    const RenderFrameData selectedFrame = RenderFrameBuilder::buildEditor({
        .manifest = manifest,
        .editor = editor,
        .settings = {},
    });
    const auto selected = std::ranges::find_if(
        selectedFrame.tiles,
        [decoration](const RenderFrameData::Tile& tile) {
            return tile.model == decoration && !tile.isEditorPreview;
        });
    CHECK(selected != selectedFrame.tiles.end());
    if (selected != selectedFrame.tiles.end()) {
        CHECK(selected->editorDecorationHighlight ==
            RenderFrameData::EditorDecorationHighlight::Selected);
    }
}

void testCompleteFenceHoverPreviewMatchesPlacedPartsOnWallLayer()
{
    TEST("completeFenceHoverPreviewMatchesPlacedPartsOnWallLayer");
    AssetManifest manifest = testManifest();
    PuzzleEditor incompleteKitEditor;
    incompleteKitEditor.newDocument(4, 4, false);
    incompleteKitEditor.setLayerLocked(false);
    CHECK(incompleteKitEditor.setCell({ 1, 1, 1 }, TileType::Wall));
    incompleteKitEditor.setTileDecorationBrush({ .style = TileDecorations::Style::Fence });
    CHECK(!incompleteKitEditor.decorationPlacementPreviews({ 1, 1, 2 }).empty());
    // An editor can briefly see a partial manifest while content is reloaded.
    // Missing any assembly component must hide the whole ghost without a throw.
    const auto incompleteFrame = RenderFrameBuilder::buildEditor({
        .manifest = manifest,
        .editor = incompleteKitEditor,
        .settings = {},
        .hoverCell = GridPosition3 { 1, 1, 2 },
    });
    CHECK(std::ranges::none_of(incompleteFrame.tiles, [](const auto& tile) {
        return tile.isEditorPreview && tile.modelTransform.has_value();
    }));
    for (const std::string part : { "Slats", "Post" }) {
        for (int variant = 1; variant <= 4; ++variant) {
            const auto model = manifest.addModel({
                .name = "TileDecorationFence" + part + "0" + std::to_string(variant),
                .path = "fence_" + part + "_0" + std::to_string(variant) + ".glb",
                .preserveSourceScale = true,
            });
            CHECK(!model.isCube());
        }
    }
    const auto isFence = [&](const RenderFrameData::Tile& tile) {
        return !tile.model.isCube() &&
            manifest.model(tile.model).name.starts_with("TileDecorationFence");
    };
    PuzzleEditor editor;
    editor.newDocument(4, 4, false);
    CHECK(editor.setCell({ 1, 1, 1 }, TileType::Wall));
    editor.setLayerLocked(true);
    editor.setActiveLayer(1);
    editor.setTileDecorationBrush({
        TileDecorations::Style::Fence, TileDecorations::Layout::Corner, 0, 0,
    });
    const GridPosition3 hover { 1, 1, 2 };
    const auto placements = editor.decorationPlacementPreviews(hover);
    CHECK(placements.size() >= 5);
    if (placements.empty()) return;
    const RenderFrameData hoverFrame = RenderFrameBuilder::buildEditor({
        .manifest = manifest,
        .editor = editor,
        .settings = {},
        .hoverCell = hover,
    });
    CHECK(static_cast<std::size_t>(std::ranges::count_if(hoverFrame.tiles, isFence)) == placements.size());
    std::vector<RenderFrameData::ModelTransform> ghostTransforms;
    for (const auto& placement : placements) {
        const auto ghost = std::ranges::find_if(hoverFrame.tiles, [&](const auto& tile) {
            return tile.model == manifest.modelIdByName(placement.model) &&
                tile.isEditorPreview && tile.modelTransform &&
                tile.modelTransform->translation == placement.position;
        });
        CHECK(ghost != hoverFrame.tiles.end());
        if (ghost == hoverFrame.tiles.end()) return;
        CHECK(!ghost->pickable && !ghost->affectsCameraFit && !ghost->showGrid);
        CHECK(!ghost->editorDecorationIndex);
        CHECK(ghost->cell.z == 1);
        CHECK(near(ghost->baseElevation, 1.0f));
        CHECK(ghost->modelTransform->scale == placement.scale);
        CHECK((ghost->modelTransform->pivot == Vec3 { 0, 0, 0 }));
        constexpr float radiansPerDegree = 0.017453292519943295f;
        CHECK(near(ghost->modelTransform->rotationRadians.x,
            placement.rotationDegrees.x * radiansPerDegree));
        CHECK(near(ghost->modelTransform->rotationRadians.y,
            placement.rotationDegrees.y * radiansPerDegree));
        CHECK(near(ghost->modelTransform->rotationRadians.z,
            placement.rotationDegrees.z * radiansPerDegree));
        ghostTransforms.push_back(*ghost->modelTransform);
    }
    CHECK(editor.decorations().empty());
    CHECK(editor.placeDecoration(hover));
    CHECK(editor.decorations() == placements);
    const RenderFrameData placedFrame = RenderFrameBuilder::buildEditor({
        .manifest = manifest,
        .editor = editor,
        .settings = {},
    });
    CHECK(static_cast<std::size_t>(std::ranges::count_if(placedFrame.tiles, isFence)) == placements.size());
    for (std::size_t index = 0; index < placements.size(); ++index) {
        const auto placed = std::ranges::find_if(placedFrame.tiles, [&](const auto& tile) {
            return isFence(tile) && tile.editorDecorationIndex == index;
        });
        CHECK(placed != placedFrame.tiles.end());
        if (placed == placedFrame.tiles.end()) return;
        CHECK(!placed->isEditorPreview);
        CHECK(placed->cell.z == 1);
        CHECK(placed->modelTransform == ghostTransforms[index]);
    }
    editor.setActiveLayer(0);
    const RenderFrameData lowerFrame = RenderFrameBuilder::buildEditor({
        .manifest = manifest,
        .editor = editor,
        .settings = {},
    });
    CHECK(std::ranges::none_of(lowerFrame.tiles, isFence));
}

void testEditorLayerLockFiltersDecorationsAndTheirLights()
{
    TEST("editorLayerLockFiltersDecorationsAndTheirLights");
    AssetManifest manifest = testManifest();
    const RenderModel tileModel = manifest.addModel({
        .name = "TileDecorationGrassEdge01",
        .path = "tile_grass_edge_01.glb",
        .preserveSourceScale = true,
    });
    const RenderModel meshModel = manifest.modelIdByName("Decoration");
    PuzzleEditor editor;
    editor.newDocument(4, 1, false);
    editor.addLayerAbove();
    editor.setLayerLocked(false);
    constexpr std::array elevations { 0.75f, 1.0f, 1.999f, 2.0f };
    for (std::size_t index = 0; index < elevations.size(); ++index) {
        if (index % 2 == 0) {
            editor.setSelectedDecorationModel("Decoration");
        } else {
            editor.setTileDecorationBrush({
                TileDecorations::Style::Grass, TileDecorations::Layout::Edge, 0, 0,
            });
        }
        CHECK(editor.placeDecoration({ static_cast<int>(index), 0,
            static_cast<int>(elevations[index]) }));
        CHECK(editor.selectDecoration(index));
        auto decoration = *editor.selectedDecoration();
        decoration.position.z = elevations[index];
        decoration.pointLight = Puzzle::Decoration::PointLight {};
        decoration.pointLight->intensity = static_cast<float>(index + 1);
        CHECK(editor.updateSelectedDecoration(decoration));
    }
    const auto definition = editor.documentDefinition();
    const std::array neighbors { RenderFrameBuilder::EditorInput::OverworldNeighbor {
        .screen = 7, .origin = { 4, 0 }, .width = 4, .height = 1,
        .definition = &definition,
    } };
    const auto build = [&] {
        return RenderFrameBuilder::buildEditor({
            .manifest = manifest, .editor = editor, .settings = {},
            .hoverDecoration = 0, .overworldNeighbors = neighbors,
        });
    };
    const auto isDecoration = [=](const RenderFrameData::Tile& tile) {
        return tile.model == meshModel || tile.model == tileModel;
    };
    const auto unlocked = build();
    CHECK(std::ranges::count_if(unlocked.tiles, isDecoration) == 8);
    CHECK(unlocked.lighting.pointLightCount == 8);

    editor.setActiveLayer(1);
    editor.setLayerLocked(true);
    const auto locked = build();
    CHECK(std::ranges::count_if(locked.tiles, isDecoration) == 4);
    CHECK(locked.lighting.pointLightCount == 4);
    for (const auto& tile : locked.tiles) {
        if (!isDecoration(tile)) continue;
        CHECK(tile.cell.z == 1);
        CHECK(tile.editorDecorationHighlight ==
            RenderFrameData::EditorDecorationHighlight::None);
        if (tile.cell.x < 4) {
            CHECK(tile.editorDecorationIndex.has_value());
            CHECK(tile.editorDecorationIndex == 1U || tile.editorDecorationIndex == 2U);
        } else {
            CHECK(!tile.editorDecorationIndex);
            CHECK(!tile.pickable);
        }
    }
    for (uint32_t index = 0; index < locked.lighting.pointLightCount; ++index) {
        const auto& light = locked.lighting.pointLights[index];
        CHECK(light.intensity == 2.0f || light.intensity == 3.0f);
        CHECK(light.emitterTileIndex.has_value());
        if (light.emitterTileIndex) {
            CHECK(*light.emitterTileIndex < locked.tiles.size());
            if (*light.emitterTileIndex < locked.tiles.size()) {
                CHECK(isDecoration(locked.tiles[*light.emitterTileIndex]));
            }
        }
    }

    CHECK(editor.selectDecoration(2));
    const auto selected = build();
    const auto selectedTile = std::ranges::find_if(selected.tiles, [](const auto& tile) {
        return tile.editorDecorationIndex == 2U;
    });
    CHECK(selectedTile != selected.tiles.end());
    if (selectedTile != selected.tiles.end()) {
        CHECK(selectedTile->editorDecorationHighlight ==
            RenderFrameData::EditorDecorationHighlight::Selected);
    }

    editor.setActiveLayer(0);
    const auto lower = build();
    CHECK(std::ranges::count_if(lower.tiles, isDecoration) == 2);
    CHECK(lower.lighting.pointLightCount == 2);
    CHECK(std::ranges::none_of(lower.tiles, [](const auto& tile) {
        return tile.editorDecorationIndex && *tile.editorDecorationIndex != 0;
    }));
    editor.setActiveLayer(2);
    const auto upper = build();
    CHECK(std::ranges::count_if(upper.tiles, isDecoration) == 2);
    CHECK(upper.lighting.pointLightCount == 2);
    CHECK(std::ranges::none_of(upper.tiles, [](const auto& tile) {
        return tile.editorDecorationIndex && *tile.editorDecorationIndex != 3;
    }));
    editor.setLayerLocked(false);
    CHECK(std::ranges::count_if(build().tiles, isDecoration) == 8);
    CHECK(editor.documentDefinition() == definition);
}

void testGameplayFrameBuildsManifestDecorationInstances()
{
    TEST("gameplayFrameBuildsManifestDecorationInstances");
    const Puzzle puzzleBoard = Puzzle::loadFromDefinition({
        .layers = {
            { "..." },
            { "C  " },
        },
        .decorations = {
            Puzzle::Decoration {
                .model = "Decoration",
                .position = { 1.5f, 0.5f, 1.0f },
                .rotationDegrees = { 0.0f, 0.0f, 90.0f },
                .scale = { 0.5f, 1.5f, 2.0f },
                .pointLight = Puzzle::Decoration::PointLight {
                    .offset = { 1.0f, 0.0f, 0.25f },
                    .color = { 0.2f, 0.6f, 1.0f },
                    .intensity = 3.0f,
                    .range = 4.5f,
                    .castsShadows = true,
                    .shadowBias = 0.002f,
                    .shadowOpacity = 0.75f,
                },
            },
        },
    }, "mesh decorations");
    GameState state = stateWithPlayer(puzzleBoard.playerStart());
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    const RenderFrameData frame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(),
        .puzzle = puzzleBoard,
        .state = state,
        .moving = false,
        .projectedState = {},
        .presentation = presentation,
        .settings = PresentationSettings {},
    });

    const RenderModel decoration =
        testManifest().modelIdByName("Decoration");
    const auto found = std::ranges::find_if(
        frame.tiles,
        [decoration](const RenderFrameData::Tile& tile) {
            return tile.model == decoration &&
                tile.modelTransform.has_value();
        });
    CHECK(found != frame.tiles.end());
    if (found != frame.tiles.end()) {
        CHECK(!found->pickable);
        CHECK(!found->affectsCameraFit);
        CHECK(!found->showGrid);
        CHECK(near(found->modelTransform->translation.x, 1.5f));
        CHECK(near(found->modelTransform->scale.y, 1.5f));
        CHECK(near(found->modelTransform->pivot.x, 0.0f));
        CHECK(near(found->modelTransform->pivot.y, 0.0f));
        CHECK(near(
            found->modelTransform->rotationRadians.z,
            1.57079632679f));
    }
    CHECK(frame.lighting.pointLightCount == 1);
    if (frame.lighting.pointLightCount == 1) {
        const RenderFrameData::PointLight& light =
            frame.lighting.pointLights[0];
        // Local X is scaled by 0.5 and then follows the decoration's 90
        // degree Z rotation; local Z is scaled by 2.
        CHECK(near(light.position.x, 1.5f));
        CHECK(near(light.position.y, 1.0f));
        CHECK(near(light.position.z, 1.5f));
        CHECK(near(light.color.y, 0.6f));
        CHECK(near(light.intensity, 3.0f));
        CHECK(near(light.range, 4.5f));
        CHECK(light.castsShadows);
        CHECK(near(light.shadowOpacity, 0.75f));
        CHECK(light.emitterTileIndex.has_value());
        if (found != frame.tiles.end()) {
            const std::size_t decorationTileIndex =
                static_cast<std::size_t>(
                    std::distance(frame.tiles.begin(), found));
            CHECK(light.excludesShadowCaster(decorationTileIndex));
            CHECK(!light.excludesShadowCaster(
                decorationTileIndex + 1));
        }
    }
}

void testEnemyFacingAttackAndAnimationInstances()
{
    TEST("enemyFacingAttackAndAnimationInstances");
    const Puzzle puzzleBoard = Puzzle::loadFromLayers(
        {
            { "...." },
            { "C N " },
        },
        "enemy presentation");
    GameState before = rules::initialState(puzzleBoard);
    AnimationCatalog animations = testAnimationCatalog();
    animations.setGlobalSpeed(
        testManifest().enemyAttackAnimation(), 2.0f);
    animations.setUseSpeed(AnimationUse::EnemyAttack, 1.5f);
    animations.setGlobalSpeed(testManifest().playerIdleAnimation(), 0.5f);
    animations.setUseSpeed(AnimationUse::EnemyIdle, 0.5f);
    GameplayPresentation presentation;
    presentation.setAnimationCatalog(&animations);
    presentation.resetEntities(before);

    presentation.advanceAnimations(0.01f, before);
    CHECK(presentation.enemies().size() == 1);
    CHECK(presentation.enemies()[0].orientation.z > 0.0f);
    CHECK(presentation.enemies()[0].orientation.z < 1.0f);

    GameState after = before;
    after.players[0].cell = { 1, 0, 1 };
    after.players[0].dead = true;
    GameplaySession::Action action {
        .before = before,
        .after = after,
        .durationSeconds = 0.15f,
        .facingDirection = MoveDirection::Right,
    };
    action.presentation = presentation.buildActionPresentation(action);
    CHECK(action.presentation.animations.size() == 2);
    CHECK(action.presentation.durationSeconds > action.durationSeconds);
    float deathStart = -1.0f;
    for (const ActionAnimationTrack& track : action.presentation.animations) {
        for (const ActionAnimationSegment& segment : track.segments) {
            if (segment.use == AnimationUse::PlayerDeath) {
                deathStart = segment.startSeconds;
            }
        }
    }
    CHECK(near(deathStart, 0.3f));

    presentation.beginAction(action, action.before);
    presentation.seekAction(action, 0.1f);
    CHECK(presentation.enemies()[0].animationUse == AnimationUse::EnemyAttack);
    CHECK(presentation.players()[0].animationUse == AnimationUse::PlayerMove);
    CHECK(near(presentation.players()[0].clipTimeSeconds, 0.1f));

    presentation.seekAction(action, 0.2f);
    CHECK(presentation.players()[0].animationUse == AnimationUse::PlayerIdle);
    const RenderFrameData waitingFrame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(),
        .puzzle = puzzleBoard,
        .state = after,
        .moving = true,
        .projectedState = action.after,
        .presentation = presentation,
        .settings = PresentationSettings {},
        .animations = &animations,
    });
    const auto waitingPlayer = std::ranges::find_if(
        waitingFrame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.model == testManifest().playerModel();
        });
    CHECK(waitingPlayer != waitingFrame.tiles.end());
    if (waitingPlayer != waitingFrame.tiles.end()) {
        CHECK(waitingPlayer->animation ==
            testManifest().playerIdleAnimation());
        CHECK(near(waitingPlayer->animationTimeSeconds, 0.025f));
    }

    presentation.seekAction(action, deathStart + 0.01f);
    CHECK(presentation.players()[0].animationUse == AnimationUse::PlayerDeath);
    CHECK(presentation.enemies()[0].animationUse == AnimationUse::EnemyAttack);
    CHECK(near(presentation.players()[0].clipTimeSeconds, 0.01f));

    const RenderFrameData frame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(),
        .puzzle = puzzleBoard,
        .state = after,
        .moving = true,
        .projectedState = action.after,
        .presentation = presentation,
        .settings = PresentationSettings {},
        .animations = &animations,
    });
    const auto enemy = std::ranges::find_if(
        frame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.model == testManifest().enemyModel();
        });
    const auto player = std::ranges::find_if(
        frame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.model == testManifest().playerModel();
        });
    CHECK(enemy != frame.tiles.end());
    CHECK(player != frame.tiles.end());
    if (enemy != frame.tiles.end() && player != frame.tiles.end()) {
        CHECK(enemy->animation == testManifest().enemyAttackAnimation());
        CHECK(enemy->animationFallback == testManifest().playerIdleAnimation());
        CHECK(!enemy->animationLoops);
        CHECK(enemy->animationInstanceId != 0);
        CHECK(enemy->animationInstanceId != player->animationInstanceId);
        CHECK(near(enemy->baseElevation, 1.0f));
        CHECK(near(enemy->animationTimeSeconds, 0.93f));
        CHECK(near(enemy->animationFallbackTimeSeconds, 0.0775f));
        CHECK(player->animation == testManifest().playerDeathAnimation());
        CHECK(near(player->animationTimeSeconds, 0.01f));
    }

    const GameplaySession::Action undo {
        .before = after,
        .after = before,
        .durationSeconds = 0.15f,
        .reversed = true,
        .facingDirection = MoveDirection::Left,
        .presentation = action.presentation,
    };
    CHECK(near(
        presentation.reverseDuration(undo),
        action.presentation.durationSeconds));
    presentation.beginAction(undo, undo.before);
    presentation.seekAction(undo, 0.0f);
    CHECK(presentation.players()[0].animationUse ==
        AnimationUse::PlayerDeadIdle);
    CHECK(!presentation.players()[0].motion.moving);
    CHECK(near(presentation.players()[0].clipPlaybackRate, -1.0f));

    const float deathSampleElapsed =
        action.presentation.durationSeconds - (deathStart + 0.01f);
    presentation.seekAction(undo, deathSampleElapsed);
    CHECK(presentation.players()[0].animationUse == AnimationUse::PlayerDeath);
    CHECK(!presentation.players()[0].motion.moving);
    CHECK(presentation.enemies()[0].animationUse == AnimationUse::EnemyAttack);
    CHECK(near(presentation.players()[0].clipTimeSeconds, 0.01f));

    const float waitingSampleElapsed =
        action.presentation.durationSeconds - (deathStart - 0.01f);
    presentation.seekAction(undo, waitingSampleElapsed);
    CHECK(presentation.players()[0].animationUse == AnimationUse::PlayerIdle);
    CHECK(presentation.enemies()[0].animationUse == AnimationUse::EnemyAttack);

    const float movementSampleElapsed =
        action.presentation.durationSeconds - 0.1f;
    presentation.seekAction(undo, movementSampleElapsed);
    CHECK(presentation.players()[0].motion.moving);
    CHECK(presentation.players()[0].motion.renderPosition.x < 1.0f);
    CHECK(presentation.players()[0].motion.renderPosition.x > 0.0f);
    CHECK(presentation.players()[0].animationUse == AnimationUse::PlayerMove);
    CHECK(near(presentation.players()[0].clipTimeSeconds, 0.1f));

    const RenderFrameData undoFrame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(),
        .puzzle = puzzleBoard,
        .state = after,
        .moving = true,
        .projectedState = undo.after,
        .presentation = presentation,
        .settings = PresentationSettings {},
        .animations = &animations,
    });
    const auto revivedPlayer = std::ranges::find_if(
        undoFrame.tiles,
        [](const RenderFrameData::Tile& tile) {
            return tile.model == testManifest().playerModel();
        });
    CHECK(revivedPlayer != undoFrame.tiles.end());
    if (revivedPlayer != undoFrame.tiles.end()) {
        CHECK(revivedPlayer->animation ==
            testManifest().playerMoveAnimation());
        CHECK(!revivedPlayer->animationCrossfades);
        CHECK(near(revivedPlayer->animationTimeSeconds, 0.1f));
    }

    presentation.seekAction(undo, action.presentation.durationSeconds);
    CHECK(!presentation.players()[0].motion.moving);
    CHECK(near(presentation.players()[0].motion.renderPosition.x, 0.0f));
}

void testOrangeLongStepsTeleportAndReverseAtTheirEndpoints()
{
    TEST("orangeLongStepsTeleportAndReverseAtTheirEndpoints");
    std::vector<std::vector<std::string>> layers {
        { ".......", ".......", "......." },
        { "       ", "       ", " C#    " },
    };
    layers[1][0][1] = tileTypeToChar(TileType::BeamEmitterOrangeSouth);
    const Puzzle puzzleBoard = loadWithBeamPower({ .layers = layers }, "orange teleport");
    const GameState before = rules::initialState(puzzleBoard);
    GameplaySession::Action action {
        .before = before,
        .after = rules::step(puzzleBoard, before, MoveDirection::Right),
        .durationSeconds = 1.0f,
        .facingDirection = MoveDirection::Right,
    };
    GameplayPresentation presentation;
    presentation.resetEntities(before);
    action.presentation = presentation.buildActionPresentation(action, &puzzleBoard);
    CHECK(action.presentation.motions.size() == 1);
    if (!action.presentation.motions.empty()) CHECK(action.presentation.motions[0].teleport);
    presentation.beginAction(action, before);
    for (const float time : { 0.0f, 0.1f, 0.49f, 0.5f, 0.75f, 1.0f }) {
        presentation.seekAction(action, time);
        const auto& hero = presentation.players()[0];
        CHECK(near(hero.motion.renderPosition.x, time < 0.5f ? 1.0f : 3.0f));
        CHECK(near(hero.motion.renderPosition.y, 2.0f));
        CHECK(!hero.motion.moving);
        CHECK(hero.animationUse == AnimationUse::PlayerIdle);
    }
    const auto cues = presentation.buildActionFeedbackCues(puzzleBoard, action);
    CHECK(cues.size() == 2);
    bool departure = false;
    bool arrival = false;
    for (const auto& cue : cues) {
        CHECK(cue.kind == GameplayFeedback::Teleport);
        CHECK(near(cue.triggerSeconds, 0.5f));
        CHECK(cue.color == config::beamLightColor(BeamColor::Orange));
        CHECK(near(cue.position.y, 2.5f));
        departure |= near(cue.position.x, 1.5f);
        arrival |= near(cue.position.x, 3.5f);
    }
    CHECK(departure && arrival);
    action.reversed = true;
    presentation.beginAction(action, action.after);
    presentation.seekAction(action, 0.25f);
    CHECK(near(presentation.players()[0].motion.renderPosition.x, 3.0f));
    presentation.seekAction(action, 0.75f);
    CHECK(near(presentation.players()[0].motion.renderPosition.x, 1.0f));
    CHECK(!presentation.players()[0].motion.moving);
    CHECK(presentation.buildActionFeedbackCues(puzzleBoard, action).empty());
}

void testTeleportingHeroStillPushesTheDestinationRockPhysically()
{
    TEST("teleportingHeroStillPushesTheDestinationRockPhysically");
    std::vector<std::vector<std::string>> layers {
        { ".....", "....." }, { "     ", "C R  " },
    };
    layers[1][0][0] = tileTypeToChar(TileType::BeamEmitterOrangeSouth);
    const Puzzle puzzleBoard = loadWithBeamPower({ .layers = layers }, "teleport push");
    const GameState before = rules::initialState(puzzleBoard);
    GameplaySession::Action action {
        .before = before,
        .after = rules::step(puzzleBoard, before, MoveDirection::Right),
        .durationSeconds = 1.0f,
        .playerPushing = true,
        .facingDirection = MoveDirection::Right,
    };
    GameplayPresentation presentation;
    presentation.resetEntities(before);
    action.presentation = presentation.buildActionPresentation(action, &puzzleBoard);
    const auto rock = std::ranges::find(before.movables, TileType::Rock, &GameState::Movable::type);
    CHECK(rock != before.movables.end());
    if (rock == before.movables.end()) return;
    const EntityTarget target { EntityKind::Movable, rock->id };
    const auto rockTrack = std::ranges::find(action.presentation.motions, target, &ActionMotionTrack::target);
    CHECK(rockTrack != action.presentation.motions.end());
    if (rockTrack != action.presentation.motions.end()) CHECK(!rockTrack->teleport);
    presentation.beginAction(action, before);
    presentation.seekAction(action, 0.25f);
    CHECK(near(presentation.players()[0].motion.renderPosition.x, 0.0f));
    CHECK(presentation.players()[0].animationUse == AnimationUse::PlayerIdle);
    const auto rockVisual = std::ranges::find(presentation.movables(), target,
        &GameplayPresentation::EntityVisual::target);
    CHECK(rockVisual != presentation.movables().end());
    if (rockVisual != presentation.movables().end()) {
        CHECK(near(rockVisual->renderPosition.x, 2.25f));
        CHECK(rockVisual->moving);
    }
    presentation.seekAction(action, 0.75f);
    CHECK(near(presentation.players()[0].motion.renderPosition.x, 2.0f));
    CHECK(presentation.players()[0].animationUse == AnimationUse::PlayerIdle);
}

void testTeleportCarriesRidersWithoutInterpolatingThem()
{
    TEST("teleportCarriesRidersWithoutInterpolatingThem");
    std::vector<std::vector<std::string>> layers {
        { "......", "......" }, { "      ", " C    " }, { "      ", " R    " },
    };
    layers[1][0][1] = tileTypeToChar(TileType::BeamEmitterOrangeSouth);
    const Puzzle puzzleBoard = loadWithBeamPower({ .layers = layers }, "teleport rider");
    const GameState before = rules::initialState(puzzleBoard);
    GameplaySession::Action action {
        .before = before,
        .after = rules::step(puzzleBoard, before, MoveDirection::Right),
        .durationSeconds = 1.0f,
        .facingDirection = MoveDirection::Right,
    };
    GameplayPresentation presentation;
    presentation.resetEntities(before);
    action.presentation = presentation.buildActionPresentation(action, &puzzleBoard);
    const auto rock = std::ranges::find(before.movables, TileType::Rock, &GameState::Movable::type);
    CHECK(rock != before.movables.end());
    if (rock == before.movables.end()) return;
    const EntityTarget target { EntityKind::Movable, rock->id };
    const auto track = std::ranges::find(action.presentation.motions, target, &ActionMotionTrack::target);
    CHECK(track != action.presentation.motions.end());
    if (track != action.presentation.motions.end()) CHECK(track->teleport);
    presentation.beginAction(action, before);
    for (const float time : { 0.25f, 0.75f }) {
        presentation.seekAction(action, time);
        const auto rider = std::ranges::find(presentation.movables(), target,
            &GameplayPresentation::EntityVisual::target);
        CHECK(rider != presentation.movables().end());
        if (rider != presentation.movables().end()) {
            CHECK(near(rider->renderPosition.x, time < 0.5f ? 1.0f : 3.0f));
            CHECK(near(rider->renderPosition.z, 2.0f));
            CHECK(!rider->moving);
        }
    }
}

void testTeleportLegDoesNotReplaceFollowingOrdinaryWalking()
{
    TEST("teleportLegDoesNotReplaceFollowingOrdinaryWalking");
    std::vector<std::vector<std::string>> layers {
        { "......", "......" }, { "      ", " C    " },
    };
    layers[1][0][1] = tileTypeToChar(TileType::BeamEmitterOrangeSouth);
    const Puzzle puzzleBoard = loadWithBeamPower({ .layers = layers }, "teleport chain");
    const GameState before = rules::initialState(puzzleBoard);
    const GameState first = rules::step(puzzleBoard, before, MoveDirection::Right);
    const GameState second = rules::step(puzzleBoard, first, MoveDirection::Right);
    GameplaySession::Action action {
        .before = before, .after = second, .durationSeconds = 2.0f,
        .facingDirection = MoveDirection::Right,
    };
    GameplayPresentation presentation;
    presentation.resetEntities(before);
    action.presentation = presentation.buildActionPresentation(action,
        std::vector<GameState> { first, second }, &puzzleBoard);
    CHECK(action.presentation.motions.size() == 2);
    if (action.presentation.motions.size() == 2) {
        CHECK(action.presentation.motions[0].teleport);
        CHECK(!action.presentation.motions[1].teleport);
    }
    presentation.beginAction(action, before);
    presentation.seekAction(action, 0.75f);
    CHECK(near(presentation.players()[0].motion.renderPosition.x, 3.0f));
    CHECK(!presentation.players()[0].motion.moving);
    presentation.seekAction(action, 1.5f);
    CHECK(near(presentation.players()[0].motion.renderPosition.x, 3.5f));
    CHECK(presentation.players()[0].motion.moving);
    CHECK(presentation.players()[0].animationUse == AnimationUse::PlayerMove);
}

void testLitCrystalsJumpWithTheOrangeFlash()
{
    TEST("litCrystalsJumpWithTheOrangeFlash");
    // The hero walks; the crystal it pushes is the one in the light, and what
    // is stacked on it goes along.
    std::vector<std::vector<std::string>> layers {
        { "WWW...W", "......." }, { "       ", " C     " }, { "       ", "  R    " },
    };
    layers[1][0][2] = tileTypeToChar(TileType::BeamEmitterOrangeSouth);
    layers[1][1][2] = tileTypeToChar(TileType::Crystal);
    layers[0][0][2] = '.';
    const Puzzle puzzleBoard = loadWithBeamPower({ .layers = layers }, "crystal leap");
    const GameState before = rules::initialState(puzzleBoard);
    GameplaySession::Action action {
        .before = before,
        .after = rules::step(puzzleBoard, before, MoveDirection::Right),
        .durationSeconds = 1.0f,
        .playerPushing = true,
        .facingDirection = MoveDirection::Right,
    };
    GameplayPresentation presentation;
    presentation.resetEntities(before);
    action.presentation = presentation.buildActionPresentation(action, &puzzleBoard);
    CHECK(action.presentation.motions.size() == 3);
    std::size_t jumps = 0;
    for (const auto& motion : action.presentation.motions) {
        const bool stone = motion.target.kind == EntityKind::Movable;
        CHECK(motion.teleport == stone);
        if (!stone) continue;
        ++jumps;
        CHECK(motion.teleportBeam == BeamColor::Orange);
        CHECK(near(motion.from.x, 2.0f) && near(motion.to.x, 4.0f));
    }
    CHECK(jumps == 2);
    const auto cues = presentation.buildActionFeedbackCues(puzzleBoard, action);
    CHECK(std::ranges::count(cues, GameplayFeedback::Teleport, &GameplayFeedbackCue::kind) == 4);
    CHECK(std::ranges::none_of(cues, [](const auto& cue) {
        return cue.kind == GameplayFeedback::PushOff;
    }));
}

void testLightJumpsEveryOrganicUnitItMoves()
{
    TEST("lightJumpsEveryOrganicUnitItMoves");
    // A robot moves the unit beside it, so only that unit is in the light:
    // orange from its column, or pink from the far end of its row.
    for (const TileType tile : { TileType::Player, TileType::Enemy, TileType::Crystal,
             TileType::SkippingCrystal, TileType::TurretNorth, TileType::Rock }) {
        for (const BeamColor color : { BeamColor::Orange, BeamColor::Pink, BeamColor::Blue }) {
            std::vector<std::vector<std::string>> layers {
                { "........", "........", "........" }, { "        ", "        ", "       C" },
            };
            layers[1][1][1] = tileTypeToChar(TileType::RobotEast);
            layers[1][1][2] = tileTypeToChar(tile);
            if (color == BeamColor::Pink) {
                layers[1][1][7] = tileTypeToChar(beamEmitterTile(color, 3));
            } else {
                layers[1][0][2] = tileTypeToChar(beamEmitterTile(color, 2));
            }
            const Puzzle puzzle = loadWithBeamPower({ .layers = layers }, "light jump");
            GameState before = rules::initialState(puzzle);
            for (auto& player : before.players) {
                player.abilityGrants.grant(CharacterAbility::AttackImmunity);
            }
            GameplaySession::Action action {
                .before = before,
                .after = rules::step(puzzle, before),
                .durationSeconds = 1.0f,
            };
            GameplayPresentation presentation;
            presentation.resetEntities(before);
            action.presentation = presentation.buildActionPresentation(action, &puzzle);
            const bool jumps = tile != TileType::Rock && color != BeamColor::Blue;
            const float end = !jumps ? 3.0f : color == BeamColor::Pink ? 6.0f : 4.0f;
            const auto motion = std::ranges::find_if(action.presentation.motions,
                [](const auto& track) { return near(track.from.x, 2.0f) && near(track.from.y, 1.0f); });
            CHECK(motion != action.presentation.motions.end());
            if (motion == action.presentation.motions.end()) continue;
            CHECK(near(motion->to.x, end));
            CHECK(motion->teleport == jumps);
            CHECK(motion->teleportBeam == (jumps ? std::optional(color) : std::nullopt));
            const auto cues = presentation.buildActionFeedbackCues(puzzle, action);
            CHECK(std::ranges::count(cues, GameplayFeedback::Teleport, &GameplayFeedbackCue::kind) ==
                (jumps ? 2 : 0));
        }
    }
}

// A shaft in vertical light, with a mirror on its top shelf that sends the light
// of `color` down the middle column.
std::vector<std::vector<std::string>> litShaft(BeamColor color)
{
    std::vector<std::vector<std::string>> layers(9, { "     ", "     " });
    layers[0] = { ".....", "....." };
    layers[7][1] = "...  ";
    layers[8][1][0] = tileTypeToChar(beamEmitterTile(color, 1));
    layers[8][1][2] = tileTypeToChar(TileType::PlainMirrorDownWest);
    return layers;
}

void testOrangeFallsAndLiftsAreShownAsJumps()
{
    TEST("orangeFallsAndLiftsAreShownAsJumps");
    const auto motionsOf = [](const Puzzle& puzzle, const plans::PlannedAction& planned) {
        GameplayPresentation presentation;
        presentation.resetEntities(planned.action.before);
        auto timeline = presentation.buildActionPresentation(planned.action, planned.legs, &puzzle,
            &planned.portalTransits, 1.0f, {}, {}, {}, planned.lightMoves);
        std::erase_if(timeline.motions, [](const auto& motion) {
            return motion.target.kind != EntityKind::Player;
        });
        return std::move(timeline.motions);
    };
    // What the hero does at a step to the left, and then until it stands.
    const auto shown = [&](const Puzzle& puzzle) {
        const GameState before = rules::initialState(puzzle);
        auto planned = plans::planPlayerStep(
            puzzle, before, MoveDirection::Left, {}, 1.0f, rules::playerControllerId(before, 0));
        CHECK(planned.has_value());
        std::vector<ActionMotionTrack> motions;
        for (; planned; planned = plans::planFalls(puzzle, planned->action.after, {}, 1.0f)) {
            auto next = motionsOf(puzzle, *planned);
            motions.insert(motions.end(), next.begin(), next.end());
        }
        return motions;
    };
    const auto checkMotion = [](const ActionMotionTrack& motion, Vec3 from, Vec3 to, bool jumps) {
        CHECK(near(motion.from.x, from.x) && near(motion.from.z, from.z));
        CHECK(near(motion.to.x, to.x) && near(motion.to.z, to.z));
        CHECK(motion.teleport == jumps);
        CHECK(motion.teleportBeam == (jumps ? std::optional(BeamColor::Orange) : std::nullopt));
    };
    // Off a ledge at five, down to three, and over a floor to one.
    auto layers = litShaft(BeamColor::Orange);
    layers[2][1][2] = '.';
    layers[4][1][3] = '.';
    layers[5][1][3] = 'C';
    const auto fall = shown(loadWithBeamPower({ .layers = layers }, "orange fall"));
    CHECK(fall.size() == 3);
    if (fall.size() == 3) {
        checkMotion(fall[0], { 3, 1, 5 }, { 2, 1, 5 }, false);
        checkMotion(fall[1], { 2, 1, 5 }, { 2, 1, 3 }, true);
        checkMotion(fall[2], { 2, 1, 3 }, { 2, 1, 1 }, true);
        CHECK(near(fall[2].startSeconds + fall[2].durationSeconds, 1.0f));
    }
    // Onto a lift, and from it over the ceiling and down on top of that.
    layers = litShaft(BeamColor::Orange);
    layers[1][1][2] = '=';
    layers[1][1][3] = 'C';
    layers[3][1][2] = ' ';
    layers[4][1][2] = '.';
    const Puzzle liftBoard = loadWithBeamPower({ .layers = layers,
        .elevators = { { .cell = { 2, 1, 1 }, .levels = { 1, 3 } } } }, "orange lift");
    const GameState aboard = rules::step(liftBoard, rules::initialState(liftBoard), MoveDirection::Left);
    const auto launch = rules::previewActivation(liftBoard, aboard);
    CHECK(launch.has_value());
    if (launch) {
        plans::PlannedAction planned { .action = plans::fromMirrorPreview(aboard, *launch) };
        for (const auto& move : launch->lightMoves) planned.lightMoves.push_back({ move, 0 });
        const auto lift = motionsOf(liftBoard, planned);
        CHECK(lift.size() == 1);
        if (lift.size() == 1) checkMotion(lift[0], { 2, 1, 1 }, { 2, 1, 5 }, true);
    }
    // Level light: one tile, then two where the light crosses, then one.
    layers = litShaft(BeamColor::Blue);
    layers[4][1][0] = tileTypeToChar(beamEmitterTile(BeamColor::Orange, 1));
    layers[3][1][0] = '.';
    layers[4][1][3] = '.';
    layers[5][1][3] = 'C';
    layers[3][1][2] = '.';
    const auto level = shown(loadWithBeamPower({ .layers = layers }, "level orange fall"));
    CHECK(level.size() == 4);
    if (level.size() == 4) {
        checkMotion(level[0], { 3, 1, 5 }, { 2, 1, 5 }, false);
        checkMotion(level[1], { 2, 1, 5 }, { 2, 1, 4 }, false);
        checkMotion(level[2], { 2, 1, 4 }, { 2, 1, 2 }, true);
        checkMotion(level[3], { 2, 1, 2 }, { 2, 1, 1 }, false);
    }
    // Up two on a piston, over the ceiling.
    layers = litShaft(BeamColor::Orange);
    layers[1][1][2] = tileTypeToChar(TileType::PistonUp);
    layers[1][1][3] = '.';
    layers[2][1][3] = 'C';
    layers[1][0][2] = '.';
    layers[3][1][2] = '.';
    const auto pistonBoard = [&](TileType plate) {
        layers[2][1][2] = plate == TileType::Air ? ' ' : tileTypeToChar(plate);
        return loadWithBeamPower({ .layers = layers,
            .pistons = { { .cell = { 2, 1, 1 }, .pressurePlates = { { 2, 1, 2 } } } } }, "orange piston");
    };
    // Its plate is on top of it, so the hero sets it off, and leaves the plate.
    const auto launched = shown(pistonBoard(TileType::PressurePlate));
    CHECK(!launched.empty());
    if (!launched.empty()) {
        CHECK(launched.back().teleportBeam == BeamColor::Orange);
        CHECK(near(launched.back().to.z, 4.0f));
    }
    // Pink ends on another layer than it started on, and is shown to.
    layers = litShaft(BeamColor::Pink);
    layers[8][1][1] = 'C';
    layers[7][1][2] = '.';
    layers[1][1][2] = tileTypeToChar(TileType::Rock);
    const Puzzle puzzle = loadWithBeamPower({ .layers = layers }, "pink down");
    const GameState before = rules::initialState(puzzle);
    const auto planned = plans::planPlayerStep(
        puzzle, before, MoveDirection::Right, {}, 1.0f, rules::playerControllerId(before, 0));
    CHECK(planned.has_value());
    GameplayPresentation presentation;
    presentation.resetEntities(before);
    const auto pink = presentation.buildActionPresentation(planned->action, planned->legs, &puzzle);
    CHECK(pink.motions.size() == 1);
    if (pink.motions.size() == 1) {
        CHECK(pink.motions[0].teleport && pink.motions[0].teleportBeam == BeamColor::Pink);
        CHECK(near(pink.motions[0].from.z, 8.0f) && near(pink.motions[0].to.z, 2.0f));
    }
}

void testOrangeTeleportReachesTheLedgeBeforeFallingVertically()
{
    TEST("orangeTeleportReachesTheLedgeBeforeFallingVertically");
    std::vector<std::vector<std::string>> layers {
        { "......", "......" },
        { " .    ", " .    " },
        { "      ", " C    " },
    };
    layers[2][0][1] = tileTypeToChar(TileType::BeamEmitterOrangeSouth);
    const Puzzle puzzleBoard = loadWithBeamPower({ .layers = layers }, "teleport drop");
    const GameState before = rules::initialState(puzzleBoard);
    GameplaySession::Action action {
        .before = before,
        .after = rules::step(puzzleBoard, before, MoveDirection::Right),
        .durationSeconds = 1.0f,
        .facingDirection = MoveDirection::Right,
    };
    CHECK((action.after.players[0].cell == GridPosition3 { 3, 1, 1 }));
    GameplayPresentation presentation;
    presentation.resetEntities(before);
    action.presentation = presentation.buildActionPresentation(action, &puzzleBoard);
    CHECK(action.presentation.motions.size() == 2);
    if (action.presentation.motions.size() != 2) return;
    const auto& jump = action.presentation.motions[0];
    const auto& fall = action.presentation.motions[1];
    CHECK(jump.teleport);
    CHECK(near(jump.from.z, 2.0f) && near(jump.to.z, 2.0f));
    CHECK(!fall.teleport);
    CHECK(near(fall.from.x, 3.0f) && near(fall.to.x, 3.0f));
    CHECK(near(fall.from.z, 2.0f) && near(fall.to.z, 1.0f));
    presentation.beginAction(action, before);
    presentation.seekAction(action, 0.1f);
    CHECK(near(presentation.players()[0].motion.renderPosition.x, 1.0f));
    presentation.seekAction(action, 0.3f);
    CHECK(near(presentation.players()[0].motion.renderPosition.x, 3.0f));
    CHECK(near(presentation.players()[0].motion.renderPosition.z, 2.0f));
    presentation.seekAction(action, 0.75f);
    CHECK(near(presentation.players()[0].motion.renderPosition.x, 3.0f));
    CHECK(near(presentation.players()[0].motion.renderPosition.z, 1.5f));
    CHECK(presentation.players()[0].animationUse == AnimationUse::PlayerIdle);
}

void testPinkEndpointsTeleportEvenWhenTheyAreOneTileAway()
{
    TEST("pinkEndpointsTeleportEvenWhenTheyAreOneTileAway");
    for (const int destination : { 3, 5 }) {
        std::vector<std::vector<std::string>> layers {
            { "........", "........" }, { "        ", "  C     " },
        };
        layers[1][1][0] = tileTypeToChar(TileType::BeamEmitterPinkEast);
        layers[1][1][destination + 1] = tileTypeToChar(TileType::Rock);
        if (destination == 5) layers[1][1][3] = tileTypeToChar(TileType::Wall);
        const Puzzle puzzleBoard = loadWithBeamPower({ .layers = layers }, "pink endpoint pose");
        const GameState before = rules::initialState(puzzleBoard);
        GameplaySession::Action action {
            .before = before,
            .after = rules::step(puzzleBoard, before, MoveDirection::Right),
            .durationSeconds = 1.0f,
            .facingDirection = MoveDirection::Right,
        };
        CHECK((action.after.players[0].cell == GridPosition3 { destination, 1, 1 }));
        GameplayPresentation presentation;
        presentation.resetEntities(before);
        action.presentation = presentation.buildActionPresentation(action, &puzzleBoard);
        CHECK(action.presentation.motions.size() == 1);
        if (action.presentation.motions.size() != 1) continue;
        const auto& jump = action.presentation.motions.front();
        CHECK(jump.teleport);
        CHECK(jump.teleportBeam == BeamColor::Pink);
        presentation.beginAction(action, before);
        for (const float time : { 0.0f, 0.1f, 0.49f, 0.5f, 0.75f, 1.0f }) {
            presentation.seekAction(action, time);
            const auto& hero = presentation.players()[0];
            CHECK(near(hero.motion.renderPosition.x,
                time < 0.5f ? 2.0f : static_cast<float>(destination)));
            CHECK(near(hero.motion.renderPosition.y, 1.0f));
            CHECK(!hero.motion.moving);
            CHECK(hero.animationUse == AnimationUse::PlayerIdle);
        }
        const auto cues = presentation.buildActionFeedbackCues(puzzleBoard, action);
        CHECK(cues.size() == 2);
        bool departure = false;
        bool arrival = false;
        for (const auto& cue : cues) {
            CHECK(cue.kind == GameplayFeedback::Teleport);
            CHECK(near(cue.triggerSeconds, 0.5f));
            CHECK(cue.color == config::beamLightColor(BeamColor::Pink));
            CHECK(cue.color != config::beamLightColor(BeamColor::Orange));
            departure |= near(cue.position.x, 2.5f);
            arrival |= near(cue.position.x, static_cast<float>(destination) + 0.5f);
        }
        CHECK(departure && arrival);
        action.reversed = true;
        presentation.beginAction(action, action.after);
        presentation.seekAction(action, 0.25f);
        CHECK(near(presentation.players()[0].motion.renderPosition.x,
            static_cast<float>(destination)));
        presentation.seekAction(action, 0.75f);
        CHECK(near(presentation.players()[0].motion.renderPosition.x, 2.0f));
        CHECK(!presentation.players()[0].motion.moving);
        CHECK(presentation.buildActionFeedbackCues(puzzleBoard, action).empty());
    }
}

void testPinkTeleportColorFollowsCarriedRiders()
{
    TEST("pinkTeleportColorFollowsCarriedRiders");
    std::vector<std::vector<std::string>> layers {
        { "........", "........" }, { "        ", "  C   R " }, { "        ", "  R     " },
    };
    layers[1][1][0] = tileTypeToChar(TileType::BeamEmitterPinkEast);
    const Puzzle puzzleBoard = loadWithBeamPower({ .layers = layers }, "pink rider pose");
    const GameState before = rules::initialState(puzzleBoard);
    GameplaySession::Action action {
        .before = before,
        .after = rules::step(puzzleBoard, before, MoveDirection::Right),
        .durationSeconds = 1.0f,
        .facingDirection = MoveDirection::Right,
    };
    const auto rock = std::ranges::find_if(before.movables, [](const auto& unit) {
        return unit.type == TileType::Rock && unit.cell.z == 2;
    });
    CHECK(rock != before.movables.end());
    if (rock == before.movables.end()) return;
    const EntityTarget riderTarget { EntityKind::Movable, rock->id };
    GameplayPresentation presentation;
    presentation.resetEntities(before);
    action.presentation = presentation.buildActionPresentation(action, &puzzleBoard);
    const auto riderTrack = std::ranges::find(action.presentation.motions,
        riderTarget, &ActionMotionTrack::target);
    CHECK(riderTrack != action.presentation.motions.end());
    if (riderTrack == action.presentation.motions.end()) return;
    CHECK(riderTrack->teleport);
    CHECK(riderTrack->teleportBeam == BeamColor::Pink);
    presentation.beginAction(action, before);
    for (const float time : { 0.25f, 0.75f }) {
        presentation.seekAction(action, time);
        const auto rider = std::ranges::find(presentation.movables(), riderTarget,
            &GameplayPresentation::EntityVisual::target);
        CHECK(rider != presentation.movables().end());
        if (rider == presentation.movables().end()) continue;
        CHECK(near(rider->renderPosition.x, time < 0.5f ? 2.0f : 5.0f));
        CHECK(near(rider->renderPosition.z, 2.0f));
        CHECK(!rider->moving);
    }
    const auto cues = presentation.buildActionFeedbackCues(puzzleBoard, action);
    CHECK(cues.size() == 4);
    for (const auto& cue : cues) {
        CHECK(cue.kind == GameplayFeedback::Teleport);
        CHECK(cue.color == config::beamLightColor(BeamColor::Pink));
    }
}

void testPinkOpenEndTeleportsBeforeItsVoidFall()
{
    TEST("pinkOpenEndTeleportsBeforeItsVoidFall");
    std::vector<std::vector<std::string>> layers {
        { ".......", "......." }, { "       ", "  C    " },
    };
    layers[1][1][0] = tileTypeToChar(TileType::BeamEmitterPinkEast);
    const Puzzle puzzleBoard = loadWithBeamPower({ .layers = layers }, "pink open end pose");
    // Nobody walks into such light, but a hero can slide into it.
    GameState before = rules::initialState(puzzleBoard);
    before.players[0].sliding = MoveDirection::Right;
    GameplaySession::Action action {
        .before = before,
        .after = rules::step(puzzleBoard, before),
        .durationSeconds = 1.0f,
        .facingDirection = MoveDirection::Right,
    };
    CHECK(action.after.players[0].dead);
    CHECK(!action.after.players[0].drowned);
    GameplayPresentation presentation;
    presentation.resetEntities(before);
    action.presentation = presentation.buildActionPresentation(action, &puzzleBoard);
    CHECK(action.presentation.motions.size() == 2);
    if (action.presentation.motions.size() != 2) return;
    const auto& jump = action.presentation.motions[0];
    const auto& fall = action.presentation.motions[1];
    CHECK(jump.teleport);
    CHECK(jump.teleportBeam == BeamColor::Pink);
    CHECK(near(jump.to.x, 7.0f));
    CHECK(near(jump.from.z, jump.to.z));
    CHECK(!fall.teleport);
    CHECK(near(fall.from.x, 7.0f) && near(fall.to.x, 7.0f));
    CHECK(fall.to.z < fall.from.z);
    presentation.beginAction(action, before);
    const float jumpTime = jump.startSeconds + jump.durationSeconds * 0.5f;
    presentation.seekAction(action, jumpTime * 0.5f);
    CHECK(near(presentation.players()[0].motion.renderPosition.x, 2.0f));
    presentation.seekAction(action, (jumpTime + fall.startSeconds) * 0.5f);
    CHECK(near(presentation.players()[0].motion.renderPosition.x, 7.0f));
    CHECK(near(presentation.players()[0].motion.renderPosition.z, jump.to.z));
    presentation.seekAction(action, fall.startSeconds + fall.durationSeconds * 0.5f);
    CHECK(near(presentation.players()[0].motion.renderPosition.x, 7.0f));
    CHECK(presentation.players()[0].motion.renderPosition.z < jump.to.z);
    const auto cues = presentation.buildActionFeedbackCues(puzzleBoard, action);
    CHECK(std::ranges::count(cues, GameplayFeedback::Teleport, &GameplayFeedbackCue::kind) == 2);
    for (const auto& cue : cues) {
        if (cue.kind == GameplayFeedback::Teleport) {
            CHECK(near(cue.triggerSeconds, jumpTime));
            CHECK(cue.color == config::beamLightColor(BeamColor::Pink));
        }
    }
}

void testReflectedPinkBeamTeleportsDirectlyToItsTrueEndpoint()
{
    TEST("reflectedPinkBeamTeleportsDirectlyToItsTrueEndpoint");
    for (const int scenario : { 0, 1, 2 }) {
        const bool open = scenario == 1;
        const bool backward = scenario == 2;
        std::vector<std::vector<std::string>> layers(
            2, std::vector<std::string>(7, std::string(9, ' ')));
        layers[0] = std::vector<std::string>(7, std::string(9, '.'));
        layers[1][1][2] = tileTypeToChar(TileType::Player);
        layers[1][1][0] = tileTypeToChar(TileType::BeamEmitterPinkEast);
        layers[1][1][6] = tileTypeToChar(TileType::PlainMirrorSouthWest);
        layers[1][5][6] = tileTypeToChar(TileType::PlainMirrorNorthWest);
        layers[1][5][3] = tileTypeToChar(TileType::PlainMirrorNorthEast);
        if (!open) layers[1][2][3] = tileTypeToChar(TileType::Rock);
        const Puzzle puzzleBoard = loadWithBeamPower({ .layers = layers }, "reflected pink pose");
        GameState before = rules::initialState(puzzleBoard);
        if (backward) before.players[0].cell = { 6, 3, 1 };
        const auto origin = before.players[0].cell;
        const MoveDirection direction = backward ? MoveDirection::Up : MoveDirection::Right;
        if (open) before.players[0].sliding = direction;
        const GridPosition3 destination = backward ? GridPosition3 { 1, 1, 1 }
            : open ? GridPosition3 { 3, -1, 0 } : GridPosition3 { 3, 3, 1 };
        GameplaySession::Action action {
            .before = before,
            .after = rules::step(
                puzzleBoard, before, open ? std::nullopt : std::optional(direction)),
            .durationSeconds = 1.0f,
            .facingDirection = direction,
        };
        CHECK(action.after.players[0].cell == destination);
        CHECK(action.after.players[0].dead == open);
        GameplayPresentation presentation;
        presentation.resetEntities(before);
        action.presentation = presentation.buildActionPresentation(action, &puzzleBoard);
        CHECK(action.presentation.motions.size() == (open ? 2U : 1U));
        if (action.presentation.motions.empty()) continue;
        const auto& jump = action.presentation.motions.front();
        CHECK(jump.teleport);
        CHECK(jump.teleportBeam == BeamColor::Pink);
        CHECK(near(jump.to.x, static_cast<float>(destination.x)));
        CHECK(near(jump.to.y, static_cast<float>(destination.y)));
        CHECK(near(jump.to.z, static_cast<float>(origin.z)));
        const float jumpTime = jump.startSeconds + jump.durationSeconds * 0.5f;
        presentation.beginAction(action, before);
        presentation.seekAction(action, jumpTime * 0.5f);
        CHECK(near(presentation.players()[0].motion.renderPosition.x, static_cast<float>(origin.x)));
        CHECK(near(presentation.players()[0].motion.renderPosition.y, static_cast<float>(origin.y)));
        presentation.seekAction(action,
            (jumpTime + jump.startSeconds + jump.durationSeconds) * 0.5f);
        CHECK(near(presentation.players()[0].motion.renderPosition.x, static_cast<float>(destination.x)));
        CHECK(near(presentation.players()[0].motion.renderPosition.y, static_cast<float>(destination.y)));
        CHECK(!presentation.players()[0].motion.moving);
        CHECK(presentation.players()[0].animationUse == AnimationUse::PlayerIdle);
        const auto cues = presentation.buildActionFeedbackCues(puzzleBoard, action);
        CHECK(std::ranges::count(cues, GameplayFeedback::Teleport, &GameplayFeedbackCue::kind) == 2);
        bool arrival = false;
        for (const auto& cue : cues) {
            if (cue.kind != GameplayFeedback::Teleport) continue;
            CHECK(cue.color == config::beamLightColor(BeamColor::Pink));
            CHECK(near(cue.triggerSeconds, jumpTime));
            arrival |= near(cue.position.x, static_cast<float>(destination.x) + 0.5f) &&
                near(cue.position.y, static_cast<float>(destination.y) + 0.5f);
        }
        CHECK(arrival);
        action.reversed = true;
        presentation.beginAction(action, action.after);
        presentation.seekAction(action, 0.1f);
        CHECK(near(presentation.players()[0].motion.renderPosition.x, static_cast<float>(destination.x)));
        CHECK(near(presentation.players()[0].motion.renderPosition.y, static_cast<float>(destination.y)));
        presentation.seekAction(action, 0.9f);
        CHECK(near(presentation.players()[0].motion.renderPosition.x, static_cast<float>(origin.x)));
        CHECK(near(presentation.players()[0].motion.renderPosition.y, static_cast<float>(origin.y)));
        CHECK(presentation.buildActionFeedbackCues(puzzleBoard, action).empty());
    }
}

void testReflectedPinkBlockedFeedbackMarksTheFinalEndpoint()
{
    TEST("reflectedPinkBlockedFeedbackMarksTheFinalEndpoint");
    std::vector<std::vector<std::string>> layers(
        2, std::vector<std::string>(7, std::string(9, ' ')));
    layers[0] = std::vector<std::string>(7, std::string(9, '.'));
    layers[1][1][2] = tileTypeToChar(TileType::Player);
    layers[1][3][3] = tileTypeToChar(TileType::Player);
    layers[1][1][0] = tileTypeToChar(TileType::BeamEmitterPinkEast);
    layers[1][1][6] = tileTypeToChar(TileType::PlainMirrorSouthWest);
    layers[1][5][6] = tileTypeToChar(TileType::PlainMirrorNorthWest);
    layers[1][5][3] = tileTypeToChar(TileType::PlainMirrorNorthEast);
    layers[1][2][3] = tileTypeToChar(TileType::Rock);
    const Puzzle puzzleBoard = loadWithBeamPower({ .layers = layers }, "reflected pink rejection");
    const auto state = rules::initialState(puzzleBoard);
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    presentation.noteBlockedStep(state, rules::playerControllerId(state, 0), MoveDirection::Right, true);
    const auto cues = presentation.startDueStepBumps(puzzleBoard, state);
    CHECK(cues.size() == 1);
    if (cues.size() == 1) {
        CHECK(cues.front().kind == GameplayFeedback::TeleportBlocked);
        CHECK((cues.front().position == Vec3 { 3.5f, 3.5f, 1.0f }));
    }
    CHECK(presentation.players()[0].animationUse == AnimationUse::PlayerIdle);
}

void testPinkPortalEndpointTeleportsVerticallyAtTheSameXY()
{
    TEST("pinkPortalEndpointTeleportsVerticallyAtTheSameXY");
    std::vector<std::vector<std::string>> layers {
        { "....", "....", "...." },
        { "    ", " Co ", "    " },
        { "    ", " .. ", "    " },
        { "    ", " qR ", "    " },
    };
    layers[1][1][0] = tileTypeToChar(TileType::BeamEmitterPinkEast);
    const Puzzle puzzleBoard = loadWithBeamPower({
        .layers = layers,
        .portals = {
            { .cell = { 2, 1, 1 }, .color = { 0.2f, 0.4f, 1.0f } },
            { .cell = { 1, 1, 3 }, .color = { 0.2f, 0.4f, 1.0f } },
        },
    }, "vertical pink endpoint pose");
    const GameState before = rules::initialState(puzzleBoard);
    GameplaySession::Action action {
        .before = before,
        .after = rules::step(puzzleBoard, before, MoveDirection::Right),
        .durationSeconds = 1.0f,
        .facingDirection = MoveDirection::Right,
    };
    CHECK((before.players[0].cell == GridPosition3 { 1, 1, 1 }));
    CHECK((action.after.players[0].cell == GridPosition3 { 1, 1, 3 }));
    CHECK(!action.after.players[0].dead);

    GameplayPresentation presentation;
    presentation.resetEntities(before);
    action.presentation = presentation.buildActionPresentation(action, &puzzleBoard);
    CHECK(action.presentation.motions.size() == 1);
    if (action.presentation.motions.size() != 1) return;
    const auto& jump = action.presentation.motions.front();
    CHECK(jump.teleport);
    CHECK(jump.teleportBeam == BeamColor::Pink);
    CHECK((jump.from == Vec3 { 1.0f, 1.0f, 1.0f }));
    CHECK((jump.to == Vec3 { 1.0f, 1.0f, 3.0f }));
    const float jumpTime = jump.startSeconds + jump.durationSeconds * 0.5f;
    presentation.beginAction(action, before);
    for (const float time : { 0.25f, 0.75f }) {
        presentation.seekAction(action, time);
        CHECK((presentation.players()[0].motion.renderPosition ==
            Vec3 { 1.0f, 1.0f, time < jumpTime ? 1.0f : 3.0f }));
        CHECK(!presentation.players()[0].motion.moving);
        CHECK(presentation.players()[0].animationUse == AnimationUse::PlayerIdle);
    }
    const auto cues = presentation.buildActionFeedbackCues(puzzleBoard, action);
    CHECK(std::ranges::count(cues, GameplayFeedback::Teleport, &GameplayFeedbackCue::kind) == 2);
    bool departure = false;
    bool arrival = false;
    for (const auto& cue : cues) {
        if (cue.kind != GameplayFeedback::Teleport) continue;
        CHECK(cue.color == config::beamLightColor(BeamColor::Pink));
        CHECK(near(cue.triggerSeconds, jumpTime));
        departure |= cue.position == Vec3 { 1.5f, 1.5f, 1.0f };
        arrival |= cue.position == Vec3 { 1.5f, 1.5f, 3.0f };
    }
    CHECK(departure);
    CHECK(arrival);
}

void testPortalPresentation()
{
    TEST("portalPresentationJumpsBetweenTheMouthsAndReverses");
    const Puzzle puzzleBoard = Puzzle::loadFromDefinition(
        {
            .layers = { { "......", "......" }, { " Co   ", "   p  " } },
            .portals = { { .cell = { 2, 0, 1 }, .color = { 0.2f, 0.4f, 1 } },
                         { .cell = { 3, 1, 1 }, .color = { 0.2f, 0.4f, 1 } } },
        },
        "portal presentation");
    auto before = rules::initialState(puzzleBoard);
    before.players[0].cell = { 2, 0, 1 };
    GameplaySession::Action action {
        .before = before,
        .after = rules::step(puzzleBoard, before, MoveDirection::Right),
        .durationSeconds = 1.0f,
        .facingDirection = MoveDirection::Right,
    };
    GameplayPresentation presentation;
    presentation.resetEntities(before);
    action.presentation = presentation.buildActionPresentation(action, &puzzleBoard);
    CHECK(action.presentation.motions.size() == 2);
    presentation.beginAction(action, before);
    presentation.seekAction(action, 0.25f);
    CHECK(presentation.players()[0].facingQuarterTurns == 3);
    CHECK(near(presentation.players()[0].motion.renderPosition.y, 0));
    CHECK(presentation.players()[0].motion.renderPosition.x > 2.0f);
    presentation.seekAction(action, 0.75f);
    CHECK(near(presentation.players()[0].motion.renderPosition.x, 3));
    CHECK(near(presentation.players()[0].motion.renderPosition.y, 1.25f));
    CHECK(presentation.players()[0].facingQuarterTurns == 2);
    action.reversed = true;
    presentation.beginAction(action, action.after);
    presentation.seekAction(action, 0.75f);
    CHECK(near(presentation.players()[0].motion.renderPosition.y, 0));

    const auto frame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(),
        .puzzle = puzzleBoard,
        .state = before,
        .projectedState = before,
        .presentation = presentation,
        .settings = {},
    });
    constexpr std::array portalCells { GridPosition3 { 2, 0, 1 },
        GridPosition3 { 3, 1, 1 } };
    constexpr std::size_t sparksPerPortal = 64;
    CHECK(frame.particles.size() == portalCells.size() * sparksPerPortal);
    for (std::size_t portal = 0; portal < portalCells.size(); ++portal) {
        const GridPosition3 cell = portalCells[portal];
        // The entrance stays pickable without a solid rectangular frame.
        CHECK(std::ranges::count_if(frame.tiles, [cell](const auto& tile) {
            return tile.cell == cell && !tile.isPrimaryPlayer;
        }) == 1);
        CHECK(std::ranges::any_of(frame.tiles, [cell](const auto& tile) {
            return tile.cell == cell && tile.pickOnly && tile.pickable &&
                tile.height > 1.0f && !tile.interactionOutline;
        }));
        const auto edge = portalEdgeOffset(*puzzleBoard.plateAt(cell));
        const Vec3 normal { static_cast<float>(edge.x), static_cast<float>(edge.y), 0.0f };
        const Vec3 tangent { -normal.y, normal.x, 0.0f };
        const Vec3 edgeCentre { cell.x + 0.5f + normal.x * 0.5f,
            cell.y + 0.5f + normal.y * 0.5f, static_cast<float>(cell.z) };
        for (std::size_t index = portal * sparksPerPortal;
             index < (portal + 1) * sparksPerPortal && index < frame.particles.size();
             ++index) {
            const Vec3 offset = frame.particles[index].position - edgeCentre;
            CHECK(dot(offset, normal) < 0.0f && dot(offset, normal) > -1.2f);
            CHECK(std::abs(dot(offset, tangent)) < 0.5f);
            CHECK(offset.z > 0.0f && offset.z < 1.6f);
        }
    }
    CHECK(std::ranges::count_if(frame.isoFaces, [](const auto& face) {
        return face.effect == RenderSurfaceEffect::PortalEnergy;
    }) == static_cast<std::ptrdiff_t>(portalCells.size()));
    CHECK(std::ranges::count_if(frame.isoFaces, [](const auto& face) {
        return face.effect == RenderSurfaceEffect::PortalBeam;
    }) == 12 * static_cast<std::ptrdiff_t>(portalCells.size()));
    for (const auto& face : frame.isoFaces) {
        if (face.effect == RenderSurfaceEffect::PortalEnergy ||
            face.effect == RenderSurfaceEffect::PortalBeam) {
            CHECK(face.translucent);
            CHECK(!face.castsShadows);
        }
    }
    presentation.advanceClocks(0.25f, false);
    const auto animatedFrame = RenderFrameBuilder::buildGameplay({
        .manifest = testManifest(),
        .puzzle = puzzleBoard,
        .state = before,
        .projectedState = before,
        .presentation = presentation,
        .settings = {},
    });
    CHECK(animatedFrame.particles[0].position != frame.particles[0].position);
}

void testMinecartGateOpensForPassageAndClosesAfterUndo()
{
    TEST("minecartGateOpensForPassageAndClosesAfterUndo");
    const Puzzle puzzleBoard = Puzzle::loadFromDefinition({
        .layers = { { "........" }, { "C M-g-_ " } },
        .plates = {
            { .cell = { 0, 0, 1 }, .tile = TileType::Button },
            { .cell = { 2, 0, 1 }, .tile = TileType::RailStopEastWest },
            { .cell = { 4, 0, 1 }, .tile = TileType::RailStraightEastWest },
        },
        .minecarts = { { .cell = { 2, 0, 1 },
            .pressurePlates = { { 0, 0, 1 } }, .initialDirection = 1 } },
    }, "minecart gate presentation");
    const GameState before = rules::initialState(puzzleBoard);
    const auto after = rules::activate(puzzleBoard, before);
    CHECK(after.has_value());
    if (!after) {
        return;
    }
    GameplayPresentation presentation;
    presentation.resetEntities(before);
    GameplaySession::Action action {
        .before = before, .after = *after, .durationSeconds = 1.0f,
    };
    action.presentation = presentation.buildActionPresentation(action, &puzzleBoard);
    const auto frame = [&] {
        return RenderFrameBuilder::buildGameplay({
            .manifest = testManifest(), .puzzle = puzzleBoard, .state = before,
            .moving = true, .projectedState = *after,
            .presentation = presentation, .settings = {},
        });
    };
    const auto armTop = [](const RenderFrameData& data) {
        float top = 0.0f;
        for (const auto& face : data.isoFaces) {
            for (Vec3 vertex : face.vertices) {
                top = std::max(top, vertex.z);
            }
        }
        return top;
    };
    const auto closed = frame();
    CHECK(closed.isoFaces.size() == 36);
    CHECK(armTop(closed) < 1.8f);
    CHECK(std::ranges::any_of(closed.tiles, [&](const auto& tile) {
        return tile.cell == GridPosition3 { 4, 0, 1 } &&
            tile.model == testManifest().modelForTile(TileType::RailStraightEastWest) &&
            tile.modelRotationQuarterTurns == 1;
    }));
    presentation.beginAction(action, before);
    const float atGateTime = 1.0f + 2.0f * config::elevatorSecondsPerLayerPerStep;
    presentation.seekAction(action, atGateTime);
    CHECK(near(presentation.minecarts()[0].renderPosition.x, 4.0f));
    CHECK(armTop(frame()) > 2.4f);
    presentation.seekAction(action, action.presentation.durationSeconds);
    CHECK(near(armTop(frame()), armTop(closed)));
    action.reversed = true;
    presentation.beginAction(action, *after);
    presentation.seekAction(action, action.presentation.durationSeconds - atGateTime);
    CHECK(armTop(frame()) > 2.4f);
    presentation.seekAction(action, action.presentation.durationSeconds);
    CHECK(near(armTop(frame()), armTop(closed)));

    const GridPosition3 gate { 4, 0, 1 };
    CHECK(minecartGateOpenness(gate, { 3, 0, 1 }, {}, {}, false) == 0.0f);
    CHECK(minecartGateOpenness(gate, { 4, 0, 1 }, {}, {}, false) == 1.0f);
    const float halfOpen = minecartGateOpenness(gate,
        { 3.3f, 0, 1 }, { 3, 0, 1 }, { 4, 0, 1 }, true);
    CHECK(halfOpen > 0.0f && halfOpen < 1.0f);
    CHECK(minecartGateOpenness(gate,
        { 4, 1, 1 }, { 3, 1, 1 }, { 4, 1, 1 }, true) == 0.0f);

    PuzzleEditor editor;
    editor.newDocument(8, 2, false);
    CHECK(editor.setCell(gate, TileType::RailStraightEastWest));
    CHECK(editor.setCell(gate, TileType::MinecartGate));
    const auto editorFrame = RenderFrameBuilder::buildEditor({
        .manifest = testManifest(), .editor = editor, .settings = {},
    });
    CHECK(editorFrame.isoFaces.size() == closed.isoFaces.size());
    for (std::size_t index = 0; index < closed.isoFaces.size(); ++index) {
        CHECK(editorFrame.isoFaces[index].vertices == closed.isoFaces[index].vertices);
    }
    CHECK(std::ranges::any_of(editorFrame.tiles, [&](const auto& tile) {
        return tile.cell == gate && tile.pickOnly;
    }));
    CHECK(editor.setCell(gate, TileType::RailStraightNorthSouth));
    const auto turned = RenderFrameBuilder::buildEditor({
        .manifest = testManifest(), .editor = editor, .settings = {},
    });
    CHECK(turned.isoFaces[0].vertices != editorFrame.isoFaces[0].vertices);
}

void testConfigurableGroundSplats()
{
    TEST("configurableGroundSplats");
    auto manifest = testManifest();
    const RenderTexture rockNormal = manifest.addTexture({
        .name = "GroundRockNormal", .path = "rock_normal.png", .tiling = true,
        .filter = TextureFilter::Linear, .colorSpace = TextureColorSpace::Linear });
    const RenderTexture customOrm = manifest.addTexture({
        .name = "TexOrm", .path = "custom_orm.png", .tiling = true,
        .filter = TextureFilter::Linear, .colorSpace = TextureColorSpace::Linear });
    const RenderTexture sideNormal = manifest.addTexture({
        .name = "GroundRockSideNormal", .path = "side_normal.png", .tiling = true,
        .filter = TextureFilter::Linear, .colorSpace = TextureColorSpace::Linear });
    const RenderTexture sideOrm = manifest.addTexture({
        .name = "GroundRockSideOrm", .path = "side_orm.png", .tiling = true,
        .filter = TextureFilter::Linear, .colorSpace = TextureColorSpace::Linear });
    Puzzle::Definition definition {
        .layers = { { ".." }, { "C " } },
        .groundSplats = {
            { "Meadow", "GroundGrass", "GroundRock", "GroundSplatMap", { 0, 1, 0 } },
            { "Other", "GroundRock", "Tex", "GroundSplatMapOverworld7", { 1, 0, 0 } },
        },
        .groundPaint = { { { 1, 0, 0 }, "Other" } },
    };
    const Puzzle puzzleBoard = Puzzle::loadFromDefinition(definition, "custom splats");
    const auto state = rules::initialState(puzzleBoard);
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    const auto frame = RenderFrameBuilder::buildGameplay({
        .manifest = manifest, .puzzle = puzzleBoard, .state = state, .projectedState = state,
        .presentation = presentation, .settings = {},
    });
    const auto ground = std::ranges::find(frame.tiles, GridPosition3 { 1, 0, 0 }, &RenderFrameData::Tile::cell);
    CHECK(frame.groundRockSideTexture == manifest.findTextureIdByName(groundRockSideTextureName));
    CHECK(ground != frame.tiles.end());
    CHECK(ground->groundSplat.has_value());
    CHECK(ground->groundSplat->base == manifest.findTextureIdByName("GroundRock"));
    CHECK(ground->groundSplat->detail == manifest.findTextureIdByName("Tex"));
    CHECK(ground->groundSplat->splatMap == manifest.findTextureIdByName("GroundSplatMapOverworld7"));
    CHECK(ground->groundSplat->baseNormal == rockNormal);
    CHECK(ground->groundSplat->detailOrm == customOrm);
    CHECK(ground->groundSplat->detailNormal.isNone());
    CHECK(frame.groundSplat.rimWall == frame.groundRockSideTexture);
    CHECK(frame.groundSplat.rimWallNormal == sideNormal);
    CHECK(frame.groundSplat.rimWallOrm == sideOrm);
    CHECK(ground->groundSplat->rimWall == frame.groundRockSideTexture);
    CHECK(ground->groundSplat->rimWallNormal == sideNormal);
    CHECK(ground->groundSplat->rimWallOrm == sideOrm);
    const auto requirements = renderAssetRequirementsForPuzzle(puzzleBoard, manifest);
    CHECK(requirements.contains(manifest.findTextureIdByName("Tex")));
    CHECK(requirements.contains(rockNormal));
    CHECK(requirements.contains(customOrm));
    CHECK(requirements.contains(frame.groundRockSideTexture));
    CHECK(requirements.contains(sideNormal));
    CHECK(requirements.contains(sideOrm));
    CHECK(renderAssetRequirementsForFrame(frame).contains(frame.groundRockSideTexture));
    CHECK(renderAssetRequirementsForFrame(frame).contains(manifest.findTextureIdByName("GroundSplatMapOverworld7")));
    CHECK(renderAssetRequirementsForFrame(frame).contains(rockNormal));
    CHECK(renderAssetRequirementsForFrame(frame).contains(customOrm));
    CHECK(renderAssetRequirementsForFrame(frame).contains(sideNormal));
    CHECK(renderAssetRequirementsForFrame(frame).contains(sideOrm));
    PreparedRenderScene prepared;
    IsoScenePreparer {}.prepare(frame, { 800, 600 }, prepared);
    const auto top = std::ranges::find_if(prepared.isoFaces, [](const PreparedIsoFace& face) {
        return face.cell == GridPosition3 { 1, 0, 0 } && face.material == PreparedSurfaceMaterial::GroundSplat;
    });
    CHECK(top != prepared.isoFaces.end());
    if (top != prepared.isoFaces.end()) CHECK(top->groundSplat == ground->groundSplat);

    // Composed screens retain local cell assignments and their own mask origin.
    const Puzzle composed = Puzzle::loadFromLayers({ { "...." }, { "C   " } }, "composed ground");
    const auto composedState = rules::initialState(composed);
    const std::array regions { RenderFrameBuilder::GameplayInput::GroundSplatRegion {
        .screenId = 7, .origin = { 2, 0 }, .width = 2, .height = 1, .definition = &definition,
    } };
    const auto composedFrame = RenderFrameBuilder::buildGameplay({
        .manifest = manifest, .puzzle = composed, .state = composedState, .projectedState = composedState,
        .presentation = presentation, .settings = {}, .groundSplatRegions = regions,
    });
    const auto composedGround = std::ranges::find(composedFrame.tiles, GridPosition3 { 3, 0, 0 }, &RenderFrameData::Tile::cell);
    CHECK(composedGround != composedFrame.tiles.end());
    CHECK(composedGround->groundSplat == ground->groundSplat);
    CHECK(composedGround->groundSplatOrigin == GridPosition({ 2, 0 }));

    TemporaryEditorProject project;
    PuzzleEditor editor;
    editor.initialize(project.source, project.runtime, {});
    editor.newDocument(2, 1);
    for (const auto& splat : definition.groundSplats) CHECK(editor.addGroundSplat(splat));
    CHECK(editor.paintGroundSplat({ 1, 0, 0 }));
    const auto editorFrame = RenderFrameBuilder::buildEditor({ .manifest = manifest, .editor = editor, .settings = {} });
    const auto editorGround = std::ranges::find(editorFrame.tiles, GridPosition3 { 1, 0, 0 }, &RenderFrameData::Tile::cell);
    CHECK(editorFrame.groundRockSideTexture == frame.groundRockSideTexture);
    CHECK(editorFrame.groundSplat.rimWallNormal == sideNormal);
    CHECK(editorFrame.groundSplat.rimWallOrm == sideOrm);
    CHECK(editorGround != editorFrame.tiles.end());
    CHECK(editorGround->groundSplat == ground->groundSplat);
    editor.showGroundAssignmentColors() = true;
    const auto colorFrame = RenderFrameBuilder::buildEditor({ .manifest = manifest, .editor = editor, .settings = {} });
    const auto colorTile = std::ranges::find(colorFrame.tiles, GridPosition3 { 1, 0, 0 }, &RenderFrameData::Tile::cell);
    CHECK(colorTile->effect == RenderSurfaceEffect::Standard);
    CHECK(colorTile->color.x == 1 && colorTile->color.y == 0);
    CHECK(editor.documentToPuzzle().groundPaint() == editor.groundPaint());

    const std::array neighbors { RenderFrameBuilder::EditorInput::OverworldNeighbor {
        .screen = 7, .origin = { -2, 0 }, .width = 2, .height = 1, .definition = &definition,
    } };
    const auto neighborFrame = RenderFrameBuilder::buildEditor({
        .manifest = manifest, .editor = editor, .settings = {}, .overworldNeighbors = neighbors,
    });
    const auto neighborGround = std::ranges::find(neighborFrame.tiles, GridPosition3 { -1, 0, 0 }, &RenderFrameData::Tile::cell);
    CHECK(neighborGround != neighborFrame.tiles.end());
    CHECK(neighborGround->groundSplat == ground->groundSplat);
    CHECK(neighborGround->groundSplatOrigin == GridPosition({ -2, 0 }));
}

void testLecternFacingInGameplayEditorAndPreviews()
{
    TEST("lecternFacingInGameplayEditorAndPreviews");
    const AssetManifest& manifest = testManifest();
    const RenderModel model = manifest.modelForTile(TileType::Lectern);
    const GridPosition3 source { 1, 0, 1 };
    const GridPosition3 destination { 2, 0, 1 };
    constexpr std::array<uint32_t, 4> expectedTurns { 2, 3, 0, 1 };
    constexpr std::array variants { TileType::LecternNorth, TileType::LecternEast,
        TileType::LecternSouth, TileType::LecternWest };
    const auto checkTile = [&](const auto& tiles, GridPosition3 cell,
                               uint32_t turns, const char* context, bool preview = false) {
        const auto tile = std::ranges::find_if(tiles, [&](const auto& candidate) {
            return candidate.cell == cell && candidate.model == model &&
                candidate.isEditorPreview == preview && !candidate.pickOnly;
        });
        CHECK_MESSAGE(tile != tiles.end(), context);
        if (tile != tiles.end()) CHECK(tile->modelRotationQuarterTurns == turns);
    };
    for (uint8_t direction = 0; direction < 4; ++direction) {
        PuzzleEditor editor;
        editor.newDocument(4, 2, false);
        editor.setSelectedTile(variants[direction]);
        CHECK(editor.paintCell(source));
        const Puzzle puzzleBoard = editor.documentToPuzzle();
        const GameState state = rules::initialState(puzzleBoard);
        GameplayPresentation presentation;
        presentation.resetEntities(state);
        const auto gameplayFrame = RenderFrameBuilder::buildGameplay({
            .manifest = manifest, .puzzle = puzzleBoard, .state = state,
            .projectedState = state, .presentation = presentation, .settings = {},
        });
        checkTile(gameplayFrame.tiles, source, expectedTurns[direction], "gameplay lectern");

        const auto editorFrame = RenderFrameBuilder::buildEditor({
            .manifest = manifest, .editor = editor, .settings = {},
            .showDebugView = true,
        });
        checkTile(editorFrame.tiles, source, expectedTurns[direction], "editor lectern");
        const auto definition = editor.documentDefinition();
        const std::array neighbors { RenderFrameBuilder::EditorInput::OverworldNeighbor {
            .screen = 7, .origin = { 4, 0 }, .width = 4, .height = 2,
            .definition = &definition,
        } };
        const auto neighborFrame = RenderFrameBuilder::buildEditor({
            .manifest = manifest, .editor = editor, .settings = {},
            .overworldNeighbors = neighbors,
        });
        checkTile(neighborFrame.tiles, { 5, 0, 1 }, expectedTurns[direction], "neighbor lectern");

        const auto hoverFrame = RenderFrameBuilder::buildEditor({
            .manifest = manifest, .editor = editor, .settings = {},
            .hoverCell = source, .deleting = true,
        });
        checkTile(hoverFrame.tiles, source, expectedTurns[direction], "hover lectern preview", true);
        CHECK(editor.beginMove(source));
        const auto moveFrame = RenderFrameBuilder::buildEditor({
            .manifest = manifest, .editor = editor, .settings = {},
            .hoverCell = destination, .editorPreviewTile = variants[direction],
        });
        checkTile(moveFrame.tiles, source, expectedTurns[direction], "move source lectern preview", true);
        checkTile(moveFrame.tiles, destination, expectedTurns[direction], "move destination lectern preview", true);
        CHECK(editor.moveObject(destination));
        const auto movedFrame = RenderFrameBuilder::buildEditor({
            .manifest = manifest, .editor = editor, .settings = {},
        });
        checkTile(movedFrame.tiles, destination, expectedTurns[direction], "moved lectern");
    }
}

void testResizePreviewShowsOnlyTheCellsChangedByResize()
{
    TEST("resizePreviewShowsOnlyTheCellsChangedByResize");
    const auto& manifest = testManifest();
    PuzzleEditor editor;
    editor.newDocument(5, 3, false);
    editor.setCameraAngles(CameraAngles { 55.0f, 24.0f });
    editor.setSelectedTile(TileType::Rock);
    editor.rotateSelectedTile(3);
    const GridPosition3 rockCell { 4, 1, 1 };
    CHECK(editor.setCell(rockCell, TileType::PressurePlate));
    CHECK(editor.paintCell(rockCell));
    CHECK(editor.setCell({ 4, 2, 0 }, TileType::Water));
    CHECK(editor.setCell({ 3, 2, 1 }, TileType::Gate));
    CHECK(editor.setCell({ 3, 0, 1 }, TileType::PortalEast));
    const auto original = editor.documentDefinition();
    const auto ordinary = RenderFrameBuilder::buildEditor({
        .manifest = manifest, .editor = editor, .settings = {},
    });
    const auto frame = RenderFrameBuilder::buildEditor({
        .manifest = manifest, .editor = editor, .settings = {},
        .hoverCell = rockCell, .deleting = true,
        .resizePreview = BoardResize { .size = { 3, 7 } },
    });
    CHECK(editor.documentDefinition() == original);
    CHECK(frame.boardWidth == 5 && frame.boardHeight == 3);
    CHECK(frame.cameraExtent.has_value());
    if (frame.cameraExtent) {
        CHECK(frame.cameraExtent->originX == -1 && frame.cameraExtent->originY == -1);
        CHECK(frame.cameraExtent->width == 7 && frame.cameraExtent->height == 9);
        CHECK(frame.cameraExtent->originZ == -1 && frame.cameraExtent->depth == 4);
    }
    CHECK(frame.gridPickBorder == 0);

    const auto ghostAt = [&](GridPosition3 cell, RenderModel model) {
        return std::ranges::find_if(frame.tiles, [&](const auto& tile) {
            return tile.cell == cell && tile.model == model && tile.isResizePreview;
        });
    };
    const auto rock = ghostAt(rockCell, manifest.modelForTile(TileType::Rock));
    CHECK(rock != frame.tiles.end());
    if (rock != frame.tiles.end()) {
        CHECK(rock->modelRotationQuarterTurns == 3);
        CHECK(!rock->pickable && !rock->interactionOutline);
    }
    CHECK(ghostAt(rockCell, manifest.modelForTile(TileType::PressurePlate)) != frame.tiles.end());
    const auto gate = std::ranges::find_if(frame.tiles, [](const auto& tile) {
        return tile.cell == GridPosition3 { 3, 2, 1 } && tile.isResizePreview &&
            tile.effect == RenderSurfaceEffect::GateEnergy;
    });
    CHECK(gate != frame.tiles.end());
    CHECK(frame.particles.empty());

    std::size_t addedGround = 0;
    for (const auto& tile : frame.tiles) {
        CHECK(!tile.isEditorPreview);
        if (!tile.isResizePreview) continue;
        CHECK(tile.color.w > 0.0f && tile.color.w < 1.0f);
        if (tile.color.z > tile.color.x) {
            CHECK(tile.cell.x >= 0 && tile.cell.x < 3);
            CHECK(tile.cell.y >= 3 && tile.cell.y < 7);
            CHECK(tile.cell.z == 0 && tile.groundTop && tile.showGrid);
            ++addedGround;
        } else {
            CHECK(tile.cell.x >= 3 && tile.cell.x < 5);
            CHECK(tile.cell.y >= 0 && tile.cell.y < 3);
        }
    }
    CHECK(addedGround == 12);
    CHECK(std::ranges::any_of(frame.waterSurfaces, [](const auto& surface) {
        return surface.cell == GridPosition3 { 4, 2, 0 } && surface.isResizePreview &&
            surface.color.x > surface.color.z && !surface.pickable;
    }));
    CHECK(std::ranges::any_of(frame.isoFaces, [](const auto& face) {
        return face.isResizePreview && !face.castsShadows;
    }));
    CHECK(std::ranges::none_of(ordinary.tiles, &RenderFrameData::Tile::isResizePreview));

    constexpr Vec2 viewport { 1280.0f, 720.0f };
    PreparedRenderScene scene;
    IsoScenePreparer().prepare(frame, viewport, scene);
    for (const auto point : { Vec3 { 4.5f, 1.5f, 2.6f }, Vec3 { 2.5f, 6.5f, 0.0f } }) {
        const Vec3 clip = IsoScenePreparer::projectIsoPoint(scene.isoLayout, viewport, point);
        CHECK(std::abs(clip.x) < 1.0f && std::abs(clip.y) < 1.0f);
    }

    editor.setWaterLayer(1);
    const auto flooded = RenderFrameBuilder::buildEditor({
        .manifest = manifest, .editor = editor, .settings = {},
        .resizePreview = BoardResize { .size = { 3, 7 } },
    });
    CHECK(std::ranges::count_if(flooded.waterSurfaces, [](const auto& surface) {
        return surface.isResizePreview && surface.cell.y >= 3 && surface.cell.y < 7 &&
            surface.color.z > surface.color.x;
    }) == 12);
}

void testResizePreviewShowsCellsOnEverySide()
{
    TEST("resizePreviewShowsCellsOnEverySide");
    const auto& manifest = testManifest();
    PuzzleEditor editor;
    editor.newDocument(5, 4, false);
    const auto preview = [&](BoardResize board) {
        return RenderFrameBuilder::buildEditor({
            .manifest = manifest, .editor = editor, .settings = {}, .resizePreview = board });
    };
    // One column more on both sides, and a row less at the top.
    const BoardResize board { { -1, 1 }, { 7, 3 } };
    const auto frame = preview(board);
    CHECK(frame.cameraExtent.has_value());
    if (frame.cameraExtent) {
        CHECK(frame.cameraExtent->originX == -2 && frame.cameraExtent->originY == -1);
        CHECK(frame.cameraExtent->width == 9 && frame.cameraExtent->height == 6);
    }
    std::vector<GridPosition> added;
    std::vector<GridPosition> removed;
    for (const auto& tile : frame.tiles) {
        if (!tile.isResizePreview || tile.cell.z != 0) continue;
        (tile.color.z > tile.color.x ? added : removed).push_back({ tile.cell.x, tile.cell.y });
    }
    const auto sorted = [](std::vector<GridPosition> cells) {
        std::ranges::sort(cells, {}, [](GridPosition cell) { return std::pair { cell.y, cell.x }; });
        return cells;
    };
    CHECK((sorted(added) == std::vector<GridPosition>({ { -1, 1 }, { 5, 1 }, { -1, 2 }, { 5, 2 }, { -1, 3 }, { 5, 3 } })));
    CHECK((sorted(removed) == std::vector<GridPosition>({ { 0, 0 }, { 1, 0 }, { 2, 0 }, { 3, 0 }, { 4, 0 } })));

    // The water around the board leaves both boards free, on every side.
    editor.setWaterLayer(1);
    const auto flooded = preview({ { -3, -2 }, { 9, 7 } });
    std::size_t addedWater = 0;
    for (const auto& surface : flooded.waterSurfaces) {
        const bool inside = surface.cell.x >= -3 && surface.cell.x < 6 && surface.cell.y >= -2 && surface.cell.y < 5;
        const bool onBoard = surface.cell.x >= 0 && surface.cell.x < 5 && surface.cell.y >= 0 && surface.cell.y < 4;
        if (inside) CHECK(surface.isResizePreview == !onBoard);
        if (inside && !onBoard) {
            CHECK(surface.color.z > surface.color.x);
            ++addedWater;
        }
        const bool overlaps = surface.position.x < 6.0f && surface.position.x + surface.size.x > -3.0f &&
            surface.position.y < 5.0f && surface.position.y + surface.size.y > -2.0f;
        CHECK(overlaps == inside);
    }
    CHECK(addedWater == 9 * 7 - 5 * 4);
}

void testAuthoredTileRotationsMatchEditorPreviewsAndGameplay()
{
    TEST("authoredTileRotationsMatchEditorPreviewsAndGameplay");
    const auto& manifest = testManifest();
    PuzzleEditor editor;
    editor.newDocument(5, 2, false);
    editor.setSelectedTile(TileType::Player);
    editor.rotateSelectedTile(2);
    CHECK(editor.paintCell({ 0, 0, 1 }));
    editor.setSelectedTile(TileType::Knight);
    editor.rotateSelectedTile();
    CHECK(editor.paintCell({ 0, 1, 1 }));
    editor.setSelectedTile(TileType::Wall);
    editor.rotateSelectedTile();
    CHECK(editor.paintCell({ 1, 0, 1 }));
    editor.setSelectedTile(TileType::Rock);
    editor.rotateSelectedTile(3);
    CHECK(editor.setCell({ 2, 0, 1 }, TileType::PressurePlate));
    CHECK(editor.paintCell({ 2, 0, 1 }));
    editor.setSelectedTile(TileType::WardrobeKnight);
    editor.rotateSelectedTile();
    CHECK(editor.paintCell({ 4, 1, 1 }));
    editor.setSelectedTile(TileType::Rock);
    editor.rotateSelectedTile(3);

    const auto checkRotation = [&](const RenderFrameData& frame, GridPosition3 cell,
                                   RenderModel model, uint32_t turns, bool preview = false) {
        const auto tile = std::ranges::find_if(frame.tiles, [&](const auto& candidate) {
            return candidate.cell == cell && candidate.model == model &&
                candidate.isEditorPreview == preview && !candidate.pickOnly;
        });
        CHECK(tile != frame.tiles.end());
        if (tile != frame.tiles.end()) CHECK(tile->modelRotationQuarterTurns == turns);
    };
    const auto wall = manifest.modelForTile(TileType::Wall);
    const auto rock = manifest.modelForTile(TileType::Rock);
    const auto wardrobe = manifest.modelForTile(TileType::WardrobeKnight);
    const auto knight = manifest.characterModel(CharacterType::Knight);
    const auto editorFrame = RenderFrameBuilder::buildEditor({
        .manifest = manifest, .editor = editor, .settings = {}, .hoverCell = { { 3, 0, 1 } },
    });
    checkRotation(editorFrame, { 1, 0, 1 }, wall, 1);
    checkRotation(editorFrame, { 2, 0, 1 }, rock, 3);
    checkRotation(editorFrame, { 2, 0, 1 }, manifest.modelForTile(TileType::PressurePlate), 0);
    checkRotation(editorFrame, { 3, 0, 1 }, rock, 3, true);
    checkRotation(editorFrame, { 4, 1, 1 }, wardrobe, 1);
    checkRotation(editorFrame, { 4, 1, 1 }, knight, 1);

    const auto definition = editor.documentDefinition();
    const std::array neighbors { RenderFrameBuilder::EditorInput::OverworldNeighbor {
        .screen = 7, .origin = { 5, 0 }, .width = 5, .height = 2, .definition = &definition,
    } };
    const auto neighborFrame = RenderFrameBuilder::buildEditor({
        .manifest = manifest, .editor = editor, .settings = {}, .overworldNeighbors = neighbors,
    });
    checkRotation(neighborFrame, { 6, 0, 1 }, wall, 1);
    checkRotation(neighborFrame, { 7, 0, 1 }, rock, 3);
    checkRotation(neighborFrame, { 7, 0, 1 }, manifest.modelForTile(TileType::PressurePlate), 0);
    checkRotation(neighborFrame, { 9, 1, 1 }, wardrobe, 1);
    checkRotation(neighborFrame, { 9, 1, 1 }, knight, 1);

    CHECK(editor.beginMove({ 1, 0, 1 }));
    const auto moveFrame = RenderFrameBuilder::buildEditor({
        .manifest = manifest, .editor = editor, .settings = {}, .hoverCell = { { 3, 1, 1 } },
        .editorPreviewTile = TileType::Wall,
    });
    checkRotation(moveFrame, { 1, 0, 1 }, wall, 1, true);
    checkRotation(moveFrame, { 3, 1, 1 }, wall, 1, true);
    editor.cancelMove();
    const auto deleteFrame = RenderFrameBuilder::buildEditor({
        .manifest = manifest, .editor = editor, .settings = {}, .hoverCell = { { 1, 0, 1 } },
        .deleting = true,
    });
    checkRotation(deleteFrame, { 1, 0, 1 }, wall, 1, true);

    const auto puzzleBoard = editor.documentToPuzzle();
    auto state = rules::initialState(puzzleBoard);
    CHECK(state.players.front().quarterTurns == 2);
    CHECK(state.players[1].quarterTurns == 1);
    CHECK(state.movables.front().quarterTurns == 3);
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    const auto gameplayFrame = RenderFrameBuilder::buildGameplay({
        .manifest = manifest, .puzzle = puzzleBoard, .state = state,
        .projectedState = state, .presentation = presentation, .settings = {},
    });
    checkRotation(gameplayFrame, { 1, 0, 1 }, wall, 1);
    checkRotation(gameplayFrame, { 2, 0, 1 }, rock, 3);
    checkRotation(gameplayFrame, { 2, 0, 1 }, manifest.modelForTile(TileType::PressurePlate), 0);
    checkRotation(gameplayFrame, { 4, 1, 1 }, wardrobe, 1);
    checkRotation(gameplayFrame, { 4, 1, 1 }, knight, 1);
    CHECK(presentation.players().front().facingQuarterTurns == 2);
    CHECK(presentation.players()[1].facingQuarterTurns == 1);

    state.movables.front().cell = { 3, 1, 1 };
    presentation.resetEntities(state);
    const auto movedFrame = RenderFrameBuilder::buildGameplay({
        .manifest = manifest, .puzzle = puzzleBoard, .state = state,
        .projectedState = state, .presentation = presentation, .settings = {},
    });
    checkRotation(movedFrame, { 3, 1, 1 }, rock, 3);
    checkRotation(movedFrame, { 2, 0, 1 }, manifest.modelForTile(TileType::PressurePlate), 0);

    state.movables.front().fallen = true;
    presentation.resetEntities(state);
    const auto fallenFrame = RenderFrameBuilder::buildGameplay({
        .manifest = manifest, .puzzle = puzzleBoard, .state = state,
        .projectedState = state, .presentation = presentation, .settings = {},
    });
    checkRotation(fallenFrame, { 3, 1, 1 }, rock, 3);
}

void testAuthoredMinecartGateRotationTurnsPostsBoomAndPickBounds()
{
    TEST("authoredMinecartGateRotationTurnsPostsBoomAndPickBounds");
    RenderFrameData original;
    const GridPosition3 cell { 3, 4, 1 };
    appendMinecartGateVisual(original, cell, TileType::RailStraightNorthSouth,
        0.4f, 1.0f, true);
    for (uint32_t turns = 0; turns < 4; ++turns) {
        RenderFrameData rotated;
        appendMinecartGateVisual(rotated, cell, TileType::RailStraightNorthSouth,
            0.4f, 1.0f, true, turns);
        CHECK(rotated.tiles.size() == original.tiles.size());
        CHECK(rotated.isoFaces.size() == original.isoFaces.size());
        for (std::size_t index = 0; index < original.isoFaces.size(); ++index) {
            for (std::size_t corner = 0; corner < 4; ++corner) {
                Vec3 expected = original.isoFaces[index].vertices[corner];
                for (uint32_t turn = 0; turn < turns; ++turn) {
                    expected = { 4.0f - (expected.y - 4.0f), 4.0f + (expected.x - 3.0f), expected.z };
                }
                CHECK(distance(rotated.isoFaces[index].vertices[corner], expected) < 0.00001f);
            }
        }
        const auto& pick = rotated.tiles.back();
        CHECK(pick.pickOnly);
        CHECK(pick.position == Vec2({ 3, 4 }));
        CHECK(pick.size == Vec2({ 1, 1 }));
        for (std::size_t index = 0; index + 1 < original.tiles.size(); ++index) {
            const auto& post = rotated.tiles[index];
            const auto& source = original.tiles[index];
            Vec2 center { source.position.x + source.size.x * 0.5f,
                source.position.y + source.size.y * 0.5f };
            for (uint32_t turn = 0; turn < turns; ++turn) {
                center = { 4.0f - (center.y - 4.0f), 4.0f + (center.x - 3.0f) };
            }
            CHECK(near(post.position.x + post.size.x * 0.5f, center.x));
            CHECK(near(post.position.y + post.size.y * 0.5f, center.y));
        }
    }
    const auto hullCorners = [](const RenderFrameData::Tile& tile) {
        const auto transform = IsoScenePreparer::modelTransformPoints(tile);
        const Vec3 origin = transform.origin;
        const Vec3 xAxis = transform.xPoint - origin;
        const Vec3 yAxis = transform.yPoint - origin;
        const Vec3 zAxis = transform.zPoint - origin;
        return std::array { origin, origin + xAxis, origin + xAxis + yAxis,
            origin + yAxis, origin + zAxis, origin + xAxis + zAxis,
            origin + xAxis + yAxis + zAxis, origin + yAxis + zAxis };
    };
    for (const TileType rail : {
             TileType::RailStraightNorthSouth, TileType::RailStraightEastWest }) {
        for (const float openness : { 0.0f, 0.4f, 1.0f }) {
            for (uint32_t turns = 0; turns < 4; ++turns) {
                RenderFrameData frame;
                appendMinecartGateVisual(frame, cell, rail, openness,
                    1.0f, true, turns);
                const auto proxy = std::ranges::find_if(frame.tiles, [](const auto& tile) {
                    return tile.interactionOutlineOnly;
                });
                CHECK(proxy != frame.tiles.end());
                if (proxy == frame.tiles.end()) {
                    continue;
                }
                CHECK(proxy->interactionOutline);
                CHECK(proxy->pickOnly && !proxy->pickable);
                CHECK(!proxy->affectsCameraFit);
                CHECK(!proxy->isEditorPreview);
                CHECK(proxy->modelTransform.has_value());
                CHECK(std::ranges::count_if(frame.tiles, [](const auto& tile) {
                    return tile.interactionOutlineOnly;
                }) == 1);
                // Every corner of the outline hull coincides with an outside
                // corner of the actual boom, through opening and rotation.
                for (const Vec3 corner : hullCorners(*proxy)) {
                    CHECK(std::ranges::any_of(frame.isoFaces, [&](const auto& face) {
                        return std::ranges::any_of(face.vertices, [&](Vec3 vertex) {
                            return distance(corner, vertex) < 0.00001f;
                        });
                    }));
                }
                PreparedRenderScene prepared;
                IsoScenePreparer {}.prepare(frame, { 800, 600 }, prepared);
                CHECK(std::ranges::none_of(prepared.pickFaceIndices, [&](std::size_t index) {
                    return prepared.isoFaces[index].color == proxy->color;
                }));
            }
        }
    }
    RenderFrameData preview;
    appendMinecartGateVisual(preview, cell, TileType::RailStraightNorthSouth,
        0.4f, 0.68f, true, 2, true);
    const auto previewProxy = std::ranges::find_if(preview.tiles, [](const auto& tile) {
        return tile.interactionOutlineOnly;
    });
    CHECK(previewProxy != preview.tiles.end());
    if (previewProxy != preview.tiles.end()) {
        CHECK(previewProxy->isEditorPreview);
        CHECK(near(previewProxy->color.w, 0.68f));
    }
}

void testInteractionOutlinesFollowGameplayRoles()
{
    TEST("interactionOutlinesFollowGameplayRoles");
    const AssetManifest& manifest = testManifest();
    CHECK(!RenderFrameData::Tile {}.interactionOutline);
    for (const TileType type : {
             TileType::Player, TileType::Knight, TileType::Enemy,
             TileType::Rock, TileType::Ice, TileType::MagicMirrorSouthEast,
             TileType::TurretWest, TileType::PressurePlate,
             TileType::ButtonEast, TileType::LeverWest,
             TileType::RotatorClockwise, TileType::LockPlate,
             TileType::End, TileType::Elevator, TileType::Minecart,
             TileType::MinecartGate, TileType::PortalNorth,
             TileType::LecternEast, TileType::WardrobeRogue,
             TileType::Ladder, TileType::ConveyorUp }) {
        CHECK(tileVisual(type, { 0, 0, 1 }, manifest, {}).interactionOutline);
    }
    for (const TileType type : {
             TileType::Air, TileType::Ground, TileType::GroundRock10,
             TileType::Wall, TileType::WallStone08, TileType::CliffWall02,
             TileType::Water,
             TileType::RailStraightEastWest, TileType::RailCornerNorthWest,
             TileType::RailStopEastWest }) {
        CHECK(!tileVisual(type, { 0, 0, 1 }, manifest, {}).interactionOutline);
    }

    const Puzzle puzzleBoard = Puzzle::loadFromDefinition({
        .layers = { { "........." }, { "CRIN.#P^1" } },
        // Reusing a pushable rock's model as scenery must not give it the
        // interaction cue that the actual rock receives.
        .decorations = { { .model = "Stone", .position = { 4.5f, 0.5f, 1.0f } } },
        .objectLinks = { { .cell = { 1, 0, 1 }, .color = { 0.2f, 0.4f, 1.0f } } },
    }, "interaction outline roles");
    const GameState state = rules::initialState(puzzleBoard);
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    const auto frame = RenderFrameBuilder::buildGameplay({
        .manifest = manifest, .puzzle = puzzleBoard, .state = state,
        .projectedState = state, .presentation = presentation, .settings = {},
    });
    bool foundReusedDecoration = false;
    for (const auto& tile : frame.tiles) {
        if (tile.modelTransform && tile.model == manifest.modelForTile(TileType::Rock)) {
            foundReusedDecoration = true;
            CHECK(!tile.interactionOutline);
        } else if (tile.effect == RenderSurfaceEffect::LinkedObjectAura ||
                   tile.effect == RenderSurfaceEffect::MirrorEnergy) {
            CHECK(!tile.interactionOutline);
        } else if (tile.cell.z == 0 || tile.cell.x == 4 || tile.cell.x == 5) {
            CHECK(!tile.interactionOutline);
        } else {
            CHECK(tile.interactionOutline);
        }
    }
    CHECK(foundReusedDecoration);
    CHECK(std::ranges::any_of(frame.tiles, [](const auto& tile) {
        return tile.isPrimaryPlayer && tile.interactionOutline;
    }));
    CHECK(std::ranges::any_of(frame.tiles, [&](const auto& tile) {
        return tile.model == manifest.enemyModel() && tile.interactionOutline;
    }));

    PuzzleEditor editor;
    editor.newDocument(9, 1, false);
    for (int x = 1; x < 9; ++x) {
        CHECK(editor.setCell({ x, 0, 1 },
            charToTileType("CRIN.#P^1"[x]).value()));
    }
    const auto edited = RenderFrameBuilder::buildEditor({
        .manifest = manifest, .editor = editor, .settings = {},
    });
    for (const auto& tile : edited.tiles) {
        if (tile.pickOnly || tile.cell.z != 1) {
            continue;
        }
        CHECK(tile.interactionOutline == (tile.cell.x != 4 && tile.cell.x != 5));
    }
}

} // namespace

int main()
{
    testLecternFacingInGameplayEditorAndPreviews();
    testPortalPresentation();
    try {
    testUnitsInsideRockAreMarked();
    testOrangeLongStepsTeleportAndReverseAtTheirEndpoints();
    testTeleportingHeroStillPushesTheDestinationRockPhysically();
    testTeleportCarriesRidersWithoutInterpolatingThem();
    testTeleportLegDoesNotReplaceFollowingOrdinaryWalking();
    testLitCrystalsJumpWithTheOrangeFlash();
    testLightJumpsEveryOrganicUnitItMoves();
    testOrangeTeleportReachesTheLedgeBeforeFallingVertically();
    testOrangeFallsAndLiftsAreShownAsJumps();
    testPinkEndpointsTeleportEvenWhenTheyAreOneTileAway();
    testPinkTeleportColorFollowsCarriedRiders();
    testPinkOpenEndTeleportsBeforeItsVoidFall();
    testReflectedPinkBeamTeleportsDirectlyToItsTrueEndpoint();
    testReflectedPinkBlockedFeedbackMarksTheFinalEndpoint();
    testPinkPortalEndpointTeleportsVerticallyAtTheSameXY();
    testResizePreviewShowsOnlyTheCellsChangedByResize();
    testResizePreviewShowsCellsOnEverySide();
    testAuthoredTileRotationsMatchEditorPreviewsAndGameplay();
    testAuthoredMinecartGateRotationTurnsPostsBoomAndPickBounds();
    testInteractionOutlinesFollowGameplayRoles();
    testPresentationTransactionResolvesActorIndependentDependencies();
    testPresentationTransactionRejectsDependencyCycles();
    testButtonPulseTracksSurviveIdenticalEndpoints();
    testUnlinkedButtonPulseIsUndoableAndRestorable();
    testControlTracksComposeSeekAndReverse();
    testPressureControlsFollowLegsOccupantsAndBoarding();
    testCameraPitchTransition();
    testCameraYawTransitionTakesShortestTurn();
    testAuthoredCameraAnglesReachGameplayAndEditorFrames();
    testBoardLightingReachesGameplayAndEditorFrames();
    testWaterKnowsHowFarTheShoreIs();
    testBoardWaterReachesGameplayAndEditorFrames();
    testBoardWeatherReachesGameplayAndEditorFrames();
    testUpdatingNamedMoodRelightsLoadedScreens();
    testAnimationPreviewBuildsIsolatedStage();
    testIslandMistFollowsItsSwitchAndItsTunables();
    testCloudLightFollowsItsSwitchAndItsTunables();
    testIslandShadowFollowsItsSwitchAndItsTunables();
    testWindFollowsItsSwitchAndItsTunables();
    testGroundSeamsFollowTheirSwitchAndTheirTunables();
    testSettingsNormalizeAndConvert();
    testStylizationNormalizationAndFrameSnapshot();
    testPresentationResetClocksAndFallenTargets();
    testPresentationClocksKeepTheirRateInALongSession();
    testPresentationInterpolatesActionsAndClips();
    testLoopedAnimationPhasesContinueAcrossActionsAndLegs();
    testGameplayFrameUsesSettingsAndPresentation();
    testGameplayFrameUsesThePuzzlesCharacterModel();
    testBardFrameBuildsAnimatedMusicalAura();
    testSongMakesHeroesDanceAndObjectsBop();
    testClericFrameShowsActiveImmunityOnClericAndAllies();
    testAttackedAllyActivatesClericAura();
    testShovedHeroWalksWhileItsPusherPushes();
    testBluePoweredHeroPlaysThePushAnimation();
    testYellowBreakingHeroShowsEffortWithoutPushMetadata();
    testRedUnlockShowsStationaryEffortAndAReversibleGateFade();
    testSelectorReflectsTargetCompletion();
    testSetZoomFramesTheBoardWhileTilesSurroundIt();
    testGameplayCameraExtentComesOnlyFromAuthoredLayout();
    testConfigurableGroundSplats();
    testGameplayVisibleCellFiltersComposedWorldFrame();
    testGateEnergyCubeFadesAndPressurePlateMatchesColor();
    testGateWaitsForSlidingRockToPressPlate();
    testLadderSectionsJoinAndFaceEveryAdjacentGroundWall();
    testLockPlateRendersUnderOccupantsAndDimsWhenDisabled();
    testRotatorPlateSpinsWithTheUnitItTurns();
    testATreeInTheAirIsDrawnWithItsRoots();
    testCrumblingFloorPresentation();
    testElevatorSurfaceCarriesItsRider();
    testMinecartRendersOnItsStopAndCarriesItsRider();
    testMinecartGateOpensForPassageAndClosesAfterUndo();
    testTurnedHeroFacesItsNewDirectionSmoothly();
    testMirrorOnPlatesDrawsPlateAndTurns();
    testGameplayEndsStayActiveAcrossPressurePlateChanges();
    testEditorDrawsPlatesBeneathTheirOccupants();
    testFencePreviewsAndGameplayShareEdges();
    testEditorLinkColorPreviewTintsSceneByGroupAndScope();
    testEditorOccludedEntityVisualization();
    testEditorLinkedItemVisualization();
    testEditorDebugCoordinateLabels();
    testEditorDebugRoutesAndSightlines();
    testRotatedEnemyFacesHeroAgainOnNextAction();
    testScaledEditorEdgeBlocksRemainPickable();
    testEditorFrameProvidesInvisibleExpansionBorderAndPreview();
    testEditorFrameShowsReadOnlyOverworldNeighbors();
    testEditorSelectorMoveUsesFlagPreviews();
    testMirrorTilesUseTheirModelAndOrientation();
    testTurretMovablesUseTheirModelAndOrientation();
    testRobotModelsFollowRuntimeHeadingAndEditorOrientation();
    testRobotDrivePhaseTracksDistanceAcrossSeeksCommitsAndUndo();
    testRobotDriveIgnoresElevatorsAndPortalJumps();
    testLinkedMovablesRenderScaledColorMatchedAuras();
    testMirrorActivationBuildsBeamAndDestinationGhost();
    testMirrorPreviewOnlyShowsClosestUnitAcrossBothRays();
    testInvalidMirrorPreviewsUseRedRaysAndGhosts();
    testPlayerCopiesRenderAndInterpolateTogether();
    testAttachedEndRendersWithItsSupportingRock();
    testCarriedObjectsRenderWithTheirHeroTurn();
    testPlayerCopiesShareTheInputFacing();
    testEngineerGemPlacementAppearsOnlyAtItsReceiver();
    testForcePushPresentationKeepsTheCasterStationary();
    testRotatorTurnsBothEmittersAndTheirRidersTogether();
    testPowerupDisappearsWhenCollectedAndReturnsOnUndo();
    testBlockedEngineerCopyKeepsItsOwnFacing();
    testInactiveHeroesKeepTheirFacing();
    testMirrorDuplicationPreviewsEveryDestination();
    testMirrorCloneMergeShowsOneGhostAndSyncsSurvivor();
    testOpenGatesInWaterDrawWater();
    testGameplayFrameBuildsProceduralWaterSurface();
    testRaisedWaterHasOnlyExteriorSides();
    testWaterStreamCornersAndConnectedBoundaries();
    testEditorWaterMechanicPreviewsRequireWater();
    testWaterStreamsAndFloatingLilyPadPresentation();
    testWaterLayerBuildsUnboundedNonPickableExterior();
    testFilledWaterRetainsContinuousSurfaceAndShorelines();
    testTransparentIceContactsFollowTheirRenderedWaterline();
    testSunkenRocksKeepASmallCapAndTheirSinkPoseAfterCommit();
    testDrownedPlayerRemainsVisibleBelowWaterAndPlaysDeathTransition();
    testVoidDeathFallsThroughTheBoardAndRewindsFromBelow();
    testPushedActorsFallThroughTheBoardAndReappearOnUndo();
    testWaterRipplesFollowPlayerAndEnemySurfaceContact();
    testWaterRippleScheduleHasAFixedBudget();
    testRoundRockSkipsArcAndLilyPadRidesTakeLonger();
    testRoundRockRenderedChainUsesEachHopsLilyPadSupport();
    testConcurrentRoundRockSkipKeepsItsOwnSpeedBesideAPad();
    testRoundRockImpactRingsFollowContactsAndClearWithReset();
    testLongRoundRockSkipRetainsItsEarliestPendingContacts();
    testRockScratchesClipPhysicalTracksToGround();
    testFallingRockScratchesStopAtDepartureGroundEdge();
    testRockScratchBudgetUsesDepositionOrder();
    testTileDecorationHoverPreviewMatchesRaisedSurfacePlacement();
    testCompleteFenceHoverPreviewMatchesPlacedPartsOnWallLayer();
    testEditorLayerLockFiltersDecorationsAndTheirLights();
    testGameplayFrameBuildsManifestDecorationInstances();
    testEnemyFacingAttackAndAnimationInstances();
    } catch (const std::exception& error) {
        std::cerr << "UNCAUGHT: " << error.what() << '\n';
        return 1;
    }

    if (failures == 0) {
        std::cout << "PresentationTests: "
                  << checks
                  << " checks passed\n";
        return 0;
    }
    std::cerr << "PresentationTests: "
              << failures
              << " of "
              << checks
              << " checks failed\n";
    return 1;
}
