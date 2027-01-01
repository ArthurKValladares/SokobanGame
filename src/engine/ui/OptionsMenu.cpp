#include "engine/ui/OptionsMenu.hpp"

#include "engine/Flow.hpp"
#include "engine/GraphicsPresets.hpp"
#include "engine/Localization.hpp"
#include "engine/Lookup.hpp"
#include "engine/render/RenderResolution.hpp"
#include "engine/text/CommonText.hpp"
#include "engine/text/ShellText.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace sokoban {
namespace {

using Choice = OptionsMenuChoice;
using Kind = OptionsMenuRowKind;
using Page = OptionsMenuPage;
using Row = OptionsMenuRowId;
using Tone = OptionsMenuRowTone;

// ------------------------------------------------- What a row can be set to

constexpr std::array sampleCountChoices {
    Choice { 1, CommonText::Off },
    Choice { 2, Text::fixed("2x") },
    Choice { 4, Text::fixed("4x") },
    Choice { 8, Text::fixed("8x") },
};

constexpr std::array renderScaleChoices {
    Choice { 100, Text::fixed("100%") },
    Choice { 75, Text::fixed("75%") },
    Choice { 67, Text::fixed("67%") },
    Choice { 50, Text::fixed("50%") },
    Choice { 25, Text::fixed("25%") },
};

constexpr std::array frameRateLimitChoices {
    Choice { 0, ShellText::OptionsUnlimited },
    Choice { 30, Text::fixed("30 FPS") },
    Choice { 60, Text::fixed("60 FPS") },
    Choice { 120, Text::fixed("120 FPS") },
    Choice { 144, Text::fixed("144 FPS") },
    Choice { 240, Text::fixed("240 FPS") },
};

constexpr std::array qualityChoices {
    Choice { static_cast<int>(GraphicsQuality::Off), CommonText::Off },
    Choice { static_cast<int>(GraphicsQuality::Low), ShellText::OptionsQualityLow },
    Choice { static_cast<int>(GraphicsQuality::Medium), ShellText::OptionsQualityMedium },
    Choice { static_cast<int>(GraphicsQuality::High), ShellText::OptionsQualityHigh },
};

// The last shows that the settings below are the player's own mix. Choosing
// it changes nothing.
constexpr int customPreset = static_cast<int>(graphicsPresetCount);
constexpr std::array presetChoices {
    Choice { static_cast<int>(GraphicsPreset::Lowest), ShellText::OptionsQualityLowest },
    Choice { static_cast<int>(GraphicsPreset::Low), ShellText::OptionsQualityLow },
    Choice { static_cast<int>(GraphicsPreset::Medium), ShellText::OptionsQualityMedium },
    Choice { static_cast<int>(GraphicsPreset::High), ShellText::OptionsQualityHigh },
    Choice { customPreset, ShellText::OptionsCustom },
};

struct DisplayMode {
    Text label;
    bool fullscreen = false;
    bool maximized = false;
    int width = 0;
    int height = 0;
};

constexpr std::array displayModes {
    DisplayMode { .label = ShellText::OptionsFullscreen, .fullscreen = true },
    DisplayMode { .label = ShellText::OptionsMaximized, .maximized = true },
    DisplayMode { .label = Text::fixed("1920 x 1080"), .width = 1920, .height = 1080 },
    DisplayMode { .label = Text::fixed("1600 x 900"), .width = 1600, .height = 900 },
    DisplayMode { .label = Text::fixed("1280 x 720"), .width = 1280, .height = 720 },
    DisplayMode { .label = Text::fixed("1024 x 768"), .width = 1024, .height = 768 },
};
constexpr int defaultDisplayMode = 4;

// Each display mode by its place in the list.
constexpr auto displayChoices = [] {
    std::array<Choice, displayModes.size()> choices {};
    for (std::size_t index = 0; index < choices.size(); ++index)
        choices[index] = { static_cast<int>(index), displayModes[index].label };
    return choices;
}();

constexpr std::array bindingDeviceChoices {
    Choice { static_cast<int>(BindingDeviceClass::Keyboard), ShellText::OptionsKeyboard },
    Choice { static_cast<int>(BindingDeviceClass::Gamepad), ShellText::OptionsController },
};

constexpr std::array editorControlsSectionChoices {
    Choice { static_cast<int>(EditorControlsSection::Editing), ShellText::OptionsEditing },
    Choice { static_cast<int>(EditorControlsSection::Playtest), ShellText::OptionsPlaytest },
    Choice { static_cast<int>(EditorControlsSection::RecentTiles), ShellText::OptionsRecentTiles },
};

// The language list: "System default" as 0, then every available language
// under its own name, counted from 1 in the order they are offered. Row
// choices point into it, as they point into the fixed tables above, so it
// is rebuilt in place whenever rows are built.
std::span<const Choice> languageChoices()
{
    // Fixed storage: the menu is held to zero allocations a frame.
    static std::array<Choice, 48> choices;
    choices[0] = { 0, ShellText::OptionsLanguageSystem };
    const std::size_t count = std::min(localization::languageCount() + 1, choices.size());
    for (std::size_t index = 1; index < count; ++index)
        choices[index] = { static_cast<int>(index), Text::fixed(localization::languageAt(index - 1).name) };
    return { choices.data(), count };
}

// Empty for a row that is not a choice.
std::span<const Choice> choicesOf(Row row)
{
    switch (row) {
    case Row::Language: return languageChoices();
    case Row::GraphicsPreset: return presetChoices;
    case Row::ShadowQuality:
    case Row::WeatherQuality:
    case Row::FogQuality: return qualityChoices;
    case Row::AntiAliasing: return sampleCountChoices;
    case Row::FrameRateLimit: return frameRateLimitChoices;
    case Row::RenderScalePreset: return renderScaleChoices;
    case Row::Display: return displayChoices;
    case Row::BindingDevice: return bindingDeviceChoices;
    case Row::EditorControlsSection: return editorControlsSectionChoices;
    default: return {};
    }
}

int displayModeOf(const UserSettings& settings)
{
    const auto& video = settings.video;
    if (video.fullscreen) return 0;
    if (video.windowMaximized) return 1;
    const auto found = std::ranges::find_if(displayModes, [&](const DisplayMode& mode) {
        return mode.width == video.windowWidth && mode.height == video.windowHeight;
    });
    return found == displayModes.end() ? defaultDisplayMode : static_cast<int>(found - displayModes.begin());
}

int languageOf(const UserSettings& settings)
{
    if (settings.locale.language.empty()) return 0;
    for (std::size_t index = 0; index < localization::languageCount(); ++index) {
        if (localization::languageAt(index).tag == settings.locale.language) return static_cast<int>(index + 1);
    }
    // A saved language this build does not offer follows the system.
    return 0;
}

// The quality that a row chooses, or null.
template <typename Settings>
auto qualitySetting(Settings& settings, Row row) -> decltype(&settings.video.shadowQuality)
{
    switch (row) {
    case Row::ShadowQuality: return &settings.video.shadowQuality;
    case Row::WeatherQuality: return &settings.video.weatherQuality;
    case Row::FogQuality: return &settings.video.fogQuality;
    default: return nullptr;
    }
}

int presetOf(const UserSettings& settings)
{
    const auto preset = graphicsPresetOf(settings.video);
    return preset ? static_cast<int>(*preset) : customPreset;
}

int choiceOf(Row row, const OptionsMenuState& state, const UserSettings& settings)
{
    if (const auto* quality = qualitySetting(settings, row)) return static_cast<int>(*quality);
    switch (row) {
    case Row::Language: return languageOf(settings);
    case Row::GraphicsPreset: return presetOf(settings);
    case Row::AntiAliasing: return settings.video.antiAliasingSamples;
    case Row::FrameRateLimit: return settings.video.frameRateLimit;
    case Row::RenderScalePreset: return settings.video.renderScalePercent;
    case Row::Display: return displayModeOf(settings);
    case Row::BindingDevice: return static_cast<int>(state.controlsBindingDevice);
    case Row::EditorControlsSection: return static_cast<int>(state.editorControlsSection);
    default: return 0;
    }
}

void applyChoice(Row row, int value, OptionsMenuState& state, UserSettings& settings)
{
    auto& video = settings.video;
    if (auto* quality = qualitySetting(settings, row)) {
        *quality = static_cast<GraphicsQuality>(
            std::clamp(value, 0, static_cast<int>(qualityChoices.size()) - 1));
        return;
    }
    switch (row) {
    case Row::GraphicsPreset:
        if (value < 0 || value >= customPreset) break;
        applyGraphicsPreset(video, static_cast<GraphicsPreset>(value));
        state.customRenderScalePreview.reset();
        break;
    case Row::Language: {
        const auto index = static_cast<std::size_t>(value - 1);
        settings.locale.language = value >= 1 && index < localization::languageCount()
            ? localization::languageAt(index).tag : std::string_view {};
        break;
    }
    case Row::AntiAliasing: video.antiAliasingSamples = value; break;
    case Row::FrameRateLimit: video.frameRateLimit = value; break;
    case Row::RenderScalePreset:
        video.renderScalePercent = value;
        video.customRenderScale = false;
        state.customRenderScalePreview.reset();
        break;
    case Row::Display: {
        const auto& mode = displayModes[static_cast<std::size_t>(
            std::clamp(value, 0, static_cast<int>(displayModes.size()) - 1))];
        video.fullscreen = mode.fullscreen;
        if (mode.fullscreen) break;
        video.windowMaximized = mode.maximized;
        if (mode.maximized) break;
        video.windowWidth = mode.width;
        video.windowHeight = mode.height;
        break;
    }
    case Row::BindingDevice:
        state.controlsBindingDevice = value == static_cast<int>(BindingDeviceClass::Gamepad)
            ? BindingDeviceClass::Gamepad : BindingDeviceClass::Keyboard;
        break;
    case Row::EditorControlsSection:
        state.editorControlsSection = static_cast<EditorControlsSection>(
            std::clamp(value, 0, static_cast<int>(editorControlsSectionChoices.size()) - 1));
        break;
    default: break;
    }
}

int nextChoice(std::span<const Choice> choices, int current, int step)
{
    const auto found = std::ranges::find(choices, current, &Choice::value);
    const int index = found == choices.end() ? 0 : static_cast<int>(found - choices.begin());
    const int count = static_cast<int>(choices.size());
    return choices[static_cast<std::size_t>((index + step + count) % count)].value;
}

// The setting that a row turns on and off, or null.
template <typename Settings>
auto toggleSetting(Settings& settings, Row row) -> decltype(&settings.video.vsync)
{
    switch (row) {
    case Row::CustomRenderScale: return &settings.video.customRenderScale;
    case Row::AmbientOcclusion: return &settings.video.ambientOcclusion;
    case Row::WaterReflections: return &settings.video.waterReflections;
    case Row::Bloom: return &settings.video.bloom;
    case Row::BackgroundIslands: return &settings.video.backgroundIslands;
    case Row::PowerSaving: return &settings.video.powerSaving;
    case Row::Vsync: return &settings.video.vsync;
    case Row::AllowTearing: return &settings.video.allowTearing;
    default: return nullptr;
    }
}

// The setting that a slider moves as it is, or null. The two sliders of a
// percentage are handled where they are used.
template <typename Settings>
auto sliderSetting(Settings& settings, Row row) -> decltype(&settings.audio.masterVolume)
{
    switch (row) {
    case Row::MasterVolume: return &settings.audio.masterVolume;
    case Row::MusicVolume: return &settings.audio.musicVolume;
    case Row::SoundVolume: return &settings.audio.soundVolume;
    case Row::Exposure: return &settings.video.exposureEv;
    case Row::AmbientOcclusionStrength: return &settings.video.ambientOcclusionStrength;
    default: return nullptr;
    }
}

// Whether another setting rules a row out.
bool rowDisabled(const UserSettings& settings, Row row)
{
    return (row == Row::AllowTearing && settings.video.vsync) ||
        (row == Row::AmbientOcclusionStrength && !settings.video.ambientOcclusion);
}

// ------------------------------------------------------ The rows of a page

// UI order comes from the same definitions as names, contexts, and defaults.
constexpr auto orderedActionDefinitions = [] {
    auto definitions = inputActionDefinitions;
    std::ranges::sort(definitions, {}, &InputActionDefinition::menuOrder);
    return definitions;
}();

Row rowForAction(InputAction action)
{
    return static_cast<Row>(static_cast<int>(Row::MoveUp) + static_cast<int>(action));
}

OptionsMenuRow buttonRow(Row row, std::string_view label, Tone tone = Tone::Normal)
{
    return { .id = row, .kind = Kind::Button, .label = label, .tone = tone };
}

OptionsMenuRow backRow(bool atTheBottom = true)
{
    auto row = buttonRow(Row::Back, tr(CommonText::Back));
    row.flexibleSpaceBefore = atTheBottom;
    return row;
}

class RowBuilder {
public:
    RowBuilder(FrameArray<OptionsMenuRow>& rows, const OptionsMenuState& state, const UserSettings& settings,
        std::string_view filter)
        : rows_(rows)
        , state_(state)
        , settings_(settings)
        , filter_(filter)
    {
    }

