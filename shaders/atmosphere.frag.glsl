#version 460
#extension GL_GOOGLE_include_directive : require

// Resolved scene depth drives the reduced-resolution volumetric integration.
// The result is scattering.rgb + transmittance.a; a separate depth-aware
// fullscreen pass composites it over the unblurred HDR scene.
layout(set = 0, binding = 0) uniform sampler2D shadowMap;
layout(set = 0, binding = 5) uniform sampler2D depthTexture;
layout(set = 0, binding = 8) uniform samplerCubeArray pointShadowMaps;

layout(location = 0) out vec4 outColor;

#include "SceneFrame.glsl"

#define POINT_SHADOW_TAPS 1
#include "PointShadow.glsl"
#include "CloudLight.glsl"

// Reuses the fixed 256-byte GpuDrawInstance push range. Only the lanes named
// here belong to this pass.
layout(push_constant) uniform PushConstants
{
    mat4 worldFromClip;
    layout(offset = 64) vec4 volumeMinimumAndMode;
    layout(offset = 80) vec4 volumeMaximum;
    // At volume mode 2 the preview's depth viewport (x, y, width, height)
    // replaces the reveal circle used by fog of war at mode 1.
    layout(offset = 96) vec4 revealOrViewport;
    layout(offset = 112) vec4 volumeAnimation;
    layout(offset = 128) vec4 mediumColorAndDensity;
    layout(offset = 144) vec4 sunRadianceAndStrength;
    layout(offset = 160) vec4 sunDirectionAndAnisotropy;
    layout(offset = 176) vec4 heightAndDistance;
    layout(offset = 192) vec4 shadowOptions;
    layout(offset = 208) vec4 ambientRadiance;
    // xy = the size of the target the medium is marched into, z is the
    // composite's (atmosphere_composite.frag.glsl). w = how far the sun's
    // shadow spreads in this medium for each world unit under its base
    // height; see sunVisibility.
    layout(offset = 224) vec4 targetExtent;
    // x = how quickly the medium thins below its base height, per world unit.
    // y = how far its thickness is measured straight down (1) rather than
    // along the ray (0).
    // z = how much the cloud light dims the sun in this medium under a
    // cloud, w = how much brighter the medium glows in a gap. A w below one
    // marks a medium that takes the cloud light as a surface does.
    layout(offset = 240) vec4 volumeProfile;
} pc;

const int maximumSampleCount = 32;

vec3 reconstructWorldPosition(vec2 uv, float depth)
{
    vec4 world = pc.worldFromClip * vec4(
        uv.x * 2.0 - 1.0,
        1.0 - uv.y * 2.0,
        depth,
        1.0);
    return world.xyz / max(abs(world.w), 0.000001) * sign(world.w);
}

// How far into its own step each sample of a pixel's march stands.
//
// The composite gives the four parities of a texel (even or odd column,
// even or odd row) the same weight wherever a pixel falls. An offset that
// depends on the parities alone is therefore taken out by it altogether,
// and what is left is four samples to the step, evenly spread. A longer
// pattern is not taken out: the 4x4 one that was here left the differences
// within each parity on the screen as a weave sixteen pixels across,
// plainest along the edge of a shadow.
//
// atmosphereMarchDither in AtmosphereMath.cpp is the CPU reference. Change
// this, the composite's weights and atmosphereIntegrationRect together.
float marchDither(ivec2 pixel)
{
    const float order[4] = float[4](0.0, 2.0, 3.0, 1.0);
    ivec2 parity = pixel & ivec2(1);
    return (order[parity.y * 2 + parity.x] + 0.5) / 4.0;
}

float fogNoiseHash(vec3 position)
{
    // Hash lattice coordinates without trigonometry. Keeping this cheap is
    // important because it is evaluated at every volumetric ray-march step.
    position = fract(position * 0.1031);
    position += dot(position, position.yzx + 33.33);
    return fract((position.x + position.y) * position.z);
}

