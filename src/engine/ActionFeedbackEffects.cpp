#include "engine/ActionFeedbackEffects.hpp"

#include "engine/ActionFeedbackConfig.hpp"
#include "engine/AssetManifest.hpp"
#include "engine/BeamConfig.hpp"
#include "engine/Profiler.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>

namespace sokoban {
namespace {

// How far above the ground a puff starts. A billboard leans back with the
// camera, and one that starts on the ground has its lower edge under it.
constexpr float dustLift = 0.1f;
// A footstep's puff is small and has to sit at the foot: lifted as far as
// the others, it would hang over the heel from above and behind it.
constexpr float footstepLift = 0.06f;
// A shoe is drawn round the bone a footstep is measured at. A puff raised
// at the bone is inside the shoe, and is not seen until the hero has run on
// and left it behind, which looks like dust raised late. It comes out from
// under the shoe's outer edge instead, about this far from the bone.
constexpr float footstepSoleEdge = 0.05f;

// The box of velocities whose speed along `heading` lies in `along`, to its
// right in `across`, and upward in `up`. The heading is one of the four grid
// directions, so its right is one too, and a range of speeds along either is
// a range along one world axis.
struct VelocityBox {
    Vec3 minimum {};
    Vec3 maximum {};
};

VelocityBox velocityBox(Vec2 heading, Vec2 along, Vec2 across, Vec2 up)
{
    const Vec2 right { heading.y, -heading.x };
    const auto low = [](float axis, Vec2 range) {
        return std::min(axis * range.x, axis * range.y);
    };
    const auto high = [](float axis, Vec2 range) {
        return std::max(axis * range.x, axis * range.y);
    };
    return {
        .minimum = { low(heading.x, along) + low(right.x, across),
            low(heading.y, along) + low(right.y, across), up.x },
        .maximum = { high(heading.x, along) + high(right.x, across),
            high(heading.y, along) + high(right.y, across), up.y },
    };
}

std::span<const RenderTexture> only(const RenderTexture& texture)
{
    return { &texture, 1 };
}

// Lets a round glow be drawn as a line: its ends stay round and only its middle
// is stretched, so that lines that overlap a little look like one.
constexpr NineSlice roundEnds = NineSlice::symmetricFitTargetWidth({ 0.0f, 0.49f });

} // namespace

ActionFeedbackEffects::ActionFeedbackEffects(const AssetManifest& manifest)
{
    glowTexture_ = manifest.findTextureIdByName(config::beamGlowTextureName);
    sparkleTexture_ = manifest.findTextureIdByName(config::beamSparkleTextureName);
    // Dust is something the game can do without: a manifest draws it with
    // the sprites it declares, and with none of them draws none.
    textures_.reserve(config::actionFeedbackDustTextureNames.size());
    for (std::string_view name : config::actionFeedbackDustTextureNames) {
        if (const RenderTexture texture = manifest.findTextureIdByName(name);
            !texture.isNone()) {
            textures_.push_back(texture);
        }
    }

    const auto sprites = [](RenderTexture texture) {
        return texture.isNone() ? std::vector<RenderTexture> {} : std::vector { texture };
    };
    const Vec3 violet = config::witchSwapColor;
    const Vec3 pale = lerp(violet, { 1.0f, 1.0f, 1.0f }, 0.5f);
    swapFlash_ = {
        .textures = sprites(glowTexture_),
        .color = { violet.x, violet.y, violet.z, 0.75f },
        .lifetimeSeconds = { 0.26f, 0.32f },
        .initialSize = { 0.70f, 0.80f },
        .finalSize = { 1.35f, 1.50f },
    };
    // Hangs where a unit was, and thins out upward.
    swapMist_ = {
        .textures = textures_,
        .color = { violet.x, violet.y, violet.z, 0.34f },
        .particleCount = 7,
        .lifetimeSeconds = { 0.50f, 0.95f },
        .initialSize = { 0.26f, 0.40f },
        .finalSize = { 0.62f, 0.88f },
        .spawnRadius = 0.26f,
        .minimumVelocity = { -0.16f, -0.16f, 0.10f },
        .maximumVelocity = { 0.16f, 0.16f, 0.55f },
        .minimumAngularVelocity = -1.4f,
        .maximumAngularVelocity = 1.4f,
    };
    swapMotes_ = {
        .textures = sprites(sparkleTexture_),
        .color = { pale.x, pale.y, pale.z, 1.0f },
        .particleCount = 16,
        .lifetimeSeconds = { 0.45f, 1.05f },
        .initialSize = { 0.07f, 0.15f },
        .finalSize = { 0.01f, 0.02f },
        .spawnRadius = 0.42f,
        .minimumVelocity = { -0.35f, -0.35f, 0.25f },
        .maximumVelocity = { 0.35f, 0.35f, 1.10f },
        .minimumAngularVelocity = -3.0f,
        .maximumAngularVelocity = 3.0f,
    };
    swapWisp_ = {
        .textures = sprites(glowTexture_),
        .color = { violet.x, violet.y, violet.z, 0.30f },
        .lifetimeSeconds = { 0.30f, 0.55f },
        .initialSize = { 0.55f, 0.70f },
        .finalSize = { 0.25f, 0.35f },
        .spawnRadius = 0.08f,
        .minimumVelocity = { -0.08f, -0.08f, 0.02f },
        .maximumVelocity = { 0.08f, 0.08f, 0.20f },
    };
    swapSpark_ = {
        .textures = sprites(sparkleTexture_),
        .color = { pale.x, pale.y, pale.z, 0.95f },
        .lifetimeSeconds = { 0.35f, 0.75f },
        .initialSize = { 0.06f, 0.12f },
        .finalSize = { 0.01f, 0.02f },
        .spawnRadius = 0.16f,
        .minimumVelocity = { -0.25f, -0.25f, -0.05f },
        .maximumVelocity = { 0.25f, 0.25f, 0.45f },
        .minimumAngularVelocity = -3.0f,
        .maximumAngularVelocity = 3.0f,
    };
    for (auto* effect : { &swapFlash_, &swapMotes_, &swapWisp_, &swapSpark_ }) {
        effect->emissiveStrength = config::witchSwapEmissiveStrength;
    }
    swapMist_.emissiveStrength = config::witchSwapEmissiveStrength * 0.35f;
}

void ActionFeedbackEffects::ring(ParticleSystem& particles, Vec3 center, float radius,
    uint32_t pieces, const ParticleRibbonDefinition& ribbon) const
{
    const auto at = [&](uint32_t piece) {
        const float angle = static_cast<float>(piece) * twoPi / static_cast<float>(pieces);
        return center + Vec3 { std::cos(angle) * radius, std::sin(angle) * radius, 0.0f };
    };
    for (uint32_t piece = 0; piece < pieces; ++piece) {
        // A little over each other, so that no gap shows between two.
        const Vec3 from = at(piece);
        const Vec3 along = (at(piece + 1) - from) * 0.25f;
        particles.emitRibbon(from - along, at(piece + 1) + along, ribbon);
    }
}

// Where one of the two goes up in light, and where it comes together again.
void ActionFeedbackEffects::swapEnd(ParticleSystem& particles, const GameplayFeedbackCue& cue) const
{
    const Vec3 center = cue.position + Vec3 { 0.0f, 0.0f, 0.5f };
    particles.emit(center, swapFlash_);
    particles.emit(center, swapMist_);
    particles.emit(center, swapMotes_);
    if (cue.kind != GameplayFeedback::SwapArrive) return;
    // Two circles on the ground that it steps out of.
    for (const float radius : { 0.36f, 0.50f }) {
        ring(particles, cue.position + Vec3 { 0.0f, 0.0f, 0.04f }, radius, 20, {
            .texture = glowTexture_,
            .color = { cue.color.x, cue.color.y, cue.color.z, 0.8f },
            .emissiveStrength = config::witchSwapEmissiveStrength,
            .textureNineSlice = roundEnds,
            .width = radius < 0.4f ? 0.06f : 0.10f,
            .lifetimeSeconds = 0.65f,
            .fullLength = true,
            .fades = true,
        });
    }
}

// Two threads wound round the way of the unit, knotted with light.
void ActionFeedbackEffects::swapTrail(ParticleSystem& particles, const GameplayFeedbackCue& cue) const
{
    const Vec3 center = cue.position + Vec3 { 0.0f, 0.0f, 0.5f };
    const Vec2 heading = cue.direction;
    const bool level = length(heading) > 0.5f;
    const auto thread = [&](float side, float back) {
        const Vec3 at = center - Vec3 { heading.x * back, heading.y * back, 0.0f };
        // By place, so that the next knot goes on where this one ends, and
        // uneven, so that they drift like smoke and not like a screw.
        const float place = level ? at.x * heading.x + at.y * heading.y : at.z;
        const float turn = place * 3.1f + std::sin(place * 1.9f + side) * 0.9f;
        const float reach = side * (0.24f + 0.10f * std::sin(place * 2.7f + side * 2.0f));
        const float sway = std::cos(turn) * reach;
        const float rise = std::sin(turn) * reach;
        return level ? at + Vec3 { -heading.y * sway, heading.x * sway, rise }
                     : at + Vec3 { sway, rise, 0.0f };
    };
    particles.emit(center, swapWisp_);
    for (const float side : { -1.0f, 1.0f }) {
        const Vec3 knot = thread(side, 0.0f);
        particles.emit(knot, swapSpark_);
        if (!level) continue;
        // In short pieces, so that it bends and has no corners.
        constexpr int pieces = 3;
        constexpr float piece = config::witchSwapTrailSpacing / static_cast<float>(pieces);
        for (int index = 0; index < pieces; ++index) {
            const float back = piece * static_cast<float>(index);
            particles.emitRibbon(thread(side, back + piece * 1.3f), thread(side, back), {
                .texture = glowTexture_,
                .color = { cue.color.x, cue.color.y, cue.color.z, 0.9f },
                .emissiveStrength = config::witchSwapEmissiveStrength,
                .textureNineSlice = roundEnds,
                .width = 0.085f,
                .lifetimeSeconds = 0.55f,
                .fullLength = true,
                .fades = true,
            });
        }
    }
}

void ActionFeedbackEffects::teleport(
    ParticleSystem& particles, const GameplayFeedbackCue& cue) const
{
    const float size = config::actionFeedbackTeleportSize;
    const float seconds = config::actionFeedbackTeleportSeconds;
    const float radiance = config::actionFeedbackTeleportEmissiveStrength;
    const Vec3 center { cue.position.x, cue.position.y, cue.position.z + 0.65f * size };
    const Vec4 color { cue.color.x, cue.color.y, cue.color.z, 1.0f };

    // The soft expanding poof is short enough to leave the arriving hero
    // visible. The electrical filaments below give it its sharper silhouette.
    particles.emit(center, textures_, {
        .color = { color.x, color.y, color.z, 0.62f },
        .emissiveStrength = radiance * 0.65f,
        .particleCount = 6,
        .lifetimeSeconds = { seconds * 0.7f, seconds },
        .initialSize = { 0.40f * size, 0.50f * size },
        .finalSize = { 0.72f * size, 0.90f * size },
        .spawnRadius = 0.25f * size,
        .minimumVelocity = { -0.18f * size, -0.18f * size, 0.10f * size },
        .maximumVelocity = { 0.18f * size, 0.18f * size, 0.30f * size },
        .minimumAngularVelocity = -1.8f,
        .maximumAngularVelocity = 1.8f,
    });
    if (!glowTexture_.isNone()) {
        particles.emit(center, only(glowTexture_), {
            .color = { color.x, color.y, color.z, 0.8f },
            .emissiveStrength = radiance,
            .lifetimeSeconds = { seconds * 0.5f, seconds * 0.65f },
            .initialSize = { 0.44f * size, 0.58f * size },
            .finalSize = { 0.78f * size, 0.90f * size },
        });
    }

    const float phase = cue.position.x * 1.37f + cue.position.y * 2.13f;
    for (uint32_t arm = 0; arm < 6; ++arm) {
        const float angle = phase + static_cast<float>(arm) *
            twoPi / 6.0f;
        const Vec2 out { std::cos(angle), std::sin(angle) };
        const Vec2 side { -out.y, out.x };
        const float lift = static_cast<float>(arm % 3) * 0.11f - 0.11f;
        const auto point = [&](float radial, float sideways, float vertical) {
            return Vec3 {
                center.x + (out.x * radial + side.x * sideways) * size,
                center.y + (out.y * radial + side.y * sideways) * size,
                center.z + (lift + vertical) * size,
            };
        };
        const std::array points {
            point(0.12f, 0.0f, -0.03f), point(0.28f, 0.09f, 0.09f),
            point(0.43f, -0.08f, 0.01f), point(0.65f, 0.03f, 0.16f),
        };
        // Three short pieces make one jagged branch, rather than a straight
        // radial ray. Each dies in a flash, while the poof finishes fading.
        for (std::size_t segment = 1; segment < points.size(); ++segment) {
            particles.emitRibbon(points[segment - 1], points[segment], {
                .texture = glowTexture_,
                .color = color,
                .emissiveStrength = radiance,
                .width = 0.045f * size,
                .lifetimeSeconds = seconds * (0.55f + 0.10f * static_cast<float>(arm % 3)),
                .fullLength = true,
            });
        }
        if (!sparkleTexture_.isNone()) {
            const VelocityBox box = velocityBox(out,
                { 0.75f * size, 1.30f * size },
                { -0.15f * size, 0.15f * size },
                { 0.10f * size, 0.65f * size });
            particles.emit(point(0.24f, 0.0f, 0.0f), only(sparkleTexture_), {
                .color = color,
                .emissiveStrength = radiance,
                .particleCount = 2,
                .lifetimeSeconds = { seconds * 0.4f, seconds * 0.8f },
                .initialSize = { 0.06f * size, 0.09f * size },
                .finalSize = { 0.01f * size, 0.02f * size },
                .initialSizeScale = { 2.3f, 0.5f },
                .finalSizeScale = { 1.2f, 0.4f },
                .billboardAlignment = { out.x, out.y, 0.25f },
                .spawnRadius = 0.04f * size,
                .minimumVelocity = box.minimum,
                .maximumVelocity = box.maximum,
            });
        }
    }
}

void ActionFeedbackEffects::teleportBlocked(
    ParticleSystem& particles, const GameplayFeedbackCue& cue) const
{
    const float size = config::actionFeedbackTeleportBlockedSize;
    const float seconds = config::actionFeedbackTeleportBlockedSeconds;
    const float radiance = config::actionFeedbackTeleportBlockedEmissiveStrength;
    const Vec3 red = config::actionFeedbackTeleportBlockedColor;
    const Vec4 color { red.x, red.y, red.z, 0.9f };
    const Vec3 center { cue.position.x, cue.position.y, cue.position.z + 0.65f * size };
    // This marks a rejected destination, rather than matter arriving there.
    // Drawing over the world keeps the failure visible inside solid terrain.
    if (!glowTexture_.isNone()) {
        particles.emit(center, only(glowTexture_), {
            .color = { red.x, red.y, red.z, 0.5f },
            .emissiveStrength = radiance,
            .lifetimeSeconds = { seconds * 0.7f, seconds },
            .initialSize = { 0.38f * size, 0.45f * size },
            .finalSize = { 0.78f * size, 0.90f * size },
            .drawOnTop = true,
        });
    }
    particles.emit(center, textures_, {
        .color = { red.x, red.y, red.z, 0.45f },
        .emissiveStrength = radiance * 0.4f,
        .particleCount = 3,
        .lifetimeSeconds = { seconds * 0.7f, seconds },
        .initialSize = { 0.22f * size, 0.30f * size },
        .finalSize = { 0.42f * size, 0.55f * size },
        .spawnRadius = 0.24f * size,
        .minimumVelocity = { -0.12f * size, -0.12f * size, 0.08f * size },
        .maximumVelocity = { 0.12f * size, 0.12f * size, 0.22f * size },
        .minimumAngularVelocity = -1.2f,
        .maximumAngularVelocity = 1.2f,
        .drawOnTop = true,
    });
    constexpr uint32_t pieces = 8;
    const float turn = twoPi / static_cast<float>(pieces);
    const float phase = cue.position.x * 1.37f + cue.position.y * 2.13f;
    for (uint32_t piece = 0; piece < pieces; ++piece) {
        const float angle = phase + static_cast<float>(piece) * turn;
        const Vec2 out { std::cos(angle), std::sin(angle) };
        const auto ringPoint = [&](float at) {
            return center + Vec3 {
                std::cos(at) * 0.48f * size, std::sin(at) * 0.48f * size, 0.0f };
        };
        // Gaps in the ring and sparks spreading from it read as rejection,
        // distinct from the filled poof of a successful teleport.
        particles.emitRibbon(ringPoint(angle), ringPoint(angle + turn * 0.65f), {
            .texture = glowTexture_,
            .color = color,
            .emissiveStrength = radiance,
            .width = 0.045f * size,
            .lifetimeSeconds = seconds * 0.8f,
            .fullLength = true,
            .drawOnTop = true,
        });
        if (!sparkleTexture_.isNone()) {
            const VelocityBox box = velocityBox(out,
                { 0.4f * size, 0.75f * size },
                { -0.10f * size, 0.10f * size },
                { 0.08f * size, 0.35f * size });
            particles.emit(ringPoint(angle), only(sparkleTexture_), {
                .color = color,
                .emissiveStrength = radiance,
                .lifetimeSeconds = { seconds * 0.65f, seconds },
                .initialSize = { 0.06f * size, 0.09f * size },
                .finalSize = { 0.01f * size, 0.02f * size },
                .initialSizeScale = { 2.0f, 0.55f },
                .finalSizeScale = { 1.0f, 0.4f },
                .billboardAlignment = { out.x, out.y, 0.25f },
                .minimumVelocity = box.minimum,
                .maximumVelocity = box.maximum,
                .drawOnTop = true,
            });
        }
    }
}

void ActionFeedbackEffects::stoneBreak(
    ParticleSystem& particles, const GameplayFeedbackCue& cue) const
{
    const Vec3 center = cue.position + Vec3 { 0.0f, 0.0f, 0.45f };
    // A compact dust cloud hides the final intact pose while the bright,
    // angular fragments fly out of the obstacle's volume.
    particles.emit(center, textures_, {
        .color = { 0.82f, 0.72f, 0.47f, 0.68f },
        .particleCount = 9,
        .lifetimeSeconds = { 0.22f, 0.38f },
        .initialSize = { 0.20f, 0.33f },
        .finalSize = { 0.50f, 0.72f },
        .spawnRadius = 0.23f,
        .minimumVelocity = { -0.45f, -0.45f, 0.20f },
        .maximumVelocity = { 0.45f, 0.45f, 0.60f },
        .minimumAngularVelocity = -2.0f,
        .maximumAngularVelocity = 2.0f,
    });
    if (!sparkleTexture_.isNone()) {
        particles.emit(center, only(sparkleTexture_), {
            .color = { cue.color.x, cue.color.y, cue.color.z, 0.95f },
            .emissiveStrength = 1.8f,
            .particleCount = 14,
            .lifetimeSeconds = { 0.16f, 0.34f },
            .initialSize = { 0.07f, 0.13f },
            .finalSize = { 0.01f, 0.02f },
            .initialSizeScale = { 1.8f, 0.6f },
            .spawnRadius = 0.30f,
            .minimumVelocity = { -1.8f, -1.8f, 0.35f },
            .maximumVelocity = { 1.8f, 1.8f, 1.8f },
            .minimumAngularVelocity = -8.0f,
            .maximumAngularVelocity = 8.0f,
        });
    }
}

void ActionFeedbackEffects::puff(
    ParticleSystem& particles,
    Vec3 origin,
    uint32_t count,
    Vec3 minimumVelocity,
    Vec3 maximumVelocity,
    Vec2 initialSize,
    Vec2 finalSize,
    float lifetimeShare,
    float opacityShare,
    float spawnRadius,
    float paled) const
{
    const float size = config::actionFeedbackDustSize;
    const float seconds = config::actionFeedbackDustSeconds * lifetimeShare;
    const auto pale = [&](float channel) {
        return channel + (1.0f - channel) * std::clamp(paled, 0.0f, 1.0f);
    };
    particles.emit(origin, textures_, {
        .color = {
            pale(config::actionFeedbackDustColor.x),
            pale(config::actionFeedbackDustColor.y),
            pale(config::actionFeedbackDustColor.z),
            std::clamp(config::actionFeedbackDustOpacity * opacityShare, 0.0f, 1.0f),
        },
        .particleCount = count,
        .lifetimeSeconds = { seconds * 0.65f, seconds },
        .initialSize = { initialSize.x * size, initialSize.y * size },
        .finalSize = { finalSize.x * size, finalSize.y * size },
        .spawnRadius = spawnRadius,
        .minimumVelocity = minimumVelocity,
        .maximumVelocity = maximumVelocity,
        .minimumAngularVelocity = -1.2f,
        .maximumAngularVelocity = 1.2f,
    });
}

void ActionFeedbackEffects::emit(
    ParticleSystem& particles, const GameplayFeedbackCue& cue) const
{
    SOKOBAN_PROFILE_SCOPE("Effects.Action feedback");
    if (!config::actionFeedbackEnabled ||
        (cue.kind != GameplayFeedback::Teleport &&
            cue.kind != GameplayFeedback::TeleportBlocked &&
            cue.kind != GameplayFeedback::StoneBreak &&
            cue.kind != GameplayFeedback::SwapLeave && cue.kind != GameplayFeedback::SwapTrail &&
            cue.kind != GameplayFeedback::SwapArrive &&
            textures_.empty())) {
        return;
    }
    const float strength = std::clamp(cue.strength, 0.0f, 1.0f);
    const Vec2 heading = cue.direction;
    const Vec2 right { heading.y, -heading.x };
    const Vec3 ground { cue.position.x, cue.position.y, cue.position.z + dustLift };
    switch (cue.kind) {
    case GameplayFeedback::Teleport:
        teleport(particles, cue);
        break;
    case GameplayFeedback::TeleportBlocked:
        teleportBlocked(particles, cue);
        break;
    case GameplayFeedback::StoneBreak:
        stoneBreak(particles, cue);
        break;
    case GameplayFeedback::SwapLeave:
    case GameplayFeedback::SwapArrive:
        swapEnd(particles, cue);
        break;
    case GameplayFeedback::SwapTrail:
        swapTrail(particles, cue);
        break;
    case GameplayFeedback::PushOff:
        // From under the stone's two sides, toward its rear, back the way it
        // came and out to the side: the hero is right behind it and would
        // hide a puff there. Three along each side, the rearmost the
        // largest, so that the stone leaves a short trail as it pulls away
        // and not one blot.
        for (const float side : { -1.0f, 1.0f }) {
            const VelocityBox box = velocityBox(heading, { -0.55f, -0.2f },
                side < 0.0f ? Vec2 { -0.5f, -0.15f } : Vec2 { 0.15f, 0.5f },
                { 0.15f, 0.4f });
            for (const Vec2 puffAt : { Vec2 { 0.38f, 1.0f }, Vec2 { 0.2f, 0.84f },
                     Vec2 { 0.02f, 0.68f } }) {
                const float back = puffAt.x;
                const float grown = puffAt.y;
                puff(particles,
                    { ground.x + right.x * side * 0.44f - heading.x * back,
                      ground.y + right.y * side * 0.44f - heading.y * back, ground.z },
                    1, box.minimum, box.maximum,
                    { 0.2f * grown, 0.28f * grown }, { 0.44f * grown, 0.58f * grown },
                    0.8f, 1.0f);
            }
        }
        break;
    case GameplayFeedback::Landing: {
        // A ring that runs out from under the unit, more of it and faster
        // the harder it came down. Where around the ring the first puff
        // sits comes from where the unit landed, so that two landings side
        // by side are not copies of each other.
        const uint32_t count = 6U + static_cast<uint32_t>(std::lround(5.0f * strength));
        const float turn = cue.position.x * 2.399f + cue.position.y * 3.713f;
        const float phase = turn - std::floor(turn);
        const float speed = 0.4f + 0.45f * strength;
        const float grown = 0.6f + 0.4f * strength;
        // It starts at the unit's edge, not under it: a puff inside a stone
        // is a puff nobody sees. A hero is the lighter and the narrower.
        const float edge = 0.18f + 0.3f * strength;
        for (uint32_t index = 0; index < count; ++index) {
            const float angle = (static_cast<float>(index) + phase) /
                static_cast<float>(count) * twoPi;
            const Vec2 out { std::cos(angle), std::sin(angle) };
            puff(particles,
                { ground.x + out.x * edge, ground.y + out.y * edge, ground.z },
                1,
                { std::min(out.x * speed * 0.7f, out.x * speed),
                  std::min(out.y * speed * 0.7f, out.y * speed), 0.1f },
                { std::max(out.x * speed * 0.7f, out.x * speed),
                  std::max(out.y * speed * 0.7f, out.y * speed), 0.3f },
                { 0.22f * grown, 0.3f * grown }, { 0.46f * grown, 0.64f * grown },
                1.0f, 1.0f);
        }
        break;
    }
    case GameplayFeedback::Bump:
        // Small, at the foot of whatever was in the way, and off to both
        // sides of it.
        for (const float side : { -1.0f, 1.0f }) {
            const VelocityBox box = velocityBox(heading, { -0.3f, -0.05f },
                side < 0.0f ? Vec2 { -0.4f, -0.12f } : Vec2 { 0.12f, 0.4f },
                { 0.2f, 0.45f });
            puff(particles,
                { ground.x + right.x * side * 0.12f - heading.x * 0.06f,
                  ground.y + right.y * side * 0.12f - heading.y * 0.06f, ground.z },
                2, box.minimum, box.maximum,
                { 0.1f, 0.15f }, { 0.22f, 0.3f }, 0.6f, 0.8f);
        }
        break;
    case GameplayFeedback::Footstep: {
        // One small puff where the foot came down, low to the ground and
        // staying nearly where it rose: the foot is what moves on. It is
        // there to be noticed once and then not again. A puff this small in
        // the dust's own colour is lost against ground in the sun, so it is
        // paler than the rest.
        const float grown = config::actionFeedbackFootstepSize;
        if (!(grown > 0.0f)) {
            break;
        }
        const VelocityBox box = velocityBox(heading, { -0.12f, 0.04f },
            { -0.06f, 0.06f }, { 0.08f, 0.2f });
        puff(particles,
            { cue.position.x + cue.outward.x * footstepSoleEdge,
                cue.position.y + cue.outward.y * footstepSoleEdge,
                cue.position.z + footstepLift },
            1, box.minimum, box.maximum,
            { 0.11f * grown, 0.15f * grown }, { 0.24f * grown, 0.32f * grown },
            0.6f, 0.9f, 0.015f, 0.5f);
        break;
    }
    }
}

} // namespace sokoban
