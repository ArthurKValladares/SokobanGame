#ifndef SOKOBAN_BACKGROUND_ISLAND_SURFACE_GLSL
#define SOKOBAN_BACKGROUND_ISLAND_SURFACE_GLSL

// What a background island's surfaces are made of. The models are painted by
// the vertex and carry no textures; the grain of each material is drawn
// here, from where a point lies on its model, as a tone its paint is
// multiplied by: uneven beds, soft seams and crooked cracks in the rock,
// cracks between the slabs of a bare top, faint bands of warmer and cooler
// colour through both, patches, streaks and blades in the grass, clumps in
// the foliage, grooves in the bark. Every mark is a few shades from the
// paint under it, and the finest leave first as an island grows small: the
// islands are scenery, seen through haze, and what would be detail close
// by is noise from afar. Nothing here is ruled straight or
// evenly spaced, since stone drawn that way reads as brickwork, and nothing
// in the stone or the grass has a hard edge, since a mark drawn that way
// reads as ink on the surface and not as its shape.
//
// tools/make_background_islands.py says which material a face is, as its
// kind over eight, beside the paint.
const int backgroundIslandRock = 0;
const int backgroundIslandStoneTop = 1;
const int backgroundIslandGrassTop = 2;
const int backgroundIslandBark = 3;
const int backgroundIslandRoot = 4;
const int backgroundIslandWater = 5;
// Snow, sand and ice: soft, and without a mark of its own.
const int backgroundIslandPowder = 6;
// Molten rock. It gives light instead of taking any.
const int backgroundIslandGlow = 7;
const int backgroundIslandLeaf = 8;

float backgroundIslandHash(vec2 p)
{
    vec3 q = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
    q += dot(q, q.yzx + 33.33);
    return fract((q.x + q.y) * q.z);
}

vec2 backgroundIslandHash2(vec2 p)
{
    vec3 q = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
    q += dot(q, q.yzx + 33.33);
    return fract((q.xx + q.yz) * q.zy);
}

vec3 backgroundIslandHash3(vec3 p)
{
    vec3 q = fract(p * vec3(0.1031, 0.1030, 0.0973));
    q += dot(q, q.yxz + 33.33);
    return fract((q.xxy + q.yxx) * q.zyx);
}

float backgroundIslandNoise(vec2 p)
{
    vec2 cell = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(
        mix(backgroundIslandHash(cell), backgroundIslandHash(cell + vec2(1.0, 0.0)), f.x),
        mix(backgroundIslandHash(cell + vec2(0.0, 1.0)), backgroundIslandHash(cell + vec2(1.0, 1.0)), f.x),
        f.y);
}

float backgroundIslandNoise(vec3 p)
{
    vec3 cell = floor(p);
    vec3 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    vec2 low = cell.xy + cell.z * vec2(37.0, 17.0);
    vec2 high = low + vec2(37.0, 17.0);
    float below = mix(
        mix(backgroundIslandHash(low), backgroundIslandHash(low + vec2(1.0, 0.0)), f.x),
        mix(backgroundIslandHash(low + vec2(0.0, 1.0)), backgroundIslandHash(low + vec2(1.0, 1.0)), f.x),
        f.y);
    float above = mix(
        mix(backgroundIslandHash(high), backgroundIslandHash(high + vec2(1.0, 0.0)), f.x),
        mix(backgroundIslandHash(high + vec2(0.0, 1.0)), backgroundIslandHash(high + vec2(1.0, 1.0)), f.x),
        f.y);
    return mix(below, above, f.z);
}

// A crease, not a drawn line: deepest along its middle, most of its depth
// gone `core` to either side and the rest fading away to nothing at
// `reach`, with no edge anywhere. `distance` from its middle and the pixel
// `pixel` across are in the model's units as well. One narrower than a
// pixel can show grows fainter instead of flickering as the island moves.
float backgroundIslandCrease(float distance, float core, float reach, float pixel)
{
    float seenCore = max(core, pixel * 1.2);
    float seenReach = max(reach, seenCore);
    float inner = 1.0 - smoothstep(0.0, seenCore, distance);
    float outer = 1.0 - smoothstep(0.0, seenReach, distance);
    return 0.6 * inner * min(core / seenCore, 1.0) + 0.4 * outer;
}

