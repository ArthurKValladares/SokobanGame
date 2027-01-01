#version 460
#extension GL_GOOGLE_include_directive : require

// Fog, dust, sheets of sand or snow, shafts of light and the aurora: the air
// between the eye and what each pixel shows, marched at a reduced size.
// rgb = the light it adds, as display color, a = what it lets through.
#include "Weather.glsl"
#include "WeatherSurface.glsl"

layout(location = 0) out vec4 outColor;

float sunAt(vec3 p)
{
    float sun = sunReaches(p);
    float shade = min(1.0, frame.weather.surfaces.w * 1.4);
    if (sun == 0.0 || shade == 0.0) return sun;
    return sun * mix(1.0, 0.35 + 0.65 * cloudGaps(p), shade);
}

// `base` is the height of the ground under a place, `on` whether it is over
// the land. Low fog lies on the ground, more of it hangs in the air below the
// board, and it spills over the edge in between.
float fogDensity(vec3 p, float base, float on)
{
    vec3 q = vec3(p.xy - windDrift * 1.6 - windDirection * weatherTime * 0.12,
        p.z - (base - groundHeight) * 0.7 + weatherTime * 0.03);
    float lumps = softNoise(q * vec3(0.075, 0.075, 0.14)) * 0.62 +
        softNoise(q * vec3(0.19, 0.19, 0.34) + 0.4) * 0.26 + fineNoise(q * vec3(0.31, 0.31, 0.5)) * 0.12;
    float low = frame.weather.hazeAndGroundFog.w * exp(-max(p.z - base, 0.0) / 0.42) * on *
        smoothstep(0.44, 0.60, lumps) * 1.5;
    float below = (p.z - (groundHeight - 2.1)) / 1.25;
    float sea = (1.0 - on) * exp(-below * below) * smoothstep(0.42, 0.62, lumps + 0.05) * 0.95;
    float spill = (1.0 - on) * exp(-abs(p.z - groundHeight + 0.3) / 0.5) * smoothstep(0.47, 0.63, lumps) * 0.8;
    return frame.weather.media.x * (low + sea + spill);
}

float dustDensity(vec3 p, float base, float on)
{
    float height = p.z - base;
    if (height > 2.2) {
        return 0.0;
    }
    float gust = gustAt(p.xy, weatherTime);
    vec3 q = vec3(p.xy - windDirection * weatherTime * 0.5 - windDrift * 1.5, p.z * 1.2 - weatherTime * 0.12);
    float lumps = softNoise(q * 0.16) * 0.5 + fineNoise(q * 0.30) * 0.5;
    // It comes off land, and is carried a little past its edge.
    float land = smoothstep(groundHeight - 0.75, groundHeight - 0.1, groundAt(p.xy - windDirection * 0.7).b);
    return frame.weather.media.y * smoothstep(0.45, 0.70, lumps) * gust * gust *
        (height > 0.0 ? exp(-height / 0.55) : exp(height / 0.35)) * land * mix(0.55, 1.5, on);
}

float sheetDensity(vec3 p, float base, float on)
{
    float airy = frame.weather.shaftAndAiry.w * on;
    vec2 side = vec2(-windDirection.y, windDirection.x);
    float along = dot(p.xy - windDrift * 7.0, windDirection);
    float across = dot(p.xy, side) + 0.35 * sin(dot(p.xy, windDirection) * 0.45 - weatherTime * 0.7 + p.z);
    float z = p.z - (base - groundHeight) * 0.9;
    float lumps = softNoise(vec3(along * 0.05, across * 0.16, z * 0.26)) * 0.55 +
        fineNoise(vec3(along * 0.10, across * 0.36 + 0.3, z * 0.6)) * 0.45;
    float sheet = mix(smoothstep(0.46, 0.66, lumps), smoothstep(0.42, 0.80, lumps) * 0.9, airy);
    // Little of it blows right behind something tall.
    float lee = 1.0;
    if (on > 0.0) {
        float upwind = max(topAt(p.xy - windDirection * 0.55), topAt(p.xy - windDirection * 1.2));
        lee = mix(1.0, 0.12, on * smoothstep(-0.1, 0.35, upwind - p.z));
    }
    float height = p.z - base;
    float profile = height > 0.0
        ? mix(exp(-height / 0.95),
            smoothstep(0.15, 1.0, height) * exp(-max(height - 1.0, 0.0) / 0.8) * 1.05, airy)
        : exp(height / 1.9);
    return frame.weather.media.z * (sheet * 1.7 + 0.05) * profile * lee;
}

float auroraCurtain(vec3 p, out float hue)
{
    float total = 0.0;
    hue = 0.0;
    for (int band = 0; band < 2; ++band) {
        float f = float(band);
        float y = p.y * 0.8 + f * 7.0 +
            7.8 * softNoise(vec3(p.x * 0.03 + f * 0.4, weatherTime * 0.004, 0.2 + f * 0.3));
        float fold = abs(fract(y * 0.13 + f * 0.37) - 0.5) * 2.0;
        float light = pow(max(0.0, 1.0 - fold * 2.4), 3.0) *
            (0.45 + 0.9 * fineNoise(vec3(p.x * 0.11 + weatherTime * 0.012, f * 0.5, 0.1)));
        total += light;
        hue += light * f;
    }
    hue /= max(total, 0.001);
    return total;
}