float fogValueNoise(vec3 position)
{
    vec3 cell = floor(position);
    vec3 local = fract(position);
    vec3 blend = local * local * (3.0 - 2.0 * local);

    float lower00 = mix(
        fogNoiseHash(cell + vec3(0.0, 0.0, 0.0)),
        fogNoiseHash(cell + vec3(1.0, 0.0, 0.0)), blend.x);
    float lower10 = mix(
        fogNoiseHash(cell + vec3(0.0, 1.0, 0.0)),
        fogNoiseHash(cell + vec3(1.0, 1.0, 0.0)), blend.x);
    float upper00 = mix(
        fogNoiseHash(cell + vec3(0.0, 0.0, 1.0)),
        fogNoiseHash(cell + vec3(1.0, 0.0, 1.0)), blend.x);
    float upper10 = mix(
        fogNoiseHash(cell + vec3(0.0, 1.0, 1.0)),
        fogNoiseHash(cell + vec3(1.0, 1.0, 1.0)), blend.x);
    float lower = mix(lower00, lower10, blend.y);
    float upper = mix(upper00, upper10, blend.y);
    return mix(lower, upper, blend.z);
}

float fogFractalNoise(vec3 position)
{
    float broadBillows = fogValueNoise(position);
    float fineDetail = fogValueNoise(
        position * 2.07 + vec3(19.1, -7.3, 11.7));
    return broadBillows * 0.68 + fineDetail * 0.32;
}

float phaseFunction(float cosine)
{
    float g = clamp(pc.sunDirectionAndAnisotropy.w, -0.85, 0.85);
    float denominator = max(
        1.0 + g * g - 2.0 * g * clamp(cosine, -1.0, 1.0),
        0.0001);
    // Four-pi-scaled Henyey-Greenstein: g=0 is exactly one.
    return (1.0 - g * g) /
        (denominator * sqrt(denominator));
}

// How many times within one step of the march the sun's shadow is asked
// for. The map answers yes or no, and the medium's own steps are long: half
// a tile or more of the mist under the island. Asked once a step, the edge
// of a shadow is as coarse as the steps are.
const int sunShadowTaps = 4;

// The share of the sun that reaches one step of the march, from `start` to
// `start + along`. The taps are spread along the step, each as far into its
// own quarter as `jitter` says, and across the sun's rays: a tap stands off
// the ray by up to `targetExtent.w` for each unit it lies under the
// medium's base height, turned by `turn` of a full circle. So a shadow's
// edge is crisp against what casts it and widens on the way down, as the
// island's does through the mist under it. A medium above its base height
// has no widening, and only the spread along the step.
float sunVisibility(vec3 start, vec3 along, float jitter, float turn)
{
    if (pc.shadowOptions.x <= 0.5) {
        return 1.0;
    }
    // The sun's view is a parallel one: a world unit across its rays is
    // this much of the map, whichever way it lies.
    mat4 m = frame.shadowFromWorld;
    vec2 mapPerUnit = 0.5 * vec2(
        length(vec3(m[0][0], m[1][0], m[2][0])),
        length(vec3(m[0][1], m[1][1], m[2][1])));
    float angle = 6.28318530718 * turn;
    vec2 aside = vec2(cos(angle), sin(angle));
    float shadowed = 0.0;
    for (int tap = 0; tap < sunShadowTaps; ++tap) {
        vec3 worldPosition = start +
            along * ((float(tap) + jitter) / float(sunShadowTaps));
        vec4 projected = frame.shadowFromWorld * vec4(worldPosition, 1.0);
        if (abs(projected.w) <= 0.0001) {
            continue;
        }
        vec3 shadowCoord = projected.xyz / projected.w;
        // Inner taps and outer ones by turns, a quarter turn apart, so
        // that over a few steps they fill a disc.
        float reach = max(pc.targetExtent.w, 0.0) *
            max(pc.heightAndDistance.y - worldPosition.z, 0.0) *
            sqrt((float(tap) + 0.5) / float(sunShadowTaps));
        vec2 uv = shadowCoord.xy * 0.5 + 0.5 + aside * reach * mapPerUnit;
        aside = vec2(-aside.y, aside.x);
        if (any(lessThan(uv, vec2(0.0))) ||
            any(greaterThan(uv, vec2(1.0))) ||
            shadowCoord.z < 0.0) {
            continue;
        }
        // The sun's depth range ends just past the scene, but a shadow does
        // not. A sample beyond that range is farther down the light ray
        // than every caster the map recorded there, so the far plane itself
        // is the depth to compare: shadowed wherever the map holds a caster
        // at all, lit where it was only cleared. That carries the island's
        // shadow on through the air below it. Surfaces treat such a point
        // as lit instead (see DirectionalShadow.glsl), which suits them,
        // because none lies there.
        float receiverDepth = min(shadowCoord.z, 1.0);
        float closestDepth = textureLod(shadowMap, uv, 0.0).r;
        shadowed += receiverDepth - max(pc.shadowOptions.z, 0.0) >
            closestDepth ? 1.0 : 0.0;
    }
    return 1.0 - shadowed / float(sunShadowTaps) *
        clamp(pc.shadowOptions.y, 0.0, 1.0);
}

