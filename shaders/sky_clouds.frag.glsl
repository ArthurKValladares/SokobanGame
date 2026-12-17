#version 460
#extension GL_GOOGLE_include_directive : require

#include "SceneFrame.glsl"
#include "SkyCloudLayer.glsl"
#include "IslandShadow.glsl"
#include "BackgroundIslandMist.glsl"

layout(location = 0) out vec4 outColor;

// The same push range as GpuDrawInstance; the sky needs no texture, mesh or
// persistent target. The viewport includes the origin of a screen-preview inset.
layout(push_constant) uniform PushConstants
{
    mat4 worldFromClip;
    layout(offset = 64) vec4 viewport;
    layout(offset = 80) vec4 animation;
    layout(offset = 96) vec4 sunDirection;
    layout(offset = 112) vec4 skyTint;
    // The mist that gathers round the islands below the board
    // (BackgroundIslandMist.glsl). x = its opacity, y = how strongly it
    // gathers, z = how many of the islands that follow are set.
    layout(offset = 128) vec4 islandMist;
    // Each an island's centre and radius.
    layout(offset = 144) vec4 islands[backgroundIslandMistSphereCapacity];
} pc;

vec3 nightStars(vec3 ray)
{
    // Project world directions so stars stay fixed as the camera translates
    // and clouds drift. The projection has no seams across the horizon.
    vec2 p = ray.xy * (148.0 / max(1.0 - ray.z, 0.001));
    float pixelWidth = max(length(dFdx(p)), length(dFdy(p)));
    ivec2 cell = ivec2(floor(p));
    float chance = skyCloudHash(cell + ivec2(341, -173));
    const float density = 0.20;
    if (chance >= density || pixelWidth >= 0.20) {
        return vec3(0.0);
    }

    vec2 offset = vec2(skyCloudHash(cell + ivec2(-207, 127)),
        skyCloudHash(cell + ivec2(113, 281)));
    vec2 center = mix(vec2(0.18), vec2(0.82), offset);
    float distanceToStar = length(fract(p) - center);
    float brilliance = pow(chance / density, 3.0);
    float radius = mix(0.027, 0.053, brilliance);
    float edge = clamp(pixelWidth * 0.55, 0.001, 0.07);
    float core = 1.0 - smoothstep(max(radius - edge, 0.0),
        radius + edge, distanceToStar);
    float halo = 1.0 - smoothstep(radius, 0.16, distanceToStar);
    float visibility = 1.0 - smoothstep(0.08, 0.20, pixelWidth);
    return vec3(0.66, 0.64, 0.95) * visibility *
        (mix(0.075, 0.49, brilliance) * core + 0.065 * brilliance * halo);
}

// Very broad value noise for the smooth atmosphere below the cloud banks.
float atmosphereNoise(vec2 p)
{
    ivec2 cell = ivec2(floor(p));
    vec2 f = fract(p);
    vec2 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    float a = skyCloudHash(cell);
    float b = skyCloudHash(cell + ivec2(1, 0));
    float c = skyCloudHash(cell + ivec2(0, 1));
    float d = skyCloudHash(cell + ivec2(1));
    float k = a - b - c + d;
    return a + (b - a) * u.x + (c - a) * u.y + k * u.x * u.y;
}

// What the island's shadow leaves of a colour: `amount` of the way to the
// cool dark of unlit cloud.
vec3 inIslandShadow(vec3 color, vec3 shade, float amount)
{
    return mix(color, shade * 0.55, amount);
}

vec3 compositeCloudBank(vec3 below, vec3 camera, vec3 ray, int bank,
    float haze, vec3 shade, vec3 lit, float islandShadow)
{
    float visibility = skyCloudVisibility(ray);
    if (visibility <= 0.0 || camera.z <= skyCloudBankHeight[bank]) {
        return below;
    }
    // The bank's shape is SkyCloudLayer.glsl's, which the cloud light is
    // cut from too. Only the colours are this file's.
    vec2 relief;
    vec2 textureSlope;
    float clump;
    float cover = skyCloudCover(
        skyCloudPlaceAlongRay(camera, ray, bank, pc.animation.x),
        pc.animation.x, skyCloudBankCoverage[bank],
        skyCloudBankOpacity[bank], skyCloudFineDetail(ray),
        relief, textureSlope, clump);
    if (cover <= 0.0) {
        return below;
    }
    float alpha = cover * visibility;

    vec3 normal = normalize(vec3(-(relief * 0.8 + textureSlope * 1.35), 1.0));
    vec3 sun = normalize(pc.sunDirection.xyz);
    float light = clamp(dot(normal, sun), 0.0, 1.0);
    vec3 color = mix(shade, lit, 0.24 + light * 0.76);
    // Thin wisps blend into lavender air; the distant sea loses contrast.
    color = mix(color, vec3(0.52, 0.48, 0.68), haze);
    // Slightly weathered gray separates clouds from the richer island colors
    // while preserving a trace of peach light and blue-violet shadow.
    float gray = dot(color, vec3(0.2126, 0.7152, 0.0722));
    color = mix(color, vec3(gray), 0.22);
    color = inIslandShadow(color, shade, islandShadow);
    return mix(below, color, alpha);
}

