#include "engine/ui/MakerViewParts.hpp"

#include "engine/ArenaText.hpp"
#include "engine/LinkColors.hpp"
#include "engine/ui/MakerControls.hpp"
#include "engine/ui/MakerPaletteVariants.hpp"
#include "engine/ui/UiColorValues.hpp"

#include <algorithm>
#include <variant>

namespace sokoban {

using namespace makerView;

namespace {

constexpr UiControlId outsideId = 1;
constexpr UiControlId closeId = 2;
constexpr std::size_t columns = 4;
constexpr float rowPitch = 50.0f;

struct Caption {
    std::string_view text;
    float size;
    bool accented = false;
};
// What a choice shows: a tile, a color, a rock in its tint, the sides that a
// layout decorates, or a few letters.
using Picture =
    std::variant<TileType, Vec4, GroundRock, TileDecorations::Brush, Caption>;

struct Option {
    UiRect bounds;
    std::string_view label;
    // Without one, the option is a button with its label.
    std::optional<Picture> picture;
    bool selected;
    MakerViewAction action;
};

struct SectionLabel {
    float top;
    std::string_view text;
};

Vec4 displayed(Vec3 color)
{
    return toVec4(ui::color::displayLinear(color), 1.0f);
}

// Which choices the menu has for the tile or decoration it was opened on.
// Sizes are in logical units.
struct Choices {
    TileType tile;
    std::optional<TileDecorations::Style> decoration;

    [[nodiscard]] bool beam() const
    {
        return !decoration && tileTypeIsBeamEmitter(tile);
    }
    // A fence follows its wall and an underwater piece fills its tile, so
    // neither has a layout to choose.
    [[nodiscard]] bool layouts() const
    {
        return decoration && *decoration != TileDecorations::Style::Fence &&
            !TileDecorations::isUnderwater(*decoration);
    }
    // Ground and cliffs choose their rock first.
    [[nodiscard]] bool rocks() const
    {
        return !decoration && tileTypeHasSplatTop(tile);
    }
    [[nodiscard]] bool randomMeshes() const
    {
        return !decoration &&
            makerPaletteVariants::supportsRandomTileVariation(tile);
    }
    [[nodiscard]] std::span<const TileType> meshes() const
    {
        return makerPaletteVariants::tileVariants(tile);
    }
    [[nodiscard]] float meshTop() const { return rocks() ? 156.0f : 42.0f; }
    [[nodiscard]] float meshesHeight() const
    {
        const std::size_t count = meshes().size() + (randomMeshes() ? 1 : 0);
        const std::size_t rows = (count + columns - 1) / columns;
        return static_cast<float>(rows) * rowPitch;
    }
    // Where the button that uses the rock everywhere is. The baked sets have
    // no mesh variations, and Classic no tint, so each shows only what it can
    // vary.
    [[nodiscard]] float everywhereTop(bool classicRock) const
    {
        return classicRock ? meshTop() + 24.0f + meshesHeight() : 214.0f;
    }

    [[nodiscard]] float width() const
    {
        constexpr float beamWidth = 32.0f +
            static_cast<float>(makerPaletteVariants::beamColors.size() - 1) *
                48.0f +
            40.0f;
        return beam() ? std::max(274.0f, beamWidth) : 274.0f;
    }
    [[nodiscard]] float height(bool classicRock) const
    {
        if (rocks()) return everywhereTop(classicRock) + 60.0f;
        if (decoration) return layouts() ? 194.0f : 126.0f;
        return beam() ? 126.0f : 94.0f + meshesHeight();
    }
};

class OptionList {
public:
    OptionList(
        FrameArena& arena,
        const Choices& choices,
        const MakerViewState& state,
        UiRect panel,
        float scale)
        : labels(arena, 4)
        , options(arena, std::max<std::size_t>(24, choices.meshes().size() + 2))
        , arena_(arena)
        , choices_(choices)
        , state_(state)
        , panel_(panel)
        , scale_(scale)
    {
        if (choices.decoration) {
            if (choices.layouts()) addLayouts();
            addDecorationMeshes(choices.layouts() ? 110.0f : 42.0f);
        } else if (choices.beam()) {
            addBeamColors();
        } else if (choices.rocks()) {
            const bool classic =
                state.groundRock.body == GroundBodySet::Classic;
            addRocks();
            if (classic) {
                labels.push_back(
                    { 130.0f, tr(MakerText::ClassicRockKeepsItsColors) });
                addMeshes();
            } else {
                addTints();
            }
            addUseEverywhere(classic);
        } else {
            addMeshes();
        }
    }

