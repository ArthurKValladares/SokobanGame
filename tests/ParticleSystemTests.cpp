#include "TestHarness.hpp"

#include "engine/ParticleSystem.hpp"
#include "engine/GameplayPresentation.hpp"
#include "engine/ParticleConfig.hpp"
#include "engine/Profiler.hpp"
#include "engine/TileTypes.hpp"
#include "engine/TurretParticleEffect.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>

namespace {

using namespace sokoban;

bool near(float left, float right)
{
    return std::abs(left - right) < 0.0001f;
}

ParticleEffectDefinition fixedEffect()
{
    return {
        .textures = { RenderTexture { 2 }, RenderTexture { 3 } },
        .color = { 0.72f, 0.97f, 1.0f, 0.8f },
        .emissiveStrength = 1.7f,
        .particleCount = 4,
        .lifetimeSeconds = { 0.5f, 0.5f },
        .initialSize = { 0.4f, 0.4f },
        .finalSize = { 0.8f, 0.8f },
        .minimumVelocity = { 0.0f, 0.0f, 0.5f },
        .maximumVelocity = { 0.0f, 0.0f, 0.5f },
        .drawOnTop = true,
    };
}

void testBurstSimulationAndRenderData()
{
    ParticleSystem particles(7);
    particles.emit({ 2.5f, 3.5f, 1.0f }, fixedEffect());
    CHECK(particles.activeParticleCount() == 4);

    RenderFrameData frame;
    particles.appendRenderData(frame);
    CHECK(frame.particles.size() == 4);
    for (const RenderFrameData::Particle& particle : frame.particles) {
        CHECK(near(particle.position.x, 2.5f));
        CHECK(near(particle.position.y, 3.5f));
        CHECK(near(particle.position.z, 1.0f));
        CHECK(near(particle.size.x, 0.4f));
        CHECK(near(particle.color.w, 0.8f));
        CHECK(near(particle.emissiveStrength, 1.7f));
        CHECK(particle.drawOnTop);
        CHECK(particle.texture == RenderTexture { 2 } ||
            particle.texture == RenderTexture { 3 });
    }

    particles.update(0.25f);
    frame.particles.clear();
    particles.appendRenderData(frame);
    CHECK(frame.particles.size() == 4);
    for (const RenderFrameData::Particle& particle : frame.particles) {
        CHECK(near(particle.position.z, 1.125f));
        CHECK(near(particle.size.x, 0.6f));
        CHECK(near(particle.color.w, 0.4f));
    }

    particles.update(0.25f);
    CHECK(particles.activeParticleCount() == 0);
}

void testFrameEmissionMetricsIncludeDelayedAndTrailSamples()
{
    TEST("effect counters cover accepted frame emissions independently of update calls");
    ParticleSystem particles(7);
    auto generic = fixedEffect();
    generic.lifetimeSeconds = { 2.0f, 2.0f };
    auto smoke = generic;
    smoke.category = ParticleEffectCategory::Smoke;
    particles.beginMetricsFrame();
    particles.emit({}, generic);
    particles.emit({}, smoke, 0.5f);
    particles.emitTrail({}, { 1.0f, 0.0f, 0.0f },
        { .particle = smoke, .spacing = 0.5f, .speed = 1.0f });
    particles.emitRibbon({}, { 1.0f, 0.0f, 0.0f },
        { .texture = RenderTexture { 2 }, .lifetimeSeconds = 2.0f, .fullLength = true });
    particles.emit({}, {});
    auto noParticles = smoke;
    noParticles.particleCount = 0;
    particles.emit({}, noParticles);
    particles.emitRibbon({}, {}, {});
    const auto metrics = particles.metrics();
    CHECK(metrics.activeParticles == 11);
    CHECK(metrics.activeRibbons == 1);
    CHECK(metrics.emittedParticles == 11);
    CHECK(metrics.emittedSmokeParticles == 7);
    CHECK(metrics.emittedRibbons == 1);
    particles.update(0.25f);
    particles.update(0.25f);
    CHECK(particles.metrics().emittedParticles == 11);
    CHECK(particles.metrics().emittedSmokeParticles == 7);
    particles.beginMetricsFrame();
    CHECK(particles.metrics().activeParticles == 11);
    CHECK(particles.metrics().activeRibbons == 1);
    CHECK(particles.metrics().emittedParticles == 0);
    CHECK(particles.metrics().emittedSmokeParticles == 0);
    CHECK(particles.metrics().emittedRibbons == 0);
    particles.update(3.0f);
    CHECK(particles.metrics().activeParticles == 0);
    CHECK(particles.metrics().activeRibbons == 0);
    particles.emit({}, smoke);
    particles.reset();
    CHECK(particles.metrics().activeParticles == 0);
    CHECK(particles.metrics().emittedSmokeParticles == 0);
}

void testEmptyEffectsAndReset()
{
    ParticleSystem particles(3);
    ParticleEffectDefinition empty;
    empty.particleCount = 5;
    particles.emit({}, empty);
    CHECK(particles.activeParticleCount() == 0);

    particles.emit({}, fixedEffect());
    CHECK(particles.activeParticleCount() == 4);
    particles.update(-1.0f);
    CHECK(particles.activeParticleCount() == 4);
    particles.reset();
    CHECK(particles.activeParticleCount() == 0);
}

void testDelayedParticlesDoNotAgeOrMoveBeforeTheyAppear()
{
    TEST("delayedParticlesDoNotAgeOrMoveBeforeTheyAppear");
    ParticleSystem particles(11);
    particles.emit({ 1.0f, 2.0f, 1.0f }, fixedEffect(), 0.25f);

    particles.update(0.125f);
    RenderFrameData frame;
    particles.appendRenderData(frame);
    CHECK(frame.particles.empty());

    particles.update(0.25f);
    particles.appendRenderData(frame);
    CHECK(frame.particles.size() == 4);
    for (const RenderFrameData::Particle& particle : frame.particles) {
        // Only the 0.125 seconds after the delay contributes movement.
        CHECK(near(particle.position.z, 1.0625f));
    }
}

void testTrailSamplesAppearAlongTheLineAtProjectileSpeed()
{
    TEST("trailSamplesAppearAlongTheLineAtProjectileSpeed");
    ParticleSystem particles(13);
    ParticleTrailDefinition trail {
        .particle = fixedEffect(),
        .spacing = 0.25f,
        .speed = 10.0f,
    };
    trail.particle.initialSize = { 1.0f, 1.0f };
    trail.particle.finalSize = { 1.0f, 1.0f };
    trail.particle.initialSizeScale = { 0.35f, 0.12f };
    trail.particle.finalSizeScale = { 0.35f, 0.02f };
    particles.emitTrail(
        { 0.0f, 0.0f, 0.0f },
        { 1.0f, 0.0f, 0.0f },
        trail);
    CHECK(particles.activeParticleCount() == 5);

    RenderFrameData frame;
    particles.appendRenderData(frame);
    CHECK(frame.particles.size() == 1);
    CHECK(near(frame.particles.front().position.x, 0.0f));
    CHECK(near(frame.particles.front().size.x, 0.35f));
    CHECK(near(frame.particles.front().size.y, 0.12f));
    CHECK((frame.particles.front().billboardAlignment ==
        Vec3 { 1.0f, 0.0f, 0.0f }));

    particles.update(0.11f);
    frame.particles.clear();
    particles.appendRenderData(frame);
    CHECK(frame.particles.size() == 5);
    CHECK(near(frame.particles.back().position.x, 1.0f));
    CHECK(near(frame.particles.front().size.x, 0.35f));
    CHECK(frame.particles.front().size.y < frame.particles.back().size.y);
    CHECK(frame.particles.front().color.w < frame.particles.back().color.w);
}

TurretParticleEffects flameEffects()
{
    return { .glowTexture = RenderTexture { 14 } };
}

void testFlamesOnlyAcquireOrganicTargets()
{
    TEST("flames acquire organic targets while other units occlude without drawing fire");
    const Puzzle puzzle = Puzzle::loadFromLayers({ { "........", "........" },
        { "e   R   ", " C      " } }, "organic flame targets");
    const auto initial = rules::initialState(puzzle);
    for (const auto& definition : tileTypeDefinitionTable) {
        if (!tileTypeIsMovableObject(definition.type)) continue;
        auto state = initial;
        state.movables[1].type = definition.type;
        // A character behind the item cannot make an ineligible blocker a target.
        state.players[0].cell = { 6, 0, 1 };
        TurretFlameSystem flames;
        flames.update(puzzle, state, 0.0f);
        flames.update(puzzle, state, 0.08f);
        RenderFrameData frame;
        flames.appendRenderData(frame, flameEffects());
        // A mirror turns the fire or stops it, also one in crystal.
        if (tileTypeIsOrganic(definition.type) && !tileTypeIsMirror(definition.type)) {
            CHECK(std::ranges::any_of(frame.flameVolumes, [](const auto& volume) {
                return near(volume.end.x, 4.5f) && volume.impactEnd;
            }));
        } else {
            CHECK(frame.flameVolumes.empty());
            CHECK(frame.particles.empty());
            CHECK(flames.metrics().activeFlameJets == 0);
        }
    }
    for (const bool enemy : { false, true }) {
        auto state = initial;
        state.movables[1].dead = true;
        if (enemy) {
            state.enemies.push_back({ .id = 99, .cell = { 4, 0, 1 } });
        } else {
            state.players[0].cell = { 4, 0, 1 };
        }
        TurretFlameSystem flames;
        flames.update(puzzle, state, 0.0f);
        flames.update(puzzle, state, 0.08f);
        RenderFrameData frame;
        flames.appendRenderData(frame, flameEffects());
        CHECK(std::ranges::any_of(frame.flameVolumes, [](const auto& volume) {
            return near(volume.end.x, 4.5f) && volume.impactEnd;
        }));
    }
}

void testFlameMetricsCountOwnedRenderPrimitives()
{
    TEST("flame metrics distinguish retained jets and appended source geometry");
    const Puzzle puzzle = Puzzle::loadFromLayers({ { ".......", "......." },
        { "e    \x01 ", " C     " } }, "flame metrics");
    auto state = rules::initialState(puzzle);
    TurretFlameSystem flames;
    flames.beginMetricsFrame();
    flames.update(puzzle, state, 0.0f);
    flames.update(puzzle, state, 0.08f);
    RenderFrameData frame;
    frame.particles.push_back({});
    frame.flameVolumes.push_back({});
    flames.appendRenderData(frame, flameEffects());
    const auto metrics = flames.metrics();
    CHECK(metrics.activeFlameJets == 1);
    CHECK(metrics.renderedFlameVolumes == 1);
    CHECK(metrics.renderedFlameParticles == frame.particles.size() - 1);
    CHECK(metrics.renderedFlameParticles > 0);
    CHECK(metrics.emittedParticles == 0);
    CHECK(metrics.emittedSmokeParticles == 0);
    ParticleSystem particles(7);
    particles.emit({}, fixedEffect());
    const auto combined = combineEffectMetrics(particles.metrics(), metrics);
    CHECK(combined.activeParticles == 4);
    CHECK(combined.emittedParticles == 4);
    CHECK(combined.activeFlameJets == 1);
    CHECK(combined.renderedFlameVolumes == 1);
    flames.beginMetricsFrame();
    CHECK(flames.metrics().activeFlameJets == 1);
    CHECK(flames.metrics().renderedFlameVolumes == 0);
    CHECK(flames.metrics().renderedFlameParticles == 0);
    flames.appendRenderData(frame, flameEffects());
    flames.appendRenderData(frame, flameEffects());
    CHECK(flames.metrics().renderedFlameVolumes == 2);
    CHECK(flames.metrics().renderedFlameParticles == metrics.renderedFlameParticles * 2);
    state.movables[0].dead = true;
    flames.beginMetricsFrame();
    flames.update(puzzle, state, 0.0f);
    flames.appendRenderData(frame, flameEffects());
    CHECK(flames.metrics().activeFlameJets == 0);
    CHECK(flames.metrics().renderedFlameVolumes == 0);
    CHECK(flames.metrics().renderedFlameParticles == 0);
    flames.reset();
    CHECK(flames.metrics().activeFlameJets == 0);
}

void testOpenSkyFlameRaysTerminateAndFindOffboardCharacters()
{
    TEST("open sky flame rays end without a target and reach protected offboard characters");
    const Puzzle puzzle = Puzzle::loadFromLayers({ { "....", "...." },
        { "e   ", " C  " } }, "open sky flame bounds");
    const auto initial = rules::initialState(puzzle);
    for (const auto source : { GridPosition3 { 0, 0, 1 },
             GridPosition3 { -5, -3, 1 }, GridPosition3 { 7, 4, 1 } }) {
        for (uint8_t turn = 0; turn < 4; ++turn) {
            auto state = initial;
            state.movables[0].cell = source;
            state.movables[0].quarterTurns = turn;
            state.players[0].dead = true;
            TurretFlameSystem flames;
            flames.update(puzzle, state, 0.0f);
            flames.update(puzzle, state, 0.08f);
            RenderFrameData empty;
            flames.appendRenderData(empty, flameEffects());
            CHECK(empty.flameVolumes.empty());
            CHECK(empty.particles.empty());

            const auto direction = *rules::turretDirection(state.movables[0]);
            const auto offset = rules::directionOffset(direction);
            state.players[0].dead = false;
            state.players[0].character = CharacterType::Cleric;
            state.players[0].cell = { source.x + offset.x * 12,
                source.y + offset.y * 12, source.z };
            flames.update(puzzle, state, 0.0f);
            flames.update(puzzle, state, 0.08f);
            RenderFrameData targeted;
            flames.appendRenderData(targeted, flameEffects());
            CHECK(targeted.flameVolumes.size() == 1);
            if (!targeted.flameVolumes.empty()) {
                const auto cell = state.players[0].cell;
                const Vec3 center { static_cast<float>(cell.x) + 0.5f,
                    static_cast<float>(cell.y) + 0.5f,
                    static_cast<float>(cell.z) + config::turretTargetElevation };
                CHECK(length(targeted.flameVolumes.front().end - center) < 0.0001f);
                CHECK(targeted.flameVolumes.front().impactEnd);
            }
        }
    }
}

void testEffectCpuScopeCoverage()
{
#if SOKOBAN_ENABLE_DEBUG_UI
    TEST("CPU traces distinguish flame update and render assembly from particle simulation");
    auto& profiler = CpuProfiler::instance();
    const bool wasEnabled = profiler.enabled();
    const bool wasPaused = profiler.paused();
    profiler.setEnabled(true);
    profiler.setPaused(false);
    profiler.beginFrame(900001);
    {
        ParticleSystem particles(7);
        particles.emit({}, fixedEffect());
        particles.update(0.01f);
        RenderFrameData frame;
        particles.appendRenderData(frame);
        TurretFlameSystem flames;
        flames.update({}, {}, 0.01f);
        flames.appendRenderData(frame, flameEffects());
    }
    profiler.endFrame();
    const auto frame = profiler.latestFrame();
    for (const auto name : { "Effects.Emit particle burst", "Effects.Particle update",
             "Effects.Particle render data", "Effects.Flame update", "Effects.Flame render data" }) {
        CHECK(std::ranges::any_of(frame.events,
            [&](const auto& event) { return event.name == name && event.durationMilliseconds >= 0.0; }));
    }
    profiler.setPaused(wasPaused);
    profiler.setEnabled(wasEnabled);
#endif
}

void testFlameGrowsThenStaysActiveAndFlickersUntilSightlineClears()
{
    TEST("flame grows in the existing laser time and burns while a target remains");
    const Puzzle puzzle = Puzzle::loadFromLayers({ { ".......", "......." },
        { "e    \x01 ", " C     " } }, "flamethrower");
    auto state = rules::initialState(puzzle);
    TurretFlameSystem flames;
    RenderFrameData frame;
    const auto render = [&] {
        frame.particles.clear();
        frame.flameVolumes.clear();
        flames.appendRenderData(frame, flameEffects());
    };
    flames.update(puzzle, state, 0.0f);
    render();
    CHECK(frame.flameVolumes.empty());
    flames.update(puzzle, state, 0.04f);
    render();
    CHECK(!frame.flameVolumes.empty());
    CHECK(std::ranges::all_of(frame.flameVolumes, [](const auto& volume) {
        return volume.end.x < 3.4f && !volume.impactEnd;
    }));
    flames.update(puzzle, state, 0.04f);
    render();
    CHECK(std::ranges::any_of(frame.flameVolumes, [](const auto& volume) {
        return volume.impactEnd && near(volume.end.x, 5.5f) &&
            near(volume.end.z, 1.0f + config::turretTargetElevation);
    }));
    const auto particleCount = frame.particles.size();
    CHECK(frame.flameVolumes.size() == 1);
    const auto firstFlow = frame.flameVolumes.front().flow;
    flames.update(puzzle, state, 10.0f);
    render();
    CHECK(frame.particles.size() == particleCount);
    CHECK(frame.flameVolumes.front().flow != firstFlow);
    CHECK(frame.flameVolumes.front().flow.timeSeconds > 10.0f);
    CHECK(!frame.flameVolumes.front().drawOnTop);
    // Clear the crystal without moving the turret. Empty space is not a target.
    state.movables[1].cell = { 5, 1, 1 };
    flames.update(puzzle, state, 0.01f);
    render();
    CHECK(frame.flameVolumes.empty());
    // Reacquiring the crystal starts at the nozzle again.
    state.movables[1].cell = { 2, 0, 1 };
    flames.update(puzzle, state, 0.0f);
    render();
    CHECK(frame.flameVolumes.empty());
    flames.update(puzzle, state, 0.08f);
    render();
    CHECK(!frame.flameVolumes.empty());
    CHECK(std::ranges::all_of(frame.flameVolumes, [](const auto& volume) {
        return volume.end.x <= 2.5f;
    }));
    state.movables[0].dead = true;
    flames.update(puzzle, state, 0.0f);
    render();
    CHECK(frame.flameVolumes.empty());
}

void testFlameReachesProtectedHeroesBeyondEveryBoardEdge()
{
    TEST("flames reach protected heroes beyond each board edge and stop when the ray misses");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = { { ".....", ".....", ".....", ".....", "....." },
            { "     ", "     ", "  eKC", "     ", "     " } },
        .character = CharacterType::Cleric,
    }, "exterior flame targets");
    for (const auto direction : { MoveDirection::Up, MoveDirection::Down,
             MoveDirection::Left, MoveDirection::Right }) {
        auto state = rules::initialState(puzzle);
        const auto origin = state.movables[0].cell;
        while (rules::turretDirection(state.movables[0]) != direction) {
            ++state.movables[0].quarterTurns;
        }
        state.players[0].cell = rules::movementTarget(origin, direction, 12);
        state.players[1].cell = rules::movementTarget(origin, direction, 13);
        CHECK(!puzzle.inBounds(state.players[0].cell));
        CHECK(!puzzle.inBounds(state.players[1].cell));
        const auto protection = rules::clericGravityProtection(puzzle, state);
        CHECK(protection[0]);
        CHECK(protection[1]);

        TurretFlameSystem flames;
        flames.update(puzzle, state, 0.0f);
        flames.update(puzzle, state, 0.08f);
        RenderFrameData frame;
        flames.appendRenderData(frame, flameEffects());
        CHECK(frame.flameVolumes.size() == 1);
        if (!frame.flameVolumes.empty()) {
            const Vec3 target { static_cast<float>(state.players[0].cell.x) + 0.5f,
                static_cast<float>(state.players[0].cell.y) + 0.5f,
                1.0f + config::turretTargetElevation };
            CHECK(length(frame.flameVolumes.front().end - target) < 0.0001f);
            CHECK(frame.flameVolumes.front().impactEnd);
        }

        // With no hit, tracing must still finish in the surrounding air.
        for (auto& player : state.players) {
            player.cell = rules::movementTarget(player.cell, rules::rotateDirection(direction, 1));
        }
        flames.update(puzzle, state, 0.01f);
        frame.particles.clear();
        frame.flameVolumes.clear();
        flames.appendRenderData(frame, flameEffects());
        CHECK(frame.flameVolumes.empty());
        CHECK(frame.particles.empty());
        CHECK(flames.metrics().activeFlameJets == 0);
    }
}

