#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

layout(location = 12) in vec3 inRestPosition;
#define GROUND_BODY 1
// A body has no rim patches; its lanes carry the rock instead.
#define GROUND_RIM_WALL_WEIGHTS vec4(0.0)
#include "GroundSplatFragment.glsl"
