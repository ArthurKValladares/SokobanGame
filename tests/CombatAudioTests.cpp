#include "TestAssetRoot.hpp"
#include "BeamPower.hpp"
#include "TestHarness.hpp"

#include "engine/ActionPlan.hpp"
#include "engine/AnimationCatalog.hpp"
#include "engine/AssetManifest.hpp"
#include "engine/CombatAudio.hpp"
#include "engine/GameplayLoop.hpp"
#include "engine/GameplayPresentation.hpp"
#include "engine/SoundCues.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <array>
#include <iostream>
#include <optional>
#include <span>
#include <vector>

namespace {

using namespace sokoban;

AnimationCatalog productionCatalog()
{
    const auto manifest = AssetManifest::loadFromFile(testAssetRoot() / "manifest.json");
    return AnimationCatalog::loadFromFile(testAssetRoot() / "animation_catalog.json", manifest);
}

std::size_t count(const std::vector<GameplaySoundCue>& cues, GameplaySound sound)
{
    return static_cast<std::size_t>(std::ranges::count(cues, sound, &GameplaySoundCue::sound));
}

const GameplaySoundCue* find(const std::vector<GameplaySoundCue>& cues, GameplaySound sound)
{
    const auto cue = std::ranges::find(cues, sound, &GameplaySoundCue::sound);
    return cue == cues.end() ? nullptr : &*cue;
}

void appendCombatCues(std::vector<GameplaySoundCue>& cues, const Puzzle& puzzle,
    const ActionPlan& action, const AnimationCatalog* catalog = nullptr,
    std::span<const plans::TurretShotCue> shots = {})
{
    appendCombatSoundCues(cues, puzzle, action,
        actionLegs(&puzzle, action, {}, action.durationSeconds), catalog, shots);
}

ActionPlan presented(const Puzzle& puzzle, const AnimationCatalog* catalog,
    std::optional<plans::PlannedAction> planned)
{
    CHECK(planned.has_value());
    if (!planned) return {};
    GameplayPresentation presentation;
    presentation.setAnimationCatalog(catalog);
    presentation.resetEntities(planned->action.before);
    auto& action = planned->action;
    action.presentation = presentation.buildActionPresentation(
        action, planned->legs, &puzzle, &planned->portalTransits,
        0.25f, planned->crystalChanges);
    return action;
}

ActionPlan presentedStep(const Puzzle& puzzle, const AnimationCatalog* catalog)
{
    return presented(puzzle, catalog, plans::planPlayerStep(
        puzzle, rules::initialState(puzzle), MoveDirection::Right, {}, 0.25f));
}

// The first layer of a fall from the board's start.
ActionPlan presentedFall(const Puzzle& puzzle, const AnimationCatalog* catalog, const GameState& from)
{
    return presented(puzzle, catalog, plans::planFalls(puzzle, from, {}, 0.1f));
}

ActionPlan presentedFall(const Puzzle& puzzle, const AnimationCatalog* catalog)
{
    return presentedFall(puzzle, catalog, rules::initialState(puzzle));
}

void testMeleeContactAndDeathFollowTheProductionCatalog()
{
    TEST("meleeContactAndDeathFollowTheProductionCatalog");
    const auto puzzle = Puzzle::loadFromLayers({ { "...." }, { "C N " } }, "combat audio");
    auto catalog = productionCatalog();
    catalog.setGlobalSpeed(catalog.animation(AnimationUse::EnemyAttack), 2.0f);
    catalog.setUseSpeed(AnimationUse::EnemyAttack, 1.5f);
    const auto action = presentedStep(puzzle, &catalog);
    CHECK(!action.after.players.empty() && action.after.players[0].dead);
    std::vector<GameplaySoundCue> cues;
    appendCombatCues(cues, puzzle, action, &catalog);
    CHECK(count(cues, GameplaySound::EnemyAttack) == 1);
    CHECK(count(cues, GameplaySound::HeroDeath) == 1);
    CHECK(count(cues, GameplaySound::TurretFire) == 0);
    const float contact = catalog.eventSourceTime(AnimationUse::EnemyAttack, "attack-connected") /
        catalog.effectiveSpeed(AnimationUse::EnemyAttack);
    if (const auto* attack = find(cues, GameplaySound::EnemyAttack)) {
        checkNear(attack->triggerSeconds, contact, "enemy contact follows authored marker and speed");
        CHECK(attack->source.entity == EntityTarget({ EntityKind::Enemy, action.before.enemies[0].id }));
        CHECK(attack->source.position == Vec3({ 2, 0, 1 }));
    }
    if (const auto* death = find(cues, GameplaySound::HeroDeath)) {
        checkNear(death->triggerSeconds, contact, "death follows the resolved animation dependency");
        CHECK(death->source.entity == EntityTarget({ EntityKind::Player, action.before.players[0].id }));
    }
}

void testFightsBetweenEnemiesAndTurretsEndAtTheBlow()
{
    const auto catalog = productionCatalog();
    const float contact = catalog.attackContactSeconds();
    CHECK(contact > 0.0f);
    struct Fight {
        const char* row;
        std::size_t attacks;
        std::size_t deaths;
    };
    for (const Fight& fight : { Fight { "C  NN", 2, 2 }, Fight { "C  Ne", 1, 1 }, Fight { "C  Nw", 1, 2 } }) {
        TEST("a fight between enemies and turrets ends when the blow lands");
        const auto puzzle = Puzzle::loadFromLayers({ { "....." }, { fight.row } }, "standoff audio");
        const auto before = rules::initialState(puzzle);
        const auto planned = plans::planStandoff(
            puzzle, before, rules::unitsAtStandoff(puzzle, before), {}, 0.25f);
        CHECK(planned.has_value());
        if (!planned) continue;
        ActionPlan action = planned->action;
        GameplayPresentation presentation;
        presentation.setAnimationCatalog(&catalog);
        presentation.resetEntities(before);
        action.presentation = presentation.buildActionPresentation(
            action, planned->legs, &puzzle, &planned->portalTransits, 0.25f);
        checkNear(action.presentation.durationSeconds, contact, "the action lasts until the blow");
        std::vector<GameplaySoundCue> cues;
        appendCombatCues(cues, puzzle, action, &catalog, planned->turretShots);
        CHECK(count(cues, GameplaySound::EnemyAttack) == fight.attacks);
        CHECK(count(cues, GameplaySound::UnitDestroyed) == fight.deaths);
        for (const auto& cue : cues) checkNear(cue.triggerSeconds, contact, "everything is heard at the blow");

        // The fighters look at each other and not at the hero, until it is over.
        presentation.beginAction(action, before);
        for (int frame = 0; frame < 200; ++frame) presentation.advanceAnimations(0.01f, before);
        CHECK(presentation.enemies()[0].foe.has_value());
        const auto east = quatFromAxisAngle({ 0.0f, 0.0f, 1.0f }, std::atan2(-1.0f, 0.0f));
        const auto& turned = presentation.enemies()[0].orientation;
        CHECK(std::abs(turned.x * east.x + turned.y * east.y + turned.z * east.z + turned.w * east.w) > 0.99f);
        presentation.advanceAnimations(0.01f, action.after);
        if (!action.after.enemies[0].dead) CHECK(!presentation.enemies()[0].foe.has_value());
    }
}

void testYellowStoneBreakHasOneMaterialDestructionContact()
{
    TEST("yellowStoneBreakHasOneMaterialDestructionContact");
    for (const auto type : { TileType::Rock, TileType::RoundRock,
             TileType::Crystal, TileType::SkippingCrystal }) {
        std::vector<std::vector<std::string>> layers {
            { ".....", "....." }, { "     ", " CR# " },
        };
        layers[1][0][1] = tileTypeToChar(TileType::BeamEmitterYellowSouth);
        layers[1][1][2] = tileTypeToChar(type);
        const auto puzzle = loadWithBeamPower({ .layers = layers }, "yellow shatter sound");
        auto action = presentedStep(puzzle, nullptr);
        std::vector<GameplaySoundCue> cues;
        appendCombatCues(cues, puzzle, action);
        CHECK(count(cues, GameplaySound::UnitDestroyed) == 1);
        CHECK(count(cues, GameplaySound::VoidFall) == 0);
        if (const auto* contact = find(cues, GameplaySound::UnitDestroyed)) {
            checkNear(contact->triggerSeconds, 0.25f, "break sounds at the stationary effort contact");
            CHECK(contact->source.position == Vec3({ 2, 1, 1 }));
            CHECK(contact->source.material ==
                (tileTypeIsCrystal(type) ? SoundMaterial::Crystal : SoundMaterial::Stone));
        }
        action.reversed = true;
        cues.clear();
        appendCombatCues(cues, puzzle, action);
        CHECK(cues.empty());
    }
}

void testProtectedMeleeContactIsAnImpactInsteadOfDeath()
{
    TEST("protectedMeleeContactIsAnImpactInsteadOfDeath");
    const auto puzzle = Puzzle::loadFromDefinition({
        .layers = { { "...." }, { "C N " } }, .character = CharacterType::Cleric,
    }, "protected combat audio");
    const auto catalog = productionCatalog();
    const auto action = presentedStep(puzzle, &catalog);
    CHECK(!action.after.players.empty() && !action.after.players[0].dead);
    std::vector<GameplaySoundCue> cues;
    appendCombatCues(cues, puzzle, action, &catalog);
    CHECK(count(cues, GameplaySound::EnemyAttack) == 1);
    CHECK(count(cues, GameplaySound::ProtectionHit) == 1);
    CHECK(count(cues, GameplaySound::HeroDeath) == 0);
    if (const auto* hit = find(cues, GameplaySound::ProtectionHit)) {
        checkNear(hit->triggerSeconds,
            catalog.eventSourceTime(AnimationUse::EnemyAttack, "attack-connected") /
                catalog.effectiveSpeed(AnimationUse::EnemyAttack),
            "protection reacts at contact");
        CHECK(hit->source.position == Vec3({ 1, 0, 1 }));
        CHECK(hit->source.entity == EntityTarget({ EntityKind::Player, action.before.players[0].id }));
    }
}

void testTeleportContactSoundsUseOnlyTheEndpoints()
{
    TEST("teleportContactSoundsUseOnlyTheEndpoints");
    const auto puzzle = Puzzle::loadFromLayers(
        { { "...." }, { "C   " } }, "teleport combat audio");
    for (const float contact : { 0.25f, 0.5f, 0.75f }) {
        ActionPlan action;
        action.durationSeconds = 1.0f;
        action.before.players = { { .id = 10, .cell = { 0, 0, 1 } } };
        action.after = action.before;
        action.after.players[0].cell = { 2, 0, 1 };
        action.after.players[0].dead = true;
        action.presentation.motions = { {
            .target = { EntityKind::Player, 10 },
            .from = { 0, 0, 1 },
            .to = { 2, 0, 1 },
            .durationSeconds = 1.0f,
            .teleport = true,
        } };
        action.presentation.animations = { {
            .target = { EntityKind::Player, 10 },
            .segments = { { .use = AnimationUse::PlayerDeath,
                .startSeconds = contact, .durationSeconds = 0.1f } },
        } };
        std::vector<GameplaySoundCue> cues;
        appendCombatCues(cues, puzzle, action);
        CHECK(count(cues, GameplaySound::HeroDeath) == 1);
        if (const auto* death = find(cues, GameplaySound::HeroDeath)) {
            CHECK(death->source.position == Vec3({ contact < 0.5f ? 0.0f : 2.0f, 0, 1 }));
        }
    }
}

void testVoidFallsStartInTheAirAndWaterHasNoDuplicateDeath()
{
    TEST("voidFallsStartWhereTheHeroHangsAndWaterHasNoDuplicateDeath");
    const auto catalog = productionCatalog();
    const auto voidPuzzle = Puzzle::loadFromLayers({ { ". " }, { " C" } }, "void combat audio");
    // Level with the floor first, and then out of the board.
    const auto down = presentedFall(voidPuzzle, &catalog);
    CHECK(!down.after.players.empty() && !down.after.players[0].dead);
    const auto action = presentedFall(voidPuzzle, &catalog, down.after);
    CHECK(!action.after.players.empty() && action.after.players[0].dead);
    std::vector<GameplaySoundCue> cues;
    appendCombatCues(cues, voidPuzzle, action, &catalog);
    CHECK(count(cues, GameplaySound::VoidFall) == 1);
    CHECK(count(cues, GameplaySound::HeroDeath) == 0);
    if (const auto* fall = find(cues, GameplaySound::VoidFall)) {
        checkNear(fall->triggerSeconds, 0.0f, "void cue begins with the fall");
        CHECK(fall->source.position == Vec3({ 1, 0, 0 }));
        CHECK(fall->source.entity == EntityTarget({ EntityKind::Player, action.before.players[0].id }));
    }
    const auto waterPuzzle = Puzzle::loadFromLayers({ { ".W" }, { " C" } }, "water combat audio");
    const auto drowned = presentedFall(waterPuzzle, &catalog);
    CHECK(!drowned.after.players.empty() && drowned.after.players[0].drowned);
    cues.clear();
    appendCombatCues(cues, waterPuzzle, drowned, &catalog);
    CHECK(cues.empty());
}

void testTurretVictimsUseTheirExactShotLegBoundary()
{
    TEST("turretVictimsUseTheirExactShotLegBoundary");
    const auto puzzle = Puzzle::loadFromLayers({ { "...." }, { "C   " } }, "shot combat audio");
    ActionPlan action;
    action.durationSeconds = 1.5f;
    action.before.players = { { .id = 10, .cell = { 1, 0, 1 } } };
    action.before.enemies = { { .id = 20, .cell = { 2, 0, 1 } } };
    action.before.movables = { { .id = 30, .type = TileType::TurretWest, .cell = { 3, 0, 1 } } };
    action.after = action.before;
    action.after.players[0].dead = true;
    action.after.enemies[0].dead = true;
    action.after.movables[0].dead = true;
    // A generic death segment starts at zero; the shot's physical contact is
    // authoritative for ranged kills and must override this default.
    action.presentation.animations = { {
        .target = { EntityKind::Player, 10 },
        .segments = { { .use = AnimationUse::PlayerDeath, .durationSeconds = 1 } },
    } };
    const std::array<plans::TurretShotCue, 3> shots { {
        { .shot = { .target = { EntityKind::Player, 10 }, .targetCell = { 1, 0, 1 } }, .legIndex = 1 },
        { .shot = { .target = { EntityKind::Enemy, 20 }, .targetCell = { 2, 0, 1 } }, .legIndex = 1 },
        { .shot = { .target = { EntityKind::Movable, 30 }, .targetCell = { 3, 0, 1 } }, .legIndex = 1 },
    } };
    const std::array legs {
        ActionLeg { .before = action.before, .after = action.before, .endSeconds = 0.25f },
        ActionLeg { .before = action.before, .after = action.after, .startSeconds = 0.25f, .endSeconds = 0.75f },
    };
    std::vector<GameplaySoundCue> cues;
    appendCombatSoundCues(cues, puzzle, action, legs, nullptr, shots);
    CHECK(count(cues, GameplaySound::HeroDeath) == 1);
    CHECK(count(cues, GameplaySound::UnitDestroyed) == 2);
    CHECK(count(cues, GameplaySound::TurretFire) == 0);
    for (const auto& cue : cues) checkNear(cue.triggerSeconds, 0.75f, "ranged victim waits for impact");
    const auto turret = std::ranges::find_if(cues, [](const auto& cue) {
        return cue.source.entity == EntityTarget { EntityKind::Movable, 30 };
    });
    CHECK(turret != cues.end());
    if (turret != cues.end()) CHECK(turret->source.material == SoundMaterial::Metal);
}

void testProtectedTurretContactsCoalesceWithoutAnIdleHum()
{
    TEST("protectedTurretContactsCoalesceWithoutAnIdleHum");
    const auto puzzle = Puzzle::loadFromLayers({ { "...." }, { "C   " } }, "protected shot audio");
    ActionPlan action;
    action.before.players = { { .id = 10, .cell = { 1, 0, 1 }, .character = CharacterType::Cleric } };
    action.after = action.before;
    const std::array<plans::TurretShotCue, 2> shots { {
        { .shot = { .target = { EntityKind::Player, 10 }, .targetCell = { 1, 0, 1 } } },
        { .shot = { .target = { EntityKind::Player, 10 }, .targetCell = { 1, 0, 1 } } },
    } };
    action.durationSeconds = 0.6f;
    std::vector<GameplaySoundCue> cues;
    appendCombatCues(cues, puzzle, action, nullptr, shots);
    CHECK(count(cues, GameplaySound::ProtectionHit) == 1);
    CHECK(count(cues, GameplaySound::HeroDeath) == 0);
    if (const auto* hit = find(cues, GameplaySound::ProtectionHit)) {
        checkNear(hit->triggerSeconds, 0.6f, "protected turret impact waits for beam arrival");
        CHECK(hit->source.entity == EntityTarget({ EntityKind::Player, 10 }));
    }
    cues.clear();
    appendCombatCues(cues, puzzle, action);
    CHECK(cues.empty());
}

void testEarlierProtectedShotCannotBecomeTheLaterFatalImpact()
{
    TEST("earlierProtectedShotCannotBecomeTheLaterFatalImpact");
    const auto puzzle = Puzzle::loadFromLayers({ { "...." }, { "C   " } }, "changing protection audio");
    ActionPlan action;
    action.before.players = { { .id = 10, .cell = { 1, 0, 1 }, .character = CharacterType::Cleric } };
    action.before.enemies = { { .id = 20, .cell = { 2, 0, 1 } } };
    GameState protectedLeg = action.before;
    GameState fatalLeg = protectedLeg;
    fatalLeg.players[0].character = CharacterType::Knight;
    fatalLeg.players[0].dead = true;
    action.after = fatalLeg;
    action.durationSeconds = 1.0f;
    action.presentation.animations = { {
        .target = { EntityKind::Enemy, 20 },
        .segments = { { .use = AnimationUse::EnemyAttack, .durationSeconds = 0.25f } },
    } };
    const std::array<plans::TurretShotCue, 2> shots { {
        { .shot = { .target = { EntityKind::Player, 10 }, .targetCell = { 1, 0, 1 } } },
        { .shot = { .target = { EntityKind::Player, 10 }, .targetCell = { 1, 0, 1 } }, .legIndex = 1 },
    } };
    const std::array legs {
        ActionLeg { .before = action.before, .after = protectedLeg, .endSeconds = 0.25f },
        ActionLeg { .before = protectedLeg, .after = fatalLeg, .startSeconds = 0.25f, .endSeconds = 0.75f },
    };
    std::vector<GameplaySoundCue> cues;
    appendCombatSoundCues(cues, puzzle, action, legs, nullptr, shots);
    CHECK(count(cues, GameplaySound::ProtectionHit) == 2);
    CHECK(count(cues, GameplaySound::HeroDeath) == 1);
    if (const auto* death = find(cues, GameplaySound::HeroDeath)) {
        checkNear(death->triggerSeconds, 0.75f, "fatal cue uses the later unprotected shot");
    }
    const auto protectedMelee = std::ranges::find_if(cues, [](const auto& cue) {
        return cue.sound == GameplaySound::ProtectionHit && cue.triggerSeconds == 0.0f;
    });
    CHECK(protectedMelee != cues.end());
    const auto protectedShot = std::ranges::find_if(cues, [](const auto& cue) {
        return cue.sound == GameplaySound::ProtectionHit && cue.triggerSeconds == 0.25f;
    });
    CHECK(protectedShot != cues.end());
}

void testEveryDestroyedObjectIsHeard()
{
    TEST("everyDestroyedObjectIsHeard");
    const auto puzzle = Puzzle::loadFromLayers({ { "...." }, { "C   " } }, "destruction audio");
    for (const auto& definition : tileTypeDefinitions()) {
        const TileType type = definition.type;
        if (!tileTypeIsMovableObject(type)) continue;
        // A closing gate gives the victim no track, so the action's end is used.
        ActionPlan action;
        action.durationSeconds = 0.5f;
        action.before.movables = { { .id = 30, .type = type, .cell = { 2, 0, 1 } } };
        action.after = action.before;
        action.after.movables[0].dead = true;
        std::vector<GameplaySoundCue> cues;
        appendCombatCues(cues, puzzle, action);
        CHECK(count(cues, GameplaySound::UnitDestroyed) == 1);
        if (const auto* heard = find(cues, GameplaySound::UnitDestroyed)) {
            checkNear(heard->triggerSeconds, 0.5f, "a victim is heard when it dies");
            CHECK(heard->source.material == soundMaterialOf(type));
        }

        // Sinking is another sound, but a gate that closes on it later is not.
        action.after.movables[0].fallen = true;
        cues.clear();
        appendCombatCues(cues, puzzle, action);
        CHECK(cues.empty());
        action.before.movables[0].fallen = true;
        appendCombatCues(cues, puzzle, action);
        CHECK(count(cues, GameplaySound::UnitDestroyed) == 1);

        // A gem an Engineer picks up is not destroyed.
        action.before.movables[0].fallen = action.after.movables[0].fallen = false;
        action.after.players = action.before.players = { { .id = 1, .cell = { 2, 0, 1 } } };
        action.after.players[0].carriedGems = { 30 };
        cues.clear();
        appendCombatCues(cues, puzzle, action);
        CHECK(cues.empty());
    }
}

void testCrushContactsAndStableIdsAvoidFalseRepeatedDeaths()
{
    TEST("crushContactsAndStableIdsAvoidFalseRepeatedDeaths");
    const auto puzzle = Puzzle::loadFromLayers({ { "...." }, { "C   " } }, "crush audio");
    ActionPlan action;
    action.durationSeconds = 2.0f;
    action.before.enemies = { { .id = 20, .cell = { 2, 0, 1 } },
        { .id = 21, .cell = { 3, 0, 1 }, .dead = true } };
    action.after.enemies = { action.before.enemies[1], action.before.enemies[0] };
    action.after.enemies[1].dead = true;
    action.presentation.motions = { {
        .target = { EntityKind::Movable, 30 }, .from = { 2, 0, 2 }, .to = { 2, 0, 1 },
        .startSeconds = 0.5f, .durationSeconds = 0.2f,
    } };
    std::vector<GameplaySoundCue> cues;
    appendCombatCues(cues, puzzle, action);
    CHECK(count(cues, GameplaySound::UnitDestroyed) == 1);
    if (const auto* crush = find(cues, GameplaySound::UnitDestroyed)) {
        checkNear(crush->triggerSeconds, 0.7f, "stationary victim is crushed at incoming contact");
        CHECK(crush->source.entity == EntityTarget({ EntityKind::Enemy, 20 }));
    }
    appendCombatCues(cues, puzzle, action);
    CHECK(count(cues, GameplaySound::UnitDestroyed) == 1);
    action.before = action.after;
    cues.clear();
    appendCombatCues(cues, puzzle, action);
    CHECK(cues.empty());
}

void testCrystallizationAndReverseNeverImitateCombatDeath()
{
    TEST("crystallizationAndReverseNeverImitateCombatDeath");
    const auto puzzle = Puzzle::loadFromLayers({ { "...." }, { "C   " } }, "crystal audio");
    ActionPlan action;
    action.before.players = { { .id = 10, .cell = { 1, 0, 1 } } };
    action.before.enemies = { { .id = 20, .cell = { 2, 0, 1 } } };
    action.after = action.before;
    action.after.players[0].dead = true;
    action.after.enemies[0].dead = true;
    action.after.movables = {
        { .id = 10, .type = TileType::Crystal, .cell = { 1, 0, 1 },
            .crystalOrigin = GameState::CrystalOrigin { .character = CharacterType::Knight } },
        { .id = 20, .type = TileType::Crystal, .cell = { 2, 0, 1 },
            .crystalOrigin = GameState::CrystalOrigin {} },
    };
    std::vector<GameplaySoundCue> cues;
    appendCombatCues(cues, puzzle, action);
    CHECK(cues.empty());
    action.after.players.clear();
    action.after.enemies.clear();
    appendCombatCues(cues, puzzle, action);
    CHECK(cues.empty());
    action.after = action.before;
    action.after.players[0].dead = true;
    action.after.enemies[0].dead = true;
    action.reversed = true;
    cues.push_back({ .sound = GameplaySound::GateOpen });
    const auto original = cues;
    appendCombatCues(cues, puzzle, action);
    CHECK(cues == original);
}

void testLaterAttackLegsRemainAudibleWhenTheAttackerEventuallyDies()
{
    TEST("laterAttackLegsRemainAudibleWhenTheAttackerEventuallyDies");
    const auto puzzle = Puzzle::loadFromLayers({ { "...." }, { "C   " } }, "multi-leg combat audio");
    ActionPlan action;
    action.before.enemies = { { .id = 20, .cell = { 2, 0, 1 } } };
    action.after = action.before;
    action.after.enemies[0].dead = true;
    action.durationSeconds = 2.0f;
    action.presentation.animations = { {
        .target = { EntityKind::Enemy, 20 },
        .segments = {
            { .use = AnimationUse::EnemyAttack, .durationSeconds = 0.5f },
            { .use = AnimationUse::EnemyAttack, .startSeconds = 1.0f, .durationSeconds = 0.5f },
        },
    } };
    std::vector<GameplaySoundCue> cues;
    appendCombatCues(cues, puzzle, action);
    CHECK(count(cues, GameplaySound::EnemyAttack) == 2);
    CHECK(count(cues, GameplaySound::UnitDestroyed) == 1);
}

void testChainedTimelineRetainsLateAnimationEndsWithoutStretchingTravel()
{
    TEST("chainedTimelineRetainsLateAnimationEndsWithoutStretchingTravel");
    const auto puzzle = Puzzle::loadFromLayers(
        { { ".......", "......." }, { "CI  N #", "     K " } },
        "late slide combat timeline");
    const auto catalog = productionCatalog();
    const auto before = rules::initialState(puzzle);
    const auto step = plans::planPlayerStep(puzzle, before, MoveDirection::Right, {}, 0.1f);
    CHECK(step.has_value());
    if (!step) return;
    // A normal shove starts the ice block's momentum. In the second slide
    // leg it pushes the enemy beside the stationary Knight, causing a real
    // late attack without treating an authored ice block as walkable floor.
    auto slide = plans::planSlides(puzzle, step->action.after,
        plans::slidingEntities(step->action.after), {}, 0.1f);
    CHECK(slide.has_value());
    if (!slide) return;
    CHECK(slide->legs.size() > 1);
    CHECK(slide->action.after.players[1].dead);
    CHECK(!slide->action.after.players[0].dead);
    GameplayPresentation presentation;
    presentation.setAnimationCatalog(&catalog);
    presentation.resetEntities(slide->action.before);
    const auto timeline = presentation.buildActionPresentation(
        slide->action, slide->legs, &puzzle, &slide->portalTransits, 0.1f);
    float latestAnimationEnd = 0.0f;
    std::optional<float> attackStart;
    for (const auto& track : timeline.animations) {
        for (const auto& segment : track.segments) {
            latestAnimationEnd = std::max(
                latestAnimationEnd, segment.startSeconds + segment.durationSeconds);
            if (segment.use == AnimationUse::EnemyAttack) attackStart = segment.startSeconds;
        }
    }
    CHECK(attackStart.has_value());
    if (attackStart) checkNear(*attackStart, 0.1f, "late attack retains the second mechanical leg offset");
    CHECK(latestAnimationEnd > slide->action.durationSeconds);
    CHECK(timeline.durationSeconds >= latestAnimationEnd);
    checkNear(slide->action.durationSeconds, 0.1f * static_cast<float>(slide->legs.size()),
        "planning keeps one mechanical step per leg");
    for (const auto& track : timeline.motions) {
        CHECK(track.startSeconds + track.durationSeconds <= slide->action.durationSeconds + 0.0001f);
    }
}

void testLateSlideCombatCuesReachTheLiveLoopBeforeCommit()
{
    TEST("lateSlideCombatCuesReachTheLiveLoopBeforeCommit");
    const auto puzzle = Puzzle::loadFromLayers(
        { { ".......", "......." }, { "CI  N #", "     K " } },
        "late slide combat audio");
    const auto catalog = productionCatalog();
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.1f);
    GameplayPresentation presentation;
    presentation.setAnimationCatalog(&catalog);
    presentation.resetEntities(session.state());
    (void)GameplayLoop::update(puzzle, session, presentation,
        { .right = { .pressed = true } }, 0.01f, true);
    const auto slide = std::ranges::find_if(session.inFlight(), [](const auto& action) {
        return action.legs.size() > 1 && rules::anyPlayerDead(action.plan.after);
    });
    CHECK(slide != session.inFlight().end());
    if (slide == session.inFlight().end()) return;
    const auto slideId = slide->id;
    const auto mechanicalDuration = slide->mechanicalDurationSeconds;
    const auto mechanicalLegs = slide->legDurationsSeconds;
    const auto* attack = find(slide->soundCues, GameplaySound::EnemyAttack);
    const auto* death = find(slide->soundCues, GameplaySound::HeroDeath);
    CHECK(attack != nullptr);
    CHECK(death != nullptr);
    if (!attack || !death) return;
    CHECK(attack->triggerSeconds > mechanicalDuration);
    CHECK(death->triggerSeconds > mechanicalDuration);
    CHECK(slide->plan.durationSeconds > death->triggerSeconds);

