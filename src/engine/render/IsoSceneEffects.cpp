#include "engine/render/IsoSceneParts.hpp"

#include "engine/Profiler.hpp"

#include <algorithm>
#include <cmath>

// Particles, ribbons, flames and beams of light as world-space quads.
namespace sokoban {
namespace {

using isoScene::cameraDepth;

// The quad of one particle: held to the camera's plane, and turned in it
// either by its own angle or so that it lies along its alignment.
PreparedParticle billboard(const RenderFrameData::Particle& source, const IsoRenderLayout& layout)
{
    float cosine = 0.0f;
    float sine = 0.0f;
    float lengthScale = 1.0f;
    const Vec2 alignment {
        dot(source.billboardAlignment, layout.cameraRight),
        dot(source.billboardAlignment, layout.cameraUp),
    };
    const float alignmentLength = length(alignment);
    if (alignmentLength > 0.0001f) {
        if (source.billboardAlignmentUsesY) {
            // up = cameraUp*cosine - cameraRight*sine
            cosine = alignment.y / alignmentLength;
            sine = -alignment.x / alignmentLength;
            // A ribbon's length is measured in world-space along its
            // shot path. Apply the same foreshortening as projecting
            // that path so its head and tail land on their endpoints.
            lengthScale = alignmentLength;
        } else {
            cosine = alignment.x / alignmentLength;
            sine = alignment.y / alignmentLength;
        }
    } else {
        cosine = std::cos(source.rotationRadians);
        sine = std::sin(source.rotationRadians);
    }
    const Vec3 right = layout.cameraRight * (cosine * source.size.x * 0.5f) +
        layout.cameraUp * (sine * source.size.x * 0.5f);
    // A long fire ribbon must meet its real world-space endpoints.
    // Flattening its length into the camera plane moves the nozzle
    // and target after perspective projection, even at the right center.
    // A beam of light is held to its endpoints the same way.
    const bool meetsEndpoints =
        (source.flameStream || source.beamStream) && source.billboardAlignmentUsesY;
    const Vec3 up = meetsEndpoints
        ? normalize(source.billboardAlignment) * (source.size.y * 0.5f)
        : layout.cameraUp * (cosine * source.size.y * lengthScale * 0.5f) +
            layout.cameraRight * (-sine * source.size.y * lengthScale * 0.5f);
    const Vec3 diagonal = right + up;
    return {
        .vertices = {
            source.position - diagonal,
            source.position - up + right,
            source.position + diagonal,
            source.position - right + up,
        },
        .color = source.color,
        .emissiveStrength = source.emissiveStrength,
        .textureNineSlice = source.textureNineSlice,
        .texture = source.texture,
        .depth = cameraDepth(layout, source.position),
        .flipTextureV = source.flipTextureV,
        .waitsForTexture = source.waitsForTexture,
        .drawOnTop = source.drawOnTop,
        .drawOrder = source.drawOrder,
        .flameStream = source.flameStream,
        .beamStream = source.beamStream,
        .beamWidth = source.beamStream ? source.size.x : 0.0f,
    };
}

void appendFlameWisp(
    const RenderFrameData::Particle& source,
    const IsoRenderLayout& layout,
    std::vector<PreparedParticle>& particles,
    int sections)
{
    const auto& curve = *source.flameWisp;
    if (length(curve.control - source.position) + length(curve.end - curve.control) <
        0.0001f) {
        return;
    }
    // Every section shares its complete end edge with the next one. Building
    // separate billboards for curve chords leaves angular gaps and restarts
    // their feathering at each join.
    Vec3 previousCenter = source.position;
    Vec3 previousLeft = source.position;
    Vec3 previousRight = source.position;
    Vec3 previousAcross = layout.cameraRight;
    float traveled = 0.0f;
    for (int section = 1; section <= sections; ++section) {
        const float t = static_cast<float>(section) / static_cast<float>(sections);
        const float oneMinusT = 1.0f - t;
        const Vec3 center = section == sections ? curve.end :
            source.position * (oneMinusT * oneMinusT) +
            curve.control * (2.0f * oneMinusT * t) + curve.end * (t * t);
        const Vec3 tangent = (curve.control - source.position) * oneMinusT +
            (curve.end - curve.control) * t;
        Vec3 across = cross(tangent, layout.cameraPosition - center);
        if (dot(across, across) < 0.000001f) {
            across = previousAcross;
        } else {
            across = normalize(across);
            if (section > 1 && dot(across, previousAcross) < 0.0f) across = -across;
        }
        const float profile = section == sections ? 0.0f :
            std::pow(std::max(std::sin(pi * t), 0.0f), 0.65f) * (1.0f - 0.35f * t);
        const Vec3 halfWidth = across * (source.size.x * 0.5f * profile);
        const Vec3 left = center - halfWidth;
        const Vec3 right = center + halfWidth;
        const float distance = length(center - previousCenter);
        auto flow = *source.flameStream;
        flow.pathOffset += traveled;
        flow.pathLength = distance;
        particles.push_back({
            .vertices = { previousLeft, previousRight, right, left },
            .color = source.color,
            .emissiveStrength = source.emissiveStrength,
            .depth = cameraDepth(layout, (previousCenter + center) * 0.5f),
            .drawOnTop = source.drawOnTop,
            .drawOrder = source.drawOrder,
            .flameStream = flow,
            .flameSurface = { 2.0f, static_cast<float>(section - 1) /
                static_cast<float>(sections), 1.0f / static_cast<float>(sections), 1.0f },
        });
        previousCenter = center;
        previousLeft = left;
        previousRight = right;
        previousAcross = across;
        traveled += distance;
    }
}

void appendFlameVolume(
    const RenderFrameData::FlameVolume& source,
    const IsoRenderLayout& layout,
    std::vector<PreparedParticle>& particles,
    int maximumRings)
{
    const Vec3 delta = source.end - source.start;
    const float distance = length(delta);
    if (distance < 0.0001f || source.radius <= 0.0f || source.color.w <= 0.0f) {
        return;
    }
    const Vec3 axis = delta / distance;
    const Vec3 reference = std::abs(axis.z) < 0.92f
        ? Vec3 { 0.0f, 0.0f, 1.0f } : Vec3 { 0.0f, 1.0f, 0.0f };
    const Vec3 right = normalize(cross(axis, reference));
    const Vec3 up = cross(axis, right);
    constexpr int sides = 16;
    const int capRings = maximumRings < 6 ? 2 : 4;
    const float capLength = std::min(distance * 0.35f,
        source.radius * (source.impactEnd ? 0.35f : 0.9f));
    const float bodyLength = distance - capLength;
    const float impactFadeLength = source.impactEnd ? std::min(0.52f, distance * 0.58f) : 0.0f;
    const int bodyRings = std::clamp(static_cast<int>(std::ceil(bodyLength / 0.33f)),
        1, maximumRings - capRings);
    const int rings = bodyRings + capRings;
    // Fixed ring storage bounds CPU work even for an unusually long ray.
    std::array<Vec3, sides> previous {};
    float previousAlong = 0.0f;
    float previousCapT = 0.0f;
    for (int ring = 0; ring <= rings; ++ring) {
        const float along = ring == rings ? distance : ring <= bodyRings
            ? bodyLength * static_cast<float>(ring) / static_cast<float>(bodyRings)
            : bodyLength + capLength * static_cast<float>(ring - bodyRings) /
                static_cast<float>(capRings);
        const float path = source.flow.pathOffset + along;
        const float nozzleT = std::clamp(path / 0.65f, 0.0f, 1.0f);
        const float nozzle = lerp(0.47f, 1.0f, smoothstep(nozzleT));
        const float capT = ring == rings ? 1.0f :
            std::clamp((along - bodyLength) / capLength, 0.0f, 1.0f);
        const float rounded = std::sqrt(std::max(1.0f - capT * capT, 0.0f));
        const float shoulder = source.impactEnd
            ? 1.0f + 0.07f * std::clamp(1.0f - (distance - along) /
                (source.radius * 2.5f), 0.0f, 1.0f)
            : 1.0f;
        const float impact = source.impactEnd
            ? std::clamp(1.0f - (distance - along) / impactFadeLength, 0.0f, 1.0f)
            : 0.0f;
        const float advected = path - source.flow.timeSeconds * 4.2f;
        const float sway = source.radius * 0.055f * nozzleT * rounded;
        const Vec3 center = ring == rings ? source.end : source.start + axis * along +
            right * (sway * std::sin(advected * 3.8f + source.flow.seed)) +
            up * (sway * std::sin(advected * 4.7f + source.flow.seed * 1.3f));
        std::array<Vec3, sides> current {};
        for (int side = 0; side < sides; ++side) {
            const float phi = 2.0f * pi * static_cast<float>(side) /
                static_cast<float>(sides);
            const float lobe = 1.0f + 0.13f * std::sin(advected * 5.1f + phi * 3.0f +
                source.flow.seed) + 0.07f * std::sin(advected * 8.3f - phi * 2.0f) +
                impact * (0.08f * std::sin(advected * 6.3f + phi * 3.0f) +
                    0.04f * std::sin(advected * 9.7f - phi * 5.0f));
            const float radius = source.radius * nozzle * rounded * shoulder * lobe;
            current[side] = center + (right * std::cos(phi) + up * std::sin(phi)) * radius;
        }
        if (ring != 0) {
            for (int side = 0; side < sides; ++side) {
                const int next = (side + 1) % sides;
                const std::array<Vec3, 4> vertices {
                    previous[side], previous[next], current[next], current[side],
                };
                const Vec3 middle = (vertices[0] + vertices[1] + vertices[2] + vertices[3]) * 0.25f;
                auto flow = source.flow;
                flow.pathOffset += previousAlong;
                flow.pathLength = along - previousAlong;
                particles.push_back({
                    .vertices = vertices,
                    .color = source.color,
                    .emissiveStrength = source.emissiveStrength,
                    .depth = cameraDepth(layout, middle),
                    .drawOnTop = source.drawOnTop,
                    .flameStream = flow,
                    .flameSurface = { 1.0f, static_cast<float>(side) /
                        static_cast<float>(sides), 1.0f / static_cast<float>(sides), 1.0f },
                    .flameAxis = axis,
                    .flameCapT = { previousCapT, capT },
                    .flameImpact = { distance - previousAlong, distance - along,
                        impactFadeLength },
                });
            }
        }
        previous = current;
        previousAlong = along;
        previousCapT = capT;
    }
}

} // namespace

void isoScene::prepareParticles(const RenderFrameData& frame,
    const IsoRenderLayout& layout, std::vector<PreparedParticle>& particles)
{
    particles.clear();
    if (frame.viewMode != RenderViewMode::Isometric3D) return;
    SOKOBAN_PROFILE_SCOPE("Renderer.Prepare particles");
    particles.reserve(frame.particles.size());

    // Leave most of the draw-instance buffer for the board, its shadows
    // and UI even when an editor or stress fixture fills the flame array.
    // Normal scenes retain the full geometry; dense scenes share a fixed
    // face budget by reducing axial detail before reducing roundness.
    constexpr std::size_t wispFaceBudget = 16384;
    constexpr std::size_t flameFaceBudget = 24576;
    const auto share = [](std::size_t budget, std::size_t count, std::size_t least, std::size_t most) {
        return static_cast<int>(std::clamp(budget / std::max(count, std::size_t { 1 }), least, most));
    };
    const int wispSections = share(wispFaceBudget,
        static_cast<std::size_t>(std::ranges::count_if(frame.particles,
            [](const auto& particle) { return particle.flameWisp.has_value(); })), 2, 20);
    for (const RenderFrameData::Particle& source : frame.particles) {
        if ((source.texture.isNone() && !source.flameStream && !source.beamStream) ||
            source.color.w <= 0.0f || source.size.x <= 0.0f || source.size.y <= 0.0f) {
            continue;
        }
        if (source.flameWisp && source.flameStream) {
            appendFlameWisp(source, layout, particles, wispSections);
        } else {
            particles.push_back(billboard(source, layout));
        }
    }
    {
        SOKOBAN_PROFILE_SCOPE("Renderer.Prepare flame volumes");
        const int maximumRings = share(flameFaceBudget / 16, frame.flameVolumes.size(), 3, 36);
        for (const auto& volume : frame.flameVolumes) {
            appendFlameVolume(volume, layout, particles, maximumRings);
        }
    }
    SOKOBAN_PROFILE_SCOPE("Renderer.Sort particles");
    // Sorting owned contiguous storage avoids the projection adapters
    // that add measurable CPU cost at Debug effect-stress counts.
    std::sort(particles.data(), particles.data() + particles.size(),
        [](const PreparedParticle& left, const PreparedParticle& right) {
            if (left.drawOnTop != right.drawOnTop) return !left.drawOnTop;
            if (left.drawOrder != right.drawOrder) return left.drawOrder < right.drawOrder;
            return left.depth > right.depth;
        });
}

} // namespace sokoban
