#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

layout(set = 1, binding = 0) uniform sampler2D modelTextures[];

layout(location = 0) out vec4 outShadowPosition;
layout(location = 1) out float outFaceCoordU;
layout(location = 2) out float outFaceCoordV;
layout(location = 3) out vec3 outNormal;
layout(location = 6) out vec3 outWorldPosition;
layout(location = 7) flat out uint outDrawInstance;
// Where the point rests on the undisturbed cell, which every pattern and
// every distance to an edge is measured from.
layout(location = 12) out vec3 outRestPosition;

#include "DrawInstance.glsl"
#include "SceneFrame.glsl"

#define draw drawInstances.instances[gl_InstanceIndex]

#include "GroundBody.glsl"

// The grid is about 21 texels of the height map to a step.
const float HEIGHT_LOD = 3.6;

GroundBody body;
float heightHandle;

float fall(float distance_)
{
    return pow(clamp(1.0 - distance_ / BODY_FALLOFF, 0.0, 1.0), 1.6);
}

float lip(float distance_)
{
    float near = clamp(1.0 - distance_ / BODY_LIP_RADIUS, 0.0, 1.0);
    return near * near;
}

// How far behind the cell's face the surface stands at a point of its
// outline. `hanging` is how far down a ragged underside the point is.
float insetAt(vec2 xy, float z, float hanging)
{
    float below = body.top - z;
    // The lip and the top meet in this row, so both read just under it.
    float sampleZ = body.capped ? min(z, body.top - 0.02) : z;
    float inset = (1.0 - bodyHeightSample(heightHandle, bodyRockUv(xy, sampleZ), HEIGHT_LOD).r) *
        GROUND_BODY_INSET;
    if (body.capped && hanging <= 0.0) {
        if (body.cliff) {
            // Keep the lip's taper but meet the exact height sample on
            // the layer below. A constant inset exposes its painted top.
            inset += 0.085 * clamp(1.0 - below, 0.0, 1.0);
        } else {
            inset *= mix(1.0, 0.65, 1.0 - smoothstep(0.0, 0.22, below));
        }
        // The paint lies on the rock with some thickness, turf the most.
        float thickness = body.set == 4 ? 0.085 : 0.022;
        float hang = bodyPaintHang(body, heightHandle, xy, below, HEIGHT_LOD);
        inset = mix(inset, max(inset - thickness, 0.004), bodyPaintCoverage(below, hang, 0.03));
    }
    return min(inset + (body.abutted ? 0.0 : hanging * hanging * 0.11), 0.27) * bodyFreedom(body, xy);
}