    std::size_t attacks = 0;
    std::size_t deaths = 0;
    for (int frame = 0; frame < 600; ++frame) {
        const auto result = GameplayLoop::update(puzzle, session, presentation, {}, 0.01f, true);
        const auto frameAttacks = std::ranges::count(
            result.sounds, GameplaySound::EnemyAttack, &GameplaySoundEvent::sound);
        const auto frameDeaths = std::ranges::count(
            result.sounds, GameplaySound::HeroDeath, &GameplaySoundEvent::sound);
        attacks += static_cast<std::size_t>(frameAttacks);
        deaths += static_cast<std::size_t>(frameDeaths);
        const auto* running = session.findInFlight(slideId);
        if (frameAttacks || frameDeaths) {
            // Reaching a contact cannot depend on the action surviving after
            // commit: it is emitted while the resolved death pose still runs.
            CHECK(running != nullptr);
        }
        if (running) {
            checkNear(running->mechanicalDurationSeconds, mechanicalDuration,
                "presentation tail does not move mechanical boundaries");
            CHECK(running->legDurationsSeconds == mechanicalLegs);
        }
        if (!session.moving() && attacks != 0 && deaths != 0) break;
    }
    CHECK(attacks == 1);
    CHECK(deaths == 1);
    CHECK(!session.moving());
    CHECK(!session.state().players[0].dead);
    CHECK(session.state().players[1].dead);
}

} // namespace