    ArenaVector<SectionLabel> labels;
    ArenaVector<Option> options;

private:
    void addLayouts();
    void addDecorationMeshes(float top);
    void addBeamColors();
    void addRocks();
    void addTints();
    void addMeshes();
    void addUseEverywhere(bool classicRock);

    [[nodiscard]] UiRect square(
        std::size_t column,
        float top,
        float pitch,
        float side) const
    {
        const float left =
            inset * scale_ + static_cast<float>(column) * pitch * scale_;
        return { panel_.position + Vec2 { left, top * scale_ },
                 Vec2 { side, side } * scale_ };
    }

    static constexpr float inset = 16.0f;
    static constexpr float cell = 42.0f;
    static constexpr float cellPitch = 50.0f;
    static constexpr float swatch = 40.0f;
    static constexpr float swatchPitch = 48.0f;

    FrameArena& arena_;
    const Choices& choices_;
    const MakerViewState& state_;
    UiRect panel_;
    float scale_;
};

void OptionList::addLayouts()
{
    const auto current = decorationBrush(state_, *choices_.decoration);
    labels.push_back({ 42.0f, tr(MakerText::Layout) });
    for (std::size_t i = 0; i < TileDecorations::layouts.size(); ++i) {
        auto choice = current;
        choice.layout = TileDecorations::layouts[i];
        options.push_back({ .bounds = square(i, 60.0f, cellPitch, cell),
                            .label = TileDecorations::layoutLabel(choice.layout),
                            .picture = choice,
                            .selected = choice.layout == current.layout,
                            .action = { .tileDecoration = choice } });
    }
}

void OptionList::addDecorationMeshes(float top)
{
    const auto current = decorationBrush(state_, *choices_.decoration);
    labels.push_back({ top, tr(MakerText::MeshVariation) });
    // The one after the last is a random one.
    for (uint8_t i = 0; i <= TileDecorations::variantCount; ++i) {
        const bool random = i == TileDecorations::variantCount;
        auto choice = current;
        choice.variant = random ? uint8_t { 0 } : i;
        choice.randomVariation = random;
        options.push_back(
            { .bounds = square(i, top + 18.0f, swatchPitch, swatch),
              .label = random ? tr(MakerText::Random)
                              : trf(arena_,
                                    MakerText::VariationNumber,
                                    { { "number", i + 1 } }),
              .picture = random ? Caption { tr(MakerText::Random), 11.0f }
                                : Caption { joinText(arena_, { i + 1 }), 21.0f },
              .selected = random == current.randomVariation &&
                  (random || current.variant == i),
              .action = { .tileDecoration = choice } });
    }
}

void OptionList::addBeamColors()
{
    labels.push_back({ 42.0f, tr(MakerText::Color) });
    const auto swatches = makerPaletteVariants::beamSwatches(choices_.tile);
    for (std::size_t i = 0; i < swatches.size(); ++i) {
        options.push_back(
            { .bounds = square(i, 60.0f, swatchPitch, swatch),
              .label = makerPaletteVariants::tileVariantLabel(swatches[i]),
              .picture = tileColor(swatches[i]),
              .selected = swatches[i] == choices_.tile,
              .action = { .tile = swatches[i] } });
    }
}

void OptionList::addRocks()
{
    constexpr std::array names { MakerText::RockClassic,
                                 MakerText::RockLedges,
                                 MakerText::RockCrags,
                                 MakerText::RockBoulders,
                                 MakerText::RockEarth };
    static_assert(names.size() == groundBodySets.size());
    labels.push_back({ 42.0f, tr(MakerText::RockType) });
    for (std::size_t i = 0; i < groundBodySets.size(); ++i) {
        const GroundRock rock { groundBodySets[i], state_.groundRock.color };
        // Classic is what the plain tile's picture shows.
        const Picture picture = rock.body == GroundBodySet::Classic
            ? Picture { makerPaletteVariants::tileFamily(choices_.tile) }
            : Picture { rock };
        options.push_back(
            { .bounds = square(i, 60.0f, cellPitch, cell),
              .label = tr(names[i]),
              .picture = picture,
              .selected = rock.body == state_.groundRock.body,
              .action = { .tile = choices_.tile, .groundRock = rock } });
    }
    labels.push_back({ 112.0f, tr(MakerText::RockTint) });
}

void OptionList::addTints()
{
    constexpr std::array names {
        MakerText::TintSandstone, MakerText::TintLoam,
        MakerText::TintSlate,     MakerText::TintFrost,
        MakerText::TintRedRock,   MakerText::TintBasalt,
        MakerText::TintBeach,     MakerText::TintMarble,
        MakerText::TintMossyStone, MakerText::TintDusk
    };
    static_assert(names.size() == groundRockColors.size());
    constexpr std::size_t tintColumns = 6;
    const auto bounds = [&](std::size_t i) {
        const std::size_t row = i / tintColumns;
        return square(
            i % tintColumns,
            130.0f + static_cast<float>(row) * 40.0f,
            42.0f,
            32.0f);
    };
    bool preset = false;
    for (std::size_t i = 0; i < groundRockColors.size(); ++i) {
        const Vec3 tint = groundRockColors[i].color;
        const bool selected =
            linkColors::same(tint, state_.groundRock.color);
        preset = preset || selected;
        options.push_back(
            { .bounds = bounds(i),
              .label = tr(names[i]),
              .picture = displayed(tint),
              .selected = selected,
              .action = { .tile = choices_.tile,
                          .groundRock =
                              GroundRock { state_.groundRock.body, tint } } });
    }
    const Picture own = preset ? Picture { Caption { "+", 18.0f } }
                               : Picture { displayed(state_.groundRock.color) };
    options.push_back(
        { .bounds = bounds(groundRockColors.size()),
          .label = tr(MakerText::TintYourOwn),
          .picture = own,
          .selected = !preset,
          .action = { .tile = choices_.tile, .editRockTint = true } });
}

void OptionList::addMeshes()
{
    const bool random = choices_.randomMeshes();
    const auto meshes = choices_.meshes();
    const float top = choices_.meshTop();
    labels.push_back(
        { top,
          random ? tr(MakerText::MeshVariation) : tr(MakerText::Variation) });
    const auto bounds = [&](std::size_t i) {
        const std::size_t row = i / columns;
        return square(
            i % columns,
            top + 18.0f + static_cast<float>(row) * rowPitch,
            cellPitch,
            cell);
    };
    const bool randomSelected = random && state_.randomTileVariation;
    for (std::size_t i = 0; i < meshes.size(); ++i) {
        MakerViewAction action { .tile = meshes[i] };
        if (random) action.randomTileVariation = false;
        options.push_back(
            { .bounds = bounds(i),
              .label = makerPaletteVariants::tileVariantLabel(meshes[i]),
              .picture = meshes[i],
              .selected = meshes[i] == choices_.tile && !randomSelected,
              .action = action });
    }
    if (random) {
        options.push_back(
            { .bounds = bounds(meshes.size()),
              .label = tr(MakerText::Random),
              .picture = Caption { tr(MakerText::Random), 10.0f, true },
              .selected = randomSelected,
              .action = { .tile = choices_.tile,
                          .randomTileVariation = true } });
    }
}

void OptionList::addUseEverywhere(bool classicRock)
{
    const Vec2 at { inset * scale_,
                    choices_.everywhereTop(classicRock) * scale_ };
    options.push_back(
        { .bounds = { panel_.position + at,
                      { panel_.size.x - inset * scale_ * 2, 28.0f * scale_ } },
          .label = trf(
              arena_,
              MakerText::UseRockOnAllPlaced,
              { { "tile",
                  makerPaletteVariants::tileFamilyLabel(choices_.tile) } }),
          .action = { .tile = choices_.tile, .applyRockEverywhere = true } });
}

struct PictureDrawer {
    UiContext& ui;
    const MakerViewInput& input;
    UiRect icon;
    Vec4 ink;
    bool selected;
    float scale;

