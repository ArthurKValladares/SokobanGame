#version 460
#extension GL_GOOGLE_include_directive : require

// Where a bard's song reaches: a rounded carpet of moving light on the ground,
// and round it a sheet of music that stands on its border.

layout(location = 1) in float inFaceCoordU;
layout(location = 2) in float inFaceCoordV;
layout(location = 7) flat in uint inDrawInstance;
layout(location = 0) out vec4 outColor;

#include "SceneFrame.glsl"
#include "DrawInstance.glsl"
#include "EnergyNoise.glsl"

#define draw drawInstances.instances[inDrawInstance]

// passData[0]: what this is (0 the carpet, 1 the sheet, 2 the light that hangs
// from the border where the ground drops), the radius of the corners, and where
// the piece starts and ends along the border. passData[1]: the size of the
// carpet, or the height of the piece and the length of the whole border.
const float tau = 6.28318531;
// config::songBeatsPerSecond, the tempo of the music.
const float beatsPerSecond = 130.0 / 60.0;

// ---------------------------------------------------------------- The carpet

float roundedSquare(vec2 p, vec2 halfSize, float radius)
{
    vec2 q = abs(p) - halfSize + radius;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
}

vec4 carpet(vec3 tint, float time)
{
    vec2 size = draw.passData[1].xy;
    vec2 p = (vec2(inFaceCoordU, inFaceCoordV) - 0.5) * size;
    float edge = roundedSquare(p, size * 0.5, draw.passData[0].y);
    float pixel = max(fwidth(edge), 0.0005);
    float inside = 1.0 - smoothstep(-pixel, pixel, edge);

    // Slow silk, bent by itself so that it never looks like a sliding picture.
    vec2 bend = vec2(
        energyNoise(vec3(p * 0.9, time * 0.23)),
        energyNoise(vec3(p * 0.9 + 17.0, time * 0.19))) - 0.5;
    float silk = energyCloud(vec3(p * 0.85 + bend * 2.2, time * 0.16));
    float folds = 0.5 + 0.5 * sin(
        (p.x + p.y) * 1.5 + bend.x * 7.0 + silk * 5.0 - time * 1.1);

    // Sound leaves the bard on each beat. It starts round and has the shape of
    // the border when it gets there.
    float reach = size.x * 0.5;
    float border = clamp(1.0 + edge / reach, 0.0, 1.0);
    float away = mix(length(p) / reach, border, smoothstep(0.15, 0.95, border));
    float wave = fract(away * 2.0 - time * beatsPerSecond * 0.5 + bend.y * 0.10);
    float ring = smoothstep(0.55, 0.93, wave) * (1.0 - smoothstep(0.93, 1.0, wave));
    ring *= smoothstep(0.10, 0.35, away) * (1.0 - 0.45 * away);

    float glow = exp(edge * 5.5);
    float line = 1.0 - smoothstep(0.022, 0.022 + pixel * 1.5, abs(edge + 0.045));
    float beat = pow(0.5 + 0.5 * cos(time * beatsPerSecond * tau), 3.0);

    // Bright threads where the folds turn over.
    float thread = pow(1.0 - abs(2.0 * folds - 1.0), 5.0) * smoothstep(0.35, 0.65, silk);

    float alpha = 0.17 + 0.17 * silk * folds + 0.13 * thread + 0.17 * ring +
        glow * (0.20 + 0.07 * beat);
    vec3 color = mix(tint * vec3(0.66, 0.45, 1.10), tint * 1.15, folds * 0.6 + silk * 0.4);
    color = mix(color, tint * 1.2 + 0.10, thread * 0.6);
    color = mix(color, tint * 1.2 + 0.16, ring * 0.7);
    // A deeper lip on both sides of the line, or it is lost on pale ground.
    float lip = 1.0 - smoothstep(0.035, 0.085, abs(edge + 0.045));
    color = mix(color, tint * vec3(0.62, 0.30, 0.72), lip * 0.8);
    alpha = max(alpha, lip * 0.62);
    color = mix(color, tint * 1.15 + vec3(0.30, 0.24, 0.28), line);
    return vec4(color, inside * max(alpha, line * 0.95) * draw.color.a);
}

// ----------------------------------------------------------------- The notes

// Engraved shapes, in staff spaces from the middle of the (first) note head,
// with the proportions of printed music: an oval head a space high that leans
// up to the right, a stem of three and a half spaces on its right side, a flag
// that curls back down, and beams half a space thick.

float stroke(vec2 p, vec3 from, vec3 to)
{
    vec2 along = to.xy - from.xy;
    float t = clamp(dot(p - from.xy, along) / dot(along, along), 0.0, 1.0);
    return length(p - from.xy - along * t) - mix(from.z, to.z, t);
}

