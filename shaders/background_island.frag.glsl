#version 460
#extension GL_GOOGLE_include_directive : require

#include "SceneFrame.glsl"
#include "SkyCloudLayer.glsl"
#include "BackgroundIslandMist.glsl"
#include "BackgroundIslandSurface.glsl"
#include "BackgroundIslandDraw.glsl"

layout(location = 0) in vec3 inWorldPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec3 inPaint;
layout(location = 3) in float inSurface;
layout(location = 4) in vec3 inModelPosition;
layout(location = 5) in vec3 inModelNormal;

layout(location = 0) out vec4 outColor;

// One of the sky's banks as it lies over a point of an island. The shapes
// are SkyCloudLayer.glsl's; the colours are sky_clouds.frag.glsl's, and have
// to be kept like them by hand.
vec4 cloudBankOver(vec3 camera, vec3 ray, int bank, float haze, vec3 shade, vec3 lit)
{
    float visibility = skyCloudVisibility(ray);
    if (visibility <= 0.0 || camera.z <= skyCloudBankHeight[bank]) {
        return vec4(0.0);
    }
    vec2 relief;
    vec2 textureSlope;
    float clump;
    float cover = skyCloudCover(
        skyCloudPlaceAlongRay(camera, ray, bank, pc.air.x), pc.air.x,
        skyCloudBankCoverage[bank], skyCloudBankOpacity[bank],
        skyCloudFineDetail(ray), relief, textureSlope, clump);
    if (cover <= 0.0) {
        return vec4(0.0);
    }
    return vec4(backgroundIslandCloudColor(relief, textureSlope,
        pc.sunDirection.xyz, shade, lit, haze), cover * visibility);
}

void main()
{
    vec3 camera = frame.cameraPositionAndNearPlane.xyz;
    vec3 ray = normalize(inWorldPosition - camera);
    vec3 normal = normalize(inNormal);
    // Walls and roots are open shells: light whichever side is seen.
    if (dot(normal, ray) > 0.0) {
        normal = -normal;
    }
    vec3 sun = normalize(pc.sunDirection.xyz);
    // The light is let round the form a little on stone and further on
    // foliage, whose normals already lean out of the middle of its canopy
    // (tools/make_background_islands.py): a tree is lit as one soft mass,
    // and its bunches of leaves show in its outline and its paint.
    int kind = int(inSurface * 8.0 + 0.5);
    float leaf = kind == backgroundIslandLeaf ? 1.0 : 0.0;
    float wrap = mix(0.20, 0.60, leaf);
    float lit = max((dot(normal, normalize(pc.lightDirection.xyz)) + wrap) / (1.0 + wrap), 0.0);
    vec3 light = pc.ambientRadiance.rgb * (0.62 + 0.38 * normal.z)
        + pc.sunRadiance.rgb * lit * mix(1.0, 0.85, leaf);
    // The grain of what the surface is made of, over its paint.
    float pixel = max(length(dFdx(inModelPosition)), length(dFdy(inModelPosition)));
    vec3 color = inPaint * light * backgroundIslandSurfaceTone(kind, inModelPosition,
        normalize(inModelNormal), pixel, pc.part.x, pc.skyTint.w);

    // Haze thickens with depth below the board. Its colour leans toward the
    // open sky behind, so a far island fades into the air instead of going
    // grey against it.
    float horizon = pow(1.0 - abs(ray.z), 3.0);
    vec3 openSky = mix(vec3(0.25, 0.29, 0.53), vec3(0.68, 0.52, 0.61), horizon) * 0.43;
    vec3 air = mix(vec3(0.30, 0.27, 0.40), openSky, pc.air.z) * pc.skyTint.rgb;
    color = mix(color, air, 1.0 - exp(-max(-inWorldPosition.z, 0.0) * pc.air.y));

    // The banks and mist sheets that stand above this point lie over it, the
    // nearest last. Those below it are hidden by the island itself.
    vec4 spheres[backgroundIslandMistSphereCapacity];
    spheres[0] = pc.island;
    float height = inWorldPosition.z;
    vec4 sheet;
#define LAY_OVER(sheetHeight, sheetColor) \
    if ((sheetHeight) > height) { \
        sheet = sheetColor; \
        color = mix(color, sheet.rgb * pc.skyTint.rgb, sheet.a); \
    }
    LAY_OVER(skyCloudBankHeight[0], cloudBankOver(camera, ray, 0, 0.55,
        vec3(0.27, 0.28, 0.49), vec3(0.66, 0.56, 0.61)))
    LAY_OVER(backgroundIslandMistHeight[0], backgroundIslandMistSheet(camera, ray, 0,
        pc.air.x, sun, vec2(pc.air.w, pc.sunDirection.w), spheres, 1))
    LAY_OVER(skyCloudBankHeight[1], cloudBankOver(camera, ray, 1, 0.18,
        vec3(0.18, 0.20, 0.42), vec3(0.54, 0.44, 0.53)))
    LAY_OVER(backgroundIslandMistHeight[1], backgroundIslandMistSheet(camera, ray, 1,
        pc.air.x, sun, vec2(pc.air.w, pc.sunDirection.w), spheres, 1))
    LAY_OVER(skyCloudBankHeight[2], cloudBankOver(camera, ray, 2, 0.05,
        vec3(0.34, 0.32, 0.55), vec3(0.95, 0.71, 0.58)))
    LAY_OVER(backgroundIslandMistHeight[2], backgroundIslandMistSheet(camera, ray, 2,
        pc.air.x, sun, vec2(pc.air.w, pc.sunDirection.w), spheres, 1))

    // Like the sky: alpha is the ambient-occlusion mask, and none applies.
    outColor = vec4(color, 0.0);
}