void testFlameStopsAtWallAndRestartsAfterRotation()
{
    TEST("flame stops at the first wall and follows turret orientation");
    const Puzzle puzzle = Puzzle::loadFromLayers({ { ".......", ".......", "......." },
        { "e .  \x01 ", " C     ", "       " } }, "flame wall");
    auto state = rules::initialState(puzzle);
    TurretFlameSystem flames;
    flames.update(puzzle, state, 0.0f);
    flames.update(puzzle, state, 0.08f);
    RenderFrameData frame;
    flames.appendRenderData(frame, flameEffects());
    CHECK(frame.flameVolumes.empty());
    CHECK(frame.particles.empty());
    state.movables[0].quarterTurns = 1; // Turns away from the wall.
    flames.update(puzzle, state, 0.1f);
    frame.particles.clear();
    frame.flameVolumes.clear();
    flames.appendRenderData(frame, flameEffects());
    CHECK(frame.flameVolumes.empty());
    flames.reset();
    flames.appendRenderData(frame, flameEffects());
    CHECK(frame.flameVolumes.empty());
}

void testFlameStartsBetweenTheRenderedBarrelsInEveryDirection()
{
    TEST("flame follows the barrel midpoint through rendered scale, rotation and recoil");
    const MoveDirection directions[] { MoveDirection::Down, MoveDirection::Left,
        MoveDirection::Up, MoveDirection::Right };
    for (uint32_t turn = 0; turn < 4; ++turn) {
        for (const float scale : { 0.6f, 0.9f, 1.3f }) {
            const auto offset = rules::directionOffset(directions[turn]);
            TurretFlameSystem flames;
            flames.triggerShot({ .turret = { .kind = EntityKind::Movable, .id = 42 },
                .turretCell = { 2, 3, 1 },
                .targetCell = { 2 + offset.x * 4, 3 + offset.y * 4, 1 },
                .direction = directions[turn] }, 0.0f);
            flames.update(Puzzle {}, {}, 0.08f);
            RenderFrameData frame;
            // The rendered center includes a recoil offset and a raised base.
            frame.tiles.push_back({ .position = { 2.62f - scale * 0.5f, 3.48f - scale * 0.5f },
                .size = { scale, scale }, .baseElevation = 1.2f, .height = scale,
                .renderableId = 42, .modelRotationQuarterTurns = turn });
            flames.appendRenderData(frame, flameEffects());
            CHECK(frame.flameVolumes.size() == 1);
            if (frame.flameVolumes.empty()) {
                continue;
            }
            const Vec3 start = frame.flameVolumes.front().start;
            // Measured from the front rims of the two authored barrels.
            const float forward = 0.4979431f * scale;
            const float lateral = 0.0001996f * scale;
            const Vec3 expected {
                2.62f + static_cast<float>(offset.x) * forward + static_cast<float>(offset.y) * lateral,
                3.48f + static_cast<float>(offset.y) * forward - static_cast<float>(offset.x) * lateral,
                1.2f + 0.8496013f * scale,
            };
            CHECK(length(start - expected) < 0.0001f);
            CHECK(std::ranges::any_of(frame.particles, [&](const auto& particle) {
                return particle.texture == RenderTexture { 14 } &&
                    length(particle.position - expected) < 0.0001f;
            }));
        }
    }
}

