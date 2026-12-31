#ifndef SOKOBAN_WEATHER_GLSL
#define SOKOBAN_WEATHER_GLSL

// What the weather_*.glsl shaders share. A tile is one unit and z is up.
#include "SceneFrame.glsl"

layout(set = 0, binding = 0) uniform sampler2D shadowMap;
// The board from above: r = the height of what is there, water included,
// b = the same, smoothed, a = how close a piece of the puzzle is.
layout(set = 0, binding = 20) uniform sampler2D weatherGround;
// Tiling noise in a cube: r = soft lumps, g = finer ones.
layout(set = 0, binding = 21) uniform sampler3D weatherNoise;

#define weatherTime frame.weather.timeAndAmount.x
#define weatherAmount frame.weather.timeAndAmount.y
#define weatherClear frame.weather.timeAndAmount.z
#define windDirection frame.weather.wind.xy
#define windStrength frame.weather.wind.z
#define windTravel frame.weather.wind.w
#define windDrift frame.weather.driftAndHeights.xy
#define groundHeight frame.weather.driftAndHeights.z
#define waterHeight frame.weather.driftAndHeights.w
#define eyePosition frame.cameraPositionAndNearPlane.xyz
#define towardSun frame.weather.sunAndExposure.xyz

float hash1(float n)
{
    return fract(sin(n * 127.1 + 11.7) * 43758.5453);
}

float softNoise(vec3 p) { return textureLod(weatherNoise, p, 0.0).r; }
float fineNoise(vec3 p) { return textureLod(weatherNoise, p, 0.0).g; }

// Index the uniform block directly. Passing the bitset as a parameter
// copies all 32 vectors into function storage just to read one bit.
bool cellBit(vec2 p, bool water)
{
    vec2 cell = floor(p - frame.weather.mapArea.xy);
    if (any(lessThan(cell, vec2(0.0))) || any(greaterThanEqual(cell, vec2(frame.weather.mapArea.z)))) {
        return false;
    }
    uint index = uint(cell.y) * 64u + uint(cell.x);
    uint block = index >> 7u;
    uint lane = (index >> 5u) & 3u;
    uint word = water ? frame.weather.waters[block][lane] : frame.weather.pieces[block][lane];
    return ((word >> (index & 31u)) & 1u) != 0u;
}
bool isWater(vec2 p) { return cellBit(p, true); }
bool isPiece(vec2 p) { return cellBit(p, false); }

vec4 groundAt(vec2 p)
{
    vec2 uv = (p - frame.weather.mapArea.xy) / frame.weather.mapArea.z;
    return any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))
        ? vec4(0.0) : textureLod(weatherGround, uv, 0.0);
}
// The height of what is there; zero where there is nothing.
float topAt(vec2 p) { return groundAt(p).r; }
// A smooth height for the air to flow over.
float smoothTopAt(vec2 p) { return max(groundAt(p).b, groundHeight); }

// How far outside the land a place is; less than zero inside.
float landDistance(vec2 p)
{
    vec2 outside = max(frame.weather.land.xy - p, p - frame.weather.land.zw);
    return length(max(outside, 0.0)) + min(max(outside.x, outside.y), 0.0);
}

// One where a place is seen in front of the board.
float overBoard(vec3 p)
{
    vec3 ray = p - eyePosition;
    vec3 ground = eyePosition + ray * ((groundHeight - eyePosition.z) / min(ray.z, -0.02));
    return 1.0 - smoothstep(-0.2, 1.3, landDistance(ground.xy));
}

float sunReaches(vec3 p)
{
    vec4 projected = frame.shadowFromWorld * vec4(p, 1.0);
    vec2 uv = projected.xy * 0.5 + 0.5;
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) {
        return 1.0;
    }
    return min(projected.z, 1.0) - 0.003 > textureLod(shadowMap, uv, 0.0).r ? 0.0 : 1.0;
}

// Fronts of wind that cross the board one after another.
float gustAt(vec2 p, float time)
{
    float along = dot(p, windDirection);
    float across = dot(p, vec2(-windDirection.y, windDirection.x));
    return 0.5 + 0.5 * sin(along * 0.62 - time * 1.25 + 1.7 * sin(across * 0.37 + time * 0.23));
}

// The gaps between clouds high above, followed down the sun's rays.
float cloudGaps(vec3 p)
{
    vec2 sky = p.xy - towardSun.xy / towardSun.z * p.z - windDirection * weatherTime * 0.10 - windDrift * 0.5;
    return smoothstep(0.40, 0.60,
        softNoise(vec3(sky * 0.046, 0.3)) * 0.75 + softNoise(vec3(sky * 0.11, 0.7)) * 0.25);
}

vec2 clipOf(vec2 uv) { return vec2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0); }
vec2 uvOf(vec2 clip) { return vec2(clip.x * 0.5 + 0.5, 0.5 - clip.y * 0.5); }

vec3 rayThrough(vec2 uv)
{
    vec4 world = frame.weather.worldFromClip * vec4(clipOf(uv), 0.5, 1.0);
    return normalize(world.xyz / world.w - eyePosition);
}

// Colors are graded and laid over each other as the screen shows them, which
// is how the looks were tuned. These take scene light there and back: the
// exposure, the curve of tonemap.frag.glsl, and the display's encode.
const float shoulderStart = 0.76;
const float shoulderDesaturation = 0.15;

vec3 displayFromScene(vec3 color)
{
    color = max(color, 0.0) * frame.weather.sunAndExposure.w;
    if (frame.weather.sunLightAndCurve.w > 0.5) {
        float low = min(color.r, min(color.g, color.b));
        color -= low < 0.08 ? low - 6.25 * low * low : 0.04;
        float peak = max(color.r, max(color.g, color.b));
        if (peak > shoulderStart) {
            const float d = 1.0 - shoulderStart;
            float shown = 1.0 - d * d / (peak + d - shoulderStart);
            float white = 1.0 - 1.0 / (shoulderDesaturation * (peak - shown) + 1.0);
            color = mix(color * (shown / peak), vec3(shown), white);
        }
    }
    return mix(color * 12.92, 1.055 * pow(max(color, 1e-6), vec3(1.0 / 2.4)) - 0.055,
        greaterThan(color, vec3(0.0031308)));
}

// The curve never reaches one, and near it a little more of a color takes a
// great deal of light, which would bloom. So a color ends at `brightest`, or
// at what the scene had there where that is a light of its own.
vec3 sceneFromDisplay(vec3 color, vec3 scene)
{
    const float d = 1.0 - shoulderStart;
    const float brightest = 1.15;
    color = max(color, 0.0);
    color = mix(color / 12.92, pow((color + 0.055) / 1.055, vec3(2.4)), greaterThan(color, vec3(0.04045)));
    if (frame.weather.sunLightAndCurve.w > 0.5) {
        float shown = max(color.r, max(color.g, color.b));
        if (shown > shoulderStart) {
            float light = max(brightest,
                max(scene.r, max(scene.g, scene.b)) * frame.weather.sunAndExposure.w);
            float limit = 1.0 - d * d / (light + d - shoulderStart);
            color *= min(1.0, limit / shown);
            shown = min(shown, limit);
            float peak = d * d / (1.0 - shown) - d + shoulderStart;
            float white = 1.0 - 1.0 / (shoulderDesaturation * (peak - shown) + 1.0);
            color = max((color - shown * white) / (1.0 - white), 0.0) * (peak / shown);
        }
        float low = min(color.r, min(color.g, color.b));
        color += (low < 0.04 ? 0.4 * sqrt(low) : low + 0.04) - low;
    }
    return color / frame.weather.sunAndExposure.w;
}

#endif
