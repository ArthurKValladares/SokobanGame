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

// Offset square links. Interrupt the rear stroke at each crossing.
float paperSteps(vec2 p, float aa)
{
    const float pitch = 24.0;
    vec2 a = mod(p + 5.0, pitch) - 0.5 * pitch;
    vec2 b = mod(p - 7.0, pitch) - 0.5 * pitch;
    float phase = paperHash(floor((p + 5.0) / pitch));
    float radius = paperSquareRadius(a);
    float outer = paperStroke(radius - 9.4, 0.85, aa);
    float linkRadius = paperSquareRadius(b);
    float link = paperStroke(linkRadius - 6.4, 0.75, aa);
    outer *= 1.0 - link * 0.80 * step(b.x, b.y);
    float tint = (1.0 - smoothstep(8.6, 9.6, radius)) * (0.08 + 0.12 * phase);
    return max(outer * 0.82, link * 0.64) + tint;
}

// A nested diamond with a small tile at each junction.
float paperLozenges(vec2 p, float aa)
{
    vec2 diagonal = vec2(p.x + p.y, p.y - p.x) * 0.70710678;
    const float pitch = 25.0;
    vec2 a = mod(diagonal + vec2(1.5, 12.5), pitch) - 0.5 * pitch;
    vec2 b = mod(a, pitch) - 0.5 * pitch;
    float radius = paperSquareRadius(a);
    float phase = paperHash(floor((diagonal + vec2(1.5, 12.5)) / pitch));
    float outer = paperStroke(radius - 11.6, 0.80, aa);
    float inner = paperStroke(radius - 7.6, 0.65, aa);
    float jointRadius = paperSquareRadius(b);
    outer *= smoothstep(2.8, 4.0, jointRadius);
    float joint = paperStroke(jointRadius - 3.2, 0.70, aa);
    float tint = (1.0 - smoothstep(7.0, 8.0, radius)) * (0.11 + 0.11 * phase);
    return max(max(outer * 0.84, inner * 0.50), joint * 0.74) + tint;
}

// Pixel-space ornament stays the same weight on a tall menu and a wide
// toolbar. All colors here are linear and the paper stock comes from the UI.
vec3 panelPaper(vec2 uv, vec2 extent, float scale, bool diamonds, vec3 paper)
{
    float patternScale = 3.0 * max(scale, 0.1);
    vec2 pixel = uv * extent;
    vec2 p = pixel / patternScale;
    float grain = paperHash(floor(pixel)) - 0.5;
    float aa = 0.52 / patternScale;
    float impression = diamonds ? paperLozenges(p, aa) : paperSteps(p, aa);
    // A little warm discoloration in the stock keeps the repeat quiet under type.
    const float tintStrength = 0.65;
    return paper * (1.0 - tintStrength * impression * vec3(0.054, 0.065, 0.079)) + grain * 0.010;
}

#endif