void testFlameFrontTraversesPortalSegmentsInOrderAndLethalShotsExpire()
{
    TEST("flame reaches successive portal segments before a lethal volley expires");
    TurretFlameSystem flames;
    flames.triggerShot({ .turret = { .kind = EntityKind::Movable, .id = 42 },
        .turretCell = { 0, 0, 1 }, .targetCell = { 8, 3, 1 },
        .direction = MoveDirection::Right,
        .beamSegments = {
            { .from = { 0, 0, 1 }, .to = { 3, 0, 1 }, .toEdge = { 1, 0 } },
            { .from = { 6, 3, 1 }, .to = { 8, 3, 1 }, .fromEdge = { -1, 0 } },
        } }, 0.0f);
    const Puzzle empty;
    flames.update(empty, {}, 0.02f);
    RenderFrameData frame;
    flames.appendRenderData(frame, flameEffects());
    CHECK(frame.flameVolumes.size() == 1);
    CHECK(std::ranges::all_of(frame.flameVolumes, [](const auto& volume) {
        return volume.start.y < 1.0f && volume.end.y < 1.0f && !volume.impactEnd;
    }));
    flames.update(empty, {}, 0.06f);
    frame.particles.clear();
    frame.flameVolumes.clear();
    flames.appendRenderData(frame, flameEffects());
    CHECK(frame.flameVolumes.size() == 2);
    CHECK(std::ranges::any_of(frame.flameVolumes, [](const auto& volume) {
        return volume.start.y > 3.0f && volume.end.y > 3.0f && volume.impactEnd;
    }));
    CHECK(std::ranges::any_of(frame.particles, [](const auto& particle) {
        return particle.flameWisp && particle.position.y > 3.0f;
    })); // Contact wisps, with no detached endpoint glow.
    flames.update(empty, {}, 0.1f);
    frame.particles.clear();
    frame.flameVolumes.clear();
    flames.appendRenderData(frame, flameEffects());
    CHECK(frame.flameVolumes.empty());
}

