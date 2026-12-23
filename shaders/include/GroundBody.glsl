#ifndef SOKOBAN_GROUND_BODY_GLSL
#define SOKOBAN_GROUND_BODY_GLSL

// The baked rock bodies of ground and cliff cells. A face is a grid with no
// vertex buffer; the vertex stage moves it by the set's height map and the
// fragment stage shades rock and paint over it. Everything here is a function
// of where a point rests on the board and of its cell's neighbours, so two
// faces that share an edge agree on it without knowing of each other.
//
// Needs `modelTextures`, and `draw` defined. Lanes, written by
// drawGroundBodyFace in VulkanSceneRecorder.cpp:
//   passData[2].xyz   rock albedo, normal and ORM handles
//   passData[3]       flags, rock colour, height handle (its low 16 bits) and
//                     the neighbours of another rock, base elevation
//   materialOptions.x, textureOptions.w   the cell

// Mirror engine/GroundBody.hpp and tools/make_ground_bodies.py.
const int GROUND_BODY_GRID = 24;
const float GROUND_BODY_INSET = 0.16;
const float GROUND_BODY_FRINGE = 0.62;
const float GROUND_BODY_MEAN = 0.60;

const uint BODY_N = 1u, BODY_E = 2u, BODY_S = 4u, BODY_W = 8u;
const uint BODY_NW = 16u, BODY_NE = 32u, BODY_SE = 64u, BODY_SW = 128u;

// How far a face's edge pulls the surface next to it along.
const float BODY_FALLOFF = 0.28;
const float BODY_LIP_RADIUS = 0.10;
const float BODY_LIP_DROP = 0.045;

struct GroundBody
{
    uint neighbors;
    // Neighbours of another rock, in the same bits.
    uint met;
    // 0 the top, then N, E, S, W.
    int face;
    bool capped;
    bool cliff;
    bool fringe;
    int set;
    // A block a layer lower stands right in front of the underside.
    bool abutted;
    bool blendBelow;
    vec2 cell;
    float top;
    float heightHandle;
};

GroundBody groundBodyOf(vec4 lane, vec2 cell)
{
    uint flags = uint(lane.x + 0.5);
    uint heightAndMet = uint(lane.z); // exact: half more would round above 2^23
    return GroundBody(flags & 255u, heightAndMet >> 16u, int((flags >> 8u) & 7u),
        (flags & 2048u) != 0u, (flags & 4096u) != 0u, (flags & 8192u) != 0u,
        int((flags >> 14u) & 7u), (flags & 131072u) != 0u, (flags & 262144u) != 0u,
        cell, lane.w + 1.0,
        float(heightAndMet & 65535u));
}

// How freely the outline moves at a point: nothing at a corner where two
// rocks meet, so that both stand flush there, and fully a little way off. It
// depends on the place alone, so every cell around the corner agrees.
float bodyFreedom(GroundBody body, vec2 xy)
{
    if (body.met == 0u) return 1.0;
    vec2 low = xy - body.cell;
    vec2 high = 1.0 - low;
    float freedom = 1.0;
    if ((body.met & (BODY_N | BODY_W | BODY_NW)) != 0u) freedom *= smoothstep(0.0, BODY_FALLOFF, length(low));
    if ((body.met & (BODY_N | BODY_E | BODY_NE)) != 0u) freedom *= smoothstep(0.0, BODY_FALLOFF, length(vec2(high.x, low.y)));
    if ((body.met & (BODY_S | BODY_E | BODY_SE)) != 0u) freedom *= smoothstep(0.0, BODY_FALLOFF, length(high));
    if ((body.met & (BODY_S | BODY_W | BODY_SW)) != 0u) freedom *= smoothstep(0.0, BODY_FALLOFF, length(vec2(low.x, high.y)));
    return freedom;
}

// Whether the cell has an edge of its own on this side: neither joined to
// its like nor up against another rock.
bool bodyOpen(GroundBody body, uint bit)
{
    return ((body.neighbors | body.met) & bit) == 0u;
}

float bodySolid(GroundBody body, uint bit)
{
    return (body.neighbors & bit) != 0u ? 1.0 : 0.0;
}

vec3 bodyFaceNormal(int face)
{
    return face == 1 ? vec3(0.0, -1.0, 0.0)
        : face == 2  ? vec3(1.0, 0.0, 0.0)
        : face == 3  ? vec3(0.0, 1.0, 0.0)
        : face == 4  ? vec3(-1.0, 0.0, 0.0)
                     : vec3(0.0, 0.0, 1.0);
}

// Along a wall the map runs with x + y. Both faces of a corner read the same
// place there, so a bed or a stone goes round it unbroken.
vec2 bodyRockUv(vec2 xy, float z)
{
    return vec2((xy.x + xy.y) * 0.25, -z * 0.5);
}

vec3 unpackGroundRockColor(float packed)
{
    // packGroundRockColor already supplies an exact 24-bit integer.
    // Adding half here can round 0xffffff up to 0x1000000 (black).
    uint value = uint(packed);
    vec3 color = vec3(value & 255u, (value >> 8u) & 255u, (value >> 16u) & 255u) / 255.0;
    return pow(color, vec3(2.2));
}

vec4 bodyHeightSample(float handle, vec2 uv, float lod)
{
    return handle < 0.5 ? vec4(1.0, 0.5, 0.0, 0.0)
        : textureLod(modelTextures[nonuniformEXT(max(int(handle - 0.5), 0))], uv, lod);
}

// How far below the lip the paint hangs here; below zero the rock comes up
// onto the top instead. `below` is the distance past the lip, negative on
// the top.
float bodyPaintHang(GroundBody body, float heightHandle, vec2 xy, float below, float lod)
{
    vec2 range = body.set == 4 ? vec2(0.07, 0.42)
        : body.set == 3        ? vec2(-0.03, 0.36)
        : body.set == 2        ? vec2(-0.05, 0.38)
                               : vec2(-0.04, 0.36);
    if (body.cliff) range = body.set == 4 ? vec2(0.02, 0.17) : vec2(-0.08, 0.10);
    float ragged = bodyHeightSample(heightHandle,
        vec2((xy.x + xy.y) * 0.25, 0.13 + below * 0.22), lod).g;
    return mix(range.x, range.y, smoothstep(0.24, 0.80, ragged));
}

float bodyPaintCoverage(float below, float hang, float softness)
{
    return 1.0 - smoothstep(-softness, softness, below - hang);
}

#endif
