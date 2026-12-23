#include "engine/render/VulkanModelResources.hpp"

#include "engine/Log.hpp"
#include "engine/TaskSystem.hpp"
#include "engine/render/TextureSourceLoader.hpp"
#include "engine/render/TextureUploadPlan.hpp"
#include "engine/render/VulkanDebugUtils.hpp"
#include "engine/render/VulkanResourceUtils.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>

namespace sokoban {
namespace {

#ifdef SOKOBAN_ENABLE_TEST_HOOKS
std::atomic_bool denyNextModelResidencyAdmissionForTesting = false;
std::atomic_bool denyModelResidencyAdmissionForTesting = false;
std::atomic_bool denyTextureResidencyAdmissionForTesting = false;
std::atomic<uint64_t> uploadRingCapacityForTesting = 0;
#endif

template <typename PreparedModel>
uint64_t modelPayloadBytes(const PreparedModel& model)
{
    return std::visit([](const auto& prepared) -> uint64_t {
        if constexpr (std::is_same_v<std::decay_t<decltype(prepared)>,
                SkinnedMeshData>) {
            return preparedPayloadBytes(prepared);
        } else {
            return preparedPayloadBytes(prepared.mesh) +
                sizeof(GroundMeshVariants);
        }
    }, model);
}

uint64_t staticModelPreparedEstimate(
    const AssetManifest::Model& definition,
    uint64_t sourcePreparedBytes)
{
    // Across all sixteen masks each side triangle appears eight times and
    // the two bottom triangles sixteen times. Catalog metadata combines index
    // and vertex bytes, so eight source payloads plus eight extra bottoms
    // safely bound the result without opening source data on this thread.
    const bool processGround = isProcessableGroundRockModel(definition);
    const uint64_t multiplier = processGround ? 8 : 1;
    const uint64_t overhead = sizeof(GroundMeshVariants) +
        (processGround ? 48U * sizeof(uint32_t) : 0U);
    if (sourcePreparedBytes >
            (std::numeric_limits<uint64_t>::max() - overhead) /
                multiplier) {
        return std::numeric_limits<uint64_t>::max();
    }
    return sourcePreparedBytes * multiplier + overhead;
}

uint64_t sourceFileBytes(const std::filesystem::path& path)
{
    std::error_code error;
    const std::uintmax_t bytes = std::filesystem::file_size(path, error);
    if (error || bytes > std::numeric_limits<uint64_t>::max()) {
        return 0;
    }
    return static_cast<uint64_t>(bytes);
}

uint64_t combinedSourceBytes(
    uint64_t current,
    const std::filesystem::path& path)
{
    const uint64_t bytes = sourceFileBytes(path);
    if (current > std::numeric_limits<uint64_t>::max() - bytes) {
        return std::numeric_limits<uint64_t>::max();
    }
    return current + bytes;
}

uint64_t modelSourceBytes(
    const std::filesystem::path& assetRoot,
    const AssetManifest::Model& model)
{
    uint64_t bytes = sourceFileBytes(assetRoot / model.path);
    for (const AssetManifest::Model::Attachment& attachment : model.attachments) {
        bytes = combinedSourceBytes(bytes, assetRoot / attachment.path);
    }
    return bytes;
}

uint64_t textureSourceBytes(
    const std::filesystem::path& assetRoot,
    const TextureSourceIdentity& identity,
    bool supportsBc7)
{
    if (supportsBc7) {
        const uint64_t artifactBytes = sourceFileBytes(
            assetRoot / compressedTextureArtifactPath(identity));
        if (artifactBytes != 0) {
            return artifactBytes;
        }
    }
    return std::visit(
        [&assetRoot](const auto& source) -> uint64_t {
            using Source = std::decay_t<decltype(source)>;
            if constexpr (std::is_same_v<Source, ExternalTextureSource>) {
                return sourceFileBytes(assetRoot / source.path);
            } else if constexpr (
                std::is_same_v<Source, GltfBufferViewTextureSource>) {
                return sourceFileBytes(assetRoot / source.document);
            } else {
                return source.uri.size();
            }
        },
        identity.source);
}

bool supportsBc7Textures(VkPhysicalDevice physicalDevice)
{
    for (VkFormat format : {
             VK_FORMAT_BC7_UNORM_BLOCK,
             VK_FORMAT_BC7_SRGB_BLOCK,
         }) {
        VkFormatProperties properties {};
        vkGetPhysicalDeviceFormatProperties(
            physicalDevice, format, &properties);
        if (!textureUploadPlan::supports(
                properties.optimalTilingFeatures,
                textureUploadPlan::compressedSamplingFeatures)) {
            return false;
        }
    }
    return true;
}

} // namespace

// A default Aabb is inverted, so the empty case needs no special handling:
// folding nothing into it leaves it invalid, and folding the first vertex in
// yields exactly that vertex.
Aabb VulkanModelResources::boundsOf(const std::vector<MeshVertex>& vertices)
{
    Aabb bounds;
    for (const MeshVertex& vertex : vertices) {
        bounds = expand(bounds, vertex.position);
    }
    return bounds;
}

Aabb VulkanModelResources::boundsForModel(RenderModel model) const
{
    if (model.isCube() || model.index() >= models_.size()) {
        return {};
    }
    return models_[model.index()].bounds;
}

bool VulkanModelResources::modelReady(RenderModel model) const
{
    if (model.isCube() || model.index() >= models_.size()) {
        return false;
    }
    return models_[model.index()].publication.state() == LoadState::Ready;
}

bool VulkanModelResources::modelUsesGpuSkinning(RenderModel model) const
{
    return !model.isCube() && manifest_ != nullptr &&
        model.index() < models_.size() &&
        manifest_->model(model).geometry == ModelGeometry::Skinned;
}

bool VulkanModelResources::tileReadyForDraw(
    const RenderFrameData::Tile& tile,
    uint32_t frameIndex) const
{
    const bool meshReady = modelReady(tile.model);
    const bool requiresPublishedPose = modelUsesGpuSkinning(tile.model);
    const bool posePublished = !requiresPublishedPose ||
        skinningEntry({
            frameIndex,
            tile.animationInstanceId,
            tile.model.value,
        })->paletteIndex != UINT32_MAX;
    return modelInstanceReadyForDraw(
        meshReady, requiresPublishedPose, posePublished);
}

VulkanModelResources::~VulkanModelResources()
{
    destroy();
}

void VulkanModelResources::create(
    VkPhysicalDevice physicalDevice,
    VulkanMemoryAllocator& allocator,
    VkDevice device,
    VkCommandPool commandPool,
    VkQueue graphicsQueue,
    std::filesystem::path assetRoot,
    const AssetManifest& manifest,
    const RuntimeTextureCatalog& textureCatalog,
    uint32_t textureDescriptorCapacity,
    float maxSamplerAnisotropy,
    AssetLoadingBudget loadingBudget)
{
    destroy();
    scheduler_ = AssetLoadScheduler(loadingBudget);
    if (textureDescriptorCapacity == 0 ||
        textureCatalog.textures().size() > textureDescriptorCapacity ||
        textureCatalog.manifestTextureCount() != manifest.textures().size()) {
        throw std::runtime_error(
            "Runtime texture catalog exceeds the selected descriptor capacity");
    }
    supportsBc7_ = supportsBc7Textures(physicalDevice);
    allocator_ = &allocator;
    // A local now, not a member: create() is the only thing that reads it,
    // and it reads it once, to hand to the uploader.
    const float clampedSamplerAnisotropy = std::max(maxSamplerAnisotropy, 1.0f);
    textureDescriptorCapacity_ = textureDescriptorCapacity;
    device_ = device;
    assetRoot_ = std::move(assetRoot);
    manifest_ = &manifest;
    models_.resize(manifest.models().size());
    animations_.resize(manifest.animations().size());
    textures_.resize(textureDescriptorCapacity_);
    textureDefinitions_.resize(textureDescriptorCapacity_);
    textureSpace_.reset(
        textureDescriptorCapacity_,
        textureCatalog.manifestTextureCount(),
        textureCatalog.discoveredTextureCount());
    if (TextureDescriptorSpace::rangesOverlap(
            textureSpace_.manifestCount(), textureSpace_.discoveredBase())) {
        throw std::runtime_error(
            "Runtime texture catalog leaves no stable manifest descriptor range");
    }
    textureSpace_.reserveActive(textureCatalog.textures().size());
    std::vector<uint32_t> logicalToDescriptor(textureCatalog.textures().size());
    for (uint32_t logicalIndex = 0;
         logicalIndex < textureCatalog.textures().size();
         ++logicalIndex) {
        const uint32_t descriptorIndex = textureCatalog.descriptorIndex(
            logicalIndex, textureDescriptorCapacity_);
        textureDefinitions_[descriptorIndex] =
            textureCatalog.textures()[logicalIndex];
        textures_[descriptorIndex].estimatedPreparedBytes =
            inspectPreparedTextureSourceBytes(
                assetRoot_,
                textureCatalog.textures()[logicalIndex].identity,
                supportsBc7_);
        textures_[descriptorIndex].sourceBytes = textureSourceBytes(
            assetRoot_, textureCatalog.textures()[logicalIndex].identity,
            supportsBc7_);
        textureSpace_.markActive(descriptorIndex);
        logicalToDescriptor[logicalIndex] = descriptorIndex;
    }
    modelTextureDependencies_.resize(models_.size());
    modelMaterialBindings_.resize(models_.size());
    modelMaterialModes_.resize(models_.size());
    for (uint32_t modelIndex = 0; modelIndex < models_.size(); ++modelIndex) {
        models_[modelIndex].sourceBytes = modelSourceBytes(
            assetRoot_, manifest.models()[modelIndex]);
        RuntimeModelTextures mapped = remapRuntimeModelTextures(
            textureCatalog.model(modelIndex), logicalToDescriptor);
        models_[modelIndex].estimatedPreparedBytes = staticModelPreparedEstimate(
            manifest.models()[modelIndex], mapped.preparedBytes);
        modelTextureDependencies_[modelIndex] =
            std::move(mapped.requiredTextures);
        modelMaterialBindings_[modelIndex] =
            std::move(mapped.primitiveMaterials);
        modelMaterialModes_[modelIndex] = mapped.materialMode;
    }
    for (uint32_t animationIndex = 0;
         animationIndex < animations_.size();
         ++animationIndex) {
        animations_[animationIndex].estimatedPreparedBytes =
            textureCatalog.animationPreparedBytes(animationIndex);
        animations_[animationIndex].sourceBytes = sourceFileBytes(
            assetRoot_ / manifest.animations()[animationIndex].path);
    }
    animationController_.configure(manifest.playerIdleAnimation());

    try {
        // The ring comes first and is shared: the texture uploader stages
        // through it and so does the geometry arena. Neither owns it, which is
        // the same reason destroy() below has to take them apart in order.
#ifdef SOKOBAN_ENABLE_TEST_HOOKS
        if (const uint64_t capacity = uploadRingCapacityForTesting.load()) {
            uploadRing_.create(*allocator_, device_, capacity);
        } else
#endif
        {
            uploadRing_.create(*allocator_, device_);
        }
        textureUploader_.create(
            physicalDevice,
            *allocator_,
            device_,
            commandPool,
            graphicsQueue,
            uploadRing_,
            clampedSamplerAnisotropy);
        geometryArena_.create(
            *allocator_, device_, commandPool, graphicsQueue, uploadRing_);
        createSkinningBuffer();
        createModelInstanceBuffer();
        createMaterialBuffer();
        ImageData fallback {
            .width = 1,
            .height = 1,
            .rgba = {
                std::byte { 0xff },
                std::byte { 0xff },
                std::byte { 0xff },
                std::byte { 0xff },
            },
        };
        textureUploader_.createTextureBlocking(
            fallback,
            fallbackTexture_.image,
            fallbackTexture_.sampler,
            {
                .colorSpace = TextureColorSpace::Srgb,
                .wrapU = TextureAddressMode::ClampToEdge,
                .wrapV = TextureAddressMode::ClampToEdge,
                .magFilter = TextureMagnificationFilter::Nearest,
                .minFilter = TextureMinificationFilter::Nearest,
            });
    } catch (...) {
        destroy();
        throw;
    }
}

void VulkanModelResources::destroy()
{
    if (device_) {
        std::vector<VkFence> uploadFences;
        for (const ModelSlot& model : models_) {
            if (model.upload.submitted && model.upload.fence) {
                uploadFences.push_back(model.upload.fence);
            }
        }
        for (const TextureSlot& texture : textures_) {
            if (texture.upload.submitted && texture.upload.fence) {
                uploadFences.push_back(texture.upload.fence);
            }
        }
        if (!uploadFences.empty()) {
            (void)vkWaitForFences(
                device_,
                static_cast<uint32_t>(uploadFences.size()),
                uploadFences.data(),
                VK_TRUE,
                UINT64_MAX);
        }

        // Teardown order is load-bearing, and nothing said so until now. Both
        // asset kinds hold allocations from the *same* geometry arena and the
        // *same* upload ring, so every image, mesh and staging reservation has
        // to be released before either of those is destroyed - and the
        // retirement queues have to be drained here rather than left, because
        // what they hold are allocations from those two as well.
        //
        // This interleaving is why the texture half is not a module with a
        // narrow interface: gathering these lines into a texture store's own
        // destroy() would only move the ordering constraint, not remove it.
        skinnedInstances_ = {};
        for (auto& slot : groundMaskSlots_)
            textureUploader_.destroyTexture(slot.gpu.image, slot.gpu.sampler);
        for (auto texture = textures_.rbegin(); texture != textures_.rend(); ++texture) {
            textureUploader_.destroyTextureUpload(texture->upload);
            textureUploader_.destroyTexture(
                texture->gpu.image, texture->gpu.sampler);
        }
        textureUploader_.destroyTexture(
            fallbackTexture_.image, fallbackTexture_.sampler);
        for (auto model = models_.rbegin(); model != models_.rend(); ++model) {
            geometryArena_.destroyUpload(model->upload);
            destroyMesh(model->gpu);
            destroySkinnedMesh(model->skinnedGpu);
        }
        retiredTextures_.drainAll(
            [this](RetiredTextureResources& retired) {
                textureUploader_.destroyTexture(
                    retired.gpu.image, retired.gpu.sampler);
            });
        retiredModels_.drainAll(
            [this](RetiredModelResources& retired) {
                destroyMesh(retired.gpu);
                destroySkinnedMesh(retired.skinnedGpu);
            });
        destroySkinningBuffer();
        destroyModelInstanceBuffer();
        destroyMaterialBuffer();
        geometryArena_.destroy();
        uploadRing_.destroy();
    }

    models_.clear();
    animations_.clear();
    textures_.clear();
    textureDefinitions_.clear();
    groundMaskSlots_.clear();
    modelTextureDependencies_.clear();
    modelMaterialBindings_.clear();
    modelMaterialModes_.clear();
    materialStorage_.clear();
    materialRanges_.reset(0);
    fallbackTexture_ = {};
    animationController_.clear();
    manifest_ = nullptr;
    assetRoot_.clear();
    textureUploader_.destroy();
    device_ = VK_NULL_HANDLE;
    allocator_ = nullptr;
    supportsBc7_ = false;
    textureDescriptorCapacity_ = 0;
    textureSpace_.clear();
    textureUploadSubmissions_ = 0;
    textureUploadCompletions_ = 0;
    transientAssetPeakBytes_ = 0;
    skinnedPackingPasses_ = 0;
    skinnedPackingAllocations_ = 0;
    skinnedPackingTemporaryBytes_ = 0;
    skinnedPackingPeakBytes_ = 0;
    skinnedUploadBytes_ = 0;
    modelAdmissionDeferrals_ = {};
    textureAdmissionDeferrals_ = {};
    scheduler_.clear();
    visibleRequestStamp_ = 0;
    modelResidency_.reset();
    textureResidency_.reset();
    residencyLadder_.reset();
    droppedDrawInstances_ = 0;
    droppedSkinningInstances_ = 0;
    uploadRingDeferrals_ = 0;
    textureDescriptorsDirty_ = false;
    retirementFrameMask_ = 0;
    activeSkinningFrame_ = UINT32_MAX;
    skinningInstanceCount_ = 0;
}

void VulkanModelResources::requestAssets(
    const RenderAssetRequirements& requirements,
    AssetLoadPriority priority)
{
    if (priority == AssetLoadPriority::Visible) {
        ++visibleRequestStamp_;
    }
    for (uint32_t i = 0; i < models_.size(); ++i) {
        const RenderModel model { i + 1 };
        if (requirements.contains(model)) {
            queueModel(model, priority);
        }
    }
    for (uint32_t i = 0; i < animations_.size(); ++i) {
        const RenderAnimation animation { i + 1 };
        if (requirements.contains(animation)) {
            queueAnimation(animation, priority);
        }
    }
    for (uint32_t i : textureSpace_.active()) {
        if (requirements.contains(RenderTexture { i + 1 })) {
            queueTexture(i, priority);
        }
    }
}

void VulkanModelResources::cancelQueuedPrefetches()
{
    for (const AssetLoadKey key : scheduler_.cancelQueuedPrefetches()) {
        resetCancelledAsset(key);
    }
}

void VulkanModelResources::cancelQueuedBackgroundRequests()
{
    for (const AssetLoadKey key : scheduler_.cancelQueuedBackgroundWork()) {
        resetCancelledAsset(key);
    }
}

bool VulkanModelResources::waitForAssets(const RenderAssetRequirements& requirements)
{
    // The renderer completes submitted frames before entering this blocking
    // path, so evictions can retire immediately.
    retirementFrameMask_ = 0;
    requestAssets(requirements);
    // The final readiness pass cannot see bindings published while draining
    // CPU jobs: those textures are already resident by the time it runs.
    bool descriptorsChanged = false;

    // Let the normal bounded scheduler drain as each completed job is published.
    while (scheduler_.queuedCount() != 0 || scheduler_.activeCount() != 0) {
        startQueuedAssets();
        bool published = false;

        for (uint32_t i = 0; i < animations_.size(); ++i) {
            const RenderAnimation animation { i + 1 };
            if (animations_[i].publication.readyForPublication()) {
                published = publishAnimation(animation, true) || published;
            }
        }
        for (uint32_t i = 0; i < models_.size(); ++i) {
            const RenderModel model { i + 1 };
            if (models_[i].publication.readyForPublication()) {
                published = publishModel(model, true) || published;
            }
        }
        for (uint32_t textureIndex : textureSpace_.active()) {
            if (textures_[textureIndex].publication.readyForPublication()) {
                const bool texturePublished = publishTexture(textureIndex, true);
                descriptorsChanged = texturePublished || descriptorsChanged;
                published = texturePublished || published;
            }
        }
        startQueuedAssets();
        if (!published && scheduler_.activeCount() == 0 &&
            scheduler_.queuedCount() != 0) {
            throw std::runtime_error(
                "Required render assets cannot make progress: queued work is "
                "blocked by retained CPU-ready data that residency admission "
                "cannot publish");
        }
    }
    retireCompletedGeometryUploads(true);

    if (requirements.contains(manifest_->playerModel())) {
        (void)publishAnimation(manifest_->playerIdleAnimation(), true);
    }
    for (uint32_t i = 0; i < animations_.size(); ++i) {
        const RenderAnimation animation { i + 1 };
        if (requirements.contains(animation)) {
            (void)publishAnimation(animation, true);
        }
    }
    for (uint32_t i = 0; i < models_.size(); ++i) {
        const RenderModel model { i + 1 };
        if (requirements.contains(model)) {
            (void)publishModel(model, true);
        }
    }

    descriptorsChanged = std::exchange(textureDescriptorsDirty_, false) ||
        descriptorsChanged;
    const std::vector<bool> textureRequirements = requiredTextures(requirements);
    for (std::size_t i = 0; i < textureRequirements.size(); ++i) {
        if (!textureRequirements[i]) {
            continue;
        }
        const bool wasPublished = textures_[i].gpu.image.view != VK_NULL_HANDLE;
        (void)publishTexture(i, true);
        descriptorsChanged = descriptorsChanged ||
            (!wasPublished && textures_[i].gpu.image.view != VK_NULL_HANDLE) ||
            std::exchange(textureDescriptorsDirty_, false);
    }

    if (!assetsReady(requirements)) {
        throw std::runtime_error("Required render assets did not reach the ready state");
    }
    return descriptorsChanged;
}

VulkanModelResources::PublicationResult VulkanModelResources::publishReadyAssets(
    std::size_t maxPublications,
    uint32_t pendingFrameMask)
{
    return publishReadyAssets(
        PublicationLimits { .maxPublications = maxPublications },
        pendingFrameMask);
}

VulkanModelResources::PublicationResult VulkanModelResources::publishReadyAssets(
    const PublicationLimits& limits,
    uint32_t pendingFrameMask)
{
    const auto started = std::chrono::steady_clock::now();
    retirementFrameMask_ = pendingFrameMask;
    // Release every finished decode before choosing what to start. A result
    // waiting for its turn to publish must not also hold a worker slot, or
    // preparation runs no faster than publication does.
    collectDecodedAssets();
    startQueuedAssets();

    std::size_t publications = 0;
    bool descriptorsChanged = false;
    bool exhausted = limits.maxPublications == 0;
    // Checked only after a publication, so a call always completes the first
    // one it starts however long that takes.
    const auto overBudget = [&](std::chrono::microseconds budget) {
        return publications >= limits.maxPublications ||
            (publications != 0 && budget.count() != 0 &&
                std::chrono::steady_clock::now() - started >= budget);
    };
    // Visible assets first: with several publications a frame, slot order
    // would otherwise let a prefetched model spend the budget the picture on
    // screen is waiting for.
    const auto publishPass = [&](bool visiblePass,
                                 std::chrono::microseconds budget) {
        exhausted = overBudget(budget);
        for (uint32_t i = 0; i < animations_.size() && !exhausted; ++i) {
            AnimationSlot& slot = animations_[i];
            if (requestedByVisibleFrame(slot.lastRequested) != visiblePass ||
                !slot.publication.readyForPublication()) {
                continue;
            }
            if (publishAnimation(RenderAnimation { i + 1 }, false)) {
                ++publications;
                exhausted = overBudget(budget);
            }
        }
        for (uint32_t i = 0; i < models_.size() && !exhausted; ++i) {
            ModelSlot& slot = models_[i];
            if (requestedByVisibleFrame(slot.lastRequested) != visiblePass ||
                !slot.publication.readyForPublication()) {
                continue;
            }
            if (publishModel(RenderModel { i + 1 }, false)) {
                ++publications;
                exhausted = overBudget(budget);
            }
        }
        for (uint32_t i : textureSpace_.active()) {
            if (exhausted) {
                break;
            }
            TextureSlot& slot = textures_[i];
            if (requestedByVisibleFrame(slot.lastRequested) != visiblePass ||
                !slot.publication.readyForPublication()) {
                continue;
            }
            const bool wasPublished = slot.gpu.image.view != VK_NULL_HANDLE;
            if (publishTexture(i, false)) {
                ++publications;
                descriptorsChanged = descriptorsChanged ||
                    (!wasPublished && slot.gpu.image.view != VK_NULL_HANDLE) ||
                    std::exchange(textureDescriptorsDirty_, false);
                exhausted = overBudget(budget);
            }
        }
    };
    publishPass(true, limits.visibleTime);
    publishPass(false, limits.backgroundTime);

    // Publishing released prepared bytes, which may admit more queued work.
    startQueuedAssets();
    const bool evictionChangedDescriptors =
        std::exchange(textureDescriptorsDirty_, false);
    return PublicationResult {
        .publications = publications,
        .descriptorsChanged =
            descriptorsChanged || evictionChangedDescriptors,
    };
}

void VulkanModelResources::collectDecodedAssets()
{
    for (uint32_t i = 0; i < animations_.size(); ++i) {
        AnimationSlot& slot = animations_[i];
        if (!slot.publication.canCollectDecoded(false)) {
            continue;
        }
        const RenderAnimation animation { i + 1 };
        try {
            completeCpuJob({ AssetLoadKind::Animation, i });
            slot.publication.collectDecoded(
                slot.estimatedPreparedBytes,
                "Animation",
                [](const GltfAnimationClip& clip) {
                    return preparedPayloadBytes(clip);
                });
            updateTransientAssetPeak();
        } catch (...) {
            slot.publication.fail(
                assetRoot_ / manifest_->animation(animation).path,
                "animation", "preparation", false);
        }
    }
    for (uint32_t i = 0; i < models_.size(); ++i) {
        if (models_[i].publication.canCollectDecoded(false)) {
            (void)collectDecodedModel(RenderModel { i + 1 }, false);
        }
    }
    for (uint32_t i : textureSpace_.active()) {
        if (textures_[i].publication.canCollectDecoded(false)) {
            (void)collectDecodedTexture(i, false);
        }
    }
}

void VulkanModelResources::retireCompletedUploads()
{
    retireCompletedGeometryUploads(false);
    for (TextureSlot& slot : textures_) {
        if (slot.publication.state() != LoadState::Uploading) {
            continue;
        }

        const VkResult status = vkGetFenceStatus(device_, slot.upload.fence);
        if (status == VK_NOT_READY) {
            continue;
        }
        vkCheck(status, "vkGetFenceStatus texture upload failed");
        textureUploader_.destroyTextureUpload(slot.upload);
        slot.publication.finishUpload();
        ++textureUploadCompletions_;
    }
}

void VulkanModelResources::completeFrame(uint32_t frameIndex)
{
    retiredModels_.completeFrame(frameIndex);
    retiredTextures_.completeFrame(frameIndex);
    destroyCompletedResidencyRetirements();
}

void VulkanModelResources::retireCompletedGeometryUploads(bool wait)
{
    for (ModelSlot& slot : models_) {
        if (slot.publication.state() != LoadState::Uploading ||
            !slot.upload.submitted) {
            continue;
        }
        if (wait) {
            vkCheck(
                vkWaitForFences(device_, 1, &slot.upload.fence, VK_TRUE, UINT64_MAX),
                "vkWaitForFences geometry upload failed");
        }
        if (!geometryArena_.uploadComplete(slot.upload)) {
            continue;
        }
        geometryArena_.destroyUpload(slot.upload);
        slot.publication.finishUpload();
    }
}

void VulkanModelResources::queueModel(
    RenderModel model,
    AssetLoadPriority priority)
{
    ModelSlot& slot = models_[model.index()];
    if (priority == AssetLoadPriority::Visible) {
        slot.lastRequested = visibleRequestStamp_;
    }
    // queue() also accepts an existing queued request so the scheduler can
    // promote a prefetch that has just become visible.
    if (slot.publication.queue()) {
        scheduler_.request({
            AssetLoadKind::Model,
            static_cast<uint32_t>(model.index()),
        }, priority, slot.estimatedPreparedBytes);
    }

    queueModelDependencies(model, priority);
}

void VulkanModelResources::startModel(RenderModel model)
{
    const AssetManifest::Model& definition = manifest_->model(model);
    ModelSlot& slot = models_[model.index()];
    const std::filesystem::path path = assetRoot_ / definition.path;
    GltfMeshLoadOptions options {
        .preserveAspectRatio = definition.preserveAspectRatio,
        .preserveSourceScale = definition.preserveSourceScale,
        .rotateHalfTurn = definition.rotateHalfTurn,
    };
    options.primitiveMaterials = modelMaterialBindings_.at(model.index());
    const ModelGeometry geometry = definition.geometry;
    const std::filesystem::path assetRoot = assetRoot_;
    const std::vector<AssetManifest::Model::Attachment> attachments =
        definition.attachments;
    const bool processGround = isProcessableGroundRockModel(definition);
    slot.publication.startDecoding(taskSystem().enqueue(
        [path, options, geometry, assetRoot, attachments, processGround]() -> PreparedModel {
            if (geometry == ModelGeometry::Skinned) {
                SkinnedMeshData mesh = loadGltfSkinnedMesh(path, options);
                for (const AssetManifest::Model::Attachment& attachment : attachments) {
                    addSkinnedAttachment(
                        mesh,
                        loadGltfMesh(
                            assetRoot / attachment.path,
                            GltfMeshLoadOptions {
                                .preserveSourceScale = true,
                                .rotateHalfTurn = attachment.rotateHalfTurn,
                            }),
                        attachment.node);
                }
                return mesh;
            }
            PreparedStaticModel prepared { .mesh = loadGltfMesh(path, options) };
            if (processGround) {
                prepared.groundVariants = appendGroundMeshVariants(prepared.mesh);
            }
            return prepared;
        }));
}

void VulkanModelResources::queueTexture(
    std::size_t textureIndex,
    AssetLoadPriority priority)
{
    if (textureIndex >= textures_.size() ||
        textureIndex >= textureDefinitions_.size() ||
        !textureDefinitions_[textureIndex]) {
        throw std::runtime_error("Model material references an invalid texture index");
    }
    TextureSlot& slot = textures_[textureIndex];
    if (priority == AssetLoadPriority::Visible) {
        slot.lastRequested = visibleRequestStamp_;
    }
    // queue() also accepts an existing queued request so the scheduler can
    // promote a prefetch that has just become visible.
    if (slot.publication.queue()) {
        scheduler_.request({
            AssetLoadKind::Texture,
            static_cast<uint32_t>(textureIndex),
        }, priority, slot.estimatedPreparedBytes);
    }
}

void VulkanModelResources::startTexture(std::size_t textureIndex)
{
    TextureSlot& slot = textures_[textureIndex];
    if (textureIndex >= textureDefinitions_.size() ||
        !textureDefinitions_[textureIndex]) {
        throw std::logic_error("Started an undefined runtime texture slot");
    }
    const TextureSourceIdentity identity =
        textureDefinitions_[textureIndex]->identity;
    const std::filesystem::path assetRoot = assetRoot_;
    const bool supportsBc7 = supportsBc7_;
    slot.publication.startDecoding(taskSystem().enqueue(
        [assetRoot, identity, supportsBc7] {
            return loadPreparedTextureSource(
                assetRoot, identity, supportsBc7);
        }));
}

std::filesystem::path VulkanModelResources::textureDiagnosticPath(
    std::size_t textureIndex) const
{
    if (textureIndex >= textureDefinitions_.size() ||
        !textureDefinitions_[textureIndex]) {
        return "texture descriptor " + std::to_string(textureIndex);
    }
    const RuntimeTextureDefinition& definition =
        *textureDefinitions_[textureIndex];
    if (const auto* external =
            std::get_if<ExternalTextureSource>(&definition.identity.source)) {
        return assetRoot_ / external->path;
    }
    return std::filesystem::path(definition.label);
}

void VulkanModelResources::queueAnimation(
    RenderAnimation animation,
    AssetLoadPriority priority)
{
    AnimationSlot& slot = animations_[animation.index()];
    if (priority == AssetLoadPriority::Visible) {
        slot.lastRequested = visibleRequestStamp_;
    }
    // queue() also accepts an existing queued request so the scheduler can
    // promote a prefetch that has just become visible.
    if (slot.publication.queue()) {
        scheduler_.request({
            AssetLoadKind::Animation,
            static_cast<uint32_t>(animation.index()),
        }, priority, slot.estimatedPreparedBytes);
    }
}

void VulkanModelResources::startAnimation(RenderAnimation animation)
{
    const AssetManifest::Animation& definition = manifest_->animation(animation);
    AnimationSlot& slot = animations_[animation.index()];
    const std::filesystem::path path = assetRoot_ / definition.path;
    const uint32_t animationIndex =
        animationIndexFromManifestClip(definition.clip);
    slot.publication.startDecoding(taskSystem().enqueue(
        [path, animationIndex] {
            return loadGltfAnimationClip(path, animationIndex);
        }));
}

void VulkanModelResources::queueModelDependencies(
    RenderModel model,
    AssetLoadPriority priority)
{
    for (uint32_t textureIndex :
         modelTextureDependencies_.at(model.index())) {
        queueTexture(textureIndex, priority);
    }
    const AssetManifest::Model& definition = manifest_->model(model);
    if (definition.geometry == ModelGeometry::Skinned) {
        queueAnimation(manifest_->playerIdleAnimation(), priority);
    }
}

void VulkanModelResources::startQueuedAssets()
{
    while (const std::optional<AssetLoadKey> key =
        scheduler_.beginNext(currentPreparedAssetBytes())) {
        try {
            startAsset(*key);
        } catch (...) {
            scheduler_.complete(*key);
            resetCancelledAsset(*key);
            throw;
        }
    }
}

void VulkanModelResources::startAsset(AssetLoadKey key)
{
    switch (key.kind) {
    case AssetLoadKind::Model:
        startModel(RenderModel { key.index + 1 });
        return;
    case AssetLoadKind::Animation:
        startAnimation(RenderAnimation { key.index + 1 });
        return;
    case AssetLoadKind::Texture:
        startTexture(key.index);
        return;
    }
    throw std::logic_error("Unknown queued asset type");
}

void VulkanModelResources::resetCancelledAsset(AssetLoadKey key)
{
    switch (key.kind) {
    case AssetLoadKind::Model:
        if (key.index < models_.size() &&
            models_[key.index].publication.state() == LoadState::Queued) {
            const uint64_t sourceBytes = models_[key.index].sourceBytes;
            const uint64_t estimatedPreparedBytes =
                models_[key.index].estimatedPreparedBytes;
            models_[key.index].publication.cancelQueued();
            models_[key.index] = {};
            models_[key.index].sourceBytes = sourceBytes;
            models_[key.index].estimatedPreparedBytes =
                estimatedPreparedBytes;
        }
        return;
    case AssetLoadKind::Animation:
        if (key.index < animations_.size() &&
            animations_[key.index].publication.state() == LoadState::Queued) {
            const uint64_t sourceBytes = animations_[key.index].sourceBytes;
            const uint64_t estimatedPreparedBytes =
                animations_[key.index].estimatedPreparedBytes;
            animations_[key.index].publication.cancelQueued();
            animations_[key.index] = {};
            animations_[key.index].sourceBytes = sourceBytes;
            animations_[key.index].estimatedPreparedBytes =
                estimatedPreparedBytes;
        }
        return;
    case AssetLoadKind::Texture:
        if (key.index < textures_.size() &&
            textures_[key.index].publication.state() == LoadState::Queued) {
            const uint64_t sourceBytes = textures_[key.index].sourceBytes;
            const uint64_t estimatedPreparedBytes =
                textures_[key.index].estimatedPreparedBytes;
            textures_[key.index].publication.cancelQueued();
            textures_[key.index] = {};
            textures_[key.index].sourceBytes = sourceBytes;
            textures_[key.index].estimatedPreparedBytes =
                estimatedPreparedBytes;
        }
        return;
    }
}

void VulkanModelResources::completeCpuJob(AssetLoadKey key)
{
    scheduler_.complete(key);
}

bool VulkanModelResources::publishModel(RenderModel model, bool wait)
{
    ModelSlot& slot = models_[model.index()];
    const AssetManifest::Model& definition = manifest_->model(model);
    const std::filesystem::path path = assetRoot_ / definition.path;
    if (slot.publication.gate(path, "model", wait) == PublishGate::Stop) {
        return false;
    }
    if (slot.publication.state() == LoadState::Loading) {
        if (!slot.publication.canCollectDecoded(wait)) {
            return false;
        }
        if (!collectDecodedModel(model, wait)) {
            // The failure is recorded on the slot and counts as this call's
            // publication, as it did when collection lived here.
            return true;
        }
    }
    if (slot.publication.state() == LoadState::CpuReady) {
        try {
            PreparedModel& preparedModel = slot.publication.prepared();
            if (std::holds_alternative<PreparedStaticModel>(preparedModel)) {
                const PreparedStaticModel& prepared =
                    std::get<PreparedStaticModel>(preparedModel);
                const MeshData& mesh = prepared.mesh;
                const uint64_t bytes = meshBytes(mesh);
                // Ask the ring before residency: admission may evict, and
                // nothing should be evicted for an upload that cannot start.
                if (!uploadStagingAvailable(
                        bytes, VulkanGeometryArena::stagingAlignment, wait)) {
                    return false;
                }
                if (!makeModelResident(model, bytes)) {
                    recordAdmissionDeferral(
                        slot.admissionDeferral, modelAdmissionDeferrals_);
                    return false;
                }
                resolveAdmissionDeferral(
                    slot.admissionDeferral, modelAdmissionDeferrals_);
                slot.bounds = boundsOf(mesh.vertices);
                slot.materialPolicy = modelMaterialPolicy(mesh.materials);
                slot.materialBase = writeMaterials(mesh.materials);
                slot.materialCount =
                    static_cast<uint32_t>(mesh.materials.size());
                slot.gpu = uploadMesh(mesh, slot.upload);
                slot.groundVariants = prepared.groundVariants;
                if (slot.groundVariants.processed) {
                    slot.gpu.indexCount = slot.groundVariants.ranges[15].indexCount;
                }
                slot.gpuBytes = bytes;
                modelResidency_.addResident(bytes);
            } else {
                SkinnedMeshData& prepared =
                    std::get<SkinnedMeshData>(preparedModel);
                const GpuSkinnedMeshLayout layout =
                    inspectGpuSkinnedMeshLayout(prepared);
                if (layout.vertexCount == 0 || layout.indexCount == 0) {
                    throw std::runtime_error("glTF skinned mesh contains no geometry");
                }
                const uint64_t bytes = layout.uploadBytes();
                if (!uploadStagingAvailable(
                        bytes, VulkanGeometryArena::stagingAlignment, wait)) {
                    return false;
                }
                if (!makeModelResident(model, bytes)) {
                    recordAdmissionDeferral(
                        slot.admissionDeferral, modelAdmissionDeferrals_);
                    return false;
                }
                resolveAdmissionDeferral(
                    slot.admissionDeferral, modelAdmissionDeferrals_);
                // Residency refusal leaves the CpuReady source untouched.
                // Transfer ownership only once publication is admitted.
                slot.skinnedSource = std::make_shared<SkinnedMeshData>(
                    std::move(prepared));
                slot.materialPolicy = modelMaterialPolicy(
                    slot.skinnedSource->materials);
                slot.materialBase = writeMaterials(slot.skinnedSource->materials);
                slot.materialCount = static_cast<uint32_t>(
                    slot.skinnedSource->materials.size());
                const PackedGpuSkinnedMesh packed =
                    packGpuSkinnedMesh(*slot.skinnedSource);
                const uint64_t temporaryBytes = packed.allocatedBytes();
                ++skinnedPackingPasses_;
                skinnedPackingAllocations_ += packed.allocationCount();
                skinnedPackingTemporaryBytes_ += temporaryBytes;
                skinnedPackingPeakBytes_ = std::max(
                    skinnedPackingPeakBytes_, temporaryBytes);
                slot.skinnedGpu = uploadSkinnedMesh(packed, slot.upload);
                skinnedUploadBytes_ += packed.uploadBytes();
                const uint64_t transientBytes = currentTransientAssetBytes();
                transientAssetPeakBytes_ = std::max(
                    transientAssetPeakBytes_,
                    transientBytes >
                            std::numeric_limits<uint64_t>::max() - temporaryBytes
                        ? std::numeric_limits<uint64_t>::max()
                        : transientBytes + temporaryBytes);
                slot.gpuBytes = bytes;
                modelResidency_.addResident(bytes);
            }
            updateTransientAssetPeak();
            slot.publication.beginUpload();
        } catch (...) {
            // This range was never published to a frame and is safe to reuse
            // immediately when Vulkan publication fails.
            materialRanges_.release(slot.materialBase, slot.materialCount);
            slot.materialBase = 0;
            slot.materialCount = 0;
            slot.materialPolicy = {};
            slot.groundVariants = {};
            slot.skinnedSource.reset();
            resolveAdmissionDeferral(
                slot.admissionDeferral, modelAdmissionDeferrals_);
            slot.publication.fail(path, "model", "publication", wait);
        }
        return slot.publication.state() == LoadState::Ready ||
            slot.publication.state() == LoadState::Uploading ||
            slot.publication.state() == LoadState::Failed;
    }
    return false;
}

bool VulkanModelResources::collectDecodedModel(RenderModel model, bool wait)
{
    ModelSlot& slot = models_[model.index()];
    try {
        completeCpuJob({
            AssetLoadKind::Model,
            static_cast<uint32_t>(model.index()),
        });
        slot.publication.collectDecoded(
            slot.estimatedPreparedBytes,
            "Model",
            [](const PreparedModel& prepared) {
                return modelPayloadBytes(prepared);
            });
        updateTransientAssetPeak();
        const PreparedModel& preparedModel = slot.publication.prepared();
        if (std::holds_alternative<SkinnedMeshData>(preparedModel)) {
            const SkinnedMeshData& skinned =
                std::get<SkinnedMeshData>(preparedModel);
            // Not aabbFromMinMax: sorting the pair would repair an
            // inverted box rather than leave it invalid. The loader rejects
            // an empty skinned mesh, so these are already ordered.
            slot.bounds = Aabb {
                skinned.sourceMinimum,
                skinned.sourceMaximum,
            };
        }
        return true;
    } catch (...) {
        resolveAdmissionDeferral(
            slot.admissionDeferral, modelAdmissionDeferrals_);
        slot.publication.fail(
            assetRoot_ / manifest_->model(model).path,
            "model", "publication", wait);
    }
    return false;
}

bool VulkanModelResources::publishTexture(std::size_t textureIndex, bool wait)
{
    TextureSlot& slot = textures_.at(textureIndex);
    const std::filesystem::path path = textureDiagnosticPath(textureIndex);
    if (slot.publication.gate(path, "texture", wait) == PublishGate::Stop) {
        return false;
    }
    if (slot.publication.state() == LoadState::Loading &&
        !slot.publication.canCollectDecoded(wait)) {
        return false;
    }

    if (slot.publication.state() == LoadState::Loading &&
        !collectDecodedTexture(textureIndex, wait)) {
        return true;
    }

    if (slot.publication.state() != LoadState::CpuReady) {
        return false;
    }

    try {
        const PreparedTextureSource& texture = slot.publication.prepared();
        const TextureInterpretation& interpretation =
            textureDefinitions_.at(textureIndex)->identity.interpretation;
        uint64_t bytes = textureBytes(texture, interpretation);
        std::optional<TextureMipResidencyPlan> mipPlan;
        if (const auto* compressed =
                std::get_if<CompressedTextureArtifact>(&texture)) {
            mipPlan = chooseTextureMipResidency(
                *compressed,
                texturePublicationCapacity(textureIndex));
            if (!mipPlan) {
                residencyLadder_.markBlocked(
                    ResidencyLadder::Block::NoMipTailFits);
                recordAdmissionDeferral(
                    slot.admissionDeferral, textureAdmissionDeferrals_);
                return false;
            }
            bytes = mipPlan->residentBytes;
        }
        // Ask the ring before residency: admission may evict, and nothing
        // should be evicted for an upload that cannot start.
        const auto* compressedSource =
            std::get_if<CompressedTextureArtifact>(&texture);
        const uint64_t stagingBytes = compressedSource
            ? VulkanTextureUploader::stagingBytes(
                  *compressedSource, mipPlan->sourceBaseMip)
            : VulkanTextureUploader::stagingBytes(
                  std::get<ImageData>(texture));
        if (!uploadStagingAvailable(
                stagingBytes,
                compressedSource
                    ? VulkanTextureUploader::compressedStagingAlignment
                    : VulkanTextureUploader::imageStagingAlignment,
                wait)) {
            return false;
        }
        if (!makeTextureResident(textureIndex, bytes)) {
            recordAdmissionDeferral(
                slot.admissionDeferral, textureAdmissionDeferrals_);
            return false;
        }
        resolveAdmissionDeferral(
            slot.admissionDeferral, textureAdmissionDeferrals_);
        if (const auto* compressed =
                std::get_if<CompressedTextureArtifact>(&texture)) {
            textureUploader_.beginTextureUpload(
                *compressed,
                mipPlan->sourceBaseMip,
                slot.gpu.image,
                slot.gpu.sampler,
                slot.upload,
                interpretation);
            slot.gpu.width = mipPlan->width;
            slot.gpu.height = mipPlan->height;
            slot.gpu.compressed = true;
            slot.fullQualityBytes = mipPlan->fullQualityBytes;
            slot.sourceMipLevels =
                static_cast<uint32_t>(compressed->mips.size());
            slot.residentBaseMip = mipPlan->sourceBaseMip;
        } else {
            const ImageData& image = std::get<ImageData>(texture);
            textureUploader_.beginTextureUpload(
                image,
                slot.gpu.image,
                slot.gpu.sampler,
                slot.upload,
                interpretation);
            slot.gpu.width = image.width;
            slot.gpu.height = image.height;
            slot.gpu.compressed = false;
            slot.fullQualityBytes = bytes;
            slot.sourceMipLevels = slot.gpu.image.mipLevels;
            slot.residentBaseMip = 0;
        }
        slot.gpuBytes = bytes;
        textureResidency_.addResident(bytes);
        updateTransientAssetPeak();
        slot.publication.beginUpload();
        ++textureUploadSubmissions_;
    } catch (...) {
        if (!slot.upload.submitted) {
            textureUploader_.destroyTextureUpload(slot.upload);
            textureUploader_.destroyTexture(slot.gpu.image, slot.gpu.sampler);
        }
        resolveAdmissionDeferral(
            slot.admissionDeferral, textureAdmissionDeferrals_);
        slot.publication.fail(path, "texture", "publication", wait);
    }
    return true;
}

bool VulkanModelResources::collectDecodedTexture(
    std::size_t textureIndex, bool wait)
{
    TextureSlot& slot = textures_.at(textureIndex);
    try {
        completeCpuJob({
            AssetLoadKind::Texture,
            static_cast<uint32_t>(textureIndex),
        });
        slot.publication.collectDecoded(
            slot.estimatedPreparedBytes,
            "Texture",
            preparedTexturePayloadBytes);
        updateTransientAssetPeak();
        return true;
    } catch (...) {
        if (!slot.upload.submitted) {
            textureUploader_.destroyTextureUpload(slot.upload);
            textureUploader_.destroyTexture(
                slot.gpu.image, slot.gpu.sampler);
        }
        slot.publication.fail(
            textureDiagnosticPath(textureIndex),
            "texture", "preparation", wait);
    }
    return false;
}

bool VulkanModelResources::uploadStagingAvailable(
    uint64_t bytes, uint64_t alignment, bool wait)
{
    if (bytes == 0 || bytes > uploadRing_.capacity() ||
        uploadRing_.canReserve(bytes, alignment)) {
        return true;
    }
    if (wait) {
        // Blocking callers have no later frame to retry on. Every range in
        // the ring belongs to an upload already on the queue, so waiting for
        // those empties it.
        waitForSubmittedUploads();
        return uploadRing_.canReserve(bytes, alignment);
    }
    ++uploadRingDeferrals_;
    return false;
}

void VulkanModelResources::waitForSubmittedUploads()
{
    retireCompletedGeometryUploads(true);
    for (TextureSlot& slot : textures_) {
        if (slot.publication.state() != LoadState::Uploading ||
            !slot.upload.submitted) {
            continue;
        }
        vkCheck(
            vkWaitForFences(device_, 1, &slot.upload.fence, VK_TRUE, UINT64_MAX),
            "vkWaitForFences texture upload failed");
        textureUploader_.destroyTextureUpload(slot.upload);
        slot.publication.finishUpload();
        ++textureUploadCompletions_;
    }
}

uint64_t VulkanModelResources::meshBytes(const MeshData& mesh)
{
    return static_cast<uint64_t>(sizeof(MeshVertex)) * mesh.vertices.size() +
        static_cast<uint64_t>(sizeof(uint32_t)) * mesh.indices.size();
}

uint64_t VulkanModelResources::textureBytes(
    const PreparedTextureSource& texture,
    const TextureInterpretation& interpretation)
{
    if (const auto* compressed =
            std::get_if<CompressedTextureArtifact>(&texture)) {
        return compressed->residentBytes();
    }
    const ImageData& image = std::get<ImageData>(texture);
    const uint64_t base = image.rgba.size();
    switch (interpretation.minFilter) {
    case TextureMinificationFilter::NearestMipmapNearest:
    case TextureMinificationFilter::LinearMipmapNearest:
    case TextureMinificationFilter::NearestMipmapLinear:
    case TextureMinificationFilter::LinearMipmapLinear:
        // A complete mip pyramid converges to four thirds of the base level.
        return base + base / 3U;
    case TextureMinificationFilter::Nearest:
    case TextureMinificationFilter::Linear:
        return base;
    }
    return base;
}

bool VulkanModelResources::makeModelResident(
    RenderModel protectedModel,
    uint64_t requiredBytes)
{
#ifdef SOKOBAN_ENABLE_TEST_HOOKS
    if (denyModelResidencyAdmissionForTesting.load() ||
        denyNextModelResidencyAdmissionForTesting.exchange(false)) {
        return false;
    }
#endif
    return residencyLadder_.admit(
        modelResidency_,
        models_,
        protectedModel.index(),
        requiredBytes,
        scheduler_.budget().modelResidencyBytes,
        visibleRequestStamp_,
        [](const ModelSlot& slot) {
            return slot.publication.state() == LoadState::Ready;
        },
        [this](ModelSlot& slot) { retireModel(slot); },
        [this] { destroyCompletedResidencyRetirements(); });
}

#ifdef SOKOBAN_ENABLE_TEST_HOOKS
void VulkanModelResources::denyNextModelResidencyForTesting()
{
    denyNextModelResidencyAdmissionForTesting.store(true);
}

bool VulkanModelResources::modelResidencyDenialPendingForTesting()
{
    return denyNextModelResidencyAdmissionForTesting.load();
}

void VulkanModelResources::setModelResidencyDeniedForTesting(bool denied)
{
    denyModelResidencyAdmissionForTesting.store(denied);
}

void VulkanModelResources::setTextureResidencyDeniedForTesting(bool denied)
{
    denyTextureResidencyAdmissionForTesting.store(denied);
}

void VulkanModelResources::setUploadRingCapacityForTesting(uint64_t bytes)
{
    uploadRingCapacityForTesting.store(bytes);
}
#endif

bool VulkanModelResources::makeTextureResident(
    std::size_t protectedTexture,
    uint64_t requiredBytes)
{
#ifdef SOKOBAN_ENABLE_TEST_HOOKS
    if (denyTextureResidencyAdmissionForTesting.load()) {
        return false;
    }
#endif
    return residencyLadder_.admit(
        textureResidency_,
        textures_,
        protectedTexture,
        requiredBytes,
        scheduler_.budget().textureResidencyBytes,
        visibleRequestStamp_,
        [](const TextureSlot& slot) {
            return slot.publication.state() == LoadState::Ready;
        },
        [this](TextureSlot& slot) { retireTexture(slot); },
        [this] { destroyCompletedResidencyRetirements(); });
}

uint64_t VulkanModelResources::texturePublicationCapacity(
    std::size_t protectedTexture) const
{
    return evictableCapacity(
        textures_,
        protectedTexture,
        visibleRequestStamp_,
        [](const TextureSlot& slot) {
            return slot.publication.state() == LoadState::Ready;
        },
        textureResidency_,
        scheduler_.budget().textureResidencyBytes);
}

void VulkanModelResources::retireModel(ModelSlot& slot)
{
    const uint64_t sourceBytes = slot.sourceBytes;
    const uint64_t estimatedPreparedBytes = slot.estimatedPreparedBytes;
    modelResidency_.beginRetiring(slot.gpuBytes);
    retiredModels_.retire({
        .gpu = std::exchange(slot.gpu, {}),
        .skinnedGpu = std::exchange(slot.skinnedGpu, {}),
        .materialBase = slot.materialBase,
        .materialCount = slot.materialCount,
        .gpuBytes = slot.gpuBytes,
    }, retirementFrameMask_);
    slot.publication.retireResident();
    slot = {};
    slot.sourceBytes = sourceBytes;
    slot.estimatedPreparedBytes = estimatedPreparedBytes;
    residencyLadder_.countEviction();
}

void VulkanModelResources::retireTexture(TextureSlot& slot)
{
    const uint64_t sourceBytes = slot.sourceBytes;
    const uint64_t estimatedPreparedBytes = slot.estimatedPreparedBytes;
    textureResidency_.beginRetiring(slot.gpuBytes);
    retiredTextures_.retire({
        .gpu = std::exchange(slot.gpu, {}),
        .gpuBytes = slot.gpuBytes,
    }, retirementFrameMask_);
    slot.publication.retireResident();
    slot = {};
    slot.sourceBytes = sourceBytes;
    slot.estimatedPreparedBytes = estimatedPreparedBytes;
    textureDescriptorsDirty_ = true;
    residencyLadder_.countEviction();
}

void VulkanModelResources::destroyCompletedResidencyRetirements()
{
    retiredModels_.drainCompleted(
        [this](RetiredModelResources& retired) {
            destroyMesh(retired.gpu);
            destroySkinnedMesh(retired.skinnedGpu);
            materialRanges_.release(
                retired.materialBase, retired.materialCount);
            modelResidency_.finishRetiring(retired.gpuBytes);
        });
    retiredTextures_.drainCompleted(
        [this](RetiredTextureResources& retired) {
            textureUploader_.destroyTexture(
                retired.gpu.image, retired.gpu.sampler);
            textureResidency_.finishRetiring(retired.gpuBytes);
        });
}

bool VulkanModelResources::publishAnimation(RenderAnimation animation, bool wait)
{
    AnimationSlot& slot = animations_[animation.index()];
    const AssetManifest::Animation& definition = manifest_->animation(animation);
    const std::filesystem::path path = assetRoot_ / definition.path;
    if (slot.publication.gate(path, "animation", wait) ==
        PublishGate::Stop) {
        return false;
    }
    try {
        if (slot.publication.state() == LoadState::Loading) {
            if (!slot.publication.canCollectDecoded(wait)) {
                return false;
            }
            completeCpuJob({
                AssetLoadKind::Animation,
                static_cast<uint32_t>(animation.index()),
            });
            slot.publication.collectDecoded(
                slot.estimatedPreparedBytes,
                "Animation",
                [](const GltfAnimationClip& clip) {
                    return preparedPayloadBytes(clip);
                });
            updateTransientAssetPeak();
        }
        animationController_.setClip(
            animation, std::move(slot.publication.prepared()));
        slot.publication.publishResident();
    } catch (...) {
        slot.publication.fail(path, "animation", "publication", wait);
    }
    return true;
}


std::vector<bool> VulkanModelResources::requiredTextures(
    const RenderAssetRequirements& requirements) const
{
    std::vector<bool> result(textures_.size(), false);
    for (uint32_t i : textureSpace_.active()) {
        result[i] = requirements.contains(RenderTexture { i + 1 });
    }
    for (uint32_t i = 0; i < models_.size(); ++i) {
        const RenderModel model { i + 1 };
        if (!requirements.contains(model)) {
            continue;
        }
        for (uint32_t textureIndex : modelTextureDependencies_[i]) {
            result.at(textureIndex) = true;
        }
    }
    return result;
}

bool VulkanModelResources::assetsReady(
    const RenderAssetRequirements& requirements) const
{
    for (uint32_t i = 0; i < models_.size(); ++i) {
        if (requirements.contains(RenderModel { i + 1 }) &&
            models_[i].publication.state() != LoadState::Ready) {
            return false;
        }
    }
    for (uint32_t i = 0; i < animations_.size(); ++i) {
        if (requirements.contains(RenderAnimation { i + 1 }) &&
            animations_[i].publication.state() != LoadState::Ready) {
            return false;
        }
    }
    const std::vector<bool> textureRequirements = requiredTextures(requirements);
    for (std::size_t i = 0; i < textureRequirements.size(); ++i) {
        if (textureRequirements[i] &&
            textures_[i].publication.state() != LoadState::Uploading &&
            textures_[i].publication.state() != LoadState::Ready) {
            return false;
        }
    }
    return true;
}

void VulkanModelResources::setAnimationPreview(
    RenderModel model,
    const GltfAnimationClip* clip,
    float timeSeconds)
{
    animationController_.setPreview(model, clip, timeSeconds);
}

void VulkanModelResources::updateAnimations(
    const RenderFrameData& frameData,
    uint32_t frameIndex)
{
    if (activeSkinningFrame_ != frameIndex) {
        beginAnimationFrame(frameIndex);
    }
    animationFrameArena_.reset();
    for (const AnimationController::InstanceSkinningRequest& request :
         animationController_.updateInstances(frameData, animationFrameArena_)) {
        if (request.model.isCube() || request.model.index() >= models_.size()) {
            continue;
        }
        ModelSlot& model = models_[request.model.index()];
        if (model.publication.state() != LoadState::Ready ||
            !model.skinnedSource) {
            // The animation data or skinned mesh is still loading. The scene
            // recorder will skip this instance until its pose is published.
            continue;
        }
        const AnimatedMeshKey key {
            frameIndex,
            request.instanceId,
            request.model.value,
        };
        AnimatedMeshEntry* instance = skinningEntry(key);
        if (instance->paletteIndex == UINT32_MAX) {
            if (skinningInstanceCount_ >= maxSkinnedInstancesPerFrame) {
                // Same reasoning as the draw-instance buffer: more skinned
                // actors on screen than the palette holds is content, not a
                // fault. Leave the instance unregistered and drop the entry -
                // the recorder already skips an instance whose pose has not
                // been published, which is exactly the state this leaves it in.
                ++droppedSkinningInstances_;
                continue;
            }
            instance->key = key;
            instance->paletteIndex = skinningInstanceCount_++;
        }
        writeSkinningInstance(
            frameIndex,
            instance->paletteIndex,
            *model.skinnedSource,
            request.skinning);
    }
}

void VulkanModelResources::beginAnimationFrame(uint32_t frameIndex)
{
    if (frameIndex >= gpuSkinningFrameCount) {
        throw std::out_of_range("GPU skinning frame index is out of range");
    }
    skinnedInstances_[frameIndex] = {};
    activeSkinningFrame_ = frameIndex;
    skinningInstanceCount_ = 0;
    drawInstanceCount_ = 0;
}

const VulkanModelResources::AnimatedMeshEntry*
VulkanModelResources::skinningEntry(AnimatedMeshKey key) const
{
    if (key.frameIndex >= gpuSkinningFrameCount) {
        throw std::out_of_range("GPU skinning frame index is out of range");
    }
    const auto& table = skinnedInstances_[key.frameIndex];
    std::size_t index = std::hash<uint64_t> {}(
        key.instanceId ^ (static_cast<uint64_t>(key.modelValue) << 32)) %
        table.size();
    // At most 256 live entries occupy 512 slots, so a probe always terminates.
    while (table[index].paletteIndex != UINT32_MAX &&
           !(table[index].key == key)) {
        index = (index + 1) % table.size();
    }
    return &table[index];
}

VulkanModelResources::AnimatedMeshEntry*
VulkanModelResources::skinningEntry(AnimatedMeshKey key)
{
    return const_cast<AnimatedMeshEntry*>(std::as_const(*this).skinningEntry(key));
}

uint32_t VulkanModelResources::writeDrawInstance(
    uint32_t frameIndex,
    const GpuDrawInstance& instance)
{
    // An invalid frame index or an unmapped buffer is a programming error and
    // stays fatal. Running out of entries is not: that is the board being
    // bigger than the buffer was sized for.
    if (frameIndex >= gpuSkinningFrameCount || !drawInstanceBuffer_.mapped()) {
        throw std::runtime_error("Draw instance buffer is not mapped");
    }
    if (drawInstanceCount_ >= drawInstanceDiscardSlot) {
        ++droppedDrawInstances_;
        return frameIndex * maxDrawInstancesPerFrame + drawInstanceDiscardSlot;
    }
    const uint32_t result = frameIndex * maxDrawInstancesPerFrame +
        drawInstanceCount_++;
    std::memcpy(
        static_cast<std::byte*>(drawInstanceBuffer_.mapped()) +
            static_cast<uint64_t>(result) * sizeof(GpuDrawInstance),
        &instance,
        sizeof(instance));
    return result;
}

uint32_t VulkanModelResources::availableDrawInstances() const noexcept
{
    return drawInstanceCount_ < drawInstanceDiscardSlot
        ? drawInstanceDiscardSlot - drawInstanceCount_
        : 0U;
}

void VulkanModelResources::recordDroppedDrawInstances(uint32_t count) noexcept
{
    droppedDrawInstances_ += count;
}

VulkanModelResources::MeshView VulkanModelResources::meshForTile(
    const RenderFrameData::Tile& tile,
    uint32_t frameIndex) const
{
    const AssetManifest::Model& definition = manifest_->model(tile.model);
    if (definition.geometry == ModelGeometry::Skinned) {
        if (models_[tile.model.index()].publication.state() !=
            LoadState::Ready) {
            throw std::runtime_error("Skinned model was used before it was ready");
        }
        const AnimatedMeshEntry* instance = skinningEntry(
            { frameIndex, tile.animationInstanceId, tile.model.value });
        if (instance->paletteIndex == UINT32_MAX) {
            throw std::runtime_error(
                "Skinned model instance pose was not published (model='" +
                definition.name + "', modelId=" +
                std::to_string(tile.model.value) + ", animationId=" +
                std::to_string(tile.animation.value) + ", instanceId=" +
                std::to_string(tile.animationInstanceId) + ", frame=" +
                std::to_string(frameIndex) + ")");
        }
        const ModelSlot& slot = models_[tile.model.index()];
        if (!slot.skinnedGpu.allocation.valid()) {
            throw std::runtime_error("Skinned model has no GPU geometry");
        }
        return {
            .vertexBuffer = geometryArena_.vertexBuffer(slot.skinnedGpu.allocation),
            .vertexOffset = geometryArena_.vertexOffset(slot.skinnedGpu.allocation),
            .indexBuffer = geometryArena_.indexBuffer(slot.skinnedGpu.allocation),
            .indexOffset = geometryArena_.indexOffset(slot.skinnedGpu.allocation),
            .indexCount = slot.skinnedGpu.indexCount,
            .unprocessedIndexCount = slot.skinnedGpu.indexCount,
            .firstInstance = frameIndex * maxSkinnedInstancesPerFrame +
                instance->paletteIndex,
            .skinned = true,
        };
    }
    const GpuMesh& mesh = gpuMeshForModel(tile.model);
    const GroundMeshVariants& variants = models_[tile.model.index()].groundVariants;
    uint8_t mask = groundAllSides;
    if (variants.processed && tile.groundSideMask != groundAllSides) {
        std::array<bool, 4> validatedNeighbors {};
        for (std::size_t side = 0; side < validatedNeighbors.size(); ++side) {
            const RenderModel neighbor = tile.groundSideNeighbors[side];
            if (!neighbor.isCube() && neighbor.index() < models_.size()) {
                const ModelSlot& neighborSlot = models_[neighbor.index()];
                validatedNeighbors[side] =
                    neighborSlot.publication.state() == LoadState::Ready &&
                    neighborSlot.groundVariants.processed;
            }
        }
        mask = effectiveGroundSideMask(tile.groundSideMask, validatedNeighbors);
    }
    const GroundMeshIndexRange range = variants.processed
        ? variants.ranges[mask]
        : GroundMeshIndexRange { 0, mesh.indexCount };
    return {
        .vertexBuffer = geometryArena_.vertexBuffer(mesh.allocation),
        .vertexOffset = geometryArena_.vertexOffset(mesh.allocation),
        .indexBuffer = geometryArena_.indexBuffer(mesh.allocation),
        .indexOffset = geometryArena_.indexOffset(mesh.allocation) +
            static_cast<VkDeviceSize>(range.firstIndex) * sizeof(uint32_t),
        .indexCount = range.indexCount,
        .unprocessedIndexCount = mesh.indexCount,
        .groundSideMask = mask,
        .groundGeometryVariant = variants.processed,
    };
}

VulkanModelResources::MaterialBinding VulkanModelResources::materialForModel(
    RenderModel model) const
{
    const AssetManifest::Model& definition = manifest_->model(model);
    const uint32_t materialBase = model.index() < models_.size()
        ? models_[model.index()].materialBase
        : 0;
    const ModelMaterialPolicy policy = model.index() < models_.size()
        ? models_[model.index()].materialPolicy
        : ModelMaterialPolicy {};
    return {
        .mode = model.index() < modelMaterialModes_.size()
            ? modelMaterialModes_[model.index()]
            : ModelMaterialMode::Untextured,
        .textureIndex = definition.textureIndex,
        .materialBase = materialBase,
        .policy = policy,
    };
}

bool VulkanModelResources::textureReady(RenderTexture texture) const noexcept
{
    if (texture.isNone() || texture.index() >= textureDefinitions_.size() ||
        !textureDefinitions_[texture.index()]) {
        return false;
    }
    const TextureSlot& slot = textures_[texture.index()];
    const LoadState state = slot.publication.state();
    return (state == LoadState::Uploading || state == LoadState::Ready) &&
        slot.gpu.image.image != VK_NULL_HANDLE &&
        slot.gpu.image.view != VK_NULL_HANDLE && slot.gpu.sampler != VK_NULL_HANDLE;
}

std::vector<VulkanModelResources::TextureView> VulkanModelResources::textures() const
{
    // Every allocated descriptor is initialized. Nonresident manifest entries
    // and reserved future slots both point at the fallback, so the renderer
    // does not need partially-bound descriptor behavior.
    std::vector<TextureView> result;
    result.reserve(textureDescriptorCapacity_);
    for (const TextureSlot& texture : textures_) {
        const TextureResource& resource =
            (texture.publication.state() == LoadState::Uploading ||
                texture.publication.state() == LoadState::Ready)
            ? texture.gpu
            : fallbackTexture_;
        result.push_back({
            .imageView = resource.image.view,
            .sampler = resource.sampler,
        });
    }
    while (result.size() < textureDescriptorCapacity_) {
        result.push_back({
            .imageView = fallbackTexture_.image.view,
            .sampler = fallbackTexture_.sampler,
        });
    }
    for (const auto& slot : groundMaskSlots_) {
        if (slot.mask) result[slot.descriptor->index()] = {slot.gpu.image.view, slot.gpu.sampler};
    }
    return result;
}

uint32_t VulkanModelResources::textureCount() const
{
    return textureDescriptorCapacity_;
}

VulkanModelResources::SkinningBufferView VulkanModelResources::skinningBuffer() const
{
    return skinningBuffer_.view(
        static_cast<VkDeviceSize>(gpuSkinningFrameCount) *
        maxSkinnedInstancesPerFrame * sizeof(GpuSkinningInstance));
}

VulkanModelResources::DrawInstanceBufferView
VulkanModelResources::drawInstanceBuffer() const
{
    return drawInstanceBuffer_.view(
        static_cast<VkDeviceSize>(gpuSkinningFrameCount) *
        maxDrawInstancesPerFrame * sizeof(GpuDrawInstance));
}

VulkanModelResources::MaterialBufferView
VulkanModelResources::materialBuffer() const
{
    return materialBuffer_.view(
        static_cast<VkDeviceSize>(maxModelMaterials) * sizeof(GpuMaterial));
}

VulkanGeometryArena::Statistics VulkanModelResources::geometryStatistics() const noexcept
{
    return geometryArena_.statistics();
}

VulkanModelResources::LoadingStats VulkanModelResources::loadingStats() const
{
    LoadingStats result {
        .totalModels = static_cast<uint32_t>(models_.size()),
        .totalTextures =
            static_cast<uint32_t>(textureSpace_.active().size()),
        .totalAnimations = static_cast<uint32_t>(animations_.size()),
    };
    // An asset the latest visible request named is pending until it can be
    // drawn, which is from the moment its upload is submitted.
    auto countVisible = [this, &result](LoadState state, uint64_t lastRequested) {
        if (state == LoadState::Unrequested ||
            !requestedByVisibleFrame(lastRequested)) {
            return;
        }
        ++result.visibleRequestedAssets;
        result.visiblePendingAssets += state == LoadState::Queued ||
            state == LoadState::Loading || state == LoadState::CpuReady;
    };
    auto countState = [&result](
                          LoadState state,
                          uint32_t& loaded,
                          uint32_t& pending,
                          AssetStageStats& stages) {
        if (state == LoadState::Ready) {
            ++loaded;
            ++result.readyRequestedAssets;
        } else if (state == LoadState::Loading ||
            state == LoadState::Queued ||
            state == LoadState::CpuReady ||
            state == LoadState::Uploading) {
            ++pending;
        } else if (state == LoadState::Failed) {
            ++result.failedAssets;
        }
        switch (state) {
        case LoadState::Queued:
            ++stages.queued;
            break;
        case LoadState::Loading:
            ++stages.decoding;
            break;
        case LoadState::CpuReady:
            ++stages.cpuReady;
            break;
        case LoadState::Uploading:
            ++stages.uploading;
            break;
        case LoadState::Ready:
            ++stages.resident;
            break;
        case LoadState::Failed:
            ++stages.failed;
            break;
        case LoadState::Unrequested:
            break;
        }
    };
    for (const ModelSlot& model : models_) {
        countState(
            model.publication.state(),
            result.loadedModels,
            result.pendingModels,
            result.modelStages);
        result.requestedAssets +=
            model.publication.state() != LoadState::Unrequested;
        countVisible(model.publication.state(), model.lastRequested);
        if (model.publication.state() == LoadState::Queued) {
            result.modelStages.queuedSourceBytes += model.sourceBytes;
        } else if (model.publication.state() == LoadState::Loading) {
            result.modelStages.decodingSourceBytes += model.sourceBytes;
        }
        result.modelStages.cpuReadyBytes += model.publication.preparedBytes();
        if (model.publication.state() == LoadState::Uploading) {
            result.modelStages.uploadInFlightBytes += model.upload.staging.size;
        }
        if (model.publication.state() == LoadState::Uploading ||
            model.publication.state() == LoadState::Ready) {
            result.modelStages.residentBytes += model.gpuBytes;
        }
        if (model.admissionDeferral.since) {
            ++result.modelStages.residencyDeferredAssets;
            result.modelStages.residencyDeferredMicroseconds +=
                deferredMicroseconds(model.admissionDeferral);
        }
    }
    for (uint32_t textureIndex : textureSpace_.active()) {
        const TextureSlot& texture = textures_[textureIndex];
        countState(
            texture.publication.state(),
            result.loadedTextures,
            result.pendingTextures,
            result.textureStages);
        result.requestedAssets +=
            texture.publication.state() != LoadState::Unrequested;
        countVisible(texture.publication.state(), texture.lastRequested);
        if (texture.publication.state() == LoadState::Queued) {
            result.textureStages.queuedSourceBytes += texture.sourceBytes;
        } else if (texture.publication.state() == LoadState::Loading) {
            result.textureStages.decodingSourceBytes += texture.sourceBytes;
        }
        result.textureStages.cpuReadyBytes +=
            texture.publication.preparedBytes();
        if (texture.publication.state() == LoadState::Uploading) {
            ++result.uploadingTextures;
            result.textureStages.uploadInFlightBytes +=
                texture.upload.staging.size;
        }
        if (texture.publication.state() == LoadState::Uploading ||
            texture.publication.state() == LoadState::Ready) {
            result.textureStages.residentBytes += texture.gpuBytes;
        }
        if (texture.admissionDeferral.since) {
            ++result.textureStages.residencyDeferredAssets;
            result.textureStages.residencyDeferredMicroseconds +=
                deferredMicroseconds(texture.admissionDeferral);
        }
        if ((texture.publication.state() == LoadState::Ready ||
                texture.publication.state() == LoadState::Uploading) &&
            texture.sourceMipLevels != 0) {
            result.availableTextureMipLevels += texture.sourceMipLevels;
            result.residentTextureMipLevels +=
                texture.sourceMipLevels - texture.residentBaseMip;
            if (texture.residentBaseMip != 0) {
                ++result.mipDegradedTextures;
                result.mipOmittedBytes +=
                    texture.fullQualityBytes - texture.gpuBytes;
            }
        }
    }
    for (const AnimationSlot& animation : animations_) {
        countState(
            animation.publication.state(),
            result.loadedAnimations,
            result.pendingAnimations,
            result.animationStages);
        result.requestedAssets +=
            animation.publication.state() != LoadState::Unrequested;
        countVisible(animation.publication.state(), animation.lastRequested);
        if (animation.publication.state() == LoadState::Queued) {
            result.animationStages.queuedSourceBytes += animation.sourceBytes;
        } else if (animation.publication.state() == LoadState::Loading) {
            result.animationStages.decodingSourceBytes += animation.sourceBytes;
        }
        result.animationStages.cpuReadyBytes +=
            animation.publication.preparedBytes();
    }
    result.modelStages.residencyDeferrals =
        modelAdmissionDeferrals_.attempts;
    result.modelStages.residencyDeferredMicroseconds +=
        modelAdmissionDeferrals_.resolvedMicroseconds;
    result.textureStages.residencyDeferrals =
        textureAdmissionDeferrals_.attempts;
    result.textureStages.residencyDeferredMicroseconds +=
        textureAdmissionDeferrals_.resolvedMicroseconds;
    result.queuedAssets = static_cast<uint32_t>(scheduler_.queuedCount());
    result.activeCpuJobs = static_cast<uint32_t>(scheduler_.activeCount());
    result.cancelledPrefetches = scheduler_.cancelledPrefetchCount();
    result.preparedAssetBytes = currentPreparedAssetBytes();
    result.activeDecodeReservationBytes =
        scheduler_.activePreparedBytes();
    result.preparedAssetBudgetBytes =
        scheduler_.budget().preparedAssetBytes;
    result.preparedBudgetDeferrals =
        scheduler_.preparedBudgetDeferrals();
    result.oversizedAssetStarts = scheduler_.oversizedAssetStarts();
    result.skinnedPackingPasses = skinnedPackingPasses_;
    result.skinnedPackingAllocations = skinnedPackingAllocations_;
    result.skinnedPackingTemporaryBytes = skinnedPackingTemporaryBytes_;
    result.skinnedPackingPeakBytes = skinnedPackingPeakBytes_;
    result.skinnedUploadBytes = skinnedUploadBytes_;
    result.modelResidencyBytes = modelResidency_.resident();
    result.textureResidencyBytes = textureResidency_.resident();
    result.modelResidencyPeakBytes = modelResidency_.peak();
    result.textureResidencyPeakBytes = textureResidency_.peak();
    result.modelResidencyBudgetBytes = scheduler_.budget().modelResidencyBytes;
    result.textureResidencyBudgetBytes = scheduler_.budget().textureResidencyBytes;
    result.residencyEvictions = residencyLadder_.evictions();
    result.droppedDrawInstances = droppedDrawInstances_;
    result.droppedSkinningInstances = droppedSkinningInstances_;
    result.residencyBudgetBlocks = residencyLadder_.blocks();
    result.residencyOversizedBlocks = residencyLadder_.oversizedBlocks();
    result.residencyMipPlanBlocks = residencyLadder_.mipPlanBlocks();
    result.residencyNoVictimBlocks = residencyLadder_.noVictimBlocks();
    result.retiringModels = static_cast<uint32_t>(retiredModels_.size());
    result.retiringTextures = static_cast<uint32_t>(retiredTextures_.size());
    result.retiringModelBytes = modelResidency_.retiring();
    result.retiringTextureBytes = textureResidency_.retiring();
    result.residencyBudgetBlocked = residencyLadder_.blocked();
    result.uploadRingDeferrals = uploadRingDeferrals_;
    result.textureUploadSubmissions = textureUploadSubmissions_;
    result.textureUploadCompletions = textureUploadCompletions_;
    result.transientAssetBytes = currentTransientAssetBytes();
    result.transientAssetPeakBytes = transientAssetPeakBytes_;
    return result;
}

uint64_t VulkanModelResources::currentTransientAssetBytes() const
{
    uint64_t bytes = 0;
    for (const ModelSlot& model : models_) {
        bytes += model.publication.preparedBytes();
        if (model.upload.staging.valid()) {
            bytes += model.upload.staging.size;
        }
    }
    for (uint32_t textureIndex : textureSpace_.active()) {
        const TextureSlot& texture = textures_[textureIndex];
        bytes += texture.publication.preparedBytes();
        if (texture.upload.staging.valid()) {
            bytes += texture.upload.staging.size;
        }
    }
    for (const AnimationSlot& animation : animations_) {
        bytes += animation.publication.preparedBytes();
    }
    return bytes;
}

uint64_t VulkanModelResources::currentPreparedAssetBytes() const
{
    uint64_t bytes = 0;
    for (const ModelSlot& model : models_) {
        bytes += model.publication.preparedBytes();
    }
    for (uint32_t textureIndex : textureSpace_.active()) {
        bytes += textures_[textureIndex].publication.preparedBytes();
    }
    for (const AnimationSlot& animation : animations_) {
        bytes += animation.publication.preparedBytes();
    }
    return bytes;
}

void VulkanModelResources::updateTransientAssetPeak()
{
    transientAssetPeakBytes_ = std::max(
        transientAssetPeakBytes_, currentTransientAssetBytes());
}

void VulkanModelResources::recordAdmissionDeferral(
    AdmissionDeferral& deferral,
    AdmissionDeferralTotals& totals)
{
    ++totals.attempts;
    if (!deferral.since) {
        deferral.since = std::chrono::steady_clock::now();
    }
}

void VulkanModelResources::resolveAdmissionDeferral(
    AdmissionDeferral& deferral,
    AdmissionDeferralTotals& totals)
{
    if (!deferral.since) {
        return;
    }
    totals.resolvedMicroseconds += deferredMicroseconds(deferral);
    deferral.since.reset();
}

uint64_t VulkanModelResources::deferredMicroseconds(
    const AdmissionDeferral& deferral)
{
    if (!deferral.since) {
        return 0;
    }
    const auto elapsed = std::chrono::steady_clock::now() - *deferral.since;
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count());
}