// A surface is never one flat shade: broad blotches lie over it, and a finer
// roughness that leaves before a pixel is too large to show it.
float backgroundIslandMottle(vec3 p, float pixel)
{
    float broad = backgroundIslandNoise(p * 1.1 + 5.0) - 0.5;
    float fine = (backgroundIslandNoise(p * 5.5 + 23.0) - 0.5) *
        (1.0 - smoothstep(0.05, 0.14, pixel));
    return 1.0 + broad * 0.18 + fine * 0.09;
}

// Stone is not one colour through: bands of it run a little warmer or a
// little cooler than its paint. `across` is how far over the bands a point
// lies, in bands of the usual width. No two bands are as wide, each has a
// tint of its own between the two, and each passes softly into the next.
// The tints are faint on purpose: they are meant to be felt as stone that
// was laid down over time, not seen as stripes.
vec3 backgroundIslandStoneTint(float across)
{
    across += (backgroundIslandNoise(vec2(across * 0.7, 0.5)) - 0.5) * 0.7;
    float band = floor(across);
    float warmth = mix(backgroundIslandHash(vec2(band, 53.0)),
        backgroundIslandHash(vec2(band + 1.0, 53.0)), smoothstep(0.2, 0.8, fract(across)));
    return mix(vec3(0.92, 0.985, 1.07), vec3(1.07, 1.0, 0.90), warmth);
}

// Where the seam under bed `index` lies, in beds: off its even place, and
// wandering further off it along the wall, so no two beds are as thick and
// each swells and pinches as it goes.
float backgroundIslandSeamAt(float index, vec3 p)
{
    return index + (backgroundIslandHash(vec2(index, 3.0)) - 0.5) * 0.5 +
        (backgroundIslandNoise(vec3(p.xy * 0.7, index * 9.1) + 60.0) - 0.5) * 0.44;
}

// A bed's shade `within` of the way up it: its own, and lighter along its
// top than under the overhang of the next, like a worn ledge.
float backgroundIslandBedTone(float bed, float within)
{
    return (1.0 + (backgroundIslandHash(vec2(bed, 7.0)) - 0.5) * 0.14) * mix(0.95, 1.04, within);
}

// Beds of rock lying one on another like worn ledges: each its own shade
// and thickness, over a seam that bends, deepens, shallows and fades away,
// with here and there a crooked crack that starts at a seam and dies out
// across the bed. Weathered stone, not laid brick, and shaded, not inked:
// every mark is a soft crease and one bed's shade passes into the next.
vec3 backgroundIslandRockTone(vec3 p, vec3 normal, float pixel)
{
    const float bedHeight = 0.62;
    // The beds bend along the wall: broadly, then in small, then crookedly.
    float bend = (backgroundIslandNoise(p * 0.5) - 0.5) * 0.8 +
        (backgroundIslandNoise(p * 1.7 + 9.0) - 0.5) * 0.24 +
        (backgroundIslandNoise(p * 4.3 + 31.0) - 0.5) * 0.07;
    float layer = (p.z + bend) / bedHeight;
    float bed = floor(layer);
    if (layer < backgroundIslandSeamAt(bed, p)) {
        bed -= 1.0;
    } else if (layer >= backgroundIslandSeamAt(bed + 1.0, p)) {
        bed += 1.0;
    }
    float lower = backgroundIslandSeamAt(bed, p);
    float upper = backgroundIslandSeamAt(bed + 1.0, p);
    float within = clamp((layer - lower) / max(upper - lower, 1.0e-3), 0.0, 1.0);
    bool nearerLower = layer - lower < upper - layer;
    float seamIndex = nearerLower ? bed : bed + 1.0;
    float toSeam = min(layer - lower, upper - layer) * bedHeight;
    // Across a seam one bed's shade passes into the next's: at the seam
    // itself both sides are the mean of the two.
    float beyond = nearerLower ? backgroundIslandBedTone(bed - 1.0, 1.0) :
                                 backgroundIslandBedTone(bed + 1.0, 0.0);
    float tone = mix(backgroundIslandBedTone(bed, within), beyond,
        0.5 * (1.0 - smoothstep(0.0, 0.09, toSeam)));
    // A seam is deeper and wider in places, where a piece of the ledge has
    // come away, and fades to nothing in others.
    float weight = backgroundIslandNoise(vec3(p.xy * 1.1, seamIndex * 5.7) + 40.0);
    float chip = smoothstep(0.55, 0.85,
        backgroundIslandNoise(vec3(p.xy * 3.6, seamIndex * 3.3) + 80.0));
    float seamCore = mix(0.035, 0.07, weight);
    float seam = backgroundIslandCrease(toSeam, seamCore, seamCore * 2.4 + chip * 0.06, pixel) *
        smoothstep(0.15, 0.6, weight);
    // Cracks only down what stands upright: along the face, at a spacing
    // each bed chooses, each off its even place, leaning and crooked, and
    // not at every place one could be. One starts at the seam over or under
    // its bed and narrows to nothing on the way to the other.
    float upright = 1.0 - smoothstep(0.5, 0.8, abs(normal.z));
    vec2 across = normal.xy / max(length(normal.xy), 1.0e-4);
    float blockLength = mix(0.7, 1.9, backgroundIslandHash(vec2(bed, 19.0)));
    float along = dot(p.xy, vec2(-across.y, across.x)) / blockLength +
        backgroundIslandHash(vec2(bed, 31.0)) * 9.0;
    float block = floor(along + 0.5);
    vec2 chance = backgroundIslandHash2(vec2(block, bed));
    float wander = (backgroundIslandNoise(vec2(p.z * 2.4, block * 7.7 + bed * 3.1)) - 0.5) * 0.3;
    float place = block + (chance.x - 0.5) * 0.5 + (within - 0.5) * (chance.y - 0.5) * 0.4 +
        wander / blockLength;
    float taper = smoothstep(0.05, 0.8, chance.y > 0.5 ? within : 1.0 - within);
    float crackCore = 0.02 + 0.035 * taper;
    float crack = backgroundIslandCrease(abs(along - place) * blockLength, crackCore,
            crackCore * 2.4, pixel) *
        taper * step(0.42, backgroundIslandHash(vec2(block, bed) + 13.0)) * upright;
    // The bands of colour lie with the beds, about a bed deep, and drift
    // off them along the wall.
    vec3 tint = backgroundIslandStoneTint(
        layer / 1.25 + (backgroundIslandNoise(p * 0.3 + 70.0) - 0.5) * 1.2);
    return tint * tone * backgroundIslandMottle(p, pixel) * (1.0 - 0.27 * seam) *
        (1.0 - 0.20 * crack);
}