int main()
{
    testFightsBetweenEnemiesAndTurretsEndAtTheBlow();
    testYellowStoneBreakHasOneMaterialDestructionContact();
    testMeleeContactAndDeathFollowTheProductionCatalog();
    testProtectedMeleeContactIsAnImpactInsteadOfDeath();
    testTeleportContactSoundsUseOnlyTheEndpoints();
    testVoidFallsStartInTheAirAndWaterHasNoDuplicateDeath();
    testTurretVictimsUseTheirExactShotLegBoundary();
    testProtectedTurretContactsCoalesceWithoutAnIdleHum();
    testEarlierProtectedShotCannotBecomeTheLaterFatalImpact();
    testEveryDestroyedObjectIsHeard();
    testCrushContactsAndStableIdsAvoidFalseRepeatedDeaths();
    testCrystallizationAndReverseNeverImitateCombatDeath();
    testLaterAttackLegsRemainAudibleWhenTheAttackerEventuallyDies();
    testChainedTimelineRetainsLateAnimationEndsWithoutStretchingTravel();
    testLateSlideCombatCuesReachTheLiveLoopBeforeCommit();
    if (failures != 0) {
        std::cerr << failures << " combat audio checks failed\n";
        return 1;
    }
    std::cout << "Combat audio: " << checks << " checks passed\n";
    return 0;
}