VulkanModelResources::GpuMesh VulkanModelResources::uploadMesh(
    const MeshData& mesh,
    VulkanGeometryArena::Upload& upload)
{
    if (mesh.vertices.empty() || mesh.indices.empty()) {
        throw std::runtime_error("glTF mesh contains no geometry");
    }

    const VkDeviceSize vertexBytes = sizeof(MeshVertex) * mesh.vertices.size();
    const VkDeviceSize indexBytes = sizeof(uint32_t) * mesh.indices.size();
    GpuMesh result;
    result.allocation = geometryArena_.allocate(vertexBytes, indexBytes);
    try {
        upload = geometryArena_.beginUpload(result.allocation, mesh);
        result.indexCount = static_cast<uint32_t>(mesh.indices.size());
        return result;
    } catch (...) {
        geometryArena_.release(result.allocation);
        throw;
    }
}

VulkanModelResources::GpuSkinnedMesh VulkanModelResources::uploadSkinnedMesh(
    const PackedGpuSkinnedMesh& mesh,
    VulkanGeometryArena::Upload& upload)
{
    if (mesh.vertices.empty() || mesh.indices.empty()) {
        throw std::runtime_error("glTF skinned mesh contains no geometry");
    }
    const VkDeviceSize vertexBytes =
        sizeof(GpuSkinnedVertex) * mesh.vertices.size();
    const VkDeviceSize indexBytes = sizeof(uint32_t) * mesh.indices.size();
    GpuSkinnedMesh result;
    result.allocation = geometryArena_.allocate(vertexBytes, indexBytes);
    try {
        upload = geometryArena_.beginUpload(
            result.allocation,
            mesh.vertices.data(),
            vertexBytes,
            mesh.indices.data(),
            indexBytes);
        result.indexCount = static_cast<uint32_t>(mesh.indices.size());
        return result;
    } catch (...) {
        geometryArena_.release(result.allocation);
        throw;
    }
}

