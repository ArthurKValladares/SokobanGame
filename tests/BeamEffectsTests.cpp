// How a beam of light is drawn: where each run's ribbon starts and stops,
// what is added around it, and the light it throws. The rules that say where
// a beam goes are in BeamsTests.cpp.
//
// The tunables in BeamConfig.hpp are read here as they are, since the ribbon
// is placed by them; nothing below depends on a particular value of one.

#include "BeamPower.hpp"
#include "TestHarness.hpp"

#include "engine/BeamConfig.hpp"
#include "engine/BeamEffects.hpp"
#include "engine/EffectLights.hpp"
#include "engine/Puzzle.hpp"
#include "engine/Rules.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <string>
#include <vector>

namespace {

using namespace sokoban;

using Layers = std::vector<std::vector<std::string>>;

GridPosition3 cell(int x, int y, int z = 1)
{
    return { x, y, z };
}

void place(Layers& layers, GridPosition3 at, TileType tile)
{
    layers[static_cast<std::size_t>(at.z)][static_cast<std::size_t>(at.y)]
        [static_cast<std::size_t>(at.x)] = tileTypeToChar(tile);
}

// Clockwise turns from north.
TileType emitter(uint32_t quarterTurns)
{
    return beamEmitterTile(BeamColor::Green, quarterTurns);
}
constexpr uint32_t east = 1;

Puzzle makePuzzle(const Layers& layers)
{
    return loadWithBeamPower(
        { .layers = layers, .character = CharacterType::Rogue }, "beam effects test");
}

bool near(float actual, float expected, float tolerance = 1.0e-4f)
{
    return std::abs(actual - expected) <= tolerance;
}

bool nearPoint(Vec3 actual, Vec3 expected, float tolerance = 1.0e-4f)
{
    return near(actual.x, expected.x, tolerance) &&
        near(actual.y, expected.y, tolerance) &&
        near(actual.z, expected.z, tolerance);
}

// Any textures will do: the system only hands them on.
constexpr BeamEffectTextures textures {
    .glow = { 1 },
    .sparkle = { 2 },
    .clouds = { RenderTexture { 3 }, RenderTexture { 4 }, RenderTexture { 5 } },
};

RenderFrameData frameFor(const Puzzle& puzzle)
{
    RenderFrameData frame;
    frame.viewMode = RenderViewMode::Isometric3D;
    frame.boardWidth = puzzle.width();
    frame.boardHeight = puzzle.height();
    frame.boardDepth = puzzle.depth();
    return frame;
}

std::vector<RenderFrameData::Particle> ribbons(const RenderFrameData& frame, bool onTop)
{
    std::vector<RenderFrameData::Particle> found;
    for (const RenderFrameData::Particle& particle : frame.particles) {
        if (particle.beamStream && particle.drawOnTop == onTop) {
            found.push_back(particle);
        }
    }
    return found;
}

// The height beams travel at on layer one, and the x of a lens at column 0.
const float axisHeight = 1.0f + config::beamElevation;
const float lensAtColumnZero = 0.5f + config::beamEmitterMouthOffset;

void testNoEmitterDrawsNothing()
{
    TEST("noEmitterDrawsNothing");
    const Puzzle puzzle = makePuzzle({ { "...." }, { "C R " } });
    BeamEffectSystem beams;
    beams.update(puzzle, rules::initialState(puzzle), 0.25f);
    CHECK(beams.runs().empty());
    CHECK(beams.touches().empty());
    RenderFrameData frame = frameFor(puzzle);
    beams.appendRenderData(frame, textures);
    CHECK(frame.particles.empty());
}

void testReceiverPowerRemovesAndRestoresAllBeamEffects()
{
    TEST("receiverPowerRemovesAndRestoresAllBeamEffects");
    Layers layers { { "......", "......" }, { "      ", "C     " } };
    place(layers, cell(0, 0), emitter(east));
    place(layers, cell(3, 1), TileType::GemReceiver);
    const Puzzle puzzle = makePuzzle(layers);
    const GameState empty = rules::initialState(puzzle);
    GameState filled = empty;
    filled.movables.push_back({ .id = 1000, .type = TileType::Gem, .cell = cell(3, 1) });
    BeamEffectSystem beams;
    for (const bool enabled : { true, false, true }) {
        beams.update(puzzle, enabled ? filled : empty, 0.2f);
        auto frame = frameFor(puzzle);
        beams.appendRenderData(frame, textures);
        if (!enabled) {
            CHECK(beams.runs().empty());
            CHECK(beams.touches().empty());
            CHECK(frame.particles.empty());
            CHECK(appendEffectLights(frame,
                EffectLightSetup { .limit = 8, .beamIntensity = 1.0f, .beamRange = 2.0f }) == 0);
        } else {
            CHECK(beams.runs().size() == 1);
            CHECK(!ribbons(frame, false).empty());
        }
    }
}

void testARunLeavesTheLensAndRunsOnPastTheBoard()
{
    TEST("aRunLeavesTheLensAndRunsOnPastTheBoard");
    // The hero every puzzle needs stands in a row of its own, out of the light.
    Layers layers { { "......", "......" }, { "      ", "Q     " } };
    place(layers, cell(0, 0), emitter(east));
    const Puzzle puzzle = makePuzzle(layers);
    BeamEffectSystem beams;
    beams.update(puzzle, rules::initialState(puzzle), 0.0f);
    CHECK(beams.touches().empty());
    CHECK(beams.runs().size() == 1);
    if (beams.runs().size() != 1) return;
    const BeamEffectSystem::Run& run = beams.runs()[0];
    CHECK(run.color == BeamColor::Green);
    CHECK(run.fromEmitter);
    CHECK(run.end == rules::BeamEnd::Open);
    CHECK(near(run.pathOffset, 0.0f));
    CHECK(nearPoint(run.from, { lensAtColumnZero, 0.5f, axisHeight }));
    // The board's edge, six tiles from its west side.
    CHECK(nearPoint(run.to, { 6.0f, 0.5f, axisHeight }));
    CHECK(run.terrain.empty());

    RenderFrameData frame = frameFor(puzzle);
    beams.appendRenderData(frame, textures);
    const auto drawn = ribbons(frame, false);
    CHECK(drawn.size() == 1);
    CHECK(ribbons(frame, true).empty());
    if (drawn.size() != 1) return;
    const RenderFrameData::Particle& ribbon = drawn[0];
    const float onBoard = 6.0f - lensAtColumnZero;
    const float whole = onBoard + config::beamOpenTailLength;
    // One ribbon from the lens to the end of the tail, along the beam.
    CHECK(ribbon.texture.isNone());
    CHECK(ribbon.billboardAlignmentUsesY);
    CHECK(nearPoint(normalize(ribbon.billboardAlignment), { 1.0f, 0.0f, 0.0f }));
    CHECK(near(ribbon.size.x, config::beamWidth));
    CHECK(near(ribbon.size.y, whole));
    CHECK(nearPoint(ribbon.position, { lensAtColumnZero + whole * 0.5f, 0.5f, axisHeight }));
    CHECK(near(ribbon.color.w, config::beamOpacity));
    CHECK(near(ribbon.beamStream->pathOffset, 0.0f));
    CHECK(near(ribbon.beamStream->pathLength, whole));
    // It fades in out of the lens and out over the sky, flares at the lens
    // only, and lights the board as far as the board goes.
    CHECK(ribbon.beamStream->startFade > 0.0f);
    CHECK(ribbon.beamStream->endFade > 0.0f);
    CHECK(near(ribbon.beamStream->startFlare, 1.0f));
    CHECK(near(ribbon.beamStream->endFlare, 0.0f));
    CHECK(near(ribbon.beamStream->lightLength, onBoard));

    // Everything else is a sprite that waits for its picture, and there are
    // sparks at the lens.
    std::size_t sprites = 0;
    for (const RenderFrameData::Particle& particle : frame.particles) {
        if (particle.beamStream) continue;
        ++sprites;
        CHECK(!particle.texture.isNone());
        CHECK(particle.waitsForTexture);
        CHECK(!particle.drawOnTop);
        CHECK(particle.color.w > 0.0f && particle.color.w <= 1.0f);
    }
    CHECK(sprites > 0);
}

void testWhatStopsOrTurnsABeamEndsItsRun()
{
    TEST("whatStopsOrTurnsABeamEndsItsRun");
    // A rock: the run stops short of the rock's middle, on its face.
    Layers blocked { { "......", "......" }, { "   R  ", "Q     " } };
    place(blocked, cell(0, 0), emitter(east));
    const Puzzle rock = makePuzzle(blocked);
    BeamEffectSystem beams;
    beams.update(rock, rules::initialState(rock), 0.0f);
    CHECK(beams.runs().size() == 1);
    if (beams.runs().size() != 1) return;
    CHECK(beams.runs()[0].end == rules::BeamEnd::Blocked);
    CHECK(nearPoint(beams.runs()[0].to,
        { 3.5f - config::beamBlockerSurfaceOffset, 0.5f, axisHeight }));
    RenderFrameData frame = frameFor(rock);
    beams.appendRenderData(frame, textures);
    auto drawn = ribbons(frame, false);
    CHECK(drawn.size() == 1);
    if (drawn.size() != 1) return;
    CHECK(near(drawn[0].size.y, 3.5f - config::beamBlockerSurfaceOffset - lensAtColumnZero));
    CHECK(near(drawn[0].beamStream->endFlare, 1.0f));
    CHECK(near(drawn[0].beamStream->lightLength, drawn[0].size.y));

    // A lectern is no unit: the run stops on the near side of its cell.
    Layers furnished { { "......", "......" }, { "   T  ", "Q     " } };
    place(furnished, cell(0, 0), emitter(east));
    const Puzzle lectern = makePuzzle(furnished);
    beams.update(lectern, rules::initialState(lectern), 0.0f);
    CHECK(nearPoint(beams.runs()[0].to, { 3.0f, 0.5f, axisHeight }));

    // A mirror: two runs that meet in the middle of its cell, the second
    // carrying on where the first left off along the path.
    Layers mirrored { { "....", "....", "...." }, { "Q   ", "    ", "    " } };
    place(mirrored, cell(0, 1), emitter(east));
    place(mirrored, cell(2, 1), TileType::MagicMirrorNorthWest);
    const Puzzle mirror = makePuzzle(mirrored);
    beams.update(mirror, rules::initialState(mirror), 0.0f);
    CHECK(beams.runs().size() == 2);
    if (beams.runs().size() != 2) return;
    const BeamEffectSystem::Run& first = beams.runs()[0];
    const BeamEffectSystem::Run& second = beams.runs()[1];
    CHECK(first.end == rules::BeamEnd::Mirror);
    CHECK(nearPoint(first.to, { 2.5f, 1.5f, axisHeight }));
    CHECK(!second.fromEmitter);
    CHECK(nearPoint(second.from, first.to));
    CHECK(nearPoint(second.to, { 2.5f, 0.0f, axisHeight }));
    CHECK(second.end == rules::BeamEnd::Open);
    CHECK(near(second.pathOffset, 2.5f - lensAtColumnZero));
    CHECK(second.emitter == first.emitter);
    frame = frameFor(mirror);
    beams.appendRenderData(frame, textures);
    drawn = ribbons(frame, false);
    CHECK(drawn.size() == 2);
    if (drawn.size() != 2) return;
    // A join has no fade and no flare; the open end still fades.
    CHECK(near(drawn[0].beamStream->endFade, 0.0f));
    CHECK(near(drawn[0].beamStream->endFlare, 0.0f));
    CHECK(near(drawn[1].beamStream->startFade, 0.0f));
    CHECK(near(drawn[1].beamStream->startFlare, 0.0f));
    CHECK(drawn[1].beamStream->endFade > 0.0f);
    CHECK(near(drawn[1].beamStream->pathOffset, drawn[0].beamStream->pathLength));
    CHECK(near(drawn[0].beamStream->seed, drawn[1].beamStream->seed));

    // An emitter hard against a rock has no run to draw, and still glows.
    Layers pressed { { "...", "..." }, { " R ", "Q  " } };
    place(pressed, cell(0, 0), emitter(east));
    const Puzzle tight = makePuzzle(pressed);
    beams.update(tight, rules::initialState(tight), 0.0f);
    CHECK(beams.runs().size() == 1);
    frame = frameFor(tight);
    beams.appendRenderData(frame, textures);
    CHECK(ribbons(frame, false).size() <= 1);
    CHECK(!frame.particles.empty());
}

void testARunInsideTerrainIsDrawnOverIt()
{
    TEST("aRunInsideTerrainIsDrawnOverIt");
    Layers layers { { ".......", "......." }, { "  ## # ", "Q      " } };
    place(layers, cell(0, 0), emitter(east));
    const Puzzle puzzle = makePuzzle(layers);
    BeamEffectSystem beams;
    beams.update(puzzle, rules::initialState(puzzle), 0.0f);
    CHECK(beams.runs().size() == 1);
    if (beams.runs().size() != 1) return;
    const BeamEffectSystem::Run& run = beams.runs()[0];
    // Two walls side by side are one stretch; the third is its own.
    CHECK(run.terrain.size() == 2);
    if (run.terrain.size() != 2) return;
    CHECK(near(run.terrain[0].x, 2.0f - lensAtColumnZero));
    CHECK(near(run.terrain[0].y, 4.0f - lensAtColumnZero));
    CHECK(near(run.terrain[1].x, 5.0f - lensAtColumnZero));
    CHECK(near(run.terrain[1].y, 6.0f - lensAtColumnZero));

    RenderFrameData frame = frameFor(puzzle);
    beams.appendRenderData(frame, textures);
    CHECK(ribbons(frame, false).size() == 1);
    const auto over = ribbons(frame, true);
    CHECK(over.size() == 2);
    if (over.size() != 2) return;
    CHECK(near(over[0].size.y, 2.0f));
    CHECK(nearPoint(over[0].position, { 3.0f, 0.5f, axisHeight }));
    CHECK(near(over[1].size.y, 1.0f));
    CHECK(nearPoint(over[1].position, { 5.5f, 0.5f, axisHeight }));
    for (const RenderFrameData::Particle& ribbon : over) {
        CHECK(near(ribbon.color.w, config::beamOpacity * config::beamInTerrainOpacity));
        // A picture of light only: it throws none of its own.
        CHECK(near(ribbon.beamStream->lightLength, 0.0f));
        CHECK(near(ribbon.beamStream->startFlare, 0.0f));
    }
    // The streaks in it run on from the ribbon outside.
    CHECK(near(over[0].beamStream->pathOffset, 2.0f - lensAtColumnZero));
}

void testLivingThingsInABeamAreTouched()
{
    TEST("livingThingsInABeamAreTouched");
    //   row 0:  E . C * N T # .     organic units in the beam
    //   row 1:  . . Q . . . . .     a hero beside it
    Layers layers { { "........", "........" }, { "  C N # ", "  Q     " } };
    place(layers, cell(0, 0), emitter(east));
    place(layers, cell(3, 0), TileType::Crystal);
    place(layers, cell(5, 0), TileType::TurretSouth);
    const Puzzle puzzle = makePuzzle(layers);
    GameState state = rules::initialState(puzzle);
    BeamEffectSystem beams;
    beams.update(puzzle, state, 0.0f);
    // The hero, crystal, enemy and turret on the axis; not the hero beside.
    CHECK(beams.touches().size() == 4);
    for (const BeamEffectSystem::Touch& touch : beams.touches()) {
        CHECK(near(touch.position.y, 0.5f));
        CHECK(near(touch.position.z, axisHeight));
        CHECK(near(touch.strength, 1.0f));
        CHECK(nearPoint(touch.direction, { 1.0f, 0.0f, 0.0f }));
        CHECK(!touch.inTerrain);
    }
    const auto touchedAt = [&](float x) {
        return std::ranges::any_of(beams.touches(), [&](const auto& touch) {
            return near(touch.position.x, x);
        });
    };
    CHECK(touchedAt(2.5f));
    CHECK(touchedAt(3.5f));
    CHECK(touchedAt(4.5f));
    CHECK(touchedAt(5.5f));

    RenderFrameData bare = frameFor(puzzle);
    BeamEffectSystem empty;
    Layers alone { { "........", "........" }, { "      # ", "Q       " } };
    place(alone, cell(0, 0), emitter(east));
    const Puzzle quiet = makePuzzle(alone);
    empty.update(quiet, rules::initialState(quiet), 0.0f);
    empty.appendRenderData(bare, textures);
    RenderFrameData touched = frameFor(puzzle);
    beams.appendRenderData(touched, textures);
    // Each touch adds its cloud and its glitter.
    CHECK(touched.particles.size() > bare.particles.size());
    const auto clouds = [](const RenderFrameData& frame) {
        return std::ranges::count_if(frame.particles, [](const auto& particle) {
            return particle.texture.value >= 3;
        });
    };
    CHECK(clouds(bare) == 0);
    CHECK(clouds(touched) > 0);

    // A hero inside terrain the beam lights is touched there, and what it
    // raises is drawn over the rock with the beam.
    state.players[0].cell = cell(6, 0);
    beams.update(puzzle, state, 0.0f);
    const auto inside = std::ranges::find_if(beams.touches(), [&](const auto& touch) {
        return near(touch.position.x, 6.5f);
    });
    CHECK(inside != beams.touches().end());
    if (inside != beams.touches().end()) {
        CHECK(inside->inTerrain);
        CHECK(inside->unit.kind == EntityKind::Player);
    }
    RenderFrameData within = frameFor(puzzle);
    beams.appendRenderData(within, textures);
    CHECK(std::ranges::any_of(within.particles, [](const auto& particle) {
        return !particle.beamStream && particle.drawOnTop;
    }));

    // The dead are not the light's concern.
    state.players[0].dead = true;
    beams.update(puzzle, state, 0.0f);
    CHECK(std::ranges::none_of(beams.touches(), [&](const auto& touch) {
        return near(touch.position.x, 6.5f);
    }));
    const auto turret = std::ranges::find_if(state.movables, [](const auto& movable) {
        return movable.type == TileType::TurretSouth;
    });
    CHECK(turret != state.movables.end());
    if (turret != state.movables.end()) {
        turret->fallen = true;
        beams.update(puzzle, state, 0.0f);
        CHECK(!touchedAt(5.5f));
        turret->fallen = false;
        turret->dead = true;
        beams.update(puzzle, state, 0.0f);
        CHECK(!touchedAt(5.5f));
    }
}

void testTheClockAloneMovesTheSparks()
{
    TEST("theClockAloneMovesTheSparks");
    Layers layers { { "......" }, { "  C R " } };
    place(layers, cell(0, 0), emitter(east));
    const Puzzle puzzle = makePuzzle(layers);
    const GameState state = rules::initialState(puzzle);
    BeamEffectSystem beams;
    beams.update(puzzle, state, 0.5f);
    RenderFrameData first = frameFor(puzzle);
    RenderFrameData again = frameFor(puzzle);
    beams.appendRenderData(first, textures);
    beams.appendRenderData(again, textures);
    // Built twice from one update, a frame is the same frame.
    CHECK(first.particles.size() == again.particles.size());
    bool same = first.particles.size() == again.particles.size();
    for (std::size_t index = 0; same && index < first.particles.size(); ++index) {
        same = first.particles[index].position == again.particles[index].position &&
            first.particles[index].color == again.particles[index].color &&
            first.particles[index].size == again.particles[index].size;
    }
    CHECK(same);
    // However long the beam burns, it holds no more than it did.
    const std::size_t held = first.particles.size();
    bool moved = false;
    for (int frames = 0; frames < 240; ++frames) {
        beams.update(puzzle, state, 1.0f / 60.0f);
        RenderFrameData later = frameFor(puzzle);
        beams.appendRenderData(later, textures);
        CHECK(later.particles.size() <= held + 64);
        for (std::size_t index = 0;
             index < std::min(later.particles.size(), first.particles.size()); ++index) {
            moved = moved || !(later.particles[index].position == first.particles[index].position);
        }
        const auto drawn = ribbons(later, false);
        CHECK(drawn.size() == 1);
        if (drawn.size() == 1) {
            CHECK(drawn[0].beamStream->timeSeconds > 0.5f);
        }
    }
    CHECK(moved);
    CHECK(held < 400);

    beams.reset();
    CHECK(beams.runs().empty());
    RenderFrameData cleared = frameFor(puzzle);
    beams.appendRenderData(cleared, textures);
    CHECK(cleared.particles.empty());
}

void testWhatRunsDownABeamSaysWhichWayItGoes()
{
    TEST("whatRunsDownABeamSaysWhichWayItGoes");
    // A long run with nothing in it, from a lens at its west end.
    Layers layers {
        { "............", "............" },
        { "            ", "Q           " },
    };
    place(layers, cell(0, 0), emitter(east));
    const Puzzle puzzle = makePuzzle(layers);
    const GameState state = rules::initialState(puzzle);
    const Vec3 downstream { 1.0f, 0.0f, 0.0f };
    BeamEffectSystem beams;
    beams.update(puzzle, state, 2.0f);
    RenderFrameData frame = frameFor(puzzle);
    beams.appendRenderData(frame, textures);

    // The ribbon is told how fast its streaks run and how strongly they
    // show, and as shipped they do both.
    const auto drawn = ribbons(frame, false);
    CHECK(drawn.size() == 1);
    if (drawn.size() == 1) {
        CHECK(near(drawn[0].beamStream->flowSpeed, config::beamFlowSpeed));
        CHECK(near(drawn[0].beamStream->streakStrength, config::beamStreakStrength));
        CHECK(drawn[0].beamStream->flowSpeed > 0.0f);
        CHECK(drawn[0].beamStream->streakStrength > 0.0f);
    }

    // A trail is a sprite drawn out along the way something is moving. Every
    // one points down the beam and lies behind the sprite it trails from,
    // which is the one drawn just before it.
    const auto isTrail = [](const RenderFrameData::Particle& particle) {
        return !particle.beamStream &&
            dot(particle.billboardAlignment, particle.billboardAlignment) > 0.0f;
    };
    std::size_t trails = 0;
    const RenderFrameData::Particle* head = nullptr;
    for (const RenderFrameData::Particle& particle : frame.particles) {
        if (particle.beamStream) continue;
        if (!isTrail(particle)) {
            head = &particle;
            continue;
        }
        ++trails;
        CHECK(particle.billboardAlignmentUsesY);
        CHECK(particle.size.y > particle.size.x);
        const Vec3 way = normalize(particle.billboardAlignment);
        CHECK(dot(way, downstream) > 0.5f);
        CHECK(head != nullptr);
        if (head != nullptr) {
            CHECK(dot(head->position - particle.position, way) > 0.0f);
        }
    }
    CHECK(trails > 0);

    // And what trails them goes that way. A moment later the motes and the
    // chips of the spray have all moved on down the beam; a sprite of the
    // same picture and size in the same place in the list is the same one.
    beams.update(puzzle, state, 1.0f / 240.0f);
    RenderFrameData later = frameFor(puzzle);
    beams.appendRenderData(later, textures);
    std::size_t carried = 0;
    const std::size_t both = std::min(frame.particles.size(), later.particles.size());
    for (std::size_t index = 0; index < both; ++index) {
        const RenderFrameData::Particle& before = frame.particles[index];
        const RenderFrameData::Particle& after = later.particles[index];
        if (before.beamStream || after.beamStream || isTrail(before) || isTrail(after) ||
            !(before.texture == after.texture) || !(before.size == after.size)) {
            continue;
        }
        const float gone = dot(after.position - before.position, downstream);
        CHECK(gone > -1.0e-4f);
        if (gone > 1.0e-3f) {
            ++carried;
        }
    }
    CHECK(carried > 8);
}

void testABeamLightsWhatStandsNearIt()
{
    TEST("aBeamLightsWhatStandsNearIt");
    constexpr EffectLightSetup setup {
        .limit = 8,
        .beamIntensity = 1.5f,
        .beamRange = 2.0f,
    };
    // A short run: one light at its middle, in the beam's own colour.
    Layers shortRun { { "....", "...." }, { "  R ", "Q   " } };
    place(shortRun, cell(0, 0), emitter(east));
    const Puzzle near2 = makePuzzle(shortRun);
    BeamEffectSystem beams;
    beams.update(near2, rules::initialState(near2), 0.0f);
    RenderFrameData frame = frameFor(near2);
    beams.appendRenderData(frame, textures);
    CHECK(appendEffectLights(frame, setup) == 1);
    CHECK(frame.lighting.pointLightCount == 1);
    const auto& light = frame.lighting.pointLights[0];
    const float from = lensAtColumnZero;
    const float to = 2.5f - config::beamBlockerSurfaceOffset;
    CHECK(nearPoint(light.position, { (from + to) * 0.5f, 0.5f, axisHeight }));
    CHECK(near(light.intensity, 1.5f * config::beamOpacity));
    CHECK(near(light.range, 2.0f + (to - from) / 3.0f));
    CHECK(!light.castsShadows);
    CHECK(light.color.y > light.color.x && light.color.y > light.color.z);
    CHECK(near(light.color.y, 1.0f));

    // A long run has two, both on the board: the tail over the sky lights
    // nothing, and neither does the picture of the beam inside a wall.
    Layers longRun { { "..........", ".........." }, { "    #     ", "Q         " } };
    place(longRun, cell(0, 0), emitter(east));
    const Puzzle far = makePuzzle(longRun);
    beams.update(far, rules::initialState(far), 0.0f);
    frame = frameFor(far);
    beams.appendRenderData(frame, textures);
    CHECK(ribbons(frame, true).size() == 1);
    CHECK(appendEffectLights(frame, setup) == 2);
    for (std::size_t index = 0; index < frame.lighting.pointLightCount; ++index) {
        const Vec3 position = frame.lighting.pointLights[index].position;
        CHECK(position.x > lensAtColumnZero && position.x < 10.0f);
        CHECK(near(position.y, 0.5f));
    }

    // With the switch's limit at nought, none.
    frame = frameFor(far);
    beams.appendRenderData(frame, textures);
    CHECK(appendEffectLights(frame, EffectLightSetup { .limit = 0, .beamIntensity = 1.0f }) == 0);
}

void testNewColorsUseTheSameEffectsInTheirOwnColors()
{
    TEST("newColorsUseTheSameEffectsInTheirOwnColors");
    Layers layers { { "......" }, { "  C R " } };
    place(layers, cell(0, 0), emitter(east));
    const Puzzle green = makePuzzle(layers);
    for (const BeamColor color : { BeamColor::Orange, BeamColor::Pink, BeamColor::Blue,
             BeamColor::Yellow, BeamColor::Red }) {
        place(layers, cell(0, 0), beamEmitterTile(color, east));
        const Puzzle colored = makePuzzle(layers);
        BeamEffectSystem greenEffects;
        BeamEffectSystem coloredEffects;
        greenEffects.update(green, rules::initialState(green), 0.25f);
        coloredEffects.update(colored, rules::initialState(colored), 0.25f);
        CHECK(coloredEffects.runs().size() == greenEffects.runs().size());
        CHECK(coloredEffects.touches().size() == greenEffects.touches().size());
        CHECK(!coloredEffects.runs().empty());
        for (const auto& run : coloredEffects.runs()) CHECK(run.color == color);
        for (const auto& touch : coloredEffects.touches()) CHECK(touch.color == color);

        RenderFrameData greenFrame = frameFor(green);
        RenderFrameData coloredFrame = frameFor(colored);
        greenEffects.appendRenderData(greenFrame, textures);
        coloredEffects.appendRenderData(coloredFrame, textures);
        CHECK(coloredFrame.particles.size() == greenFrame.particles.size());
        const auto matchesColor = [color](Vec3 tint) {
            switch (color) {
            case BeamColor::Orange: return tint.x > tint.y && tint.y > tint.z;
            case BeamColor::Pink: return tint.x > tint.y && tint.z > tint.y;
            case BeamColor::Blue: return tint.y > tint.x && tint.z > tint.x;
            case BeamColor::Yellow: return tint.x > tint.z && tint.y > tint.z;
            case BeamColor::Red: return tint.x > tint.y && tint.x > tint.z;
            default: return false;
            }
        };
        const std::size_t count = std::min(greenFrame.particles.size(), coloredFrame.particles.size());
        for (std::size_t index = 0; index < count; ++index) {
            const auto& before = greenFrame.particles[index];
            const auto& after = coloredFrame.particles[index];
            CHECK(nearPoint(after.position, before.position));
            CHECK(after.size == before.size);
            CHECK(after.texture == before.texture);
            CHECK(near(after.color.w, before.color.w));
            CHECK(matchesColor({ after.color.x, after.color.y, after.color.z }));
        }
        CHECK(appendEffectLights(coloredFrame,
            EffectLightSetup { .limit = 8, .beamIntensity = 1.0f, .beamRange = 2.0f }) > 0);
        for (std::size_t index = 0; index < coloredFrame.lighting.pointLightCount; ++index) {
            CHECK(matchesColor(coloredFrame.lighting.pointLights[index].color));
        }
    }
}

} // namespace

int main()
{
    testNoEmitterDrawsNothing();
    testReceiverPowerRemovesAndRestoresAllBeamEffects();
    testARunLeavesTheLensAndRunsOnPastTheBoard();
    testWhatStopsOrTurnsABeamEndsItsRun();
    testARunInsideTerrainIsDrawnOverIt();
    testLivingThingsInABeamAreTouched();
    testTheClockAloneMovesTheSparks();
    testWhatRunsDownABeamSaysWhichWayItGoes();
    testABeamLightsWhatStandsNearIt();
    testNewColorsUseTheSameEffectsInTheirOwnColors();

    if (failures != 0) {
        std::cerr << failures << " of " << checks << " checks failed\n";
        return 1;
    }
    std::cout << "beam_effects: " << checks << " checks passed\n";
    return 0;
}
