#version 460
#extension GL_GOOGLE_include_directive : require

layout(set = 0, binding = 1) uniform sampler2D sceneColor;
layout(set = 0, binding = 5) uniform sampler2D sceneDepth;

layout(location = 1) in float inFaceCoordU;
layout(location = 2) in float inFaceCoordV;
layout(location = 6) in vec3 inWorldPosition;
layout(location = 7) flat in uint inDrawInstance;
layout(location = 0) out vec4 outColor;

#include "DrawInstance.glsl"
#include "SceneFrame.glsl"
#include "WaterCellFeatures.glsl"

#define draw drawInstances.instances[inDrawInstance]


// The surface colour the ripple, tile border and rim colours were picked
// against (waterSurfaceColor in WaterConfig.hpp). They move with the water
// away from it, so a green pond's ripples are green and the game's own water
// keeps exactly the colours below.
const vec3 authoredSurfaceColor = vec3(0.12, 0.18, 0.46);

// These infrequently tuned shape values stay shader-local so the packed water
// constants can carry camera/depth data for projected caustics.
const float shorelineNearDistance = 0.055;
const float shorelineFarDistance = 0.090;
const float shorelineFarThickness = 0.010;
const float tileBorderExteriorFadeDistance = 0.25;
// Tiles the bed would drop for every tile away from the shore, and how much of
// the light one tile of water takes at the full fade.
const float bankSlope = 0.45;
const float fullDepthFade = 0.5;
const int reflectionMaximumStepCount = 24;
const float reflectionMinimumThickness = 0.08;
const float reflectionDistanceThicknessScale = 0.018;
const float reflectionNormalScale = 0.018;
const float reflectionMaximumSlope = 0.32;

float smoothValueNoise(vec2 position);

// Impact rings share the surface's world coordinates, so they cross adjacent
// water tiles and are naturally clipped by banks, filled cells and opaque
// objects. Surface height keeps stacked pools independent.
vec2 waterImpactRipples(vec2 worldPosition, float elevation)
{
    float pixelWidth = max(length(fwidth(worldPosition)) * 0.65, 0.002);
    vec2 bands = vec2(0.0);
    int count = clamp(int(frame.waterRippleMeta.x + 0.5), 0, 16);
    float lifetime = max(frame.waterRippleMeta.y, 0.001);
    for (int impact = 0; impact < count; ++impact) {
        vec4 ripple = frame.waterRipples[impact];
        vec2 style = frame.waterRippleStyles[impact].xy;
        float radiusScale = max(style.x, 0.01);
        if (abs(elevation - ripple.z) > 0.015 ||
            ripple.w < 0.0 || ripple.w >= lifetime) {
            continue;
        }
        vec2 offset = worldPosition - ripple.xy;
        float distanceFromImpact = length(offset);
        vec2 direction = offset / max(distanceFromImpact, 0.0001);
        // A smooth, seeded angular field gives each impact an uneven outline.
        // Sampling direction directly avoids an angle seam, while sharing the
        // field between pulses keeps them part of the same disturbance.
        vec2 seed = hash22(ripple.xy + vec2(ripple.z, 19.7)) * 23.0;
        vec2 drift = vec2(ripple.w * 0.12, -ripple.w * 0.09);
        float coarseShape = smoothValueNoise(direction * 2.2 + seed + drift);
        float fineShape = smoothValueNoise(direction * 5.3 + seed.yx - drift * 0.6);
        float shape = (coarseShape * 2.0 - 1.0) * 0.72 +
            (fineShape * 2.0 - 1.0) * 0.28;
        float distanceFootprint = fwidth(distanceFromImpact);
        float shapeFootprint = fwidth(shape);
        float remaining = 1.0 - ripple.w / lifetime;
        float fade = remaining * remaining * style.y;
        int pulseCount = radiusScale < 0.99 ? 1 : 3;
        for (int pulse = 0; pulse < pulseCount; ++pulse) {
            float waveAge = ripple.w - float(pulse) * 0.16;
            if (waveAge < 0.0) {
                continue;
            }
            float radius = (0.25 + waveAge * 1.65) * radiusScale;
            float warpAmplitude = min(radius * 0.22, 0.24 * radiusScale);
            float warpedRadius = radius + shape * warpAmplitude;
            float halfWidth = (0.028 + waveAge * 0.018) * sqrt(radiusScale) *
                mix(0.75, 1.45, fineShape);
            float ringPixelWidth = max(pixelWidth,
                (distanceFootprint + shapeFootprint * warpAmplitude) * 0.65);
            float distanceFromRing = abs(distanceFromImpact - warpedRadius);
            float crest = 1.0 - smoothstep(
                halfWidth, halfWidth + ringPixelWidth, distanceFromRing);
            float halo = 1.0 - smoothstep(
                halfWidth, halfWidth + 0.09 + ringPixelWidth, distanceFromRing);
            float strength = fade * smoothstep(0.0, 0.035, waveAge) *
                (1.0 - float(pulse) * 0.18) *
                mix(0.4, 1.0, smoothstep(0.1, 0.8, coarseShape));
            bands = max(bands, vec2(halo, crest) * strength);
        }
    }
    return bands;
}

vec3 followSurfaceColor(vec3 authored)
{
    return clamp(authored + draw.color.rgb - authoredSurfaceColor, 0.0, 1.0);
}

float bayer8x8(ivec2 pixel)
{
    const float thresholds[64] = float[64](
         0.0, 48.0, 12.0, 60.0,  3.0, 51.0, 15.0, 63.0,
        32.0, 16.0, 44.0, 28.0, 35.0, 19.0, 47.0, 31.0,
         8.0, 56.0,  4.0, 52.0, 11.0, 59.0,  7.0, 55.0,
        40.0, 24.0, 36.0, 20.0, 43.0, 27.0, 39.0, 23.0,
         2.0, 50.0, 14.0, 62.0,  1.0, 49.0, 13.0, 61.0,
        34.0, 18.0, 46.0, 30.0, 33.0, 17.0, 45.0, 29.0,
        10.0, 58.0,  6.0, 54.0,  9.0, 57.0,  5.0, 53.0,
        42.0, 26.0, 38.0, 22.0, 41.0, 25.0, 37.0, 21.0);
    ivec2 wrapped = pixel & ivec2(7);
    return (thresholds[wrapped.y * 8 + wrapped.x] + 0.5) / 64.0;
}

float smoothValueNoise(vec2 position)
{
    vec2 cell = floor(position);
    vec2 local = fract(position);
    vec2 blend =
        local * local * local *
        (local * (local * 6.0 - 15.0) + 10.0);
    float negativeXNegativeY = hash22(cell).x;
    float positiveXNegativeY =
        hash22(cell + vec2(1.0, 0.0)).x;
    float negativeXPositiveY =
        hash22(cell + vec2(0.0, 1.0)).x;
    float positiveXPositiveY =
        hash22(cell + vec2(1.0, 1.0)).x;
    return mix(
        mix(
            negativeXNegativeY,
            positiveXNegativeY,
            blend.x),
        mix(
            negativeXPositiveY,
            positiveXPositiveY,
            blend.x),
        blend.y);
}

// Wrap only the travel axis so drifting foam keeps its shape as it crosses
// a tile edge, including either end of a curved stream.
float waterStreamNoise(vec2 position, float period)
{
    vec2 cell = floor(position);
    vec2 local = fract(position);
    vec2 blend = local * local * local *
        (local * (local * 6.0 - 15.0) + 10.0);
    float row = mod(cell.y, period);
    float nextRow = mod(cell.y + 1.0, period);
    return mix(
        mix(hash22(vec2(cell.x, row)).x,
            hash22(vec2(cell.x + 1.0, row)).x, blend.x),
        mix(hash22(vec2(cell.x, nextRow)).x,
            hash22(vec2(cell.x + 1.0, nextRow)).x, blend.x),
        blend.y);
}

