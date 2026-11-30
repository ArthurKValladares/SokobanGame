#include "engine/render/VulkanCloudLightPass.hpp"

#include "engine/render/VulkanDebugUtils.hpp"
#include "engine/render/VulkanMemoryAllocator.hpp"
#include "engine/render/VulkanRenderConstants.hpp"

namespace sokoban {

VulkanCloudLightPass::~VulkanCloudLightPass()
{
    destroy();
}

void VulkanCloudLightPass::create(
    VulkanMemoryAllocator& allocator,
    VkDevice device)
{
    destroy();
    device_ = device;
    allocator_ = &allocator;

    try {
        const VkImageCreateInfo imageInfo {
            .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
            .imageType = VK_IMAGE_TYPE_2D,
            .format = format,
            .extent = {
                .width = size,
                .height = size,
                .depth = 1,
            },
            .mipLevels = 1,
            .arrayLayers = 1,
            .samples = VK_SAMPLE_COUNT_1_BIT,
            .tiling = VK_IMAGE_TILING_OPTIMAL,
            .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                VK_IMAGE_USAGE_SAMPLED_BIT,
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        };
        image_ = vulkanResources::createImage(
            allocator,
            device_,
            imageInfo,
            VK_IMAGE_ASPECT_COLOR_BIT,
            "Cloud light map");

        // Read between texels, and never past the edge: CloudLight.glsl
        // fades the map out before its border, and what lies beyond it
        // must not wrap round to the far side.
        const VkSamplerCreateInfo samplerInfo {
            .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
            .magFilter = VK_FILTER_LINEAR,
            .minFilter = VK_FILTER_LINEAR,
            .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
            .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
            .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
            .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
            .anisotropyEnable = VK_FALSE,
            .compareEnable = VK_FALSE,
            .minLod = 0.0f,
            .maxLod = 0.0f,
        };
        vkCheck(
            vkCreateSampler(device_, &samplerInfo, nullptr, &sampler_),
            "vkCreateSampler cloud light failed");
        vulkanDebug::setObjectName(
            device_, VK_OBJECT_TYPE_SAMPLER, sampler_,
            "Cloud light map sampler");
    } catch (...) {
        destroy();
        throw;
    }
}

void VulkanCloudLightPass::destroy()
{
    if (device_) {
        vulkanResources::destroyImage(*allocator_, device_, image_);
        if (sampler_) {
            vkDestroySampler(device_, sampler_, nullptr);
        }
    }
    image_ = {};
    sampler_ = VK_NULL_HANDLE;
    readable_ = false;
    allocator_ = nullptr;
    device_ = VK_NULL_HANDLE;
}

void VulkanCloudLightPass::record(
    VkCommandBuffer commandBuffer,
    VkPipeline pipeline,
    VkPipelineLayout pipelineLayout,
    VkDescriptorSet descriptorSet,
    bool drawClouds,
    RenderStats& stats)
{
    if (!valid()) {
        return;
    }
    // Last frame's map is not kept: the clear below replaces all of it.
    vulkanResources::transitionImage(
        commandBuffer,
        image_.image,
        vulkanResources::subresourceRange(VK_IMAGE_ASPECT_COLOR_BIT),
        readable_
            ? vulkanResources::ImageState {
                VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            }
            : vulkanResources::ImageState {},
        {
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        });
    ++stats.imageBarriers;

    const VkExtent2D extent { .width = size, .height = size };
    const VkRenderingAttachmentInfo attachment {
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = image_.view,
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        // An open sun far from any cloud, for a frame that draws none.
        .clearValue = { .color = { { 1.0f, 0.0f, 0.0f, 1.0f } } },
    };
    const VkRenderingInfo renderingInfo {
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = { .offset = { 0, 0 }, .extent = extent },
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &attachment,
    };
    vkCmdBeginRendering(commandBuffer, &renderingInfo);
    ++stats.renderPasses;
    if (drawClouds && pipeline && pipelineLayout && descriptorSet) {
        // The shader places a texel by its own coordinate, so the viewport
        // needs no flip to agree with whoever reads the map.
        const VkViewport viewport {
            .x = 0.0f,
            .y = 0.0f,
            .width = static_cast<float>(extent.width),
            .height = static_cast<float>(extent.height),
            .minDepth = 0.0f,
            .maxDepth = 1.0f,
        };
        const VkRect2D scissor { .offset = { 0, 0 }, .extent = extent };
        GpuDrawInstance pushConstants {};
        pushConstants.passData[0] = {
            0.0f,
            0.0f,
            static_cast<float>(extent.width),
            static_cast<float>(extent.height),
        };
        vkCmdBindPipeline(
            commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        ++stats.pipelineBinds;
        vkCmdBindDescriptorSets(
            commandBuffer,
            VK_PIPELINE_BIND_POINT_GRAPHICS,
            pipelineLayout,
            0,
            1,
            &descriptorSet,
            0,
            nullptr);
        vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
        vkCmdSetScissor(commandBuffer, 0, 1, &scissor);
        vkCmdPushConstants(
            commandBuffer,
            pipelineLayout,
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            0,
            sizeof(GpuDrawInstance),
            &pushConstants);
        vkCmdDraw(commandBuffer, 3, 1, 0, 0);
        ++stats.drawCalls;
        stats.vertices += 3;
        ++stats.triangles;
    }
    vkCmdEndRendering(commandBuffer);

    vulkanResources::transitionImage(
        commandBuffer,
        image_.image,
        vulkanResources::subresourceRange(VK_IMAGE_ASPECT_COLOR_BIT),
        {
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        },
        {
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        });
    readable_ = true;
    ++stats.imageBarriers;
}

bool VulkanCloudLightPass::valid() const
{
    return image_.image && image_.view && sampler_;
}

} // namespace sokoban