void testFlameContactUsesRenderedMuzzleAndTargetTransforms()
{
    TEST("flame connects the rendered muzzle to the target center through scale and motion");
    const Puzzle puzzle = Puzzle::loadFromLayers({ { "........", "........" },
        { "e   \x01   ", " C      " } }, "rendered flame contact");
    const auto state = rules::initialState(puzzle);
    TurretFlameSystem flames;
    flames.update(puzzle, state, 0.0f);
    flames.update(puzzle, state, 0.08f);
    RenderFrameData frame;
    frame.tiles.push_back({ .cell = state.movables[0].cell,
        .position = { 0.1f, 0.1f }, .size = { 0.8f, 0.8f },
        .baseElevation = 1.1f, .height = 0.8f,
        .renderableId = state.movables[0].id, .modelRotationQuarterTurns = 3 });
    frame.tiles.push_back({ .cell = state.movables[1].cell,
        .position = { 4.05f, 0.05f }, .size = { 0.9f, 0.9f },
        .baseElevation = 1.0f, .height = 0.9f,
        .renderableId = state.movables[1].id });
    const auto render = [&] {
        frame.particles.clear();
        frame.flameVolumes.clear();
        flames.appendRenderData(frame, flameEffects());
        CHECK(frame.flameVolumes.size() == 1);
    };
    const auto targetCenter = [&] {
        const auto& tile = frame.tiles[1];
        return Vec3 { tile.position.x + tile.size.x * 0.5f,
            tile.position.y + tile.size.y * 0.5f,
            tile.baseElevation + tile.height * config::turretTargetElevation };
    };
    render();
    if (frame.flameVolumes.empty()) return;
    const auto first = frame.flameVolumes.front();
    CHECK(near(first.start.z, 1.1f + 0.8f * 0.8496013f));
    CHECK(length(first.end - targetCenter()) < 0.0001f);

    // Rendering can move ahead of the gameplay cells. Contact follows the
    // actual tile transform immediately, even without another flame update.
    frame.tiles[1].position.x += 0.35f;
    frame.tiles[1].position.y += 0.12f;
    frame.tiles[1].baseElevation += 0.07f;
    render();
    if (frame.flameVolumes.empty()) return;
    const auto moved = frame.flameVolumes.front();
    CHECK(near(moved.end.x - first.end.x, 0.35f));
    CHECK(near(moved.end.y - first.end.y, 0.12f));
    CHECK(near(moved.end.z - first.end.z, 0.07f));
    CHECK(length(moved.end - targetCenter()) < 0.0001f);

    // Enlarge around the same horizontal center: contact follows the scaled
    // torso height while its horizontal aim remains centered.
    frame.tiles[1].position = { 4.25f, 0.02f };
    frame.tiles[1].size = { 1.2f, 1.2f };
    frame.tiles[1].height = 1.2f;
    render();
    if (frame.flameVolumes.empty()) return;
    const auto scaled = frame.flameVolumes.front();
    CHECK(near(scaled.end.x, moved.end.x));
    CHECK(near(scaled.end.y, moved.end.y));
    CHECK(scaled.end.z > moved.end.z);
    CHECK(length(scaled.end - targetCenter()) < 0.0001f);
}

