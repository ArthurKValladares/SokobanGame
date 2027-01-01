#include "engine/render/VulkanPipelineFactory.hpp"

#include "engine/render/GltfMesh.hpp"
#include "engine/render/GroundChunkGeometry.hpp"
#include "engine/render/VulkanDebugUtils.hpp"
#include "engine/render/ShaderCatalog.hpp"
#include "engine/render/VulkanPostTargets.hpp"
#include "engine/render/VulkanRenderConstants.hpp"
#include "engine/render/VulkanResourceUtils.hpp"
#include "engine/render/VulkanSceneDescriptors.hpp"
#include "engine/render/VulkanWeatherResources.hpp"
#include "engine/render/WaterCellCachePlan.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <fstream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sokoban {
namespace {

std::vector<char> readFile(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::ate | std::ios::binary);
    if (!file) {
        throw std::runtime_error("Failed to open file: " + path.string());
    }
    const auto size = static_cast<std::size_t>(file.tellg());
    std::vector<char> data(size);
    file.seekg(0);
    file.read(data.data(), static_cast<std::streamsize>(data.size()));
    return data;
}

// Every vertex layout the pipelines bind. A location exists once: the full
// layouts, the outlines and the shadows number what they share alike. At file
// scope because a VkPipelineVertexInputStateCreateInfo holds pointers into
// these, and it outlives the call that builds it.
constexpr VkVertexInputBindingDescription meshBinding {
    .binding = 0,
    .stride = sizeof(MeshVertex),
    .inputRate = VK_VERTEX_INPUT_RATE_VERTEX,
};

constexpr VkVertexInputBindingDescription skinnedBinding {
    .binding = 0,
    .stride = sizeof(GpuSkinnedVertex),
    .inputRate = VK_VERTEX_INPUT_RATE_VERTEX,
};

constexpr VkVertexInputBindingDescription groundChunkBinding {
    .binding = 0,
    .stride = sizeof(GroundChunkVertex),
    .inputRate = VK_VERTEX_INPUT_RATE_VERTEX,
};

constexpr std::array<VkVertexInputAttributeDescription, 5> groundChunkAttributes {
    VkVertexInputAttributeDescription { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(GroundChunkVertex, position) },
    VkVertexInputAttributeDescription { 1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(GroundChunkVertex, normal) },
    VkVertexInputAttributeDescription { 2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(GroundChunkVertex, faceCoord) },
    VkVertexInputAttributeDescription { 3, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(GroundChunkVertex, wallCoverage) },
    VkVertexInputAttributeDescription { 4, 0, VK_FORMAT_R32_UINT, offsetof(GroundChunkVertex, tileSlot) },
};

// Locations 8 and 9 rather than 5 and 6 so that a static mesh and a
// skinned one name the same thing the same way: 5 to 7 are the skinning
// attributes, and a tangent that moved depending on the pipeline would be
// a trap in two vertex shaders instead of a number in one table.
constexpr std::array<VkVertexInputAttributeDescription, 7> meshAttributes {
    VkVertexInputAttributeDescription {
        .location = 0,
        .binding = 0,
        .format = VK_FORMAT_R32G32B32_SFLOAT,
        .offset = offsetof(MeshVertex, position),
    },
    VkVertexInputAttributeDescription {
        .location = 1,
        .binding = 0,
        .format = VK_FORMAT_R32G32B32_SFLOAT,
        .offset = offsetof(MeshVertex, normal),
    },
    VkVertexInputAttributeDescription {
        .location = 2,
        .binding = 0,
        .format = VK_FORMAT_R32G32_SFLOAT,
        .offset = offsetof(MeshVertex, uv),
    },
    // Locations 3 and 4 are retired: they carried a texture index and a
    // material flag word per vertex until F3b put both in the material
    // buffer. The rest keep their numbers because the shadow variants of
    // these shaders read the same layout and only some of its slots.
    VkVertexInputAttributeDescription {
        .location = 8,
        .binding = 0,
        .format = VK_FORMAT_R32G32B32A32_SFLOAT,
        .offset = offsetof(MeshVertex, tangent),
    },
    VkVertexInputAttributeDescription {
        .location = 9,
        .binding = 0,
        .format = VK_FORMAT_R32G32_SFLOAT,
        .offset = offsetof(MeshVertex, uv1),
    },
    VkVertexInputAttributeDescription {
        .location = 10,
        .binding = 0,
        .format = VK_FORMAT_R32_UINT,
        .offset = offsetof(MeshVertex, materialIndex),
    },
    VkVertexInputAttributeDescription {
        .location = 11,
        .binding = 0,
        .format = VK_FORMAT_R32_SFLOAT,
        .offset = offsetof(MeshVertex, groundDebris),
    },
};