    void build()
    {
        switch (state_.page) {
        case Page::Main: main(); break;
        case Page::Graphics: graphics(); break;
        case Page::Audio: audio(); break;
        case Page::Controls: controls(); break;
        case Page::EditorControls: editorControls(); break;
        case Page::QuitConfirmation:
            add(buttonRow(Row::CancelQuit, tr(CommonText::Cancel)));
            add(buttonRow(Row::ConfirmQuit, tr(ShellText::OptionsQuit), Tone::Danger));
            break;
#if SOKOBAN_ENABLE_DEBUG_UI
        case Page::Developer:
            add(buttonRow(Row::WipeSaves, "wipe off saves", Tone::Danger));
            add(backRow(false));
            break;
        case Page::WipeConfirmation:
            add(buttonRow(Row::CancelWipe, tr(CommonText::Cancel)));
            add(buttonRow(Row::ConfirmWipe, "wipe off saves", Tone::Danger));
            break;
#endif
        }
    }

private:
    void add(const OptionsMenuRow& row) { (void)rows_.push_back(row); }

    void addChoice(Row row, Kind kind, std::string_view label = {})
    {
        add({ .id = row, .kind = kind, .label = label, .choices = choicesOf(row),
            .choiceValue = choiceOf(row, state_, settings_) });
    }