void testContactWispsAndSparksStartOnArrivalAndRemainBounded()
{
    TEST("contact wisps and sparks appear on arrival without an endpoint glow or particle buildup");
    const Puzzle puzzle = Puzzle::loadFromLayers({ { "........", "........" },
        { "e   \x01   ", " C      " } }, "flame contact particles");
    const auto state = rules::initialState(puzzle);
    const TurretParticleEffects effects {
        .glowTexture = RenderTexture { 14 }, .sparkTexture = RenderTexture { 15 },
    };
    TurretFlameSystem flames;
    RenderFrameData frame;
    const auto render = [&] {
        frame.particles.clear();
        frame.flameVolumes.clear();
        flames.appendRenderData(frame, effects);
    };
    const auto wisps = [&] {
        return std::ranges::count_if(frame.particles, [](const auto& particle) {
            return particle.flameWisp.has_value();
        });
    };
    const auto sparks = [&] {
        return std::ranges::count(frame.particles, effects.sparkTexture,
            &RenderFrameData::Particle::texture);
    };
    const auto checkMuzzleGlow = [&] {
        CHECK(std::ranges::count(frame.particles, 2,
            &RenderFrameData::Particle::drawOrder) == 1);
        if (frame.flameVolumes.empty()) return;
        CHECK(std::ranges::all_of(frame.particles, [&](const auto& particle) {
            return particle.drawOrder != 2 ||
                (particle.texture == effects.glowTexture &&
                    length(particle.position - frame.flameVolumes.front().start) < 0.0001f);
        }));
    };
    flames.update(puzzle, state, 0.0f);
    flames.update(puzzle, state, 0.04f);
    render();
    CHECK(frame.flameVolumes.size() == 1);
    CHECK(wisps() == 0);
    CHECK(sparks() == 0);
    checkMuzzleGlow();

    flames.update(puzzle, state, 0.04f);
    render();
    CHECK(wisps() > 0);
    CHECK(sparks() > 0);
    checkMuzzleGlow();
    const auto arrivedWisps = wisps();
    const auto arrivedSparks = sparks();
    const auto arrivedParticles = frame.particles.size();
    for (const float elapsed : { 10.0f, 60.0f, 600.0f }) {
        flames.update(puzzle, state, elapsed);
        render();
        CHECK(frame.flameVolumes.size() == 1);
        CHECK(frame.particles.size() == arrivedParticles);
        CHECK(wisps() == arrivedWisps);
        CHECK(sparks() == arrivedSparks);
        checkMuzzleGlow();
        CHECK(std::ranges::all_of(frame.particles, [](const auto& particle) {
            const auto finite = [](Vec3 point) {
                return std::isfinite(point.x) && std::isfinite(point.y) && std::isfinite(point.z);
            };
            return finite(particle.position) && particle.size.x > 0.0f &&
                particle.size.y > 0.0f && !particle.drawOnTop &&
                (!particle.flameWisp || (particle.flameStream &&
                    finite(particle.flameWisp->control) && finite(particle.flameWisp->end)));
        }));
    }
}