constexpr std::array<VkVertexInputAttributeDescription, 9> skinnedAttributes {
    VkVertexInputAttributeDescription { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(GpuSkinnedVertex, position) },
    VkVertexInputAttributeDescription { 1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(GpuSkinnedVertex, normal) },
    VkVertexInputAttributeDescription { 2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(GpuSkinnedVertex, uv) },
    VkVertexInputAttributeDescription { 5, 0, VK_FORMAT_R16G16B16A16_UINT, offsetof(GpuSkinnedVertex, joints) },
    VkVertexInputAttributeDescription { 6, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(GpuSkinnedVertex, weights) },
    VkVertexInputAttributeDescription { 7, 0, VK_FORMAT_R32_UINT, offsetof(GpuSkinnedVertex, attachmentNodeIndex) },
    VkVertexInputAttributeDescription { 8, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(GpuSkinnedVertex, tangent) },
    VkVertexInputAttributeDescription { 9, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(GpuSkinnedVertex, uv1) },
    VkVertexInputAttributeDescription { 10, 0, VK_FORMAT_R32_UINT, offsetof(GpuSkinnedVertex, materialIndex) },
};

// Static shadows need position and the optional debris seed. Skinned shadows
// bind position and the three attributes the skinning needs to compute it.
constexpr std::array meshPositionAttributes { meshAttributes[0], meshAttributes[6] };

constexpr std::array<VkVertexInputAttributeDescription, 4> skinnedPositionAttributes {
    VkVertexInputAttributeDescription { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(GpuSkinnedVertex, position) },
    VkVertexInputAttributeDescription { 5, 0, VK_FORMAT_R16G16B16A16_UINT, offsetof(GpuSkinnedVertex, joints) },
    VkVertexInputAttributeDescription { 6, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(GpuSkinnedVertex, weights) },
    VkVertexInputAttributeDescription { 7, 0, VK_FORMAT_R32_UINT, offsetof(GpuSkinnedVertex, attachmentNodeIndex) },
};

constexpr std::array meshOutlineAttributes {
    meshAttributes[0], meshAttributes[1], meshAttributes[6],
    VkVertexInputAttributeDescription { 12, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(MeshVertex, outlineNormal) },
};
constexpr std::array skinnedOutlineAttributes {
    skinnedAttributes[0], skinnedAttributes[1], skinnedAttributes[3],
    skinnedAttributes[4], skinnedAttributes[5],
    VkVertexInputAttributeDescription { 12, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(GpuSkinnedVertex, outlineNormal) },
};

enum class VertexLayout : uint8_t {
    None,
    Mesh,
    MeshPosition,
    GroundChunk,
    GroundChunkPosition,
    SkinnedMesh,
    SkinnedMeshPosition,
    MeshOutline,
    SkinnedMeshOutline,
};