void VulkanModelResources::createSkinningBuffer()
{
    const VkDeviceSize size = static_cast<VkDeviceSize>(gpuSkinningFrameCount) *
        maxSkinnedInstancesPerFrame * sizeof(GpuSkinningInstance);
    try {
        skinningBuffer_.create(
            *allocator_,
            size,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            "GPU skinning palette");
        std::memset(skinningBuffer_.mapped(), 0, static_cast<std::size_t>(size));
    } catch (...) {
        destroySkinningBuffer();
        throw;
    }
}

void VulkanModelResources::destroySkinningBuffer()
{
    skinningBuffer_.destroy(allocator_);
}

void VulkanModelResources::createModelInstanceBuffer()
{
    const VkDeviceSize size = static_cast<VkDeviceSize>(gpuSkinningFrameCount) *
        maxDrawInstancesPerFrame * sizeof(GpuDrawInstance);
    try {
        drawInstanceBuffer_.create(
            *allocator_,
            size,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            "Static model instances");
        std::memset(
            drawInstanceBuffer_.mapped(), 0, static_cast<std::size_t>(size));
    } catch (...) {
        destroyModelInstanceBuffer();
        throw;
    }
}

void VulkanModelResources::destroyModelInstanceBuffer()
{
    drawInstanceBuffer_.destroy(allocator_);
}

