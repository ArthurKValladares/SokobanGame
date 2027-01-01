#include "engine/EffectLights.hpp"
#include "engine/Profiler.hpp"

#include "engine/EffectLightConfig.hpp"
#include "engine/ParticleConfig.hpp"
#include "engine/PresentationSettings.hpp"
#include "engine/render/IsoScenePreparer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>

namespace sokoban {
namespace {

// In the order they give way to each other when a frame runs out of lights.
enum class Glow : uint8_t {
    // The second light of a long beam or a long jet of fire, which every
    // other glowing thing's first light comes before.
    BeamReach,
    FlameReach,
    Gate,
    Beam,
    Portal,
    Flame,
};

struct Candidate {
    Glow kind = Glow::Gate;
    Vec3 position {};
    Vec3 color {};
    // How bright it is while it burns steadily, which is what decides the
    // lights a crowded frame keeps, and what this frame's flicker leaves of
    // that. Chosen by what flickers, the lights would trade places many
    // times a second.
    float intensity = 0.0f;
    float flicker = 1.0f;
    float range = 1.0f;
    // How many glowing things this light stands for.
    uint32_t members = 1;
};

// More than a view ever holds. What does not fit is left dark.
constexpr std::size_t candidateCapacity = 96;

// How far inside a portal's doorway its light stands, along the beam, and
// how close two gate cells are to share a light: neighbours, diagonal ones
// too.
constexpr float portalLightInset = 0.45f;
constexpr float gateMergeDistance = 1.5f;
// A light this dim lights nothing worth a slot.
constexpr float faintestLight = 0.02f;
// A jet of fire longer than this has two lights, since light falls off
// with the square of the distance and one in the middle leaves both ends
// dark. The first stands toward the far end, where the fire lands, and
// lights alone when the frame has none to spare; the second stands toward
// the nozzle. Over half a tile either side of that length the one becomes
// two by degrees, so that a jet growing out of its nozzle, or cut short by
// a block pushed into it, has no length at which its light jumps.
constexpr float longFlame = 3.5f;
constexpr float longFlameBlend = 0.5f;
constexpr float flameLightPlace = 0.5f;
constexpr float longFlameFarLightPlace = 0.68f;
constexpr float longFlameNearLightPlace = 0.22f;

// The colour's hue at full strength, so that a light's intensity says how
// bright it is and its colour only which colour.
[[nodiscard]] Vec3 hue(Vec3 color)
{
    const float strongest = std::max({ color.x, color.y, color.z });
    if (strongest <= 0.0001f) {
        return { 1.0f, 1.0f, 1.0f };
    }
    return { color.x / strongest, color.y / strongest, color.z / strongest };
}

[[nodiscard]] float distanceBetween(Vec3 a, Vec3 b)
{
    const Vec3 d { a.x - b.x, a.y - b.y, a.z - b.z };
    return std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
}

[[nodiscard]] bool similarColor(Vec3 a, Vec3 b)
{
    return gridDistance(a, b) < 0.15f;
}

struct Candidates {
    std::array<Candidate, candidateCapacity> items {};
    std::size_t count = 0;