float noteHead(vec2 p, bool hollow)
{
    const vec2 lean = vec2(0.927, 0.375);
    vec2 q = vec2(dot(p, lean), dot(p, vec2(-lean.y, lean.x)));
    float oval = (length(q / vec2(0.72, 0.50)) - 1.0) * 0.55;
    if (!hollow) return oval;
    float hole = (length(q / vec2(0.56, 0.22)) - 1.0) * 0.30;
    return max(oval, -hole);
}

const float stemSide = 0.60;
const float stemTop = 3.5;
const float stemHalfWidth = 0.085;

float noteStem(vec2 p, float top)
{
    vec2 q = abs(p - vec2(stemSide, (top + 0.15) * 0.5)) -
        vec2(stemHalfWidth, (top - 0.15) * 0.5);
    return max(q.x, q.y);
}

float noteFlag(vec2 p)
{
    const vec3 curl[6] = vec3[6](
        vec3(0.66, 3.22, 0.20), vec3(0.92, 2.72, 0.20), vec3(1.30, 2.28, 0.18),
        vec3(1.52, 1.80, 0.14), vec3(1.50, 1.32, 0.09), vec3(1.34, 0.94, 0.03));
    float d = 1e3;
    for (int i = 0; i < 5; ++i) d = min(d, stroke(p, curl[i], curl[i + 1]));
    // Flat against the stem.
    return max(d, stemSide - p.x);
}

// Two notes under one beam, or under two for sixteenths.
float beamedNotes(vec2 p, bool sixteenths)
{
    const float apart = 2.3;
    const float rise = 0.5;
    vec2 second = p - vec2(apart, rise);
    float d = min(noteHead(p, false), noteHead(second, false));
    d = min(d, min(noteStem(p, stemTop), noteStem(second, stemTop)));
    float x = p.x - stemSide;
    float across = abs(x - apart * 0.5) - apart * 0.5 - stemHalfWidth;
    float below = stemTop + x * rise / apart - p.y;
    d = min(d, max(across, abs(below - 0.25) - 0.25));
    if (sixteenths) d = min(d, max(across, abs(below - 1.0) - 0.25));
    return d;
}

// The G clef. Its curl goes round the second line of the staff, which is the
// origin here, and one stroke draws it from there to the ball at its foot.
float trebleClef(vec2 p)
{
    const int points = 27;
    const vec3 pen[points] = vec3[points](
        vec3(-0.72, 0.02, 0.05), vec3(-0.88, 0.42, 0.14), vec3(-0.62, 0.92, 0.22),
        vec3(-0.06, 1.14, 0.26), vec3(0.58, 0.94, 0.24), vec3(0.98, 0.42, 0.20),
        vec3(1.00, -0.20, 0.15), vec3(0.62, -0.74, 0.11), vec3(0.00, -0.98, 0.10),
        vec3(-0.74, -0.88, 0.11), vec3(-1.42, -0.42, 0.13), vec3(-1.76, 0.36, 0.16),
        vec3(-1.62, 1.22, 0.20), vec3(-1.12, 1.98, 0.23), vec3(-0.42, 2.66, 0.22),
        vec3(0.12, 3.36, 0.17), vec3(0.30, 4.06, 0.14), vec3(0.06, 4.58, 0.16),
        vec3(-0.34, 4.42, 0.15), vec3(-0.52, 3.82, 0.12), vec3(-0.40, 2.90, 0.10),
        vec3(-0.04, 0.96, 0.10), vec3(0.30, -0.90, 0.10), vec3(0.42, -1.72, 0.11),
        vec3(0.16, -2.36, 0.11), vec3(-0.34, -2.46, 0.13), vec3(-0.66, -2.08, 0.34));
    float d = 1e3;
    for (int i = 0; i < points - 1; ++i) d = min(d, stroke(p, pen[i], pen[i + 1]));
    return d;
}

float anyNote(vec2 p, float pick)
{
    if (pick < 0.30) return min(min(noteHead(p, false), noteStem(p, stemTop)), noteFlag(p));
    if (pick < 0.58) return beamedNotes(p + vec2(1.15, 0.0), false);
    if (pick < 0.74) return min(noteHead(p, false), noteStem(p, stemTop));
    if (pick < 0.90) return beamedNotes(p + vec2(1.15, 0.0), true);
    return min(noteHead(p, true), noteStem(p, stemTop));
}

vec2 turned(vec2 p, float angle)
{
    float c = cos(angle);
    float s = sin(angle);
    return vec2(c * p.x + s * p.y, c * p.y - s * p.x);
}

// ----------------------------------------------------------------- The sheet

const float staffSpace = 0.185;
const float staffBottom = 0.28;
const float noteSpacing = 1.02;
const float noteSpeed = 0.34;