void VulkanModelResources::createMaterialBuffer()
{
    const VkDeviceSize size =
        static_cast<VkDeviceSize>(maxModelMaterials) * sizeof(GpuMaterial);
    try {
        materialBuffer_.create(
            *allocator_, size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            "Model materials");
        // Entry zero is the material a draw lands on when nothing has been
        // published for it yet, so it has to read as an untextured white
        // surface rather than as whatever the allocation happened to hold.
        // Reserving it with the allocator is what keeps the first model to
        // publish from being handed base zero and overwriting it.
        const GpuMaterial fallback {};
        for (uint32_t index = 0; index < maxModelMaterials; ++index) {
            std::memcpy(
                static_cast<std::byte*>(materialBuffer_.mapped()) +
                    static_cast<std::size_t>(index) * sizeof(GpuMaterial),
                &fallback,
                sizeof(GpuMaterial));
        }
        materialRanges_.reset(1);
        materialStorage_.assign(materialRanges_.highWaterMark(), fallback);
    } catch (...) {
        destroyMaterialBuffer();
        throw;
    }
}

void VulkanModelResources::destroyMaterialBuffer()
{
    materialBuffer_.destroy(allocator_);
}

uint32_t VulkanModelResources::writeMaterials(
    const std::vector<MeshMaterial>& materials)
{
    if (materials.empty()) {
        return 0;
    }
    if (!materialBuffer_.mapped()) {
        throw std::runtime_error("Material buffer is not mapped");
    }

    const std::optional<uint32_t> allocated = materialRanges_.allocate(
        static_cast<uint32_t>(materials.size()), maxModelMaterials);
    if (!allocated) {
        throw std::runtime_error(
            "Material buffer is exhausted; raise maxModelMaterials");
    }
    const std::size_t base = *allocated;
    materialStorage_.resize(materialRanges_.highWaterMark());
    for (std::size_t index = 0; index < materials.size(); ++index) {
        materialStorage_[base + index] = gpuMaterialFrom(materials[index]);
    }
    std::memcpy(
        static_cast<std::byte*>(materialBuffer_.mapped()) +
            base * sizeof(GpuMaterial),
        materialStorage_.data() + base,
        materials.size() * sizeof(GpuMaterial));
    return static_cast<uint32_t>(base);
}