float pointLightVisibility(
    PointLightData light,
    vec3 fromLight,
    vec3 directionFromLight)
{
    if (light.shadowOptions.x <= 0.5) {
        return 1.0;
    }
    const float nearPlane = POINT_SHADOW_NEAR_PLANE;
    float farPlane = max(light.positionAndRange.w, nearPlane + 0.001);
    float majorDistance = max(
        abs(fromLight.x), max(abs(fromLight.y), abs(fromLight.z)));
    if (majorDistance <= nearPlane || majorDistance >= farPlane) {
        return 1.0;
    }

    // A participating medium has no surface normal. The old call supplied
    // the direction to the light, which made the shared surface bias compute
    // a facing of exactly one after normalizing the same vector twice. Keep
    // that result directly and reuse the already-normalized light direction.
    float worldBias = max(light.shadowOptions.z, 0.0);
    float closestDepth = textureLod(
        pointShadowMaps,
        vec4(directionFromLight, light.shadowOptions.y), 0.0).r;
    float closestDistance = pointShadowWorldDistance(
        closestDepth, nearPlane, farPlane);
    float shadowed = majorDistance - worldBias > closestDistance
        ? 1.0
        : 0.0;
    return 1.0 - shadowed * clamp(light.shadowOptions.w, 0.0, 1.0);
}

vec3 pointLightRadiance(vec3 worldPosition, vec3 rayDirection)
{
    vec3 radiance = vec3(0.0);
    int count = clamp(int(frame.pointLightMeta.x + 0.5), 0, 8);
    for (int lightIndex = 0; lightIndex < count; ++lightIndex) {
        PointLightData light = frame.pointLights[lightIndex];
        vec3 toLight = light.positionAndRange.xyz - worldPosition;
        float distanceSquared = dot(toLight, toLight);
        float normalizedDistanceSquared = distanceSquared *
            light.radianceAndInverseRangeSquared.w;
        if (distanceSquared <= 0.00000001 ||
            normalizedDistanceSquared >= 1.0) {
            continue;
        }
        vec3 lightDirection = toLight * inversesqrt(distanceSquared);
        float rangeWindow = 1.0 -
            normalizedDistanceSquared * normalizedDistanceSquared;
        float attenuation = rangeWindow * rangeWindow /
            max(distanceSquared, 0.16);
        float visibility = pointLightVisibility(
            light,
            -toLight,
            -lightDirection);
        radiance += light.radianceAndInverseRangeSquared.rgb *
            attenuation * visibility *
            phaseFunction(dot(rayDirection, lightDirection));
    }
    // Keep a ray passing almost exactly through an emitter finite. Surface
    // shading can carry a sharp highlight; a participating medium cannot.
    return min(radiance, vec3(12.0));
}

