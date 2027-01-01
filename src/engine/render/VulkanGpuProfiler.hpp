#pragma once

#include "engine/render/FrameTimeTelemetry.hpp"
#include "engine/render/GpuFrameSample.hpp"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <array>
#include <optional>
#include <span>
#include <vector>

namespace sokoban {

enum class VulkanGpuPhase : uint8_t {
    Shadows,
    Scene,
    SceneRaster,
    SceneFaces,
    SceneModels,
    SceneDepthPublish,
    SceneTranslucency,
    SceneParticles,
    SceneMirrorContinuation,
    Ssao,
    SsaoSnapshot,
    SsaoOcclusion,
    SsaoComposite,
    Atmosphere,
    AtmosphereGlobal,
    AtmosphereGlobalIntegration,
    AtmosphereGlobalComposite,
    AtmosphereVolumes,
    Weather,
    Output,
    Count,
};

[[nodiscard]] double vulkanTimestampDeltaMilliseconds(
    uint64_t begin,
    uint64_t end,
    float timestampPeriodNanoseconds,
    uint32_t validBits) noexcept;

// Owns a timestamp query pair for the frame and each profiled phase per
// in-flight frame. Results are read only
// after the renderer's existing frame fence has completed, so profiling does
// not add a CPU/GPU synchronization point.
class VulkanGpuProfiler {
public:
    void create(
        VkDevice device,
        float timestampPeriodNanoseconds,
        uint32_t timestampValidBits,
        uint32_t frameCount);
    void destroy() noexcept;

    VulkanGpuProfiler() = default;
    ~VulkanGpuProfiler();
    VulkanGpuProfiler(const VulkanGpuProfiler&) = delete;
    VulkanGpuProfiler& operator=(const VulkanGpuProfiler&) = delete;

    [[nodiscard]] bool supported() const { return queryPool_ != VK_NULL_HANDLE; }
    void collectCompletedFrame(uint32_t frameIndex);
    void beginFrame(VkCommandBuffer commandBuffer, uint32_t frameIndex) const;
    void endFrame(VkCommandBuffer commandBuffer, uint32_t frameIndex) const;
    void beginPhase(
        VkCommandBuffer commandBuffer,
        uint32_t frameIndex,
        VulkanGpuPhase phase) const;
    void endPhase(
        VkCommandBuffer commandBuffer,
        uint32_t frameIndex,
        VulkanGpuPhase phase) const;
    void markSubmitted(uint32_t frameIndex, uint64_t applicationFrameId = 0);
    // Capture is selected at submission, so enabling it cannot include older
    // in-flight frames. Disabling it preserves samples already in flight.
    void setFrameCaptureEnabled(bool enabled);
    [[nodiscard]] bool hasCapturedFrame(uint32_t frameIndex) const;
    [[nodiscard]] std::span<const GpuFrameSample> completedFrames() const
    {
        return completedFrames_;
    }
    void clearCompletedFrames() { completedFrames_.clear(); }
    [[nodiscard]] uint64_t droppedFrameSamples() const { return droppedFrameSamples_; }
    [[nodiscard]] FrameTimeSummary frameTimeSummary() const;
    [[nodiscard]] std::optional<double> latestFrameMilliseconds() const
    {
        return frameTimeTelemetry_.hasSamples() ? std::optional(frameTimeTelemetry_.latestMilliseconds())
                                                : std::nullopt;
    }
    [[nodiscard]] FrameTimeSummary phaseTimeSummary(
        VulkanGpuPhase phase) const;

private:
    [[nodiscard]] uint32_t firstQuery(uint32_t frameIndex) const;
    [[nodiscard]] uint32_t phaseQuery(
        uint32_t frameIndex,
        VulkanGpuPhase phase) const;
    void retainCompletedFrame(const GpuFrameSample& sample);

    static constexpr uint32_t phaseCount_ =
        static_cast<uint32_t>(VulkanGpuPhase::Count);
    static_assert(phaseCount_ == gpuFramePhaseCount);
    static constexpr uint32_t queriesPerFrame_ = 2 + phaseCount_ * 2;
    static constexpr std::size_t completedFrameCapacity_ = 64;

    VkDevice device_ = VK_NULL_HANDLE;
    VkQueryPool queryPool_ = VK_NULL_HANDLE;
    float timestampPeriodNanoseconds_ = 0.0f;
    uint32_t timestampValidBits_ = 0;
    uint32_t frameCount_ = 0;
    FrameTimeTelemetry frameTimeTelemetry_ {};
    std::array<FrameTimeTelemetry, phaseCount_> phaseTimeTelemetry_ {};
    std::vector<bool> submitted_;
    std::vector<uint64_t> submittedFrameIds_;
    std::vector<bool> capturedFrames_;
    bool frameCaptureEnabled_ = false;
    std::vector<GpuFrameSample> completedFrames_;
    uint64_t droppedFrameSamples_ = 0;
    // Optional passes need not write queries. Their absence must not prevent
    // collecting the frame and every other phase from the same query pool.
    mutable std::vector<uint64_t> recordedPhases_;
};

} // namespace sokoban
