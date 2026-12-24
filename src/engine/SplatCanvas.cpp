#include "engine/SplatCanvas.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace sokoban {
namespace {

// A texture has to be at least this strong for a fill to spread through it.
// Below it the fill only runs down the fading edge it is on.
constexpr uint8_t fillSpreadWeight = 32;

// Proportional integer allocation with largest remainders keeps every texel
// exactly normalized while preserving the other layers to one byte of error.
void distributeWeights(const std::array<uint32_t, 4>& source,
    uint32_t total, uint32_t budget, uint8_t* destination)
{
    std::array<uint32_t, 4> remainders {};
    uint32_t used = 0;
    for (std::size_t layer = 0; layer < source.size(); ++layer) {
        destination[layer] = total == 0 ? 0 :
            static_cast<uint8_t>(source[layer] * budget / total);
        remainders[layer] = total == 0 ? 0 : source[layer] * budget % total;
        used += destination[layer];
    }
    while (used < budget) {
        const auto largest = std::max_element(remainders.begin(), remainders.end());
        const auto layer = static_cast<std::size_t>(largest - remainders.begin());
        ++destination[layer];
        *largest = 0;
        ++used;
    }
}

} // namespace

SplatCanvas SplatCanvas::createForBoard(
    uint32_t boardTilesWide,
    uint32_t boardTilesHigh,
    uint8_t initialWeight)
{
    SplatCanvas canvas;
    canvas.width_ = boardTilesWide * texelsPerTile;
    canvas.height_ = boardTilesHigh * texelsPerTile;
    canvas.weights_.assign(
        static_cast<std::size_t>(canvas.width_) * canvas.height_ * layerCount, 0);
    for (std::size_t i = 0; i < canvas.weights_.size(); i += layerCount) {
        canvas.weights_[i] = static_cast<uint8_t>(255 - initialWeight);
        canvas.weights_[i + 1] = initialWeight;
    }
    return canvas;
}

std::optional<SplatCanvas> SplatCanvas::fromImage(const ImageData& image)
{
    constexpr std::size_t channels = 4;
    const std::size_t texels =
        static_cast<std::size_t>(image.width) * image.height;
    if (image.width == 0 || image.height == 0 ||
        image.rgba.size() < texels * channels) {
        return std::nullopt;
    }

    SplatCanvas canvas;
    canvas.width_ = image.width;
    canvas.height_ = image.height;
    canvas.weights_.resize(texels * channels);
    for (std::size_t i = 0; i < texels; ++i) {
        uint8_t* destination = canvas.weights_.data() + i * channels;
        if (image.sourceChannels <= 2) {
            const auto gray = static_cast<uint8_t>(image.rgba[i * channels]);
            destination[0] = static_cast<uint8_t>(255 - gray);
            destination[1] = gray;
            destination[2] = destination[3] = 0;
        } else {
            std::array<uint32_t, 4> source {};
            uint32_t total = 0;
            for (std::size_t layer = 0; layer < channels; ++layer) {
                // RGB files have no authored layer-3 weight. stb_image's
                // synthesized opaque alpha is not part of the paint mask.
                source[layer] = image.sourceChannels == 3 && layer == 3 ? 0 :
                    static_cast<uint8_t>(image.rgba[i * channels + layer]);
                total += source[layer];
            }
            if (total == 0) {
                destination[0] = 255;
                destination[1] = destination[2] = destination[3] = 0;
            } else if (total == 255 && image.sourceChannels == 4) {
                // Already-normalized Maker weights can be copied unchanged.
                std::memcpy(destination, image.rgba.data() + i * channels, channels);
            } else {
                distributeWeights(source, total, 255, destination);
            }
        }
    }
    return canvas;
}

Vec2 SplatCanvas::boardTiles() const
{
    return {
        static_cast<float>(width_) / static_cast<float>(texelsPerTile),
        static_cast<float>(height_) / static_cast<float>(texelsPerTile),
    };
}

uint8_t SplatCanvas::weightAt(uint32_t x, uint32_t y) const
{
    return weightAt(x, y, 1);
}

uint8_t SplatCanvas::weightAt(uint32_t x, uint32_t y, uint32_t layer) const
{
    if (x >= width_ || y >= height_ || layer >= layerCount) {
        return 0;
    }
    return weights_[(static_cast<std::size_t>(y) * width_ + x) * layerCount + layer];
}

ImageData SplatCanvas::toImage() const
{
    ImageData image;
    image.width = width_;
    image.height = height_;
    image.rgba.resize(weights_.size());
    if (!weights_.empty()) std::memcpy(image.rgba.data(), weights_.data(), weights_.size());
    return image;
}

