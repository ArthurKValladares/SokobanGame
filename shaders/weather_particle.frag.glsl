#version 460
#extension GL_GOOGLE_include_directive : require

// The shape and color of one particle, premultiplied display color. The
// scene's depth decides what it is behind.
#include "Weather.glsl"
#include "WeatherSurface.glsl"
#include "WeatherParticle.glsl"

layout(set = 0, binding = 23) uniform sampler2D weatherAir;

layout(location = 0) in vec2 inCorner;
layout(location = 1) in float inAlpha;
layout(location = 2) in float inDistance;
layout(location = 3) in float inSeed;
layout(location = 4) in float inLight;
layout(location = 5) flat in float inGround;

layout(location = 0) out vec4 outColor;

void main()
{
    if (inAlpha < 0.003) {
        discard;
    }
    int kind = int(pc.kindAndShadow.x + 0.5);
    bool shadowPass = pc.kindAndShadow.y > 0.5;
    vec2 uv = gl_FragCoord.xy / frame.weather.targetSizes.zw;
    vec4 surface = surfaceAt(uv);
    if (shadowPass) {
        if (surface.w == 0.0 || abs(surface.z - inGround) > 0.09) {
            discard;
        }
    } else if (surface.w > 0.0 && inDistance > surface.w + 0.04) {
        discard;
    }
    vec2 q = inCorner;
    float radius = length(q);
    float mask = 0.0;
    vec3 color = mix(pc.colorA.rgb, pc.colorB.rgb, inSeed);
    if (kind == raindrop || kind == grain) {
        mask = (1.0 - q.x * q.x) * smoothstep(1.0, -0.6, q.y);
    } else if (kind == flake || kind == dustDevil || kind == glint || kind == dust) {
        mask = smoothstep(1.0, 0.1, radius);
    } else if (kind == leaf) {
        float y = q.y / (1.02 - 0.55 * q.x * q.x - 0.25 * q.x);
        mask = smoothstep(0.62, 0.5, abs(y)) * step(abs(q.x), 0.95);
        color *= 0.86 + 0.2 * smoothstep(0.0, 0.10, abs(q.y)) + 0.10 * q.y;
    } else if (kind == petal) {
        float width = 0.62 * sqrt(max(0.0, 1.0 - q.x * q.x)) * (0.75 + 0.35 * q.x);
        mask = smoothstep(width, width - 0.14, abs(q.y)) *
            (1.0 - smoothstep(0.16, 0.0, length(q - vec2(0.98, 0.0))));
        color = mix(color, vec3(1.0), 0.3 * smoothstep(-0.6, 0.9, q.x)) * (1.0 + 0.12 * q.y);
    } else if (kind == ember || kind == firefly) {
        mask = smoothstep(0.30, 0.10, radius) + 0.40 * pow(max(0.0, 1.0 - radius), 2.2);
        color = mix(color, vec3(1.0, 0.98, 0.85), smoothstep(0.28, 0.05, radius) * 0.7);
    } else if (kind == splash) {
        mask = smoothstep(0.22, 0.0, abs(radius - 0.72)) * step(radius, 1.0);
    } else if (kind == dandelionSeed) {
        // inSeed says which part this is: a hair, the haze of them, the
        // stalk or the seed.
        if (inSeed > 0.2 && inSeed < 0.4) {
            mask = smoothstep(1.0, 0.2, radius);
        } else {
            mask = (1.0 - q.x * q.x) *
                (inSeed < 0.1 ? smoothstep(-1.1, 0.5, q.y) * smoothstep(1.02, 0.7, q.y) : 1.0);
        }
        color = inSeed > 0.9 ? vec3(0.50, 0.36, 0.22) : inSeed > 0.4 ? vec3(0.86, 0.82, 0.68)
            : mix(pc.colorA.rgb, pc.colorB.rgb, 0.5);
    } else if (kind == debris) {
        if (inSeed < 0.5) {
            color = mix(vec3(0.80, 0.66, 0.36), vec3(0.95, 0.84, 0.55), inSeed * 2.0);
            mask = smoothstep(1.0, 0.96, abs(q.x)) * smoothstep(1.0, 0.5, abs(q.y));
        } else if (inSeed < 0.88) {
            color = inSeed < 0.72
                ? mix(vec3(0.45, 0.50, 0.22), vec3(0.66, 0.64, 0.32), (inSeed - 0.5) * 4.5)
                : vec3(0.74, 0.44, 0.18);
            mask = smoothstep(1.0, 0.86, abs(q.y) / max(1.0 - q.x * q.x, 0.02)) * step(abs(q.x), 0.98);
        } else {
            color = vec3(0.42, 0.34, 0.27);
            mask = smoothstep(1.0, 0.8,
                length(q * vec2(1.0, 1.05)) + 0.22 * sin(atan(q.y, q.x) * 3.0 + inSeed * 70.0));
        }
        color *= 0.88 + 0.16 * q.y;
    } else if (kind == ashFlake) {
        float angle = atan(q.y, q.x);
        mask = smoothstep(0.95, 0.72, length(q * vec2(1.0, 1.35 + 0.5 * inSeed)) +
            0.16 * sin(angle * 2.0 + inSeed * 40.0) + 0.11 * sin(angle * 5.0 + inSeed * 90.0));
    }
    mask = clamp(mask, 0.0, 1.0) * inAlpha;
    if (shadowPass) {
        mask = kind == dandelionSeed ? smoothstep(1.0, 0.0, radius) * inAlpha
                                     : mask * (smoothstep(1.35, 0.5, radius) * 0.5 + 0.5);
        outColor = vec4(vec3(0.05, 0.05, 0.11) * mask, mask);
        return;
    }
    // Partly inside the haze it flies through.
    mask *= mix(1.0, textureLod(weatherAir, uv, 0.0).a, 0.55);
    float glow = pc.shape.w;
    outColor = vec4(color * mix(1.0, inLight, 1.0 - glow) * mask, mask * (1.0 - glow));
}
