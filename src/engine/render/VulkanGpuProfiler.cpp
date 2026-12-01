#include "engine/render/VulkanGpuProfiler.hpp"

#include "engine/render/VulkanDebugUtils.hpp"
#include "engine/render/VulkanResourceUtils.hpp"

#include <array>
#include <limits>
#include <stdexcept>
#include <vector>

namespace sokoban {

double vulkanTimestampDeltaMilliseconds(
    uint64_t begin,
    uint64_t end,
    float timestampPeriodNanoseconds,
    uint32_t validBits) noexcept
{
    if (timestampPeriodNanoseconds <= 0.0f || validBits == 0) {
        return 0.0;
    }
    const uint64_t ticks = end >= begin
        ? end - begin
        : validBits >= 64
            ? (std::numeric_limits<uint64_t>::max() - begin) + end + 1U
            : ((uint64_t { 1 } << validBits) - begin) + end;
    return static_cast<double>(ticks) * timestampPeriodNanoseconds / 1'000'000.0;
}

VulkanGpuProfiler::~VulkanGpuProfiler()
{
    destroy();
}

void VulkanGpuProfiler::create(
    VkDevice device,
    float timestampPeriodNanoseconds,
    uint32_t timestampValidBits,
    uint32_t frameCount)
{
    destroy();
    if (!device || timestampPeriodNanoseconds <= 0.0f ||
        timestampValidBits == 0 || frameCount == 0) {
        return;
    }
    const VkQueryPoolCreateInfo createInfo {
        .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
        .queryType = VK_QUERY_TYPE_TIMESTAMP,
        .queryCount = frameCount * queriesPerFrame_,
    };
    VkQueryPool queryPool = VK_NULL_HANDLE;
    const VkResult result = vkCreateQueryPool(device, &createInfo, nullptr, &queryPool);
    if (result == VK_ERROR_FEATURE_NOT_PRESENT) {
        return;
    }
    vkCheck(result, "vkCreateQueryPool timestamp profiler failed");
    device_ = device;
    queryPool_ = queryPool;
    timestampPeriodNanoseconds_ = timestampPeriodNanoseconds;
    timestampValidBits_ = timestampValidBits;
    frameCount_ = frameCount;
    submitted_.assign(frameCount, false);
    submittedFrameIds_.assign(frameCount, 0);
    capturedFrames_.assign(frameCount, false);
    recordedPhases_.assign(frameCount, 0);
    vulkanDebug::setObjectName(
        device_, VK_OBJECT_TYPE_QUERY_POOL, queryPool_, "GPU frame timestamps");
}

void VulkanGpuProfiler::destroy() noexcept
{
    if (device_ && queryPool_) {
        vkDestroyQueryPool(device_, queryPool_, nullptr);
    }
    device_ = VK_NULL_HANDLE;
    queryPool_ = VK_NULL_HANDLE;
    timestampPeriodNanoseconds_ = 0.0f;
    timestampValidBits_ = 0;
    frameCount_ = 0;
    frameTimeTelemetry_.reset();
    for (FrameTimeTelemetry& telemetry : phaseTimeTelemetry_) {
        telemetry.reset();
    }
    submitted_.clear();
    submittedFrameIds_.clear();
    capturedFrames_.clear();
    frameCaptureEnabled_ = false;
    completedFrames_.clear();
    droppedFrameSamples_ = 0;
    recordedPhases_.clear();
}

void VulkanGpuProfiler::collectCompletedFrame(uint32_t frameIndex)
{
    if (!supported() || frameIndex >= frameCount_ || !submitted_[frameIndex]) {
        return;
    }
    struct Timestamp {
        uint64_t value = 0;
        uint64_t available = 0;
    };
    std::array<Timestamp, queriesPerFrame_> timestamps {};
    const VkResult result = vkGetQueryPoolResults(
        device_,
        queryPool_,
        firstQuery(frameIndex),
        static_cast<uint32_t>(timestamps.size()),
        sizeof(timestamps),
        timestamps.data(),
        sizeof(Timestamp),
        VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
    if (result != VK_SUCCESS && result != VK_NOT_READY) {
        vkCheck(result, "vkGetQueryPoolResults timestamp profiler failed");
    }
    GpuFrameSample sample {
        .frameId = submittedFrameIds_[frameIndex],
        .available = timestamps[0].available && timestamps[1].available,
        .executedPhaseMask = recordedPhases_[frameIndex],
    };
    if (sample.available) {
        sample.frameMilliseconds = vulkanTimestampDeltaMilliseconds(
            timestamps[0].value,
            timestamps[1].value,
            timestampPeriodNanoseconds_,
            timestampValidBits_);
        frameTimeTelemetry_.record(sample.frameMilliseconds);
    }
    for (uint32_t phaseIndex = 0;
         phaseIndex < phaseCount_;
         ++phaseIndex) {
        const uint32_t queryIndex = 2 + phaseIndex * 2;
        if ((sample.executedPhaseMask & (uint64_t { 1 } << phaseIndex)) == 0) {
            if (sample.available) {
                phaseTimeTelemetry_[phaseIndex].record(0.0);
            }
            continue;
        }
        if (!timestamps[queryIndex].available ||
            !timestamps[queryIndex + 1].available) {
            continue;
        }
        sample.phaseMilliseconds[phaseIndex] =
            vulkanTimestampDeltaMilliseconds(
                timestamps[queryIndex].value,
                timestamps[queryIndex + 1].value,
                timestampPeriodNanoseconds_,
                timestampValidBits_);
        sample.availablePhaseMask |= uint64_t { 1 } << phaseIndex;
        if (sample.available) {
            phaseTimeTelemetry_[phaseIndex].record(sample.phaseMilliseconds[phaseIndex]);
        }
    }
    // The caller has waited for this slot's fence. Missing queries are a
    // completed, unavailable sample, not a reason to attach a later frame's
    // query results to this ID when the slot is reused.
    if (capturedFrames_[frameIndex]) {
        retainCompletedFrame(sample);
    }
    submitted_[frameIndex] = false;
    capturedFrames_[frameIndex] = false;
}

void VulkanGpuProfiler::beginFrame(
    VkCommandBuffer commandBuffer,
    uint32_t frameIndex) const
{
    if (!supported() || frameIndex >= frameCount_) {
        return;
    }
    recordedPhases_[frameIndex] = 0;
    vkCmdResetQueryPool(
        commandBuffer,
        queryPool_,
        firstQuery(frameIndex),
        queriesPerFrame_);
    vkCmdWriteTimestamp2(
        commandBuffer,
        VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
        queryPool_,
        firstQuery(frameIndex));
}

void VulkanGpuProfiler::beginPhase(
    VkCommandBuffer commandBuffer,
    uint32_t frameIndex,
    VulkanGpuPhase phase) const
{
    if (!supported() || frameIndex >= frameCount_ ||
        phase == VulkanGpuPhase::Count) {
        return;
    }
    vkCmdWriteTimestamp2(
        commandBuffer,
        VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
        queryPool_,
        phaseQuery(frameIndex, phase));
}

void VulkanGpuProfiler::endPhase(
    VkCommandBuffer commandBuffer,
    uint32_t frameIndex,
    VulkanGpuPhase phase) const
{
    if (!supported() || frameIndex >= frameCount_ ||
        phase == VulkanGpuPhase::Count) {
        return;
    }
    static_assert(phaseCount_ <= 64);
    recordedPhases_[frameIndex] |= uint64_t { 1 } << static_cast<uint32_t>(phase);
    vkCmdWriteTimestamp2(
        commandBuffer,
        VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
        queryPool_,
        phaseQuery(frameIndex, phase) + 1);
}

void VulkanGpuProfiler::endFrame(
    VkCommandBuffer commandBuffer,
    uint32_t frameIndex) const
{
    if (!supported() || frameIndex >= frameCount_) {
        return;
    }
    vkCmdWriteTimestamp2(
        commandBuffer,
        VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
        queryPool_,
        firstQuery(frameIndex) + 1);
}

void VulkanGpuProfiler::markSubmitted(uint32_t frameIndex, uint64_t applicationFrameId)
{
    if (supported() && frameIndex < frameCount_) {
        submitted_[frameIndex] = true;
        submittedFrameIds_[frameIndex] = applicationFrameId;
        capturedFrames_[frameIndex] = frameCaptureEnabled_;
    } else if (!supported() && frameCaptureEnabled_) {
        retainCompletedFrame({ .frameId = applicationFrameId });
    }
}

void VulkanGpuProfiler::setFrameCaptureEnabled(bool enabled)
{
    if (enabled && !frameCaptureEnabled_) {
        completedFrames_.reserve(completedFrameCapacity_);
        droppedFrameSamples_ = 0;
    }
    frameCaptureEnabled_ = enabled;
}

bool VulkanGpuProfiler::hasCapturedFrame(uint32_t frameIndex) const
{
    return frameIndex < frameCount_ && submitted_[frameIndex] && capturedFrames_[frameIndex];
}

void VulkanGpuProfiler::retainCompletedFrame(const GpuFrameSample& sample)
{
    if (completedFrames_.size() == completedFrameCapacity_) {
        ++droppedFrameSamples_;
        return;
    }
    completedFrames_.push_back(sample);
}

FrameTimeSummary VulkanGpuProfiler::frameTimeSummary() const
{
    return frameTimeTelemetry_.summary();
}

FrameTimeSummary VulkanGpuProfiler::phaseTimeSummary(
    VulkanGpuPhase phase) const
{
    if (phase == VulkanGpuPhase::Count) {
        return {};
    }
    return phaseTimeTelemetry_[static_cast<uint32_t>(phase)].summary();
}

uint32_t VulkanGpuProfiler::firstQuery(uint32_t frameIndex) const
{
    return frameIndex * queriesPerFrame_;
}

uint32_t VulkanGpuProfiler::phaseQuery(
    uint32_t frameIndex,
    VulkanGpuPhase phase) const
{
    return firstQuery(frameIndex) + 2 +
        static_cast<uint32_t>(phase) * 2;
}

} // namespace sokoban
