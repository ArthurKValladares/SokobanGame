#ifndef SOKOBAN_PANEL_PAPER_GLSL
#define SOKOBAN_PANEL_PAPER_GLSL

float paperHash(vec2 cell)
{
    vec3 h = fract(cell.xyx * vec3(0.1031, 0.1030, 0.0973));
    h += dot(h, h.yzx + 33.33);
    return fract((h.x + h.y) * h.z);
}

float paperStroke(float distanceToLine, float halfWidth, float aa)
{
    return 1.0 - smoothstep(max(0.0, halfWidth - aa), halfWidth + aa, abs(distanceToLine));
}

float paperSquareRadius(vec2 p)
{
    return max(abs(p.x), abs(p.y));
}

// An offset chain of two sizes of square, like the steps of a fret.
// The small links drop out before the large tiles open into L-shaped marks.
vec3 paperSteps(vec2 p, float depth, float aa)
{
    const float pitch = 24.0;
    vec2 a = mod(p + 5.0, pitch) - 0.5 * pitch;
    vec2 b = mod(p - 7.0, pitch) - 0.5 * pitch;
    float phase = paperHash(floor((p + 5.0) / pitch));
    float openCorner = smoothstep(0.25, 0.76, depth + 0.18 * phase);
    float sides = mix(1.0, 1.0 - smoothstep(-aa, aa, a.x + a.y), openCorner);
    float outer = paperStroke(paperSquareRadius(a) - 9.4, 0.85, aa) * sides;
    float linkRadius = paperSquareRadius(b);
    float link = paperStroke(linkRadius - 6.4, 0.75, aa) *
                 (1.0 - smoothstep(0.28, 0.67, depth));
    // Knock out the rear stroke beside the crossing so the links interlock.
    outer *= 1.0 - link * 0.80 * step(b.x, b.y);
    float inset = paperStroke(paperSquareRadius(a - vec2(0.7)) - 6.0, 0.55, aa) *
                  (1.0 - smoothstep(0.10, 0.45, depth)) * step(a.x + a.y, 0.0);
    float tint = (1.0 - smoothstep(8.6, 9.6, paperSquareRadius(a))) * (0.4 + 0.6 * phase);
    return vec3(max(outer, link), inset, tint);
}

// Two concentric lozenges with a smaller tile across their meeting points.
// Shallow courses have a complete compass-like center. Further inward the
// fine outlines disappear, leaving facets and occasional dots of brass.
vec3 paperLozenges(vec2 p, float depth, float aa)
{
    vec2 diagonal = vec2(p.x + p.y, p.y - p.x) * 0.70710678;
    const float pitch = 25.0;
    vec2 a = mod(diagonal + vec2(1.5, 12.5), pitch) - 0.5 * pitch;
    vec2 b = mod(a, pitch) - 0.5 * pitch;
    float radius = paperSquareRadius(a);
    float phase = paperHash(floor((diagonal + vec2(1.5, 12.5)) / pitch));
    float outer = paperStroke(radius - 11.6, 0.80, aa);
    float keepFacet = 1.0 - smoothstep(-aa, aa, a.x);
    outer *= mix(1.0, keepFacet, smoothstep(0.26, 0.70, depth + 0.16 * phase));
    float inner = paperStroke(radius - 7.6, 0.65, aa) *
                  (1.0 - smoothstep(0.20, 0.62, depth + 0.12 * phase));
    float jointRadius = paperSquareRadius(b);
    outer *= smoothstep(2.8, 4.0, jointRadius);
    float joint = paperStroke(jointRadius - 3.2, 0.70, aa);
    float dotMark = 1.0 - smoothstep(0.8, 1.7 + aa, radius);
    float tint = (1.0 - smoothstep(7.0, 8.0, radius)) * (0.55 + 0.45 * phase);
    return vec3(max(outer, inner), max(joint, dotMark), tint);
}

// Pixel-space ornament stays the same weight on a tall menu and a wide
// toolbar. All colors here are linear and the paper stock comes from the UI.
vec3 panelPaper(vec2 uv, vec2 extent, float scale, bool diamonds, vec3 paper)
{
    scale = max(scale, 0.1);
    vec2 pixel = uv * extent;
    vec2 p = min(pixel, extent - pixel) / scale;
    float edge = min(p.x, p.y);
    float along = max(p.x, p.y);
    float grain = paperHash(floor(pixel)) - 0.5;
    vec3 sheet = paper + grain * vec3(0.019, 0.018, 0.014);

    // Give opposing corners longer runs. The edge retains a slender course
    // between them, while the ornaments reach several tiles deep at a corner.
    bool longCorner = (uv.x < 0.5) == (uv.y < 0.5);
    float corner = 1.0 - smoothstep(15.0, longCorner ? 160.0 : 98.0, along);
    float depthLimit = min(12.0 + corner * (longCorner ? 57.0 : 39.0),
                           0.22 * min(extent.x, extent.y) / scale);
    float depth = edge / max(depthLimit, 1.0);
    if (depth >= 1.0) return sheet;

    float aa = 0.52 / scale;
    vec3 marks = diamonds ? paperLozenges(p, depth, aa) : paperSteps(p, depth, aa);
    float runout = (1.0 - smoothstep(0.14, 1.0, depth)) * mix(0.68, 1.0, corner);
    vec3 ink = vec3(0.062, 0.185, 0.180);
    vec3 brass = vec3(0.425, 0.252, 0.083);
    sheet = mix(sheet, ink, runout * (0.085 * marks.z + 0.58 * marks.x));
    return mix(sheet, brass, runout * 0.66 * marks.y);
}

#endif
