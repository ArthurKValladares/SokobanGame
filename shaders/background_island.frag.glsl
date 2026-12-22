#version 460
#extension GL_GOOGLE_include_directive : require

#include "SceneFrame.glsl"
#include "SkyCloudLayer.glsl"
#include "BackgroundIslandMist.glsl"
#include "BackgroundIslandSurface.glsl"
#include "BackgroundIslandDraw.glsl"
#include "BackgroundIslandAir.glsl"

layout(location = 0) in vec3 inWorldPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec3 inPaint;
layout(location = 3) in float inSurface;
layout(location = 4) in vec3 inModelPosition;
layout(location = 5) in vec3 inModelNormal;

layout(location = 0) out vec4 outColor;

void main()
{
    vec3 camera = frame.cameraPositionAndNearPlane.xyz;
    vec3 ray = normalize(inWorldPosition - camera);
    vec3 normal = normalize(inNormal);
    // Walls and roots are open shells: light whichever side is seen.
    if (dot(normal, ray) > 0.0) {
        normal = -normal;
    }
    // The light is let round the form a little on stone and further on
    // foliage, whose normals already lean out of the middle of its canopy
    // (tools/make_background_islands.py): a tree is lit as one soft mass,
    // and its bunches of leaves show in its outline and its paint.
    int kind = int(inSurface * 8.0 + 0.5);
    // Water takes the sky's light as if it lay level, also where it turns
    // down over the pond's lip: lit by its face, that strip would be a
    // dark bar across the top of the fall.
    if (kind == backgroundIslandWater) {
        normal = vec3(0.0, 0.0, 1.0);
    }
    float leaf = kind == backgroundIslandLeaf ? 1.0 : 0.0;
    float wrap = mix(0.20, 0.60, leaf);
    float lit = max((dot(normal, normalize(pc.lightDirection.xyz)) + wrap) / (1.0 + wrap), 0.0);
    vec3 light = pc.ambientRadiance.rgb * (0.62 + 0.38 * normal.z)
        + pc.sunRadiance.rgb * lit * mix(1.0, 0.85, leaf);
    // The grain of what the surface is made of, over its paint.
    float pixel = max(length(dFdx(inModelPosition)), length(dFdy(inModelPosition)));
    vec3 color = inPaint * light * backgroundIslandSurfaceTone(kind, inModelPosition,
        normalize(inModelNormal), pixel, pc.part.x, pc.skyTint.w, pc.air.x);

    // Through the haze, and under the banks and mist that stand above it.
    vec4 air = backgroundIslandAir(camera, inWorldPosition);
    if (kind == backgroundIslandGlow) {
        // Molten rock gives off its own light, whatever falls on it, and
        // burns through most of the air that dims the stone round it.
        color = inPaint * backgroundIslandGlowStrength(inModelPosition, pc.part.x, pc.air.x);
        air = mix(air, vec4(0.0, 0.0, 0.0, 1.0), 0.6);
    }
    color = color * air.a + air.rgb;

    // Like the sky: alpha is the ambient-occlusion mask, and none applies.
    outColor = vec4(color, 0.0);
}