// A bare top is slabs of stone of no one size, with crooked cracks between
// them that deepen in places and fade away in others.
vec3 backgroundIslandStoneTopTone(vec3 p, float pixel)
{
    const float flagSize = 0.52;
    vec2 crook = vec2(backgroundIslandNoise(p.xy * 2.6 + 3.0),
        backgroundIslandNoise(p.xy * 2.6 + 47.0)) - 0.5;
    vec2 q = p.xy / flagSize + crook * 0.24;
    vec2 cell = floor(q);
    vec2 f = fract(q);
    vec2 nearestCell = vec2(0.0);
    vec2 toNearest = vec2(0.0);
    float nearest = 8.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            vec2 neighbour = vec2(float(x), float(y));
            vec2 toSite = neighbour + 0.08 + 0.84 * backgroundIslandHash2(cell + neighbour) - f;
            float distanceSquared = dot(toSite, toSite);
            if (distanceSquared < nearest) {
                nearest = distanceSquared;
                toNearest = toSite;
                nearestCell = neighbour;
            }
        }
    }
    // How far this point is from the nearest neighbour of the flag it is
    // on, and from the nearest crack round it: some neighbours are one slab
    // with it, and no crack runs between them.
    float border = 8.0;
    float edge = 8.0;
    for (int y = -2; y <= 2; ++y) {
        for (int x = -2; x <= 2; ++x) {
            vec2 neighbour = nearestCell + vec2(float(x), float(y));
            vec2 toSite = neighbour + 0.08 + 0.84 * backgroundIslandHash2(cell + neighbour) - f;
            vec2 between = toSite - toNearest;
            if (dot(between, between) > 1.0e-5) {
                float away = dot(0.5 * (toNearest + toSite), normalize(between));
                border = min(border, away);
                vec2 pair = 2.0 * cell + nearestCell + neighbour;
                if (backgroundIslandHash(pair + 0.5) > 0.3) {
                    edge = min(edge, away);
                }
            }
        }
    }
    float weight = backgroundIslandNoise(p.xy * 2.1 + 19.0);
    float chip = smoothstep(0.55, 0.85, backgroundIslandNoise(p.xy * 4.1 + 71.0));
    float crackCore = mix(0.028, 0.055, weight);
    float crack = backgroundIslandCrease(edge * flagSize, crackCore,
            crackCore * 2.4 + chip * 0.04, pixel) *
        mix(0.2, 1.0, smoothstep(0.2, 0.65, weight));
    // A flag's own shade is fullest in its middle and gone at its borders,
    // so none ends at an edge where no crack runs.
    float tone = 1.0 + (backgroundIslandHash(cell + nearestCell + 3.0) - 0.5) * 0.09 *
        smoothstep(0.0, 0.3, border);
    // Across a top the bands of colour run one way, in wavering strips
    // that take no notice of the flags.
    vec3 tint = backgroundIslandStoneTint(dot(p.xy, vec2(0.8, 0.6)) / 0.42 +
        (backgroundIslandNoise(p.xy * 0.9 + 90.0) - 0.5) * 1.6);
    return tint * tone * backgroundIslandMottle(p, pixel) * (1.0 - 0.22 * crack);
}

