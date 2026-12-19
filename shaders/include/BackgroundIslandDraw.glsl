#ifndef SOKOBAN_BACKGROUND_ISLAND_DRAW_GLSL
#define SOKOBAN_BACKGROUND_ISLAND_DRAW_GLSL

// The push constants of a background island draw, in GpuDrawInstance's 256
// bytes. The first 96 change with every draw; the rest are pushed once for
// the pass. BackgroundIslandPush in VulkanSceneRecorder.cpp is the CPU twin.
// An island's waterfall is drawn with the same block: for it worldFromModel
// places the fall's own space, and part is x = the island's seed, y = how
// far the water falls, z = how wide it is at the lip, w = how far back its
// spring reaches, all in the model's tiles
// (background_island_waterfall.vert.glsl).
layout(push_constant) uniform PushConstants
{
    mat4 worldFromModel;
    // x = the island's seed, y = how far a loose rock drifts, in the model's
    // own units, z = the model's scale.
    layout(offset = 64) vec4 part;
    // The island's centre and radius, for the mist that gathers round it.
    layout(offset = 80) vec4 island;
    // The view, with a depth range that reaches the islands.
    layout(offset = 96) mat4 clipFromWorld;
    // x = the effect clock, y = haze per tile below the board, z = how far
    // the haze follows the sky, w = the mist's opacity.
    layout(offset = 160) vec4 air;
    // xyz = toward the sun, w = how strongly mist gathers round an island.
    layout(offset = 176) vec4 sunDirection;
    // rgb = the sky's tint, w = how strongly each material's grain is drawn.
    layout(offset = 192) vec4 skyTint;
    // Linear light: the sun's and the ambient fill's. sunRadiance.w = how
    // much a waterfall's water hides; ambientRadiance.w = how many pixels
    // wide the picture is.
    layout(offset = 208) vec4 sunRadiance;
    layout(offset = 224) vec4 ambientRadiance;
    // xyz = toward the light the board is lit by. The sky's own sun, above,
    // colours the clouds and need not be the same. w = how many pixels tall
    // the picture is.
    layout(offset = 240) vec4 lightDirection;
} pc;

#endif