void main()
{
    vec2 uv = gl_FragCoord.xy / frame.weather.targetSizes.xy;
    vec3 ray = rayThrough(uv);
    vec4 surface = surfaceAt(uv);
    float top = groundHeight + 4.5;
    float bottom = groundHeight - 9.0;
    float start = max(0.0, (top - eyePosition.z) / min(ray.z, -0.02));
    float end = surface.w > 0.0 ? length(surface.xyz - eyePosition)
                                : (bottom - eyePosition.z) / min(ray.z, -0.02);
    end = min(end, start + 34.0);
    vec3 light = vec3(0.0);
    float through = 1.0;
    vec4 media = frame.weather.media;
    float aurora = frame.weather.effects.x;
    float flash = frame.weather.effects.w;
    int lights = int(frame.weather.lightColorAndCount.w);
    vec3 ambient = frame.weather.ambientAndFlat.rgb;
    vec3 sun = frame.weather.sunLightAndCurve.rgb;
    ambient = mix(vec3(dot(ambient, vec3(0.33))), ambient, 0.55);
    sun = mix(vec3(dot(sun, vec3(0.33))), sun, 0.75);
    float phase = 0.75 + 0.55 * pow(max(dot(ray, towardSun), 0.0), 2.0);
    float dither = fract(52.9829189 * fract(dot(floor(gl_FragCoord.xy), vec2(0.06711056, 0.00583715))));
    // The player's weather quality decides how finely the ray is cut.
    int steps = int(frame.weather.timeAndAmount.w);
    float stepLength = (end - start) / float(steps);
    bool dustOrSheets = media.y > 0.0 || media.z > 0.0;
    for (int i = 0; i < steps && end > start; ++i) {
        vec3 p = eyePosition + ray * (start + (float(i) + dither) * stepLength);
        // Skip empty parts of the ray without changing the sample positions.
        bool fog = media.x > 0.0 && p.z < groundHeight + 2.6;
        bool shafts = media.w > 0.0 && p.z > groundHeight - 3.0;
        bool curtains = aurora > 0.0 && p.z > groundHeight - 0.2;
        if (!fog && !dustOrSheets && !shafts && !curtains) continue;
        float on = 1.0 - smoothstep(-0.3, 1.2, landDistance(p.xy));
        // With no low fog the other two terms vanish over solid land.
        fog = fog && (on < 1.0 || frame.weather.hazeAndGroundFog.w != 0.0);
        curtains = curtains && on < 1.0;
        if (!fog && !dustOrSheets && !shafts && !curtains) continue;
        float base = groundHeight;
        if (on > 0.0 && (fog || dustOrSheets)) {
            base = mix(groundHeight, smoothTopAt(p.xy), on);
        }
        float density = 0.0;
        // How much more of it there is on the way to the sun.
        float shading = 0.0;
        if (fog) {
            density = fogDensity(p, base, on);
            if (density > 0.01) {
                shading = fogDensity(p + towardSun * 0.45, base, on) * 0.9 +
                    fogDensity(p + towardSun * 1.1, base, on) * 0.7;
            }
        }
        if (media.z > 0.0) {
            float sheet = sheetDensity(p, base, on);
            if (sheet > 0.01) {
                shading += sheetDensity(p + towardSun * 0.4, base, on) * 0.8;
            }
            density += sheet;
        }
        if (media.y > 0.0) {
            density += dustDensity(p, base, on);
        }
        float over = weatherClear > 0.0 && (density > 0.0 || shafts) ? overBoard(p) : 0.0;
        density *= 1.0 - weatherClear * 0.8 * over;
        if (density > 0.0) {
            vec3 lit = ambient * (0.62 + 0.25 * exp(-shading)) +
                sun * 0.62 * phase * sunAt(p) * exp(-shading * 1.6);
            if (flash > 0.0) {
                vec3 away = frame.weather.flashAndContrast.xyz - p;
                lit += vec3(0.70, 0.80, 1.0) * flash * 17.0 / (6.0 + dot(away, away));
            }
            for (int j = 0; j < lights; ++j) {
                vec3 away = frame.weather.lights[j].xyz - p;
                lit += frame.weather.lightColorAndCount.rgb * frame.weather.lights[j].w * 0.55 /
                    (0.12 + dot(away, away) * 3.0);
            }
            float passes = exp(-density * stepLength);
            light += through * (1.0 - passes) * frame.weather.hazeAndGroundFog.rgb * lit;
            through *= passes;
        }
        if (shafts) {
            float gap = cloudGaps(p) * sunReaches(p);
            float motes = 0.7 + 0.6 * fineNoise(vec3(p.xy * 0.2, p.z * 0.2) -
                vec3(windDrift * 0.1, weatherTime * 0.01));
            light += through * frame.weather.shaftAndAiry.rgb * media.w * gap * gap * motes * stepLength *
                mix(0.012, 0.046, on) * mix(1.0, 0.6, weatherClear * over) *
                smoothstep(groundHeight + 4.5, groundHeight + 2.5, p.z) *
                smoothstep(groundHeight - 3.0, groundHeight, p.z);
        }
        if (curtains) {
            float hue;
            float curtain = auroraCurtain(p, hue);
            float rise = smoothstep(groundHeight - 0.2, groundHeight + 0.6, p.z) *
                exp(-max(p.z - groundHeight, 0.0) / 1.7);
            light += through * mix(vec3(0.10, 0.95, 0.60), vec3(0.52, 0.28, 1.0),
                clamp(hue + (p.z - groundHeight) * 0.22, 0.0, 1.0)) *
                curtain * rise * (1.0 - on) * aurora * stepLength * 0.34;
        }
    }
    outColor = vec4(light, through);
}
