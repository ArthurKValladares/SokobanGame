#ifndef SOKOBAN_BACKGROUND_ISLAND_MIST_GLSL
#define SOKOBAN_BACKGROUND_ISLAND_MIST_GLSL

// Three thin sheets of mist between the sky's cloud banks, for the islands
// that float below the board (BackgroundIslands.hpp). A sheet is the sky's
// own cumulus function with a coverage so high that almost none of it
// forms; near an island the coverage drops and cloud gathers, so each island
// stands in mist of its own and the air has depth between the banks. Away
// from every island a sheet is skipped outright, which is most of the sky.
// sky_clouds.frag.glsl lays the sheets between its banks, and
// background_island.frag.glsl lays the ones above a point of an island over
// that point. Include SkyCloudLayer.glsl first.

const int backgroundIslandMistSheetCount = 3;
// From the farthest to the nearest, each above one of the sky's banks.
const float backgroundIslandMistHeight[backgroundIslandMistSheetCount] =
    float[](-70.0, -40.0, -17.0);
const float backgroundIslandMistScale[backgroundIslandMistSheetCount] =
    float[](0.060, 0.075, 0.105);
const vec2 backgroundIslandMistWind[backgroundIslandMistSheetCount] = vec2[](
    vec2(-0.005, 0.003), vec2(0.008, -0.005), vec2(-0.010, -0.006));
const vec2 backgroundIslandMistSeed[backgroundIslandMistSheetCount] = vec2[](
    vec2(71.3, -40.2), vec2(-8.6, 55.1), vec2(27.9, 12.4));
// The density a place needs to hold mist where no island is near.
const float backgroundIslandMistCoverage = 0.92;
// An island gathers mist onto the sheets within this many tiles of its rim's
// height, fading out over the second number.
const vec2 backgroundIslandMistReach = vec2(4.0, 16.0);
const int backgroundIslandMistSphereCapacity = 7;

// How strongly the islands gather mist at a place on a sheet: one at an
// island's middle, falling away past its edge.
float backgroundIslandMistGather(vec2 world, float height,
    vec4 spheres[backgroundIslandMistSphereCapacity], int count)
{
    float gather = 0.0;
    for (int index = 0; index < backgroundIslandMistSphereCapacity; ++index) {
        if (index >= count) {
            break;
        }
        vec4 sphere = spheres[index];
        float near = 1.0 - smoothstep(backgroundIslandMistReach.x,
            backgroundIslandMistReach.y, abs(sphere.z - height));
        vec2 offset = (world - sphere.xy) / (sphere.w * 1.25 + 2.0);
        gather = max(gather, near * exp(-dot(offset, offset)));
    }
    return gather;
}

// The colours of a sheet of cloud lit by the sun, as sky_clouds.frag.glsl
// colours its banks: keep the two alike.
vec3 backgroundIslandCloudColor(vec2 relief, vec2 textureSlope, vec3 sun,
    vec3 shade, vec3 lit, float haze)
{
    vec3 normal = normalize(vec3(-(relief * 0.8 + textureSlope * 1.35), 1.0));
    float light = clamp(dot(normal, normalize(sun)), 0.0, 1.0);
    vec3 color = mix(shade, lit, 0.24 + light * 0.76);
    color = mix(color, vec3(0.52, 0.48, 0.68), haze);
    float gray = dot(color, vec3(0.2126, 0.7152, 0.0722));
    return mix(color, vec3(gray), 0.22);
}

// One sheet as a ray from `camera` sees it: rgb = its colour, a = how much
// of what lies behind it it hides. options: x = opacity, y = gather.
vec4 backgroundIslandMistSheet(vec3 camera, vec3 ray, int sheet, float time,
    vec3 sun, vec2 options,
    vec4 spheres[backgroundIslandMistSphereCapacity], int count)
{
    float height = backgroundIslandMistHeight[sheet];
    float visibility = skyCloudVisibility(ray);
    if (options.x <= 0.0 || count <= 0 || visibility <= 0.0 || camera.z <= height) {
        return vec4(0.0);
    }
    float distanceToSheet = (height - camera.z) / min(ray.z, -0.001);
    vec2 world = camera.xy + ray.xy * distanceToSheet;
    float gather = backgroundIslandMistGather(world, height, spheres, count);
    if (gather <= 0.002) {
        return vec4(0.0);
    }
    vec2 relief;
    vec2 textureSlope;
    float clump;
    float cover = skyCloudCover(
        skyCloudPlace(world, backgroundIslandMistScale[sheet],
            backgroundIslandMistWind[sheet], backgroundIslandMistSeed[sheet], time),
        time, backgroundIslandMistCoverage - options.y * gather, options.x,
        skyCloudFineDetail(ray), relief, textureSlope, clump);
    if (cover <= 0.0) {
        return vec4(0.0);
    }
    // Deeper sheets are cooler and hazier, like the banks they lie between.
    float depth = clamp(-height / 100.0, 0.0, 1.0);
    vec3 color = backgroundIslandCloudColor(relief, textureSlope, sun,
        mix(vec3(0.33, 0.32, 0.55), vec3(0.24, 0.26, 0.47), depth),
        mix(vec3(0.92, 0.72, 0.62), vec3(0.62, 0.53, 0.60), depth),
        mix(0.08, 0.50, depth));
    return vec4(color, cover * visibility);
}

#endif