// Irregular foam threads stretch and drift with the current, sharing the
// pool's ripple colors, refraction, reflections and shoreline foam.
vec2 waterStreamWavelets(vec2 localPosition,
    vec2 size, uint direction, uint boundaryMask, float time)
{
    if (direction == 0u) return vec2(0.0);
    uint incoming = direction <= 4u ? direction
        : direction <= 8u ? direction - 4u : direction - 8u;
    vec2 flow = incoming == 1u ? vec2(0.0, -1.0)
        : incoming == 2u ? vec2(1.0, 0.0)
        : incoming == 3u ? vec2(0.0, 1.0) : vec2(-1.0, 0.0);
    vec2 acrossFlow = vec2(-flow.y, flow.x);
    vec2 centered = localPosition / max(size, vec2(0.001)) - vec2(0.5);
    float along = dot(centered, flow) + 0.5;
    float across = dot(centered, acrossFlow);
    if (direction > 4u) {
        // Rotate every incoming direction to north, then bend around the
        // lower right/left corner. The circular coordinate's tangent joins
        // both straight neighbors, including the flecks beside the center.
        vec2 canonical = vec2(across, -dot(centered, flow)) + vec2(0.5);
        bool clockwise = direction <= 8u;
        vec2 corner = vec2(clockwise ? 1.0 : 0.0, 1.0);
        vec2 fromCorner = canonical - corner;
        float radius = length(fromCorner);
        float angle = atan(max(1.0 - canonical.y, 0.00001),
            max(clockwise ? 1.0 - canonical.x : canonical.x, 0.00001));
        along = angle * 0.6366197724;
        across = (0.5 - radius) * (clockwise ? 1.0 : -1.0);
    }
    float fade = 1.0;
    if ((boundaryMask & 1u) != 0u) fade *= smoothstep(0.0, 0.15, localPosition.y);
    if ((boundaryMask & 2u) != 0u) fade *= smoothstep(0.0, 0.15, size.x - localPosition.x);
    if ((boundaryMask & 4u) != 0u) fade *= smoothstep(0.0, 0.15, size.y - localPosition.y);
    if ((boundaryMask & 8u) != 0u) fade *= smoothstep(0.0, 0.15, localPosition.x);
    // Soft ribbon edges follow the bend rather than revealing the tile quad.
    fade *= 1.0 - smoothstep(0.27, 0.43, abs(across));

    // Higher cross-flow frequency stretches noise into flowing filaments.
    // Every layer advects together; slow meanders and patchy foam provide
    // direction through motion without repeated crests or fixed lanes.
    float advected = along - time * 0.95;
    float meander = waterStreamNoise(
        vec2(across * 4.5 + 17.3, advected * 3.0), 3.0) - 0.5;
    float foamField = waterStreamNoise(
        vec2(across * 17.0 + meander * 0.85 + 31.7,
            advected * 3.0 + 8.2), 3.0);
    float patches = waterStreamNoise(
        vec2(across * 5.0 + 59.1, advected * 5.0 + 12.6), 5.0);
    float distanceToThread = abs(foamField - (0.53 + meander * 0.10));
    float aa = max(fwidth(foamField) * 0.75, 0.003);
    float thread = 1.0 - smoothstep(0.018, 0.085 + aa, distanceToThread);
    float halo = 1.0 - smoothstep(0.085, 0.20 + aa, distanceToThread);
    float breakup = 0.35 + 0.65 * smoothstep(0.25, 0.70, patches);
    return vec2(halo * breakup, thread * breakup) * fade;
}

float broadWaterTone(
    vec2 worldPosition,
    float animationTime,
    float spatialFrequency,
    float transitionWidth,
    float speed)
{
    vec2 rotatedPosition = vec2(
        dot(worldPosition, vec2(0.82, -0.57)),
        dot(worldPosition, vec2(0.57, 0.82)));
    vec2 tonePosition =
        rotatedPosition * max(spatialFrequency, 0.01) +
        vec2(animationTime * speed, -animationTime * speed * 0.71);
    tonePosition += vec2(
        sin(tonePosition.y * 0.83 + animationTime * speed) * 0.34,
        cos(tonePosition.x * 0.77 - animationTime * speed) * 0.34);
    float coarseNoise = smoothValueNoise(tonePosition);
    float detailNoise = smoothValueNoise(
        tonePosition * 2.03 + vec2(13.71, -8.29));
    float toneNoise = mix(coarseNoise, detailNoise, 0.24);
    float antialiasWidth = max(
        fwidth(toneNoise) * 1.25,
        max(transitionWidth, 0.001));
    return smoothstep(
        0.5 - antialiasWidth,
        0.5 + antialiasWidth,
        toneNoise);
}

float waterTileBorderMask(
    vec2 worldPosition,
    float animationTime,
    float lineWidth,
    float warpAmplitude,
    float warpFrequency,
    float speed)
{
    float frequency = max(warpFrequency, 0.01);
    float phase = animationTime * speed;
    vec2 warpedPosition = worldPosition;
    warpedPosition.x += warpAmplitude * (
        sin(worldPosition.y * frequency + phase) * 0.68 +
        sin(
            worldPosition.y * frequency * 2.17 -
            phase * 0.61 +
            1.30) * 0.32);
    warpedPosition.y += warpAmplitude * (
        sin(worldPosition.x * frequency * 0.93 - phase * 0.87) * 0.68 +
        sin(
            worldPosition.x * frequency * 2.03 +
            phase * 0.53 -
            0.80) * 0.32);

    vec2 distanceToGrid = abs(
        fract(warpedPosition + vec2(0.5)) - vec2(0.5));
    float distanceToBorder = min(distanceToGrid.x, distanceToGrid.y);
    float antialiasWidth = max(fwidth(distanceToBorder) * 1.10, 0.00075);
    return 1.0 - smoothstep(
        max(lineWidth - antialiasWidth, 0.0),
        lineWidth + antialiasWidth,
        distanceToBorder);
}

float waterTileBorderBoardFade(
    vec2 worldPosition,
    vec2 boardOrigin,
    vec2 boardSize,
    float fadeDistance)
{
    if (any(lessThanEqual(boardSize, vec2(0.0)))) {
        return 0.0;
    }
    vec2 boardPosition = worldPosition - boardOrigin;
    vec2 distanceOutside = max(
        max(-boardPosition, boardPosition - boardSize),
        vec2(0.0));
    return 1.0 - smoothstep(
        0.0,
        max(fadeDistance, 0.001),
        length(distanceOutside));
}

vec2 triangularLatticeCoordinates(vec2 position)
{
    float row = position.y * 1.1547005;
    return vec2(position.x - row * 0.5, row);
}

float irregularDistanceSquaredAndGradient(
    vec2 vectorToPoint,
    WaterCellFeatures feature,
    out vec2 samplePositionGradient)
{
    vec2 randomAxis = feature.pointAndAxis.zw;
    vec2 perpendicular =
        vec2(-randomAxis.y, randomAxis.x);
    float aspect = feature.shape.x;
    float alongAxis = dot(vectorToPoint, randomAxis);
    float acrossAxis = dot(vectorToPoint, perpendicular);
    vec2 oriented = vec2(
        alongAxis * aspect,
        acrossAxis / aspect);
    float weight = feature.shape.y;
    float aspectSquared = aspect * aspect;
    // vectorToPoint is featurePoint - samplePosition, so this is the
    // derivative with respect to samplePosition rather than vectorToPoint.
    samplePositionGradient = -2.0 * weight * (
        randomAxis * alongAxis * aspectSquared +
        perpendicular * acrossAxis / aspectSquared);
    return dot(oriented, oriented) * weight;
}

