#include "engine/ui/Ui.hpp"

#include "engine/Log.hpp"
#include "engine/ui/FontAtlas.hpp"
#include "engine/ui/UiTheme.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <functional>
#include <unordered_map>

namespace sokoban {
namespace {

UiRect intersect(UiRect first, UiRect second)
{
    const Vec2 start {
        std::max(first.position.x, second.position.x),
        std::max(first.position.y, second.position.y),
    };
    const Vec2 end {
        std::min(
            first.position.x + first.size.x, second.position.x + second.size.x),
        std::min(
            first.position.y + first.size.y, second.position.y + second.size.y),
    };
    return { start,
             { std::max(0.0f, end.x - start.x),
               std::max(0.0f, end.y - start.y) } };
}

} // namespace

// Wrapped paragraphs, keyed by everything wrapTextLines' result depends on.
// Entries are reused for as long as some view asks for them each frame. Once
// the cache holds more than `retainedEntries`, a frame boundary drops the
// ones the previous frame did not use; references handed out during a frame
// therefore stay valid until the next beginFrame().
struct UiContext::WrapCache {
    struct Query {
        std::string_view text;
        float width;
        float size;
        TextLayoutPurpose purpose;
    };
    struct Key {
        std::string text;
        float width;
        float size;
        TextLayoutPurpose purpose;
    };
    struct Hash {
        using is_transparent = void;
        std::size_t operator()(Query key) const
        {
            return std::hash<std::string_view>()(key.text) ^
                (std::hash<float>()(key.width) << 1) ^
                (std::hash<float>()(key.size) << 2) ^
                static_cast<std::size_t>(key.purpose);
        }
        std::size_t operator()(const Key& key) const
        {
            return (*this)(Query { key.text, key.width, key.size, key.purpose });
        }
    };
    struct Equal {
        using is_transparent = void;
        bool operator()(Query a, const Key& b) const
        {
            return a.width == b.width && a.size == b.size &&
                a.purpose == b.purpose && a.text == b.text;
        }
        bool operator()(const Key& a, Query b) const { return (*this)(b, a); }
        bool operator()(const Key& a, const Key& b) const
        {
            return (*this)(Query { a.text, a.width, a.size, a.purpose }, b);
        }
    };
    struct Entry {
        std::vector<std::string> lines;
        uint64_t lastUsedFrame = 0;
    };

    static constexpr std::size_t retainedEntries = 512;

    void beginFrame()
    {
        ++frame;
        if (entries.size() > retainedEntries) {
            std::erase_if(entries, [this](const auto& entry) {
                return entry.second.lastUsedFrame + 1 < frame;
            });
        }
    }

