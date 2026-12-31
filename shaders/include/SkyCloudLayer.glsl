#ifndef SOKOBAN_SKY_CLOUD_LAYER_GLSL
#define SOKOBAN_SKY_CLOUD_LAYER_GLSL

// One bank of the sky's cumulus, as a function of a place in the bank's own
// plane and of the time. sky_clouds.frag.glsl draws three banks with it, and
// CloudLight.glsl asks the nearest one how much of the sun it lets through.
// Both call skyCloudCover below, so the pools of light on a board and the
// shafts in the air are cut by the very outline the sky draws, and drift and
// change with it.
//
// SkyCloudLayer.hpp is the CPU twin of this file, for what has to know on
// the CPU where the sun falls. sky_cloud_layer reads the constants out of
// this file and holds the two together; change the arithmetic in both.

uint skyCloudHashBits(ivec2 cell)
{
    // Adjacent cells must agree exactly on their shared corners. Floating
    // hashes can round (cell + 1) * constant differently after GPU multiply-add
    // contraction, amplifying the difference into visible lattice seams.
    uvec2 p = uvec2(cell);
    uint h = (p.x * 0x8da6b343u) ^ (p.y * 0xd8163841u);
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    h *= 0x846ca68bu;
    h ^= h >> 16;
    return h;
}

float skyCloudHash(ivec2 cell)
{
    // Keep 24 bits so conversion to float is exact, including negative cells.
    return float(skyCloudHashBits(cell) >> 8) * (1.0 / 16777216.0);
}

vec3 skyCloudSimplexCorner(ivec2 cell, vec2 offset)
{
    const float diagonal = 0.7071067812;
    // The CPU's eight gradients in the same order. The integer part of
    // skyCloudHash(cell) * 8 is exactly the top three bits. Decode them
    // directly so neighbouring fragments need no indexed array reads.
    uint index = skyCloudHashBits(cell) >> 29u;
    bool negative = (index & 1u) != 0u;
    bool vertical = (index & 2u) != 0u;
    float axis = negative ? -1.0 : 1.0;
    vec2 gradient = index >= 4u
        ? vec2(negative ? -diagonal : diagonal, vertical ? -diagonal : diagonal)
        : (vertical ? vec2(0.0, axis) : vec2(axis, 0.0));
    float radius = max(0.5 - dot(offset, offset), 0.0);
    float radius2 = radius * radius;
    float radius3 = radius2 * radius;
    float radius4 = radius2 * radius2;
    float projection = dot(gradient, offset);
    return vec3(radius4 * projection,
        radius4 * gradient - 8.0 * radius3 * projection * offset);
}

// (value, gradient), the value around one half.
vec3 skyCloudBillowNoise(vec2 p)
{
    // Radial contributions on a triangular lattice avoid the square plateaus
    // of interpolated value noise. Shared integer corner hashes and analytic
    // gradients keep the contours and their lighting continuous while drifting.
    const float skew = 0.3660254038;
    const float unskew = 0.2113248654;
    ivec2 cell = ivec2(floor(p + (p.x + p.y) * skew));
    vec2 offset = p - (vec2(cell) - float(cell.x + cell.y) * unskew);
    ivec2 step = offset.x > offset.y ? ivec2(1, 0) : ivec2(0, 1);
    vec3 field = skyCloudSimplexCorner(cell, offset)
        + skyCloudSimplexCorner(cell + step, offset - vec2(step) + unskew)
        + skyCloudSimplexCorner(cell + ivec2(1), offset - 1.0 + 2.0 * unskew);
    // Match the former value-noise contrast so coverage remains equally open.
    return vec3(0.5, 0.0, 0.0) + field * 41.664;
}

