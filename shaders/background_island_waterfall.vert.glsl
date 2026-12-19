#version 460
#extension GL_GOOGLE_include_directive : require

// The water of a waterfall off a background island
// (BackgroundIslandWaterfall.glsl), drawn with the islands and after them,
// blended over them and tested against the depth they wrote. There are no
// vertex buffers: the vertex's number says which particle it belongs to and
// which corner of it it is.
//
// The fall moves in a space of its own, which worldFromModel places: the
// origin where its pond's water ends, just past the edge of the column and
// already turning down, +X out from the wall, +Y along the edge, +Z up, in
// the island model's tiles.

layout(location = 0) out vec2 outCorner;
// x = how much of what is behind it the particle hides where it is
// thickest, y = what it is, zw = for the sheet, where the point is on it in
// tiles: across, and down from the lip.
layout(location = 1) out vec4 outShape;
// What the air between the particle and the camera does to its light
// (BackgroundIslandAir.glsl), worked out once for the particle.
layout(location = 2) out vec4 outAir;

#include "SceneFrame.glsl"
#include "SkyCloudLayer.glsl"
#include "BackgroundIslandMist.glsl"
#include "BackgroundIslandDraw.glsl"
#include "BackgroundIslandAir.glsl"
#include "BackgroundIslandWaterfall.glsl"

const vec2 corners[6] = vec2[6](
    vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0),
    vec2(-1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, 1.0));

// How far out from where the pond's water ends the fall begins, and how
// fast the body of it goes on moving out.
const float lipReach = 0.03;
const float bodyOutward = 0.16;

// Four numbers in [0, 1) that are a particle's own on its own island.
vec4 particleRandom(float particle, float seed)
{
    vec4 p = fract((particle + 1.0) * vec4(0.1031, 0.1030, 0.0973, 0.1099) +
        seed * vec4(7.31, 3.17, 5.71, 9.13));
    p += dot(p, p.wzxy + 33.33);
    return fract((p.xxyz + p.yzzw) * p.zywx);
}