GameplaySession::Action flameMotion(const GameState& state, EntityTarget target,
    Vec3 from, Vec3 to)
{
    return { .before = state, .after = state, .durationSeconds = 1.0f,
        .presentation = { .durationSeconds = 1.0f,
            .motions = { { .target = target, .from = from, .to = to,
                .durationSeconds = 1.0f } } } };
}

void testFlameRayBoundsIncludeInterpolatedOffboardTargets()
{
    TEST("flame ray bounds include rendered targets beyond their authoritative offboard cells");
    const Puzzle puzzle = Puzzle::loadFromLayers({ { "....", "...." },
        { "e   ", " C  " } }, "interpolated offboard flame bounds");
    auto state = rules::initialState(puzzle);
    state.players[0].character = CharacterType::Cleric;
    state.players[0].cell = { 6, 0, 1 };
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    const auto action = flameMotion(state, { EntityKind::Player, state.players[0].id },
        { 6.0f, 0.0f, 1.0f }, { 12.0f, 0.0f, 1.0f });
    presentation.beginAction(action, state);
    presentation.seekAction(action, 0.9f);
    TurretFlameSystem flames;
    flames.update(puzzle, state, 0.0f, &presentation);
    flames.update(puzzle, state, 0.08f, &presentation);
    RenderFrameData frame;
    flames.appendRenderData(frame, flameEffects());
    CHECK(frame.flameVolumes.size() == 1);
    if (!frame.flameVolumes.empty()) {
        const Vec3 center = presentation.players()[0].motion.renderPosition +
            Vec3 { 0.5f, 0.5f, config::turretTargetElevation };
        CHECK(center.x > 7.0f);
        CHECK(length(frame.flameVolumes.front().end - center) < 0.0001f);
        CHECK(frame.flameVolumes.front().impactEnd);
    }
}

void testFlameTracksAnInterpolatedTargetDuringAShotHold()
{
    TEST("flame follows a moving target every frame without replaying its startup");
    const Puzzle puzzle = Puzzle::loadFromLayers({ { "........", "........" },
        { "e   \x01   ", " C      " } }, "moving flame target");
    const auto state = rules::initialState(puzzle);
    const auto& turret = state.movables[0];
    const auto& crystal = state.movables[1];
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    TurretFlameSystem flames;
    flames.update(puzzle, state, 0.0f, &presentation);
    flames.update(puzzle, state, 0.08f, &presentation);
    const auto action = flameMotion(state, { EntityKind::Movable, crystal.id },
        { 4.0f, 0.0f, 1.0f }, { 5.0f, 0.0f, 1.0f });
    presentation.beginAction(action, state);
    // Retaining a lethal volley may not freeze a still visible moving target.
    flames.triggerShot({ .turret = { EntityKind::Movable, turret.id },
        .target = { EntityKind::Movable, crystal.id }, .turretCell = turret.cell,
        .targetCell = crystal.cell, .direction = MoveDirection::Right }, 0.08f);
    for (const float sample : { 0.25f, 0.70f }) {
        presentation.seekAction(action, sample);
        flames.update(puzzle, state, 0.01f, &presentation);
        RenderFrameData frame;
        flames.appendRenderData(frame, flameEffects());
        CHECK(frame.flameVolumes.size() == 1);
        if (frame.flameVolumes.empty()) continue;
        const auto& volume = frame.flameVolumes.front();
        const Vec3 center = presentation.movables()[1].renderPosition +
            Vec3 { 0.5f, 0.5f, config::turretTargetElevation };
        CHECK(length(volume.end - center) < 0.0001f);
        CHECK(volume.impactEnd);
        CHECK(volume.flow.timeSeconds > 0.08f);
    }
}