[[nodiscard]] VkPipelineVertexInputStateCreateInfo vertexInputFor(VertexLayout layout)
{
    const auto describe = [](const VkVertexInputBindingDescription& binding,
                              std::span<const VkVertexInputAttributeDescription> attributes) {
        return VkPipelineVertexInputStateCreateInfo {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
            .vertexBindingDescriptionCount = 1,
            .pVertexBindingDescriptions = &binding,
            .vertexAttributeDescriptionCount = static_cast<uint32_t>(attributes.size()),
            .pVertexAttributeDescriptions = attributes.data(),
        };
    };
    switch (layout) {
    case VertexLayout::Mesh:
        return describe(meshBinding, meshAttributes);
    case VertexLayout::MeshPosition:
        return describe(meshBinding, meshPositionAttributes);
    case VertexLayout::GroundChunk:
        return describe(groundChunkBinding, groundChunkAttributes);
    case VertexLayout::GroundChunkPosition:
        return describe(groundChunkBinding, std::span(groundChunkAttributes).first(1));
    case VertexLayout::SkinnedMesh:
        return describe(skinnedBinding, skinnedAttributes);
    case VertexLayout::SkinnedMeshPosition:
        return describe(skinnedBinding, skinnedPositionAttributes);
    case VertexLayout::MeshOutline:
        return describe(meshBinding, meshOutlineAttributes);
    case VertexLayout::SkinnedMeshOutline:
        return describe(skinnedBinding, skinnedOutlineAttributes);
    case VertexLayout::None:
        break;
    }
    return { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
}

// What a pipeline draws into, which decides several things together because
// they are not independent: the format and sample count, whether it blends,
// what its alpha channel means, and whether the fragment shader is
// specialized to produce that alpha.
//
// The scene target's alpha is not an opacity. It carries the share of each
// pixel's light that came from the ambient term, which is what the SSAO
// composite scales its effect by, so that occlusion stops darkening direct
// sunlight. Opaque scene draws write it; blended scene draws must leave it
// untouched, so a translucent surface inherits the mask of the geometry
// behind it rather than blending garbage over it. Only a draw targeting a
// display image still writes a real alpha.
enum class Target : uint8_t {
    // Draws of the scene, with the depth test.
    SceneBlended,
    SceneOpaque,
    // The game's UI, over a display image.
    Overlay,
    // Depth alone, with no fragment shader.
    ShadowMap,
    // Full-screen passes. Each replaces what it draws over.
    CloudLight,
    AmbientOcclusion,
    PostScene,
    PostSceneMultisampled,
    PostDisplay,
    // The one that does not: fixed-function blending applies scattering and
    // transmittance, source + target * source alpha, directly to the target
    // without first copying it.
    PostSceneOver,
    // The heights the weather lands on.
    WeatherGround,
    // Particles over each other in a layer of their own: premultiplied color
    // and how much of the scene they cover.
    WeatherLayer,
};

struct PipelineDescription {
    RenderPipeline pipeline;
    const char* name;
    std::string_view vertexShader;
    std::string_view fragmentShader;
    Target target = Target::SceneBlended;
    VertexLayout vertices = VertexLayout::None;
    // Drawn as lines while the wireframe view is on.
    bool wireframe = true;
};

namespace shaders = shaderCatalog;

// Shaders are named through the catalog: a wrong catalog name does not
// compile, while a path typed out here is a file-not-found on the first
// launch after the change.
constexpr PipelineDescription descriptions[] {
    { RenderPipeline::Scene, "Scene pipeline",
        shaders::triangleVert, shaders::triangleFrag },
    { RenderPipeline::SceneOpaque, "Scene pipeline (opaque)",
        shaders::triangleVert, shaders::triangleFrag, Target::SceneOpaque },
    { RenderPipeline::GroundSplat, "Ground splat pipeline",
        shaders::triangleVert, shaders::groundSplatFrag },
    { RenderPipeline::GroundSplatOpaque, "Ground splat pipeline (opaque)",
        shaders::triangleVert, shaders::groundSplatFrag, Target::SceneOpaque },
    { RenderPipeline::GroundBody, "Ground body pipeline",
        shaders::groundBodyVert, shaders::groundBodyFrag },
    { RenderPipeline::GroundBodyOpaque, "Ground body pipeline (opaque)",
        shaders::groundBodyVert, shaders::groundBodyFrag, Target::SceneOpaque },
    { RenderPipeline::GroundChunkOpaque, "Ground chunk pipeline (opaque)",
        shaders::groundChunkVert, shaders::groundChunkFrag, Target::SceneOpaque,
        VertexLayout::GroundChunk },
    { RenderPipeline::Water, "Water pipeline",
        shaders::triangleVert, shaders::waterFrag },
    { RenderPipeline::MirrorEnergy, "Mirror energy pipeline",
        shaders::triangleVert, shaders::mirrorEnergyFrag },
    { RenderPipeline::PortalEnergy, "Portal rings and energy beam pipeline",
        shaders::triangleVert, shaders::portalEnergyFrag },
    { RenderPipeline::SongArea, "Bard song area pipeline",
        shaders::triangleVert, shaders::songAreaFrag },
    { RenderPipeline::ModelOpaque, "Model pipeline (opaque)",
        shaders::modelVert, shaders::triangleFrag, Target::SceneOpaque, VertexLayout::Mesh },
    { RenderPipeline::SkinnedModelOpaque, "Skinned model pipeline (opaque)",
        shaders::skinnedModelVert, shaders::triangleFrag, Target::SceneOpaque,
        VertexLayout::SkinnedMesh },
    { RenderPipeline::Model, "Model pipeline",
        shaders::modelVert, shaders::triangleFrag, Target::SceneBlended, VertexLayout::Mesh },
    { RenderPipeline::SkinnedModel, "Skinned model pipeline",
        shaders::skinnedModelVert, shaders::triangleFrag, Target::SceneBlended,
        VertexLayout::SkinnedMesh },
    { RenderPipeline::MirrorEnergyModel, "Mirror energy model pipeline",
        shaders::modelVert, shaders::mirrorEnergyFrag, Target::SceneBlended,
        VertexLayout::Mesh },
    { RenderPipeline::SkinnedMirrorEnergyModel, "Skinned mirror energy model pipeline",
        shaders::skinnedModelVert, shaders::mirrorEnergyFrag, Target::SceneBlended,
        VertexLayout::SkinnedMesh },
    // The sky draws before scene geometry into the same HDR/MSAA target. Its
    // fragment alpha is zero, so SSAO has no ambient surface to shade. The
    // islands draw straight after it, with the same zero alpha. Their
    // waterfalls are blended, and like every blended scene draw they leave the
    // target's alpha as the islands wrote it.
    { RenderPipeline::SkyClouds, "Layered sky clouds pipeline",
        shaders::fullscreenVert, shaders::skyCloudsFrag, Target::SceneOpaque,
        VertexLayout::None, false },
    { RenderPipeline::BackgroundIslands, "Background islands pipeline",
        shaders::backgroundIslandVert, shaders::backgroundIslandFrag, Target::SceneOpaque,
        VertexLayout::Mesh, false },
    { RenderPipeline::BackgroundIslandWaterfalls, "Background island waterfalls pipeline",
        shaders::backgroundIslandWaterfallVert, shaders::backgroundIslandWaterfallFrag,
        Target::SceneBlended, VertexLayout::None, false },
    { RenderPipeline::Outline, "Item outline pipeline",
        shaders::outlineVert, shaders::outlineFrag, Target::SceneBlended,
        VertexLayout::MeshOutline, false },
    { RenderPipeline::OutlineSkinned, "Item skinned outline pipeline",
        shaders::outlineSkinnedVert, shaders::outlineFrag, Target::SceneBlended,
        VertexLayout::SkinnedMeshOutline, false },
    { RenderPipeline::OutlineBox, "Item box outline pipeline",
        shaders::outlineBoxVert, shaders::outlineFrag, Target::SceneBlended,
        VertexLayout::None, false },
    { RenderPipeline::DebugLink, "Dotted item link pipeline",
        shaders::debugLinkVert, shaders::debugLinkFrag, Target::SceneBlended,
        VertexLayout::None, false },
    { RenderPipeline::Shadow, "Directional shadow pipeline",
        shaders::shadowVert, {}, Target::ShadowMap },
    { RenderPipeline::ModelShadow, "Model shadow pipeline",
        shaders::modelShadowVert, {}, Target::ShadowMap, VertexLayout::MeshPosition },
    { RenderPipeline::SkinnedModelShadow, "Skinned model shadow pipeline",
        shaders::skinnedModelShadowVert, {}, Target::ShadowMap,
        VertexLayout::SkinnedMeshPosition },
    { RenderPipeline::GroundChunkShadow, "Ground chunk sun shadow pipeline",
        shaders::groundChunkShadowVert, {}, Target::ShadowMap,
        VertexLayout::GroundChunkPosition },
    // The clouds' openings for the cloud light, drawn before anything that
    // takes the sun.
    { RenderPipeline::CloudLightMap, "Cloud light map pipeline",
        shaders::fullscreenVert, shaders::cloudLightMapFrag, Target::CloudLight },
    { RenderPipeline::Ssao, "SSAO pipeline",
        shaders::fullscreenVert, shaders::ssaoFrag, Target::AmbientOcclusion },
    { RenderPipeline::SsaoComposite, "SSAO composite pipeline",
        shaders::fullscreenVert, shaders::ssaoCompositeFrag, Target::PostScene },
    // Expensive volumetric integration is always single-sample and writes a
    // reduced-resolution scattering/transmittance target. The composite blends
    // that result over the scene in place; its MSAA twin exists only for the
    // overworld mirror continuation.
    { RenderPipeline::Atmosphere, "Volumetric atmosphere pipeline",
        shaders::fullscreenVert, shaders::atmosphereFrag, Target::PostScene },
    { RenderPipeline::AtmosphereComposite, "Volumetric atmosphere composite pipeline",
        shaders::fullscreenVert, shaders::atmosphereCompositeFrag, Target::PostSceneOver },
    { RenderPipeline::AtmosphereCompositeMultisample,
        "Volumetric atmosphere composite pipeline (multisample)",
        shaders::fullscreenVert, shaders::atmosphereCompositeFrag,
        Target::PostSceneMultisampled },
    { RenderPipeline::BloomExtract, "Bloom extract pipeline",
        shaders::fullscreenVert, shaders::bloomExtractFrag, Target::PostScene },
    { RenderPipeline::BloomBlur, "Bloom blur pipeline",
        shaders::fullscreenVert, shaders::bloomBlurFrag, Target::PostScene },
    { RenderPipeline::BloomWideHorizontal, "Bloom wide horizontal pipeline",
        shaders::fullscreenVert, shaders::bloomWideHorizontalFrag, Target::PostScene },
    // The skirt is laid over the core.
    { RenderPipeline::BloomWideVertical, "Bloom wide vertical pipeline",
        shaders::fullscreenVert, shaders::bloomWideVerticalFrag, Target::PostSceneOver },
    { RenderPipeline::WorldTransition, "World transition pipeline",
        shaders::fullscreenVert, shaders::worldTransitionFrag, Target::PostScene },
    { RenderPipeline::WeatherGround, "Weather ground pipeline",
        shaders::fullscreenVert, shaders::weatherGroundFrag, Target::WeatherGround },
    { RenderPipeline::WeatherAir, "Weather air pipeline",
        shaders::fullscreenVert, shaders::weatherAirFrag, Target::PostScene },
    { RenderPipeline::WeatherAirSoften, "Weather air soften pipeline",
        shaders::fullscreenVert, shaders::weatherAirSoftenFrag, Target::PostScene },
    { RenderPipeline::WeatherParticles, "Weather particles pipeline",
        shaders::weatherParticleVert, shaders::weatherParticleFrag, Target::WeatherLayer },
    { RenderPipeline::WeatherCompose, "Weather composite pipeline",
        shaders::fullscreenVert, shaders::weatherComposeFrag, Target::PostScene },
    { RenderPipeline::Tonemap, "Tonemap pipeline",
        shaders::fullscreenVert, shaders::tonemapFrag, Target::PostDisplay },
    // The game's UI has its own fragment path and composites after the
    // tonemap, onto the swapchain or onto the display image the developer
    // workspace publishes. It retains the shared instanced-quad vertex
    // transport without pulling scene lighting into the fragment stage.
    { RenderPipeline::Ui, "UI pipeline",
        shaders::triangleVert, shaders::uiFrag, Target::Overlay },
};

[[nodiscard]] consteval bool describesEveryPipelineInOrder()
{
    if (std::size(descriptions) != static_cast<std::size_t>(RenderPipeline::Count)) {
        return false;
    }
    for (std::size_t index = 0; index < std::size(descriptions); ++index) {
        if (descriptions[index].pipeline != static_cast<RenderPipeline>(index)) {
            return false;
        }
    }
    return true;
}
static_assert(describesEveryPipelineInOrder());

// The shaders of the pipelines being built, each loaded when a pipeline first
// asks for it. They are needed no longer than that.
class ShaderModules {
public:
    ShaderModules(VkDevice device, const std::filesystem::path& assetRoot)
        : device_(device)
        , directory_(assetRoot / "shaders")
    {
    }
    ~ShaderModules()
    {
        for (VkShaderModule module : modules_) {
            vkDestroyShaderModule(device_, module, nullptr);
        }
    }
    ShaderModules(const ShaderModules&) = delete;
    ShaderModules& operator=(const ShaderModules&) = delete;

    [[nodiscard]] VkPipelineShaderStageCreateInfo stage(
        std::string_view name, VkShaderStageFlagBits stage)
    {
        return {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .stage = stage,
            .module = module(name),
            .pName = "main",
        };
    }

private:
    [[nodiscard]] VkShaderModule module(std::string_view name)
    {
        const auto found = std::ranges::find(shaders::sources, name);
        if (found == shaders::sources.end()) {
            throw std::logic_error("Shader is missing from the catalog: " + std::string(name));
        }
        VkShaderModule& module =
            modules_[static_cast<std::size_t>(found - shaders::sources.begin())];
        if (!module) {
            const std::string file = shaders::compiledName(name);
            const std::vector<char> code = readFile(directory_ / file);
            const VkShaderModuleCreateInfo createInfo {
                .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                .codeSize = code.size(),
                .pCode = reinterpret_cast<const uint32_t*>(code.data()),
            };
            vkCheck(vkCreateShaderModule(device_, &createInfo, nullptr, &module),
                "vkCreateShaderModule failed");
            vulkanDebug::setObjectName(device_, VK_OBJECT_TYPE_SHADER_MODULE, module, file);
        }
        return module;
    }

    VkDevice device_;
    std::filesystem::path directory_;
    std::array<VkShaderModule, shaders::sources.size()> modules_ {};
};

[[nodiscard]] VkPipelineColorBlendAttachmentState blendFor(Target target)
{
    constexpr VkColorComponentFlags color = VK_COLOR_COMPONENT_R_BIT |
        VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
    VkPipelineColorBlendAttachmentState blend {
        .blendEnable = VK_FALSE,
        .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA,
        .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        .colorBlendOp = VK_BLEND_OP_ADD,
        .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
        .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        .alphaBlendOp = VK_BLEND_OP_ADD,
        .colorWriteMask = color | VK_COLOR_COMPONENT_A_BIT,
    };
    if (target == Target::SceneBlended) {
        // A blended scene draw uses its alpha and writes none: the destination
        // alpha is the ambient mask of whatever opaque surface it sits in
        // front of, and blending over it would destroy the one channel the
        // SSAO composite reads.
        blend.blendEnable = VK_TRUE;
        blend.colorWriteMask = color;
    } else if (target == Target::Overlay) {
        blend.blendEnable = VK_TRUE;
    } else if (target == Target::PostSceneOver) {
        blend.blendEnable = VK_TRUE;
        blend.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
        blend.dstColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        // Scene alpha carries the ambient-light share used by SSAO. Fogging
        // the scene must not replace or attenuate that semantic channel.
        blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    } else if (target == Target::WeatherLayer) {
        blend.blendEnable = VK_TRUE;
        blend.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
    }
    return blend;
}

[[nodiscard]] VkPipeline createPipeline(
    const PipelineDescription& description,
    const VulkanPipelineFactory::CreateInfo& createInfo,
    VkPipelineLayout layout,
    ShaderModules& modules)
{
    const Target target = description.target;
    const bool scene = target == Target::SceneBlended || target == Target::SceneOpaque;
    const bool shadow = target == Target::ShadowMap;
    // Of geometry, whose state the recorder sets as it draws. A full-screen
    // pass has nothing of the kind to vary.
    const bool geometry = scene || shadow || target == Target::Overlay;
    const VkFormat colorFormat = [&] {
        switch (target) {
        case Target::ShadowMap: return VK_FORMAT_UNDEFINED;
        case Target::CloudLight: return cloudLightMapFormat;
        case Target::AmbientOcclusion: return VulkanPostTargets::ambientOcclusionFormat;
        case Target::WeatherGround: return VulkanWeatherResources::groundMapFormat;
        case Target::Overlay:
        case Target::PostDisplay: return createInfo.colorFormat;
        default: return createInfo.sceneColorFormat;
        }
    }();
    const VkFormat depthFormat = scene ? createInfo.depthFormat
        : shadow ? createInfo.shadowFormat : VK_FORMAT_UNDEFINED;
    const VkSampleCountFlagBits samples = scene || target == Target::PostSceneMultisampled
        ? createInfo.sampleCount : VK_SAMPLE_COUNT_1_BIT;

    // Constant 0 tells the scene shaders to put the ambient mask in alpha.
    // Constant 1 selects the water cache; specializing it off eliminates the
    // lookup branch and buffer reads from the procedural control pipeline. A
    // shader that does not declare a constant is unaffected by it.
    const std::array<VkBool32, 2> specializationValues {
        target == Target::SceneOpaque ? VK_TRUE : VK_FALSE,
        createInfo.waterCellCacheEnabled ? VK_TRUE : VK_FALSE,
    };
    constexpr std::array specializationEntries {
        VkSpecializationMapEntry { 0, 0, sizeof(VkBool32) },
        VkSpecializationMapEntry { 1, sizeof(VkBool32), sizeof(VkBool32) },
    };
    const VkSpecializationInfo specialization {
        .mapEntryCount = static_cast<uint32_t>(specializationEntries.size()),
        .pMapEntries = specializationEntries.data(),
        .dataSize = sizeof(specializationValues),
        .pData = specializationValues.data(),
    };
    std::array<VkPipelineShaderStageCreateInfo, 2> stages {
        modules.stage(description.vertexShader, VK_SHADER_STAGE_VERTEX_BIT),
    };
    if (!shadow) {
        stages[1] = modules.stage(description.fragmentShader, VK_SHADER_STAGE_FRAGMENT_BIT);
        stages[1].pSpecializationInfo = &specialization;
    }

    const VkPipelineVertexInputStateCreateInfo vertexInput = vertexInputFor(description.vertices);
    const VkPipelineInputAssemblyStateCreateInfo inputAssembly {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
    };
    const VkPipelineViewportStateCreateInfo viewportState {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
        .viewportCount = 1,
        .scissorCount = 1,
    };
    const bool lines = createInfo.wireframe && description.wireframe &&
        (scene || target == Target::Overlay);
    const VkPipelineRasterizationStateCreateInfo rasterizer {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .polygonMode = lines ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL,
        .cullMode = VK_CULL_MODE_NONE,
        .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
        .lineWidth = 1.0f,
    };
    const VkPipelineMultisampleStateCreateInfo multisampling {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .rasterizationSamples = samples,
    };
    const VkBool32 hasDepth = depthFormat != VK_FORMAT_UNDEFINED ? VK_TRUE : VK_FALSE;
    const VkPipelineDepthStencilStateCreateInfo depthStencil {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
        .depthTestEnable = hasDepth,
        .depthWriteEnable = hasDepth,
        .depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL,
    };
    const VkPipelineColorBlendAttachmentState blendAttachment = blendFor(target);
    const uint32_t colorAttachments = shadow ? 0U : 1U;
    const VkPipelineColorBlendStateCreateInfo colorBlending {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        .attachmentCount = colorAttachments,
        .pAttachments = &blendAttachment,
    };
    // A full-screen pass has only the first two.
    constexpr std::array dynamicStates {
        VK_DYNAMIC_STATE_VIEWPORT,
        VK_DYNAMIC_STATE_SCISSOR,
        VK_DYNAMIC_STATE_CULL_MODE,
        VK_DYNAMIC_STATE_FRONT_FACE,
        VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY,
        VK_DYNAMIC_STATE_LINE_WIDTH,
        VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE,
        VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE,
        VK_DYNAMIC_STATE_DEPTH_COMPARE_OP,
    };
    const VkPipelineDynamicStateCreateInfo dynamicState {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
        .dynamicStateCount = geometry ? static_cast<uint32_t>(dynamicStates.size()) : 2U,
        .pDynamicStates = dynamicStates.data(),
    };
    const VkPipelineRenderingCreateInfo rendering {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
        .colorAttachmentCount = colorAttachments,
        .pColorAttachmentFormats = &colorFormat,
        .depthAttachmentFormat = depthFormat,
    };
    const VkGraphicsPipelineCreateInfo pipelineInfo {
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .pNext = &rendering,
        .stageCount = shadow ? 1U : 2U,
        .pStages = stages.data(),
        .pVertexInputState = &vertexInput,
        .pInputAssemblyState = &inputAssembly,
        .pViewportState = &viewportState,
        .pRasterizationState = &rasterizer,
        .pMultisampleState = &multisampling,
        .pDepthStencilState = &depthStencil,
        .pColorBlendState = &colorBlending,
        .pDynamicState = &dynamicState,
        .layout = layout,
    };
    VkPipeline result = VK_NULL_HANDLE;
    vkCheck(vkCreateGraphicsPipelines(createInfo.device, createInfo.pipelineCache,
                1, &pipelineInfo, nullptr, &result),
        "vkCreateGraphicsPipelines", description.name);
    vulkanDebug::setObjectName(
        createInfo.device, VK_OBJECT_TYPE_PIPELINE, result, description.name);
    return result;
}

} // namespace

