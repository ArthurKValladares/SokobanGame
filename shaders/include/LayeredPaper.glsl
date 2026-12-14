// UiPaper, UiPanelPattern and UiSurfaceShape in Ui.hpp.
const int PAPER_FLAT = 0;
const int PAPER_SHEET = 1;
const int PAPER_RAISED = 2;
const int PAPER_FOCUSED = 3;
const int PAPER_HOVERED = 4;
const int PAPER_PRESSED = 5;
const int PAPER_INSET = 6;
const int PAPER_HANDLE = 7;
const int PAPER_SWATCH = 8;
const int PAPER_DISABLED = 9;
const int PAPER_STRIP = 10;
const int PAPER_SELECTED = 11;
const int PATTERN_LATTICE = 0;
const int PATTERN_DIAMONDS = 1;
const int PATTERN_PLAIN = 2;

// The padded quad carries the face, exposed edges and contact shadow together.
// Distances are in UI pixels and negative inside the sheet.
float paperDistance(vec2 p, vec2 size)
{
    vec2 d = max(-p, p - size);
    return length(max(d, vec2(0.0))) + min(max(d.x, d.y), 0.0);
}

vec2 paperPosition(vec2 uv, vec2 size)
{
    float pad = draw.passData[2].z;
    return uv * (size + 2.0 * pad) - pad;
}

vec4 layeredSheet(vec2 uv)
{
    vec2 size = draw.passData[1].xy;
    vec2 p = paperPosition(uv, size);
    float s = max(draw.passData[2].y, 0.42);
    float pixel = max(fwidth(p.x), 0.001);
    float edge = paperDistance(p, size);
    int pattern = int(draw.passData[1].z);
    const vec3 rule = vec3(0.45, 0.37, 0.25);
    const vec3 ivory = vec3(1.0, 0.948, 0.829);
    if (edge <= 0.0) {
        vec3 face = draw.color.rgb;
        if (pattern != PATTERN_PLAIN) {
            face = panelPaper(p / size, size, draw.shadowOptions.x, pattern == PATTERN_DIAMONDS, face);
            float wash = 1.0 - smoothstep(0.0, 38.0 * s, min(p.x, size.x - p.x));
            face *= 1.0 - wash * vec3(0.019, 0.024, 0.032);
        }
        float line = max(pixel * 0.85, s);
        face = mix(face, ivory, clamp(0.5 + (edge + 2.0 * line) / pixel, 0.0, 1.0));
        face = mix(face, rule, clamp(0.5 + (edge + line) / pixel, 0.0, 1.0));
        return vec4(face, draw.color.a);
    }

    // Two slips of warmer stock, each with a fine exposed cut edge.
    float nearSheet = paperDistance(p - vec2(2.6, 3.7) * s, size);
    float farSheet = paperDistance(p - vec2(4.5, 6.6) * s, size);
    if (nearSheet <= 0.0 || farSheet <= 0.0) {
        vec3 stock = nearSheet <= 0.0 ? ivory : vec3(0.87, 0.78, 0.59);
        float cut = nearSheet <= 0.0 ? edge : nearSheet;
        return vec4(mix(stock, rule, clamp(0.5 + (s - cut) / pixel, 0.0, 1.0)), draw.color.a);
    }
    float shadowDistance = paperDistance(p - vec2(6.0, 11.0) * s, size);
    float shade = 0.31 * (1.0 - smoothstep(0.0, 18.0 * s, shadowDistance))
                + 0.22 * (1.0 - smoothstep(0.0, 3.5 * s, farSheet));
    return vec4(0.010, 0.007, 0.012, shade * draw.color.a);
}

vec4 paperControl(vec2 uv)
{
    vec2 size = draw.passData[1].xy;
    vec2 p = paperPosition(uv, size);
    float pixel = max(fwidth(p.x), 0.001);
    float s = draw.passData[2].y;
    int role = int(draw.passData[2].x);
    bool framed = draw.passData[2].w > 0.5;
    bool focused = role == PAPER_FOCUSED;
    bool lifted = focused || role == PAPER_HOVERED;
    float edge = paperDistance(p, size);
    if (edge > 0.0 && draw.passData[2].z > 0.0) {
        bool small = role == PAPER_HANDLE || role == PAPER_STRIP || role == PAPER_SWATCH;
        // Inset the caster so the light comes from above and the sides stay
        // clean even where rows are close together. Let the two lower corners
        // curl very slightly away from the stock.
        float depth = small ? 1.5 : (lifted ? 3.0 : 2.1);
        float spread = small ? 3.2 : 5.0;
        float opacity = small ? 0.22 : (lifted ? 0.36 : 0.27);
        float curl = small ? 0.0 : smoothstep(0.55, 1.0, abs(2.0 * p.x / size.x - 1.0));
        vec2 inset = min(size * 0.20, vec2(small ? 0.75 : 1.4) * s);
        float shadowDistance = paperDistance(p - inset - vec2(0.3, depth + curl * 0.55) * s, size - 2.0 * inset);
        float shade = opacity * (1.0 - smoothstep(0.0, spread * s, shadowDistance));
        // A thin bottom edge is visible only where the paper is raised.
        float cut = paperDistance(p - vec2(0.0, s), size);
        float lip = clamp(0.5 - cut / pixel, 0.0, 1.0);
        vec3 stock = draw.color.g < 0.2 ? draw.color.rgb * 0.52 : vec3(0.49, 0.40, 0.25);
        vec3 shadow = vec3(0.050, 0.029, 0.012);
        return vec4(mix(shadow, stock, lip), mix(shade, 1.0, lip) * draw.color.a);
    }

    vec4 face = draw.color;
    vec4 rule = draw.shadowOptions;
    float line = max(0.85 * pixel, draw.passData[1].z);
    if (role == PAPER_INSET || role == PAPER_PRESSED || role == PAPER_SELECTED) {
        float depth = role == PAPER_INSET ? 3.2 : 1.8;
        face.rgb *= 0.79 + 0.21 * smoothstep(0.0, depth * s, p.y);
        float bottom = 1.0 - smoothstep(0.0, 1.4 * s, size.y - p.y);
        face.rgb = mix(face.rgb, vec3(1.0), 0.10 * bottom);
    } else if (role == PAPER_RAISED || lifted) {
        // Slightly lighter stock for the button face. Preserve dark ink fills.
        float light = smoothstep(0.42, 0.91, face.g);
        face.rgb += light * vec3(0.043, 0.037, 0.033);
        rule.rgb = mix(rule.rgb, face.rgb, 0.50 * light);
        float shine = 1.0 - smoothstep(line, line + 1.25 * s, p.y);
        face.rgb = mix(face.rgb, vec3(1.0), mix(0.045, 0.55, light) * shine);
        if (focused) {
            rule.rgb = draw.color.rgb * 0.58;
            float stripe = clamp(0.5 + (line + 2.7 * s - p.x) / pixel, 0.0, 1.0);
            face.rgb = mix(face.rgb, vec3(0.58, 0.35, 0.12), stripe);
        }
    }
    if (framed) {
        float frame = clamp(0.5 + (edge + line) / pixel, 0.0, 1.0);
        // The fine inner rule is omitted on all plain buttons and Maker tools.
        if (draw.passData[1].w < 0.5) {
            float inner = clamp(0.5 + (edge + 2.0 * line) / pixel, 0.0, 1.0);
            face.rgb = mix(face.rgb, draw.passData[0].rgb, 0.20 * inner);
        }
        face = mix(face, rule, frame);
    }
    return face;
}