vec2 cellularRippleSamplePosition(vec2 position, float time)
{
    vec2 firstWarp = vec2(
        sin(dot(position, vec2(0.52, 0.81)) + time * 0.22) +
            sin(dot(position, vec2(-0.91, 0.37)) - time * 0.16) * 0.58,
        cos(dot(position, vec2(0.76, -0.43)) - time * 0.19) +
            cos(dot(position, vec2(0.31, 0.94)) + time * 0.14) * 0.58);
    vec2 warpedOnce = position + firstWarp * 0.27;
    vec2 secondWarp = vec2(
        sin(
            dot(warpedOnce, vec2(2.37, -1.61)) +
            sin(dot(warpedOnce, vec2(0.83, 1.19)) - time * 0.24) *
                0.72 +
            time * 0.31),
        cos(
            dot(warpedOnce, vec2(1.47, 2.53)) +
            cos(dot(warpedOnce, vec2(-1.13, 0.71)) + time * 0.21) *
                0.68 -
            time * 0.27));
    vec2 warpedTwice =
        warpedOnce + secondWarp * 0.15;
    vec2 rippleWarp = vec2(
        sin(
            dot(warpedTwice, vec2(5.13, 2.27)) +
            sin(
                dot(warpedTwice, vec2(-2.11, 3.07)) -
                time * 0.34) *
                1.05 +
            time * 0.43),
        cos(
            dot(warpedTwice, vec2(-2.53, 5.37)) +
            cos(
                dot(warpedTwice, vec2(3.23, 1.79)) +
                time * 0.29) *
                0.98 -
            time * 0.39));
    return warpedTwice + rippleWarp * 0.12;
}

struct DifferentialFloat {
    float value;
    float dx;
    float dy;
};

struct DifferentialVec2 {
    vec2 value;
    vec2 dx;
    vec2 dy;
};

DifferentialFloat differentialDot(
    DifferentialVec2 inputValue,
    vec2 axis,
    float constant)
{
    return DifferentialFloat(
        dot(inputValue.value, axis) + constant,
        dot(inputValue.dx, axis),
        dot(inputValue.dy, axis));
}

DifferentialFloat differentialSin(DifferentialFloat angle)
{
    float derivative = cos(angle.value);
    return DifferentialFloat(
        sin(angle.value),
        derivative * angle.dx,
        derivative * angle.dy);
}

DifferentialFloat differentialCos(DifferentialFloat angle)
{
    float derivative = -sin(angle.value);
    return DifferentialFloat(
        cos(angle.value),
        derivative * angle.dx,
        derivative * angle.dy);
}

DifferentialFloat differentialAddScaled(
    DifferentialFloat first,
    DifferentialFloat second,
    float secondScale)
{
    return DifferentialFloat(
        first.value + second.value * secondScale,
        first.dx + second.dx * secondScale,
        first.dy + second.dy * secondScale);
}

DifferentialVec2 differentialVec2(
    DifferentialFloat x,
    DifferentialFloat y)
{
    return DifferentialVec2(
        vec2(x.value, y.value),
        vec2(x.dx, y.dx),
        vec2(x.dy, y.dy));
}

DifferentialVec2 differentialAddScaled(
    DifferentialVec2 first,
    DifferentialVec2 second,
    float secondScale)
{
    return DifferentialVec2(
        first.value + second.value * secondScale,
        first.dx + second.dx * secondScale,
        first.dy + second.dy * secondScale);
}

DifferentialVec2 cellularRippleSamplePositionAndDerivatives(
    vec2 position,
    vec2 positionDx,
    vec2 positionDy,
    float time)
{
    DifferentialVec2 inputPosition = DifferentialVec2(
        position,
        positionDx,
        positionDy);
    DifferentialFloat firstWarpX = differentialAddScaled(
        differentialSin(differentialDot(
            inputPosition, vec2(0.52, 0.81), time * 0.22)),
        differentialSin(differentialDot(
            inputPosition, vec2(-0.91, 0.37), -time * 0.16)),
        0.58);
    DifferentialFloat firstWarpY = differentialAddScaled(
        differentialCos(differentialDot(
            inputPosition, vec2(0.76, -0.43), -time * 0.19)),
        differentialCos(differentialDot(
            inputPosition, vec2(0.31, 0.94), time * 0.14)),
        0.58);
    DifferentialVec2 warpedOnce = differentialAddScaled(
        inputPosition,
        differentialVec2(firstWarpX, firstWarpY),
        0.27);

    DifferentialFloat secondWarpX = differentialSin(
        differentialAddScaled(
            differentialDot(
                warpedOnce, vec2(2.37, -1.61), time * 0.31),
            differentialSin(differentialDot(
                warpedOnce, vec2(0.83, 1.19), -time * 0.24)),
            0.72));
    DifferentialFloat secondWarpY = differentialCos(
        differentialAddScaled(
            differentialDot(
                warpedOnce, vec2(1.47, 2.53), -time * 0.27),
            differentialCos(differentialDot(
                warpedOnce, vec2(-1.13, 0.71), time * 0.21)),
            0.68));
    DifferentialVec2 warpedTwice = differentialAddScaled(
        warpedOnce,
        differentialVec2(secondWarpX, secondWarpY),
        0.15);

    DifferentialFloat rippleWarpX = differentialSin(
        differentialAddScaled(
            differentialDot(
                warpedTwice, vec2(5.13, 2.27), time * 0.43),
            differentialSin(differentialDot(
                warpedTwice, vec2(-2.11, 3.07), -time * 0.34)),
            1.05));
    DifferentialFloat rippleWarpY = differentialCos(
        differentialAddScaled(
            differentialDot(
                warpedTwice, vec2(-2.53, 5.37), -time * 0.39),
            differentialCos(differentialDot(
                warpedTwice, vec2(3.23, 1.79), time * 0.29)),
            0.98));
    return differentialAddScaled(
        warpedTwice,
        differentialVec2(rippleWarpX, rippleWarpY),
        0.12);
}

void cellularRippleBoundary(
    vec2 samplePosition,
    uint pattern,
    out float distanceToBoundary,
    out vec2 distanceGradient)
{
    vec2 baseCell =
        floor(
            triangularLatticeCoordinates(samplePosition) +
            vec2(0.5));

    float nearestDistanceSquared = 1e20;
    float secondDistanceSquared = 1e20;
    vec2 nearestGradient = vec2(0.0);
    vec2 secondGradient = vec2(0.0);
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            vec2 cell = baseCell + vec2(x, y);
            WaterCellFeatures feature = waterCellFeatures(cell, pattern);
            vec2 vectorToPoint =
                feature.pointAndAxis.xy - samplePosition;
            vec2 candidateGradient;
            float distanceSquared =
                irregularDistanceSquaredAndGradient(
                    vectorToPoint,
                    feature,
                    candidateGradient);
            if (distanceSquared < nearestDistanceSquared) {
                secondDistanceSquared = nearestDistanceSquared;
                secondGradient = nearestGradient;
                nearestDistanceSquared = distanceSquared;
                nearestGradient = candidateGradient;
            } else if (distanceSquared < secondDistanceSquared) {
                secondDistanceSquared = distanceSquared;
                secondGradient = candidateGradient;
            }
        }
    }

    float nearestDistance = sqrt(nearestDistanceSquared);
    float secondDistance = sqrt(secondDistanceSquared);
    distanceToBoundary = 0.5 * max(
        secondDistance - nearestDistance,
        0.0);
    distanceGradient = 0.25 * (
        secondGradient / max(secondDistance, 0.0001) -
        nearestGradient / max(nearestDistance, 0.0001));
}

