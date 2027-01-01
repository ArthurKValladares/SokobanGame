#pragma once

#include <array>
#include <string>
#include <string_view>

namespace sokoban::shaderCatalog {

// Every shader in the project, named exactly once.
//
// Four things need this list, and each used to keep its own copy: CMake
// compiles these sources to SPIR-V, ContentPipeline stages the compiled
// modules into the runtime asset tree, VulkanPipelineFactory loads them, and
// ContentPipelineTests fakes them. Adding a shader to some of those and not
// the others builds clean and validates clean, then fails at launch on the
// first frame that wants the missing module. That is not hypothetical: F2's
// tonemap shader was added to CMake alone and the game died on startup with
// "Failed to open file: ...assets/shaders/tonemap.frag.glsl.spv".
//
// CMakeLists.txt parses the quoted names below at configure time, and
// CMAKE_CONFIGURE_DEPENDS re-runs configure when this file changes. Two rules
// follow from that, and neither is optional:
//
//  * Every name is a plain string literal. A name assembled from pieces, or
//    reached through another constant, is invisible to the parser.
//  * No other quoted shader filename appears in this file, comments
//    included, or CMake will try to compile it. Name them without quotes
//    when you have to mention one.
//
// Adding a shader is one constant and one entry in `sources`. There is no
// third step: `sources` deduces its own size, so there is no declared count
// to keep in step and no way to get that wrong.
//
// That deduction also removed the one genuinely brittle thing about this
// arrangement. CMake used to regex the array's declared size out of the
// C++ - `std::array<std::string_view, 16> sources` - which meant rewrapping
// that line broke the build for reasons having nothing to do with shaders.
// What is left is a match on quoted *.glsl literals, which survives any
// reformatting.
//
// What that trade gives up: CMake can no longer tell that a constant below is
// missing from `sources`. Such a shader gets compiled and then loaded by
// nothing - a wasted build step. The failure this catalog exists to prevent
// is the opposite one, a shader CMake compiles that the runtime never learns
// about, and that is still impossible, because CMake reads its list from
// here.

inline constexpr std::string_view triangleVert = "triangle.vert.glsl";
inline constexpr std::string_view triangleFrag = "triangle.frag.glsl";
inline constexpr std::string_view uiFrag = "ui.frag.glsl";
inline constexpr std::string_view waterFrag = "water.frag.glsl";
inline constexpr std::string_view waterCellsComp = "water_cells.comp.glsl";
inline constexpr std::string_view mirrorEnergyFrag = "mirror_energy.frag.glsl";
inline constexpr std::string_view portalEnergyFrag = "portal_energy.frag.glsl";
inline constexpr std::string_view songAreaFrag = "song_area.frag.glsl";
inline constexpr std::string_view groundSplatFrag = "ground_splat.frag.glsl";
inline constexpr std::string_view groundBodyVert = "ground_body.vert.glsl";
inline constexpr std::string_view groundBodyFrag = "ground_body.frag.glsl";
inline constexpr std::string_view groundChunkVert = "ground_chunk.vert.glsl";
inline constexpr std::string_view groundChunkShadowVert = "ground_chunk_shadow.vert.glsl";
inline constexpr std::string_view groundChunkFrag = "ground_chunk.frag.glsl";
inline constexpr std::string_view shadowVert = "shadow.vert.glsl";
inline constexpr std::string_view modelVert = "model.vert.glsl";
inline constexpr std::string_view modelShadowVert = "model_shadow.vert.glsl";
inline constexpr std::string_view skinnedModelVert = "skinned_model.vert.glsl";
inline constexpr std::string_view skinnedModelShadowVert =
    "skinned_model_shadow.vert.glsl";
inline constexpr std::string_view fullscreenVert = "fullscreen.vert.glsl";
inline constexpr std::string_view ssaoFrag = "ssao.frag.glsl";
inline constexpr std::string_view ssaoCompositeFrag = "ssao_composite.frag.glsl";
inline constexpr std::string_view tonemapFrag = "tonemap.frag.glsl";
inline constexpr std::string_view atmosphereFrag = "atmosphere.frag.glsl";
inline constexpr std::string_view atmosphereCompositeFrag =
    "atmosphere_composite.frag.glsl";
inline constexpr std::string_view bloomExtractFrag = "bloom_extract.frag.glsl";
inline constexpr std::string_view bloomBlurFrag = "bloom_blur.frag.glsl";
inline constexpr std::string_view bloomWideHorizontalFrag = "bloom_wide_horizontal.frag.glsl";
inline constexpr std::string_view bloomWideVerticalFrag = "bloom_wide_vertical.frag.glsl";
inline constexpr std::string_view worldTransitionFrag =
    "world_transition.frag.glsl";
inline constexpr std::string_view skyCloudsFrag = "sky_clouds.frag.glsl";
inline constexpr std::string_view backgroundIslandVert = "background_island.vert.glsl";
inline constexpr std::string_view backgroundIslandFrag = "background_island.frag.glsl";
inline constexpr std::string_view backgroundIslandWaterfallVert =
    "background_island_waterfall.vert.glsl";
inline constexpr std::string_view backgroundIslandWaterfallFrag =
    "background_island_waterfall.frag.glsl";
inline constexpr std::string_view cloudLightMapFrag = "cloud_light_map.frag.glsl";
// The weather, in the order its passes run.
inline constexpr std::string_view weatherGroundFrag = "weather_ground.frag.glsl";
inline constexpr std::string_view weatherAirFrag = "weather_air.frag.glsl";
inline constexpr std::string_view weatherAirSoftenFrag = "weather_air_soften.frag.glsl";
inline constexpr std::string_view weatherParticleVert = "weather_particle.vert.glsl";
inline constexpr std::string_view weatherParticleFrag = "weather_particle.frag.glsl";
inline constexpr std::string_view weatherComposeFrag = "weather_compose.frag.glsl";
inline constexpr std::string_view outlineVert = "outline.vert.glsl";
inline constexpr std::string_view outlineSkinnedVert = "outline_skinned.vert.glsl";
inline constexpr std::string_view outlineBoxVert = "outline_box.vert.glsl";
inline constexpr std::string_view outlineFrag = "outline.frag.glsl";
inline constexpr std::string_view debugLinkFrag = "debug_link.frag.glsl";
inline constexpr std::string_view debugLinkVert = "debug_link.vert.glsl";

inline constexpr auto sources = std::to_array<std::string_view>({
    triangleVert,
    triangleFrag,
    uiFrag,
    waterFrag,
    mirrorEnergyFrag,
    groundSplatFrag,
    groundBodyVert,
    groundBodyFrag,
    shadowVert,
    modelVert,
    modelShadowVert,
    skinnedModelVert,
    skinnedModelShadowVert,
    fullscreenVert,
    ssaoFrag,
    ssaoCompositeFrag,
    tonemapFrag,
    atmosphereFrag,
    atmosphereCompositeFrag,
    bloomExtractFrag,
    bloomBlurFrag,
    bloomWideHorizontalFrag,
    bloomWideVerticalFrag,
    worldTransitionFrag,
    outlineVert,
    outlineSkinnedVert,
    outlineBoxVert,
    outlineFrag,
    debugLinkFrag,
    debugLinkVert,
    portalEnergyFrag,
    songAreaFrag,
    skyCloudsFrag,
    backgroundIslandVert,
    backgroundIslandFrag,
    backgroundIslandWaterfallVert,
    backgroundIslandWaterfallFrag,
    cloudLightMapFrag,
    weatherGroundFrag,
    weatherAirFrag,
    weatherAirSoftenFrag,
    weatherParticleVert,
    weatherParticleFrag,
    weatherComposeFrag,
    groundChunkVert,
    groundChunkShadowVert,
    groundChunkFrag,
    waterCellsComp,
});

// The compiled module's filename. The build writes one SPIR-V blob per source
// under this name, and the runtime only ever reads the staged tree, so this
// is the name that has to match on disk.
[[nodiscard]] inline std::string compiledName(std::string_view source)
{
    return std::string(source) + ".spv";
}

} // namespace sokoban::shaderCatalog