    void addToggle(Row row, ShellText label)
    {
        add({ .id = row, .kind = Kind::Toggle, .label = tr(label),
            .toggleValue = *toggleSetting(settings_, row), .enabled = !rowDisabled(settings_, row) });
    }

    void addSlider(Row row, ShellText label)
    {
        add({ .id = row, .kind = Kind::Slider, .label = tr(label),
            .sliderValue = *sliderSetting(settings_, row), .enabled = !rowDisabled(settings_, row) });
    }

    void main()
    {
        add(buttonRow(Row::Graphics, tr(ShellText::OptionsGraphics)));
        add(buttonRow(Row::Audio, tr(ShellText::OptionsAudio)));
        add(buttonRow(Row::Controls, tr(ShellText::OptionsControls)));
        if (state_.allowTitleExit) add(buttonRow(Row::ExitToTitle, tr(ShellText::OptionsStartMenu)));
#if SOKOBAN_ENABLE_DEBUG_UI
        add(buttonRow(Row::Developer, "Developer Menu"));
#endif
        add({
            .id = Row::UiScale,
            .kind = Kind::Slider,
            .label = tr(ShellText::OptionsUiScale),
            .sliderValue = settings_.video.uiScale(),
            .sliderMinimum = config::minimumUiScalePercent / 100.0f,
            .sliderMaximum = config::maximumUiScalePercent / 100.0f,
        });
        addChoice(Row::Language, Kind::StepperChoice, tr(ShellText::OptionsLanguage));
        add(backRow(false));
        auto quit = buttonRow(Row::Quit, tr(ShellText::OptionsQuitGame), Tone::Danger);
        quit.flexibleSpaceBefore = true;
        quit.dividerBefore = true;
        add(quit);
    }