void VulkanModelResources::writeSkinningInstance(
    uint32_t frameIndex,
    uint32_t instanceSlot,
    const SkinnedMeshData& mesh,
    const AnimationController::SkinningRequest& request)
{
    if (!skinningBuffer_.mapped() || instanceSlot >= maxSkinnedInstancesPerFrame ||
        request.toClip == nullptr) {
        throw std::runtime_error("GPU skinning palette write is invalid");
    }
    // The pose is copied into the mapped buffer before the next one is made.
    skinPoseArena_.reset();
    const SkinnedPoseMatrices pose = request.blended()
        ? sampleGltfSkinPoseBlended(
            mesh,
            *request.fromClip,
            request.fromTimeSeconds,
            *request.toClip,
            request.toTimeSeconds,
            request.blend,
            request.fromPlaybackMode,
            request.toPlaybackMode,
            &skinPoseArena_)
        : sampleGltfSkinPose(
            mesh,
            *request.toClip,
            request.toTimeSeconds,
            request.toPlaybackMode,
            &skinPoseArena_);
    const GpuSkinningInstance instance = makeGpuSkinningInstance(mesh, pose);
    const uint64_t linearIndex =
        static_cast<uint64_t>(frameIndex) * maxSkinnedInstancesPerFrame + instanceSlot;
    std::memcpy(
        static_cast<std::byte*>(skinningBuffer_.mapped()) +
            linearIndex * sizeof(GpuSkinningInstance),
        &instance,
        sizeof(instance));
}

