#ifndef SOKOBAN_BEAM_STREAM_GLSL
#define SOKOBAN_BEAM_STREAM_GLSL

// A beam of light, drawn on a ribbon that faces the camera along one straight
// run of the beam (BeamEffectSystem). Across the ribbon it is a tube of glow:
// a narrow heart that has lost its colour, inside a body in the beam's own
// colour whose edge swells and thins as the light pours past.
//
// Which way the light is going has to show, in a still frame as well as a
// moving one. Three things say it. Streaks run down the beam away from the
// emitter, each one bright and full at its head and drawn out thin behind,
// as a spark's trail is, and those in the middle outrun those at the edge.
// The beam leaves an emitter as from a nozzle, narrow and white-hot at the
// lens and opening to its width within a tile. And nothing in it is still:
// the body's swells travel the same way, more slowly.
//
// Lanes: `flow` is time, the run's distance along the whole beam, the run's
// length and a seed; `ends` is the lengths of the fade at the start and the
// end and how strongly each flares; `shape` is the ribbon's width in tiles,
// how fast the streaks run against their usual pace, and how strongly they
// show. Distances are tiles throughout, so the detail keeps its proportions
// on a run of any length and carries on unbroken from one run to the next.

// Integer hashing: neighbouring lattice cells must agree exactly, and a
// float hash can part company with itself across a cell's edge.
float beamHash(ivec2 cell)
{
    uint h = uint(cell.x) * 0x9E3779B1u ^ uint(cell.y) * 0x85EBCA77u;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    h *= 0x297A2D39u;
    h ^= h >> 15;
    return float(h >> 8) * (1.0 / 16777216.0);
}

float beamNoise(vec2 position)
{
    ivec2 cell = ivec2(floor(position));
    vec2 local = fract(position);
    vec2 blend = local * local * (3.0 - 2.0 * local);
    return mix(
        mix(beamHash(cell), beamHash(cell + ivec2(1, 0)), blend.x),
        mix(beamHash(cell + ivec2(0, 1)), beamHash(cell + ivec2(1, 1)), blend.x),
        blend.y);
}

// One layer of streaks. `lanes` of them lie side by side across the ribbon,
// and each lane is cut into stretches `span` tiles long, `fill` of which
// hold a streak; lane and stretch choose its length, its place and its pace.
// `pixel` is how much of the ribbon's width one pixel covers, so that a
// streak thinner than a pixel is drawn a pixel wide and fainter, and does
// not flicker in and out as it passes.
float beamStreaks(float along, float across, float time, int salt,
    float lanes, float span, float speed, float fill, float pixel)
{
    float laneAt = (across * 0.5 + 0.5) * lanes;
    float laneFloor = floor(laneAt);
    int lane = int(laneFloor);
    float inLane = laneAt - laneFloor;
    float laneChance = beamHash(ivec2(lane, salt));
    // The middle of the beam runs fastest, as the middle of a river does.
    float middle = (laneFloor + 0.5) / lanes * 2.0 - 1.0;
    float pace = speed * (1.0 - 0.40 * middle * middle) * (0.80 + 0.40 * laneChance);
    float place = (along - time * pace) / span + laneChance * 23.0;
    float stretchFloor = floor(place);
    float inStretch = place - stretchFloor;
    ivec2 key = ivec2(int(stretchFloor), lane * 131 + salt);
    if (beamHash(key) >= fill) {
        return 0.0;
    }
    float reach = mix(0.38, 0.90, beamHash(key + ivec2(977, 3)));
    float head = reach + (1.0 - reach) * beamHash(key + ivec2(-449, 7));
    // Nought at the streak's head and one where its tail gives out; below
    // nought is ahead of it, where there is nothing yet.
    float behind = (head - inStretch) / reach;
    float lead = smoothstep(-0.09 / (span * reach), 0.0, behind);
    float trail = max(1.0 - behind, 0.0);
    // A bead of light rides at the head, a tenth of a tile long: it is the
    // bead before its tail that makes a streak point.
    float beadAt = max(behind, 0.0) * span * reach / 0.10;
    float lengthwise = lead * (pow(trail, 1.8) + 1.2 * exp(-beadAt * beadAt));
    float line = abs(inLane - mix(0.30, 0.70, beamHash(key + ivec2(211, 11))));
    float girth = mix(0.03, 0.26, trail * trail);
    float grain = pixel * lanes;
    float crosswise = 1.0 - smoothstep(girth * 0.45, girth + grain, line);
    return lengthwise * crosswise;
}

