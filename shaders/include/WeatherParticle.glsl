#ifndef SOKOBAN_WEATHER_PARTICLE_GLSL
#define SOKOBAN_WEATHER_PARTICLE_GLSL

// One kind of particle; WeatherParticle in WeatherLook.hpp.
const int raindrop = 0;
const int flake = 1;
const int leaf = 2;
const int petal = 3;
const int grain = 4;
const int ember = 5;
const int splash = 7;
const int dandelionSeed = 8;
const int dustDevil = 10;
const int ashFlake = 11;
const int glint = 12;
const int firefly = 13;
const int debris = 14;
const int dust = 15;

layout(push_constant) uniform PushConstants
{
    // x = the kind, y = whether this draws its shadows, z = the seed,
    // w = how dark a shadow is.
    vec4 kindAndShadow;
    // x = size, y = length, z = opacity, w = how much is its own light.
    vec4 shape;
    // x = fall, y = drift, z = sway, w = rest.
    vec4 motion;
    // x = the highest and y = the lowest it is found, from the ground.
    vec4 range;
    vec4 colorA;
    vec4 colorB;
} pc;

#endif