vec3 skyCloudPuffs(vec2 p, float presence, float minRadius, float maxRadius,
    float smallBias)
{
    // A smooth union of round domes, at most one per lattice cell, returned as
    // (height, gradient). Each dome is t^2 with t = 1 - distance^2 / radius^2.
    // The union is the 3-norm of the domes: overlapping domes keep their own
    // convex arcs and meet in a tight valley, as cumulus lobes do, where a
    // plain sum would fillet them into one blob. It stays C1, so neither the
    // outline nor the lighting pops while the field drifts.
    // One hash gives a cell its jitter, size and presence. A radius of at most
    // one cell keeps every dome inside the 3x3 neighborhood searched here.
    ivec2 cell = ivec2(floor(p));
    vec2 local = p - vec2(cell);
    float sum = 0.0;
    vec2 slope = vec2(0.0);
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            ivec2 neighbor = ivec2(x, y);
            uint bits = skyCloudHashBits(cell + neighbor);
            if (float(bits >> 24) >= presence * 256.0) {
                continue;
            }
            vec2 jitter = vec2(float(bits & 255u), float((bits >> 8) & 255u))
                * (1.0 / 256.0);
            // smallBias moves the size distribution toward minRadius.
            float size = float((bits >> 16) & 255u) * (1.0 / 255.0);
            size *= mix(1.0, size, smallBias);
            float radius = mix(minRadius, maxRadius, size);
            float inverseRadius2 = 1.0 / (radius * radius);
            vec2 toCenter = vec2(neighbor) + jitter - local;
            float t = max(1.0 - dot(toCenter, toCenter) * inverseRadius2, 0.0);
            float t2 = t * t;
            float t5 = t2 * t2 * t;
            sum += t5 * t;
            slope += toCenter * (4.0 * t5 * inverseRadius2);
        }
    }
    float height = pow(sum, 1.0 / 3.0);
    return vec3(height, slope * (height / max(sum, 1.0e-9)));
}

vec3 skyCloudField(vec2 p, float time)
{
    // The surface texture of the puffs, not their outline. Independent octave
    // motion gently changes it as wind advects the entire bank.
    vec3 field = vec3(0.0);
    float frequency = 0.42;
    float amplitude = 0.57;
    const mat2 octaveRotation = mat2(0.8, 0.6, -0.6, 0.8);
    mat2 basis = octaveRotation;
    for (int octave = 0; octave < 4; ++octave) {
        vec3 n = skyCloudBillowNoise((basis * p) * frequency +
            vec2(13.7, 9.2) * float(octave) +
            time * vec2(0.008, -0.005) * float(octave));
        field += vec3(n.x, transpose(basis) * n.yz * frequency) * amplitude;
        frequency *= 2.03;
        amplitude *= 0.48;
        basis *= octaveRotation;
    }
    return field / 1.039;
}

// The sky's three banks, from the farthest to the nearest: a muted distant
// one, darker blue-violet middle clouds and the peach-lit puffs under the
// island. For each, its plane's world Z, its places per world unit, how far
// its places travel in a second, where its pattern starts, the density a
// place needs to hold cloud, and how thick the cloud then is. Fixed world
// heights give genuine parallax during orbit, top-down view and overworld
// zoom, without attaching clouds to the camera.
const int skyCloudBankCount = 3;
const float skyCloudBankHeight[skyCloudBankCount] =
    float[](-90.0, -52.0, -26.0);
const float skyCloudBankScale[skyCloudBankCount] =
    float[](0.052, 0.084, 0.115);
const vec2 skyCloudBankWind[skyCloudBankCount] = vec2[](
    vec2(0.004, -0.002), vec2(0.007, 0.003), vec2(0.011, -0.004));
const vec2 skyCloudBankSeed[skyCloudBankCount] = vec2[](
    vec2(38.1, 7.4), vec2(-19.3, 31.8), vec2(4.7, -23.6));
const float skyCloudBankCoverage[skyCloudBankCount] =
    float[](0.38, 0.40, 0.42);
const float skyCloudBankOpacity[skyCloudBankCount] =
    float[](1.0, 1.55, 2.0);

// The outline is cumulus: separate round clumps, present in under half of
// the cells, whose edges are scalloped by two finer dome fields. Coverage
// is the density threshold; lowering it grows and merges the clouds. The
// detail fields drift slowly against the clumps so the outlines evolve.
const float skyCloudClumpFrequency = 0.50;
const float skyCloudLobeFrequency = 1.40;
const float skyCloudCrumbFrequency = 3.40;
const float skyCloudLobeAmount = 0.42;
const float skyCloudCrumbAmount = 0.11;
const float skyCloudTextureAmount = 0.14;
// A fine, shallow warp of the dome coordinates bends the arcs so the rims
// are not perfect circles. Keep the amount times the frequency times 3 (the
// noise's peak slope) below one, or the warp folds the outline into
// spikes. The lighting ignores this warp's small effect on the relief.
const float skyCloudRimWarpFrequency = 1.8;
const float skyCloudRimWarpAmount = 0.14;
// Fine noise erodes and extends the rim. It fades in with the clump height,
// so it adds nothing in open sky and the early exits stay exact.
const float skyCloudErosionAmount = 0.32;
const float skyCloudErosionFrequency = 4.8;
// The warped billow field supplies the brushed surface texture and frays
// the rim slightly. Its strong warp must not shape the outline: it shears
// whatever it carries into long streaks.
const float skyCloudWarpFrequency = 0.18;
const float skyCloudWarpStrength = 1.2;
// How far above its threshold the density has to climb for a full cloud.
const float skyCloudEdge = 0.20;

