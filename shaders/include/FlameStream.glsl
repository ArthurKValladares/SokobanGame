#ifndef SOKOBAN_FLAME_STREAM_GLSL
#define SOKOBAN_FLAME_STREAM_GLSL

float flameHash(vec2 cell)
{
    vec3 p = fract(vec3(cell.xyx) * 0.1031);
    p += dot(p, p.yzx + 33.33);
    return fract((p.x + p.y) * p.z);
}

float flameNoise(vec2 position)
{
    vec2 cell = floor(position);
    vec2 local = fract(position);
    vec2 blend = local * local * (3.0 - 2.0 * local);
    return mix(mix(flameHash(cell), flameHash(cell + vec2(1, 0)), blend.x),
        mix(flameHash(cell + vec2(0, 1)), flameHash(cell + vec2(1, 1)), blend.x), blend.y);
}

float flameBillows(vec2 position)
{
    // Broad, smooth lobes dominate. Small detail modulates their folds rather
    // than punching little holes through the fire and making it sparkle.
    return flameNoise(position) * 0.65 +
        flameNoise(position * 2.03 + vec2(7.1, 3.7)) * 0.25 +
        flameNoise(position * 4.07 + vec2(2.8, 9.2)) * 0.10;
}

vec4 flameStreamColor(vec2 uv, vec4 flow, vec4 tint, vec4 surface, vec3 axis,
    vec2 capRange, vec3 impactRange, vec3 worldPosition)
{
    float along = flow.y + uv.y * flow.z;
    float advected = along - flow.x * 4.2;
    if (surface.x > 1.5) {
        // A wisp has one coordinate system over the complete Bezier curve.
        // Its shared edges carry identical noise and opacity, so the pieces
        // cannot expose individual rectangular particle bounds.
        float curveT = surface.y + uv.y * surface.z;
        float across = uv.x * 2.0 - 1.0;
        vec2 position = vec2(across * 1.8 + flow.w, advected * 3.5);
        float billow = flameBillows(position);
        float folds = flameBillows(position * vec2(1.3, 0.75) + vec2(7.1, 2.8));
        float sway = (flameNoise(vec2(advected * 2.0, flow.w + 3.0)) - 0.5) * 0.18;
        float radial = abs(across + sway);
        float density = 0.76 - radial + (billow - 0.5) * 0.28;
        float feather = max(fwidth(density) * 1.2, 0.12);
        float edge = smoothstep(-feather, 0.38 + feather, density);
        float ends = smoothstep(0.0, 0.10, curveT) *
            (1.0 - smoothstep(0.62, 1.0, curveT));
        float opacity = edge * ends * (0.52 + 0.40 * folds) * surface.w;
        float heat = clamp(1.0 - radial + (folds - 0.5) * 0.55, 0.0, 1.1);
        vec3 fire = mix(vec3(1.0, 0.11, 0.003), vec3(1.0, 0.63, 0.035),
            smoothstep(0.05, 0.72, heat));
        fire = mix(fire, vec3(1.0, 0.88, 0.18), smoothstep(0.65, 1.08, heat));
        return vec4(fire * tint.rgb, opacity * tint.a);
    }
    if (surface.x > 0.5) {
        // Wrap the existing billows around a real tube. Sampling a circle
        // makes the pattern continuous at the circumference's UV seam.
        float angle = (surface.y + uv.x * surface.z) * 6.28318530718;
        vec2 circle = vec2(cos(angle), sin(angle));
        vec2 position = vec2(circle.x * 2.4 + circle.y * 0.7 + flow.w,
            advected * 4.5 + circle.y * 2.1);
        vec2 warp = vec2(flameNoise(position * 0.55 + vec2(13.1, 4.7)),
            flameNoise(position * 0.55 + vec2(2.9, 17.3)));
        float billow = flameBillows(position + warp * 2.4);
        float folds = flameBillows(position * vec2(1.65, 0.72) + warp * 3.2);

        vec3 reference = abs(axis.z) < 0.92 ? vec3(0, 0, 1) : vec3(0, 1, 0);
        vec3 radialRight = normalize(cross(axis, reference));
        vec3 radialUp = cross(axis, radialRight);
        float capT = mix(capRange.x, capRange.y, uv.y);
        vec3 normal = (radialRight * circle.x + radialUp * circle.y) *
            sqrt(max(1.0 - capT * capT, 0.0)) + axis * capT;
        vec3 view = normalize(frame.cameraPositionAndNearPlane.xyz - worldPosition);
        float facing = abs(dot(normal, view));
        // Fire thins toward the silhouette instead of reading as a hard
        // plastic cylinder. The view through its middle stays hot and dense.
        float thickness = pow(facing, 0.65);
        float opacity = thickness * (0.40 + 0.48 * billow) * mix(0.32, 1.0,
            smoothstep(0.24, 0.60, folds)) * surface.w;
        if (impactRange.z > 0.0) {
            // The jet sheds its coherent shell as it reaches a surface. The
            // same moving folds leave uneven wisps instead of a closed plug;
            // separate curling tongues and sparks carry the impact outward.
            float remaining = mix(impactRange.x, impactRange.y, uv.y);
            float impact = 1.0 - smoothstep(0.0, impactRange.z, remaining);
            float wisps = smoothstep(0.22 + impact * 0.18, 0.57 + impact * 0.12,
                folds * 0.70 + billow * 0.30);
            opacity *= mix(1.0, wisps, impact) *
                smoothstep(0.0, impactRange.z * 0.40, remaining);
        }
        float heat = clamp(facing * 0.68 + (folds - 0.36) * 0.95 +
            (billow - 0.5) * 0.38, 0.0, 1.2);
        vec3 fire = mix(vec3(1.0, 0.055, 0.002), vec3(1.0, 0.37, 0.012),
            smoothstep(0.05, 0.60, heat));
        fire = mix(fire, vec3(1.0, 0.88, 0.16), smoothstep(0.54, 1.08, heat));
        fire *= 0.64 + folds * 0.62;
        return vec4(fire * tint.rgb, opacity * tint.a);
    }
    float across = uv.x * 2.0 - 1.0;
    vec2 position = vec2(across * 3.0 + flow.w, advected * 4.5);
    vec2 warp = vec2(flameNoise(position * 0.55 + vec2(13.1, 4.7)),
        flameNoise(position * 0.55 + vec2(2.9, 17.3)));
    float billow = flameBillows(position + warp * 2.4);
    float folds = flameBillows(position * vec2(1.65, 0.72) + warp * 3.2);
    float sway = (flameNoise(vec2(advected * 1.8, flow.w + 17.0)) - 0.5) * 0.16;
    float radial = abs(across + sway);
    float nozzle = mix(0.48, 1.0, smoothstep(0.0, 0.65, along));
    float radius = (0.46 + billow * 0.40) * nozzle;

    // A solid central jet feeds broad curling tongues. The noisy density only
    // breaks up the outside, leaving the hot interior connected throughout.
    float density = (radius - radial) * 2.8 + (folds - 0.48) * 0.72;
    float feather = max(fwidth(density) * 1.15, 0.06);
    float opacity = smoothstep(-feather, 0.18 + feather, density);
    float heat = clamp(1.0 - radial / max(radius, 0.01) +
        (folds - 0.5) * 0.72 + (billow - 0.5) * 0.34, 0.0, 1.25);
    vec3 fire = mix(vec3(1.0, 0.10, 0.003), vec3(1.0, 0.64, 0.018),
        smoothstep(0.02, 0.56, heat));
    fire = mix(fire, vec3(1.0, 0.98, 0.28), smoothstep(0.48, 1.12, heat));
    fire *= 0.82 + folds * 0.32;
    return vec4(fire * tint.rgb, opacity * tint.a);
}

#endif