// Grass lies in lighter and darker patches, combed into fine streaks, and is
// thick with short soft blades, brighter or deeper than the green under
// them, that lean much the way the streaks run and melt into it at their
// edges.
float backgroundIslandGrassTopTone(vec3 p, float pixel)
{
    float patches = backgroundIslandNoise(p.xy * 1.7 + 11.0);
    float tone = mix(0.88, 1.08, smoothstep(0.32, 0.68, patches));
    const float lean = 0.9;
    vec2 leaning = vec2(cos(lean), sin(lean));
    vec2 combed = vec2(dot(p.xy, leaning) * 3.2, dot(p.xy, vec2(-leaning.y, leaning.x)) * 13.0);
    tone *= 1.0 + (backgroundIslandNoise(combed + 17.0) - 0.5) * 0.16 *
        (1.0 - smoothstep(0.03, 0.09, pixel));
    const float spacing = 0.17;
    vec2 q = p.xy / spacing;
    vec2 cell = floor(q);
    float blades = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            vec2 neighbour = cell + vec2(float(x), float(y));
            // Two blades to a cell, the second not everywhere.
            for (int blade = 0; blade < 2; ++blade) {
                vec3 random = backgroundIslandHash3(vec3(neighbour, 5.0 + float(blade) * 8.0));
                if (random.z < (blade == 0 ? 0.05 : 0.3)) {
                    continue;
                }
                vec2 offset = (q - neighbour - 0.1 - 0.8 * random.xy) * spacing;
                float turn = lean + (fract(random.z * 17.0) - 0.5) * 1.5;
                vec2 stroke = vec2(cos(turn), sin(turn));
                vec2 local = vec2(dot(offset, stroke) * 0.34,
                    dot(offset, vec2(-stroke.y, stroke.x)));
                float mark = backgroundIslandCrease(length(local), 0.032, 0.055, pixel);
                blades += mark * (fract(random.z * 41.0) > 0.42 ? 1.0 : -0.8);
            }
        }
    }
    return tone * (1.0 + 0.13 * clamp(blades, -1.0, 1.0));
}

// Foliage is clumps of leaves: each a shade of its own, lighter on its upper
// side, with a soft dark crease where it meets the next.
float backgroundIslandLeafTone(vec3 p)
{
    const float clumpSize = 0.15;
    vec3 q = p / clumpSize;
    vec3 cell = floor(q);
    vec3 f = fract(q);
    float first = 8.0;
    float second = 8.0;
    vec3 toNearest = vec3(0.0);
    vec3 nearestCell = vec3(0.0);
    for (int z = -1; z <= 1; ++z) {
        for (int y = -1; y <= 1; ++y) {
            for (int x = -1; x <= 1; ++x) {
                vec3 neighbour = vec3(float(x), float(y), float(z));
                vec3 toSite = neighbour + backgroundIslandHash3(cell + neighbour) - f;
                float distanceSquared = dot(toSite, toSite);
                if (distanceSquared < first) {
                    second = first;
                    first = distanceSquared;
                    toNearest = toSite;
                    nearestCell = neighbour;
                } else if (distanceSquared < second) {
                    second = distanceSquared;
                }
            }
        }
    }
    float crease = smoothstep(0.0, 0.28, sqrt(second) - sqrt(first));
    float tone = 1.0 + (backgroundIslandHash3(cell + nearestCell + 9.0).x - 0.5) * 0.12;
    // The point lies above its clump's middle where toNearest points down.
    tone *= 1.0 + 0.07 * clamp(-toNearest.z * 1.6, -1.0, 1.0);
    return tone * mix(0.86, 1.0, crease);
}