vec2 cellularRippleBandsFromBoundary(
    vec2 samplePosition,
    float time,
    float crestHalfWidth,
    float haloWidth,
    float distanceToBoundary,
    float antialiasWidth)
{
    float widthVariation = mix(
        0.72,
        1.28,
        sin(
            samplePosition.x * 1.73 -
            samplePosition.y * 1.21 +
            time * 0.18) *
                0.5 +
            0.5);
    float variedCrestHalfWidth =
        max(crestHalfWidth, 0.001) * widthVariation;
    float variedHaloWidth =
        max(haloWidth, crestHalfWidth) * widthVariation;
    float haloInnerWidth = min(
        variedCrestHalfWidth * 0.80,
        variedHaloWidth * 0.45);
    float softHalo = 1.0 - smoothstep(
        haloInnerWidth - antialiasWidth,
        variedHaloWidth + antialiasWidth,
        distanceToBoundary);
    float brightCenter = 1.0 - smoothstep(
        variedCrestHalfWidth - antialiasWidth,
        variedCrestHalfWidth + antialiasWidth,
        distanceToBoundary);
    return vec2(softHalo, brightCenter);
}

vec2 cellularRippleBands(
    vec2 position,
    uint pattern,
    float time,
    float crestHalfWidth,
    float haloWidth)
{
    vec2 samplePosition = cellularRippleSamplePosition(position, time);
    float distanceToBoundary;
    vec2 distanceGradient;
    cellularRippleBoundary(
        samplePosition,
        pattern,
        distanceToBoundary,
        distanceGradient);
    return cellularRippleBandsFromBoundary(
        samplePosition,
        time,
        crestHalfWidth,
        haloWidth,
        distanceToBoundary,
        clamp(fwidth(distanceToBoundary) * 0.90, 0.003, 0.012));
}

vec2 projectedCellularRippleBands(
    vec2 samplePosition,
    uint pattern,
    vec2 samplePositionDx,
    vec2 samplePositionDy,
    float time,
    float crestHalfWidth,
    float haloWidth)
{
    float distanceToBoundary;
    vec2 distanceGradient;
    cellularRippleBoundary(
        samplePosition,
        pattern,
        distanceToBoundary,
        distanceGradient);
    float boundaryFootprint =
        abs(dot(distanceGradient, samplePositionDx)) +
        abs(dot(distanceGradient, samplePositionDy));
    return cellularRippleBandsFromBoundary(
        samplePosition,
        time,
        crestHalfWidth,
        haloWidth,
        distanceToBoundary,
        clamp(boundaryFootprint * 0.90, 0.003, 0.012));
}

void waterRipplePatterns(
    vec2 worldPosition,
    float frequency,
    float time,
    float rippleCrestHalfWidth,
    float rippleHaloWidth,
    float secondaryThicknessScale,
    out vec2 primary,
    out vec2 secondary)
{
    vec2 patternPosition =
        worldPosition * frequency +
        vec2(time * 0.10, -time * 0.075);
    primary = cellularRippleBands(
        patternPosition,
        0u,
        time,
        rippleCrestHalfWidth,
        rippleHaloWidth);
    vec2 secondaryPatternPosition =
        vec2(-patternPosition.y, patternPosition.x) +
        vec2(2.31, -1.73);
    secondary = cellularRippleBands(
        secondaryPatternPosition,
        1u,
        time + 1.40,
        rippleCrestHalfWidth * secondaryThicknessScale,
        rippleHaloWidth * secondaryThicknessScale);
}

void projectedWaterRipplePatterns(
    vec2 patternPosition,
    vec2 patternPositionDx,
    vec2 patternPositionDy,
    float time,
    float rippleCrestHalfWidth,
    float rippleHaloWidth,
    float secondaryThicknessScale,
    out vec2 primary,
    out vec2 secondary)
{
    DifferentialVec2 primarySample =
        cellularRippleSamplePositionAndDerivatives(
            patternPosition,
            patternPositionDx,
            patternPositionDy,
            time);
    primary = projectedCellularRippleBands(
        primarySample.value,
        0u,
        primarySample.dx,
        primarySample.dy,
        time,
        rippleCrestHalfWidth,
        rippleHaloWidth);
    vec2 secondaryPatternPosition =
        vec2(-patternPosition.y, patternPosition.x) +
        vec2(2.31, -1.73);
    vec2 secondaryPatternPositionDx =
        vec2(-patternPositionDx.y, patternPositionDx.x);
    vec2 secondaryPatternPositionDy =
        vec2(-patternPositionDy.y, patternPositionDy.x);
    DifferentialVec2 secondarySample =
        cellularRippleSamplePositionAndDerivatives(
            secondaryPatternPosition,
            secondaryPatternPositionDx,
            secondaryPatternPositionDy,
            time + 1.40);
    secondary = projectedCellularRippleBands(
        secondarySample.value,
        1u,
        secondarySample.dx,
        secondarySample.dy,
        time + 1.40,
        rippleCrestHalfWidth * secondaryThicknessScale,
        rippleHaloWidth * secondaryThicknessScale);
}

float cameraDepthFromDeviceDepth(
    float deviceDepth,
    float nearDepth,
    float farDepth)
{
    float depthRange = farDepth - nearDepth;
    return farDepth * nearDepth /
        max(farDepth - deviceDepth * depthRange, 0.0001);
}

// Intersect the opaque surface's local tangent plane with the water plane.
// Its horizontal distance gives shoreline waves the mesh's actual contour,
// including sloping and faceted rocks, rather than the occupied tile's square.
// Derivatives must run before any depth-dependent branch.
vec2 opaqueWaterContact(vec3 waterPosition, float waterCameraDepth,
    float opaqueCameraDepth, float geometryPresent, float nearDepth, float farDepth)
{
    vec3 cameraPosition = frame.cameraPositionAndNearPlane.xyz;
    vec3 opaquePosition = cameraPosition + (waterPosition - cameraPosition) *
        (opaqueCameraDepth / max(waterCameraDepth, 0.001));
    vec3 opaqueDx = dFdx(opaquePosition);
    vec3 opaqueDy = dFdy(opaquePosition);
    vec3 surfaceNormal = cross(opaqueDx, opaqueDy);
    surfaceNormal /= max(length(surfaceNormal), 1e-12);
    if (dot(surfaceNormal, cameraPosition - opaquePosition) < 0.0) {
        surfaceNormal = -surfaceNormal;
    }
    float horizontalNormal = length(surfaceNormal.xy);
    float signedDistanceToContact = dot(surfaceNormal, waterPosition - opaquePosition) /
        max(horizontalNormal, 0.0001);
    float distanceToContact = abs(signedDistanceToContact);
    float heightBelowWater = waterPosition.z - opaquePosition.z;
    // Flat pool floors have no waterline. Reject distant depth silhouettes too:
    // a quad spanning an object and the background is not a local surface plane.
    float depthContinuity = 1.0 - smoothstep(0.10, 0.25,
        max(length(opaqueDx), length(opaqueDy)));
    float coverage = geometryPresent * depthContinuity *
        smoothstep(0.02, 0.10, horizontalNormal) *
        step(-0.002, heightBelowWater) *
        (1.0 - smoothstep(0.18, 0.28, heightBelowWater)) *
        (1.0 - smoothstep(0.13, 0.16, distanceToContact));
    // A tangent plane can extend above a wholly submerged mesh. Confirm that
    // the predicted waterline really has a dry side before creating foam.
    if (coverage > 0.0 && distanceToContact < 0.16) {
        vec2 outward = surfaceNormal.xy / max(horizontalNormal, 0.0001);
        vec3 insideContact = waterPosition -
            vec3(outward * (signedDistanceToContact + 0.025), 0.0);
        vec4 clip = frame.clipFromWorld * vec4(insideContact, 1.0);
        vec3 ndc = clip.xyz / max(clip.w, 0.0001);
        vec2 uv = vec2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
        float contactDepth = textureLod(sceneDepth,
            clamp(uv, vec2(0.001), vec2(0.999)), 0.0).r;
        float depthSeparation = cameraDepthFromDeviceDepth(contactDepth, nearDepth, farDepth) -
            cameraDepthFromDeviceDepth(ndc.z, nearDepth, farDepth);
        coverage *= 1.0 - smoothstep(-0.001, 0.004, depthSeparation);
        coverage *= float(clip.w > 0.0 && all(greaterThan(uv, vec2(0.0))) &&
            all(lessThan(uv, vec2(1.0))));
    }
    return vec2(distanceToContact, coverage);
}