    void add(const Candidate& candidate)
    {
        if (count < items.size() && candidate.intensity > faintestLight) {
            items[count++] = candidate;
        }
    }
};

void collectFlames(
    const RenderFrameData& frame, const EffectLightSetup& setup, Candidates& out)
{
    // A stretch of fire is a tube from one point to another, and a jet that
    // passes through a portal is two stretches in two places.
    for (const RenderFrameData::FlameVolume& flame : frame.flameVolumes) {
        const float length = distanceBetween(flame.start, flame.end);
        if (length < 0.05f) {
            continue;
        }
        // The fire shimmers, and its light with it: two slow waves that
        // seldom line up, on the flame's own clock and seed so that two
        // turrets do not pulse together.
        const float time = flame.flow.timeSeconds;
        const float shimmer = 0.5f + 0.5f *
            std::sin(time * 17.0f + flame.flow.seed * 3.1f) *
            std::sin(time * 7.3f + flame.flow.seed);
        // A jet still growing out of the nozzle lights as far as it has
        // grown.
        const float intensity = setup.flameIntensity *
            std::clamp(flame.color.w, 0.0f, 1.0f) *
            std::min(length, 1.0f);
        const float flicker =
            1.0f - std::clamp(setup.flameFlicker, 0.0f, 1.0f) * shimmer;
        // Nought for a short jet and one for a long one.
        const float t = std::clamp(
            (length - (longFlame - longFlameBlend)) / (2.0f * longFlameBlend),
            0.0f, 1.0f);
        const float split = smoothstep(t);
        // One light stands for a length of fire, so it reaches further the
        // more of the jet it has to cover: all of it, or half.
        const float range = setup.flameRange + length * (1.0f - 0.5f * split) / 3.0f;
        const auto light = [&](Glow kind, float place, float share) {
            out.add({
                .kind = kind,
                .position = {
                    flame.start.x + (flame.end.x - flame.start.x) * place,
                    flame.start.y + (flame.end.y - flame.start.y) * place,
                    flame.start.z + (flame.end.z - flame.start.z) * place,
                },
                .color = setup.flameColor,
                .intensity = intensity * share,
                .flicker = flicker,
                .range = range,
            });
        };
        light(Glow::Flame, flameLightPlace +
            (longFlameFarLightPlace - flameLightPlace) * split, 1.0f);
        light(Glow::FlameReach, longFlameNearLightPlace, split);
    }
}

void collectBeams(
    const RenderFrameData& frame, const EffectLightSetup& setup, Candidates& out)
{
    // A run of a beam is a ribbon among the particles (BeamEffectSystem),
    // from one end of its direction to the other, and says itself how much
    // of that length is light on the board.
    for (const RenderFrameData::Particle& particle : frame.particles) {
        if (!particle.beamStream || particle.beamStream->lightLength < 0.05f) {
            continue;
        }
        const Vec3 direction = normalize(particle.billboardAlignment);
        const Vec3 start = particle.position - direction * (particle.size.y * 0.5f);
        const float length = std::min(particle.beamStream->lightLength, particle.size.y);
        const float intensity = setup.beamIntensity *
            std::clamp(particle.color.w, 0.0f, 1.0f) * std::min(length, 1.0f);
        // As for a flame: one light for a short run, two by degrees for a
        // long one, each reaching further the more beam it stands for.
        const float t = std::clamp(
            (length - (longFlame - longFlameBlend)) / (2.0f * longFlameBlend),
            0.0f, 1.0f);
        const float split = smoothstep(t);
        const float range = setup.beamRange + length * (1.0f - 0.5f * split) / 3.0f;
        const auto light = [&](Glow kind, float place, float share) {
            out.add({
                .kind = kind,
                .position = start + direction * (length * place),
                .color = hue({ particle.color.x, particle.color.y, particle.color.z }),
                .intensity = intensity * share,
                .range = range,
            });
        };
        light(Glow::Beam, flameLightPlace +
            (longFlameFarLightPlace - flameLightPlace) * split, 1.0f);
        light(Glow::BeamReach, longFlameNearLightPlace, split);
    }
}

void collectPortals(
    const RenderFrameData& frame, const EffectLightSetup& setup, Candidates& out)
{
    // A portal's doorway is one upright face (appendPortalVisual), whose
    // normal points out of the cell the portal belongs to. Its beam runs
    // the other way, into the cell, and the light stands in the beam.
    for (const RenderFrameData::IsoFace& face : frame.isoFaces) {
        if (face.effect != RenderSurfaceEffect::PortalEnergy || face.isResizePreview) {
            continue;
        }
        Vec3 center {};
        for (const Vec3 vertex : face.vertices) {
            center = { center.x + vertex.x * 0.25f,
                center.y + vertex.y * 0.25f,
                center.z + vertex.z * 0.25f };
        }
        out.add({
            .kind = Glow::Portal,
            .position = {
                center.x - face.normal.x * portalLightInset,
                center.y - face.normal.y * portalLightInset,
                center.z - face.normal.z * portalLightInset,
            },
            .color = hue({ face.color.x, face.color.y, face.color.z }),
            .intensity = setup.portalIntensity * std::clamp(face.color.w, 0.0f, 1.0f),
            .range = setup.portalRange,
        });
    }
}

void collectGates(
    const RenderFrameData& frame, const EffectLightSetup& setup, Candidates& out)
{
    // A gate's energy is a run of tiles for one cell, and the first is the
    // shell that fills the cell (appendGateEffect). Its alpha is the shell's
    // own times how far the gate has closed, which is how bright it lights.
    std::optional<GridPosition3> previous;
    for (const RenderFrameData::Tile& tile : frame.tiles) {
        const bool enemy = tile.effect == RenderSurfaceEffect::EnemyGateEnergy;
        if (!enemy && tile.effect != RenderSurfaceEffect::GateEnergy) {
            continue;
        }
        if (previous && *previous == tile.cell) {
            continue;
        }
        previous = tile.cell;
        // An open gate has a frame and no shell, and lights nothing.
        if (std::min(tile.size.x, tile.size.y) < 0.5f) continue;
        // One that is still coming out of the floor lights as far as it is out.
        constexpr float whole = 1.0f - 2.0f * config::gateEnergyInset;
        const float risen = std::clamp(tile.height / whole, 0.0f, 1.0f);
        const float shellAlpha = enemy
            ? config::enemyGateEnergyShellAlpha
            : config::gateEnergyShellAlpha;
        out.add({
            .kind = Glow::Gate,
            .position = {
                tile.position.x + tile.size.x * 0.5f,
                tile.position.y + tile.size.y * 0.5f,
                tile.baseElevation + tile.height * 0.5f,
            },
            .color = hue({ tile.color.x, tile.color.y, tile.color.z }),
            .intensity = setup.gateIntensity *
                std::clamp(tile.color.w / shellAlpha, 0.0f, 1.0f) * risen,
            .range = setup.gateRange,
        });
    }
}

// Gate cells that touch and share a colour share a light, at the middle of
// them: a wall of gate is one glowing thing, and would otherwise take every
// light the frame has.
void mergeGates(Candidates& candidates)
{
    for (std::size_t index = 0; index < candidates.count;) {
        Candidate& candidate = candidates.items[index];
        bool merged = false;
        if (candidate.kind == Glow::Gate) {
            for (std::size_t earlier = 0; earlier < index && !merged; ++earlier) {
                Candidate& group = candidates.items[earlier];
                if (group.kind != Glow::Gate ||
                    !similarColor(group.color, candidate.color) ||
                    distanceBetween(group.position, candidate.position) >
                        gateMergeDistance) {
                    continue;
                }
                const float share = 1.0f / static_cast<float>(group.members + 1);
                group.position = {
                    group.position.x + (candidate.position.x - group.position.x) * share,
                    group.position.y + (candidate.position.y - group.position.y) * share,
                    group.position.z + (candidate.position.z - group.position.z) * share,
                };
                group.intensity = std::max(group.intensity, candidate.intensity);
                ++group.members;
                merged = true;
            }
        }
        if (merged) {
            candidates.items[index] = candidates.items[--candidates.count];
        } else {
            ++index;
        }
    }
    // Each further cell adds a quarter to the light and some reach, up to
    // four: the wall is longer, not hotter.
    for (std::size_t index = 0; index < candidates.count; ++index) {
        Candidate& group = candidates.items[index];
        if (group.kind == Glow::Gate) {
            const float further =
                static_cast<float>(std::min(group.members - 1U, 3U));
            group.intensity *= 1.0f + 0.25f * further;
            group.range += 0.4f * further;
        }
    }
}

// One inside the rectangle the camera frames, falling to nothing a light's
// own range outside it.
[[nodiscard]] float inView(const FramedBoardArea& board, const Candidate& candidate)
{
    const float outsideX = std::max({ board.minimum.x - candidate.position.x,
        candidate.position.x - board.maximum.x, 0.0f });
    const float outsideY = std::max({ board.minimum.y - candidate.position.y,
        candidate.position.y - board.maximum.y, 0.0f });
    const float outside = std::sqrt(outsideX * outsideX + outsideY * outsideY);
    const float t = std::clamp(1.0f - outside / std::max(candidate.range, 0.001f),
        0.0f, 1.0f);
    return smoothstep(t);
}

} // namespace

EffectLightSetup effectLightSetup()
{
    return {
        .limit = config::effectLightsLimit,
        .flameColor = config::effectLightFlameColor,
        .flameIntensity = config::effectLightFlameIntensity,
        .flameRange = config::effectLightFlameRange,
        .flameFlicker = config::effectLightFlameFlicker,
        .portalIntensity = config::effectLightPortalIntensity,
        .portalRange = config::effectLightPortalRange,
        .gateIntensity = config::effectLightGateIntensity,
        .gateRange = config::effectLightGateRange,
        .beamIntensity = config::effectLightBeamIntensity,
        .beamRange = config::effectLightBeamRange,
    };
}

uint32_t appendEffectLights(RenderFrameData& frame, const EffectLightSetup& setup)
{
    SOKOBAN_PROFILE_SCOPE("Effects.Dynamic lights");
    RenderFrameData::Lighting& lighting = frame.lighting;
    const std::size_t taken =
        std::min(lighting.pointLightCount, RenderFrameData::pointLightCapacity);
    const std::size_t room = std::min<std::size_t>(
        setup.limit, RenderFrameData::pointLightCapacity - taken);
    if (room == 0 || frame.viewMode != RenderViewMode::Isometric3D) {
        return 0;
    }

    Candidates candidates;
    collectFlames(frame, setup, candidates);
    collectBeams(frame, setup, candidates);
    collectPortals(frame, setup, candidates);
    collectGates(frame, setup, candidates);
    mergeGates(candidates);

    const FramedBoardArea board = framedBoardArea(frame);
    std::size_t lit = 0;
    for (std::size_t index = 0; index < candidates.count; ++index) {
        Candidate candidate = candidates.items[index];
        candidate.intensity *= inView(board, candidate);
        if (candidate.intensity > faintestLight) {
            candidates.items[lit++] = candidate;
        }
    }
    const auto first = candidates.items.begin();
    const auto last = first + static_cast<std::ptrdiff_t>(lit);
    // The kinds in the order they keep their lights, the brightest of a
    // kind first, and then by place so that a view at rest always chooses
    // the same ones.
    std::sort(first, last, [](const Candidate& a, const Candidate& b) {
        if (a.kind != b.kind) {
            return a.kind > b.kind;
        }
        if (a.intensity != b.intensity) {
            return a.intensity > b.intensity;
        }
        if (a.position.x != b.position.x) {
            return a.position.x < b.position.x;
        }
        if (a.position.y != b.position.y) {
            return a.position.y < b.position.y;
        }
        return a.position.z < b.position.z;
    });

    const std::size_t added = std::min(lit, room);
    for (std::size_t index = 0; index < added; ++index) {
        const Candidate& candidate = candidates.items[index];
        lighting.pointLights[taken + index] = {
            .position = candidate.position,
            .color = candidate.color,
            .intensity = candidate.intensity * candidate.flicker,
            .range = candidate.range,
            .castsShadows = false,
        };
    }
    lighting.pointLightCount = taken + added;
    return static_cast<uint32_t>(added);
}

uint32_t appendEffectLights(
    RenderFrameData& frame, const PresentationSettings& settings)
{
    if (!settings.lighting.effectLightsEnabled) {
        return 0;
    }
    return appendEffectLights(frame, effectLightSetup());
}

} // namespace sokoban