// The image, its view and its sampler, from a plan naming only what the two
// upload paths disagree about.
//
// This was forty-five near-identical lines in each of the two
// beginTextureUpload overloads. The sampler block in particular was verbatim
// in both apart from one comment and the anisotropy condition - the kind of
// duplicate that stays correct right up until someone changes one copy.
bool VulkanModelResources::syncManifestTextures()
{
    if (manifest_ == nullptr ||
        textureSpace_.manifestCount() >= manifest_->textures().size()) {
        return false;
    }
    const uint32_t wanted =
        static_cast<uint32_t>(manifest_->textures().size());
    if (!textureSpace_.manifestCanHold(wanted)) {
        throw std::runtime_error(
            "Runtime manifest requires " +
            std::to_string(manifest_->textures().size()) +
            " stable low texture descriptors, but discovered glTF textures "
            "begin at descriptor " +
            std::to_string(textureSpace_.discoveredBase()));
    }
    for (uint32_t index = textureSpace_.manifestCount(); index < wanted;
         ++index) {
        textureDefinitions_[index] = runtimeTextureDefinitionFor(
            manifest_->textures()[index]);
        textures_[index].estimatedPreparedBytes =
            inspectPreparedTextureSourceBytes(
                assetRoot_,
                textureDefinitions_[index]->identity,
                supportsBc7_);
        textures_[index].sourceBytes = textureSourceBytes(
            assetRoot_, textureDefinitions_[index]->identity, supportsBc7_);
    }
    textureSpace_.growManifestRange(wanted);
    return true;
}

