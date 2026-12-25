#version 460
#extension GL_GOOGLE_include_directive : require

// The march starts at another depth in neighbouring pixels. This evens them
// out again, but not across an edge.
#include "Weather.glsl"
#include "WeatherSurface.glsl"

layout(set = 0, binding = 22) uniform sampler2D marchedAir;

layout(location = 0) out vec4 outColor;

void main()
{
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    vec2 size = frame.weather.targetSizes.xy;
    ivec2 last = ivec2(size) - 1;
    float here = distanceOf(surfaceAt(gl_FragCoord.xy / size));
    vec4 total = vec4(0.0);
    float weights = 0.0;
    for (int y = -2; y <= 2; ++y) {
        for (int x = -2; x <= 2; ++x) {
            ivec2 tap = clamp(pixel + ivec2(x, y), ivec2(0), last);
            float there = distanceOf(surfaceAt((vec2(tap) + 0.5) / size));
            float weight = (abs(x) == 2 ? 0.5 : 1.0) * (abs(y) == 2 ? 0.5 : 1.0) *
                exp(-abs(there - here) * 2.5) + 1e-5;
            total += texelFetch(marchedAir, tap, 0) * weight;
            weights += weight;
        }
    }
    outColor = total / weights;
}