float SplatCanvas::coverageAt(Vec2 offsetTiles, const Brush& brush)
{
    // Computed in texels, exactly as stamping does, so the rim's anti-aliasing
    // width is the same in the preview as on the canvas.
    return SplatDabShape(SplatDab::of(brush, {}), brush).coverage(offsetTiles * SplatDabShape::texelsPerTile) *
        std::clamp(brush.opacity, 0.0f, 1.0f);
}

void SplatCanvas::beginStroke(Vec2 patternOrigin)
{
    if (empty()) {
        return;
    }
    strokeBase_ = weights_;
    strokeCoverage_.assign(weights_.size() / layerCount, 0.0f);
    baseSums_.clear();
    patternOrigin_ = patternOrigin;
    strokeActive_ = true;
}

void SplatCanvas::endStroke()
{
    strokeActive_ = false;
    strokeBase_ = {};
    strokeCoverage_ = {};
    baseSums_ = {};
}

std::optional<std::size_t> SplatCanvas::texelAt(Vec2 positionTiles) const
{
    const Vec2 texel = positionTiles * static_cast<float>(texelsPerTile);
    // Also false for what is not a number.
    if (!(texel.x >= 0.0f && texel.y >= 0.0f && texel.x < static_cast<float>(width_) &&
            texel.y < static_cast<float>(height_))) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(texel.y) * width_ + static_cast<std::size_t>(texel.x);
}

std::optional<SplatCanvas::BrushColor> SplatCanvas::strongestAt(Vec2 positionTiles) const
{
    const auto texel = texelAt(positionTiles);
    if (!texel) return std::nullopt;
    const uint8_t* weights = weights_.data() + *texel * layerCount;
    return static_cast<BrushColor>(std::max_element(weights, weights + layerCount) - weights);
}

bool SplatCanvas::setWeights(std::size_t offset, const std::array<uint8_t, layerCount>& weights)
{
    if (std::equal(weights.begin(), weights.end(), weights_.begin() + static_cast<std::ptrdiff_t>(offset))) {
        return false;
    }
    std::ranges::copy(weights, weights_.begin() + static_cast<std::ptrdiff_t>(offset));
    return true;
}

// Composited against where the stroke started, never against its own output.
bool SplatCanvas::paintTexel(std::size_t offset, uint32_t coverage, const Brush& brush)
{
    const auto selected = static_cast<uint32_t>(brush.color);
    // The protected layers keep theirs, and the brush takes from the others.
    std::array<uint32_t, layerCount> others {};
    uint32_t available = 0;
    for (uint32_t layer = 0; layer < layerCount; ++layer) {
        if (layer == selected || brush.protects(layer)) continue;
        others[layer] = strokeBase_[offset + layer];
        available += others[layer];
    }
    const uint32_t taken = (available * coverage + 127) / 255;
    std::array<uint8_t, layerCount> updated {};
    distributeWeights(others, available, available - taken, updated.data());
    for (uint32_t layer = 0; layer < layerCount; ++layer) {
        if (layer != selected && brush.protects(layer)) updated[layer] = strokeBase_[offset + layer];
    }
    updated[selected] = static_cast<uint8_t>(strokeBase_[offset + selected] + taken);
    return setWeights(offset, updated);
}

void SplatCanvas::sumStrokeBase()
{
    const std::size_t stride = (static_cast<std::size_t>(width_) + 1) * layerCount;
    baseSums_.assign(stride * (static_cast<std::size_t>(height_) + 1), 0);
    for (uint32_t y = 0; y < height_; ++y) {
        const uint8_t* source = strokeBase_.data() + static_cast<std::size_t>(y) * width_ * layerCount;
        uint32_t* sums = baseSums_.data() + (static_cast<std::size_t>(y) + 1) * stride;
        std::array<uint32_t, layerCount> row {};
        for (uint32_t x = 0; x < width_; ++x) {
            for (uint32_t layer = 0; layer < layerCount; ++layer) {
                const std::size_t at = static_cast<std::size_t>(x) * layerCount + layer;
                row[layer] += source[at];
                sums[at + layerCount] = sums[at + layerCount - stride] + row[layer];
            }
        }
    }
}

