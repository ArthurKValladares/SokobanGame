#version 460
#extension GL_GOOGLE_include_directive : require

#include "SceneFrame.glsl"
#include "SkyCloudLayer.glsl"

// The cloud light map. A texel stands for one place on height zero, inside
// the rectangle the frame names. Its red holds how much of the sky beyond
// the clouds the camera sees through that place: one where its line of
// sight passes between the clouds of all three banks, less through each
// cloud on the way. That is the sky's own answer for the pixel the place
// is drawn at, from the same function, so the sun is let through exactly
// where the picture shows a way through the clouds. Its green holds how
// close that line of sight passes to a cloud, which is where the air shows
// its shafts.
//
// CloudLight.glsl reads the map for every surface and every step through a
// medium, which is why the banks are worked out once here and not there.
layout(location = 0) out vec4 outOpening;

// The same push range as GpuDrawInstance. zw = the map's size in texels.
layout(push_constant) uniform PushConstants
{
    layout(offset = 64) vec4 viewport;
} pc;

void main()
{
    vec2 uv = gl_FragCoord.xy / max(pc.viewport.zw, vec2(1.0));
    vec2 ground = frame.cloudLightMapArea.xy +
        uv / max(frame.cloudLightMapArea.zw, vec2(1.0e-6));
    vec3 camera = frame.cameraPositionAndNearPlane.xyz;
    vec3 ray = normalize(vec3(ground, 0.0) - camera);
    // The banks' finest erosion is smaller than a texel here, and would
    // only shimmer.
    outOpening = vec4(
        skyCloudOpening(camera, ray, frame.cloudLightProjection.z, 0.0),
        0.0, 1.0);
}
