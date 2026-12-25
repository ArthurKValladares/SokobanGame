#version 460
#extension GL_GOOGLE_include_directive : require

// The board from above for the weather to land on and flow over, from the
// depth map of the same view.
#include "Weather.glsl"

layout(set = 0, binding = 19) uniform sampler2D groundDepth;

layout(location = 0) out vec4 outColor;

void main()
{
    ivec2 size = textureSize(groundDepth, 0);
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    float texelsPerTile = float(size.x) / frame.weather.mapArea.z;
    vec2 place = frame.weather.mapArea.xy + gl_FragCoord.xy / texelsPerTile;
    float top = frame.weather.mapArea.w;
    float height = top * (1.0 - texelFetch(groundDepth, pixel, 0).r);
    if (isWater(place)) {
        height = max(height, waterHeight);
    }
    float total = 0.0;
    float weights = 0.0;
    for (int y = -3; y <= 3; ++y) {
        for (int x = -3; x <= 3; ++x) {
            float weight = exp(-float(x * x + y * y) * 0.18);
            ivec2 tap = clamp(pixel + ivec2(vec2(x, y) * texelsPerTile * 0.2), ivec2(0), size - 1);
            total += top * (1.0 - texelFetch(groundDepth, tap, 0).r) * weight;
            weights += weight;
        }
    }
    vec2 low = floor(place - 0.5) + 0.5;
    vec2 part = place - low;
    float piece = mix(
        mix(float(isPiece(low)), float(isPiece(low + vec2(1, 0))), part.x),
        mix(float(isPiece(low + vec2(0, 1))), float(isPiece(low + vec2(1, 1))), part.x), part.y);
    outColor = vec4(height, 0.0, total / weights, piece);
}