// Goes towards the average of the square around the texel.
bool SplatCanvas::smoothTexel(int x, int y, int reach, uint32_t coverage, const Brush& brush)
{
    // The square gets thinner towards the edge of the canvas. What lies past
    // it is unknown here, and may be the map next door: the texels on both
    // sides of the seam then stay as they were, and so does their match.
    const int across = std::min({ reach, x, static_cast<int>(width_) - 1 - x });
    const int down = std::min({ reach, y, static_cast<int>(height_) - 1 - y });
    const std::size_t stride = (static_cast<std::size_t>(width_) + 1) * layerCount;
    const auto corner = [&](int column, int row) {
        return baseSums_.data() + static_cast<std::size_t>(row) * stride + static_cast<std::size_t>(column) * layerCount;
    };
    const uint32_t* topLeft = corner(x - across, y - down);
    const uint32_t* topRight = corner(x + across + 1, y - down);
    const uint32_t* bottomLeft = corner(x - across, y + down + 1);
    const uint32_t* bottomRight = corner(x + across + 1, y + down + 1);
    const auto count = static_cast<uint32_t>((2 * across + 1) * (2 * down + 1));

    const std::size_t offset = (static_cast<std::size_t>(y) * width_ + static_cast<std::size_t>(x)) * layerCount;
    std::array<uint32_t, layerCount> mixed {};
    uint32_t total = 0;
    uint32_t budget = 255;
    for (uint32_t layer = 0; layer < layerCount; ++layer) {
        const uint32_t base = strokeBase_[offset + layer];
        if (brush.protects(layer)) {
            budget -= base;
            continue;
        }
        // The sums may have wrapped; their difference has not.
        const uint32_t sum = bottomRight[layer] - bottomLeft[layer] - topRight[layer] + topLeft[layer];
        mixed[layer] = base * 255 * (255 - coverage) + sum * 255 / count * coverage;
        total += mixed[layer];
    }
    if (total == 0) return false;
    std::array<uint8_t, layerCount> updated {};
    distributeWeights(mixed, total, budget, updated.data());
    for (uint32_t layer = 0; layer < layerCount; ++layer) {
        if (brush.protects(layer)) updated[layer] = strokeBase_[offset + layer];
    }
    return setWeights(offset, updated);
}

bool SplatCanvas::stampDab(const SplatDab& dab, const Brush& brush)
{
    if (empty() || dab.radiusTiles <= 0.0f || brush.opacity <= 0.0f ||
        static_cast<uint32_t>(brush.color) >= layerCount || brush.tool == Brush::Tool::Fill) {
        return false;
    }

    // Only the texels the brush can reach are visited; a small brush on a
    // large board must not cost a full-canvas pass per stamp.
    const SplatDabShape shape(dab, brush);
    const Vec2 center = dab.center * static_cast<float>(texelsPerTile);
    const float extent = shape.extentTexels();
    if (!(center.x + extent > 0.0f && center.y + extent > 0.0f && center.x - extent < static_cast<float>(width_) &&
            center.y - extent < static_cast<float>(height_))) {
        return false;
    }
    const int minX = std::max(0, static_cast<int>(std::floor(center.x - extent)));
    const int minY = std::max(0, static_cast<int>(std::floor(center.y - extent)));
    const int maxX = static_cast<int>(std::min(static_cast<float>(width_ - 1), std::ceil(center.x + extent)));
    const int maxY = static_cast<int>(std::min(static_cast<float>(height_ - 1), std::ceil(center.y + extent)));

    // A stamp outside a stroke is a stroke of exactly one stamp, so callers
    // that only want a single dab need not manage the lifecycle.
    const bool implicitStroke = !strokeActive_;
    if (implicitStroke) {
        beginStroke();
    }
    const bool smoothing = brush.tool == Brush::Tool::Smooth;
    if (smoothing && baseSums_.empty()) sumStrokeBase();
    // A large brush evens out large patches.
    const int reach = std::clamp(
        static_cast<int>(std::lround(brush.radiusTiles * static_cast<float>(texelsPerTile) * 0.35f)), 2, 24);

    bool changed = false;
    for (int y = minY; y <= maxY; ++y) {
        for (int x = minX; x <= maxX; ++x) {
            // Sample at the texel centre so the stamp is symmetric about the
            // pointer rather than biased half a texel up and left.
            const Vec2 texel { static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f };
            const std::size_t index =
                static_cast<std::size_t>(y) * width_ + static_cast<std::size_t>(x);
            float& covered = strokeCoverage_[index];
            float coverage = shape.coverage(texel - center);
            if (coverage <= 0.0f) {
                continue;
            }
            // Strongest coverage wins, rather than accumulating: this is what
            // keeps a soft brush soft when the same spot is stamped on every
            // frame the button is held.
            coverage = splatGrain(coverage, texel / static_cast<float>(texelsPerTile) + patternOrigin_, brush);
            const float strongest = addSplatCoverage(covered, coverage, brush);
            if (strongest <= covered) {
                continue;
            }
            covered = strongest;
            const auto weight = static_cast<uint32_t>(std::lround(strongest * 255.0f));
            changed |= smoothing ? smoothTexel(x, y, reach, weight, brush)
                                 : paintTexel(index * layerCount, weight, brush);
        }
    }

    if (implicitStroke) {
        endStroke();
    }
    return changed;
}

