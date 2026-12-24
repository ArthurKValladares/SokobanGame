#pragma once

#include "engine/ArenaArray.hpp"
#include "engine/FrameArena.hpp"
#include "engine/Math.hpp"
#include "engine/render/NineSlice.hpp"
#include "engine/render/RenderHandles.hpp"
#include "engine/ui/TextLayout.hpp"
#include "engine/ui/UiConfig.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sokoban {

class FontAtlas;
struct SvgIcon;

struct UiRect {
    Vec2 position {};
    Vec2 size {};

    friend constexpr bool operator==(UiRect, UiRect) = default;
};

struct UiPointerInput {
    Vec2 position {};
    bool down = false;
    std::optional<Vec2> pressedAt;
    std::optional<Vec2> releasedAt;
};

// A popup keeps the same identity while its contents or selection change.
enum class UiPopup : uint8_t {
    None, Title, Options, Lectern, MakerHelp, MakerVariations, MakerOverflow,
    MakerMap, MakerMapConfirm, MakerTileGraph, MakerCamera, MakerDraft, MakerMood, MakerOptions, ColorPicker,
};

using UiControlId = uint64_t;

struct UiControlRegion {
    UiControlId id = 0; // Zero means no control.
    UiRect bounds {};
    bool enabled = true;
    bool focusable = true;
};

struct UiNavigation {
    bool previous = false;
    bool next = false;
    bool activate = false;
};

struct UiInteraction {
    UiControlId hovered = 0;
    UiControlId focused = 0;
    UiControlId pressed = 0;
    UiControlId held = 0;
    UiControlId released = 0;
    UiControlId activated = 0;
    bool ownsPointer = false;
};

enum class UiDrawKind : uint8_t {
    Solid,
    FontGlyph,
    PanelPaper,
    TextureImage,
    SceneImage,
    ColorGradient,
    Line,
    LatticeSurface,
};

enum class UiPanelPattern : uint8_t {
    Lattice,
    Diamonds,
    Plain,
};

// Surface roles in LayeredPaper.glsl. The logical rectangle always describes
// the face of the control, excluding the footprint of any sheets or shadows.
enum class UiPaper : uint8_t {
    Flat, Sheet, Raised, Focused, Hovered, Pressed, Inset, Handle, Swatch, Disabled, Strip, Selected,
};

[[nodiscard]] constexpr UiPaper buttonPaper(bool focused, bool hovered, bool pressed, bool enabled = true)
{
    if (!enabled) return UiPaper::Disabled;
    if (pressed) return UiPaper::Pressed;
    if (focused) return UiPaper::Focused;
    return hovered ? UiPaper::Hovered : UiPaper::Raised;
}

// Encoded in the UI lattice shader's surface-shape lane.
enum class UiSurfaceShape : uint8_t {
    Etched = 0,
    Plain = 1,
};

struct UiDrawCommand {
    UiDrawKind kind = UiDrawKind::Solid;
    UiPaper paper = UiPaper::Flat;
    float paperScale = 0.0f;
    UiRect rect {};
    UiRect uvRect {};
    Vec4 color {};
    Vec4 effectOptions {};
    NineSlice nineSlice {};
    RenderTexture texture = noTexture;
    uint32_t glyphCurveOffset = 0;
    bool outlineGlyph = false;
    float fontSize = 0.0f; // Requested display size, for UI diagnostics.
    float cornerRadius = 0.0f;
    std::optional<UiRect> clip {}; // In UI viewport coordinates.
    // Kind-specific data shares the same space in the per-frame command arena.
    struct LatticeStyle {
        Vec4 etching;
        float scale;
        UiSurfaceShape shape;
    };
    union {
        std::array<Vec3, 4> gradientColors {};
        std::array<Vec2, 4> lineCorners;
        LatticeStyle lattice;
        UiPanelPattern panelPattern;
    };
};

// A mixed line uses the same advance, baseline and draw order for text and
// icons. Input bindings resolve to these identities before layout.
struct UiInlineRun {
    std::string_view text;
    uint32_t vectorIcon = 0;
    const SvgIcon* svgIcon = nullptr;
    RenderTexture texture = noTexture;
    UiRect uvRect { {}, { 1.0f, 1.0f } };
    float iconAspectRatio = 1.0f;
};

struct UiDrawData {
    UiDrawData() = default;

    // The frame's whole budget in one bump, so a frame of UI is exactly one
    // arena allocation.
    explicit UiDrawData(FrameArena& arena)
        : commands(arena, config::uiFrameCommandBudget)
    {
    }

    Vec2 viewportSize {};
    // A present rectangle confines the live scene to this part of the UI.
    // The rest of the surface is cleared before the UI draws over it.
    std::optional<UiRect> sceneViewport;
    ArenaArray<UiDrawCommand> commands;
};

