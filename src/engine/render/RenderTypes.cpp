#include "engine/render/RenderTypes.hpp"

#include "engine/render/WaterConfig.hpp"

#include <algorithm>
#include <utility>

namespace sokoban {

std::span<RenderFrameData::PaintedGroundMask> RenderFrameData::paintedGroundMasks()
{
    if (extendedMasks_) return *extendedMasks_;
    return std::span(inlineMasks_).first(inlineMaskCount_);
}

std::span<const RenderFrameData::PaintedGroundMask> RenderFrameData::paintedGroundMasks() const
{
    if (extendedMasks_) return *extendedMasks_;
    return std::span(inlineMasks_).first(inlineMaskCount_);
}

uint32_t RenderFrameData::registerPaintedGroundMask(const GroundBlendMask& mask)
{
    if (!mask) return 0;
    const auto masks = paintedGroundMasks();
    const auto match = std::ranges::find_if(masks, [&](const auto& item) {
        return item.mask.sharesImage(mask);
    });
    if (match != masks.end()) return static_cast<uint32_t>(match - masks.begin()) + 1;
    const auto index = static_cast<uint32_t>(masks.size()) + 1;
    if (extendedMasks_) {
        extendedMasks_->push_back({ mask, {} });
    } else if (inlineMaskCount_ < inlineMasks_.size()) {
        inlineMasks_[inlineMaskCount_++] = { mask, {} };
    } else {
        std::vector<PaintedGroundMask> extended;
        extended.reserve(inlineMasks_.size() * 2);
        extended.assign(inlineMasks_.begin(), inlineMasks_.end());
        extended.push_back({ mask, {} });
        extendedMasks_.emplace(std::move(extended));
        inlineMasks_ = {};
        inlineMaskCount_ = 0;
    }
    return index;
}

RenderFrameData::WaterRendering RenderFrameData::defaultWaterRendering()
{
    return {
        .surfaceColor = config::waterSurfaceColor,
        .depthFade = config::waterDepthFade,
        .primaryRippleOpacity = config::waterPrimaryRippleOpacity,
        .secondaryRippleOpacity = config::waterSecondaryRippleOpacity,
        .rippleSpatialFrequency = config::waterRippleSpatialFrequency,
        .rippleSpeed = config::waterRippleSpeed,
        .refractionStrength = config::waterRefractionStrength,
        .reflectionStrength = config::waterReflectionStrength,
        .reflectionMaxDistance = config::waterReflectionMaxDistance,
        .rippleCrestHalfWidth = config::waterRippleCrestHalfWidth,
        .rippleHaloWidth = config::waterRippleHaloWidth,
        .rippleHaloStrength = config::waterRippleHaloStrength,
        .rippleCrestStrength = config::waterRippleCrestStrength,
        .secondaryRippleThicknessScale =
            config::waterSecondaryRippleThicknessScale,
        .underwaterCausticStrength = config::waterUnderwaterCausticStrength,
        .visualizeCausticsOnly = false,
        .primaryShorelineOpacity = config::waterPrimaryShorelineOpacity,
        .secondaryShorelineOpacity = config::waterSecondaryShorelineOpacity,
    };
}

} // namespace sokoban
