#version 460
#extension GL_GOOGLE_include_directive : require

// The scene in its weather: graded, wet, lit by what the weather brings, with
// the air and the particles in front of it. All of it is done in display
// color; see displayFromScene.
#include "Weather.glsl"
#include "WeatherSurface.glsl"

layout(set = 0, binding = 1) uniform sampler2D sceneColor;
layout(set = 0, binding = 23) uniform sampler2D weatherAir;
layout(set = 0, binding = 24) uniform sampler2D weatherParticles;

layout(location = 0) out vec4 outColor;

vec3 sceneAt(vec2 uv) { return displayFromScene(textureLod(sceneColor, uv, 0.0).rgb); }

// The reduced air at full size, taken from texels at the same distance.
vec4 airAt(vec2 uv, float here)
{
    vec2 size = frame.weather.targetSizes.xy;
    vec2 place = uv * size - 0.5;
    vec2 low = floor(place);
    vec2 part = place - low;
    vec4 total = vec4(0.0);
    float weights = 0.0;
    for (int i = 0; i < 4; ++i) {
        vec2 corner = vec2(i & 1, i >> 1);
        vec2 at = clamp((low + corner + 0.5) / size, vec2(0.0), vec2(1.0));
        vec2 share = mix(1.0 - part, part, corner);
        float weight = share.x * share.y * exp(-abs(distanceOf(surfaceAt(at)) - here) * 3.0) + 1e-4;
        total += textureLod(weatherAir, at, 0.0) * weight;
        weights += weight;
    }
    return total / weights;
}

vec3 normalAt(vec2 uv, vec4 surface)
{
    vec2 reach = 2.0 / frame.weather.targetSizes.zw;
    vec4 left = surfaceAt(uv - vec2(reach.x, 0.0));
    vec4 right = surfaceAt(uv + vec2(reach.x, 0.0));
    vec4 above = surfaceAt(uv - vec2(0.0, reach.y));
    vec4 below = surfaceAt(uv + vec2(0.0, reach.y));
    vec3 across = abs(distanceOf(left) - surface.w) < abs(distanceOf(right) - surface.w)
        ? surface.xyz - left.xyz : right.xyz - surface.xyz;
    vec3 down = abs(distanceOf(above) - surface.w) < abs(distanceOf(below) - surface.w)
        ? surface.xyz - above.xyz : below.xyz - surface.xyz;
    vec3 normal = cross(across, down);
    float size = length(normal);
    normal = size > 1e-9 ? normal / size : vec3(0.0, 0.0, 1.0);
    return dot(normal, surface.xyz - eyePosition) > 0.0 ? -normal : normal;
}

// The light of the curtains on what is under them.
vec3 auroraLight(vec2 p, vec3 normal)
{
    float green = smoothstep(0.46, 0.72, softNoise(
        vec3(p * vec2(0.022, 0.05) + vec2(weatherTime * 0.006, 0.0), 0.15 + weatherTime * 0.003)));
    float violet = smoothstep(0.48, 0.74, softNoise(
        vec3(p * vec2(0.03, 0.06) - vec2(weatherTime * 0.005, 0.0), 0.65)));
    return vec3(0.10, 0.95, 0.58) * green *
            (0.35 + 0.65 * max(dot(normal, normalize(vec3(-0.5, -0.6, 0.62))), 0.0)) +
        vec3(0.50, 0.30, 1.0) * violet *
            (0.35 + 0.65 * max(dot(normal, normalize(vec3(0.7, 0.2, 0.6))), 0.0));
}

// What a puddle mirrors: the scene where the ray meets it, or the sky.
vec3 reflectionAt(vec3 place, vec3 reflected)
{
    float cloud = softNoise(vec3((place.xy + reflected.xy * 6.0) * 0.06 - windDrift * 0.02, 0.6));
    vec3 sky = frame.weather.hazeAndGroundFog.rgb * (0.30 + 0.42 * smoothstep(0.35, 0.7, cloud)) +
        frame.weather.tintAndSaturation.rgb * 0.06;
    float stride = 0.07;
    vec3 p = place + vec3(0.0, 0.0, 0.02);
    for (int i = 0; i < 20; ++i) {
        p += reflected * stride;
        stride *= 1.17;
        vec4 clip = frame.clipFromWorld * vec4(p, 1.0);
        vec2 uv = uvOf(clip.xy / clip.w);
        if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) {
            break;
        }
        float seen = surfaceAt(uv).w;
        if (seen > 0.0 && seen < clip.w - 0.03 && seen > clip.w - 0.9) {
            return sceneAt(uv) * frame.weather.tintAndSaturation.rgb * 0.85;
        }
    }
    return sky;
}

