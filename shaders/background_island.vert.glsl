#version 460
#extension GL_GOOGLE_include_directive : require

// An island that floats far below the board as scenery, or one of its trees
// or its loose rocks (BackgroundIslands.hpp). Drawn straight after the sky
// and before anything on the board, through a projection whose depth range
// reaches the islands; the depth they write is cleared before the board.

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
// The models are painted, not textured, and the mesh loader has no vertex
// colours: tools/make_background_islands.py writes the paint into the two
// texture charts instead. uv = (red, green), uv1 = (blue, surface), linear,
// where surface is what the face is made of: its kind over eight
// (BackgroundIslandSurface.glsl), the same at every corner of a face.
layout(location = 2) in vec2 inUv;
layout(location = 9) in vec2 inUv1;
// One seed per loose rock, as on the ground tiles' floating debris.
layout(location = 11) in float inGroundDebris;

layout(location = 0) out vec3 outWorldPosition;
layout(location = 1) out vec3 outNormal;
layout(location = 2) out vec3 outPaint;
layout(location = 3) out float outSurface;
// Where the point is on its model and which way its face looks there, for
// the grain of the material: it stays with the model as the island turns,
// rises and falls, and with a rock as it drifts.
layout(location = 4) out vec3 outModelPosition;
layout(location = 5) out vec3 outModelNormal;

#include "BackgroundIslandDraw.glsl"

void main()
{
    vec3 position = inPosition;
    if (inGroundDebris > 0.0) {
        // A rock drifts as one piece, on its own slow beat: the ground
        // debris' motion (GroundDebris.glsl) at a size that shows from far.
        vec3 random = fract(vec3(inGroundDebris * 17.137, inGroundDebris * 43.719,
            inGroundDebris * 91.331) + pc.part.x * vec3(11.731, 29.173, 53.117));
        vec3 phase = random * 6.28318530718;
        vec3 rate = mix(vec3(0.22, 0.19, 0.31), vec3(0.41, 0.37, 0.55),
            fract(random.yzx * 7.173));
        vec3 wave = sin(pc.air.x * rate + phase) * 0.78
            + sin(pc.air.x * rate.zxy * 0.613 + phase.yzx * 1.731) * 0.22;
        position += vec3(0.35, 0.35, 1.0) * pc.part.y *
            mix(vec3(0.6), vec3(1.0), random.zxy) * wave;
    }
    vec4 world = pc.worldFromModel * vec4(position, 1.0);
    outWorldPosition = world.xyz;
    // Islands and trees are turned and scaled evenly, never sheared.
    outNormal = mat3(pc.worldFromModel) * inNormal;
    outPaint = vec3(inUv, inUv1.x);
    outSurface = inUv1.y;
    outModelPosition = inPosition;
    outModelNormal = inNormal;
    gl_Position = pc.clipFromWorld * world;
}