vec3 lowerAtmosphere(vec3 sky, vec3 camera, vec3 ray)
{
    // Broad strata below the clouds give the air its own world-space parallax.
    // Shallow views catch the upper peach haze; looking farther down reveals
    // deeper, darker blue-violet air. Depth follows world down, not screen Y.
    const float heights[3] = float[](-115.0, -190.0, -300.0);
    float visibility = smoothstep(0.015, 0.16, -ray.z);
    if (visibility <= 0.0 || camera.z <= heights[0]) {
        return sky;
    }
    float depth = smoothstep(0.10, 0.95, -ray.z);
    // Overlapping weights avoid visible bands between the atmosphere strata.
    vec3 weights = vec3((1.0 - depth) * (1.0 - depth),
        2.0 * depth * (1.0 - depth), depth * depth);
    vec2 sunDirection = pc.sunDirection.xy / max(length(pc.sunDirection.xy), 0.0001);
    vec3 air = vec3(0.0);
    for (int layer = 0; layer < 3; ++layer) {
        float layerDepth = float(layer) * 0.5;
        float distanceToAir = (heights[layer] - camera.z) / min(ray.z, -0.001);
        vec2 world = camera.xy + ray.xy * distanceToAir;
        float broadHaze = atmosphereNoise(world * 0.003
            + vec2(12.8, -6.3) + vec2(7.1, 13.4) * layerDepth);
        float warmth = smoothstep(-1.2, 1.2,
            dot(ray.xy, sunDirection) * 0.65 + (broadHaze - 0.5) * 1.1);
        vec3 shadow = mix(vec3(0.18, 0.22, 0.40),
            vec3(0.09, 0.13, 0.28), layerDepth);
        vec3 sunlit = mix(vec3(0.55, 0.36, 0.34),
            vec3(0.30, 0.22, 0.27), layerDepth);
        // Peach light falls away with depth, leaving the cool palette below.
        air += mix(shadow, sunlit, warmth * (1.0 - layerDepth * 0.25))
            * weights[layer];
    }
    return mix(sky, air, visibility * 0.94);
}

void main()
{
    vec2 uv = (gl_FragCoord.xy - pc.viewport.xy) / max(pc.viewport.zw, vec2(1.0));
    vec4 farPoint = pc.worldFromClip * vec4(uv.x * 2.0 - 1.0,
        1.0 - uv.y * 2.0, 0.999, 1.0);
    vec3 camera = frame.cameraPositionAndNearPlane.xyz;
    vec3 ray = normalize(farPoint.xyz / farPoint.w - camera);
    float horizon = pow(1.0 - abs(ray.z), 3.0);
    vec3 sky = mix(vec3(0.25, 0.29, 0.53), vec3(0.68, 0.52, 0.61), horizon);
    sky = lowerAtmosphere(sky, camera, ray) * 0.43 + nightStars(ray);
    // The island's shadow lies on the nearest bank, and a share of it on
    // what shows through that bank's gaps, so the patch stays in one piece.
    float islandShadow = islandShadowAlongRay(camera, ray) *
        frame.islandShadowArea.w;
    float islandShadowBelow = islandShadow * frame.islandShadowPlane.w;
    sky = inIslandShadow(sky, sky, islandShadowBelow);
    // A muted distant bank, darker blue-violet middle clouds, and peach-lit
    // nearer puffs, in SkyCloudLayer.glsl's order. Broken coverage leaves
    // the deep atmosphere visible.
    // A sheet of mist lies above each bank where an island is near.
    int islandCount = int(pc.islandMist.z + 0.5);
    vec3 sun = pc.sunDirection.xyz;
    vec4 mist;
    sky = compositeCloudBank(sky, camera, ray, 0, 0.55,
        vec3(0.27, 0.28, 0.49), vec3(0.66, 0.56, 0.61), islandShadowBelow);
    mist = backgroundIslandMistSheet(camera, ray, 0, pc.animation.x, sun,
        pc.islandMist.xy, pc.islands, islandCount);
    sky = mix(sky, mist.rgb, mist.a);
    sky = compositeCloudBank(sky, camera, ray, 1, 0.18,
        vec3(0.18, 0.20, 0.42), vec3(0.54, 0.44, 0.53), islandShadowBelow);
    mist = backgroundIslandMistSheet(camera, ray, 1, pc.animation.x, sun,
        pc.islandMist.xy, pc.islands, islandCount);
    sky = mix(sky, mist.rgb, mist.a);
    sky = compositeCloudBank(sky, camera, ray, 2, 0.05,
        vec3(0.34, 0.32, 0.55), vec3(0.95, 0.71, 0.58), islandShadow);
    mist = backgroundIslandMistSheet(camera, ray, 2, pc.animation.x, sun,
        pc.islandMist.xy, pc.islands, islandCount);
    sky = mix(sky, mist.rgb, mist.a);
    // Scene alpha is the ambient-occlusion mask, never background opacity.
    outColor = vec4(sky * pc.skyTint.rgb, 0.0);
}