void main()
{
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    ivec2 extent = max(ivec2(pc.targetExtent.xy + 0.5), ivec2(1));
    vec2 uv = (vec2(pixel) + 0.5) / vec2(extent);
    ivec2 depthExtent = textureSize(depthTexture, 0);
    ivec4 view = pc.volumeMinimumAndMode.w > 1.5
        ? ivec4(pc.revealOrViewport) : ivec4(0, 0, depthExtent);
    ivec2 depthPixel = view.xy + clamp(
        ivec2(uv * vec2(view.zw)),
        ivec2(0),
        view.zw - ivec2(1));
    float depth = texelFetch(depthTexture, depthPixel, 0).r;

    vec3 camera = frame.cameraPositionAndNearPlane.xyz;
    // Pull a background sample slightly inside the far plane so an infinite
    // perspective far plane cannot produce a zero homogeneous divisor.
    bool background = depth >= 0.9999;
    float reconstructionDepth = background ? 0.999 : depth;
    vec3 endpoint = reconstructWorldPosition(uv, reconstructionDepth);
    vec3 cameraToEndpoint = endpoint - camera;
    float endpointDistance = length(cameraToEndpoint);
    if (endpointDistance <= 0.0001) {
        outColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    vec3 rayDirection = cameraToEndpoint / endpointDistance;
    bool boundedVolume = pc.volumeMinimumAndMode.w > 0.5;
    float rayStart = 0.0;
    float rayEnd = min(
        endpointDistance,
        max(pc.heightAndDistance.z, 0.0));
    if (boundedVolume) {
        // Slab intersection against the screen's world-space fog column.
        // Preserve a sign for axis-aligned rays so division stays finite.
        const float directionEpsilon = 0.000001;
        vec3 fallbackDirection = mix(
            vec3(-directionEpsilon),
            vec3(directionEpsilon),
            greaterThanEqual(rayDirection, vec3(0.0)));
        vec3 safeDirection = mix(
            fallbackDirection,
            rayDirection,
            greaterThan(abs(rayDirection), vec3(directionEpsilon)));
        vec3 first =
            (pc.volumeMinimumAndMode.xyz - camera) / safeDirection;
        vec3 second =
            (pc.volumeMaximum.xyz - camera) / safeDirection;
        vec3 nearPlanes = min(first, second);
        vec3 farPlanes = max(first, second);
        rayStart = max(max(nearPlanes.x, nearPlanes.y), nearPlanes.z);
        rayEnd = min(min(farPlanes.x, farPlanes.y), farPlanes.z);
        rayStart = max(rayStart, 0.0);
        // A surface ends the ray. The background does not: its endpoint is
        // only where the camera's far plane happens to sit, a tile or so
        // behind the scene, and a volume that reaches past that plane - the
        // mist under the island does, by its whole depth - is still there.
        if (!background) {
            rayEnd = min(rayEnd, endpointDistance);
        }
    }
    float rayLength = rayEnd - rayStart;
    if (rayLength <= 0.0001 || pc.mediumColorAndDensity.w <= 0.0 ||
        pc.sunRadianceAndStrength.w <= 0.0) {
        outColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    int activeSampleCount = clamp(
        int(pc.heightAndDistance.w + 0.5), 1, maximumSampleCount);
    float stepLength = rayLength / float(activeSampleCount);
    float jitter = marchDither(pixel);
    // The same four values dealt to the parities another way turn the
    // sun's shadow taps, so no two of a pixel's neighbours share both.
    float shadowTurn = marchDither(pixel.yx + ivec2(1, 0));
    float transmittance = 1.0;
    vec3 inScattering = vec3(0.0);
    vec3 sunDirection = length(pc.sunDirectionAndAnisotropy.xyz) > 0.0001
        ? normalize(pc.sunDirectionAndAnisotropy.xyz)
        : vec3(0.0, 0.0, 1.0);
    float sunPhase = phaseFunction(dot(rayDirection, sunDirection));
    // A slab crossed at a slant is thicker along the ray by one over the
    // ray's vertical component. A medium that asks for it is thinned by the
    // same factor, so it looks as dense from a flat camera, or toward the
    // top of the screen, as it does looking straight down. Where the light
    // falls within it is still marched along the true ray.
    float slantThinning = mix(
        1.0,
        abs(rayDirection.z),
        clamp(pc.volumeProfile.y, 0.0, 1.0));

    for (int sampleIndex = 0;
         sampleIndex < maximumSampleCount;
         ++sampleIndex) {
        if (sampleIndex >= activeSampleCount) {
            break;
        }
        float distanceAlongRay =
            rayStart + (float(sampleIndex) + jitter) * stepLength;
        vec3 samplePosition = camera + rayDirection * distanceAlongRay;
        // Thins upward from the base height, and downward too when the
        // medium has a depth falloff. AtmosphereMath.cpp holds the CPU
        // reference, atmosphereDensityAtHeight.
        float height = samplePosition.z - pc.heightAndDistance.y;
        float density = max(pc.mediumColorAndDensity.w, 0.0) * exp(
            -max(pc.heightAndDistance.x, 0.0) * max(height, 0.0) -
            max(pc.volumeProfile.x, 0.0) * max(-height, 0.0)) *
            slantThinning;
        float colorValueVariation = 1.0;
        if (boundedVolume) {
            // Sample slowly advected 3D noise in world space. The camera can
            // move independently without the pattern swimming across the
            // screen, while the time offset gives the fog a gentle drift.
            float noiseScale = max(pc.volumeAnimation.z, 0.0001);
            vec3 noisePosition = samplePosition * noiseScale +
                pc.volumeAnimation.x * vec3(0.37, -0.23, 0.17);
            float fogNoise = smoothstep(
                0.32, 0.68, fogFractalNoise(noisePosition));
            float signedNoise = fogNoise * 2.0 - 1.0;
            float noiseStrength = clamp(pc.volumeAnimation.w, 0.0, 0.8);
            density *= max(1.0 + signedNoise * noiseStrength, 0.2);

            // An independent field changes value only: every RGB component
            // receives the same multiplier, preserving the fog hue while
            // producing a wider range of light and dark greys. Its distinct
            // scale, offset, and motion keep it from tracing density billows.
            float colorNoiseScale = max(pc.volumeMaximum.w, 0.0001);
            vec3 colorNoisePosition = samplePosition * colorNoiseScale +
                pc.ambientRadiance.w * vec3(-0.21, 0.29, -0.13) +
                vec3(37.1, -19.7, 8.3);
            float colorNoise = smoothstep(
                0.3, 0.7, fogFractalNoise(colorNoisePosition));
            float colorNoiseStrength = clamp(pc.shadowOptions.w, 0.0, 0.75);
            colorValueVariation = mix(
                1.0 - colorNoiseStrength,
                1.0 + colorNoiseStrength,
                colorNoise);

            // volumeMinimum/Maximum include a horizontal feather beyond the
            // authored screen. Distance is zero throughout the screen itself,
            // so the fade never exposes any of its tiles prematurely.
            float edgeFade = max(pc.volumeAnimation.y, 0.0001);
            vec2 coveredMinimum =
                pc.volumeMinimumAndMode.xy + vec2(edgeFade);
            vec2 coveredMaximum = pc.volumeMaximum.xy - vec2(edgeFade);
            vec2 outsideCoveredArea = max(
                max(coveredMinimum - samplePosition.xy,
                    samplePosition.xy - coveredMaximum),
                vec2(0.0));
            density *= 1.0 - smoothstep(
                0.0, edgeFade, length(outsideCoveredArea));
        }
        if (pc.volumeMinimumAndMode.w == 1.0 && pc.revealOrViewport.z >= 0.0) {
            float revealDistance = distance(
                samplePosition.xy,
                pc.revealOrViewport.xy);
            density *= smoothstep(
                pc.revealOrViewport.z,
                pc.revealOrViewport.z + max(pc.revealOrViewport.w, 0.0001),
                revealDistance);
        }
        float stepTransmittance = exp(-density * stepLength);
        float scatteredFraction = 1.0 - stepTransmittance;

        // The sun reaches a sample past whatever the shadow map recorded
        // and past the sky's clouds, as it does a surface.
        vec3 directRadiance = pc.sunRadianceAndStrength.rgb *
            sunPhase *
            sunVisibility(
                camera + rayDirection *
                    (rayStart + float(sampleIndex) * stepLength),
                rayDirection * stepLength,
                jitter,
                fract(shadowTurn + float(sampleIndex) * 0.61803399)) *
            cloudLightInMedium(
                samplePosition, pc.volumeProfile.z, pc.volumeProfile.w);
        directRadiance += pointLightRadiance(samplePosition, rayDirection);
        vec3 illumination = pc.ambientRadiance.rgb + directRadiance;
        vec3 scatteredRadiance = pc.mediumColorAndDensity.rgb *
            illumination * pc.sunRadianceAndStrength.w *
            colorValueVariation;
        inScattering += transmittance * scatteredFraction *
            scatteredRadiance;
        transmittance *= stepTransmittance;
    }

    outColor = vec4(inScattering, transmittance);
}