vec3 waterReflectionNormal(vec2 worldPosition, float rippleField)
{
    // Recover the ripple field's world-X/Y gradient from its screen-space
    // derivatives. This keeps the reflected ray tied to the procedural water
    // instead of wobbling in screen space when the camera moves.
    vec2 positionDx = dFdx(worldPosition);
    vec2 positionDy = dFdy(worldPosition);
    float fieldDx = dFdx(rippleField);
    float fieldDy = dFdy(rippleField);
    float determinant =
        positionDx.x * positionDy.y - positionDx.y * positionDy.x;
    vec2 worldGradient = vec2(0.0);
    if (abs(determinant) > 0.00000001) {
        worldGradient = vec2(
            (fieldDx * positionDy.y - positionDx.y * fieldDy) /
                determinant,
            (positionDx.x * fieldDy - fieldDx * positionDy.x) /
                determinant);
    }
    vec2 slope = worldGradient * reflectionNormalScale;
    float slopeLength = length(slope);
    if (slopeLength > reflectionMaximumSlope) {
        slope *= reflectionMaximumSlope / slopeLength;
    }
    return normalize(vec3(-slope, 1.0));
}

bool projectReflectionSample(
    vec4 clip,
    out vec2 uv,
    out float deviceDepth)
{
    if (clip.w <= 0.0001) {
        return false;
    }
    vec3 ndc = clip.xyz / clip.w;
    uv = vec2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
    deviceDepth = ndc.z;
    return all(greaterThanEqual(uv, vec2(0.001))) &&
        all(lessThanEqual(uv, vec2(0.999))) &&
        deviceDepth >= 0.0 && deviceDepth <= 1.0;
}

bool traceWaterReflection(
    vec3 surfacePosition,
    vec3 reflectionDirection,
    float nearDepth,
    float farDepth,
    float maximumDistance,
    out vec2 hitUv,
    out float hitConfidence)
{
    float clampedMaximumDistance = max(maximumDistance, 0.0);
    float jitter = bayer8x8(ivec2(gl_FragCoord.xy));
    float previousDistance = 0.0;
    float previousSeparation = -farDepth;
    // Projection is linear in homogeneous coordinates. Transform the ray
    // once rather than multiplying a matrix at every march/refinement step.
    vec4 surfaceClip = frame.clipFromWorld * vec4(surfacePosition, 1.0);
    vec4 directionClip = frame.clipFromWorld * vec4(reflectionDirection, 0.0);
    // The biased surface origin itself is known to be in front of anything
    // the opaque depth buffer can reflect. Keeping it as the first lower
    // bound also lets a very close object be refined from the first step.
    bool hasPreviousSample = true;
    for (int stepIndex = 0;
         stepIndex < reflectionMaximumStepCount;
         ++stepIndex) {
        float stepFraction = min(
            (float(stepIndex) + 1.0 + jitter * 0.65) /
                float(reflectionMaximumStepCount),
            1.0);
        float distanceAlongRay = 0.04 +
            clampedMaximumDistance * pow(stepFraction, 1.65);
        vec2 sampleUv;
        float rayDeviceDepth;
        if (!projectReflectionSample(
                surfaceClip + directionClip * distanceAlongRay,
                sampleUv, rayDeviceDepth)) {
            break;
        }

        // Explicit LOD keeps this sample defined inside the varying ray-march
        // loop. The resolved depth target has one level, but implicit texture
        // derivatives here would still be undefined by GLSL.
        float sampledDeviceDepth = textureLod(
            sceneDepth, sampleUv, 0.0).r;
        if (sampledDeviceDepth >= 0.9999) {
            // Treat clear background as the ray remaining in front of the far
            // plane. If the next step enters an object silhouette, the same
            // crossing refinement used for continuous geometry can converge
            // on that edge instead of skipping the reflection entirely.
            previousDistance = distanceAlongRay;
            previousSeparation = -farDepth;
            hasPreviousSample = true;
            continue;
        }
        float rayCameraDepth = cameraDepthFromDeviceDepth(
            rayDeviceDepth, nearDepth, farDepth);
        float sampledCameraDepth = cameraDepthFromDeviceDepth(
            sampledDeviceDepth, nearDepth, farDepth);
        float separation = rayCameraDepth - sampledCameraDepth;
        float thickness = reflectionMinimumThickness +
            distanceAlongRay * reflectionDistanceThicknessScale;
        if (separation < 0.0) {
            previousDistance = distanceAlongRay;
            previousSeparation = separation;
            hasPreviousSample = true;
            continue;
        }

        // A sparse world-space march commonly steps from just in front of a
        // surface to well behind it. Refine that interval in-place rather
        // than requiring one of the coarse samples to land inside a very thin
        // depth window. This is especially important for the elevated camera,
        // where vertical objects occupy a short distance along a reflected
        // ray even though they cover many screen pixels.
        if (separation > thickness && hasPreviousSample &&
            previousSeparation < 0.0) {
            float lowerDistance = previousDistance;
            float upperDistance = distanceAlongRay;
            for (int refinement = 0; refinement < 5; ++refinement) {
                float middleDistance =
                    (lowerDistance + upperDistance) * 0.5;
                vec2 middleUv;
                float middleRayDeviceDepth;
                if (!projectReflectionSample(
                        surfaceClip + directionClip * middleDistance,
                        middleUv,
                        middleRayDeviceDepth)) {
                    lowerDistance = middleDistance;
                    continue;
                }
                float middleSampledDeviceDepth = textureLod(
                    sceneDepth, middleUv, 0.0).r;
                if (middleSampledDeviceDepth >= 0.9999) {
                    lowerDistance = middleDistance;
                    continue;
                }
                float middleSeparation = cameraDepthFromDeviceDepth(
                        middleRayDeviceDepth, nearDepth, farDepth) -
                    cameraDepthFromDeviceDepth(
                        middleSampledDeviceDepth, nearDepth, farDepth);
                if (middleSeparation >= 0.0) {
                    upperDistance = middleDistance;
                    distanceAlongRay = middleDistance;
                    sampleUv = middleUv;
                    separation = middleSeparation;
                } else {
                    lowerDistance = middleDistance;
                }
            }
            thickness = reflectionMinimumThickness +
                distanceAlongRay * reflectionDistanceThicknessScale;
        } else if (separation > thickness) {
            previousDistance = distanceAlongRay;
            previousSeparation = separation;
            hasPreviousSample = true;
            continue;
        }

        float edgeDistance = min(
            min(sampleUv.x, 1.0 - sampleUv.x),
            min(sampleUv.y, 1.0 - sampleUv.y));
        float edgeFade = smoothstep(0.0, 0.08, edgeDistance);
        float distanceFade = 1.0 - smoothstep(
            clampedMaximumDistance * 0.60,
            max(clampedMaximumDistance, 0.001),
            distanceAlongRay);
        float intersectionFade = 1.0 -
            smoothstep(0.0, thickness, separation);
        hitUv = sampleUv;
        hitConfidence = edgeFade * distanceFade *
            mix(0.70, 1.0, intersectionFade);
        return hitConfidence > 0.0;
    }
    hitUv = vec2(0.0);
    hitConfidence = 0.0;
    return false;
}