void main()
{
    vec2 uv = gl_FragCoord.xy / frame.weather.targetSizes.zw;
    vec4 original = texelFetch(sceneColor, ivec2(gl_FragCoord.xy), 0);
    vec4 surface = surfaceAt(uv);
    bool hit = surface.w > 0.0;
    if (!hit && frame.weather.ambientAndFlat.w > 0.5) {
        outColor = original;
        return;
    }
    vec3 ray = rayThrough(uv);
    vec4 wet = frame.weather.surfaces;
    vec4 effects = frame.weather.effects;

    vec3 color = displayFromScene(original.rgb);
    if (effects.y > 0.0) {
        // Hot air bends what is behind it.
        vec3 q = hit ? surface.xyz : eyePosition + ray * ((groundHeight - 2.0 - eyePosition.z) / min(ray.z, -0.02));
        vec2 bend = vec2(fineNoise(vec3(q.xy * 0.55, weatherTime * 0.05 - q.z * 0.3)),
            fineNoise(vec3(q.xy * 0.5 + 0.5, weatherTime * 0.045))) - 0.5;
        vec2 bent = clamp(uv + bend * vec2(0.010, 0.014) * effects.y *
            (1.0 - overBoard(q) * (0.45 + 0.5 * weatherClear)), vec2(0.0), vec2(1.0));
        if (abs(surfaceAt(bent).w - surface.w) < 1.2) {
            color = sceneAt(bent);
        }
    }
    vec3 place = hit ? surface.xyz : eyePosition + ray * ((groundHeight - 7.0 - eyePosition.z) / min(ray.z, -0.02));
    // Only wetness, lava, cloud shade and the extra lights need the four
    // neighbouring depth samples. Snow, for example, uses none of them.
    bool needsNormal = wet.x > 0.0 || wet.z > 0.0 || wet.w > 0.0 ||
        effects.x > 0.0 || effects.w > 0.0 || frame.weather.lightColorAndCount.w > 0.0;
    vec3 normal = hit && needsNormal ? normalAt(uv, surface) : vec3(0.0, 0.0, 1.0);
    bool water = hit && abs(place.z - waterHeight) < 0.012 && isWater(place.xy);

    float luminance = dot(color, vec3(0.3, 0.6, 0.1));
    color = mix(vec3(luminance), color, frame.weather.tintAndSaturation.w) * frame.weather.tintAndSaturation.rgb;
    color = (color - 0.42) * frame.weather.flashAndContrast.w + 0.42;
    if (wet.w > 0.0) {
        float gap = cloudGaps(place);
        float shaded = hit ? 1.0 - gap : 0.6 - 0.6 * gap;
        color *= 1.0 - wet.w * shaded * vec3(0.92, 0.84, 0.68) *
            (hit ? mix(0.55, 1.0, sunReaches(place + normal * 0.05)) : 0.7);
    }
    if (hit && wet.x > 0.0) {
        float flat_ = smoothstep(0.75, 0.95, normal.z);
        color *= 1.0 - wet.x * (0.10 + 0.12 * flat_);
        float puddle = water || isPiece(place.xy) || place.z > groundHeight + 0.12 ? 0.0
            : flat_ * smoothstep(0.565, 0.60, softNoise(vec3(place.xy * 0.10, 0.4)) * 0.6 +
                softNoise(vec3(place.xy * 0.27, 0.9)) * 0.4);
        if (puddle > 0.01) {
            vec3 mirror = normalize(vec3(
                (fineNoise(vec3(place.xy * 0.5, weatherTime * 0.11)) - 0.5) * 0.05,
                (fineNoise(vec3(place.xy * 0.5 + 0.4, weatherTime * 0.10)) - 0.5) * 0.05, 1.0));
            color = mix(color, reflectionAt(place, reflect(ray, mirror)), puddle * wet.x * 0.60);
        }
    }
    if (water) {
        if (wet.y > 0.0) {
            color += wet.y * 0.018 * (fineNoise(vec3(place.xy * 1.7, weatherTime * 0.35)) - 0.5);
        }
        if (effects.x > 0.0) {
            vec2 swell = place.xy * vec2(0.20, 0.42);
            vec3 mirror = normalize(vec3(
                (softNoise(vec3(swell, weatherTime * 0.03)) - 0.5) * 0.16 +
                    (fineNoise(vec3(place.xy * vec2(0.35, 0.9), weatherTime * 0.05)) - 0.5) * 0.035,
                (softNoise(vec3(swell + 0.5, weatherTime * 0.028)) - 0.5) * 0.30, 1.0));
            vec3 reflected = reflect(ray, mirror);
            vec3 sky = place + reflected * (9.0 / max(reflected.z, 0.05));
            color += auroraLight(sky.xy * 1.1, vec3(0.0, 0.0, 1.0)) * effects.x * 0.60 *
                (0.8 + 0.4 * fineNoise(vec3(place.xy * vec2(0.3, 1.3), weatherTime * 0.04)));
        }
    } else if (hit && effects.x > 0.0) {
        color += auroraLight(place.xy * 1.25 + place.z * 0.6, normal) * effects.x *
            (0.10 + 0.55 * luminance) * (1.0 - 0.5 * weatherClear) * 0.62;
    }
    if (hit) {
        for (int i = 0; i < int(frame.weather.lightColorAndCount.w); ++i) {
            vec3 away = frame.weather.lights[i].xyz - place;
            float square = dot(away, away);
            if (square < 9.0) {
                color += (color + 0.05) * frame.weather.lightColorAndCount.rgb * frame.weather.lights[i].w *
                    max(dot(normal, away / sqrt(square + 0.01)) * 0.8 + 0.2, 0.0) /
                    (0.45 + square * 2.2) * (1.0 - square / 9.0);
            }
        }
        if (effects.w > 0.0) {
            vec3 toward = normalize(frame.weather.flashAndContrast.xyz - place);
            color += (color * 0.8 + 0.03) * vec3(0.72, 0.80, 1.0) * effects.w *
                (max(dot(normal, toward), 0.0) * 1.15 * (1.0 - smoothstep(0.3, 1.0, normal.z) * 0.7) + 0.10);
        }
        if (wet.z > 0.0) {
            color += (color + 0.04) * vec3(1.0, 0.36, 0.10) * wet.z *
                (1.0 - smoothstep(-0.2, 0.75, normal.z)) *
                smoothstep(groundHeight + 1.2, groundHeight - 1.0, place.z) *
                (1.1 + 0.5 * fineNoise(vec3(place.xy * 0.2, weatherTime * 0.05)));
        }
    } else if (effects.z > 0.0) {
        float across = (length((clipOf(uv) - vec2(-0.1, -1.35)) * vec2(1.10, 1.0)) - 1.62) / 0.24;
        if (across > 0.0 && across < 1.0) {
            vec3 bow = clamp(abs(fract(vec3(0.0, 0.66, 0.33) + (1.0 - across) * 0.78) * 6.0 - 3.0) - 1.0, 0.0, 1.0);
            color += bow * sin(across * 3.1416) * effects.z * 0.28;
        }
    }

    // The air thins right over a piece of the puzzle.
    vec4 air = airAt(uv, distanceOf(surface));
    float keep = hit ? groundAt(place.xy).a * (0.25 + 0.55 * weatherClear) : 0.0;
    color = color * mix(air.a, 1.0, keep) + air.rgb * (1.0 - keep);
    vec4 particles = texelFetch(weatherParticles, ivec2(gl_FragCoord.xy), 0);
    color = color * (1.0 - particles.a) + particles.rgb;
    // The alpha is not an opacity but the ambient share; it stays.
    outColor = vec4(sceneFromDisplay(color, original.rgb), original.a);
}