// A world position on a bank's plane, as a place in the bank.
vec2 skyCloudPlace(vec2 world, float scale, vec2 wind, vec2 seed, float time)
{
    return world * scale + wind * time + seed;
}

// How much of what lies behind it a bank hides at one of its places: zero
// in open sky, exactly, and short of one in the thickest cloud. `fineDetail`
// is one, or less where the finest erosion would shrink below a pixel.
// `relief` and `textureSlope` are the slopes of the domes and of the billow
// texture over them, for whoever lights the cloud; both are zero in open
// sky. `clump` is the height of the round clump the place lies on, before
// anything scallops or erodes it: at or over the coverage inside a cloud,
// and falling smoothly to zero some way out from its outline.
float skyCloudCover(vec2 p, float time, float coverage, float opacity,
    float fineDetail, out vec2 relief, out vec2 textureSlope,
    out float clump)
{
    relief = vec2(0.0);
    textureSlope = vec2(0.0);
    vec2 rimWarp = vec2(
        skyCloudBillowNoise(p * skyCloudRimWarpFrequency + vec2(5.3, -14.1)).x,
        skyCloudBillowNoise(p * skyCloudRimWarpFrequency + vec2(-31.7, 8.9)).x)
        - 0.5;
    vec2 q = p + rimWarp * skyCloudRimWarpAmount;
    vec3 clumps = skyCloudPuffs(q * skyCloudClumpFrequency + vec2(3.7, -1.3),
        0.42, 0.5, 1.0, 0.5);
    clump = clumps.x;
    // The most the erosion can add to the density here.
    float erosionReach = 0.5 * skyCloudErosionAmount *
        smoothstep(0.0, 0.3, clumps.x);
    // Most of each layer is open sky. Each detail term below adds at most
    // half its amount, so density cannot reach coverage here and the result
    // is exactly the transparent one.
    const float detailReach = 0.5 * (skyCloudLobeAmount +
        skyCloudCrumbAmount + skyCloudTextureAmount);
    if (clumps.x + detailReach + erosionReach <= coverage) {
        return 0.0;
    }
    vec3 lobes = skyCloudPuffs(q * skyCloudLobeFrequency + vec2(-11.9, 6.2)
        + time * vec2(0.006, -0.004), 1.0, 0.6, 0.95, 0.0);
    float shaped = clumps.x + skyCloudLobeAmount * (min(lobes.x, 1.0) - 0.5);
    // Even a full-height crumb cannot bring this place to the threshold.
    if (shaped + 0.5 * skyCloudCrumbAmount + 0.5 * skyCloudTextureAmount
            + erosionReach <= coverage) {
        return 0.0;
    }
    vec3 crumbs = skyCloudPuffs(q * skyCloudCrumbFrequency + vec2(21.4, 15.8)
        + time * vec2(-0.009, 0.007), 1.0, 0.6, 0.95, 0.0);
    // Clamp the heights so the bound above holds where domes pile up. The
    // unclamped gradients still feed the lighting, which keeps it continuous.
    float shape = shaped + skyCloudCrumbAmount * (min(crumbs.x, 1.0) - 0.5);
    if (shape + 0.5 * skyCloudTextureAmount + erosionReach <= coverage) {
        return 0.0;
    }

    vec3 warpX = skyCloudBillowNoise(p * skyCloudWarpFrequency + 17.2);
    vec3 warpY = skyCloudBillowNoise(p * skyCloudWarpFrequency - 8.4);
    vec2 warp = vec2(warpX.x, warpY.x) - 0.5;
    vec3 field = skyCloudField(p + warp * skyCloudWarpStrength, time);
    // Apply the warp's Jacobian so shading follows the curved contours.
    vec2 slope = field.yz;
    field.yz += skyCloudWarpStrength * skyCloudWarpFrequency *
        (slope.x * warpX.yz + slope.y * warpY.yz);
    // Two octaves of unwarped fine noise, centered on zero, break the rim
    // into ragged bites and wisps without moving the outline on average.
    float coarseErosion = skyCloudBillowNoise(p * skyCloudErosionFrequency
        + vec2(61.3, -47.9) + time * vec2(0.010, -0.006)).x;
    float fineErosion = 0.5;
    if (fineDetail != 0.0) {
        fineErosion = skyCloudBillowNoise((mat2(0.8, 0.6, -0.6, 0.8) * p)
            * (skyCloudErosionFrequency * 2.17)
            + vec2(-18.6, 73.2) + time * vec2(-0.016, 0.012)).x;
    }
    float erosion = coarseErosion * 0.62
        + mix(0.5, fineErosion, fineDetail) * 0.38;
    float density = shape + skyCloudTextureAmount * (field.x - 0.5)
        + erosionReach * (1.0 - 2.0 * erosion);
    float body = smoothstep(coverage, coverage + skyCloudEdge, density);
    if (body == 0.0) {
        return 0.0;
    }
    // Thickness varies across each cloud: broad smooth patches, partly
    // following the billow texture, thin the cloud to 0.40 of the layer's
    // opacity or thicken it to 1.15, so some parts show the sky behind them.
    float thicknessNoise =
        skyCloudBillowNoise(p * 0.8 + vec2(-27.3, 41.9)).x;
    float thickness = mix(0.40, 1.15, smoothstep(0.32, 0.68,
        mix(thicknessNoise, field.x, 0.35)));

    // The domes round the lighting toward each rim; the finer fields count
    // for less so the billow texture stays the dominant surface detail.
    relief = clumps.yz * skyCloudClumpFrequency
        + lobes.yz * (skyCloudLobeFrequency * skyCloudLobeAmount * 0.6)
        + crumbs.yz * (skyCloudCrumbFrequency * skyCloudCrumbAmount * 0.2);
    textureSlope = field.yz;
    return 1.0 - exp(-body * opacity * thickness);
}