    void graphics()
    {
        const auto& video = settings_.video;
        addChoice(Row::GraphicsPreset, Kind::SegmentedChoice, tr(ShellText::OptionsQuality));
        addChoice(Row::FrameRateLimit, Kind::StepperChoice, tr(ShellText::OptionsFrameRateLimit));
        addToggle(Row::PowerSaving, ShellText::OptionsPowerSaving);
        addChoice(Row::AntiAliasing, Kind::SegmentedChoice, tr(ShellText::OptionsAntiAliasing));
        addChoice(Row::RenderScalePreset, Kind::SegmentedChoice, tr(ShellText::OptionsRenderScale));
        add({
            .id = Row::CustomRenderScale,
            .kind = Kind::CustomRenderScale,
            .label = tr(ShellText::OptionsCustom),
            .sliderValue = static_cast<float>(
                state_.customRenderScalePreview.value_or(video.customRenderScalePercent)) / 100.0f,
            .sliderMinimum = minimumRenderScalePercent / 100.0f,
            .sliderMaximum = maximumRenderScalePercent / 100.0f,
            .toggleValue = video.customRenderScale,
            .enabled = video.customRenderScale,
        });
        addChoice(Row::ShadowQuality, Kind::SegmentedChoice, tr(ShellText::OptionsShadows));
        addChoice(Row::WeatherQuality, Kind::SegmentedChoice, tr(ShellText::OptionsWeather));
        addChoice(Row::FogQuality, Kind::SegmentedChoice, tr(ShellText::OptionsFog));
        addToggle(Row::WaterReflections, ShellText::OptionsWaterReflections);
        addToggle(Row::Bloom, ShellText::OptionsBloom);
        addToggle(Row::BackgroundIslands, ShellText::OptionsBackgroundIslands);
        addToggle(Row::AmbientOcclusion, ShellText::OptionsAmbientOcclusion);
        addSlider(Row::AmbientOcclusionStrength, ShellText::OptionsAoStrength);
        addToggle(Row::Vsync, ShellText::OptionsVsync);
        addToggle(Row::AllowTearing, ShellText::OptionsAllowTearing);
        add({
            .id = Row::Exposure,
            .kind = Kind::Slider,
            .label = tr(ShellText::OptionsExposure),
            .sliderValue = video.exposureEv,
            .sliderMinimum = minimumExposureEv,
            .sliderMaximum = maximumExposureEv,
            .sliderDisplay = OptionsMenuSliderDisplay::ExposureEv,
        });
        addChoice(Row::Display, Kind::StepperChoice, tr(ShellText::OptionsDisplay));
        add(backRow());
    }