VulkanPipelineFactory::~VulkanPipelineFactory()
{
    destroy();
}

void VulkanPipelineFactory::create(CreateInfo createInfo)
{
    if (!createInfo.descriptorLayouts) {
        throw std::runtime_error(
            "Scene pipelines require scene and texture descriptor layouts");
    }
    destroy();
    createdFrom_ = std::move(createInfo);
    try {
        createLayouts();
        ShaderModules modules { createdFrom_.device, createdFrom_.assetRoot };
        const VkComputePipelineCreateInfo waterCellsInfo {
            .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
            .stage = modules.stage(shaders::waterCellsComp, VK_SHADER_STAGE_COMPUTE_BIT),
            .layout = waterCellsLayout_,
        };
        vkCheck(vkCreateComputePipelines(createdFrom_.device, createdFrom_.pipelineCache, 1,
                    &waterCellsInfo, nullptr, &waterCells_),
            "Water cell cache pipeline creation failed");
        for (const PipelineDescription& description : descriptions) {
            pipelines_[static_cast<std::size_t>(description.pipeline)] =
                createPipeline(description, createdFrom_, layout_, modules);
        }
        created_ = true;
    } catch (...) {
        destroy();
        throw;
    }
}

void VulkanPipelineFactory::createLayouts()
{
    const VkPushConstantRange pushConstantRange {
        .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
        .offset = 0,
        // Sized for the shadow pipelines, which still take a whole
        // GpuDrawInstance this way. Scene pipelines push only a
        // DrawInstanceIndexPushConstants into the front of the same range.
        .size = sizeof(GpuDrawInstance),
    };
    const std::array<VkDescriptorSetLayout, 2> descriptorSetLayouts {
        createdFrom_.descriptorLayouts->scene(),
        createdFrom_.descriptorLayouts->textures(),
    };
    VkPipelineLayoutCreateInfo layoutInfo {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = static_cast<uint32_t>(descriptorSetLayouts.size()),
        .pSetLayouts = descriptorSetLayouts.data(),
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &pushConstantRange,
    };
    vkCheck(vkCreatePipelineLayout(createdFrom_.device, &layoutInfo, nullptr, &layout_),
        "vkCreatePipelineLayout failed");
    vulkanDebug::setObjectName(createdFrom_.device,
        VK_OBJECT_TYPE_PIPELINE_LAYOUT, layout_, "Scene pipeline layout");

    const VkPushConstantRange cachePushConstants {
        .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
        .offset = 0,
        .size = sizeof(WaterCellCachePlan),
    };
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pPushConstantRanges = &cachePushConstants;
    vkCheck(vkCreatePipelineLayout(createdFrom_.device, &layoutInfo, nullptr, &waterCellsLayout_),
        "Water cell cache pipeline layout creation failed");
}

void VulkanPipelineFactory::destroy()
{
    if (const VkDevice device = createdFrom_.device) {
        for (VkPipeline pipeline : pipelines_) {
            vkDestroyPipeline(device, pipeline, nullptr);
        }
        vkDestroyPipeline(device, waterCells_, nullptr);
        vkDestroyPipelineLayout(device, layout_, nullptr);
        vkDestroyPipelineLayout(device, waterCellsLayout_, nullptr);
    }
    pipelines_ = {};
    waterCells_ = VK_NULL_HANDLE;
    layout_ = VK_NULL_HANDLE;
    waterCellsLayout_ = VK_NULL_HANDLE;
    created_ = false;
    // Last: the pipeline layouts built against these are gone by now.
    createdFrom_ = {};
}

} // namespace sokoban