vec4 sheet(vec3 tint, float time)
{
    float start = draw.passData[0].z;
    float span = draw.passData[0].w - start;
    float along = inFaceCoordU * span;
    float high = draw.passData[1].x;
    float height = inFaceCoordV * high;

    // The same wave all the way round, so it has to close on itself.
    float turn = (start + along) / draw.passData[1].y * tau;
    float sway = 0.030 * sin(turn * 6.0 - time * 1.9) + 0.016 * sin(turn * 11.0 + time * 1.3);
    float staff = (height - staffBottom - sway) / staffSpace;
    float pixel = max(max(fwidth(along), fwidth(height)) / staffSpace, 0.001);

    // Light that stands on the border and thins out upwards.
    float shimmer = energyCloud(vec3(turn * 7.0, height * 2.2 - time * 0.7, time * 0.25));
    float veil = exp(-height * 3.2) * 0.34 +
        0.07 * (1.0 - smoothstep(high * 0.55, high, height));
    veil *= 0.65 + 0.7 * shimmer;
    vec3 color = tint * (0.85 + 0.4 * shimmer);
    float alpha = veil;

    float nearest = clamp(floor(staff + 0.5), 0.0, 4.0);
    float lineWidth = 0.075;
    float line = (1.0 - smoothstep(lineWidth, lineWidth + pixel, abs(staff - nearest))) *
        min(1.0, lineWidth * 3.0 / pixel);
    alpha = mix(alpha, 0.60, line);
    color = mix(color, tint * 1.1 + 0.10, line);

    // Only the straight sides carry notes. They read the right way round,
    // whichever face of the sheet is seen.
    if (span > 1.5) {
        vec4 first = frame.clipFromWorld * vec4(draw.vertices[0].xyz, 1.0);
        vec4 last = frame.clipFromWorld * vec4(draw.vertices[1].xyz, 1.0);
        vec4 top = frame.clipFromWorld * vec4(draw.vertices[3].xyz, 1.0);
        vec2 onward = last.xy / last.w - first.xy / first.w;
        vec2 upward = top.xy / top.w - first.xy / first.w;
        // Clip space has y pointing down.
        bool seenInFront = onward.x * upward.y - onward.y * upward.x > 0.0;
        float x = seenInFront ? along : span - along;

        const float clefAt = 0.30;
        float beat = time * beatsPerSecond;
        vec2 p = vec2((x - clefAt) / staffSpace, staff - 1.0);
        float d = 1e3;
        float shown = 1.0;
        if (abs(p.x) < 1.35) {
            // A little smaller than engraved, to keep its foot off the ground.
            const float size = 0.86;
            d = trebleClef(turned(p / size, 0.05 * sin(time * 1.9))) * size - 0.03;
        } else {
            float lane = x - time * noteSpeed;
            float slot = floor(lane / noteSpacing);
            // Which note this is, the same one all the way along the side.
            float key = mod(slot, 4096.0) + 1.0 + floor(start * 3.0) * 37.0;
            float pick = energyHash(vec3(key, 3.7, 9.1));
            float pitch = floor(energyHash(vec3(key, 8.3, 2.9)) * 4.0) * 0.5;
            float middle = (slot + 0.5) * noteSpacing + time * noteSpeed;
            // A hop on every other beat, one note after the other.
            float hop = abs(sin((beat * 0.5 + key * 0.5) * tau * 0.5));
            float tilt = 0.13 * sin(beat * tau * 0.25 + key * 1.7);
            vec2 q = vec2((x - middle) / staffSpace + 0.25, staff - pitch - 0.55 * hop);
            d = anyNote(turned(q, tilt), pick);
            shown = smoothstep(0.94, 1.25, middle) *
                (1.0 - smoothstep(span - 0.62, span - 0.36, middle));
        }
        float ink = (1.0 - smoothstep(-pixel * 0.6, pixel * 0.6, d)) * shown;
        float halo = exp(-max(d, 0.0) * 2.6) * shown;
        // Deeper than the note, so that it also stands out on pale ground.
        alpha = max(alpha, halo * 0.55);
        color = mix(color, tint * vec3(0.72, 0.42, 0.80), halo * 0.75);
        alpha = mix(alpha, 0.97, ink);
        color = mix(color, tint * 0.55 + vec3(0.78, 0.68, 0.76), ink);
    }
    return vec4(color, alpha * draw.color.a);
}

vec4 hangingLight(vec3 tint, float time)
{
    float along = mix(draw.passData[0].z, draw.passData[0].w, inFaceCoordU);
    float turn = along / draw.passData[1].y * tau;
    float shimmer = energyCloud(vec3(turn * 7.0, inFaceCoordV * 2.0 + time * 0.5, time * 0.25));
    return vec4(tint, 0.34 * inFaceCoordV * inFaceCoordV * (0.4 + shimmer) * draw.color.a);
}

void main()
{
    float time = draw.materialOptions.w;
    vec3 tint = draw.color.rgb;
    float part = draw.passData[0].x;
    outColor = part < 0.5 ? carpet(tint, time) : part < 1.5 ? sheet(tint, time) : hangingLight(tint, time);
    if (outColor.a < 0.0015) discard;
}
