#include "engine/ui/MakerMoodDialog.hpp"

#include "engine/ui/UiControls.hpp"
#include "engine/ui/UiTheme.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <utility>

namespace sokoban {
namespace {

using uiTheme::ink;
using uiTheme::mutedInk;
constexpr UiControlId nameId = 1;
constexpr UiControlId firstPreset = 2;
constexpr UiControlId firstSection = firstPreset + lightingMoods.size();

struct Section {
    std::string_view label;
    Vec3 LightingPalette::* color;
    float LightingPalette::* amount = nullptr;
    float colorMax = 1.0f;
    float amountMax = 1.0f;
    std::string_view amountLabel = "Intensity";
};
constexpr std::array sections {
    Section { "Sun",
              &LightingPalette::sunColor,
              &LightingPalette::sunIntensity,
              1.0f,
              config::maximumSunIntensity },
    Section { "Ambient",
              &LightingPalette::ambientColor,
              &LightingPalette::ambientIntensity,
              1.0f,
              config::maximumAmbientLightIntensity },
    Section { "Sky tint",
              &LightingPalette::skyTint,
              nullptr,
              LightingPalette::maximumSkyTint },
    Section { "Atmosphere", &LightingPalette::atmosphereColor },
    Section { .label = "Ground fog",
              .color = &LightingPalette::groundFogColor,
              .amount = &LightingPalette::groundFog,
              .amountLabel = "Fog amount" },
};
constexpr UiControlId firstStep = firstSection + sections.size();
constexpr UiControlId cancelId = firstStep + 8;
constexpr UiControlId saveId = cancelId + 1;

} // namespace

MakerMoodDialog::MakerMoodDialog(BoardLighting source, LightingPalette palette)
    : lighting_(std::move(source))
{
    if (lighting_.customMood) nameEdit_.setText(lighting_.customMood->name);
    // A new mood can preview before it has a name.
    lighting_.customMood = NamedLightingMood { "Preview", palette };
}

NamedLightingMood MakerMoodDialog::namedMood() const
{
    return { nameEdit_.text(), lighting_.customMood->palette };
}

void MakerMoodDialog::blurName()
{
    nameFocused_ = false;
    nameEdit_.clearComposition();
    caret_ = {};
}

bool MakerMoodDialog::handleTextPress(UiContext& ui, Vec2 position, bool extend)
{
    pressHandled_ = true;
    if (ui.contains(nameBounds_, position)) {
        nameFocused_ = true;
        focus_ = nameId;
        nameField_.placeCaret(
            ui, nameBounds_, nameEdit_, textSize_, position, extend);
        return true;
    }
    const bool hadFocus = nameFocused_;
    blurName();
    return hadFocus;
}

MakerMoodDialog::Action MakerMoodDialog::draw(
    UiContext& ui,
    UiRect sidebar,
    Vec2 viewport,
    float scale,
    UiNavigation navigation,
    bool extendSelection,
    std::span<const NamedLightingMood> library)
{
    const UiContext::PlainStyle plain(ui);
    constexpr float height = 530.0f;
    if (cancelRequested_) return Action::Cancel;
    scale = std::min(
        { scale, sidebar.size.x / 196.0f, viewport.y / (height + 12.0f) });
    if (scale <= 0.0f) return Action::None;
    const UiRect panel {
        { sidebar.position.x,
          std::min(sidebar.position.y, viewport.y - (height + 6.0f) * scale) },
        { sidebar.size.x, height * scale }
    };
    const float width = panel.size.x / scale - 24.0f;
    const float half = (width - 6.0f) * 0.5f;
    const auto bounds = [&](float x, float y, float w, float h) {
        return UiRect { panel.position + Vec2 { 12.0f + x, y } * scale,
                        Vec2 { w, h } * scale };
    };
    ui.rect(sidebar, uiTheme::paperShade);
    ui.pushClip(panel);
    ui.panel(panel, UiPanelPattern::Lattice);
    ui.heading(
        bounds(0, 8, width, 26).position, "Custom mood", ink, 23.0f * scale);
    ui.text(
        bounds(0, 40, width, 17).position, "Mood name", mutedInk, 14.0f * scale);
    nameBounds_ = bounds(0, 59, width, 28);
    textSize_ = 16.0f * scale;
    if (const auto press = ui.mousePressPosition(); press && !pressHandled_)
        (void)handleTextPress(ui, *press, extendSelection);
    const auto field = nameField_.draw(
        ui,
        "maker.mood.name",
        nameBounds_,
        nameEdit_,
        {
            .focused = nameFocused_,
            .extendSelection = extendSelection,
            .pressAlreadyHandled = std::exchange(pressHandled_, false),
            .placeholder = "Name this mood",
            .textSize = textSize_,
        });
    if (nameFocused_) caret_ = field.caret;

    auto& palette = lighting_.customMood->palette;
    const Section& section = sections[section_];
    Vec3& color = palette.*section.color;
    std::array<float*, 4> values {
        &color.x,
        &color.y,
        &color.z,
        section.amount ? &(palette.*section.amount) : nullptr,
    };
    const std::array<std::string_view, 4> labels {
        "Red", "Green", "Blue", section.amountLabel
    };
    constexpr std::array sliderIds { "maker.mood.red",
                                     "maker.mood.green",
                                     "maker.mood.blue",
                                     "maker.mood.amount" };
    std::array<UiControlRegion, saveId> controls {};
    controls[nameId - 1] = { nameId, nameBounds_ };
    ui.text(
        bounds(0, 94, width, 17).position,
        "Start from a preset",
        mutedInk,
        14.0f * scale);
    for (std::size_t i = 0; i < lightingMoods.size(); ++i) {
        const auto id = firstPreset + i;
        controls[id - 1] = { id,
                             bounds(
                                 i % 2 == 0 ? 0.0f : half + 6.0f,
                                 i < 2 ? 113.0f : 144.0f,
                                 half,
                                 26.0f) };
    }
    ui.text(
        bounds(0, 177, width, 17).position,
        "Color to edit",
        mutedInk,
        14.0f * scale);
    ui.rect(bounds(width - 24, 178, 24, 14), mutedInk);
    ui.rect(
        bounds(width - 23, 179, 22, 12),
        { std::min(color.x, 1.0f),
          std::min(color.y, 1.0f),
          std::min(color.z, 1.0f),
          1.0f });
    for (std::size_t i = 0; i < sections.size(); ++i) {
        const auto id = firstSection + i;
        const bool top = i < 3;
        const float tabWidth = top ? (width - 12.0f) / 3.0f : half;
        const float left = static_cast<float>(top ? i : i - 3) * (tabWidth + 6.0f);
        controls[id - 1] = { id,
                             bounds(left, top ? 199.0f : 231.0f, tabWidth, 27.0f) };
    }
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (!values[i]) continue;
        float& value = *values[i];
        const float maximum = i == 3 ? section.amountMax : section.colorMax;
        const float y = 265.0f + static_cast<float>(i) * 47.0f;
        const auto minus = firstStep + i * 2;
        controls[minus - 1] = { minus,
                                bounds(0, y + 18.0f, 23, 24),
                                value > 0.0f };
        controls[minus] = { minus + 1,
                            bounds(width - 23, y + 18.0f, 23, 24),
                            value < maximum };
        (void)uiControls::slider(
            ui,
            sliderIds[i],
            bounds(32, y + 18.0f, width - 64, 24),
            value,
            0.0f,
            maximum,
            false,
            true,
            scale);
        ui.text(
            bounds(0, y, width, 17).position, labels[i], mutedInk, 14.0f * scale);
        char number[24];
        std::snprintf(
            number, sizeof(number), "%.2f", static_cast<double>(value));
        ui.text(
            bounds(width, y, 0, 17).position -
                Vec2 { ui.measureText(number, textSize_).x, 0.0f },
            number,
            ink,
            textSize_);
    }
    const float cancelWidth = width * 0.31f;
    controls[cancelId - 1] = { cancelId, bounds(0, 492, cancelWidth, 30) };
    controls[saveId - 1] = {
        saveId,
        bounds(cancelWidth + 6.0f, 492, width - cancelWidth - 6.0f, 30),
        !nameEdit_.text().empty()
    };
    const auto interaction =
        ui.resolveControls("Maker custom mood", controls, focus_, navigation);
    focus_ = interaction.focused;
    if (focus_ != nameId && nameFocused_) blurName();
    const auto button = [&](UiControlId id,
                            std::string_view label,
                            bool accent = false) {
        const auto& region = controls[id - 1];
        const auto tone = accent ? uiControls::ButtonTone::Accent
                                 : uiControls::ButtonTone::Normal;
        const bool selected = accent && id != saveId;
        if (selected) {
            ui.buttonSurface(
                region.bounds,
                uiTheme::selectedField,
                focus_ == id ? uiTheme::brass : uiTheme::accent,
                scale);
            uiControls::selectionRule(
                ui, region.bounds, uiTheme::accent, scale);
        } else {
            (void)uiControls::button(
                ui,
                region.bounds,
                "",
                { .tone = tone,
                  .focused = focus_ == id,
                  .enabled = region.enabled,
                  .contentScale = scale * 0.7f });
        }
        const float textWidth = ui.measureText(label, textSize_).x;
        const float fitted = textSize_ *
            std::min(1.0f, (region.bounds.size.x - 6.0f * scale) / textWidth);
        ui.centeredText(
            region.bounds,
            label,
            selected
                ? uiTheme::ink
                : uiControls::buttonInk(tone, focus_ == id, region.enabled),
            fitted);
    };
    const auto activated = interaction.activated;
    for (std::size_t i = 0; i < lightingMoods.size(); ++i) {
        const auto preset = lightingMoods[i];
        const auto id = firstPreset + i;
        button(id, lightingMoodName(preset), palette == paletteFor(preset));
        if (activated == id) {
            lighting_.mood = preset;
            palette = paletteFor(preset);
        }
    }
    for (std::size_t i = 0; i < sections.size(); ++i)
        button(firstSection + i, sections[i].label, section_ == i);
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (!values[i]) continue;
        const auto minus = firstStep + i * 2;
        button(minus, "-");
        button(minus + 1, "+");
        if (activated == minus || activated == minus + 1) {
            const float maximum = i == 3 ? section.amountMax : section.colorMax;
            *values[i] = std::clamp(
                *values[i] + (activated == minus ? -0.05f : 0.05f),
                0.0f,
                maximum);
        }
    }
    const bool updating =
        std::ranges::any_of(library, [&](const NamedLightingMood& mood) {
            return sameLightingMoodName(mood.name, nameEdit_.text());
        });
    button(cancelId, "Cancel");
    button(saveId, updating ? "Update & apply" : "Save & apply", true);
    const UiRect messageBounds = bounds(0, 454, width, 35);
    if (!error_.empty() || updating) {
        ui.pushClip(messageBounds);
        auto position = messageBounds.position;
        const std::string_view message = error_.empty()
            ? std::string_view("Updates apply to every screen using this mood.")
            : std::string_view(error_);
        for (const auto& line :
             ui.wrapText(message, messageBounds.size.x, 13.0f * scale)) {
            ui.text(
                position,
                line,
                error_.empty() ? mutedInk : uiTheme::danger,
                13.0f * scale);
            position.y += 15.0f * scale;
        }
        ui.popClip();
    }
    ui.popClip();

    if (activated >= firstSection && activated < firstStep)
        section_ = activated - firstSection;
    if (activated == nameId && navigation.activate) {
        nameFocused_ = true;
        nameEdit_.selectAll();
    }
    if (activated == saveId) return Action::Save;
    if (activated == cancelId) return Action::Cancel;
    return Action::None;
}

} // namespace sokoban
