#include "engine/ParticleSystem.hpp"
#include "engine/Profiler.hpp"

#include <algorithm>
#include <cmath>

namespace sokoban {

ParticleSystem::ParticleSystem()
    : ParticleSystem(std::random_device {}())
{
}

ParticleSystem::ParticleSystem(uint32_t randomSeed)
    : random_(randomSeed)
{
}

void ParticleSystem::emit(
    Vec3 origin,
    const ParticleEffectDefinition& effect,
    float delaySeconds)
{
    emit(origin, effect.textures, effect, delaySeconds);
}

void ParticleSystem::emit(
    Vec3 origin,
    std::span<const RenderTexture> textures,
    const ParticleEffectDefinition& effect,
    float delaySeconds)
{
    SOKOBAN_PROFILE_SCOPE("Effects.Emit particle burst");
    if (textures.empty() || effect.particleCount == 0) {
        return;
    }

    particles_.reserve(particles_.size() + effect.particleCount);
    for (uint32_t i = 0; i < effect.particleCount; ++i) {
        const float angle = randomRange(
            0.0f, twoPi);
        const float radius = std::sqrt(randomRange(0.0f, 1.0f)) *
            std::max(effect.spawnRadius, 0.0f);
        const std::size_t textureIndex = static_cast<std::size_t>(
            random_() % textures.size());
        const float initialSize = std::max(
            randomRange(effect.initialSize.x, effect.initialSize.y),
            0.0f);
        const float finalSize = std::max(
            randomRange(effect.finalSize.x, effect.finalSize.y),
            0.0f);
        particles_.push_back({
            .position = {
                origin.x + std::cos(angle) * radius,
                origin.y + std::sin(angle) * radius,
                origin.z,
            },
            .velocity = {
                randomRange(
                    effect.minimumVelocity.x,
                    effect.maximumVelocity.x),
                randomRange(
                    effect.minimumVelocity.y,
                    effect.maximumVelocity.y),
                randomRange(
                    effect.minimumVelocity.z,
                    effect.maximumVelocity.z),
            },
            .color = effect.color,
            .emissiveStrength = std::max(effect.emissiveStrength, 0.0f),
            .textureNineSlice = sanitizedNineSlice(effect.textureNineSlice),
            .texture = textures[textureIndex],
            .rotationRadians = randomRange(
                0.0f, twoPi),
            .billboardAlignment = effect.billboardAlignment,
            .angularVelocity = randomRange(
                effect.minimumAngularVelocity,
                effect.maximumAngularVelocity),
            .ageSeconds = -std::max(delaySeconds, 0.0f),
            .lifetimeSeconds = std::max(
                randomRange(
                    effect.lifetimeSeconds.x,
                    effect.lifetimeSeconds.y),
                0.001f),
            .initialSize = {
                initialSize * std::max(effect.initialSizeScale.x, 0.0f),
                initialSize * std::max(effect.initialSizeScale.y, 0.0f),
            },
            .finalSize = {
                finalSize * std::max(effect.finalSizeScale.x, 0.0f),
                finalSize * std::max(effect.finalSizeScale.y, 0.0f),
            },
            .drawOnTop = effect.drawOnTop,
            .drawOrder = effect.drawOrder,
        });
        ++frameMetrics_.emittedParticles;
        if (effect.category == ParticleEffectCategory::Smoke) {
            ++frameMetrics_.emittedSmokeParticles;
        }
    }
}

void ParticleSystem::emitTrail(
    Vec3 start,
    Vec3 end,
    const ParticleTrailDefinition& trail,
    float delaySeconds)
{
    SOKOBAN_PROFILE_SCOPE("Effects.Emit particle trail");
    const Vec3 delta {
        end.x - start.x,
        end.y - start.y,
        end.z - start.z,
    };
    const float distance = std::sqrt(
        delta.x * delta.x + delta.y * delta.y + delta.z * delta.z);
    const float spacing = std::max(trail.spacing, 0.01f);
    const uint32_t segmentCount = std::max(
        1U,
        static_cast<uint32_t>(std::ceil(distance / spacing)));
    const float speed = std::max(trail.speed, 0.001f);
    ParticleEffectDefinition sample = trail.particle;
    sample.particleCount = 1;
    sample.spawnRadius = 0.0f;
    sample.billboardAlignment = distance > 0.0001f
        ? Vec3 { delta.x / distance, delta.y / distance, delta.z / distance }
        : Vec3 {};

    for (uint32_t i = 0; i <= segmentCount; ++i) {
        const float progress = static_cast<float>(i) /
            static_cast<float>(segmentCount);
        emit(
            {
                start.x + delta.x * progress,
                start.y + delta.y * progress,
                start.z + delta.z * progress,
            },
            sample,
            std::max(delaySeconds, 0.0f) +
                distance * progress / speed);
    }
}

void ParticleSystem::emitRibbon(
    Vec3 start,
    Vec3 end,
    const ParticleRibbonDefinition& ribbon,
    float delaySeconds)
{
    SOKOBAN_PROFILE_SCOPE("Effects.Emit particle ribbon");
    const Vec3 delta = end - start;
    const float distance = length(delta);
    if (ribbon.texture.isNone() || distance <= 0.0001f ||
        ribbon.width <= 0.0f ||
        (ribbon.fullLength
                ? ribbon.lifetimeSeconds <= 0.0f
                : ribbon.maxLength <= 0.0f)) {
        return;
    }
    ribbons_.push_back({
        .start = start,
        .direction = delta / distance,
        .color = ribbon.color,
        .emissiveStrength = std::max(ribbon.emissiveStrength, 0.0f),
        .textureNineSlice = sanitizedNineSlice(ribbon.textureNineSlice),
        .texture = ribbon.texture,
        .distance = distance,
        .width = ribbon.width,
        .maxLength = ribbon.maxLength,
        .speed = std::max(ribbon.speed, 0.001f),
        .lifetimeSeconds = std::max(ribbon.lifetimeSeconds, 0.001f),
        .revealSeconds = std::max(ribbon.revealSeconds, 0.0f),
        .ageSeconds = -std::max(delaySeconds, 0.0f),
        .fades = ribbon.fades && ribbon.fullLength,
        .fullLength = ribbon.fullLength,
        .flipTextureV = ribbon.flipTextureV,
        .drawOnTop = ribbon.drawOnTop,
        .drawOrder = ribbon.drawOrder,
    });
    ++frameMetrics_.emittedRibbons;
}

void ParticleSystem::update(float dt)
{
    SOKOBAN_PROFILE_SCOPE("Effects.Particle update");
    dt = std::max(dt, 0.0f);
    for (Particle& particle : particles_) {
        const float previousAge = particle.ageSeconds;
        particle.ageSeconds += dt;
        const float activeTime = std::max(particle.ageSeconds, 0.0f) -
            std::max(previousAge, 0.0f);
        particle.position.x += particle.velocity.x * activeTime;
        particle.position.y += particle.velocity.y * activeTime;
        particle.position.z += particle.velocity.z * activeTime;
        particle.rotationRadians += particle.angularVelocity * activeTime;
    }
    std::erase_if(particles_, [](const Particle& particle) {
        return particle.ageSeconds >= particle.lifetimeSeconds;
    });
    for (Ribbon& ribbon : ribbons_) {
        ribbon.ageSeconds += dt;
    }
    std::erase_if(ribbons_, [](const Ribbon& ribbon) {
        if (ribbon.fullLength) {
            return ribbon.ageSeconds >= ribbon.lifetimeSeconds;
        }
        const float finishSeconds =
            (ribbon.distance + ribbon.maxLength) / ribbon.speed;
        return ribbon.ageSeconds >= finishSeconds;
    });
}

void ParticleSystem::reset()
{
    particles_.clear();
    ribbons_.clear();
    frameMetrics_ = {};
}

EffectMetrics ParticleSystem::metrics() const noexcept
{
    EffectMetrics result = frameMetrics_;
    result.activeParticles = static_cast<uint64_t>(particles_.size());
    result.activeRibbons = static_cast<uint64_t>(ribbons_.size());
    return result;
}

void ParticleSystem::appendRenderData(RenderFrameData& frame) const
{
    SOKOBAN_PROFILE_SCOPE("Effects.Particle render data");
    frame.particles.reserve(
        frame.particles.size() + particles_.size() + ribbons_.size());
    for (const Particle& particle : particles_) {
        if (particle.ageSeconds < 0.0f) {
            continue;
        }
        const float progress = std::clamp(
            particle.ageSeconds / particle.lifetimeSeconds, 0.0f, 1.0f);
        const float fade = 1.0f - smoothstep(progress);
        const Vec2 size = lerp(
            particle.initialSize, particle.finalSize, progress);
        Vec4 color = particle.color;
        color.w *= fade;
        frame.particles.push_back({
            .position = particle.position,
            .size = size,
            .rotationRadians = particle.rotationRadians,
            .billboardAlignment = particle.billboardAlignment,
            .color = color,
            .emissiveStrength = particle.emissiveStrength,
            .textureNineSlice = particle.textureNineSlice,
            .texture = particle.texture,
            .drawOnTop = particle.drawOnTop,
            .drawOrder = particle.drawOrder,
        });
    }
    for (const Ribbon& ribbon : ribbons_) {
        if (ribbon.ageSeconds < 0.0f ||
            (!ribbon.fullLength && ribbon.ageSeconds <= 0.0f)) {
            continue;
        }
        const float virtualHead = ribbon.ageSeconds * ribbon.speed;
        const float revealProgress = ribbon.revealSeconds > 0.0f
            ? std::clamp(
                  ribbon.ageSeconds / ribbon.revealSeconds, 0.0f, 1.0f)
            : 1.0f;
        const float headDistance = ribbon.fullLength
            ? ribbon.distance * revealProgress
            : std::min(virtualHead, ribbon.distance);
        const float tailDistance = ribbon.fullLength
            ? 0.0f
            : std::clamp(
                  virtualHead - ribbon.maxLength, 0.0f, ribbon.distance);
        const float visibleLength = headDistance - tailDistance;
        if (visibleLength <= 0.0001f) {
            continue;
        }
        const float centerDistance =
            (headDistance + tailDistance) * 0.5f;
        Vec4 color = ribbon.color;
        if (ribbon.fades) color.w *= 1.0f - std::clamp(ribbon.ageSeconds / ribbon.lifetimeSeconds, 0.0f, 1.0f);
        frame.particles.push_back({
            .position = ribbon.start + ribbon.direction * centerDistance,
            .size = { ribbon.width, visibleLength },
            .billboardAlignment = ribbon.direction,
            .billboardAlignmentUsesY = true,
            .flipTextureV = ribbon.flipTextureV,
            .color = color,
            .emissiveStrength = ribbon.emissiveStrength,
            .textureNineSlice = ribbon.textureNineSlice,
            .texture = ribbon.texture,
            .drawOnTop = ribbon.drawOnTop,
            .drawOrder = ribbon.drawOrder,
        });
    }
}

float ParticleSystem::randomRange(float minimum, float maximum)
{
    if (minimum > maximum) {
        std::swap(minimum, maximum);
    }
    return std::uniform_real_distribution<float>(minimum, maximum)(random_);
}

} // namespace sokoban