void testNonOrganicBlockerCrossingRenderedPathStopsTheFlame()
{
    TEST("an interpolated nonorganic blocker immediately stops a mature flame");
    const Puzzle puzzle = Puzzle::loadFromLayers({ { "........", "........", "........" },
        { "e     \x01 ", "   R    ", " C      " } }, "crossing flame target");
    const auto state = rules::initialState(puzzle);
    const auto& crossing = state.movables[2];
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    TurretFlameSystem flames;
    flames.update(puzzle, state, 0.0f, &presentation);
    flames.update(puzzle, state, 0.08f, &presentation);
    const auto action = flameMotion(state, { EntityKind::Movable, crossing.id },
        { 3.0f, 1.0f, 1.0f }, { 3.0f, 0.0f, 1.0f });
    presentation.beginAction(action, state);
    presentation.seekAction(action, 0.8f);
    flames.update(puzzle, state, 0.01f, &presentation);
    RenderFrameData frame;
    flames.appendRenderData(frame, flameEffects());
    CHECK(frame.flameVolumes.empty());
    CHECK(frame.particles.empty());
    // Seeking the same track back out of the ray reacquires the farther
    // crystal. A new jet starts at the nozzle and grows to that target.
    presentation.seekAction(action, 0.0f);
    flames.update(puzzle, state, 0.01f, &presentation);
    frame.particles.clear();
    frame.flameVolumes.clear();
    flames.appendRenderData(frame, flameEffects());
    CHECK(frame.flameVolumes.empty());
    flames.update(puzzle, state, 0.08f, &presentation);
    frame.particles.clear();
    frame.flameVolumes.clear();
    flames.appendRenderData(frame, flameEffects());
    CHECK(frame.flameVolumes.size() == 1);
    if (!frame.flameVolumes.empty()) {
        CHECK(near(frame.flameVolumes.front().end.x, 6.5f));
        CHECK(frame.flameVolumes.front().impactEnd);
    }
}

void testShotHoldRetainsOnlyRemovedTargets()
{
    TEST("shot hold retains a removed target but clears when a living target leaves");
    const Puzzle puzzle = Puzzle::loadFromLayers({ { "........", "........" },
        { "e   \x01   ", " C      " } }, "held flame target");
    auto state = rules::initialState(puzzle);
    const auto shot = rules::TurretShot {
        .turret = { EntityKind::Movable, state.movables[0].id },
        .target = { EntityKind::Movable, state.movables[1].id },
        .turretCell = state.movables[0].cell, .targetCell = state.movables[1].cell,
        .direction = MoveDirection::Right,
    };
    TurretFlameSystem flames;
    flames.update(puzzle, state, 0.0f);
    flames.update(puzzle, state, 0.08f);
    flames.triggerShot(shot, 0.08f);
    state.movables[1].cell.y = 1;
    flames.update(puzzle, state, 0.01f);
    RenderFrameData frame;
    flames.appendRenderData(frame, flameEffects());
    CHECK(frame.flameVolumes.empty());

    state.movables[1].cell.y = 0;
    flames.update(puzzle, state, 0.0f);
    flames.update(puzzle, state, 0.08f);
    flames.triggerShot(shot, 0.08f);
    state.movables[1].dead = true;
    flames.update(puzzle, state, 0.01f);
    // The source can still animate after its target disappears. Keep the
    // retained impact at the last target center while tracking this muzzle.
    frame.tiles.push_back({ .cell = state.movables[0].cell,
        .position = { 0.1f, 0.1f }, .size = { 0.8f, 0.8f },
        .baseElevation = 1.1f, .height = 0.8f,
        .renderableId = state.movables[0].id, .modelRotationQuarterTurns = 3 });
    flames.appendRenderData(frame, flameEffects());
    CHECK(frame.flameVolumes.size() == 1);
    if (!frame.flameVolumes.empty()) {
        CHECK(length(frame.flameVolumes.front().end -
            Vec3 { 4.5f, 0.5f, 1.0f + config::turretTargetElevation }) < 0.0001f);
        CHECK(near(frame.flameVolumes.front().start.z, 1.1f + 0.8f * 0.8496013f));
        CHECK(frame.flameVolumes.front().impactEnd);
    }
    flames.update(puzzle, state, 0.30f);
    frame.particles.clear();
    frame.flameVolumes.clear();
    flames.appendRenderData(frame, flameEffects());
    CHECK(frame.flameVolumes.empty());
}

void testMovingTurretKeepsItsFlameAttachedBeforeArrival()
{
    TEST("a moving turret keeps firing from its interpolated muzzle");
    const Puzzle puzzle = Puzzle::loadFromLayers({ { "........", "........" },
        { "e     \x01 ", " C      " } }, "moving flame source");
    const auto state = rules::initialState(puzzle);
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    TurretFlameSystem flames;
    flames.update(puzzle, state, 0.0f, &presentation);
    flames.update(puzzle, state, 0.08f, &presentation);
    const auto action = flameMotion(state, { EntityKind::Movable, state.movables[0].id },
        { 0.0f, 0.0f, 1.0f }, { 1.0f, 0.0f, 1.0f });
    presentation.beginAction(action, state);
    for (const float sample : { 0.3f, 0.7f }) {
        presentation.seekAction(action, sample);
        CHECK(presentation.movables()[0].moving);
        flames.update(puzzle, state, 0.01f, &presentation);
        RenderFrameData frame;
        flames.appendRenderData(frame, flameEffects());
        CHECK(frame.flameVolumes.size() == 1);
        if (frame.flameVolumes.empty()) continue;
        CHECK(near(frame.flameVolumes.front().start.x,
            presentation.movables()[0].renderPosition.x + 0.5f +
                config::turretMuzzleForwardOffset));
        CHECK(near(frame.flameVolumes.front().end.x, 6.5f));
        CHECK(frame.flameVolumes.front().impactEnd);
        CHECK(frame.flameVolumes.front().flow.timeSeconds > 0.08f);
    }
}