    std::unordered_map<Key, Entry, Hash, Equal> entries;
    uint64_t frame = 0;
};

UiContext::UiContext(const FontAtlas& font)
    : font_(&font)
    , wrapCache_(std::make_unique<WrapCache>())
    , frameArena_(
          "UI",
          arenaBytesFor<UiDrawCommand>(config::uiFrameCommandBudget) +
              std::size_t { 128 } *
                  1024U) // Layout nodes, row geometry and binding labels.
    , drawData_(frameArena_)
{
}

UiContext::~UiContext() = default;

UiContext::PlainStyle::PlainStyle(UiContext& ui)
    : ui_(ui), previous_(ui.plainStyle_)
{
    ui_.plainStyle_ = true;
}

UiContext::PlainStyle::~PlainStyle()
{
    ui_.plainStyle_ = previous_;
}

bool UiContext::firstAdjustmentOfGesture()
{
    if (adjustmentFeedbackGiven_) return false;
    adjustmentFeedbackGiven_ = true;
    return true;
}

void UiContext::beginFrame(
    Vec2 viewportSize,
    Vec2 mousePosition,
    bool mouseDown,
    bool mousePressed)
{
    const bool released = !mouseDown && (pointer_.down || mousePressed);
    beginFrame(
        viewportSize,
        {
            .position = mousePosition,
            .down = mouseDown,
            .pressedAt =
                mousePressed ? std::optional { mousePosition } : std::nullopt,
            .releasedAt =
                released ? std::optional { mousePosition } : std::nullopt,
        });
}

void UiContext::beginFrame(Vec2 viewportSize, UiPointerInput pointer)
{
    font_->beginFrame();
    wrapCache_->beginFrame();
    // The head goes back to the start and last frame's commands cease to
    // exist. Nothing needs destroying first: the arena holds trivially
    // destructible data and the draw data owns none of it.
    frameArena_.reset();
    drawData_ = UiDrawData(frameArena_);
    drawData_.viewportSize = viewportSize;
    clips_.clear();
    pointer_ = pointer;
    if (pointer_.pressedAt) adjustmentFeedbackGiven_ = false;
    resolvedControls_ = false;
    pointerPressOwnedByControls_ = false;
    if (pointer_.pressedAt || (!pointer_.down && !pointer_.releasedAt)) {
        activeControl_.clear();
    }
}

void UiContext::endFrame()
{
    if (!pointer_.down) {
        activeControl_.clear();
    }
    if (!resolvedControls_) {
        capturedControl_ = 0;
    }
    // Reported here rather than at the drop, so one warning covers the frame
    // instead of one per command past the budget.
    if (drawData_.commands.droppedCount() > 0 && !reportedDroppedCommands_) {
        reportedDroppedCommands_ = true;
        log::warning(log::Category::Rendering)
            << "UI frame exceeded its budget of "
            << config::uiFrameCommandBudget << " draw commands; "
            << drawData_.commands.droppedCount()
            << " were dropped. Raise config::uiFrameCommandBudget.";
    }
}

bool UiContext::hovered(UiRect rectValue) const
{
    return contains(visibleRect(rectValue), pointer_.position);
}

bool UiContext::clicked(UiRect rectValue) const
{
    return !pointerPressOwnedByControls_ && activeControl_.empty() &&
        pointer_.pressedAt &&
        contains(visibleRect(rectValue), *pointer_.pressedAt);
}

std::optional<Vec2> UiContext::dragPosition(
    std::string_view id,
    UiRect rectValue)
{
    if (id.empty()) {
        return std::nullopt;
    }
    if (clicked(rectValue)) {
        activeControl_ = id;
    }
    if (activeControl_ != id) {
        return std::nullopt;
    }
    return pointer_.down ? std::optional { pointer_.position }
                         : pointer_.releasedAt;
}

UiInteraction UiContext::resolveControls(
    std::string_view scope,
    std::span<const UiControlRegion> regions,
    UiControlId focus,
    UiNavigation navigation)
{
    assert(!resolvedControls_);
    resolvedControls_ = true;
    const bool previouslyCaptured = capturedControl_ != 0;
    if (controlScope_ != scope) {
        controlScope_ = scope;
        capturedControl_ = 0;
    }

    const auto hit = [&](Vec2 position) -> const UiControlRegion* {
        for (auto region = regions.rbegin(); region != regions.rend();
             ++region) {
            if (region->id != 0 &&
                contains(visibleRect(region->bounds), position)) {
                return &*region;
            }
        }
        return nullptr;
    };
    const auto eligibleForFocus = [&](const UiControlRegion& region) {
        const UiRect visible = visibleRect(region.bounds);
        return region.id != 0 && region.enabled && region.focusable &&
            visible.size.x > 0.0f && visible.size.y > 0.0f;
    };

    UiInteraction result;
    const UiControlRegion* underPointer = hit(pointer_.position);
    if (underPointer && underPointer->enabled) {
        result.hovered = underPointer->id;
    }

    if (capturedControl_ != 0 &&
        std::ranges::none_of(regions, [&](const UiControlRegion& region) {
            return region.id == capturedControl_ && region.enabled;
        })) {
        capturedControl_ = 0;
    }
    const UiControlRegion* press = nullptr;
    if (pointer_.pressedAt) {
        press = hit(*pointer_.pressedAt);
        capturedControl_ = press && press->enabled ? press->id : 0;
        result.pressed = capturedControl_;
        if (press && eligibleForFocus(*press)) {
            focus = press->id;
        }
    }

    if (!pointer_.down && capturedControl_ != 0) {
        if (pointer_.releasedAt) {
            result.released = capturedControl_;
            const UiControlRegion* release = hit(*pointer_.releasedAt);
            if (release && release->id == capturedControl_) {
                result.activated = capturedControl_;
            }
        }
        capturedControl_ = 0;
    }
    result.held = capturedControl_;
    result.ownsPointer =
        underPointer || press || previouslyCaptured || result.held != 0;
    pointerPressOwnedByControls_ = press != nullptr;

    auto current =
        std::ranges::find_if(regions, [&](const UiControlRegion& region) {
            return region.id == focus && eligibleForFocus(region);
        });
    if (current == regions.end()) {
        current = std::ranges::find_if(regions, eligibleForFocus);
    }
    const bool keyboardNavigation = !pointer_.pressedAt && !previouslyCaptured;
    if (current != regions.end()) {
        result.focused = current->id;
        if (keyboardNavigation && navigation.previous != navigation.next) {
            const auto count = static_cast<std::ptrdiff_t>(regions.size());
            auto index = current - regions.begin();
            const int direction = navigation.next ? 1 : -1;
            do {
                index = (index + count + direction) % count;
            } while (
                !eligibleForFocus(regions[static_cast<std::size_t>(index)]));
            result.focused = regions[static_cast<std::size_t>(index)].id;
        }
    }
    if (keyboardNavigation && navigation.activate) {
        result.activated = result.focused;
    }
    return result;
}

void UiContext::cancelPointerInteraction()
{
    capturedControl_ = 0;
    activeControl_.clear();
}

void UiContext::pushClip(UiRect rectValue)
{
    clips_.push_back(visibleRect(rectValue));
}

void UiContext::popClip()
{
    assert(!clips_.empty());
    if (!clips_.empty()) {
        clips_.pop_back();
    }
}

UiRect UiContext::currentClip() const
{
    return clips_.empty() ? UiRect { {}, drawData_.viewportSize }
                          : clips_.back();
}

UiRect UiContext::visibleRect(UiRect rectValue) const
{
    return intersect(currentClip(), rectValue);
}

void UiContext::setSceneViewport(UiRect rectValue)
{
    drawData_.sceneViewport = visibleRect(rectValue);
}

void UiContext::pushCommand(UiDrawCommand command)
{
    if (!clips_.empty()) {
        const Vec2 visible = visibleRect(command.rect).size;
        if (visible.x <= 0.0f || visible.y <= 0.0f) {
            return;
        }
        // Preserve the quad and its UVs for partial intersections. The
        // scissor clips the result, including text and nine-slice borders.
        command.clip = currentClip();
    }
    drawData_.commands.push_back(command);
}

void UiContext::rect(UiRect rectValue, Vec4 color, float cornerRadius)
{
    if (rectValue.size.x <= 0.0f || rectValue.size.y <= 0.0f ||
        color.w <= 0.0f) {
        return;
    }
    pushCommand({
        .kind = UiDrawKind::Solid,
        .rect = rectValue,
        .color = color,
        .cornerRadius = cornerRadius,
    });
}

float UiContext::paperScale(float scale) const
{
    // Keep the dense Maker toolbars light without reducing text or hit targets.
    return std::clamp(scale, 0.4f, 2.0f) * (plainStyle_ ? 0.58f : 1.0f);
}

void UiContext::paperRect(UiRect bounds, Vec4 fill, UiPaper paper, float scale)
{
    if (bounds.size.x <= 0.0f || bounds.size.y <= 0.0f || fill.w <= 0.0f) return;
    pushCommand({
        .kind = UiDrawKind::Solid,
        .paper = paper,
        .paperScale = paperScale(scale),
        .rect = bounds,
        .color = fill,
    });
}

void UiContext::latticeSurface(UiRect bounds, Vec4 fill, Vec4 edge, float scale, UiPaper paper)
{
    drawLatticeSurface(bounds, fill, edge, { uiTheme::brass, scale, UiSurfaceShape::Etched }, paper);
}

void UiContext::buttonSurface(UiRect bounds, Vec4 fill, Vec4 edge, float scale, UiPaper paper)
{
    drawLatticeSurface(bounds, fill, edge, { {}, scale, UiSurfaceShape::Plain }, paper);
}

void UiContext::drawLatticeSurface(
    UiRect bounds, Vec4 fill, Vec4 edge, UiDrawCommand::LatticeStyle style, UiPaper paper)
{
    if (bounds.size.x <= 0.0f || bounds.size.y <= 0.0f) return;
    style.scale = std::clamp(style.scale, 0.4f, 2.0f);
    if (plainStyle_) style.shape = UiSurfaceShape::Plain;
    pushCommand({
        .kind = UiDrawKind::LatticeSurface,
        .paper = paper,
        .paperScale = paperScale(style.scale),
        .rect = bounds,
        .uvRect = { {}, { 1.0f, 1.0f } },
        .color = fill,
        .effectOptions = edge,
        .lattice = style,
    });
}

void UiContext::line(Vec2 from, Vec2 to, Vec4 color, float thickness)
{
    const Vec2 delta = to - from;
    const float distance = std::hypot(delta.x, delta.y);
    if (!std::isfinite(distance) || distance <= 0.0f ||
        !std::isfinite(thickness) || thickness <= 0.0f || color.w <= 0.0f)
        return;

    const Vec2 direction = delta / distance;
    const Vec2 normal = Vec2 { -direction.y, direction.x } * (0.5f * thickness);
    const Vec2 extent { std::abs(normal.x), std::abs(normal.y) };
    const Vec2 low = Vec2 { std::min(from.x, to.x), std::min(from.y, to.y) } - extent;
    const Vec2 high = Vec2 { std::max(from.x, to.x), std::max(from.y, to.y) } + extent;
    const UiRect bounds { low, high - low };
    if (!std::isfinite(bounds.size.x) || !std::isfinite(bounds.size.y)) return;
    pushCommand({
        .kind = UiDrawKind::Line,
        .rect = bounds,
        .color = color,
        .lineCorners = { from - normal, to - normal, to + normal, from + normal },
    });
}

void UiContext::colorGradient(UiRect rectValue, std::array<Vec3, 4> corners)
{
    if (rectValue.size.x <= 0.0f || rectValue.size.y <= 0.0f) return;
    pushCommand({
        .kind = UiDrawKind::ColorGradient,
        .rect = rectValue,
        .uvRect = { {}, { 1.0f, 1.0f } },
        .gradientColors = corners,
    });
}

void UiContext::textureImage(
    UiRect rectValue,
    RenderTexture texture,
    UiRect uvRectValue,
    Vec4 color,
    NineSlice nineSlice,
    float cornerRadius)
{
    if (texture.isNone() || rectValue.size.x <= 0.0f ||
        rectValue.size.y <= 0.0f || color.w <= 0.0f) {
        return;
    }
    pushCommand({
        .kind = UiDrawKind::TextureImage,
        .rect = rectValue,
        .uvRect = uvRectValue,
        .color = color,
        .nineSlice = sanitizedNineSlice(nineSlice),
        .texture = texture,
        .cornerRadius = cornerRadius,
    });
}

void UiContext::sceneImage(
    UiRect rectValue,
    UiRect uvRectValue,
    Vec4 color,
    Vec4 effectOptions)
{
    if (rectValue.size.x <= 0.0f || rectValue.size.y <= 0.0f ||
        color.w <= 0.0f) {
        return;
    }
    pushCommand({
        .kind = UiDrawKind::SceneImage,
        .rect = rectValue,
        .uvRect = uvRectValue,
        .color = color,
        .effectOptions = effectOptions,
    });
}

void UiContext::panel(UiRect rectValue, UiPanelPattern pattern)
{
    if (rectValue.size.x <= 2.0f || rectValue.size.y <= 2.0f) return;
    const float scale = std::clamp(std::min(rectValue.size.x, rectValue.size.y) / 420.0f, 0.45f, 1.5f);
    pushCommand({
        .kind = UiDrawKind::PanelPaper,
        .paper = UiPaper::Sheet,
        .paperScale = paperScale(scale),
        .rect = rectValue,
        .uvRect = { {}, { 1.0f, 1.0f } },
        .color = uiTheme::paper,
        .effectOptions = { scale },
        .panelPattern = plainStyle_ ? UiPanelPattern::Plain : pattern,
    });
}

void UiContext::divider(UiRect rectValue)
{
    // Dividers are printed on the sheet and cast no shadow of their own.
    rect(rectValue, uiTheme::rule);
}

void UiContext::text(
    Vec2 position,
    std::string_view value,
    Vec4 color,
    float size,
    GlyphRendering rendering)
{
    if (value.empty() || size <= 0.0f || color.w <= 0.0f) return;
    drawTextLayout(position, layoutText(value, size), color, size, rendering);
}

void UiContext::heading(
    Vec2 position,
    std::string_view value,
    Vec4 color,
    float size)
{
    if (value.empty() || size <= 0.0f || color.w <= 0.0f) return;
    drawTextLayout(
        position, layoutText(value, size, TextLayoutPurpose::Heading), color, size);
}

const TextLayout& UiContext::layoutText(
    std::string_view value,
    float size,
    TextLayoutPurpose purpose) const
{
    return font_->layoutText(value, size, purpose);
}

void UiContext::drawTextLayout(
    Vec2 position,
    const TextLayout& layout,
    Vec4 color,
    float size,
    GlyphRendering rendering)
{
    if (size <= 0.0f || color.w <= 0.0f) return;
    for (const PositionedGlyph& placed : layout.glyphs) {
        Vec2 baseline { position.x + placed.position.x,
                        position.y + layout.ascent + placed.position.y };
        const FontGlyph glyph =
            font_->glyph(placed, size, rendering, baseline.x);
        if (!glyph.outline) {
            baseline.x = std::round(baseline.x * 4.0f) * 0.25f;
            baseline.y = std::round(baseline.y);
        }
        drawGlyph(baseline, glyph, color, size);
    }
}

void UiContext::drawGlyph(
    Vec2 baseline,
    const FontGlyph& glyph,
    Vec4 color,
    float size)
{
    if (glyph.size.x <= 0.0f || glyph.size.y <= 0.0f) return;
    pushCommand({ .kind = UiDrawKind::FontGlyph,
                  .rect = { baseline + glyph.offset, glyph.size },
                  .uvRect = glyph.uv,
                  .color = color,
                  .glyphCurveOffset = glyph.curveOffset,
                  .outlineGlyph = glyph.outline,
                  .fontSize = size });
}

Vec2 UiContext::measureInlineText(std::span<const UiInlineRun> runs, float size)
    const
{
    Vec2 extent { 0.0f, font_->lineHeight() * size / font_->pixelHeight() };
    for (const UiInlineRun& run : runs) {
        if (run.vectorIcon)
            extent.x += font_->iconGlyph(run.vectorIcon, size).advance;
        else if (!run.texture.isNone())
            extent.x += size * run.iconAspectRatio;
        else
            extent.x += measureText(run.text, size).x;
    }
    return extent;
}

void UiContext::inlineText(
    Vec2 position,
    std::span<const UiInlineRun> runs,
    Vec4 color,
    float size)
{
    if (size <= 0.0f || color.w <= 0.0f) return;
    const float baseline =
        position.y + font_->ascent() * size / font_->pixelHeight();
    for (const UiInlineRun& run : runs) {
        if (run.vectorIcon) {
            const FontGlyph glyph = font_->iconGlyph(run.vectorIcon, size);
            drawGlyph({ position.x, baseline }, glyph, color, size);
            position.x += glyph.advance;
        } else if (!run.texture.isNone()) {
            const float width = size * run.iconAspectRatio;
            textureImage(
                { { position.x, baseline - size * 0.85f }, { width, size } },
                run.texture,
                run.uvRect,
                color);
            position.x += width;
        } else {
            text(position, run.text, color, size);
            position.x += measureText(run.text, size).x;
        }
    }
}

Vec2 UiContext::measureText(std::string_view value, float size) const
{
    return font_->measureText(value, size);
}

Vec2 UiContext::measureHeading(std::string_view value, float size) const
{
    return layoutText(value, size, TextLayoutPurpose::Heading).extent;
}

const std::vector<std::string>& UiContext::wrapText(
    std::string_view value,
    float width,
    float size,
    TextLayoutPurpose purpose)
{
    WrapCache& cache = *wrapCache_;
    auto found = cache.entries.find(WrapCache::Query { value, width, size, purpose });
    if (found == cache.entries.end()) {
        found = cache.entries
                    .emplace(
                        WrapCache::Key { std::string(value), width, size, purpose },
                        WrapCache::Entry {
                            .lines = wrapTextLines(
                                value,
                                width,
                                [&](std::string_view line) {
                                    return layoutText(line, size, purpose).extent.x;
                                }),
                        })
                    .first;
    }
    found->second.lastUsedFrame = cache.frame;
    return found->second.lines;
}

std::size_t UiContext::cachedWrapCount() const
{
    return wrapCache_->entries.size();
}

void UiContext::centeredText(
    UiRect rectValue,
    std::string_view value,
    Vec4 color,
    float size,
    TextLayoutPurpose purpose)
{
    if (value.empty() || size <= 0.0f || color.w <= 0.0f) return;
    const auto& layout = layoutText(value, size, purpose);
    drawTextLayout(
        {
            rectValue.position.x +
                std::max((rectValue.size.x - layout.extent.x) * 0.5f, 0.0f),
            rectValue.position.y +
                std::max((rectValue.size.y - layout.extent.y) * 0.5f, 0.0f),
        },
        layout,
        color,
        size);
}

void UiContext::centeredHeading(
    UiRect rectValue,
    std::string_view value,
    Vec4 color,
    float size)
{
    centeredText(rectValue, value, color, size, TextLayoutPurpose::Heading);
}

} // namespace sokoban