class UiContext {
public:
    // These scopes affect drawing only. Layout, input and pointer capture
    // always use the resting positions, including during transitions.
    class Popup {
    public:
        Popup(UiContext& ui, UiPopup id);
        ~Popup();
        Popup(const Popup&) = delete;
        Popup& operator=(const Popup&) = delete;

    private:
        UiContext& ui_;
    };

    class ButtonMotion {
    public:
        ButtonMotion(UiContext& ui, UiRect bounds, bool hovered, bool pressed, float scale);
        ~ButtonMotion();
        ButtonMotion(const ButtonMotion&) = delete;
        ButtonMotion& operator=(const ButtonMotion&) = delete;

    private:
        UiContext& ui_;
        float previousOffset_;
        std::size_t previousClipDepth_;
    };

    // Shared widgets inherit the plain treatment only while their owner draws.
    class PlainStyle {
    public:
        explicit PlainStyle(UiContext& ui);
        ~PlainStyle();
        PlainStyle(const PlainStyle&) = delete;
        PlainStyle& operator=(const PlainStyle&) = delete;

    private:
        UiContext& ui_;
        bool previous_;
    };

    explicit UiContext(const FontAtlas& font);
    ~UiContext();

    void beginFrame(
        Vec2 viewportSize,
        Vec2 mousePosition,
        bool mouseDown,
        bool mousePressed);
    // Untimed renders (thumbnails and static captures) draw the settled UI.
    void beginFrame(Vec2 viewportSize, UiPointerInput pointer, float dt = 0.0f);
    void endFrame();

    [[nodiscard]] float animationDeltaSeconds() const;
    [[nodiscard]] const UiDrawData& drawData() const { return drawData_; }
    // Scratch data is consumed during this frame and dies at beginFrame().
    [[nodiscard]] FrameArena& frameArena() { return frameArena_; }
    // Arena tuning, for the Engine debug tab. bytesUsed() is this frame,
    // highWaterBytes() is the number the capacity should be derived from, and
    // droppedCommands() is what the budget cost the frame just drawn.
    [[nodiscard]] std::size_t frameArenaBytesUsed() const
    {
        return frameArena_.bytesUsed();
    }
    [[nodiscard]] std::size_t frameArenaHighWaterBytes() const
    {
        return frameArena_.highWaterBytes();
    }
    [[nodiscard]] std::size_t droppedCommands() const
    {
        return drawData_.commands.droppedCount();
    }
    [[nodiscard]] Vec2 mousePosition() const { return pointer_.position; }
    [[nodiscard]] bool mouseDown() const { return pointer_.down; }
    [[nodiscard]] std::optional<Vec2> mousePressPosition() const
    {
        return pointer_.pressedAt;
    }
    [[nodiscard]] std::optional<Vec2> mouseReleasePosition() const
    {
        return pointer_.releasedAt;
    }
    [[nodiscard]] static constexpr bool contains(UiRect rect, Vec2 point)
    {
        return point.x >= rect.position.x && point.y >= rect.position.y &&
            point.x < rect.position.x + rect.size.x && point.y < rect.position.y + rect.size.y;
    }
    [[nodiscard]] bool hovered(UiRect rect) const;
    [[nodiscard]] bool clicked(UiRect rect) const;
    // The captured drag keeps its owner outside the hit region and returns
    // the actual release position on the final frame.
    [[nodiscard]] std::optional<Vec2> dragPosition(
        std::string_view id,
        UiRect rect);
    // Called only after a slider changed: one feedback event per pointer
    // gesture, even when the captured drag changes settings every frame.
    [[nodiscard]] bool firstAdjustmentOfGesture();

    // Resolve the active view once, after layout and before drawing controls.
    // Supply unique, stable IDs in paint order and use visibleRect() when
    // collecting regions under different clips. Only the frontmost region
    // under the press can own the gesture. A modal can supply its own scope
    // and regions instead of those underneath it.
    [[nodiscard]] UiInteraction resolveControls(
        std::string_view scope,
        std::span<const UiControlRegion> regions,
        UiControlId focus,
        UiNavigation navigation = {});
    void cancelPointerInteraction();

    // A scope clips drawing and hit testing to its intersection with the
    // current clip. Scopes start at the viewport on every frame.
    void pushClip(UiRect rect);
    void popClip();
    [[nodiscard]] UiRect currentClip() const;
    [[nodiscard]] UiRect visibleRect(UiRect rect) const;
    void setSceneViewport(UiRect rect);

