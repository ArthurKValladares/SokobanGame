#ifndef SOKOBAN_BACKGROUND_ISLAND_AIR_GLSL
#define SOKOBAN_BACKGROUND_ISLAND_AIR_GLSL

// The air between the camera and a point far below the board: the haze that
// thickens with depth, and the sky's cloud banks and the islands' mist
// sheets that stand above the point and so lie over it. An island's
// fragments and a waterfall's particles both look through it, and this is
// the one account of it. Include SkyCloudLayer.glsl, BackgroundIslandMist.glsl
// and BackgroundIslandDraw.glsl first.

// One of the sky's banks as it lies over a point of an island. The shapes
// are SkyCloudLayer.glsl's; the colours are sky_clouds.frag.glsl's, and have
// to be kept like them by hand.
vec4 backgroundIslandCloudBankOver(vec3 camera, vec3 ray, int bank, float haze, vec3 shade,
    vec3 lit)
{
    float visibility = skyCloudVisibility(ray);
    if (visibility <= 0.0 || camera.z <= skyCloudBankHeight[bank]) {
        return vec4(0.0);
    }
    vec2 relief;
    vec2 textureSlope;
    float clump;
    float cover = skyCloudCover(
        skyCloudPlaceAlongRay(camera, ray, bank, pc.air.x), pc.air.x,
        skyCloudBankCoverage[bank], skyCloudBankOpacity[bank],
        skyCloudFineDetail(ray), relief, textureSlope, clump);
    if (cover <= 0.0) {
        return vec4(0.0);
    }
    return vec4(backgroundIslandCloudColor(relief, textureSlope,
        pc.sunDirection.xyz, shade, lit, haze), cover * visibility);
}

// What the air does to the light that leaves `position` for `camera`:
// a = the share of it that arrives, rgb = the light the air adds on the way.
// What is seen is `light * a + rgb`.
vec4 backgroundIslandAir(vec3 camera, vec3 position)
{
    vec3 ray = normalize(position - camera);
    vec3 sun = normalize(pc.sunDirection.xyz);
    // Haze thickens with depth below the board. Its colour leans toward the
    // open sky behind, so a far island fades into the air instead of going
    // grey against it.
    float horizon = pow(1.0 - abs(ray.z), 3.0);
    vec3 openSky = mix(vec3(0.25, 0.29, 0.53), vec3(0.68, 0.52, 0.61), horizon) * 0.43;
    vec3 haze = mix(vec3(0.30, 0.27, 0.40), openSky, pc.air.z) * pc.skyTint.rgb;
    float hazed = 1.0 - exp(-max(-position.z, 0.0) * pc.air.y);
    vec4 air = vec4(haze * hazed, 1.0 - hazed);

    // The banks and mist sheets that stand above the point lie over it, the
    // nearest last. Those below it are hidden by what is at the point.
    vec4 spheres[backgroundIslandMistSphereCapacity];
    spheres[0] = pc.island;
    vec4 sheet;
#define BACKGROUND_ISLAND_LAY_OVER(sheetHeight, sheetColor) \
    if ((sheetHeight) > position.z) { \
        sheet = sheetColor; \
        air = vec4(mix(air.rgb, sheet.rgb * pc.skyTint.rgb, sheet.a), air.a * (1.0 - sheet.a)); \
    }
    BACKGROUND_ISLAND_LAY_OVER(skyCloudBankHeight[0], backgroundIslandCloudBankOver(
        camera, ray, 0, 0.55, vec3(0.27, 0.28, 0.49), vec3(0.66, 0.56, 0.61)))
    BACKGROUND_ISLAND_LAY_OVER(backgroundIslandMistHeight[0], backgroundIslandMistSheet(
        camera, ray, 0, pc.air.x, sun, vec2(pc.air.w, pc.sunDirection.w), spheres, 1))
    BACKGROUND_ISLAND_LAY_OVER(skyCloudBankHeight[1], backgroundIslandCloudBankOver(
        camera, ray, 1, 0.18, vec3(0.18, 0.20, 0.42), vec3(0.54, 0.44, 0.53)))
    BACKGROUND_ISLAND_LAY_OVER(backgroundIslandMistHeight[1], backgroundIslandMistSheet(
        camera, ray, 1, pc.air.x, sun, vec2(pc.air.w, pc.sunDirection.w), spheres, 1))
    BACKGROUND_ISLAND_LAY_OVER(skyCloudBankHeight[2], backgroundIslandCloudBankOver(
        camera, ray, 2, 0.05, vec3(0.34, 0.32, 0.55), vec3(0.95, 0.71, 0.58)))
    BACKGROUND_ISLAND_LAY_OVER(backgroundIslandMistHeight[2], backgroundIslandMistSheet(
        camera, ray, 2, pc.air.x, sun, vec2(pc.air.w, pc.sunDirection.w), spheres, 1))
#undef BACKGROUND_ISLAND_LAY_OVER
    return air;
}

#endif