vec2 shorelineWave(
    float distanceToEdge,
    float alongEdge,
    float time,
    float phase,
    float nearDistance,
    float farDistance,
    float configuredFarThickness)
{
    float nearVariation =
        sin(alongEdge * 8.10 + time * 2.20 + phase) * 0.009 +
        sin(alongEdge * 15.30 - time * 1.45 + phase * 1.70) * 0.005 +
        sin(alongEdge * 24.70 + time * 0.83 + phase * 0.70) * 0.0025;
    float nearCrest = max(nearDistance + nearVariation, 0.005);
    float farVariation =
        sin(alongEdge * 6.30 - time * 1.65 + phase * 0.73) * 0.012 +
        sin(alongEdge * 13.70 + time * 0.88 - phase * 0.41) * 0.005;
    float farCrest = max(farDistance + farVariation, 0.005);
    float farThickness = max(
        configuredFarThickness *
            (0.88 +
                (sin(alongEdge * 11.70 - time * 1.10 + phase) *
                        0.5 +
                    0.5) *
                    0.24),
        0.001);
    float antialiasWidth = max(fwidth(distanceToEdge), 0.002);
    float nearFill = 1.0 - smoothstep(
        nearCrest - antialiasWidth,
        nearCrest + 0.016 + antialiasWidth,
        distanceToEdge);
    float farBand = 1.0 - smoothstep(
        max(farThickness - antialiasWidth, 0.0),
        farThickness + antialiasWidth,
        abs(distanceToEdge - farCrest));
    return clamp(vec2(nearFill, farBand), 0.0, 1.0);
}

vec2 shorelineCornerWave(
    vec2 localPosition,
    vec2 cornerPosition,
    vec2 cornerWorldPosition,
    float time,
    float firstPhase,
    float secondPhase,
    float nearDistance,
    float farDistance,
    float farThickness)
{
    float distanceToCorner = length(localPosition - cornerPosition);
    return max(
        shorelineWave(
            distanceToCorner,
            cornerWorldPosition.x,
            time,
            firstPhase,
            nearDistance,
            farDistance,
            farThickness),
        shorelineWave(
            distanceToCorner,
            cornerWorldPosition.y,
            time,
            secondPhase,
            nearDistance,
            farDistance,
            farThickness));
}

vec2 shorelineFoam(
    uint shorelineMask,
    vec2 localPosition,
    vec2 surfaceSize,
    vec2 worldPosition,
    float time,
    float nearDistance,
    float farDistance,
    float farThickness)
{
    vec2 foam = vec2(0.0);
    vec2 worldOrigin = worldPosition - localPosition;
    if ((shorelineMask & 1u) != 0u) {
        foam = max(
            foam,
            shorelineWave(
                localPosition.y,
                worldPosition.x,
                time,
                0.0,
                nearDistance,
                farDistance,
                farThickness));
    }
    if ((shorelineMask & 2u) != 0u) {
        foam = max(
            foam,
            shorelineWave(
                surfaceSize.x - localPosition.x,
                worldPosition.y,
                time,
                1.7,
                nearDistance,
                farDistance,
                farThickness));
    }
    if ((shorelineMask & 4u) != 0u) {
        foam = max(
            foam,
            shorelineWave(
                surfaceSize.y - localPosition.y,
                worldPosition.x,
                time,
                3.4,
                nearDistance,
                farDistance,
                farThickness));
    }
    if ((shorelineMask & 8u) != 0u) {
        foam = max(
            foam,
            shorelineWave(
                localPosition.x,
                worldPosition.y,
                time,
                5.1,
                nearDistance,
                farDistance,
                farThickness));
    }
    if ((shorelineMask & 16u) != 0u) {
        foam = max(
            foam,
            shorelineCornerWave(
                localPosition,
                vec2(0.0),
                worldOrigin,
                time,
                0.0,
                5.1,
                nearDistance,
                farDistance,
                farThickness));
    }
    if ((shorelineMask & 32u) != 0u) {
        foam = max(
            foam,
            shorelineCornerWave(
                localPosition,
                vec2(surfaceSize.x, 0.0),
                worldOrigin + vec2(surfaceSize.x, 0.0),
                time,
                0.0,
                1.7,
                nearDistance,
                farDistance,
                farThickness));
    }
    if ((shorelineMask & 64u) != 0u) {
        foam = max(
            foam,
            shorelineCornerWave(
                localPosition,
                surfaceSize,
                worldOrigin + surfaceSize,
                time,
                3.4,
                1.7,
                nearDistance,
                farDistance,
                farThickness));
    }
    if ((shorelineMask & 128u) != 0u) {
        foam = max(
            foam,
            shorelineCornerWave(
                localPosition,
                vec2(0.0, surfaceSize.y),
                worldOrigin + vec2(0.0, surfaceSize.y),
                time,
                3.4,
                5.1,
                nearDistance,
                farDistance,
                farThickness));
    }
    return foam;
}

// Refracting ice is absent from the opaque depth buffer. Its rounded-box
// section is supplied at the water plane, using the rendered size and pose.
vec2 translucentObjectShorelines(vec2 worldPosition, float elevation, float time)
{
    vec2 foam = vec2(0.0);
    int count = clamp(int(frame.waterContactMeta.x + 0.5), 0, 32);
    for (int contact = 0; contact < count; ++contact) {
        vec4 center = frame.waterContacts[contact].centerAndElevation;
        vec4 section = frame.waterContacts[contact].halfExtentAndRadius;
        vec2 offset = worldPosition - center.xy;
        float sine = sin(section.w);
        float cosine = cos(section.w);
        vec2 local = vec2(cosine * offset.x + sine * offset.y,
            -sine * offset.x + cosine * offset.y);
        float radius = section.z;
        vec2 corner = abs(local) - max(section.xy - vec2(radius), vec2(0.0));
        float distanceToContact = length(max(corner, vec2(0.0))) +
            min(max(corner.x, corner.y), 0.0) - radius;
        float coverage = step(0.0, distanceToContact) *
            (1.0 - step(0.015, abs(elevation - center.z)));
        foam = max(foam, shorelineWave(
            distanceToContact, dot(local, vec2(0.8, 0.6)), time, 0.0,
            shorelineNearDistance, shorelineFarDistance, shorelineFarThickness) * coverage);
    }
    return foam;
}

// Tiles of water over the bed at this point. The beds of levels are flat, so
// the distance from the shore stands in for the slope a real one would have;
// the wander keeps its line from repeating the outline of the board.
float bankDepth(vec2 worldPosition)
{
    vec2 span = draw.vertices[2].xy - draw.vertices[0].xy;
    vec2 across = clamp((worldPosition - draw.vertices[0].xy) / span, 0.0, 1.0);
    float offshore = mix(
        mix(draw.vertices[0].w, draw.vertices[1].w, across.x),
        mix(draw.vertices[3].w, draw.vertices[2].w, across.x),
        across.y) - 1.0;
    float wander = smoothValueNoise(worldPosition * 0.55 + vec2(5.3, 19.1)) - 0.5;
    offshore = max(offshore + wander * 1.6 * smoothstep(0.2, 1.6, offshore), 0.0);
    return bankSlope * offshore;
}