bool SplatCanvas::fill(Vec2 positionTiles, const Brush& brush)
{
    const auto start = texelAt(positionTiles);
    const auto selected = static_cast<uint32_t>(brush.color);
    if (!start || selected >= layerCount) return false;
    const auto replaced = static_cast<uint32_t>(*strongestAt(positionTiles));
    if (replaced == selected || brush.protects(replaced)) return false;

    // Reads the weights and writes them only when the patch is known.
    const auto weight = [&](std::size_t texel) { return weights_[texel * layerCount + replaced]; };
    std::vector<bool> reached(weights_.size() / layerCount);
    std::vector<std::size_t> patch { *start };
    reached[*start] = true;
    for (std::size_t next = 0; next < patch.size(); ++next) {
        const std::size_t texel = patch[next];
        const std::size_t x = texel % width_;
        const auto spread = [&](std::size_t neighbor) {
            if (reached[neighbor] || weight(neighbor) == 0) return;
            if (weight(neighbor) < fillSpreadWeight && weight(neighbor) > weight(texel)) return;
            reached[neighbor] = true;
            patch.push_back(neighbor);
        };
        if (x > 0) spread(texel - 1);
        if (x + 1 < width_) spread(texel + 1);
        if (texel >= width_) spread(texel - width_);
        if (texel + width_ < reached.size()) spread(texel + width_);
    }

    bool changed = false;
    for (const std::size_t texel : patch) {
        const Vec2 place { (static_cast<float>(texel % width_) + 0.5f) / static_cast<float>(texelsPerTile),
            (static_cast<float>(texel / width_) + 0.5f) / static_cast<float>(texelsPerTile) };
        const float coverage =
            splatGrain(1.0f, place + patternOrigin_, brush) * std::clamp(brush.opacity, 0.0f, 1.0f);
        const uint32_t moved = (weight(texel) * static_cast<uint32_t>(std::lround(coverage * 255.0f)) + 127) / 255;
        weights_[texel * layerCount + replaced] = static_cast<uint8_t>(weight(texel) - moved);
        weights_[texel * layerCount + selected] = static_cast<uint8_t>(weights_[texel * layerCount + selected] + moved);
        changed |= moved != 0;
    }
    return changed;
}

bool SplatCanvas::resizeToBoard(
    uint32_t boardTilesWide, uint32_t boardTilesHigh, std::optional<uint8_t> fill, GridPosition origin)
{
    const uint32_t width = boardTilesWide * texelsPerTile;
    const uint32_t height = boardTilesHigh * texelsPerTile;
    if (width == 0 || height == 0 || weights_.empty()) {
        return false;
    }
    if (width == width_ && height == height_ && origin == GridPosition {}) {
        return false;
    }

    // Every tile the two boards share keeps its paint, whichever way the
    // board grew or shrank.
    std::vector<uint8_t> resized;
    resized.reserve(static_cast<std::size_t>(width) * height * layerCount);
    const int64_t firstX = int64_t { origin.x } * texelsPerTile;
    const int64_t firstY = int64_t { origin.y } * texelsPerTile;
    for (uint32_t y = 0; y < height; ++y) {
        const int64_t row = std::clamp<int64_t>(firstY + y, 0, height_ - 1);
        for (uint32_t x = 0; x < width; ++x) {
            const int64_t column = std::clamp<int64_t>(firstX + x, 0, width_ - 1);
            if (fill && (row != firstY + y || column != firstX + x)) {
                resized.insert(resized.end(), { static_cast<uint8_t>(255 - *fill), *fill, 0, 0 });
                continue;
            }
            const auto texel = weights_.begin() + static_cast<std::ptrdiff_t>((row * width_ + column) * layerCount);
            resized.insert(resized.end(), texel, texel + layerCount);
        }
    }

    width_ = width;
    height_ = height;
    weights_ = std::move(resized);
    // Stroke buffers are sized for the old canvas; continuing to composite
    // against them would index out of bounds.
    endStroke();
    return true;
}

bool SplatCanvas::restore(const std::vector<uint8_t>& snapshot)
{
    if (snapshot.size() != weights_.size()) {
        return false;
    }
    weights_ = snapshot;
    // Any stroke in progress was composited against the state just replaced,
    // so it cannot meaningfully continue.
    endStroke();
    return true;
}

} // namespace sokoban