RenderTexture VulkanModelResources::registerOptionalTexture(const AssetManifest::Texture& texture)
{
    const uint64_t sourceBytes = sourceFileBytes(assetRoot_ / texture.path);
    if (sourceBytes == 0) {
        return noTexture;
    }
    auto definition = runtimeTextureDefinitionFor(texture);
    definition.manifestOwned = false;
    uint64_t estimatedPreparedBytes = 0;
    try {
        estimatedPreparedBytes = inspectPreparedTextureSourceBytes(
            assetRoot_, definition.identity, supportsBc7_);
    } catch (const std::runtime_error& error) {
        log::warning(log::Category::Assets)
            << "Skipping optional " << definition.label << ": " << error.what();
        return noTexture;
    }
    const auto index = textureSpace_.claimDiscoveredSlot();
    if (!index) return noTexture;
    textureDefinitions_[*index] = std::move(definition);
    auto& slot = textures_[*index];
    slot.sourceBytes = sourceBytes;
    slot.estimatedPreparedBytes = estimatedPreparedBytes;
    return RenderTexture { *index + 1 };
}

void VulkanModelResources::bindPaintedGroundMasks(RenderFrameData& frame, uint32_t pendingFrames)
{
    const auto masks = frame.paintedGroundMasks();
    if (masks.empty()) return;

    // Keep matching descriptors first, including masks shared with the preview.
    // A prepared frame retains the handle, so another frame cannot recycle
    // that slot before it has been submitted.
    for (auto& entry : masks) {
        const auto match = std::ranges::find_if(groundMaskSlots_, [&](const auto& slot) {
            return slot.mask.sharesImage(entry.mask);
        });
        if (match != groundMaskSlots_.end()) entry.texture = match->descriptor;
    }
    for (auto& entry : masks) {
        if (entry.texture) continue;
        auto free = std::ranges::find_if(groundMaskSlots_, [](const auto& slot) {
            return slot.descriptor.use_count() == 1;
        });
        if (free == groundMaskSlots_.end()) {
            const auto descriptor = textureSpace_.reserveRuntimeSlot();
            if (!descriptor) continue; // The screen's manifest mask is the fallback.
            groundMaskSlots_.push_back({
                .descriptor = std::make_shared<RenderTexture>(RenderTexture{*descriptor + 1}),
            });
            free = std::prev(groundMaskSlots_.end());
        }
        TextureResource replacement;
        const auto& image = entry.mask.image();
        textureUploader_.createTextureBlocking(image, replacement.image, replacement.sampler, {
            .colorSpace = TextureColorSpace::Linear,
            .wrapU = TextureAddressMode::ClampToEdge,
            .wrapV = TextureAddressMode::ClampToEdge,
            .magFilter = TextureMagnificationFilter::Linear,
            .minFilter = TextureMinificationFilter::Linear,
        });
        if (free->mask) {
            const auto bytes = free->mask.image().rgba.size();
            try {
                retiredTextures_.retire({free->gpu, bytes}, pendingFrames);
            } catch (...) {
                textureUploader_.destroyTexture(replacement.image, replacement.sampler);
                throw;
            }
            textureResidency_.beginRetiring(bytes);
        }
        free->gpu = replacement;
        free->mask = entry.mask;
        entry.texture = free->descriptor;
        textureResidency_.addResident(image.rgba.size());
        textureDescriptorsDirty_ = true;
    }
    for (auto& tile : frame.tiles) {
        if (!tile.paintedGroundMask) continue;
        const auto& binding = masks[tile.paintedGroundMask - 1];
        if (binding.texture) tile.groundSplat->splatMap = *binding.texture;
    }
}