    void audio()
    {
        addSlider(Row::MasterVolume, ShellText::OptionsMasterVolume);
        addSlider(Row::MusicVolume, ShellText::OptionsMusicVolume);
        addSlider(Row::SoundVolume, ShellText::OptionsSoundVolume);
        add(backRow());
    }

    // The bindings of one group that the search field lets through.
    void addBindings(InputActionGroup group)
    {
        for (const auto& definition : orderedActionDefinitions) {
            const auto label = inputActionLabel(definition.action);
            if (definition.group != group || !matchesSearchTerms(label, filter_)) continue;
            add({ .id = rowForAction(definition.action), .kind = Kind::Binding, .label = label,
                .tone = state_.capturingAction == definition.action ? Tone::Accent : Tone::Normal });
        }
    }

    void controls()
    {
        addChoice(Row::BindingDevice, Kind::Tabs);
        addBindings(InputActionGroup::Controls);
        auto reset = buttonRow(Row::ResetBindings, tr(ShellText::OptionsResetToDefaults));
        reset.flexibleSpaceBefore = true;
        add(reset);
#if SOKOBAN_ENABLE_DEBUG_UI
        if (state_.controlsBindingDevice == BindingDeviceClass::Keyboard)
            add(buttonRow(Row::EditorControls, tr(ShellText::OptionsEditorControls)));
#endif
        add(backRow(false));
    }

    void editorControls()
    {
        constexpr std::array groups {
            InputActionGroup::EditorEditing,
            InputActionGroup::EditorPlaytest,
            InputActionGroup::EditorRecentTiles,
        };
        addChoice(Row::EditorControlsSection, Kind::Tabs);
        addBindings(groups[static_cast<std::size_t>(state_.editorControlsSection)]);
        add(backRow());
    }

    FrameArray<OptionsMenuRow>& rows_;
    const OptionsMenuState& state_;
    const UserSettings& settings_;
    std::string_view filter_;
};

// --------------------------------------------------- What an intent changes

void setPage(OptionsMenuState& state, Page page)
{
    state.page = page;
    state.selectedRow = 0;
    state.capturingAction.reset();
    state.customRenderScalePreview.reset();
    state.controlsFilter.clear();
#if SOKOBAN_ENABLE_DEBUG_UI
    state.wipeError.clear();
#endif
}

// The page that Back leads to. The main page is the last.
Page pageBefore(Page page)
{
    if (page == Page::EditorControls) return Page::Controls;
#if SOKOBAN_ENABLE_DEBUG_UI
    if (page == Page::WipeConfirmation) return Page::Developer;
#endif
    return Page::Main;
}

void goBack(OptionsMenuState& state)
{
    if (state.page == Page::Main) state.open = false;
    else setPage(state, pageBefore(state.page));
}

std::optional<Row> selectedRowId(const OptionsMenuState& state, const UserSettings& settings)
{
    const auto rows = optionsMenuRows(state, settings);
    const auto index = static_cast<std::size_t>(state.selectedRow);
    return index < rows.size() ? std::optional(rows[index].id) : std::nullopt;
}

std::optional<OptionsAction> changedSettings(UserSettings settings, UserSettings current)
{
    settings.normalize();
    current.normalize();
    if (settings == current) return std::nullopt;
    return options::SettingsChanged { std::move(settings) };
}

// The page that a button opens.
std::optional<Page> pageOpenedBy(Row row)
{
    switch (row) {
    case Row::Graphics: return Page::Graphics;
    case Row::Audio: return Page::Audio;
    case Row::Controls: return Page::Controls;
    case Row::EditorControls: return Page::EditorControls;
    case Row::Quit: return Page::QuitConfirmation;
    case Row::CancelQuit: return Page::Main;
#if SOKOBAN_ENABLE_DEBUG_UI
    case Row::Developer:
    case Row::CancelWipe: return Page::Developer;
    case Row::WipeSaves: return Page::WipeConfirmation;
#endif
    default: return std::nullopt;
    }
}

// Applies one intent to a copy of the menu's state. A change of the settings
// goes out as an action, since the menu does not own them.
struct Reducer {
    const UserSettings& current;
    OptionsMenuReduction result;
    OptionsMenuState& state = result.state;