void main()
{
    int particle = gl_VertexIndex / 6;
    vec2 corner = corners[gl_VertexIndex % 6];
    float seed = pc.part.x;
    float fall = max(pc.part.y, 0.1);
    float width = pc.part.z;
    // The fall's space is the island's turned and moved: its scale is the
    // island's.
    float scale = length(pc.worldFromModel[2].xyz);
    vec3 camera = frame.cameraPositionAndNearPlane.xyz;
    float time = pc.air.x;
    float duration = backgroundIslandWaterfallSeconds(fall);

    if (particle == 0) {
        // The sheet: one band from the lip to where the last of the water
        // is mist, lying flat to the wall it falls past and widening on the
        // way down. Its water is drawn running through it by the fragment
        // shader; it does not move itself. It begins a little above where
        // the pond's water ends, so that the two overlap.
        float way = corner.y * -0.5 + 0.5;
        vec3 local = vec3(lipReach + bodyOutward * duration * way,
            corner.x * width * 0.5 * mix(1.0, 1.5, way), 0.06 - fall * way);
        outCorner = vec2(corner.x, way * 2.0 - 1.0);
        outShape = vec4(0.70 * pc.sunRadiance.w, backgroundIslandWaterfallSheet,
            local.y, fall * way);
        outAir = backgroundIslandAir(camera,
            (pc.worldFromModel * vec4(lipReach, 0.0, -0.4 * fall, 1.0)).xyz);
        gl_Position = pc.clipFromWorld * (pc.worldFromModel * vec4(local, 1.0));
        return;
    }

    vec4 random = particleRandom(float(particle), seed);
    vec4 more = particleRandom(float(particle) + 0.5, seed + 0.371);
    float kind;
    // Where its middle is in the fall's space, which way it travels there,
    // half its width and half its length in tiles, and how much it hides.
    vec3 middle;
    vec3 travel;
    vec2 halfSize;
    float opacity;
    if (particle < 1 + backgroundIslandWaterfallStreaks + backgroundIslandWaterfallDrops) {
        // Falling water. Every particle falls the whole way on the same
        // course, at a pace a little its own, and begins again at the lip.
        float age = fract(time * mix(0.86, 1.18, random.x) / duration + random.y);
        float seconds = age * duration;
        float down = backgroundIslandWaterfallStartSpeed * seconds +
            0.5 * backgroundIslandWaterfallGravity * seconds * seconds;
        float speed = backgroundIslandWaterfallStartSpeed +
            backgroundIslandWaterfallGravity * seconds;
        float fallen = down / fall;
        float born = smoothstep(0.0, 0.03, age);
        if (particle < 1 + backgroundIslandWaterfallStreaks) {
            // A streak that slides down over the sheet: a strand of water
            // that lengthens as it gathers speed, widens as the fall breaks
            // up, and thins to nothing over the last of the way.
            kind = backgroundIslandWaterfallStreak;
            float outward = bodyOutward + mix(0.02, 0.10, more.x);
            middle = vec3(lipReach + 0.02 + outward * seconds,
                (random.z - 0.5) * width * 0.9 * mix(1.0, 1.5, fallen), -down);
            travel = vec3(outward, 0.0, -speed);
            halfSize.x = mix(0.045, 0.085, more.y) * (1.0 + 0.6 * fallen);
            halfSize.y = min(halfSize.x + 0.10 * speed, 0.80);
            opacity = mix(0.40, 0.75, more.z) * born * (1.0 - smoothstep(0.60, 1.0, fallen));
        } else {
            // A drop thrown clear of the body, further out and to the sides.
            kind = backgroundIslandWaterfallDrop;
            float outward = mix(0.30, 0.85, more.x);
            middle = vec3(lipReach + 0.04 + outward * seconds,
                (random.z - 0.5) * width * mix(1.1, 2.6, fallen), -down);
            travel = vec3(outward, 0.0, -speed);
            halfSize.x = mix(0.03, 0.055, more.y);
            halfSize.y = halfSize.x + 0.06 * speed;
            opacity = mix(0.45, 0.80, more.z) * smoothstep(0.03, 0.15, fallen) *
                (1.0 - smoothstep(0.72, 1.0, fallen));
        }
    } else {
        // Mist: a soft ball that swells out of the foot of the fall, drifts
        // down and away from the wall, and thins out.
        kind = backgroundIslandWaterfallMist;
        float age = fract(time / mix(2.8, 4.6, random.x) + random.y);
        middle = vec3(0.45 + bodyOutward * duration * 0.7 + (0.2 + 0.9 * more.x) * age,
            (more.y - 0.5) * width * (1.6 + 2.4 * age),
            -fall * (mix(0.62, 0.90, random.z) + 0.16 * age));
        travel = vec3(0.0, 0.0, 1.0);
        halfSize = vec2(mix(0.35, 0.65, more.z) * (0.55 + 1.1 * age));
        opacity = 0.22 * smoothstep(0.0, 0.25, age) * (1.0 - smoothstep(0.45, 1.0, age));
    }

    vec3 centre = (pc.worldFromModel * vec4(middle, 1.0)).xyz;
    vec3 toCamera = normalize(camera - centre);
    vec3 along = normalize(mat3(pc.worldFromModel) * travel);
    vec3 across;
    if (kind == backgroundIslandWaterfallStreak) {
        // A streak lies flat to the wall like the sheet it slides over, so
        // the wall never cuts it.
        across = normalize(pc.worldFromModel[1].xyz);
    } else {
        // A drop is turned to the camera about the way it travels, and a
        // ball of mist has no way it travels: square to the camera.
        across = cross(along, toCamera);
        across = dot(across, across) > 1.0e-6 ? normalize(across) : vec3(1.0, 0.0, 0.0);
        if (kind == backgroundIslandWaterfallMist) {
            along = cross(toCamera, across);
        }
    }
    // A particle narrower than a pixel and a half is drawn that wide and
    // fainter by as much: the same water, without the flicker.
    vec2 picture = vec2(pc.ambientRadiance.w, pc.lightDirection.w);
    if (picture.x > 0.0 && picture.y > 0.0) {
        vec4 here = pc.clipFromWorld * vec4(centre, 1.0);
        vec4 there = pc.clipFromWorld * vec4(centre + across * halfSize.x * scale, 1.0);
        float pixels = length((there.xy / there.w - here.xy / here.w) * picture * 0.5);
        float widen = clamp(0.75 / max(pixels, 1.0e-4), 1.0, 8.0);
        halfSize.x *= widen;
        opacity /= widen;
        if (kind != backgroundIslandWaterfallStreak) {
            // Round ones grow both ways and lose as much again.
            halfSize.y *= widen;
            opacity /= widen;
        }
    }
    vec3 world = centre +
        (across * corner.x * halfSize.x + along * corner.y * halfSize.y) * scale;
    outCorner = corner;
    outShape = vec4(opacity * pc.sunRadiance.w, kind, 0.0, 0.0);
    outAir = backgroundIslandAir(camera, centre);
    gl_Position = pc.clipFromWorld * vec4(world, 1.0);
}