void VulkanModelResources::retireUnusedGroundMasks(uint32_t pendingFrames)
{
    for (auto& slot : groundMaskSlots_) {
        if (slot.descriptor.use_count() != 1 || !slot.mask) continue;
        const auto bytes = slot.mask.image().rgba.size();
        retiredTextures_.retire({slot.gpu, bytes}, pendingFrames);
        textureResidency_.beginRetiring(bytes);
        slot.gpu = {};
        slot.mask = {};
        textureDescriptorsDirty_ = true;
    }
}

void VulkanModelResources::invalidateOptionalTexture(RenderTexture texture)
{
    if (texture.isNone() || texture.index() >= textureDefinitions_.size() ||
        !textureDefinitions_[texture.index()] || textureDefinitions_[texture.index()]->manifestOwned) {
        return;
    }
    auto& slot = textures_[texture.index()];
    const LoadState state = slot.publication.state();
    if (state == LoadState::Ready) {
        retireTexture(slot);
    } else if (state == LoadState::Failed || state == LoadState::CpuReady) {
        slot.publication = {};
    }
    try {
        slot.estimatedPreparedBytes = inspectPreparedTextureSourceBytes(
            assetRoot_, textureDefinitions_[texture.index()]->identity, supportsBc7_);
    } catch (const std::runtime_error&) { // NOLINT(bugprone-empty-catch): the old estimate stands
        // Decode failures remain a fallback swatch. Reuse the previous
        // reservation if rebaking did not produce a usable replacement.
    }
}

bool VulkanModelResources::syncManifestModels()
{
    if (manifest_ == nullptr ||
        models_.size() >= manifest_->models().size()) {
        return false;
    }
    // Registration has already copied the model and its dependencies into the
    // runtime asset tree. Recollecting is intentionally the same operation as
    // startup: editor imports are rare, and sharing this path prevents new
    // material semantics from silently working only after a restart.
    const RuntimeTextureCatalog textureCatalog =
        collectRuntimeTextureCatalog(assetRoot_, *manifest_);
    const std::vector<uint32_t> logicalToDescriptor =
        reconcileRuntimeTextureCatalog(
            textureCatalog, textureSpace_, textureDefinitions_);

    const std::size_t previousSize = models_.size();
    models_.resize(manifest_->models().size());
    modelTextureDependencies_.resize(models_.size());
    modelMaterialBindings_.resize(models_.size());
    modelMaterialModes_.resize(models_.size());
    for (std::size_t modelIndex = previousSize;
         modelIndex < models_.size();
         ++modelIndex) {
        models_[modelIndex].sourceBytes = modelSourceBytes(
            assetRoot_, manifest_->models()[modelIndex]);
        RuntimeModelTextures mapped = remapRuntimeModelTextures(
            textureCatalog.model(static_cast<uint32_t>(modelIndex)),
            logicalToDescriptor);
        models_[modelIndex].estimatedPreparedBytes = staticModelPreparedEstimate(
            manifest_->models()[modelIndex], mapped.preparedBytes);
        modelTextureDependencies_[modelIndex] =
            std::move(mapped.requiredTextures);
        modelMaterialBindings_[modelIndex] =
            std::move(mapped.primitiveMaterials);
        modelMaterialModes_[modelIndex] = mapped.materialMode;
    }
    for (uint32_t textureIndex : textureSpace_.active()) {
        if (textures_[textureIndex].sourceBytes == 0 &&
            textureDefinitions_[textureIndex]) {
            textures_[textureIndex].sourceBytes = textureSourceBytes(
                assetRoot_, textureDefinitions_[textureIndex]->identity,
                supportsBc7_);
        }
        if (textures_[textureIndex].estimatedPreparedBytes == 0 &&
            textureDefinitions_[textureIndex]) {
            textures_[textureIndex].estimatedPreparedBytes =
                inspectPreparedTextureSourceBytes(
                    assetRoot_,
                    textureDefinitions_[textureIndex]->identity,
                    supportsBc7_);
        }
    }
    return true;
}

VulkanModelResources::TextureUpdate VulkanModelResources::updateTexture(
    RenderTexture texture, const ImageData& image)
{
    if (texture.isNone() ||
        !textureSpace_.isManifestTexture(
            static_cast<uint32_t>(texture.index()))) {
        return {};
    }
    TextureSlot& slot = textures_[texture.index()];
    // Only a published texture has an image to write into. An unpublished one
    // will pick the painted map up from disk when it is first loaded.
    if (slot.publication.state() != LoadState::Ready ||
        slot.gpu.image.image == VK_NULL_HANDLE) {
        return {};
    }
    if (image.width == 0 || image.height == 0 || image.rgba.empty()) {
        return {};
    }

    // Frames in flight may still be sampling this texture. Painting happens
    // only in the editor and only when something actually changed, so a full
    // idle here is far simpler than tracking each sampled descriptor lifetime
    // and costs nothing during normal play.
    //
    // Checked rather than discarded, unlike the two waits in the catch blocks
    // below and the one in VulkanDeviceContext: this is an ordinary editor
    // path with a caller that can take an exception, and continuing past a
    // failed wait would rewrite an image the GPU is still reading.
    vkCheck(vkDeviceWaitIdle(device_), "vkDeviceWaitIdle", "texture repaint");

    const bool sizeChanged =
        image.width != slot.gpu.width || image.height != slot.gpu.height;
    if (sizeChanged || slot.gpu.compressed) {
        // A resized board needs a differently sized image. The old view and
        // sampler go with it, so descriptor sets pointing at them must be
        // rewritten - reported back rather than done here, because this class
        // does not own the descriptor sets.
        const uint64_t replacementBytes = textureBytes(
            PreparedTextureSource { image },
            textureDefinitions_[texture.index()]->identity.interpretation);
        TextureResource replacement;
        textureUploader_.createTextureBlocking(
            image,
            replacement.image,
            replacement.sampler,
            textureDefinitions_[texture.index()]->identity.interpretation);
        replacement.width = image.width;
        replacement.height = image.height;
        replacement.compressed = false;
        const uint64_t previousBytes = slot.gpuBytes;
        try {
            // Queue ownership of the previous handles before changing the
            // slot. If queue growth throws, the slot still owns its original
            // texture and the temporary replacement is destroyed below.
            retiredTextures_.retire({
                .gpu = slot.gpu,
                .gpuBytes = previousBytes,
            }, retirementFrameMask_);
        } catch (...) {
            textureUploader_.destroyTexture(
                replacement.image, replacement.sampler);
            throw;
        }
        slot.gpu = std::exchange(replacement, {});
        slot.gpuBytes = replacementBytes;
        slot.fullQualityBytes = replacementBytes;
        slot.sourceMipLevels = slot.gpu.image.mipLevels;
        slot.residentBaseMip = 0;
        textureResidency_.beginRetiring(previousBytes);
        textureResidency_.addResident(replacementBytes);
        return { .updated = true, .descriptorsChanged = true };
    }

    PendingTextureUpload upload;
    try {
        // Reuses the existing image, view and sampler, so every descriptor
        // that already points at this texture stays valid and no descriptor
        // rewrite is needed.
        textureUploader_.recordTextureCopy(image, slot.gpu.image, upload);
        vkCheck(
            vkWaitForFences(device_, 1, &upload.fence, VK_TRUE, UINT64_MAX),
            "vkWaitForFences painted texture update failed");
        textureUploader_.destroyTextureUpload(upload);
    } catch (...) {
        if (upload.submitted) {
            (void)vkDeviceWaitIdle(device_);
        }
        textureUploader_.destroyTextureUpload(upload);
        throw;
    }
    return { .updated = true, .descriptorsChanged = false };
}

void VulkanModelResources::destroyMesh(GpuMesh& mesh)
{
    if (mesh.allocation.valid()) {
        geometryArena_.release(mesh.allocation);
    }
    mesh = {};
}

void VulkanModelResources::destroySkinnedMesh(GpuSkinnedMesh& mesh)
{
    if (mesh.allocation.valid()) {
        geometryArena_.release(mesh.allocation);
    }
    mesh = {};
}

const VulkanModelResources::GpuMesh& VulkanModelResources::gpuMeshForModel(
    RenderModel model) const
{
    // Skinned meshes live in skinnedGpu and are reached through meshForTile's
    // other branch. Ask what the model's geometry is rather than whether it is
    // the player: the player was the only skinned model when this was written,
    // and the manifest has carried more than one for a while now.
    if (model.isCube() || model.index() >= models_.size() ||
        modelUsesGpuSkinning(model)) {
        throw std::runtime_error("Render model does not have a static GPU mesh");
    }
    const ModelSlot& slot = models_[model.index()];
    if (slot.publication.state() != LoadState::Ready ||
        !slot.gpu.allocation.valid() ||
        !geometryArena_.vertexBuffer(slot.gpu.allocation) ||
        !geometryArena_.indexBuffer(slot.gpu.allocation)) {
        throw std::runtime_error("Render model mesh was used before it was ready");
    }
    return slot.gpu;
}

} // namespace sokoban