    void operator()(const options::intent::Open& open)
    {
        state.open = true;
        state.allowTitleExit = open.allowTitleExit;
        setPage(state, Page::Main);
    }

    void operator()(const options::intent::Close&)
    {
        state.open = false;
        setPage(state, Page::Main);
    }

    void operator()(const options::intent::Back&)
    {
        if (!state.open) return;
        if (state.capturingAction) state.capturingAction.reset();
        else goBack(state);
    }

    void operator()(const options::intent::RequestQuitConfirmation&)
    {
        state.open = true;
        setPage(state, Page::QuitConfirmation);
    }

    void operator()(const options::intent::Navigate& navigation)
    {
        if (state.capturingAction || navigation.direction == 0) return;
        const int count = static_cast<int>(optionsMenuRows(state, current).size());
        if (count != 0) state.selectedRow = (state.selectedRow + (navigation.direction < 0 ? -1 : 1) + count) % count;
    }

    void operator()(const options::intent::AdjustSelected& adjustment)
    {
        if (state.capturingAction || adjustment.direction == 0) return;
        if (const auto row = selectedRowId(state, current)) adjust(*row, adjustment.direction < 0 ? -1 : 1);
    }

    void operator()(const options::intent::ActivateSelected&)
    {
        if (state.capturingAction) return;
        if (const auto row = selectedRowId(state, current)) activate(*row);
    }

    void operator()(const options::intent::ActivateRow& activation) { activate(activation.row); }

    void operator()(const options::intent::SelectChoice& selection) { choose(selection.row, selection.value); }

    void operator()(const options::intent::SetToggle& toggle) { setToggle(toggle.row, toggle.value); }

    void operator()(const options::intent::SetSlider& slider)
    {
        UserSettings settings = current;
        if (slider.row == Row::UiScale) {
            if (!state.open || state.page != Page::Main || !slider.commit || !std::isfinite(slider.value)) return;
            const auto rows = optionsMenuRows(state, current);
            state.selectedRow = static_cast<int>(
                std::ranges::find(rows, slider.row, &OptionsMenuRow::id) - rows.begin());
            settings.video.uiScalePercent = static_cast<int>(std::round(std::clamp(slider.value * 100.0f,
                static_cast<float>(config::minimumUiScalePercent),
                static_cast<float>(config::maximumUiScalePercent))));
        } else if (slider.row == Row::CustomRenderScale) {
            const int percent = normalizedRenderScalePercent(static_cast<int>(std::round(slider.value * 100.0f)));
            if (!slider.commit) {
                state.customRenderScalePreview = percent;
                return;
            }
            settings.video.customRenderScalePercent = percent;
            state.customRenderScalePreview.reset();
        } else {
            float* const value = sliderSetting(settings, slider.row);
            if (!value || rowDisabled(settings, slider.row)) return;
            *value = slider.value;
        }
        change(std::move(settings));
    }

    void operator()(const options::intent::ProvideBinding& provided)
    {
        if (!state.capturingAction) return;
        if (const auto* key = std::get_if<KeyboardBinding>(&provided.binding); key && key->scancode == "Escape")
            return;
        if (const auto* button = std::get_if<GamepadButtonBinding>(&provided.binding);
            button && button->button == "start") {
            state.capturingAction.reset();
            result.sound = UiSound::Back;
            return;
        }
        if (bindingDeviceClass(provided.binding) != state.controlsBindingDevice) return;
        const InputAction action = *std::exchange(state.capturingAction, std::nullopt);
        UserSettings settings = current;
        assignBinding(settings.input, action, provided.binding);
        result.sound = contains(settings.input.forAction(action), provided.binding)
            ? UiSound::BindingAccepted : UiSound::Error;
        change(std::move(settings));
    }