    void rect(UiRect rect, Vec4 color, float cornerRadius = 0.0f);
    void paperRect(UiRect rect, Vec4 fill, UiPaper paper, float scale = 1.0f);
    void latticeSurface(UiRect rect, Vec4 fill, Vec4 edge, float scale = 1.0f, UiPaper paper = UiPaper::Swatch);
    void buttonSurface(UiRect rect, Vec4 fill, Vec4 edge, float scale = 1.0f, UiPaper paper = UiPaper::Raised);
    void line(Vec2 from, Vec2 to, Vec4 color, float thickness);
    // Interpolates the sRGB corners in reading order before display conversion.
    void colorGradient(UiRect rect, std::array<Vec3, 4> corners);
    // Fits a compiled icon in the given box, preserving its canvas padding.
    void svgIcon(UiRect bounds, const SvgIcon& icon, Vec4 tint = { 1, 1, 1, 1 });
    void svgIcon(UiRect bounds, std::string_view name, Vec4 tint);
    void textureImage(
        UiRect rect,
        RenderTexture texture,
        UiRect uvRect = { {}, { 1.0f, 1.0f } },
        Vec4 color = { 1.0f, 1.0f, 1.0f, 1.0f },
        // Use NineSlice::preserveSourcePixels(...) for UI panels whose
        // corners must retain their authored pixel size.
        NineSlice nineSlice = {},
        float cornerRadius = 0.0f);
    // Samples the renderer's preserved main-scene image. Used when UI needs
    // to composite the live world back over a later scene pass.
    void sceneImage(
        UiRect rect,
        UiRect uvRect = { {}, { 1.0f, 1.0f } },
        Vec4 color = { 1.0f, 1.0f, 1.0f, 1.0f },
        Vec4 effectOptions = {});
    void panel(UiRect rect, UiPanelPattern pattern = UiPanelPattern::Lattice);
    void divider(UiRect rect);
    void text(
        Vec2 position,
        std::string_view text,
        Vec4 color,
        float size = 24.0f,
        GlyphRendering rendering = GlyphRendering::Automatic);
    void heading(
        Vec2 position,
        std::string_view text,
        Vec4 color,
        float size = 24.0f);
    [[nodiscard]] const TextLayout& layoutText(
        std::string_view text,
        float size,
        TextLayoutPurpose purpose = TextLayoutPurpose::Display) const;
    void drawTextLayout(
        Vec2 position,
        const TextLayout& layout,
        Vec4 color,
        float size,
        GlyphRendering rendering = GlyphRendering::Automatic);
    void inlineText(
        Vec2 position,
        std::span<const UiInlineRun> runs,
        Vec4 color,
        float size = 24.0f);
    [[nodiscard]] Vec2 measureInlineText(
        std::span<const UiInlineRun> runs,
        float size = 24.0f) const;
    [[nodiscard]] Vec2 measureText(std::string_view text, float size = 24.0f)
        const;
    [[nodiscard]] Vec2 measureHeading(std::string_view text, float size = 24.0f)
        const;
    // `text` wrapped to `width` with wrapTextLines and this context's font.
    // Wrapping measures every prefix of every line, so the result is cached
    // by text, width, size and purpose. A view that draws the same paragraph each
    // frame wraps it once. The reference stays valid until the next
    // beginFrame().
    [[nodiscard]] const std::vector<std::string>& wrapText(
        std::string_view text,
        float width,
        float size = 24.0f,
        TextLayoutPurpose purpose = TextLayoutPurpose::Display);
    [[nodiscard]] std::size_t cachedWrapCount() const;
    void centeredText(
        UiRect rect,
        std::string_view text,
        Vec4 color,
        float size = 24.0f,
        TextLayoutPurpose purpose = TextLayoutPurpose::Display);
    void centeredHeading(
        UiRect rect,
        std::string_view text,
        Vec4 color,
        float size = 24.0f);

private:
    [[nodiscard]] float paperScale(float scale) const;
    void drawLatticeSurface(UiRect rect, Vec4 fill, Vec4 edge, UiDrawCommand::LatticeStyle style, UiPaper paper);
    void pushCommand(UiDrawCommand command);
    void drawSvgLayers(Vec2 baseline, const SvgIcon& icon, Vec4 tint, float size);
    void drawGlyph(
        Vec2 baseline,
        const struct FontGlyph& glyph,
        Vec4 color,
        float size);
    struct WrapCache;
    struct Motion;
    const FontAtlas* font_ = nullptr;
    std::unique_ptr<WrapCache> wrapCache_;
    std::unique_ptr<Motion> motion_;
    // UI commands are consumed synchronously by drawFrame(), so none may
    // survive beginFrame(). Sized from the same budget the command array
    // asks for, so the one allocation a frame makes cannot fail to fit.
    FrameArena frameArena_;
    bool plainStyle_ = false;
    // Holds no storage of its own, so beginFrame() overwrites it rather than
    // having to destroy it before the arena underneath can be reset.
    UiDrawData drawData_;
    std::vector<UiRect> clips_;
    UiPointerInput pointer_;
    std::string controlScope_;
    UiControlId capturedControl_ = 0;
    bool resolvedControls_ = false;
    bool pointerPressOwnedByControls_ = false;
    // One warning per context, like the arena's own.
    bool reportedDroppedCommands_ = false;
    std::string activeControl_;
    bool adjustmentFeedbackGiven_ = false;
};

} // namespace sokoban