void main()
{
    outDrawInstance = uint(gl_InstanceIndex);
    body = groundBodyOf(draw.passData[3], vec2(draw.materialOptions.x, draw.textureOptions.w));
    heightHandle = body.heightHandle;

    // groundBodyGridIndices addresses the corners, including both edges.
    const int stride = GROUND_BODY_GRID + 1;
    vec2 grid = vec2(gl_VertexIndex % stride, gl_VertexIndex / stride) / float(GROUND_BODY_GRID);

    vec2 low = body.cell;
    vec2 high = body.cell + 1.0;
    vec3 rest;
    float hanging = 0.0;
    if (body.face == 0) {
        rest = vec3(low + grid, body.top);
    } else {
        vec2 xy = body.face == 1 ? vec2(low.x + grid.x, low.y)
            : body.face == 2     ? vec2(high.x, low.y + grid.x)
            : body.face == 3     ? vec2(low.x + grid.x, high.y)
                                 : vec2(low.x, low.y + grid.x);
        float z = body.top - 1.0 + grid.y;
        if (body.fringe) {
            // Behind a lower block the rock goes straight down, or the gap
            // between the two would show the sky under the board.
            hanging = 1.0 - grid.y;
            float ragged = bodyHeightSample(heightHandle,
                vec2((xy.x + xy.y) * 0.25, 0.71), HEIGHT_LOD - 1.0).g;
            z = body.top - 1.0 - hanging *
                (body.abutted ? GROUND_BODY_FRINGE
                              : mix(0.10, GROUND_BODY_FRINGE, smoothstep(0.22, 0.86, ragged)));
        }
        rest = vec3(xy, z);
    }

    // The outline's lines, x at the cell's west and east and y at its north
    // and south, each pull the surface near them. A line belongs to this cell
    // where that side is open. Where it is not, the same line may still carry
    // a neighbour's wall that starts at the cell's corner, and its first
    // point has to be met here.
    vec2 shift = vec2(0.0);
    vec4 away = vec4(rest.y - low.y, high.x - rest.x, high.y - rest.y, rest.x - low.x);
    float n = bodySolid(body, BODY_N), e = bodySolid(body, BODY_E);
    float s = bodySolid(body, BODY_S), w = bodySolid(body, BODY_W);
    float nw = bodySolid(body, BODY_NW), ne = bodySolid(body, BODY_NE);
    float se = bodySolid(body, BODY_SE), sw = bodySolid(body, BODY_SW);
    // A corner term has a falloff on both axes. With BODY_FALLOFF < 0.5
    // only the nearest corner can contribute. Of its three neighbours,
    // exactly two must be solid: one side joins this cell and the other
    // side differs from the diagonal. Only then sample the height maps.
    float cornerInset = 0.0;
    if (min(away.y, away.w) < BODY_FALLOFF && min(away.x, away.z) < BODY_FALLOFF) {
        bool east = away.y < away.w;
        bool south = away.z < away.x;
        float diagonal = south ? (east ? se : sw) : (east ? ne : nw);
        if ((east ? e : w) + (south ? s : n) + diagonal == 2.0) {
            vec2 corner = vec2(east ? high.x : low.x, south ? high.y : low.y);
            cornerInset = insetAt(corner, rest.z, hanging);
        }
    }
    if (e < 0.5) {
        if (bodyOpen(body, BODY_E) && away.y < BODY_FALLOFF) shift.x -= insetAt(vec2(high.x, rest.y), rest.z, hanging) * fall(away.y);
    } else {
        shift.x += fall(away.y) *
            ((ne - n) * cornerInset * fall(away.x) + (se - s) * cornerInset * fall(away.z));
    }
    if (w < 0.5) {
        if (bodyOpen(body, BODY_W) && away.w < BODY_FALLOFF) shift.x += insetAt(vec2(low.x, rest.y), rest.z, hanging) * fall(away.w);
    } else {
        shift.x += fall(away.w) *
            ((n - nw) * cornerInset * fall(away.x) + (s - sw) * cornerInset * fall(away.z));
    }
    if (n < 0.5) {
        if (bodyOpen(body, BODY_N) && away.x < BODY_FALLOFF) shift.y += insetAt(vec2(rest.x, low.y), rest.z, hanging) * fall(away.x);
    } else {
        shift.y += fall(away.x) *
            ((w - nw) * cornerInset * fall(away.w) + (e - ne) * cornerInset * fall(away.y));
    }
    if (s < 0.5) {
        if (bodyOpen(body, BODY_S) && away.z < BODY_FALLOFF) shift.y -= insetAt(vec2(rest.x, high.y), rest.z, hanging) * fall(away.z);
    } else {
        shift.y += fall(away.z) *
            ((sw - w) * cornerInset * fall(away.w) + (se - e) * cornerInset * fall(away.y));
    }

    // The lip rolls over instead of ending in a knife edge.
    vec3 normal = bodyFaceNormal(body.face);
    float drop = 0.0;
    if (body.capped) {
        vec4 open = vec4(bodyOpen(body, BODY_N), bodyOpen(body, BODY_E),
            bodyOpen(body, BODY_S), bodyOpen(body, BODY_W)) * bodyFreedom(body, rest.xy);
        vec4 near = open * vec4(lip(away.x), lip(away.y), lip(away.z), lip(away.w));
        drop = max(max(near.x, near.y), max(near.z, near.w));
        if (n * w > 0.5 && bodyOpen(body, BODY_NW)) drop = max(drop, lip(length(away.xw)));
        if (n * e > 0.5 && bodyOpen(body, BODY_NE)) drop = max(drop, lip(length(away.xy)));
        if (s * e > 0.5 && bodyOpen(body, BODY_SE)) drop = max(drop, lip(length(away.zy)));
        if (s * w > 0.5 && bodyOpen(body, BODY_SW)) drop = max(drop, lip(length(away.zw)));
        if (body.face == 0) {
            normal = normalize(vec3((near.y - near.w) * 0.55, (near.z - near.x) * 0.55, 1.0));
        } else {
            drop *= clamp(1.0 - (body.top - rest.z) / BODY_LIP_RADIUS, 0.0, 1.0);
        }
    }

    vec3 worldPosition = vec3(rest.xy + shift, rest.z - drop * BODY_LIP_DROP);
    gl_Position = frame.clipFromWorld * vec4(worldPosition, 1.0);
    outShadowPosition = frame.shadowFromWorld * vec4(worldPosition, 1.0);
    outShadowPosition.z = clamp(outShadowPosition.z, 0.0, 1.0);
    outWorldPosition = worldPosition;
    outRestPosition = rest;
    outNormal = normal;
    outFaceCoordU = grid.x;
    outFaceCoordV = grid.y;
}