    void operator()(const options::intent::SetControlsFilter& filter)
    {
        if (!state.open || !optionsPageHasBindings(state.page) || state.capturingAction ||
            state.controlsFilter == filter.query) {
            return;
        }
        // Stay on the selected binding while it matches; else go to the first.
        const auto selection = selectedRowId(state, current);
        state.controlsFilter = filter.query;
        const auto rows = optionsMenuRows(state, current);
        const auto isBinding = [](const OptionsMenuRow& row) { return row.kind == Kind::Binding; };
        auto selected = std::ranges::find_if(
            rows, [&](const OptionsMenuRow& row) { return isBinding(row) && row.id == selection; });
        if (selected == rows.end()) selected = std::ranges::find_if(rows, isBinding);
        state.selectedRow = selected == rows.end() ? 0 : static_cast<int>(selected - rows.begin());
    }

private:
    void change(UserSettings settings) { result.action = changedSettings(std::move(settings), current); }

    void choose(Row row, int value)
    {
        UserSettings settings = current;
        applyChoice(row, value, state, settings);
        change(std::move(settings));
    }

    void setToggle(Row row, bool value)
    {
        UserSettings settings = current;
        bool* const setting = toggleSetting(settings, row);
        if (!setting || rowDisabled(settings, row)) return;
        *setting = value;
        if (row == Row::CustomRenderScale) state.customRenderScalePreview.reset();
        change(std::move(settings));
    }

    void adjust(Row row, int step)
    {
        if (const auto choices = choicesOf(row); !choices.empty()) {
            choose(row, nextChoice(choices, choiceOf(row, state, current), step));
            return;
        }
        UserSettings settings = current;
        if (row == Row::UiScale) {
            settings.video.uiScalePercent += 5 * step;
        } else if (row == Row::CustomRenderScale) {
            if (!settings.video.customRenderScale) return;
            settings.video.customRenderScalePercent += step;
        } else {
            float* const value = sliderSetting(settings, row);
            if (!value || rowDisabled(settings, row)) return;
            *value += static_cast<float>(step) * (row == Row::Exposure ? 0.25f : 0.05f);
        }
        change(std::move(settings));
    }

    void activate(Row row)
    {
        if (const auto action = optionsRowAction(row)) {
            state.capturingAction = action;
        } else if (const auto page = pageOpenedBy(row)) {
            setPage(state, *page);
        } else if (const bool* toggle = toggleSetting(current, row)) {
            setToggle(row, !*toggle);
        } else if (row == Row::Back) {
            goBack(state);
        } else if (row == Row::ExitToTitle) {
            result.action = options::ExitToTitle {};
        } else if (row == Row::ConfirmQuit) {
            result.action = options::Quit {};
        } else if (row == Row::ResetBindings) {
            UserSettings settings = current;
            settings.input = defaultInputBindings();
            if (settings.input != current.input) change(std::move(settings));
#if SOKOBAN_ENABLE_DEBUG_UI
        } else if (row == Row::ConfirmWipe && state.open && state.page == Page::WipeConfirmation) {
            setPage(state, Page::Developer);
            result.action = options::WipeSaves {};
#endif
        }
    }
};

// The sound of an intent that did something.
std::optional<UiSound> soundOf(const OptionsMenuIntent& intent, const OptionsMenuState& before,
    const OptionsMenuReduction& result, const UserSettings& settings)
{
    using Sound = std::optional<UiSound>;
    const OptionsMenuState& after = result.state;
    const auto when = [](bool condition, UiSound sound) { return condition ? Sound(sound) : std::nullopt; };
    const auto adjusted = [&] {
        return when(result.action || after.controlsBindingDevice != before.controlsBindingDevice ||
            after.editorControlsSection != before.editorControlsSection, UiSound::Adjust);
    };
    const auto activated = [&](std::optional<Row> row) -> Sound {
        if (!result.action && after.page == before.page && after.open == before.open &&
            after.capturingAction == before.capturingAction) {
            return std::nullopt;
        }
        if (row == Row::Back || row == Row::CancelQuit) return UiSound::Back;
#if SOKOBAN_ENABLE_DEBUG_UI
        if (row == Row::CancelWipe) return UiSound::Back;
#endif
        return row && toggleSetting(settings, *row) ? UiSound::Adjust : UiSound::Confirm;
    };
    return std::visit(flow::Overloaded {
        [&](const options::intent::Navigate&) {
            return when(after.selectedRow != before.selectedRow, UiSound::Navigate);
        },
        [&](const options::intent::Back&) { return when(after != before, UiSound::Back); },
        [&](const options::intent::SetSlider& slider) {
            return when(slider.feedback &&
                (result.action || after.customRenderScalePreview != before.customRenderScalePreview),
                UiSound::Adjust);
        },
        [&](const options::intent::AdjustSelected&) { return adjusted(); },
        [&](const options::intent::SelectChoice&) { return adjusted(); },
        [&](const options::intent::SetToggle&) { return adjusted(); },
        [&](const options::intent::ActivateRow& activation) { return activated(activation.row); },
        [&](const options::intent::ActivateSelected&) { return activated(selectedRowId(before, settings)); },
        [&](const options::intent::RequestQuitConfirmation&) { return activated(std::nullopt); },
        [](const auto&) { return Sound {}; },
    }, intent);
}

} // namespace