// A ray that looks down at the banks: how much each bank shows of itself,
// and how fine its erosion may be. Horizon and upward rays see none. Fade
// out before an almost horizontal intersection can magnify the noise into
// subpixel flicker.
float skyCloudVisibility(vec3 ray)
{
    return smoothstep(0.015, 0.16, -ray.z);
}

float skyCloudFineDetail(vec3 ray)
{
    return smoothstep(0.2, 0.5, -ray.z);
}

// Where a ray from `eye` meets one bank, as a place in it. Only for an eye
// above the bank and a ray skyCloudVisibility lets see it.
vec2 skyCloudPlaceAlongRay(vec3 eye, vec3 ray, int bank, float time)
{
    float distanceToBank =
        (skyCloudBankHeight[bank] - eye.z) / min(ray.z, -0.001);
    return skyCloudPlace(eye.xy + ray.xy * distanceToBank,
        skyCloudBankScale[bank], skyCloudBankWind[bank],
        skyCloudBankSeed[bank], time);
}

// What a ray from `eye` meets of all three banks. x is how much of what
// lies below them the ray still sees: one through open sky, less through
// every cloud on the way. It is what the sky leaves of its own background
// along that ray, bank by bank, and it is what the cloud light lets through
// of the sun. y is how close the ray passes to a cloud: one inside a cloud
// and at its outline, falling to zero where the cloud's clump ends, which
// is some way out into the open sky around it, and zero far from any
// cloud. `fineDetail` scales what skyCloudFineDetail allows the ray; zero
// leaves the finest erosion out for a caller too coarse to hold it.
vec2 skyCloudOpening(vec3 eye, vec3 ray, float time, float fineDetail)
{
    float visibility = skyCloudVisibility(ray);
    if (visibility <= 0.0) {
        return vec2(1.0, 0.0);
    }
    fineDetail *= skyCloudFineDetail(ray);
    float opening = 1.0;
    float beside = 0.0;
    for (int bank = 0; bank < skyCloudBankCount; ++bank) {
        if (eye.z <= skyCloudBankHeight[bank]) {
            continue;
        }
        vec2 relief;
        vec2 textureSlope;
        float clump;
        opening *= 1.0 - visibility * skyCloudCover(
            skyCloudPlaceAlongRay(eye, ray, bank, time), time,
            skyCloudBankCoverage[bank], skyCloudBankOpacity[bank],
            fineDetail, relief, textureSlope, clump);
        beside = max(beside, visibility *
            smoothstep(0.0, skyCloudBankCoverage[bank], clump));
    }
    return vec2(opening, beside);
}

#endif