    void operator()(TileType tile) const
    {
        drawTileThumbnail(ui, icon, tile, 24.0f * scale, input);
    }
    void operator()(Vec4 color) const
    {
        ui.paperRect(icon, color, UiPaper::Swatch, scale);
    }
    void operator()(const GroundRock& rock) const
    {
        const Vec4 tint = displayed(rock.color);
        const auto texture =
            input.rockThumbnail ? input.rockThumbnail(rock.body) : noTexture;
        if (texture.isNone())
            ui.rect(icon, tint);
        else
            ui.textureImage(icon, texture, { {}, { 1.0f, 1.0f } }, tint);
    }
    void operator()(const TileDecorations::Brush& brush) const
    {
        makerPaletteVariants::drawDecorationOrientation(
            ui, icon, brush, selected);
    }
    void operator()(const Caption& caption) const
    {
        ui.centeredText(
            icon,
            caption.text,
            caption.accented ? accentInk : ink,
            caption.size * scale);
    }
};

} // namespace

bool MakerView::closeVariationMenu()
{
    const bool open = variationMenuOpen();
    variations_ = {};
    return open;
}

MakerViewAction MakerView::drawVariationMenu(
    UiContext& ui,
    const MakerLayout& layout,
    const MakerViewState& state,
    const MakerViewInput& input)
{
    const auto& opened = variations_.tile;
    const Choices choices {
        .tile = opened &&
                !makerPaletteVariants::sameTileFamily(*opened, state.brush)
            ? *opened
            : state.brush,
        .decoration = variations_.decoration,
    };
    const float scale = std::min(
        layout.scale, layout.toolbar.size.x / (choices.width() + 16.0f));
    if (scale <= 0.0f) return {};
    const float inset = 16.0f * scale;
    const float width = choices.width() * scale;
    const float wantedHeight =
        choices.height(state.groundRock.body == GroundBodySet::Classic) *
        scale;
    const float viewportHeight = layout.footer.position.y;
    const float height = std::min(
        wantedHeight,
        std::max(
            100.0f * scale,
            viewportHeight - layout.toolbar.size.y - 16.0f * scale));
    const float edge = 8.0f * scale;
    const auto& anchor = variations_.anchor;
    const UiRect panel {
        { std::clamp(
              anchor.position.x + anchor.size.x + edge,
              edge,
              std::max(edge, layout.toolbar.size.x - width - edge)),
          std::clamp(
              anchor.position.y - 10.0f * scale,
              layout.toolbar.size.y + edge,
              std::max(
                  layout.toolbar.size.y + edge,
                  viewportHeight - height - edge)) },
        { width, height },
    };
    constexpr std::string_view scope = "Maker variations";
    const UiControlRegion outside {
        outsideId, { {}, ui.drawData().viewportSize }, false, false
    };
    if (const auto press = ui.mousePressPosition();
        press && !ui.contains(panel, *press)) {
        (void)ui.resolveControls(scope, std::array { outside }, 0);
        closeVariationMenu();
        ui.cancelPointerInteraction();
        return {};
    }
    const UiContext::Popup popup(ui, UiPopup::MakerVariations);
    ui.panel(panel, UiPanelPattern::Diamonds);
    drawFittedHeading(
        ui,
        panel.position + Vec2 { 16, 13 } * scale,
        choices.decoration
            ? TileDecorations::styleLabel(*choices.decoration)
            : makerPaletteVariants::tileFamilyLabel(choices.tile),
        ink,
        17.0f * scale,
        width - 62.0f * scale);

    const UiRect content { panel.position + Vec2 { 8, 42 } * scale,
                           { width - 16.0f * scale,
                             std::max(0.0f, height - 68.0f * scale) } };
    OptionList list(ui.frameArena(), choices, state, panel, scale);
    auto& options = list.options;
    auto& scroll = variations_.scroll;
    scroll.setExtents(
        content.size.y / scale, (wantedHeight - 68.0f * scale) / scale);
    scroll.scrollWheel(ui, panel, input.wheelY, input.wheelPosition);
    UiNavigation navigation = input.navigation;
    if (movesFocus(ui, navigation)) {
        ArenaVector<UiControlId> order(ui.frameArena(), options.size() + 1);
        order.push_back(closeId);
        for (std::size_t i = 0; i < options.size(); ++i)
            order.push_back(firstVariationId + i);
        variations_.focus =
            steppedFocus(order, variations_.focus, navigation.next);
        if (variations_.focus != closeId) {
            const auto& target =
                options[static_cast<std::size_t>(
                            variations_.focus - firstVariationId)]
                    .bounds;
            const float top = (target.position.y - content.position.y) / scale;
            scroll.reveal(top, top + target.size.y / scale);
        }
        navigation.previous = navigation.next = false;
    }
    const float offset = scroll.offset() * scale;
    for (auto& option : options) option.bounds.position.y -= offset;
    ui.pushClip(content);
    for (const auto& label : list.labels) {
        ui.text(
            panel.position + Vec2 { inset, label.top * scale - offset },
            label.text,
            mutedInk,
            12.0f * scale);
    }
    ui.popClip();
    scroll.drawScrollbar(
        ui,
        "maker.variation.scroll",
        { { panel.position.x + width - edge, content.position.y },
          { 4.0f * scale, content.size.y } });

    const UiRect close { panel.position +
                             Vec2 { width - 35.0f * scale, 10.0f * scale },
                         Vec2 { 25.0f, 25.0f } * scale };
    ArenaArray<UiControlRegion> regions(ui.frameArena(), options.size() + 2);
    regions.push_back(outside);
    regions.push_back({ closeId, close });
    ui.pushClip(content);
    for (std::size_t i = 0; i < options.size(); ++i)
        regions.push_back(
            { firstVariationId + i, ui.visibleRect(options[i].bounds) });
    ui.popClip();
    const auto interaction =
        ui.resolveControls(scope, regions, variations_.focus, navigation);
    variations_.focus = interaction.focused;
    if (uiControls::button(
            ui,
            interaction,
            closeId,
            close,
            "\xc3\x97",
            uiControls::ButtonTone::Normal,
            scale)) {
        closeVariationMenu();
        ui.cancelPointerInteraction();
        return {};
    }

    MakerViewAction result;
    std::string_view hint = tr(MakerText::RRotatesClickOutsideToClose);
    ui.pushClip(content);
    for (std::size_t i = 0; i < options.size(); ++i) {
        const auto& option = options[i];
        const UiControlId id = firstVariationId + i;
        const bool focused = interaction.focused == id;
        if (!option.picture) {
            (void)uiControls::button(
                ui,
                interaction,
                id,
                option.bounds,
                option.label,
                uiControls::ButtonTone::Normal,
                scale * 0.54f);
        } else {
            const auto face = makerControls::choiceTile(
                ui,
                interaction,
                id,
                option.bounds,
                option.selected,
                focused,
                0.65f * scale);
            const UiRect icon { option.bounds.position +
                                    Vec2 { 5, 5 } * scale,
                                option.bounds.size - Vec2 { 10, 10 } * scale };
            std::visit(
                PictureDrawer {
                    ui, input, icon, face.ink, option.selected, scale },
                *option.picture);
            if (interaction.hovered == id || focused) hint = option.label;
        }
        if (interaction.activated == id) {
            result = option.action;
            if (option.picture && result.tile) variations_.tile = result.tile;
            ui.cancelPointerInteraction();
        }
    }
    ui.popClip();
    const UiRect hintBounds { panel.position +
                                  Vec2 { inset, height - 21.0f * scale },
                              { width - inset * 2, 16.0f * scale } };
    ui.centeredText(
        hintBounds,
        hint,
        mutedInk,
        fitLabel(ui, hint, 11.0f * scale, hintBounds.size.x));
    return result;
}

} // namespace sokoban