bool optionsPageHasBindings(OptionsMenuPage page)
{
    return page == Page::Controls || page == Page::EditorControls;
}

std::optional<InputAction> optionsRowAction(OptionsMenuRowId row)
{
    const int index = static_cast<int>(row) - static_cast<int>(Row::MoveUp);
    if (index < 0 || index >= static_cast<int>(inputActionCount)) return std::nullopt;
    const auto& definition = inputActionDefinitions[static_cast<std::size_t>(index)];
    return definition.group == InputActionGroup::Hidden ? std::nullopt : std::optional(definition.action);
}

FrameArray<OptionsMenuRow> optionsMenuRows(
    const OptionsMenuState& state, const UserSettings& settings, FrameArena* arena, std::string_view filter)
{
    FrameArray<OptionsMenuRow> rows(arena, 64);
    RowBuilder(rows, state, settings, filter).build();
    return rows;
}

FrameArray<OptionsMenuRow> optionsMenuRows(
    const OptionsMenuState& state, const UserSettings& settings, FrameArena* arena)
{
    return optionsMenuRows(state, settings, arena, state.controlsFilter);
}

OptionsMenuReduction reduceOptionsMenu(
    const OptionsMenuState& state,
    const UserSettings& settings,
    const OptionsMenuIntent& intent)
{
    Reducer reducer { settings, { .state = state } };
    std::visit(reducer, intent);
    OptionsMenuReduction& result = reducer.result;
    const int rows = static_cast<int>(optionsMenuRows(result.state, settings).size());
    result.state.selectedRow = std::clamp(result.state.selectedRow, 0, std::max(rows - 1, 0));
    if (!result.sound) result.sound = soundOf(intent, state, result, settings);
    return std::move(result);
}

void OptionsMenu::open(bool allowTitleExit)
{
    (void)dispatch({}, options::intent::Open { .allowTitleExit = allowTitleExit });
}

void OptionsMenu::close()
{
    (void)dispatch({}, options::intent::Close {});
}

void OptionsMenu::back()
{
    (void)dispatch({}, options::intent::Back {});
}

void OptionsMenu::requestQuitConfirmation()
{
    (void)dispatch({}, options::intent::RequestQuitConfirmation {});
}

#if SOKOBAN_ENABLE_DEBUG_UI
void OptionsMenu::setWipeError(std::string message)
{
    state_.wipeError = std::move(message);
    if (!state_.wipeError.empty()) sounds_.push(UiSound::Error);
}
#endif

std::optional<OptionsAction> OptionsMenu::handleInput(
    const UserSettings& settings,
    const OptionsMenuInput& input)
{
    if (!input.up && !input.down && !input.left && !input.right && !input.confirm) return std::nullopt;
    UserSettings current = settings;
    std::optional<OptionsAction> action;
    const auto apply = [&](bool pressed, const OptionsMenuIntent& intent) {
        if (!pressed) return;
        if (auto next = dispatch(current, intent)) {
            if (const auto* changed = std::get_if<options::SettingsChanged>(&*next)) current = changed->settings;
            action = std::move(next);
        }
    };
    apply(input.up, options::intent::Navigate { -1 });
    apply(input.down, options::intent::Navigate { 1 });
    apply(input.left, options::intent::AdjustSelected { -1 });
    apply(input.right, options::intent::AdjustSelected { 1 });
    apply(input.confirm, options::intent::ActivateSelected {});
    return action;
}

std::optional<OptionsAction> OptionsMenu::dispatch(
    const UserSettings& settings,
    const OptionsMenuIntent& intent)
{
    OptionsMenuReduction reduction = reduceOptionsMenu(state_, settings, intent);
    if (reduction.sound) sounds_.push(*reduction.sound);
    state_ = std::move(reduction.state);
    return std::move(reduction.action);
}

std::optional<OptionsAction> OptionsMenu::provideBindingCandidate(
    const UserSettings& settings,
    const InputBinding& candidate)
{
    return dispatch(settings, options::intent::ProvideBinding { candidate });
}

} // namespace sokoban