// What is left of the light after so many tiles of water, for each colour.
// Water takes the colours it does not have itself first.
vec3 lightThroughWater(float depth, vec3 tint, float fade)
{
    float strongest = max(max(tint.r, tint.g), max(tint.b, 0.001));
    vec3 taken = mix(vec3(1.5), vec3(0.7), tint / strongest);
    return exp(-fade * taken * depth);
}

void main()
{
    bool visualizeCausticsOnly =
        abs(draw.materialOptions.w) > 1.5;
    if (draw.materialOptions.w < 0.0 && !visualizeCausticsOnly) {
        ivec2 ditherPixel = ivec2(floor(gl_FragCoord.xy * 0.5));
        if (bayer8x8(ditherPixel) >= 0.56) {
            discard;
        }
    }

    // Side quads run from the base to the waterline. Continue the surface
    // pattern down the cut face in world space, including across tile seams.
    bool side = draw.vertices[0].z != draw.vertices[3].z;
    float depth = max(draw.vertices[3].z - inWorldPosition.z, 0.0);
    vec2 worldPosition = side ? inWorldPosition.xy + vec2(0.65, 0.65) * depth
        : draw.gridColor.xy + vec2(inFaceCoordU, inFaceCoordV);
    float frequency = max(draw.textureOptions.x, 0.01);
    float time = draw.gridColor.z * draw.textureOptions.y;
    // Rounded, not nudged by a half: with all 24 bits in use a half is lost to
    // the next whole number.
    uint waterFlags = uint(round(max(draw.textureOptions.w, 0.0)));
    vec2 streamWavelets = waterStreamWavelets(
        vec2(inFaceCoordU, inFaceCoordV), draw.materialOptions.yz,
        (waterFlags >> 8u) & 15u, (waterFlags >> 12u) & 15u, time);
    float rippleCrestHalfWidth =
        max(draw.normalAndAmbientRed.z, 0.001);
    float rippleHaloWidth =
        max(draw.normalAndAmbientRed.w, rippleCrestHalfWidth);

    float secondaryThicknessScale =
        max(draw.sunRadianceAndAmbientBlue.w, 0.05);
    vec2 caustics;
    vec2 secondaryCaustics;
    waterRipplePatterns(
        worldPosition,
        frequency,
        time,
        rippleCrestHalfWidth,
        rippleHaloWidth,
        secondaryThicknessScale,
        caustics,
        secondaryCaustics);
    float bodyTone = broadWaterTone(
        worldPosition,
        draw.gridColor.z,
        draw.sunDirectionAndAmbientGreen.x,
        draw.sunDirectionAndAmbientGreen.w,
        draw.sunRadianceAndAmbientBlue.x);
    vec3 waterTint = draw.color.rgb * mix(
        draw.sunDirectionAndAmbientGreen.y,
        draw.sunDirectionAndAmbientGreen.z,
        bodyTone);
    if (side) {
        if (visualizeCausticsOnly) discard;
        // Only horizontal water reflects the sky, bends the scene and carries
        // foam. Let the floor show through the deeper, darker sides.
        float falloff = smoothstep(0.0, 1.0, depth);
        float rim = 1.0 - smoothstep(0.0, max(0.025, fwidth(depth)), depth);
        float glints = (caustics.x * 0.15 + caustics.y * 0.45) * draw.passData[3].x;
        vec3 tint = waterTint * mix(0.92, 0.46, falloff);
        tint = mix(tint, followSurfaceColor(draw.shadowOptions.rgb), glints + 0.26 * rim);
        outColor = vec4(tint, clamp(draw.color.a * (1.05 + 0.20 * falloff), 0.0, 1.0));
        return;
    }
    vec2 impactRipples = waterImpactRipples(worldPosition, inWorldPosition.z);

    // Treat the shared ripple field as a thin refractive lens. Its
    // screen-space gradient points toward the neighboring scene sample that
    // a bent ray would reach. Dividing by fwidth keeps the displacement
    // stable across render scales and perspective foreshortening. A slope
    // under `gentlestLens` a tile bends less and less: a field that is all but
    // flat has no direction to speak of, and a full step along it tears the
    // bed of clear water into streaks.
    float diffractionField =
        caustics.x * 0.70 + caustics.y * 0.30 +
        secondaryCaustics.x * 0.20 +
        secondaryCaustics.y * 0.10 +
        impactRipples.x * 0.25 + impactRipples.y * 0.55 +
        streamWavelets.x * 0.12 + streamWavelets.y * 0.32;
    vec2 diffractionGradient = vec2(
        dFdx(diffractionField),
        dFdy(diffractionField));
    const float gentlestLens = 24.0;
    vec2 pixelTiles = fwidth(worldPosition);
    vec2 diffractionFlow = diffractionGradient / max(
        fwidth(diffractionField),
        max(gentlestLens * max(pixelTiles.x, pixelTiles.y), 0.0001));
    // Evaluate derivatives before any depth-dependent branch. Neighboring
    // fragments can disagree about opaque coverage at a shoreline, while a
    // derivative operation must remain in uniform control flow.
    vec3 reflectionNormal = waterReflectionNormal(
        worldPosition, diffractionField);

    vec2 sceneSize = vec2(textureSize(sceneColor, 0));
    vec2 sceneUv = gl_FragCoord.xy / sceneSize;
    vec2 refractionOffset =
        diffractionFlow * draw.textureOptions.z *
        vec2(sceneSize.y / max(sceneSize.x, 1.0), 1.0);
    vec3 diffractedScene = texture(
        sceneColor,
        clamp(sceneUv + refractionOffset, vec2(0.001), vec2(0.999))).rgb;

    // Project the ripple field from the water plane to the opaque geometry's
    // actual point along the camera ray. This separates the illuminated bands
    // from the surface crests by an amount that grows with water depth and
    // changes naturally as the camera moves.
    float nearDepth = max(draw.normalAndAmbientRed.x, 0.001);
    float farDepth = max(draw.normalAndAmbientRed.y, nearDepth + 0.001);
    float opaqueDeviceDepth = texture(sceneDepth, sceneUv).r;
    float waterCameraDepth = cameraDepthFromDeviceDepth(
        gl_FragCoord.z, nearDepth, farDepth);
    float opaqueCameraDepth = cameraDepthFromDeviceDepth(
        opaqueDeviceDepth, nearDepth, farDepth);
    float distanceBehindWater = max(
        opaqueCameraDepth - waterCameraDepth,
        0.0);
    float geometryPresent = 1.0 - step(0.9999, opaqueDeviceDepth);
    vec2 objectContact = opaqueWaterContact(inWorldPosition, waterCameraDepth,
        opaqueCameraDepth, geometryPresent, nearDepth, farDepth);
    vec2 cameraPosition = frame.cameraPositionAndNearPlane.xy;
    vec2 causticProjectionOffset =
        (worldPosition - cameraPosition) *
        (distanceBehindWater / max(waterCameraDepth, 0.001)) *
        geometryPresent;
    vec2 projectedCaustics = vec2(0.0);
    vec2 projectedSecondaryCaustics = vec2(0.0);
    vec2 projectedPatternPosition =
        (worldPosition + causticProjectionOffset) * frequency +
        vec2(time * 0.10, -time * 0.075);
    // These derivatives execute for every fragment before the depth-dependent
    // branch. Conditional ripple evaluation propagates them through the warp
    // analytically, then projects them onto the scalar boundary gradient.
    vec2 projectedPatternPositionDx = dFdx(projectedPatternPosition);
    vec2 projectedPatternPositionDy = dFdy(projectedPatternPosition);
    // Exterior water commonly has only the clear background behind it. The
    // projected pattern was still evaluated there even though the coverage
    // below is multiplied by zero. Keep the expensive second pattern only
    // for fragments where it can affect copied opaque geometry.
    if (geometryPresent > 0.0) {
        projectedWaterRipplePatterns(
            projectedPatternPosition,
            projectedPatternPositionDx,
            projectedPatternPositionDy,
            time,
            rippleCrestHalfWidth,
            rippleHaloWidth,
            secondaryThicknessScale,
            projectedCaustics,
            projectedSecondaryCaustics);
    }

    // Apply the projected bands before tinting so they belong to the geometry
    // below the plane instead of reading as another surface decal.
    float underwaterCausticCoverage = clamp(
        projectedCaustics.x * 0.35 +
            projectedCaustics.y * 0.65 +
            projectedSecondaryCaustics.x * 0.08 +
            projectedSecondaryCaustics.y * 0.12,
        0.0,
        1.0) * geometryPresent;
    diffractedScene *= 1.0 +
        underwaterCausticCoverage *
            clamp(draw.passData[3].w, 0.0, 1.0);

    // Debug view: retain the ripple-driven ray bend and focused light on the
    // copied opaque geometry, but bypass every visible water-surface layer.
    if (visualizeCausticsOnly) {
        outColor = vec4(diffractedScene, 1.0);
        return;
    }

    // The light that reaches the bed and comes back crosses the water, and the
    // water's own colour is that light scattered on the way, so both go dark
    // with depth, the bed sooner. Depth is read where the bent ray lands.
    float bentDepth = cameraDepthFromDeviceDepth(
        texture(sceneDepth, clamp(sceneUv + refractionOffset, vec2(0.001), vec2(0.999))).r,
        nearDepth, farDepth);
    float below = geometryPresent > 0.0
        ? (frame.cameraPositionAndNearPlane.z - inWorldPosition.z) *
            max(bentDepth - waterCameraDepth, 0.0) / max(waterCameraDepth, 0.001)
        : 1.0;
    float waterDepth = min(below, 4.0) + bankDepth(inWorldPosition.xy);
    float depthFade = float((waterFlags >> 16u) & 255u) / 255.0 * fullDepthFade;
    vec3 lightLeft = lightThroughWater(waterDepth, waterTint, depthFade);
    float clearness = (1.0 - clamp(draw.color.a, 0.0, 0.95)) *
        exp(-0.35 * depthFade * waterDepth);
    vec3 waterColor = mix(
        waterTint * pow(lightLeft, vec3(0.6)),
        diffractedScene * lightLeft,
        clearness);

    float reflectionStrength =
        clamp(draw.materialOptions.x, 0.0, 1.0);
    float reflectionMaxDistance = max(draw.gridColor.w, 0.0);
    vec3 viewDirection = normalize(
        frame.cameraPositionAndNearPlane.xyz - inWorldPosition);
    vec3 reflectionDirection = reflect(-viewDirection, reflectionNormal);
    vec2 reflectionUv;
    float reflectionConfidence;
    if (reflectionStrength > 0.0 && reflectionDirection.z > 0.01 &&
        traceWaterReflection(
            inWorldPosition + reflectionNormal * 0.025,
            reflectionDirection,
            nearDepth,
            farDepth,
            reflectionMaxDistance,
            reflectionUv,
            reflectionConfidence)) {
        vec3 reflectedScene = textureLod(
            sceneColor, reflectionUv, 0.0).rgb;
        float facing = clamp(
            dot(reflectionNormal, viewDirection), 0.0, 1.0);
        // Physical water viewed this close to its normal has a very weak
        // Fresnel response. That is nearly invisible through the game's
        // intentionally opaque, saturated water tint, so use a stylized floor
        // while retaining the normal grazing-angle increase.
        float fresnel = 0.32 + 0.68 *
            pow(1.0 - facing, 5.0);
        waterColor = mix(
            waterColor,
            reflectedScene,
            clamp(
                reflectionStrength * reflectionConfidence * fresnel,
                0.0,
                1.0));
    }

    float secondaryRippleCoverage = clamp(
        secondaryCaustics.x * 0.12 +
            secondaryCaustics.y * 0.88,
        0.0,
        1.0);
    // What the surface carries is lit by the water around it as well, or its
    // lines would stand out over the dark parts.
    float surfaceLight = mix(1.0, dot(lightLeft, vec3(1.0 / 3.0)), 0.7);
    float secondaryRippleStrength =
        secondaryRippleCoverage * surfaceLight *
        clamp(draw.shadowOptions.a, 0.0, 1.0);
    vec3 waterWithSecondaryRipples = mix(
        waterColor,
        followSurfaceColor(draw.shadowOptions.rgb),
        secondaryRippleStrength);

    vec3 rippleColor = followSurfaceColor(mix(
        vec3(0.36, 0.43, 0.76),
        vec3(0.76, 0.78, 0.96),
        caustics.y));
    float rippleHaloStrength =
        max(draw.sunRadianceAndAmbientBlue.y, 0.0);
    float rippleCrestStrength =
        max(draw.sunRadianceAndAmbientBlue.z, 0.0);
    float rippleStrength = clamp(
        caustics.x * rippleHaloStrength +
            caustics.y * rippleCrestStrength,
        0.0,
        min(rippleHaloStrength + rippleCrestStrength, 1.0));
    rippleStrength *= surfaceLight * clamp(draw.passData[3].x, 0.0, 1.0);

    vec3 finalWaterColor =
        mix(waterWithSecondaryRipples, rippleColor, rippleStrength);
    float tileBorder = waterTileBorderMask(
        worldPosition,
        draw.gridColor.z,
        max(draw.passData[1].x, 0.0),
        max(draw.passData[1].y, 0.0),
        max(draw.passData[1].z, 0.01),
        draw.passData[1].w);
    tileBorder *= waterTileBorderBoardFade(
        worldPosition,
        draw.passData[2].xy,
        max(draw.passData[2].zw, vec2(0.0)),
        tileBorderExteriorFadeDistance);
    finalWaterColor = mix(
        finalWaterColor,
        followSurfaceColor(draw.passData[0].rgb),
        tileBorder * surfaceLight * clamp(draw.passData[0].a, 0.0, 1.0));
    vec3 streamFoamColor = mix(rippleColor, vec3(0.94, 0.98, 1.00), 0.55);
    finalWaterColor = mix(finalWaterColor, streamFoamColor,
        clamp(streamWavelets.x * 0.12 + streamWavelets.y * 0.70, 0.0, 0.80));
    uint shorelineMask = waterFlags & 255u;
    vec2 foamLayers = shorelineFoam(
        shorelineMask,
        vec2(inFaceCoordU, inFaceCoordV),
        draw.materialOptions.yz,
        worldPosition,
        time,
        shorelineNearDistance,
        shorelineFarDistance,
        shorelineFarThickness);
    foamLayers = max(foamLayers, shorelineWave(
        objectContact.x,
        dot(worldPosition, vec2(0.8, 0.6)),
        time,
        0.0,
        shorelineNearDistance,
        shorelineFarDistance,
        shorelineFarThickness) * objectContact.y);
    foamLayers = max(foamLayers,
        translucentObjectShorelines(worldPosition, inWorldPosition.z, time));
    float nearFoamOpacity =
        clamp(draw.passData[3].y, 0.0, 1.0);
    float farFoamOpacity =
        clamp(draw.passData[3].z, 0.0, 1.0);
    float foamStrength =
        max(
            foamLayers.x * nearFoamOpacity,
            foamLayers.y * farFoamOpacity);
    finalWaterColor = mix(
        finalWaterColor,
        vec3(0.94, 0.98, 1.00),
        foamStrength);
    finalWaterColor = mix(
        finalWaterColor,
        vec3(0.78, 0.94, 1.00),
        clamp(impactRipples.x * 0.12 + impactRipples.y * 0.82, 0.0, 1.0));

    outColor = vec4(finalWaterColor, 1.0);
}