// Bark is grooved along the trunk, and a root more faintly along its length.
float backgroundIslandBarkTone(vec3 p)
{
    float groove = backgroundIslandNoise(vec3(p.xy * 9.0, p.z * 1.3));
    return mix(0.80, 1.10, smoothstep(0.30, 0.70, groove));
}

float backgroundIslandRootTone(vec3 p)
{
    float grain = backgroundIslandNoise(vec3(p.xy * 11.0, p.z * 1.0));
    return mix(0.90, 1.06, smoothstep(0.30, 0.70, grain));
}

// The water of a pond is never still: a slow swell crosses it, and thin
// bright ripples travel over it toward the gap in the pond's bank, which is
// the pond model's +X. It is the one material that moves, by the effect
// clock.
float backgroundIslandWaterTone(vec3 p, float pixel, float time)
{
    float swell = backgroundIslandNoise(vec3(p.xy * 2.4 - vec2(time * 0.22, 0.0), time * 0.17));
    float bend = backgroundIslandNoise(vec3(p.xy * 1.9, time * 0.11)) - 0.5;
    float crest = 0.5 + 0.5 * sin(p.x * 17.0 - time * 2.6 + bend * 9.0);
    crest = smoothstep(0.72, 0.98, crest) * (1.0 - smoothstep(0.03, 0.10, pixel));
    return 0.93 + 0.12 * swell + 0.20 * crest;
}

// Snow and sand lie smooth: broad soft drifts, and a faint grain that leaves
// as soon as it is small.
float backgroundIslandPowderTone(vec3 p, float pixel)
{
    float drift = backgroundIslandNoise(p * 1.3) - 0.5;
    float grain = (backgroundIslandNoise(p * 6.0) - 0.5) * (1.0 - smoothstep(0.05, 0.14, pixel));
    return 1.0 + drift * 0.12 + grain * 0.05;
}

// How brightly molten rock glows at a point: hotter and cooler places drift
// slowly through it, and all of it swells and dims a little together, by the
// effect clock. Well over 1, so that it shines like nothing else down there.
float backgroundIslandGlowStrength(vec3 p, float seed, float time)
{
    float drift = backgroundIslandNoise(p * 2.2 + vec3(0.0, 0.0, time * 0.22) + seed * 31.0);
    float swell = 0.5 + 0.5 * sin(time * 0.7 + seed * 6.2831853);
    return mix(1.5, 3.2, smoothstep(0.15, 0.85, drift)) * mix(0.88, 1.08, swell);
}

// The tone to multiply a surface's paint by: a colour, though only stone's
// bands give it any, and the rest is grey. `p` and `normal` are the point
// and the way its face looks on the model, `pixel` how much of the model one
// pixel spans, `seed` the island's own, so no two islands of a kind are
// marked alike, and `time` the effect clock, which only water moves by. A
// material's marks leave before they are smaller than a pixel can show, so
// a far island is plain, as its distance has it.
vec3 backgroundIslandSurfaceTone(int kind, vec3 p, vec3 normal, float pixel, float seed,
    float strength, float time)
{
    if (strength <= 0.0) {
        return vec3(1.0);
    }
    p += seed * vec3(37.1, 91.7, 53.3);
    vec3 tone;
    float grain;
    if (kind == backgroundIslandLeaf) {
        tone = vec3(backgroundIslandLeafTone(p));
        grain = 0.15;
    } else if (kind == backgroundIslandWater) {
        tone = vec3(backgroundIslandWaterTone(p, pixel, time));
        grain = 0.3;
    } else if (kind == backgroundIslandStoneTop) {
        tone = backgroundIslandStoneTopTone(p, pixel);
        grain = 0.5;
    } else if (kind == backgroundIslandGrassTop) {
        tone = vec3(backgroundIslandGrassTopTone(p, pixel));
        grain = 0.17;
    } else if (kind == backgroundIslandBark) {
        tone = vec3(backgroundIslandBarkTone(p));
        grain = 0.11;
    } else if (kind == backgroundIslandRoot) {
        tone = vec3(backgroundIslandRootTone(p));
        grain = 0.09;
    } else if (kind == backgroundIslandPowder) {
        tone = vec3(backgroundIslandPowderTone(p, pixel));
        grain = 0.6;
    } else {
        tone = backgroundIslandRockTone(p, normal, pixel);
        grain = 0.6;
    }
    float shown = 1.0 - smoothstep(grain * 0.35, grain * 0.9, pixel);
    return mix(vec3(1.0), tone, clamp(shown * strength, 0.0, 2.0));
}

#endif
