#include "engine/BeamEffects.hpp"

#include "engine/ArenaArray.hpp"
#include "engine/ArenaVector.hpp"
#include "engine/AssetManifest.hpp"
#include "engine/BeamConfig.hpp"
#include "engine/GameplayPresentation.hpp"
#include "engine/Profiler.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

namespace sokoban {
namespace {

// The clock every spark is a function of. Wrapped so that a session left
// running keeps the precision a float needs to place them; once every wrap
// the sparks all restart together, for one frame.
constexpr float clockWrapSeconds = 4096.0f;
// A living thing this far from a beam's axis is clear of the light.
constexpr float touchReach = 0.46f;
constexpr float touchCore = 0.18f;
// Draw orders, among a beam's own pieces: the ribbon, the cloud it raises,
// then the points of light.
constexpr int32_t ribbonOrder = -2;
constexpr int32_t cloudOrder = 0;
constexpr int32_t sparkOrder = 1;
constexpr int32_t overlayOrder = 2;

[[nodiscard]] uint32_t mix(uint32_t value)
{
    value ^= value >> 16;
    value *= 0x7feb352dU;
    value ^= value >> 15;
    value *= 0x846ca68bU;
    value ^= value >> 16;
    return value;
}

// A number in [0, 1) for a particle, one of its lives and one of its traits.
[[nodiscard]] float chance(uint32_t particle, uint32_t life, uint32_t trait)
{
    const uint32_t hashed = mix(particle * 0x9e3779b1U ^ mix(life + 0x632be5abU) ^
        trait * 0x85ebca77U);
    return static_cast<float>(hashed >> 8) * (1.0f / 16777216.0f);
}

[[nodiscard]] float smooth(float edge0, float edge1, float value)
{
    const float t = std::clamp((value - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// A particle that lives `lifetime` seconds and is born again at once, at a
// phase of its own. `age` runs from nought to one over each life.
struct Life {
    uint32_t number = 0;
    float age = 0.0f;
    float elapsed = 0.0f;
};

[[nodiscard]] Life lifeAt(float time, float lifetime, float phase)
{
    const float lives = time / lifetime + phase;
    const float whole = std::floor(lives);
    const float age = lives - whole;
    return { static_cast<uint32_t>(static_cast<int64_t>(whole)), age, age * lifetime };
}

[[nodiscard]] Vec3 directionVector(MoveDirection direction)
{
    const GridPosition offset = rules::directionOffset(direction);
    return { static_cast<float>(offset.x), static_cast<float>(offset.y), 0.0f };
}

[[nodiscard]] Vec3 cellPoint(GridPosition3 cell, GridPosition edge)
{
    return { static_cast<float>(cell.x) + 0.5f + static_cast<float>(edge.x) * 0.5f,
        static_cast<float>(cell.y) + 0.5f + static_cast<float>(edge.y) * 0.5f,
        static_cast<float>(cell.z) + config::beamElevation };
}

// Where a unit is drawn, as the corner of the tile it fills.
[[nodiscard]] Vec3 drawnPosition(const GameplayPresentation* presentation,
    EntityTarget target, GridPosition3 cell, uint8_t* seenTurns = nullptr)
{
    if (presentation != nullptr) {
        if (target.kind == EntityKind::Movable) {
            for (const auto& visual : presentation->movables()) {
                if (visual.target != target) continue;
                // Switch the traced headings of emitters and mirrors together
                // halfway through the turn. A half turn never lights a third path.
                if (seenTurns && visual.activatedTurn.progress >= 0.5f) {
                    *seenTurns = rules::addQuarterTurns(*seenTurns, visual.activatedTurn.quarterTurns);
                }
                return visual.renderPosition;
            }
        } else if (target.kind == EntityKind::Player) {
            for (const auto& visual : presentation->players()) {
                if (visual.motion.target == target) return visual.motion.renderPosition;
            }
        } else if (target.kind == EntityKind::Enemy) {
            for (const auto& visual : presentation->enemies()) {
                if (visual.motion.target == target) return visual.motion.renderPosition;
            }
        }
    }
    return { static_cast<float>(cell.x), static_cast<float>(cell.y),
        static_cast<float>(cell.z) };
}

[[nodiscard]] GridPosition3 nearestCell(Vec3 position)
{
    return { static_cast<int>(std::floor(position.x + 0.5f)),
        static_cast<int>(std::floor(position.y + 0.5f)),
        static_cast<int>(std::floor(position.z + 0.5f)) };
}

// The middle of a drawn unit, at the height beams travel.
[[nodiscard]] Vec3 beamCentre(Vec3 drawn)
{
    return { drawn.x + 0.5f, drawn.y + 0.5f, drawn.z + config::beamElevation };
}

[[nodiscard]] Vec3 tinted(Vec3 color, float whiteness)
{
    return lerp(color, Vec3 { 1.0f, 1.0f, 1.0f }, whiteness);
}

// Two directions across a beam: puzzle with the ground, and up.
struct Across {
    Vec3 side {};
    Vec3 up { 0.0f, 0.0f, 1.0f };
};

[[nodiscard]] Across acrossFor(Vec3 direction)
{
    const Vec3 up { 0.0f, 0.0f, 1.0f };
    return { normalizeOr(cross(direction, up), Vec3 { 1.0f, 0.0f, 0.0f }), up };
}

void appendSprite(RenderFrameData& frame, RenderTexture texture, Vec3 position,
    float size, Vec3 color, float opacity, float emissive, float rotation,
    int32_t order, bool onTop = false)
{
    if (texture.isNone() || opacity <= 0.003f || size <= 0.0f) {
        return;
    }
    frame.particles.push_back({
        .position = position,
        .size = { size, size },
        .rotationRadians = rotation,
        .color = { color.x, color.y, color.z, std::min(opacity, 1.0f) },
        .emissiveStrength = emissive,
        .texture = texture,
        // A spark drawn before its picture has streamed in is a white square.
        .waitsForTexture = true,
        .drawOnTop = onTop,
        .drawOrder = order,
    });
}

// A sprite drawn out along a direction in the world: the trail behind
// something that is moving that way.
void appendTrail(RenderFrameData& frame, RenderTexture texture, Vec3 centre,
    Vec3 along, float width, float trailLength, Vec3 color, float opacity,
    float emissive, int32_t order)
{
    // One that has not yet grown longer than it is wide would be drawn
    // lying across its own path.
    if (texture.isNone() || opacity <= 0.003f || width <= 0.0f || trailLength <= width) {
        return;
    }
    frame.particles.push_back({
        .position = centre,
        .size = { width, trailLength },
        .billboardAlignment = along,
        .billboardAlignmentUsesY = true,
        .color = { color.x, color.y, color.z, std::min(opacity, 1.0f) },
        .emissiveStrength = emissive,
        .texture = texture,
        .waitsForTexture = true,
        .drawOrder = order,
    });
}

void appendRibbon(RenderFrameData& frame, Vec3 from, Vec3 to, Vec3 color,
    float opacity, const RenderFrameData::BeamStream& stream, bool onTop)
{
    const float runLength = length(to - from);
    if (runLength < 0.002f || opacity <= 0.003f) {
        return;
    }
    frame.particles.push_back({
        .position = (from + to) * 0.5f,
        .size = { config::beamWidth, runLength },
        .billboardAlignment = to - from,
        .billboardAlignmentUsesY = true,
        .color = { color.x, color.y, color.z, std::min(opacity, 1.0f) },
        .emissiveStrength = config::beamEmissiveStrength,
        .drawOnTop = onTop,
        .drawOrder = onTop ? overlayOrder : ribbonOrder,
        .beamStream = stream,
    });
}

// Sparks thrown out of an emitter's lens: a spray that opens forward along
// the beam and is gone within a tile or so. It is the plainest sign of where
// a beam begins, and so of which way it goes.
void appendMouthSparks(RenderFrameData& frame, const BeamEffectTextures& textures,
    Vec3 mouth, Vec3 direction, Vec3 color, float time, uint32_t seed)
{
    const Across across = acrossFor(direction);
    for (uint32_t index = 0; index < config::beamMouthSparks; ++index) {
        const uint32_t id = seed + index * 31U;
        const float lifetime = 0.28f + 0.34f * chance(id, 0, 1);
        const Life life = lifeAt(time, lifetime, chance(id, 0, 2));
        const float angle = 2.0f * pi * chance(id, life.number, 3);
        const float spread = 0.22f + 0.55f * chance(id, life.number, 4);
        const float speed = 1.9f + 1.7f * chance(id, life.number, 5);
        const Vec3 radial = across.side * std::cos(angle) + across.up * std::sin(angle);
        const Vec3 position = mouth +
            direction * (speed * life.elapsed * (1.0f - 0.35f * life.age)) +
            radial * (0.05f + spread * life.elapsed * 1.6f);
        const float fade = std::min(life.age / 0.10f, 1.0f) *
            std::pow(1.0f - life.age, 1.2f);
        appendSprite(frame, textures.sparkle, position,
            (0.24f + 0.24f * chance(id, life.number, 6)) * (1.0f - 0.5f * life.age),
            tinted(color, 0.72f), fade, 4.0f,
            2.0f * pi * chance(id, life.number, 7) + time * 2.5f, sparkOrder);
        // Each spark throws a chip of light ahead of it, quicker and shorter
        // lived, drawn out along its flight: it fills the spray out and
        // gives it its grain.
        const float chipAge = std::min(life.age * 1.6f, 1.0f);
        const float chipAngle = angle + 2.1f;
        const Vec3 chipRadial = across.side * std::cos(chipAngle) +
            across.up * std::sin(chipAngle);
        const Vec3 chipVelocity = direction * (speed * 1.25f) +
            chipRadial * (spread * 1.5f);
        const float chipFade = (1.0f - chipAge) * std::min(life.age / 0.06f, 1.0f);
        const float chipLength = std::min(0.10f * length(chipVelocity),
            length(chipVelocity) * life.elapsed);
        const Vec3 chip = mouth + chipRadial * 0.03f + chipVelocity * life.elapsed;
        appendSprite(frame, textures.glow, chip,
            0.14f + 0.10f * chance(id, life.number, 8),
            tinted(color, 0.88f), chipFade, 4.5f, 0.0f, sparkOrder);
        appendTrail(frame, textures.glow,
            chip - normalizeOr(chipVelocity, direction) * (chipLength * 0.5f),
            chipVelocity, 0.085f, chipLength, tinted(color, 0.88f), chipFade * 0.9f,
            4.0f, sparkOrder);
    }
}

// Motes the light carries along with it. Each is a point of light with a
// trail drawn out behind it, so that even a frame standing still says which
// way it was going.
void appendMotes(RenderFrameData& frame, const BeamEffectTextures& textures,
    Vec3 from, Vec3 direction, float runLength, Vec3 color, float time, uint32_t seed)
{
    const Across across = acrossFor(direction);
    const uint32_t count = std::min<uint32_t>(96U,
        static_cast<uint32_t>(std::ceil(runLength * config::beamMotesPerTile)));
    for (uint32_t index = 0; index < count; ++index) {
        const uint32_t id = seed + index * 17U;
        const float lifetime = 0.8f + 0.6f * chance(id, 0, 1);
        const Life life = lifeAt(time, lifetime, chance(id, 0, 2));
        const float speed = (2.4f + 2.0f * chance(id, life.number, 4)) *
            config::beamFlowSpeed;
        const float along = chance(id, life.number, 3) * runLength + speed * life.elapsed;
        if (along > runLength) {
            continue;
        }
        const float angle = 2.0f * pi * chance(id, life.number, 5);
        const float radius = config::beamWidth * 0.5f *
            (0.10f + 0.50f * chance(id, life.number, 6));
        const Vec3 position = from + direction * along +
            across.side * (std::cos(angle) * radius) +
            across.up * (std::sin(angle) * radius +
                0.025f * std::sin(time * 3.1f + static_cast<float>(index)));
        const float twinkle = 0.5f + 0.5f * std::sin(
            time * 9.0f + static_cast<float>(index) * 1.7f);
        const float shown = std::sin(pi * life.age) * smooth(0.0f, 0.3f, runLength - along);
        if (shown <= 0.02f) {
            // Too faint to see, and a trail must not outlast its mote.
            continue;
        }
        appendSprite(frame, textures.sparkle, position,
            0.14f + 0.16f * chance(id, life.number, 7),
            tinted(color, 0.80f), shown * (0.30f + 0.70f * twinkle), 3.5f,
            2.0f * pi * chance(id, life.number, 8), sparkOrder);
        // The trail is as long as the mote is fast, and no longer than the
        // way it has come. The sprite is a round glow, brightest in its
        // middle, so one drawn out the whole length would be a dash floating
        // behind the mote; a short bright one laid over its near end makes
        // it a tail, strongest where it leaves the mote.
        const float trail = std::min({ 0.16f * speed, speed * life.elapsed, along });
        appendTrail(frame, textures.glow, position - direction * (trail * 0.5f),
            direction, 0.045f, trail, tinted(color, 0.80f), shown * 0.55f, 3.0f,
            sparkOrder);
        appendTrail(frame, textures.glow, position - direction * (trail * 0.16f),
            direction, 0.06f, trail * 0.42f, tinted(color, 0.85f), shown * 0.8f, 3.4f,
            sparkOrder);
    }
}

// What the light raises off a living thing: a slow cloud in the beam's own
// colour, blown the way the light travels, and glitter rising through it.
void appendTouch(RenderFrameData& frame, const BeamEffectTextures& textures,
    const BeamEffectSystem::Touch& touch, float time, bool onTop)
{
    const Vec3 light = config::beamLightColor(touch.color);
    const Vec3 cloud = config::beamCloudColor(touch.color);
    const auto seed = static_cast<uint32_t>(touch.seed);
    // The cloud stands round the unit, not in it: puffs born in the middle
    // of a body are hidden by it from every side. The unit's own shape then
    // hides the far ones, which is what gives the cloud its depth.
    const Vec3 foot { touch.centre.x, touch.centre.y,
        touch.centre.z - config::beamElevation };
    const Vec3 up { 0.0f, 0.0f, 1.0f };
    for (uint32_t index = 0; index < config::beamTouchPuffs; ++index) {
        const uint32_t id = seed + index * 53U;
        const float lifetime = 1.0f + 0.8f * chance(id, 0, 1);
        const Life life = lifeAt(time, lifetime, chance(id, 0, 2));
        const float angle = 2.0f * pi * chance(id, life.number, 3);
        const float ring = 0.30f + 0.16f * chance(id, life.number, 4);
        const Vec3 outward { std::cos(angle), std::sin(angle), 0.0f };
        const Vec3 position = foot + outward * ring +
            up * (0.20f + 0.55f * chance(id, life.number, 5)) +
            touch.direction * ((0.16f + 0.30f * chance(id, life.number, 9)) * life.elapsed) +
            outward * (0.08f * life.elapsed) + up * (0.12f * life.elapsed);
        const float size = lerp(0.52f, 1.05f, life.age) *
            (0.8f + 0.4f * chance(id, life.number, 6)) * std::sqrt(touch.strength);
        const float fade = config::beamTouchCloudOpacity * touch.strength *
            smooth(0.0f, 0.16f, life.age) * (1.0f - smooth(0.50f, 1.0f, life.age));
        appendSprite(frame, textures.clouds[index % textures.clouds.size()], position,
            size, cloud, fade, 2.3f,
            2.0f * pi * chance(id, life.number, 7) +
                (chance(id, life.number, 8) - 0.5f) * 1.4f * life.elapsed,
            cloudOrder, onTop);
    }
    for (uint32_t index = 0; index < config::beamTouchSparkles; ++index) {
        const uint32_t id = seed + 7919U + index * 29U;
        const float lifetime = 0.5f + 0.5f * chance(id, 0, 1);
        const Life life = lifeAt(time, lifetime, chance(id, 0, 2));
        const float angle = 2.0f * pi * chance(id, life.number, 3);
        const float ring = 0.26f + 0.26f * chance(id, life.number, 4);
        const Vec3 outward { std::cos(angle), std::sin(angle), 0.0f };
        const Vec3 position = foot + outward * ring +
            up * (0.10f + 0.80f * chance(id, life.number, 5) + 0.32f * life.elapsed) +
            touch.direction * ((chance(id, life.number, 6) - 0.3f) * 0.4f * life.elapsed);
        appendSprite(frame, textures.sparkle, position,
            0.20f + 0.24f * chance(id, life.number, 7),
            tinted(light, 0.85f), std::sin(pi * life.age) * touch.strength, 4.0f,
            2.0f * pi * chance(id, life.number, 8) + time * 1.5f, sparkOrder, onTop);
    }
}

// Where a beam breaks on something it cannot pass: a bright knot of light
// and sparks thrown back off the surface.
void appendImpact(RenderFrameData& frame, const BeamEffectTextures& textures,
    Vec3 point, Vec3 direction, Vec3 color, float time, uint32_t seed)
{
    const Across across = acrossFor(direction);
    const float throb = 0.5f + 0.5f * std::sin(time * 21.0f + static_cast<float>(seed % 7U));
    appendSprite(frame, textures.glow, point - direction * 0.14f,
        0.90f + 0.10f * throb, tinted(color, 0.55f), 0.90f, 3.4f, 0.0f, cloudOrder);
    for (uint32_t index = 0; index < config::beamImpactSparks; ++index) {
        const uint32_t id = seed + 104729U + index * 37U;
        const float lifetime = 0.32f + 0.40f * chance(id, 0, 1);
        const Life life = lifeAt(time, lifetime, chance(id, 0, 2));
        const float angle = 2.0f * pi * chance(id, life.number, 3);
        const Vec3 radial = across.side * std::cos(angle) + across.up * std::sin(angle);
        const Vec3 velocity = radial * (0.7f + 1.3f * chance(id, life.number, 4)) -
            direction * (0.4f + 0.9f * chance(id, life.number, 5)) +
            across.up * 0.55f;
        const Vec3 gravity { 0.0f, 0.0f, -2.6f };
        const Vec3 position = point - direction * 0.10f + radial * 0.04f +
            velocity * life.elapsed + gravity * (life.elapsed * life.elapsed * 0.5f);
        const float fade = std::min(life.age / 0.08f, 1.0f) *
            std::pow(1.0f - life.age, 0.8f);
        appendSprite(frame, textures.sparkle, position,
            (0.22f + 0.22f * chance(id, life.number, 6)) * (1.0f - 0.45f * life.age),
            tinted(color, 0.78f), fade, 4.0f,
            2.0f * pi * chance(id, life.number, 7) + time * 4.0f, sparkOrder);
    }
}

// A mirror takes the light whole and sends it on, so there is no burst: a
// glint on the glass and a few slow sparkles turning about it.
void appendMirrorGlint(RenderFrameData& frame, const BeamEffectTextures& textures,
    Vec3 point, Vec3 color, float time, uint32_t seed)
{
    const float throb = 0.5f + 0.5f * std::sin(time * 6.0f + static_cast<float>(seed % 5U));
    appendSprite(frame, textures.glow, point, 0.70f + 0.06f * throb,
        tinted(color, 0.60f), 0.75f, 3.0f, 0.0f, cloudOrder);
    for (uint32_t index = 0; index < config::beamMirrorSparkles; ++index) {
        const uint32_t id = seed + 15485863U + index * 41U;
        const float lifetime = 0.8f + 0.6f * chance(id, 0, 1);
        const Life life = lifeAt(time, lifetime, chance(id, 0, 2));
        const float angle = 2.0f * pi * chance(id, life.number, 3) +
            life.elapsed * (1.2f + chance(id, life.number, 4));
        const float radius = 0.12f + 0.22f * chance(id, life.number, 5);
        const Vec3 position = point +
            Vec3 { std::cos(angle) * radius, std::sin(angle) * radius,
                (chance(id, life.number, 6) - 0.4f) * 0.35f + 0.10f * life.elapsed };
        appendSprite(frame, textures.sparkle, position,
            0.16f + 0.18f * chance(id, life.number, 7),
            tinted(color, 0.85f), std::sin(pi * life.age) * 0.9f, 3.6f,
            2.0f * pi * chance(id, life.number, 8), sparkOrder);
    }
}

} // namespace

BeamEffectTextures makeBeamEffectTextures(const AssetManifest& manifest)
{
    BeamEffectTextures textures;
    textures.glow = manifest.findTextureIdByName(config::beamGlowTextureName);
    textures.sparkle = manifest.findTextureIdByName(config::beamSparkleTextureName);
    if (textures.sparkle.isNone()) {
        textures.sparkle = textures.glow;
    }
    for (std::size_t index = 0; index < textures.clouds.size(); ++index) {
        textures.clouds[index] =
            manifest.findTextureIdByName(config::beamCloudTextureNames[index]);
    }
    return textures;
}

void BeamEffectSystem::update(const Puzzle& puzzle, const GameState& state, float dt,
    const GameplayPresentation* presentation)
{
    SOKOBAN_PROFILE_SCOPE("Effects.Beam update");
    ageSeconds_ = std::fmod(ageSeconds_ + std::max(dt, 0.0f), clockWrapSeconds);
    runs_ = {};
    touches_ = {};
    arena_->reset();
    if (!rules::hasLiveBeamEmitter(state)) {
        return;
    }

    // The board as it is seen: each unit in the cell its picture is nearest
    // to. The rules' own state stands at an action's start until it commits,
    // which would leave a beam pointing at where a pushed rock used to be.
    seen_ = state;
    GameState& seen = seen_;
    Vec3* const drawn = arena_->allocateUninitialized<Vec3>(
        state.movables.size() + state.players.size() + state.enemies.size());
    if (drawn == nullptr) return;
    const std::span movableDrawn(drawn, state.movables.size());
    const std::span playerDrawn(movableDrawn.data() + movableDrawn.size(), state.players.size());
    const std::span enemyDrawn(playerDrawn.data() + playerDrawn.size(), state.enemies.size());
    for (std::size_t index = 0; index < state.movables.size(); ++index) {
        const GameState::Movable& movable = state.movables[index];
        movableDrawn[index] = drawnPosition(presentation, { EntityKind::Movable,
            resolvedEntityId(EntityKind::Movable, movable.id, index) }, movable.cell,
            &seen.movables[index].quarterTurns);
        if (!movable.dead && !movable.fallen) {
            seen.movables[index].cell = nearestCell(movableDrawn[index]);
        }
    }
    for (std::size_t index = 0; index < state.players.size(); ++index) {
        const GameState::Player& player = state.players[index];
        playerDrawn[index] = drawnPosition(presentation, { EntityKind::Player,
            resolvedEntityId(EntityKind::Player, player.id, index) }, player.cell);
        if (!player.dead) {
            seen.players[index].cell = nearestCell(playerDrawn[index]);
        }
    }
    for (std::size_t index = 0; index < state.enemies.size(); ++index) {
        const GameState::Enemy& enemy = state.enemies[index];
        enemyDrawn[index] = drawnPosition(presentation, { EntityKind::Enemy,
            resolvedEntityId(EntityKind::Enemy, enemy.id, index) }, enemy.cell);
        if (!enemy.dead && !enemy.fallen) {
            seen.enemies[index].cell = nearestCell(enemyDrawn[index]);
        }
    }

    rules::traceBeams(puzzle, seen, trace_);
    const rules::BeamTrace& trace = trace_;
    ArenaArray<Run> runs(*arena_, trace.segments.size());
    // A stretch covers at least one lit cell, and is in one run only.
    ArenaArray<Vec2> stretches(*arena_, trace.cells.size());
    float pathOffset = 0.0f;
    // Where the run before this one ended, when this one carries on from it.
    std::optional<Vec3> carried;
    for (std::size_t index = 0; index < trace.segments.size(); ++index) {
        const rules::BeamSegment& segment = trace.segments[index];
        const bool continues = index != 0 &&
            trace.segments[index - 1].emitter == segment.emitter &&
            trace.segments[index - 1].end != rules::BeamEnd::Open &&
            trace.segments[index - 1].end != rules::BeamEnd::Blocked;
        if (!continues) {
            pathOffset = 0.0f;
            carried.reset();
        }
        const Vec3 direction = directionVector(segment.direction);
        Vec3 from = cellPoint(segment.from, segment.fromEdge);
        if (!continues) {
            // Out of the lens as the emitter is drawn, so the beam leaves
            // with it when it is pushed.
            from = beamCentre(movableDrawn[segment.emitter]) +
                direction * config::beamEmitterMouthOffset;
        } else if (trace.segments[index - 1].end == rules::BeamEnd::Mirror && carried) {
            from = *carried;
        }
        Vec3 to = cellPoint(segment.to, segment.toEdge);
        if (segment.endMovable && *segment.endMovable < movableDrawn.size()) {
            const Vec3 centre = beamCentre(movableDrawn[*segment.endMovable]);
            to = segment.end == rules::BeamEnd::Mirror
                ? centre : centre - direction * config::beamBlockerSurfaceOffset;
        }
        // A run is straight along its direction whatever its ends are doing:
        // a beam does not lean toward a mirror that is being pushed aside.
        const float runLength = std::max(dot(to - from, direction), 0.0f);
        to = from + direction * runLength;
        carried = to;

        Run run {
            .color = segment.color,
            .emitter = resolvedEntityId(EntityKind::Movable,
                state.movables[segment.emitter].id, segment.emitter),
            .from = from,
            .to = to,
            .pathOffset = pathOffset,
            .fromEmitter = !continues,
            .end = segment.end,
        };
        const std::size_t firstStretch = stretches.size();
        for (const rules::BeamCell& lit : trace.cells) {
            if (lit.segment != index || !lit.terrain) {
                continue;
            }
            const float centre = dot(cellPoint(lit.cell, {}) - from, direction);
            const float near = std::clamp(centre - 0.5f, 0.0f, runLength);
            const float far = std::clamp(centre + 0.5f, 0.0f, runLength);
            if (far - near < 0.001f) {
                continue;
            }
            if (stretches.size() != firstStretch && near <= stretches.back().y + 0.001f) {
                stretches.back().y = std::max(stretches.back().y, far);
            } else {
                stretches.push_back({ near, far });
            }
        }
        run.terrain = std::span<const Vec2>(stretches).subspan(firstStretch);
        pathOffset += runLength;
        runs.push_back(run);
    }
    runs_ = runs;
    ArenaVector<Touch> touches(*arena_);

    // Whatever lives and stands in a beam. The light takes no notice of it,
    // and it is where the light shows most.
    const auto touch = [&](EntityTarget unit, Vec3 drawn) {
        const Vec3 centre = beamCentre(drawn);
        for (const Run& run : runs_) {
            const Vec3 span = run.to - run.from;
            const float runLength = length(span);
            if (runLength < 0.001f) {
                continue;
            }
            const Vec3 direction = span / runLength;
            const float along = dot(centre - run.from, direction);
            if (along < -0.2f || along > runLength + 0.2f) {
                continue;
            }
            const Vec3 onAxis = run.from + direction * std::clamp(along, 0.0f, runLength);
            const float aside = length(centre - onAxis);
            if (aside >= touchReach) {
                continue;
            }
            const float inside = std::clamp(along, 0.0f, runLength);
            touches.push_back({
                .color = run.color,
                .position = onAxis,
                .centre = centre,
                .direction = direction,
                .strength = 1.0f - smooth(touchCore, touchReach, aside),
                .seed = static_cast<float>(mix(static_cast<uint32_t>(unit.id) * 2654435761U +
                    static_cast<uint32_t>(unit.kind)) % 65536U),
                .inTerrain = std::ranges::any_of(run.terrain, [&](Vec2 stretch) {
                    return inside >= stretch.x && inside <= stretch.y;
                }),
                .unit = unit,
            });
        }
    };
    for (std::size_t index = 0; index < state.players.size(); ++index) {
        const GameState::Player& player = state.players[index];
        if (!player.dead) {
            touch({ EntityKind::Player,
                resolvedEntityId(EntityKind::Player, player.id, index) }, playerDrawn[index]);
        }
    }
    for (std::size_t index = 0; index < state.enemies.size(); ++index) {
        const GameState::Enemy& enemy = state.enemies[index];
        if (!enemy.dead && !enemy.fallen) {
            touch({ EntityKind::Enemy,
                resolvedEntityId(EntityKind::Enemy, enemy.id, index) }, enemyDrawn[index]);
        }
    }
    for (std::size_t index = 0; index < state.movables.size(); ++index) {
        const GameState::Movable& movable = state.movables[index];
        if (!movable.dead && !movable.fallen && tileTypeIsOrganic(movable.type)) {
            touch({ EntityKind::Movable,
                resolvedEntityId(EntityKind::Movable, movable.id, index) }, movableDrawn[index]);
        }
    }
    touches_ = touches;
}

void BeamEffectSystem::appendRenderData(RenderFrameData& frame,
    const BeamEffectTextures& textures) const
{
    SOKOBAN_PROFILE_SCOPE("Effects.Beam render data");
    const float time = ageSeconds_;
    for (std::size_t index = 0; index < runs_.size(); ++index) {
        const Run& run = runs_[index];
        const Vec3 span = run.to - run.from;
        const float runLength = length(span);
        const Vec3 color = config::beamLightColor(run.color);
        const auto seed = static_cast<uint32_t>(mix(
            static_cast<uint32_t>(run.emitter) * 2246822519U + 97U));
        const float streamSeed = static_cast<float>(seed % 4096U) * 0.37f;
        const auto ordinal = static_cast<uint32_t>(index + 1U);
        if (runLength < 0.002f) {
            // An emitter hard against what stops it still shows its light.
            if (run.fromEmitter && run.end == rules::BeamEnd::Blocked) {
                appendSprite(frame, textures.glow, run.from, 0.5f, tinted(color, 0.55f),
                    0.8f, 3.2f, 0.0f, cloudOrder);
            }
            continue;
        }
        const Vec3 direction = span / runLength;
        const bool open = run.end == rules::BeamEnd::Open;
        const float tail = open ? config::beamOpenTailLength : 0.0f;
        const RenderFrameData::BeamStream stream {
            .timeSeconds = time,
            .pathOffset = run.pathOffset,
            .pathLength = runLength + tail,
            .seed = streamSeed,
            .startFade = run.fromEmitter ? 0.10f : 0.0f,
            .endFade = open ? std::min(config::beamOpenTailFade, runLength + tail)
                : run.end == rules::BeamEnd::Blocked ? 0.07f : 0.0f,
            .startFlare = run.fromEmitter ? 1.0f : 0.0f,
            .endFlare = run.end == rules::BeamEnd::Blocked ? 1.0f : 0.0f,
            .lightLength = runLength,
            .flowSpeed = config::beamFlowSpeed,
            .streakStrength = config::beamStreakStrength,
        };
        appendRibbon(frame, run.from, run.to + direction * tail, color,
            config::beamOpacity, stream, false);
        // Inside rock the ribbon is hidden with everything else in there.
        // Drawn again over the rock, faintly, it shows where the light goes.
        for (const Vec2 stretch : run.terrain) {
            RenderFrameData::BeamStream inside = stream;
            inside.pathOffset = run.pathOffset + stretch.x;
            inside.pathLength = stretch.y - stretch.x;
            inside.startFade = 0.12f;
            inside.endFade = 0.12f;
            inside.startFlare = 0.0f;
            inside.endFlare = 0.0f;
            inside.lightLength = 0.0f;
            appendRibbon(frame, run.from + direction * stretch.x,
                run.from + direction * stretch.y, color,
                config::beamOpacity * config::beamInTerrainOpacity, inside, true);
        }

        appendMotes(frame, textures, run.from, direction,
            runLength + std::min(tail, 2.0f), color, time, seed + 11U * ordinal);
        if (run.fromEmitter) {
            appendSprite(frame, textures.glow, run.from + direction * 0.04f, 0.64f,
                tinted(color, 0.50f), 0.85f, 3.0f, 0.0f, cloudOrder);
            appendMouthSparks(frame, textures, run.from, direction, color, time, seed);
        }
        if (run.end == rules::BeamEnd::Blocked) {
            appendImpact(frame, textures, run.to, direction, color, time,
                seed + 1009U * ordinal);
        } else if (run.end == rules::BeamEnd::Mirror) {
            appendMirrorGlint(frame, textures, run.to, color, time,
                seed + 2003U * ordinal);
        }
    }
    for (const Touch& touch : touches_) {
        appendTouch(frame, textures, touch, time, touch.inTerrain);
    }
}

void BeamEffectSystem::reset()
{
    runs_ = {};
    touches_ = {};
}

} // namespace sokoban