vec4 beamStreamColor(vec2 uv, vec4 flow, vec4 tint, vec4 ends, vec3 shape)
{
    float across = uv.x * 2.0 - 1.0;
    float radial = abs(across);
    float fromStart = uv.y * flow.z;
    float toEnd = flow.z - fromStart;
    float along = flow.y + fromStart;
    float time = flow.x;
    float seed = flow.w;
    float pixel = fwidth(uv.x);

    // Everything is drawn in frames that travel with the light: a slow one
    // for the body's swells and a faster one for the haze inside it. The
    // streaks keep their own, lane by lane.
    float drift = along - time * 1.9;
    float rush = along - time * 5.2;

    // Out of an emitter the light comes as from a nozzle.
    float opened = 1.0 - exp(-fromStart / 0.42);
    float nozzle = mix(1.0, mix(0.30, 1.0, opened), ends.z);

    // The body: level across most of its width, in the beam's full colour,
    // and falling away at an edge that is no ruled line. Each side swells
    // on its own, and a finer ripple rides on the swell.
    float side = across < 0.0 ? 0.0 : 9.0;
    float swell = beamNoise(vec2(drift * 0.85 + seed, side + 3.0));
    float ripple = beamNoise(vec2(drift * 2.9 + seed * 1.7, side + 31.0));
    float reach = (0.64 + 0.22 * (swell - 0.5) + 0.08 * (ripple - 0.5)) * nozzle;
    float inBody = radial / reach;
    float body = exp(-inBody * inBody * inBody * 2.2);
    // The ribbon's own edge must be dark whatever the swell says.
    body *= 1.0 - smoothstep(0.82, 1.0, radial);

    // The heart is pale and narrow, about a quarter of the glow, so that
    // the body round it keeps its colour and the streaks have something to
    // show against. It breathes a little as the light pours past.
    float breath = beamNoise(vec2(drift * 0.6 + 17.0, seed));
    float coreEdge = (0.26 + 0.08 * (breath - 0.5)) * nozzle;
    float core = 1.0 - smoothstep(coreEdge * 0.30, coreEdge, radial);

    // Streaks, in two layers: long ones, and shorter, finer, quicker ones
    // that overtake them. They keep to the glow and thin out toward its
    // edge. A wider ribbon holds more lanes, not fatter streaks.
    int salt = int(seed);
    float pace = shape.y;
    float longLanes = max(floor(shape.x * 7.8 + 0.5), 3.0);
    float quickLanes = max(floor(shape.x * 11.3 + 0.5), 4.0);
    float inField = radial / (0.62 * nozzle);
    float field = exp(-inField * inField * 2.0) * (1.0 - smoothstep(0.86, 1.0, radial));
    float streaks = beamStreaks(along, across, time, salt + 71,
            longLanes, 3.0, 5.5 * pace, 0.60, pixel) +
        beamStreaks(along, across, time, salt + 911,
            quickLanes, 1.1, 8.5 * pace, 0.45, pixel) * 0.7;
    streaks *= field * shape.z;

    // A soft unevenness in the body, carried along with the rest.
    float haze = smoothstep(0.50, 0.85,
        beamNoise(vec2(rush * 0.50 + seed * 3.0, across * 4.6 + seed))) * body;

    // An emitter's mouth and the place a beam breaks both burn hotter, and
    // the light crowds outward there. From the mouth a white jet runs a
    // little way down the middle of the beam.
    float startFlare = ends.z * exp(-fromStart / 0.20);
    float endFlare = ends.w * exp(-toEnd / 0.16);
    float bloom = exp(-radial * radial * 3.2) * (startFlare + endFlare);
    float inJet = radial / (0.16 + 0.30 * opened);
    float jet = ends.z * exp(-fromStart / 0.75) * exp(-inJet * inJet * 2.0);

    // tint.rgb arrives scaled by the beam's strength. The heart keeps that
    // brightness and gives up most of the colour; the streaks give up more.
    float peak = max(tint.r, max(tint.g, tint.b));
    vec3 white = vec3(peak);
    vec3 pale = mix(tint.rgb, white, 0.66);
    vec3 light = tint.rgb * body * 0.95;
    light = mix(light, pale * 1.10, core * 0.90);
    light += pale * haze * (0.19 + 0.12 * core);
    light += mix(pale, white, 0.6) * streaks * 1.5;
    light += pale * bloom * 0.9;
    light += white * jet * 1.2;

    float opacity = body * 0.86 + core * 0.28 + haze * 0.07 + streaks * 0.55 +
        bloom * 0.6 + jet * 0.5;
    if (ends.x > 0.0) {
        opacity *= smoothstep(0.0, ends.x, fromStart);
    }
    if (ends.y > 0.0) {
        opacity *= smoothstep(0.0, ends.y, toEnd);
    }
    // The scene target does not clamp: an alpha above one would subtract
    // what is behind the beam.
    return vec4(light, clamp(opacity * tint.a, 0.0, 1.0));
}

#endif