void testFullLengthRibbonStaysVisibleUntilItsLifetimeEnds()
{
    TEST("fullLengthRibbonStaysVisibleUntilItsLifetimeEnds");
    ParticleSystem particles(23);
    particles.emitRibbon(
        { 0.0f, 0.0f, 0.0f },
        { 2.0f, 0.0f, 0.0f },
        ParticleRibbonDefinition {
            .texture = RenderTexture { 21 },
            .color = { 1.0f, 0.7f, 0.2f, 0.9f },
            .textureNineSlice =
                NineSlice::symmetricFitTargetWidth({ 0.2f, 0.2f }),
            .width = 0.6f,
            .lifetimeSeconds = 0.5f,
            .fullLength = true,
            .drawOnTop = true,
        });

    RenderFrameData frame;
    particles.appendRenderData(frame);
    CHECK(frame.particles.size() == 1);
    if (!frame.particles.empty()) {
        CHECK(near(frame.particles[0].position.x, 1.0f));
        CHECK(near(frame.particles[0].size.x, 0.6f));
        CHECK(near(frame.particles[0].size.y, 2.0f));
        CHECK(near(
            frame.particles[0].textureNineSlice.sourceBorders.x, 0.2f));
        CHECK(near(
            frame.particles[0].textureNineSlice.sourceBorders.y, 0.2f));
    }

    particles.update(0.49f);
    frame.particles.clear();
    particles.appendRenderData(frame);
    CHECK(frame.particles.size() == 1);
    if (!frame.particles.empty()) {
        CHECK(near(frame.particles[0].position.x, 1.0f));
        CHECK(near(frame.particles[0].size.y, 2.0f));
    }

    particles.update(0.02f);
    CHECK(particles.activeRibbonCount() == 0);
}

void testFullLengthRibbonGrowsFromItsOriginThenHolds()
{
    TEST("fullLengthRibbonGrowsFromItsOriginThenHolds");
    ParticleSystem particles(29);
    particles.emitRibbon(
        { 0.0f, 0.0f, 0.0f },
        { 2.0f, 0.0f, 0.0f },
        ParticleRibbonDefinition {
            .texture = RenderTexture { 22 },
            .color = { 1.0f, 0.7f, 0.2f, 0.9f },
            .width = 0.6f,
            .lifetimeSeconds = 0.5f,
            .revealSeconds = 0.1f,
            .fullLength = true,
            .drawOnTop = true,
        });

    particles.update(0.05f);
    RenderFrameData frame;
    particles.appendRenderData(frame);
    CHECK(frame.particles.size() == 1);
    if (!frame.particles.empty()) {
        CHECK(near(frame.particles[0].position.x, 0.5f));
        CHECK(near(frame.particles[0].size.y, 1.0f));
    }

    particles.update(0.05f);
    frame.particles.clear();
    particles.appendRenderData(frame);
    CHECK(frame.particles.size() == 1);
    if (!frame.particles.empty()) {
        CHECK(near(frame.particles[0].position.x, 1.0f));
        CHECK(near(frame.particles[0].size.y, 2.0f));
    }

    particles.update(0.2f);
    frame.particles.clear();
    particles.appendRenderData(frame);
    CHECK(frame.particles.size() == 1);
    if (!frame.particles.empty()) {
        CHECK(near(frame.particles[0].position.x, 1.0f));
        CHECK(near(frame.particles[0].size.y, 2.0f));
    }
}

void testRibbonRemainsOneConnectedMovingTracer()
{
    TEST("ribbonRemainsOneConnectedMovingTracer");
    ParticleSystem particles(19);
    particles.emitRibbon(
        { 0.0f, 0.0f, 0.0f },
        { 2.0f, 0.0f, 0.0f },
        ParticleRibbonDefinition {
            .texture = RenderTexture { 20 },
            .color = { 1.0f, 0.8f, 0.2f, 0.9f },
            .width = 0.12f,
            .maxLength = 0.6f,
            .speed = 2.0f,
            .drawOnTop = true,
        });
    CHECK(particles.activeRibbonCount() == 1);

    particles.update(0.25f);
    RenderFrameData frame;
    particles.appendRenderData(frame);
    CHECK(frame.particles.size() == 1);
    CHECK(near(frame.particles[0].position.x, 0.25f));
    CHECK(near(frame.particles[0].size.x, 0.12f));
    CHECK(near(frame.particles[0].size.y, 0.5f));
    CHECK(frame.particles[0].billboardAlignmentUsesY);

    particles.update(0.25f);
    frame.particles.clear();
    particles.appendRenderData(frame);
    CHECK(frame.particles.size() == 1);
    // The head is at x=1 and the tail has advanced to x=0.4, represented by
    // one quad spanning the entire 0.6-unit wake rather than point samples.
    CHECK(near(frame.particles[0].position.x, 0.7f));
    CHECK(near(frame.particles[0].size.y, 0.6f));

    particles.update(0.8f);
    CHECK(particles.activeRibbonCount() == 0);
}

} // namespace

int main()
{
    testBurstSimulationAndRenderData();
    testFrameEmissionMetricsIncludeDelayedAndTrailSamples();
    testEmptyEffectsAndReset();
    testDelayedParticlesDoNotAgeOrMoveBeforeTheyAppear();
    testTrailSamplesAppearAlongTheLineAtProjectileSpeed();
    testFlameGrowsThenStaysActiveAndFlickersUntilSightlineClears();
    testFlamesOnlyAcquireOrganicTargets();
    testFlameMetricsCountOwnedRenderPrimitives();
    testOpenSkyFlameRaysTerminateAndFindOffboardCharacters();
    testEffectCpuScopeCoverage();
    testFlameReachesProtectedHeroesBeyondEveryBoardEdge();
    testFlameStopsAtWallAndRestartsAfterRotation();
    testFlameStartsBetweenTheRenderedBarrelsInEveryDirection();
    testFlameFrontTraversesPortalSegmentsInOrderAndLethalShotsExpire();
    testFlameContactUsesRenderedMuzzleAndTargetTransforms();
    testContactWispsAndSparksStartOnArrivalAndRemainBounded();
    testFlameTracksAnInterpolatedTargetDuringAShotHold();
    testFlameRayBoundsIncludeInterpolatedOffboardTargets();
    testNonOrganicBlockerCrossingRenderedPathStopsTheFlame();
    testShotHoldRetainsOnlyRemovedTargets();
    testMovingTurretKeepsItsFlameAttachedBeforeArrival();
    testRibbonRemainsOneConnectedMovingTracer();
    testFullLengthRibbonStaysVisibleUntilItsLifetimeEnds();
    testFullLengthRibbonGrowsFromItsOriginThenHolds();

    if (failures == 0) {
        std::cout << "ParticleSystemTests: " << checks
                  << " checks passed\n";
        return 0;
    }
    std::cerr << "ParticleSystemTests: " << failures << " of "
              << checks << " checks failed\n";
    return 1;
}
