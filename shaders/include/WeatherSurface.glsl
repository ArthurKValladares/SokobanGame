#ifndef SOKOBAN_WEATHER_SURFACE_GLSL
#define SOKOBAN_WEATHER_SURFACE_GLSL

// What each pixel of the scene shows, from its depth.
layout(set = 0, binding = 5) uniform sampler2D sceneDepth;

// xyz = the place, w = its distance along the view; zero in the open sky.
// Water writes no depth, so its surface is put back in front of the bed.
vec4 surfaceAt(vec2 uv)
{
    ivec2 size = textureSize(sceneDepth, 0);
    float depth = texelFetch(sceneDepth, clamp(ivec2(uv * vec2(size)), ivec2(0), size - 1), 0).r;
    vec2 clip = clipOf(uv);
    bool sky = depth >= 0.9999;
    vec4 world = frame.weather.worldFromClip * vec4(clip, sky ? 0.5 : depth, 1.0);
    vec3 place = world.xyz / world.w;
    if (waterHeight > -100.0 && (sky || place.z < waterHeight)) {
        vec3 ray = place - eyePosition;
        vec3 water = eyePosition + ray * ((waterHeight - eyePosition.z) / ray.z);
        if (ray.z < 0.0 && isWater(water.xy)) {
            return vec4(water, (frame.clipFromWorld * vec4(water, 1.0)).w);
        }
    }
    return sky ? vec4(0.0) : vec4(place, 1.0 / world.w);
}

// A distance to compare: the sky is far away.
float distanceOf(vec4 surface) { return surface.w == 0.0 ? 60.0 : surface.w; }

#endif
