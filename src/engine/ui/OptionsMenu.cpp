#include "engine/ui/OptionsMenu.hpp"

#include "engine/ui/InputPrompts.hpp"

#include "engine/Flow.hpp"
#include "engine/Localization.hpp"
#include "engine/render/RenderResolution.hpp"
#include "engine/text/CommonText.hpp"
#include "engine/text/ShellText.hpp"
#include "engine/ui/MenuKit.hpp"
#include "engine/ui/Ui.hpp"
#include "engine/ui/UiControls.hpp"
#include "engine/ui/UiLayout.hpp"
#include "engine/ui/UiTheme.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>

namespace sokoban {
namespace {

constexpr std::array sampleCountChoices {
    OptionsMenuChoice { 1, CommonText::Off },
    OptionsMenuChoice { 2, Text::fixed("2x") },
    OptionsMenuChoice { 4, Text::fixed("4x") },
    OptionsMenuChoice { 8, Text::fixed("8x") },
};

constexpr std::array renderScaleChoices {
    OptionsMenuChoice { 100, Text::fixed("100%") },
    OptionsMenuChoice { 75, Text::fixed("75%") },
    OptionsMenuChoice { 67, Text::fixed("67%") },
    OptionsMenuChoice { 50, Text::fixed("50%") },
    OptionsMenuChoice { 25, Text::fixed("25%") },
};

constexpr std::array frameRateLimitChoices {
    OptionsMenuChoice { 0, ShellText::OptionsUnlimited },
    OptionsMenuChoice { 30, Text::fixed("30 FPS") },
    OptionsMenuChoice { 60, Text::fixed("60 FPS") },
    OptionsMenuChoice { 120, Text::fixed("120 FPS") },
    OptionsMenuChoice { 144, Text::fixed("144 FPS") },
    OptionsMenuChoice { 240, Text::fixed("240 FPS") },
};

struct DisplayMode {
    OptionsMenuChoice choice;
    bool fullscreen = false;
    bool maximized = false;
    int width = 1280;
    int height = 720;
};

constexpr std::array displayModes {
    DisplayMode { { 0, ShellText::OptionsFullscreen }, true, false, 0, 0 },
    DisplayMode { { 1, ShellText::OptionsMaximized }, false, true, 0, 0 },
    DisplayMode { { 2, Text::fixed("1920 x 1080") }, false, false, 1920, 1080 },
    DisplayMode { { 3, Text::fixed("1600 x 900") }, false, false, 1600, 900 },
    DisplayMode { { 4, Text::fixed("1280 x 720") }, false, false, 1280, 720 },
    DisplayMode { { 5, Text::fixed("1024 x 768") }, false, false, 1024, 768 },
};

constexpr std::array displayChoices {
    displayModes[0].choice, displayModes[1].choice, displayModes[2].choice,
    displayModes[3].choice, displayModes[4].choice, displayModes[5].choice,
};

constexpr std::array bindingDeviceChoices {
    OptionsMenuChoice { 0, ShellText::OptionsKeyboard },
    OptionsMenuChoice { 1, ShellText::OptionsController },
};

int bindingDeviceChoice(BindingDeviceClass deviceClass)
{
    return deviceClass == BindingDeviceClass::Keyboard ? 0 : 1;
}

BindingDeviceClass bindingDeviceFromChoice(int value)
{
    return value == 1 ? BindingDeviceClass::Gamepad
                      : BindingDeviceClass::Keyboard;
}

// UI order comes from the same definitions as names, contexts, and defaults.
constexpr auto orderedActionDefinitions = [] {
    auto definitions = inputActionDefinitions;
    std::ranges::sort(definitions, {}, &InputActionDefinition::menuOrder);
    return definitions;
}();

OptionsMenuRowId rowForAction(InputAction action)
{
    return static_cast<OptionsMenuRowId>(
        static_cast<int>(OptionsMenuRowId::MoveUp) + static_cast<int>(action));
}

InputActionGroup editorActionGroup(EditorControlsSection section)
{
    switch (section) {
    case EditorControlsSection::Editing:
        return InputActionGroup::EditorEditing;
    case EditorControlsSection::Playtest:
        return InputActionGroup::EditorPlaytest;
    case EditorControlsSection::RecentTiles:
        return InputActionGroup::EditorRecentTiles;
    }
    return InputActionGroup::Hidden;
}

constexpr std::array editorControlsSectionChoices {
    OptionsMenuChoice { 0, ShellText::OptionsEditing },
    OptionsMenuChoice { 1, ShellText::OptionsPlaytest },
    OptionsMenuChoice { 2, ShellText::OptionsRecentTiles },
};

int editorControlsSectionChoice(EditorControlsSection section)
{
    return static_cast<int>(section);
}

EditorControlsSection editorControlsSectionFromChoice(int value)
{
    return static_cast<EditorControlsSection>(std::clamp(
        value, 0, static_cast<int>(editorControlsSectionChoices.size()) - 1));
}

int displayIndex(const UserSettings& settings)
{
    if (settings.video.fullscreen) {
        return 0;
    }
    if (settings.video.windowMaximized) {
        return 1;
    }
    for (std::size_t index = 2; index < displayModes.size(); ++index) {
        if (displayModes[index].width == settings.video.windowWidth &&
            displayModes[index].height == settings.video.windowHeight) {
            return static_cast<int>(index);
        }
    }
    return 4;
}

std::optional<InputAction> actionForRow(OptionsMenuRowId row)
{
    const int index =
        static_cast<int>(row) - static_cast<int>(OptionsMenuRowId::MoveUp);
    if (index < 0 || index >= static_cast<int>(inputActionCount))
        return std::nullopt;
    const auto& definition =
        inputActionDefinitions[static_cast<std::size_t>(index)];
    return definition.group == InputActionGroup::Hidden
        ? std::nullopt
        : std::optional<InputAction>(definition.action);
}

void setPage(OptionsMenuState& state, OptionsMenuPage page)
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

void normalizeSelection(OptionsMenuState& state, const UserSettings& settings)
{
    const int count = static_cast<int>(optionsMenuRows(state, settings).size());
    if (count == 0) {
        state.selectedRow = 0;
        return;
    }
    state.selectedRow = std::clamp(state.selectedRow, 0, count - 1);
}

std::optional<OptionsMenuRowId> selectedRowId(
    const OptionsMenuState& state,
    const UserSettings& settings)
{
    const std::vector<OptionsMenuRow> rows = optionsMenuRows(state, settings);
    if (state.selectedRow < 0 ||
        state.selectedRow >= static_cast<int>(rows.size())) {
        return std::nullopt;
    }
    return rows[static_cast<std::size_t>(state.selectedRow)].id;
}

std::optional<OptionsAction> changedSettings(
    UserSettings settings,
    UserSettings current)
{
    settings.normalize();
    current.normalize();
    if (settings == current) {
        return std::nullopt;
    }
    return options::SettingsChanged { std::move(settings) };
}

void applyDisplayMode(UserSettings& settings, int index)
{
    const DisplayMode& mode = displayModes[static_cast<std::size_t>(
        std::clamp(index, 0, static_cast<int>(displayModes.size()) - 1))];
    settings.video.fullscreen = mode.fullscreen;
    if (!mode.fullscreen) {
        settings.video.windowMaximized = mode.maximized;
        if (!mode.maximized) {
            settings.video.windowWidth = mode.width;
            settings.video.windowHeight = mode.height;
        }
    }
}

// The language list: "System default" as 0, then every available language
// under its own name, counted from 1 in the order they are offered. Row
// choices point into it, as they point into the fixed tables above, so it
// is rebuilt in place whenever rows are built.
std::span<const OptionsMenuChoice> languageChoices()
{
    // Fixed storage: the menu is held to zero allocations a frame.
    static std::array<OptionsMenuChoice, 48> choices;
    std::size_t count = 0;
    choices[count++] = { 0, ShellText::OptionsLanguageSystem };
    const std::size_t languages = localization::languageCount();
    for (std::size_t i = 0; i < languages && count < choices.size(); ++i) {
        choices[count] = { static_cast<int>(count),
                           Text::fixed(localization::languageAt(i).name) };
        ++count;
    }
    return { choices.data(), count };
}

int languageChoiceValue(const UserSettings& settings)
{
    if (settings.locale.language.empty()) return 0;
    const std::size_t languages = localization::languageCount();
    for (std::size_t i = 0; i < languages; ++i) {
        if (localization::languageAt(i).tag == settings.locale.language) {
            return static_cast<int>(i + 1);
        }
    }
    // A saved language this build does not offer follows the system.
    return 0;
}

std::string languageForChoice(int value)
{
    const auto index = static_cast<std::size_t>(value - 1);
    return value >= 1 && index < localization::languageCount()
        ? std::string(localization::languageAt(index).tag)
        : std::string();
}

int cycleChoice(
    std::span<const OptionsMenuChoice> choices,
    int current,
    int direction)
{
    auto found = std::ranges::find(choices, current, &OptionsMenuChoice::value);
    int index = found == choices.end()
        ? 0
        : static_cast<int>(std::distance(choices.begin(), found));
    index =
        (index + (direction < 0 ? -1 : 1) + static_cast<int>(choices.size())) %
        static_cast<int>(choices.size());
    return choices[static_cast<std::size_t>(index)].value;
}

std::optional<OptionsAction> activateRow(
    OptionsMenuState& state,
    const UserSettings& current,
    OptionsMenuRowId row)
{
    if (const auto action = actionForRow(row)) {
        state.capturingAction = action;
        return std::nullopt;
    }
    UserSettings settings = current;
    switch (row) {
    case OptionsMenuRowId::Graphics:
        setPage(state, OptionsMenuPage::Graphics);
        break;
    case OptionsMenuRowId::Audio:
        setPage(state, OptionsMenuPage::Audio);
        break;
    case OptionsMenuRowId::Controls:
        setPage(state, OptionsMenuPage::Controls);
        break;
    case OptionsMenuRowId::EditorControls:
        setPage(state, OptionsMenuPage::EditorControls);
        break;
    case OptionsMenuRowId::ExitToTitle:
        return options::ExitToTitle {};
    case OptionsMenuRowId::Quit:
        setPage(state, OptionsMenuPage::QuitConfirmation);
        break;
#if SOKOBAN_ENABLE_DEBUG_UI
    case OptionsMenuRowId::Developer:
        setPage(state, OptionsMenuPage::Developer);
        break;
    case OptionsMenuRowId::WipeSaves:
        setPage(state, OptionsMenuPage::WipeConfirmation);
        break;
    case OptionsMenuRowId::CancelWipe:
        setPage(state, OptionsMenuPage::Developer);
        break;
    case OptionsMenuRowId::ConfirmWipe:
        if (state.open && state.page == OptionsMenuPage::WipeConfirmation) {
            setPage(state, OptionsMenuPage::Developer);
            return options::WipeSaves {};
        }
        break;
#endif
    case OptionsMenuRowId::CustomRenderScale:
        settings.video.customRenderScale = !settings.video.customRenderScale;
        state.customRenderScalePreview.reset();
        return changedSettings(std::move(settings), current);
    case OptionsMenuRowId::Exposure:
        break;
    case OptionsMenuRowId::AmbientOcclusion:
        settings.video.ambientOcclusion = !settings.video.ambientOcclusion;
        return changedSettings(std::move(settings), current);
    case OptionsMenuRowId::Vsync:
        settings.video.vsync = !settings.video.vsync;
        return changedSettings(std::move(settings), current);
    case OptionsMenuRowId::AllowTearing:
        if (!settings.video.vsync) {
            settings.video.allowTearing = !settings.video.allowTearing;
            return changedSettings(std::move(settings), current);
        }
        break;
    case OptionsMenuRowId::ResetBindings:
        if (!(settings.input == defaultInputBindings())) {
            settings.input = defaultInputBindings();
            return changedSettings(std::move(settings), current);
        }
        break;
    case OptionsMenuRowId::Back:
        if (state.page == OptionsMenuPage::Main) {
            state.open = false;
            break;
        }
        setPage(
            state,
            state.page == OptionsMenuPage::EditorControls
                ? OptionsMenuPage::Controls
                : OptionsMenuPage::Main);
        break;
    case OptionsMenuRowId::CancelQuit:
        setPage(state, OptionsMenuPage::Main);
        break;
    case OptionsMenuRowId::ConfirmQuit:
        return options::Quit {};
    case OptionsMenuRowId::AntiAliasing:
    case OptionsMenuRowId::FrameRateLimit:
    case OptionsMenuRowId::RenderScalePreset:
    case OptionsMenuRowId::AmbientOcclusionStrength:
    case OptionsMenuRowId::Display:
    case OptionsMenuRowId::MasterVolume:
    case OptionsMenuRowId::MusicVolume:
    case OptionsMenuRowId::SoundVolume:
    case OptionsMenuRowId::BindingDevice:
    case OptionsMenuRowId::EditorControlsSection:
    default:
        break;
    }
    return std::nullopt;
}

std::optional<OptionsAction> adjustRow(
    OptionsMenuState& state,
    const UserSettings& current,
    OptionsMenuRowId row,
    int direction)
{
    if (direction == 0) {
        return std::nullopt;
    }
    UserSettings settings = current;
    switch (row) {
    case OptionsMenuRowId::UiScale:
        settings.video.uiScalePercent += direction < 0 ? -5 : 5;
        break;
    case OptionsMenuRowId::Language:
        settings.locale.language = languageForChoice(cycleChoice(
            languageChoices(), languageChoiceValue(settings), direction));
        break;
    case OptionsMenuRowId::AntiAliasing:
        settings.video.antiAliasingSamples = cycleChoice(
            sampleCountChoices, settings.video.antiAliasingSamples, direction);
        break;
    case OptionsMenuRowId::FrameRateLimit:
        settings.video.frameRateLimit = cycleChoice(
            frameRateLimitChoices, settings.video.frameRateLimit, direction);
        break;
    case OptionsMenuRowId::RenderScalePreset:
        settings.video.renderScalePercent = cycleChoice(
            renderScaleChoices, settings.video.renderScalePercent, direction);
        settings.video.customRenderScale = false;
        state.customRenderScalePreview.reset();
        break;
    case OptionsMenuRowId::CustomRenderScale:
        if (!settings.video.customRenderScale) {
            return std::nullopt;
        }
        settings.video.customRenderScalePercent += direction < 0 ? -1 : 1;
        break;
    case OptionsMenuRowId::Exposure:
        settings.video.exposureEv += direction < 0 ? -0.25f : 0.25f;
        break;
    case OptionsMenuRowId::Display:
        applyDisplayMode(
            settings,
            cycleChoice(displayChoices, displayIndex(settings), direction));
        break;
    case OptionsMenuRowId::MasterVolume:
        settings.audio.masterVolume += direction < 0 ? -0.05f : 0.05f;
        break;
    case OptionsMenuRowId::MusicVolume:
        settings.audio.musicVolume += direction < 0 ? -0.05f : 0.05f;
        break;
    case OptionsMenuRowId::SoundVolume:
        settings.audio.soundVolume += direction < 0 ? -0.05f : 0.05f;
        break;
    case OptionsMenuRowId::AmbientOcclusionStrength:
        if (!settings.video.ambientOcclusion) {
            return std::nullopt;
        }
        settings.video.ambientOcclusionStrength +=
            direction < 0 ? -0.05f : 0.05f;
        break;
    case OptionsMenuRowId::BindingDevice:
        state.controlsBindingDevice = bindingDeviceFromChoice(cycleChoice(
            bindingDeviceChoices,
            bindingDeviceChoice(state.controlsBindingDevice),
            direction));
        return std::nullopt;
    case OptionsMenuRowId::EditorControlsSection:
        state.editorControlsSection =
            editorControlsSectionFromChoice(cycleChoice(
                editorControlsSectionChoices,
                editorControlsSectionChoice(state.editorControlsSection),
                direction));
        return std::nullopt;
    default:
        return std::nullopt;
    }
    return changedSettings(std::move(settings), current);
}

std::string_view pageTitle(OptionsMenuPage page)
{
    switch (page) {
    case OptionsMenuPage::Main:
        return tr(ShellText::Options);
    case OptionsMenuPage::Graphics:
        return tr(ShellText::OptionsGraphics);
    case OptionsMenuPage::Audio:
        return tr(ShellText::OptionsAudio);
    case OptionsMenuPage::Controls:
        return tr(ShellText::OptionsControls);
    case OptionsMenuPage::EditorControls:
        return tr(ShellText::OptionsEditorControlsTitle);
    case OptionsMenuPage::QuitConfirmation:
        return tr(ShellText::OptionsQuitGameQuestion);
#if SOKOBAN_ENABLE_DEBUG_UI
    case OptionsMenuPage::Developer:
        return "Developer Menu";
    case OptionsMenuPage::WipeConfirmation:
        return "Wipe off saves?";
#endif
    }
    return tr(ShellText::Options);
}

std::string_view pageMessage(const OptionsMenuState& state)
{
    if (state.page == OptionsMenuPage::QuitConfirmation)
        return tr(ShellText::OptionsReturnToDesktop);
#if SOKOBAN_ENABLE_DEBUG_UI
    if (state.page == OptionsMenuPage::WipeConfirmation)
        return "Erase all campaign play saves and restart the main campaign? Settings and Maker work are kept.";
    if (state.page == OptionsMenuPage::Developer)
        return state.wipeError;
#endif
    return {};
}

uiControls::ButtonTone buttonTone(OptionsMenuRowTone tone)
{
    switch (tone) {
    case OptionsMenuRowTone::Accent:
        return uiControls::ButtonTone::Accent;
    case OptionsMenuRowTone::Danger:
        return uiControls::ButtonTone::Danger;
    case OptionsMenuRowTone::Normal:
        return uiControls::ButtonTone::Normal;
    }
    return uiControls::ButtonTone::Normal;
}

// Pages of binding rows share the compact metrics and the prompt line.
bool bindingPage(OptionsMenuPage page)
{
    return page == OptionsMenuPage::Controls ||
        page == OptionsMenuPage::EditorControls;
}

std::string rowControlId(OptionsMenuRowId row)
{
    return "options.row." + std::to_string(static_cast<int>(row));
}

struct RowLayout {
    UiLayoutNode divider {};
    UiLayoutNode primary {};
    UiLayoutNode control {};
    UiLayoutNode detail {};
};

bool hasNode(UiLayoutNode node)
{
    return node != 0;
}

float fittedTextSize(
    const UiContext& ui,
    std::string_view text,
    float preferredSize,
    float availableWidth)
{
    const float measuredWidth = ui.measureText(text, preferredSize).x;
    if (measuredWidth <= availableWidth || measuredWidth <= 0.0f) {
        return preferredSize;
    }
    return preferredSize * availableWidth / measuredWidth;
}

void drawBindingRowText(
    UiContext& ui,
    UiRect row,
    std::string_view label,
    std::string_view binding,
    Vec4 labelColor,
    Vec4 bindingColor,
    float contentScale)
{
    const float horizontalPadding = 16.0f * contentScale;
    const float columnGap = 12.0f * contentScale;
    const float contentWidth =
        std::max(row.size.x - horizontalPadding * 2.0f - columnGap, 0.0f);
    const float labelWidth = contentWidth * 0.43f;
    const float bindingWidth = contentWidth - labelWidth;
    const UiRect labelRect {
        { row.position.x + horizontalPadding, row.position.y },
        { labelWidth, row.size.y },
    };
    const UiRect bindingRect {
        { labelRect.position.x + labelWidth + columnGap, row.position.y },
        { bindingWidth, row.size.y },
    };

    const float labelSize =
        fittedTextSize(ui, label, 20.0f * contentScale, labelRect.size.x);
    const Vec2 labelMeasure = ui.measureText(label, labelSize);
    ui.text(
        {
            labelRect.position.x,
            labelRect.position.y + (labelRect.size.y - labelMeasure.y) * 0.5f,
        },
        label,
        labelColor,
        labelSize);

    const float bindingSize =
        fittedTextSize(ui, binding, 16.0f * contentScale, bindingRect.size.x);
    const Vec2 bindingMeasure = ui.measureText(binding, bindingSize);
    ui.text(
        {
            bindingRect.position.x + bindingRect.size.x - bindingMeasure.x,
            bindingRect.position.y +
                (bindingRect.size.y - bindingMeasure.y) * 0.5f,
        },
        binding,
        bindingColor,
        bindingSize);
}

bool drawBindingRowPrompts(
    UiContext& ui,
    UiRect row,
    std::string_view label,
    const InputBindings& bindings,
    InputAction action,
    BindingDeviceClass device,
    const InputPromptCatalog& prompts,
    const GamepadPresentation& gamepad,
    Vec4 color,
    float contentScale)
{
    ArenaArray<InputPromptGlyph> glyphs(
        ui.frameArena(), bindings.forAction(action).size());
    for (const InputBinding& binding : bindings.forAction(action)) {
        if (bindingDeviceClass(binding) != device) continue;
        const std::optional<InputPromptGlyph> glyph =
            prompts.glyphForBinding(binding, gamepad);
        if (!glyph) return false;
        glyphs.push_back(*glyph);
    }
    if (glyphs.empty()) return false;

    const float horizontalPadding = 16.0f * contentScale;
    const float columnGap = 12.0f * contentScale;
    const float contentWidth =
        std::max(row.size.x - horizontalPadding * 2.0f - columnGap, 0.0f);
    const float labelWidth = contentWidth * 0.43f;
    const UiRect labelRect {
        { row.position.x + horizontalPadding, row.position.y },
        { labelWidth, row.size.y },
    };
    const float labelSize =
        fittedTextSize(ui, label, 20.0f * contentScale, labelRect.size.x);
    const Vec2 labelMeasure = ui.measureText(label, labelSize);
    ui.text(
        {
            labelRect.position.x,
            labelRect.position.y + (labelRect.size.y - labelMeasure.y) * 0.5f,
        },
        label,
        color,
        labelSize);

    const float glyphGap = 5.0f * contentScale;
    const float glyphCount = static_cast<float>(glyphs.size());
    const float glyphSize = std::max(0.0f, std::min({
        36.0f * contentScale, row.size.y - 4.0f * contentScale,
        (contentWidth - labelWidth - (glyphCount - 1.0f) * glyphGap) / glyphCount }));
    const float totalWidth =
        glyphCount * glyphSize + (glyphCount - 1.0f) * glyphGap;
    float x = row.position.x + row.size.x - horizontalPadding - totalWidth;
    const float y = row.position.y + (row.size.y - glyphSize) * 0.5f;
    for (const InputPromptGlyph& glyph : glyphs) {
        drawInputPromptGlyph(
            ui, { { x, y }, { glyphSize, glyphSize } }, glyph, color);
        x += glyphSize + glyphGap;
    }
    return true;
}

} // namespace

// One function per page of the options menu.
//
// optionsMenuRows() was a 221-line switch whose six cases had nothing to do
// with each other: each builds the rows for one page and touches nothing the
// others touch. Each takes exactly what its own case used, which is why the
// signatures differ - three of them never look at the settings.

// The main page: the four section buttons plus whatever the active game allows.
void appendMainRows(
    FrameArray<OptionsMenuRow>& rows,
    const OptionsMenuState& state,
    const UserSettings& settings)
{
    rows.push_back({
        .id = OptionsMenuRowId::Graphics,
        .kind = OptionsMenuRowKind::Button,
        .label = tr(ShellText::OptionsGraphics),
    });
    rows.push_back({
        .id = OptionsMenuRowId::Audio,
        .kind = OptionsMenuRowKind::Button,
        .label = tr(ShellText::OptionsAudio),
    });
    rows.push_back({
        .id = OptionsMenuRowId::Controls,
        .kind = OptionsMenuRowKind::Button,
        .label = tr(ShellText::OptionsControls),
    });
    if (state.allowTitleExit) {
        rows.push_back({
            .id = OptionsMenuRowId::ExitToTitle,
            .kind = OptionsMenuRowKind::Button,
            .label = tr(ShellText::OptionsStartMenu),
        });
    }
#if SOKOBAN_ENABLE_DEBUG_UI
    rows.push_back({ .id = OptionsMenuRowId::Developer, .label = "Developer Menu" });
#endif
    rows.push_back({
        .id = OptionsMenuRowId::UiScale,
        .kind = OptionsMenuRowKind::Slider,
        .label = tr(ShellText::OptionsUiScale),
        .sliderValue = settings.video.uiScale(),
        .sliderMinimum = config::minimumUiScalePercent / 100.0f,
        .sliderMaximum = config::maximumUiScalePercent / 100.0f,
    });
    rows.push_back({
        .id = OptionsMenuRowId::Language,
        .kind = OptionsMenuRowKind::StepperChoice,
        .label = tr(ShellText::OptionsLanguage),
        .choices = languageChoices(),
        .choiceValue = languageChoiceValue(settings),
    });
    rows.push_back(
        { .id = OptionsMenuRowId::Back, .label = tr(CommonText::Back) });
    rows.push_back({
        .id = OptionsMenuRowId::Quit,
        .kind = OptionsMenuRowKind::Button,
        .label = tr(ShellText::OptionsQuitGame),
        .tone = OptionsMenuRowTone::Danger,
        .flexibleSpaceBefore = true,
        .dividerBefore = true,
    });
}

// The graphics page: the display, quality and scaling rows.
void appendGraphicsRows(
    FrameArray<OptionsMenuRow>& rows,
    const OptionsMenuState& state,
    const UserSettings& settings)
{
    rows = {
        {
            .id = OptionsMenuRowId::AntiAliasing,
            .kind = OptionsMenuRowKind::SegmentedChoice,
            .label = tr(ShellText::OptionsAntiAliasing),
            .choices = sampleCountChoices,
            .choiceValue = settings.video.antiAliasingSamples,
        },
        {
            .id = OptionsMenuRowId::Vsync,
            .kind = OptionsMenuRowKind::Toggle,
            .label = tr(ShellText::OptionsVsync),
            .toggleValue = settings.video.vsync,
        },
        {
            .id = OptionsMenuRowId::AllowTearing,
            .kind = OptionsMenuRowKind::Toggle,
            .label = tr(ShellText::OptionsAllowTearing),
            .toggleValue = settings.video.allowTearing,
            .enabled = !settings.video.vsync,
        },
        {
            .id = OptionsMenuRowId::FrameRateLimit,
            .kind = OptionsMenuRowKind::StepperChoice,
            .label = tr(ShellText::OptionsFrameRateLimit),
            .choices = frameRateLimitChoices,
            .choiceValue = settings.video.frameRateLimit,
        },
        {
            .id = OptionsMenuRowId::RenderScalePreset,
            .kind = OptionsMenuRowKind::SegmentedChoice,
            .label = tr(ShellText::OptionsRenderScale),
            .choices = renderScaleChoices,
            .choiceValue = settings.video.renderScalePercent,
        },
        {
            .id = OptionsMenuRowId::CustomRenderScale,
            .kind = OptionsMenuRowKind::CustomRenderScale,
            .label = tr(ShellText::OptionsCustom),
            .sliderValue =
                static_cast<float>(state.customRenderScalePreview.value_or(
                    settings.video.customRenderScalePercent)) /
                100.0f,
            .toggleValue = settings.video.customRenderScale,
            .enabled = settings.video.customRenderScale,
        },
        {
            .id = OptionsMenuRowId::Exposure,
            .kind = OptionsMenuRowKind::Slider,
            .label = tr(ShellText::OptionsExposure),
            .sliderValue = settings.video.exposureEv,
            .sliderMinimum = minimumExposureEv,
            .sliderMaximum = maximumExposureEv,
            .sliderDisplay = OptionsMenuSliderDisplay::ExposureEv,
        },
        {
            .id = OptionsMenuRowId::AmbientOcclusion,
            .kind = OptionsMenuRowKind::Toggle,
            .label = tr(ShellText::OptionsAmbientOcclusion),
            .toggleValue = settings.video.ambientOcclusion,
        },
        {
            .id = OptionsMenuRowId::AmbientOcclusionStrength,
            .kind = OptionsMenuRowKind::Slider,
            .label = tr(ShellText::OptionsAoStrength),
            .sliderValue = settings.video.ambientOcclusionStrength,
            .enabled = settings.video.ambientOcclusion,
        },
        {
            .id = OptionsMenuRowId::Display,
            .kind = OptionsMenuRowKind::StepperChoice,
            .label = tr(ShellText::OptionsDisplay),
            .choices = displayChoices,
            .choiceValue = displayIndex(settings),
        },
        {
            .id = OptionsMenuRowId::Back,
            .kind = OptionsMenuRowKind::Button,
            .label = tr(CommonText::Back),
            .flexibleSpaceBefore = true,
        },
    };
}

// The audio page's master, music and sound-effects volume sliders.
void appendAudioRows(
    FrameArray<OptionsMenuRow>& rows,
    const UserSettings& settings)
{
    rows = {
        {
            .id = OptionsMenuRowId::MasterVolume,
            .kind = OptionsMenuRowKind::Slider,
            .label = tr(ShellText::OptionsMasterVolume),
            .sliderValue = settings.audio.masterVolume,
        },
        {
            .id = OptionsMenuRowId::MusicVolume,
            .kind = OptionsMenuRowKind::Slider,
            .label = tr(ShellText::OptionsMusicVolume),
            .sliderValue = settings.audio.musicVolume,
        },
        {
            .id = OptionsMenuRowId::SoundVolume,
            .kind = OptionsMenuRowKind::Slider,
            .label = tr(ShellText::OptionsSoundVolume),
            .sliderValue = settings.audio.soundVolume,
        },
        {
            .id = OptionsMenuRowId::Back,
            .kind = OptionsMenuRowKind::Button,
            .label = tr(CommonText::Back),
            .flexibleSpaceBefore = true,
        },
    };
}

// The gameplay bindings page.
void appendControlsRows(
    FrameArray<OptionsMenuRow>& rows,
    const OptionsMenuState& state)
{
    rows.push_back({
        .id = OptionsMenuRowId::BindingDevice,
        .kind = OptionsMenuRowKind::Tabs,
        .choices = bindingDeviceChoices,
        .choiceValue = bindingDeviceChoice(state.controlsBindingDevice),
    });
    for (const auto& binding : orderedActionDefinitions) {
        if (binding.group != InputActionGroup::Controls ||
            !matchesSearchTerms(
                inputActionLabel(binding.action), state.controlsFilter))
            continue;
        rows.push_back({
            .id = rowForAction(binding.action),
            .kind = OptionsMenuRowKind::Binding,
            .label = inputActionLabel(binding.action),
            .tone = state.capturingAction == binding.action
                ? OptionsMenuRowTone::Accent
                : OptionsMenuRowTone::Normal,
        });
    }
    rows.push_back({
        .id = OptionsMenuRowId::ResetBindings,
        .kind = OptionsMenuRowKind::Button,
        .label = tr(ShellText::OptionsResetToDefaults),
        .flexibleSpaceBefore = true,
    });
#if SOKOBAN_ENABLE_DEBUG_UI
    if (state.controlsBindingDevice == BindingDeviceClass::Keyboard) {
        rows.push_back({
            .id = OptionsMenuRowId::EditorControls,
            .kind = OptionsMenuRowKind::Button,
            .label = tr(ShellText::OptionsEditorControls),
        });
    }
#endif
    rows.push_back({
        .id = OptionsMenuRowId::Back,
        .kind = OptionsMenuRowKind::Button,
        .label = tr(CommonText::Back),
    });
}

// The editor bindings page.
void appendEditorControlsRows(
    FrameArray<OptionsMenuRow>& rows,
    const OptionsMenuState& state)
{
    rows.push_back({
        .id = OptionsMenuRowId::EditorControlsSection,
        .kind = OptionsMenuRowKind::Tabs,
        .choices = editorControlsSectionChoices,
        .choiceValue = editorControlsSectionChoice(state.editorControlsSection),
    });
    for (const auto& binding : orderedActionDefinitions) {
        if (binding.group != editorActionGroup(state.editorControlsSection) ||
            !matchesSearchTerms(
                inputActionLabel(binding.action), state.controlsFilter)) {
            continue;
        }
        rows.push_back({
            .id = rowForAction(binding.action),
            .kind = OptionsMenuRowKind::Binding,
            .label = inputActionLabel(binding.action),
            .tone = state.capturingAction == binding.action
                ? OptionsMenuRowTone::Accent
                : OptionsMenuRowTone::Normal,
        });
    }
    rows.push_back({
        .id = OptionsMenuRowId::Back,
        .kind = OptionsMenuRowKind::Button,
        .label = tr(CommonText::Back),
        .flexibleSpaceBefore = true,
    });
}

// The quit confirmation: cancel, and the one row with a danger tone.
void appendQuitConfirmationRows(FrameArray<OptionsMenuRow>& rows)
{
    rows = {
        {
            .id = OptionsMenuRowId::CancelQuit,
            .kind = OptionsMenuRowKind::Button,
            .label = tr(CommonText::Cancel),
        },
        {
            .id = OptionsMenuRowId::ConfirmQuit,
            .kind = OptionsMenuRowKind::Button,
            .label = tr(ShellText::OptionsQuit),
            .tone = OptionsMenuRowTone::Danger,
        },
    };
}

FrameArray<OptionsMenuRow> optionsMenuFrameRows(
    const OptionsMenuState& state,
    const UserSettings& settings,
    FrameArena* arena)
{
    FrameArray<OptionsMenuRow> rows = arena
        ? FrameArray<OptionsMenuRow>(*arena, 64)
        : FrameArray<OptionsMenuRow>();
    switch (state.page) {
    case OptionsMenuPage::Main:
        appendMainRows(rows, state, settings);
        break;
    case OptionsMenuPage::Graphics:
        appendGraphicsRows(rows, state, settings);
        break;
    case OptionsMenuPage::Audio:
        appendAudioRows(rows, settings);
        break;
    case OptionsMenuPage::Controls:
        appendControlsRows(rows, state);
        break;
    case OptionsMenuPage::EditorControls:
        appendEditorControlsRows(rows, state);
        break;
    case OptionsMenuPage::QuitConfirmation:
        appendQuitConfirmationRows(rows);
        break;
#if SOKOBAN_ENABLE_DEBUG_UI
    case OptionsMenuPage::Developer:
        rows = {
            { .id = OptionsMenuRowId::WipeSaves,
              .label = "wipe off saves",
              .tone = OptionsMenuRowTone::Danger },
            { .id = OptionsMenuRowId::Back, .label = tr(CommonText::Back) },
        };
        break;
    case OptionsMenuPage::WipeConfirmation:
        rows = {
            { .id = OptionsMenuRowId::CancelWipe,
              .label = tr(CommonText::Cancel) },
            { .id = OptionsMenuRowId::ConfirmWipe,
              .label = "wipe off saves",
              .tone = OptionsMenuRowTone::Danger },
        };
        break;
#endif
    }
    return rows;
}

std::vector<OptionsMenuRow> optionsMenuRows(
    const OptionsMenuState& state,
    const UserSettings& settings)
{
    const auto rows = optionsMenuFrameRows(state, settings, nullptr);
    return { rows.begin(), rows.end() };
}

OptionsMenuReduction reduceOptionsMenu(
    const OptionsMenuState& currentState,
    const UserSettings& currentSettings,
    const OptionsMenuIntent& intent)
{
    OptionsMenuReduction result { .state = currentState };
    std::visit(
        flow::Overloaded {
            [&](const options::intent::Open& open) {
                result.state.open = true;
                result.state.allowTitleExit = open.allowTitleExit;
                setPage(result.state, OptionsMenuPage::Main);
            },
            [&](const options::intent::Close&) {
                result.state.open = false;
                setPage(result.state, OptionsMenuPage::Main);
            },
            [&](const options::intent::Back&) {
                if (!result.state.open) {
                    return;
                }
                if (result.state.capturingAction) {
                    result.state.capturingAction.reset();
                } else if (result.state.page == OptionsMenuPage::Main) {
                    result.state.open = false;
                } else if (
                    result.state.page == OptionsMenuPage::EditorControls) {
                    setPage(result.state, OptionsMenuPage::Controls);
#if SOKOBAN_ENABLE_DEBUG_UI
                } else if (result.state.page == OptionsMenuPage::WipeConfirmation) {
                    setPage(result.state, OptionsMenuPage::Developer);
#endif
                } else {
                    setPage(result.state, OptionsMenuPage::Main);
                }
            },
            [&](const options::intent::RequestQuitConfirmation&) {
                result.state.open = true;
                setPage(result.state, OptionsMenuPage::QuitConfirmation);
            },
            [&](const options::intent::Navigate& navigation) {
                if (result.state.capturingAction || navigation.direction == 0) {
                    return;
                }
                const int count = static_cast<int>(
                    optionsMenuRows(result.state, currentSettings).size());
                if (count != 0) {
                    result.state.selectedRow =
                        (result.state.selectedRow +
                         (navigation.direction < 0 ? -1 : 1) + count) %
                        count;
                }
            },
            [&](const options::intent::AdjustSelected& adjustment) {
                if (result.state.capturingAction) {
                    return;
                }
                const std::optional<OptionsMenuRowId> row =
                    selectedRowId(result.state, currentSettings);
                if (row) {
                    result.action = adjustRow(
                        result.state,
                        currentSettings,
                        *row,
                        adjustment.direction);
                }
            },
            [&](const options::intent::ActivateSelected&) {
                if (result.state.capturingAction) {
                    return;
                }
                const std::optional<OptionsMenuRowId> row =
                    selectedRowId(result.state, currentSettings);
                if (row) {
                    result.action =
                        activateRow(result.state, currentSettings, *row);
                }
            },
            [&](const options::intent::ActivateRow& activation) {
                result.action =
                    activateRow(result.state, currentSettings, activation.row);
            },
            [&](const options::intent::SelectChoice& selection) {
                UserSettings settings = currentSettings;
                switch (selection.row) {
                case OptionsMenuRowId::AntiAliasing:
                    settings.video.antiAliasingSamples = selection.value;
                    break;
                case OptionsMenuRowId::FrameRateLimit:
                    settings.video.frameRateLimit = selection.value;
                    break;
                case OptionsMenuRowId::RenderScalePreset:
                    settings.video.renderScalePercent = selection.value;
                    settings.video.customRenderScale = false;
                    result.state.customRenderScalePreview.reset();
                    break;
                case OptionsMenuRowId::Display:
                    applyDisplayMode(settings, selection.value);
                    break;
                case OptionsMenuRowId::Language:
                    settings.locale.language =
                        languageForChoice(selection.value);
                    break;
                case OptionsMenuRowId::BindingDevice:
                    result.state.controlsBindingDevice =
                        bindingDeviceFromChoice(selection.value);
                    return;
                case OptionsMenuRowId::EditorControlsSection:
                    result.state.editorControlsSection =
                        editorControlsSectionFromChoice(selection.value);
                    return;
                default:
                    return;
                }
                result.action =
                    changedSettings(std::move(settings), currentSettings);
            },
            [&](const options::intent::SetToggle& toggle) {
                UserSettings settings = currentSettings;
                switch (toggle.row) {
                case OptionsMenuRowId::CustomRenderScale:
                    settings.video.customRenderScale = toggle.value;
                    result.state.customRenderScalePreview.reset();
                    break;
                case OptionsMenuRowId::AmbientOcclusion:
                    settings.video.ambientOcclusion = toggle.value;
                    break;
                case OptionsMenuRowId::Vsync:
                    settings.video.vsync = toggle.value;
                    break;
                case OptionsMenuRowId::AllowTearing:
                    if (settings.video.vsync) {
                        return;
                    }
                    settings.video.allowTearing = toggle.value;
                    break;
                default:
                    return;
                }
                result.action =
                    changedSettings(std::move(settings), currentSettings);
            },
            [&](const options::intent::SetSlider& slider) {
                UserSettings settings = currentSettings;
                switch (slider.row) {
                case OptionsMenuRowId::UiScale: {
                    if (!result.state.open || result.state.page != OptionsMenuPage::Main ||
                        !slider.commit || !std::isfinite(slider.value)) return;
                    const auto rows = optionsMenuRows(result.state, currentSettings);
                    const auto item = std::ranges::find(rows, slider.row, &OptionsMenuRow::id);
                    result.state.selectedRow = static_cast<int>(item - rows.begin());
                    settings.video.uiScalePercent = static_cast<int>(std::round(
                        std::clamp(slider.value, item->sliderMinimum, item->sliderMaximum) * 100.0f));
                    break;
                }
                case OptionsMenuRowId::CustomRenderScale: {
                    const int percent = normalizedRenderScalePercent(
                        static_cast<int>(std::round(slider.value * 100.0f)));
                    if (!slider.commit) {
                        result.state.customRenderScalePreview = percent;
                        return;
                    }
                    settings.video.customRenderScalePercent = percent;
                    result.state.customRenderScalePreview.reset();
                    break;
                }
                case OptionsMenuRowId::MasterVolume:
                    settings.audio.masterVolume = slider.value;
                    break;
                case OptionsMenuRowId::MusicVolume:
                    settings.audio.musicVolume = slider.value;
                    break;
                case OptionsMenuRowId::SoundVolume:
                    settings.audio.soundVolume = slider.value;
                    break;
                case OptionsMenuRowId::AmbientOcclusionStrength:
                    if (!settings.video.ambientOcclusion) {
                        return;
                    }
                    settings.video.ambientOcclusionStrength = slider.value;
                    break;
                case OptionsMenuRowId::Exposure:
                    settings.video.exposureEv = slider.value;
                    break;
                default:
                    return;
                }
                result.action =
                    changedSettings(std::move(settings), currentSettings);
            },
            [&](const options::intent::ProvideBinding& provided) {
                if (!result.state.capturingAction) {
                    return;
                }
                if (const auto* key =
                        std::get_if<KeyboardBinding>(&provided.binding);
                    key != nullptr && key->scancode == "Escape") {
                    return;
                }
                if (const auto* button =
                        std::get_if<GamepadButtonBinding>(&provided.binding);
                    button != nullptr && button->button == "start") {
                    result.state.capturingAction.reset();
                    result.sound = UiSound::Back;
                    return;
                }
                if (bindingDeviceClass(provided.binding) !=
                    result.state.controlsBindingDevice) {
                    return;
                }
                UserSettings settings = currentSettings;
                assignBinding(
                    settings.input,
                    *result.state.capturingAction,
                    provided.binding);
                const auto& bindings =
                    settings.input.forAction(*result.state.capturingAction);
                result.sound = std::ranges::find(bindings, provided.binding) !=
                        bindings.end()
                    ? UiSound::BindingAccepted
                    : UiSound::Error;
                result.state.capturingAction.reset();
                result.action =
                    changedSettings(std::move(settings), currentSettings);
            },
            [&](const options::intent::SetControlsFilter& filter) {
                if (!result.state.open || !bindingPage(result.state.page) ||
                    result.state.capturingAction ||
                    result.state.controlsFilter == filter.query) {
                    return;
                }
                const auto selection =
                    selectedRowId(result.state, currentSettings);
                result.state.controlsFilter = filter.query;
                const auto rows =
                    optionsMenuRows(result.state, currentSettings);
                const auto isBinding = [](const OptionsMenuRow& row) {
                    return row.kind == OptionsMenuRowKind::Binding;
                };
                auto selected =
                    std::ranges::find_if(rows, [&](const OptionsMenuRow& row) {
                        return isBinding(row) && row.id == selection;
                    });
                if (selected == rows.end()) {
                    selected = std::ranges::find_if(rows, isBinding);
                }
                result.state.selectedRow = selected == rows.end()
                    ? 0
                    : static_cast<int>(selected - rows.begin());
            },
        },
        intent);
    normalizeSelection(result.state, currentSettings);
    if (!result.sound) {
        if (std::holds_alternative<options::intent::Navigate>(intent)) {
            if (result.state.selectedRow != currentState.selectedRow)
                result.sound = UiSound::Navigate;
        } else if (std::holds_alternative<options::intent::Back>(intent)) {
            if (!(result.state == currentState)) result.sound = UiSound::Back;
        } else if (
            const auto* slider =
                std::get_if<options::intent::SetSlider>(&intent)) {
            if (slider->feedback &&
                (result.action ||
                 result.state.customRenderScalePreview !=
                     currentState.customRenderScalePreview))
                result.sound = UiSound::Adjust;
        } else if (
            std::holds_alternative<options::intent::AdjustSelected>(intent) ||
            std::holds_alternative<options::intent::SelectChoice>(intent) ||
            std::holds_alternative<options::intent::SetToggle>(intent)) {
            if (result.action ||
                result.state.controlsBindingDevice !=
                    currentState.controlsBindingDevice ||
                result.state.editorControlsSection !=
                    currentState.editorControlsSection)
                result.sound = UiSound::Adjust;
        } else if (
            std::holds_alternative<options::intent::ActivateRow>(intent) ||
            std::holds_alternative<options::intent::ActivateSelected>(intent) ||
            std::holds_alternative<options::intent::RequestQuitConfirmation>(
                intent)) {
            if (result.action || result.state.page != currentState.page ||
                result.state.open != currentState.open ||
                result.state.capturingAction != currentState.capturingAction) {
                const auto* activation =
                    std::get_if<options::intent::ActivateRow>(&intent);
                const auto row = activation
                    ? std::optional { activation->row }
                    : selectedRowId(currentState, currentSettings);
                const auto rows =
                    optionsMenuRows(currentState, currentSettings);
                const auto declaration =
                    std::ranges::find_if(rows, [&](const auto& candidate) {
                        return candidate.id == row;
                    });
                const bool adjustment = result.action &&
                    declaration != rows.end() &&
                    (declaration->kind == OptionsMenuRowKind::Toggle ||
                     declaration->kind ==
                         OptionsMenuRowKind::CustomRenderScale);
                result.sound = row == OptionsMenuRowId::Back ||
                        row == OptionsMenuRowId::CancelQuit
#if SOKOBAN_ENABLE_DEBUG_UI
                        || row == OptionsMenuRowId::CancelWipe
#endif
                    ? UiSound::Back
                    : adjustment ? UiSound::Adjust
                                 : UiSound::Confirm;
            }
        }
    }
    return result;
}

void OptionsMenu::open(bool allowTitleExit)
{
    (void)dispatch(
        {},
        options::intent::Open {
            .allowTitleExit = allowTitleExit,
        });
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
    if (!input.up && !input.down && !input.left && !input.right &&
        !input.confirm) {
        return std::nullopt;
    }
    UserSettings current = settings;
    std::optional<OptionsAction> action;
    auto apply = [&](const OptionsMenuIntent& intent) {
        if (const std::optional<OptionsAction> next =
                dispatch(current, intent)) {
            action = next;
            if (const auto* changed =
                    std::get_if<options::SettingsChanged>(&*next)) {
                current = changed->settings;
            }
        }
    };
    if (input.up) {
        apply(options::intent::Navigate { -1 });
    }
    if (input.down) {
        apply(options::intent::Navigate { 1 });
    }
    if (input.left) {
        apply(options::intent::AdjustSelected { -1 });
    }
    if (input.right) {
        apply(options::intent::AdjustSelected { 1 });
    }
    if (input.confirm) {
        apply(options::intent::ActivateSelected {});
    }
    return action;
}

std::optional<OptionsAction> OptionsMenu::dispatch(
    const UserSettings& settings,
    const OptionsMenuIntent& intent)
{
    OptionsMenuReduction reduction =
        reduceOptionsMenu(state_, settings, intent);
    if (reduction.sound) sounds_.push(*reduction.sound);
    state_ = reduction.state;
    return reduction.action;
}

std::optional<OptionsAction> OptionsMenu::provideBindingCandidate(
    const UserSettings& settings,
    const InputBinding& candidate)
{
    return dispatch(settings, options::intent::ProvideBinding { candidate });
}

// Shared context for the row-kind drawing functions.
struct OptionsRowDraw {
    UiContext& ui;
    menuKit::MenuPage& layout;
    Vec2 viewport;
    const OptionsMenuState& state;
    const UserSettings& settings;
    const InputPromptCatalog* inputPrompts;
    const GamepadPresentation* gamepad;
    const OptionsMenuRow& row;
    const RowLayout& rowLayout;
    bool focused;
    const std::string& controlId;
    std::optional<OptionsMenuIntent>& intent;
    float contentScale = 1.0f;
};

// Where every row sits: one pass that adds each row's nodes to the layout
// tree before it is arranged. Separated from the drawing pass below, which
// is what it was already doing - two loops over the same rows, 71 lines and
// 248 lines, sharing only the row list.
void layoutOptionsRows(
    menuKit::MenuPage& layout,
    const FrameArray<OptionsMenuRow>& rows,
    FrameArray<RowLayout>& rowLayouts,
    const OptionsMenuState& state,
    bool compactGraphics,
    UiLayoutNode& controlsPrompt,
    float verticalScale)
{
    for (std::size_t index = 0; index < rows.size(); ++index) {
        const OptionsMenuRow& row = rows[index];
        RowLayout& rowLayout = rowLayouts[index];
        if (row.flexibleSpaceBefore) {
            if ((state.page == OptionsMenuPage::Controls &&
                 row.id == OptionsMenuRowId::ResetBindings) ||
                (state.page == OptionsMenuPage::EditorControls &&
                 row.id == OptionsMenuRowId::Back)) {
                controlsPrompt =
                    layout.tree.item(layout.tree.root(), 22.0f * verticalScale);
                layout.tree.spacer(layout.tree.root(), 4.0f * verticalScale);
            }
            layout.tree.flexibleSpacer(layout.tree.root());
        }
        if (row.dividerBefore) {
            rowLayout.divider =
                layout.tree.item(layout.tree.root(), 1.0f * verticalScale);
            layout.tree.spacer(layout.tree.root(), 20.0f * verticalScale);
        }
        switch (row.kind) {
        case OptionsMenuRowKind::Tabs:
            rowLayout.primary =
                layout.tree.item(layout.tree.root(), 44.0f * verticalScale);
            break;
        case OptionsMenuRowKind::SegmentedChoice:
        case OptionsMenuRowKind::StepperChoice:
        case OptionsMenuRowKind::Slider: {
            const UiLayoutNode group = layout.tree.column(
                layout.tree.root(),
                UiLayoutSize::content(),
                row.kind == OptionsMenuRowKind::Slider
                    ? (compactGraphics ? 4.0f : 8.0f) * verticalScale
                    : 4.0f * verticalScale);
            rowLayout.primary = layout.tree.item(
                group, (compactGraphics ? 20.0f : 30.0f) * verticalScale);
            rowLayout.control = layout.tree.item(
                group,
                row.kind == OptionsMenuRowKind::Slider
                    ? (compactGraphics ? 24.0f : 34.0f) * verticalScale
                    : (compactGraphics ? 28.0f : 52.0f) * verticalScale);
            break;
        }
        case OptionsMenuRowKind::CustomRenderScale: {
            const UiLayoutNode group = layout.tree.column(
                layout.tree.root(),
                UiLayoutSize::content(),
                4.0f * verticalScale);
            rowLayout.primary = layout.tree.item(
                group, (compactGraphics ? 32.0f : 44.0f) * verticalScale);
            rowLayout.control = layout.tree.item(
                group, (compactGraphics ? 24.0f : 32.0f) * verticalScale);
            rowLayout.detail = layout.tree.item(
                group, (compactGraphics ? 16.0f : 24.0f) * verticalScale);
            break;
        }
        case OptionsMenuRowKind::Button:
        case OptionsMenuRowKind::Toggle:
        case OptionsMenuRowKind::Binding:
            rowLayout.primary = layout.tree.item(
                layout.tree.root(),
                bindingPage(state.page)
                    ? 35.0f * verticalScale
                    : (compactGraphics ? 32.0f : 44.0f) * verticalScale);
            break;
        }
        if (index + 1 < rows.size() && !rows[index + 1].flexibleSpaceBefore) {
            layout.tree.spacer(
                layout.tree.root(),
                state.page == OptionsMenuPage::Main
                    ? 5.0f * verticalScale
                    : (bindingPage(state.page)
                           ? 2.0f * verticalScale
                           : (compactGraphics ? 3.0f : 10.0f) * verticalScale));
        }
    }
}

// The page tabs across the top of the main page.
void drawTabsRow(const OptionsRowDraw& d)
{
    UiContext& ui = d.ui;
    menuKit::MenuPage& layout = d.layout;
    const OptionsMenuRow& row = d.row;
    const RowLayout& rowLayout = d.rowLayout;
    const bool focused = d.focused;
    std::optional<OptionsMenuIntent>& intent = d.intent;

    FrameArray<uiControls::ChoiceOption> choices(
        ui.frameArena(), row.choices.size());
    choices.reserve(row.choices.size());
    for (const OptionsMenuChoice& choice : row.choices) {
        choices.push_back({ choice.value, choice.label });
    }
    int value = row.choiceValue;
    if (uiControls::segmentedControl(
            ui,
            layout.tree.rect(rowLayout.primary),
            choices,
            value,
            {
                .focused = focused,
                .contentScale = d.contentScale,
            })) {
        intent = options::intent::SelectChoice { row.id, value };
    }
}

// A plain button row.
void drawButtonRow(const OptionsRowDraw& d)
{
    UiContext& ui = d.ui;
    menuKit::MenuPage& layout = d.layout;
    const OptionsMenuRow& row = d.row;
    const RowLayout& rowLayout = d.rowLayout;
    const bool focused = d.focused;
    std::optional<OptionsMenuIntent>& intent = d.intent;

    if (d.state.page == OptionsMenuPage::Main) {
        const bool opensPage = row.id != OptionsMenuRowId::Back && row.id != OptionsMenuRowId::Quit;
        const auto bounds = layout.tree.rect(rowLayout.primary);
        menuKit::drawMenuRow(ui, bounds, row.label, focused, ui.hovered(bounds),
            row.tone == OptionsMenuRowTone::Danger, opensPage, d.contentScale, row.enabled);
        if (row.enabled && ui.clicked(bounds)) intent = options::intent::ActivateRow { row.id };
    } else if (uiControls::button(
            ui,
            layout.tree.rect(rowLayout.primary),
            row.label,
            {
                .tone = buttonTone(row.tone),
                .focused = focused,
                .enabled = row.enabled,
                .contentScale = d.contentScale,
            })) {
        intent = options::intent::ActivateRow { row.id };
    }
}

// An on/off row.
void drawToggleRow(const OptionsRowDraw& d)
{
    UiContext& ui = d.ui;
    menuKit::MenuPage& layout = d.layout;
    const OptionsMenuRow& row = d.row;
    const RowLayout& rowLayout = d.rowLayout;
    const bool focused = d.focused;
    std::optional<OptionsMenuIntent>& intent = d.intent;

    bool value = row.toggleValue;
    if (uiControls::checkbox(
            ui,
            layout.tree.rect(rowLayout.primary),
            row.label,
            value,
            focused && row.enabled,
            false,
            d.contentScale,
            row.enabled)) {
        intent = options::intent::SetToggle { row.id, value };
    }
}

// The caption and active value share one ink strip. The control beneath it
// still owns pointer input, including the entire slider drag gesture.
void drawSettingCaption(const OptionsRowDraw& d, std::string_view value = {})
{
    UiContext& ui = d.ui;
    const UiRect heading = d.layout.tree.rect(d.rowLayout.primary);
    const bool highlighted = d.focused && d.row.enabled;
    if (highlighted) {
        uiControls::drawButtonSurface(ui, heading, { .focused = true }, d.contentScale);
    }
    const float padding = 14.0f * d.contentScale;
    const float size = std::min(22.0f * d.contentScale, heading.size.y * 0.82f);
    const float valueWidth = value.empty() ? 0.0f : ui.measureText(value, size * 0.9f).x + padding;
    const float labelSize = fittedTextSize(
        ui, d.row.label, size, std::max(0.0f, heading.size.x - 2.0f * padding - valueWidth));
    const Vec4 ink = uiControls::buttonInk(uiControls::ButtonTone::Normal, highlighted, d.row.enabled);
    ui.text({ heading.position.x + padding, heading.position.y +
              (heading.size.y - ui.measureText(d.row.label, labelSize).y) * 0.5f },
            d.row.label, ink, labelSize);
    if (!value.empty()) menuKit::trailingText(ui, heading, value, ink, size * 0.9f, padding);
}

// A row whose options are laid out side by side.
void drawSegmentedChoiceRow(const OptionsRowDraw& d)
{
    UiContext& ui = d.ui;
    menuKit::MenuPage& layout = d.layout;
    const OptionsMenuRow& row = d.row;
    const RowLayout& rowLayout = d.rowLayout;
    const bool focused = d.focused;
    std::optional<OptionsMenuIntent>& intent = d.intent;

    drawSettingCaption(d);
    FrameArray<uiControls::ChoiceOption> choices(
        ui.frameArena(), row.choices.size());
    choices.reserve(row.choices.size());
    for (const OptionsMenuChoice& choice : row.choices) {
        choices.push_back({ choice.value, choice.label });
    }
    int value = row.choiceValue;
    if (uiControls::segmentedControl(
            ui,
            layout.tree.rect(rowLayout.control),
            choices,
            value,
            {
                .focused = focused,
                .contentScale = d.contentScale,
            })) {
        intent = options::intent::SelectChoice { row.id, value };
    }
}

// A row whose options are stepped through one at a time.
void drawStepperChoiceRow(const OptionsRowDraw& d)
{
    UiContext& ui = d.ui;
    menuKit::MenuPage& layout = d.layout;
    const OptionsMenuRow& row = d.row;
    const RowLayout& rowLayout = d.rowLayout;
    std::optional<OptionsMenuIntent>& intent = d.intent;

    // The caption owns keyboard focus. Only the arrow under the pointer
    // should display a preview.
    drawSettingCaption(d);
    FrameArray<uiControls::ChoiceOption> choices(
        ui.frameArena(), row.choices.size());
    choices.reserve(row.choices.size());
    for (const OptionsMenuChoice& choice : row.choices) {
        choices.push_back({ choice.value, choice.label });
    }
    int selectedValue = row.choiceValue;
    if (uiControls::choiceStepper(
            ui,
            layout.tree.rect(rowLayout.control),
            choices,
            selectedValue,
            false,
            d.contentScale)) {
        intent = options::intent::SelectChoice { row.id, selectedValue };
    }
}

// A continuous value with a track.
void drawSliderRow(const OptionsRowDraw& d)
{
    UiContext& ui = d.ui;
    menuKit::MenuPage& layout = d.layout;
    const OptionsMenuRow& row = d.row;
    const RowLayout& rowLayout = d.rowLayout;
    const bool focused = d.focused;
    std::optional<OptionsMenuIntent>& intent = d.intent;
    const std::string& controlId = d.controlId;

    float value = row.sliderValue;
    const bool changed = uiControls::slider(
            ui,
            controlId,
            layout.tree.rect(rowLayout.control),
            value,
            row.sliderMinimum,
            row.sliderMaximum,
            focused && row.enabled,
            row.enabled,
            d.contentScale);
    // The knob and caption can follow the captured pointer every frame. Keep
    // its track stationary until release, including a release off the panel.
    if (changed && (row.id != OptionsMenuRowId::UiScale || !ui.mouseDown())) {
        intent = options::intent::SetSlider {
            row.id, value, true, ui.firstAdjustmentOfGesture()
        };
    }
    std::string displayValue;
    if (row.sliderDisplay == OptionsMenuSliderDisplay::ExposureEv) {
        const int tenths =
            static_cast<int>(std::round(row.sliderValue * 10.0f));
        const int magnitude = std::abs(tenths);
        const std::string stops = (tenths > 0 ? "+" : (tenths < 0 ? "-" : "")) +
            std::to_string(magnitude / 10) + "." +
            std::to_string(magnitude % 10);
        TextBuffer<48> exposure;
        displayValue = exposure.format(
            ShellText::OptionsExposureValue, { { "value", stops } });
    } else {
        displayValue = std::to_string(static_cast<int>(
                           std::round(value * 100.0f))) +
            "%";
    }
    drawSettingCaption(d, displayValue);
}

// The render-scale row, which is a slider plus the resolution it works out to.
void drawCustomRenderScaleRow(const OptionsRowDraw& d)
{
    UiContext& ui = d.ui;
    menuKit::MenuPage& layout = d.layout;
    const Vec2 viewport = d.viewport;
    const OptionsMenuRow& row = d.row;
    const RowLayout& rowLayout = d.rowLayout;
    const bool focused = d.focused;
    std::optional<OptionsMenuIntent>& intent = d.intent;
    const std::string& controlId = d.controlId;
    const OptionsMenuState& state = d.state;
    const UserSettings& settings = d.settings;

    bool enabled = row.toggleValue;
    if (uiControls::checkbox(
            ui,
            layout.tree.rect(rowLayout.primary),
            row.label,
            enabled,
            focused,
            false,
            d.contentScale)) {
        intent = options::intent::SetToggle { row.id, enabled };
    }
    float value = row.sliderValue;
    const bool sliderChanged = uiControls::slider(
        ui,
        controlId,
        layout.tree.rect(rowLayout.control),
        value,
        0.25f,
        1.0f,
        focused && row.enabled,
        row.enabled,
        d.contentScale);
    if (sliderChanged) {
        intent = options::intent::SetSlider {
            row.id, value, !ui.mouseDown(), ui.firstAdjustmentOfGesture()
        };
    } else if (state.customRenderScalePreview && !ui.mouseDown()) {
        intent = options::intent::SetSlider {
            row.id,
            static_cast<float>(*state.customRenderScalePreview) / 100.0f,
            true,
            false,
        };
    }
    const int percentValue =
        static_cast<int>(std::round(row.sliderValue * 100.0f));
    const int effectiveScale =
        row.enabled ? percentValue : settings.video.renderScalePercent;
    const PixelExtent internal = scaledRenderExtent(
        {
            .width = static_cast<uint32_t>(std::max(viewport.x, 0.0f)),
            .height = static_cast<uint32_t>(std::max(viewport.y, 0.0f)),
        },
        effectiveScale);
    TextBuffer<96> resolutionText;
    const std::string_view resolution = resolutionText.format(
        ShellText::OptionsInternalResolution,
        { { "width", internal.width }, { "height", internal.height } });
    const auto detail = layout.tree.rect(rowLayout.detail);
    const float detailSize = std::min(detail.size.y, 18.0f * d.contentScale);
    ui.text(detail.position, resolution, uiTheme::mutedInk, detailSize);
    TextBuffer<64> percentageText;
    const std::string_view percentage = row.enabled
        ? formatTextTo(
              percentageText.storage(),
              "{percent}%",
              { { "percent", percentValue } })
        : percentageText.format(
              ShellText::OptionsPercentSaved, { { "percent", percentValue } });
    menuKit::trailingText(ui, detail, percentage, uiTheme::mutedInk, detailSize);
}

// One input binding, including the capture state while it is being rebound.
void drawBindingRow(const OptionsRowDraw& d)
{
    UiContext& ui = d.ui;
    menuKit::MenuPage& layout = d.layout;
    const OptionsMenuRow& row = d.row;
    const RowLayout& rowLayout = d.rowLayout;
    const bool focused = d.focused;
    std::optional<OptionsMenuIntent>& intent = d.intent;
    const OptionsMenuState& state = d.state;
    const UserSettings& settings = d.settings;
    const InputPromptCatalog* inputPrompts = d.inputPrompts;
    const GamepadPresentation* gamepad = d.gamepad;

    const std::optional<InputAction> action = actionForRow(row.id);
    const UiRect bindingRow = layout.tree.rect(rowLayout.primary);
    if (uiControls::button(
            ui,
            bindingRow,
            "",
            {
                .tone = buttonTone(row.tone),
                .focused = focused,
                .contentScale = d.contentScale,
            })) {
        intent = options::intent::ActivateRow { row.id };
    }
    const bool capturing = action && state.capturingAction == action;
    const auto ink = uiControls::buttonInk(buttonTone(row.tone), focused);
    const GamepadPresentation noGamepad;
    const bool drewPrompts = !capturing && action && inputPrompts &&
        drawBindingRowPrompts(
            ui,
            bindingRow,
            row.label,
            settings.input,
            *action,
            state.controlsBindingDevice,
            *inputPrompts,
            gamepad ? *gamepad : noGamepad,
            ink,
            d.contentScale);
    if (!drewPrompts) {
        drawBindingRowText(
            ui,
            bindingRow,
            row.label,
            capturing
                ? (state.controlsBindingDevice == BindingDeviceClass::Keyboard
                       ? tr(ShellText::OptionsPressKey)
                       : tr(ShellText::OptionsPressControllerInput))
                : actionBindingsDisplay(
                      settings.input,
                      *action,
                      state.controlsBindingDevice,
                      ui.frameArena()),
            ink,
            focused || capturing ? ink : uiTheme::mutedInk,
            d.contentScale);
    }
}

static float optionsRowBottom(const UiLayoutTree& tree, const RowLayout& row)
{
    const UiLayoutNode last = hasNode(row.detail)
        ? row.detail
        : (hasNode(row.control) ? row.control : row.primary);
    const UiRect rect = tree.rect(last);
    return rect.position.y + rect.size.y;
}

void OptionsMenuView::prepareControlsSearch(const OptionsMenuState& state)
{
    const auto page = state.open && bindingPage(state.page)
        ? std::optional { state.page }
        : std::nullopt;
    if (searchPage_ != page) {
        searchPage_ = page;
        blurControlsSearch();
        controlsSearch_.setText(
            page ? std::string_view(state.controlsFilter)
                 : std::string_view {});
        searchBounds_ = {};
        textCaret_ = {};
        searchPressHandled_ = false;
    }
    if (state.capturingAction) {
        blurControlsSearch();
    }
}

bool OptionsMenuView::focusControlsSearch(const OptionsMenuState& state)
{
    prepareControlsSearch(state);
    if (!searchPage_ || state.capturingAction) {
        return false;
    }
    searchFocused_ = true;
    controlsSearch_.selectAll();
    return true;
}

bool OptionsMenuView::handleControlsSearchPress(
    UiContext& ui,
    const OptionsMenuState& state,
    Vec2 position,
    bool extendSelection)
{
    prepareControlsSearch(state);
    if (!searchPage_ || state.capturingAction || searchBounds_.size.x <= 0.0f) {
        return false;
    }

    // Use the last drawn field so a press takes effect before any later
    // keyboard or text event in the same SDL poll.
    searchPressHandled_ = true;
    if (ui.contains(ui.visibleRect(searchBounds_), position)) {
        searchFocused_ = true;
        controlsSearchField_.placeCaret(
            ui,
            searchBounds_,
            controlsSearch_,
            searchTextSize_,
            position,
            extendSelection);
        return true;
    }
    const bool wasFocused = searchFocused_;
    blurControlsSearch();
    return wasFocused;
}

void OptionsMenuView::blurControlsSearch()
{
    searchFocused_ = false;
    controlsSearch_.clearComposition();
}

bool OptionsMenuView::controlsSearchFocused(const OptionsMenuState& state) const
{
    return searchFocused_ && state.open && searchPage_ == state.page &&
        !state.capturingAction;
}

UiTextEdit* OptionsMenuView::activeTextEdit(const OptionsMenuState& state)
{
    return controlsSearchFocused(state) ? &controlsSearch_ : nullptr;
}

std::optional<std::string_view> OptionsMenuView::controlsSearchQuery(
    const OptionsMenuState& state) const
{
    if (state.open && searchPage_ == state.page) {
        return controlsSearch_.text();
    }
    return std::nullopt;
}

std::optional<OptionsMenuIntent> OptionsMenuView::draw(
    UiContext& ui,
    Vec2 viewport,
    const OptionsMenuState& state,
    const UserSettings& settings,
    const InputPromptCatalog* inputPrompts,
    const GamepadPresentation* gamepad,
    OptionsMenuViewInput input)
{
    prepareControlsSearch(state);
    if (!state.open) {
        scrollPage_.reset();
        return std::nullopt;
    }

    ui.rect({ {}, viewport }, uiTheme::veil);
    const auto rows = optionsMenuFrameRows(state, settings, &ui.frameArena());
    const bool compactGraphics = state.page == OptionsMenuPage::Graphics;
    const bool showSearch = bindingPage(state.page);
    constexpr float afterHeader = 16.0f;
    constexpr float searchHeight = 38.0f;
    constexpr float searchGap = 10.0f;

    // Search should never move the field while someone is typing. Size the
    // panel against the unfiltered page and arrange only the matching rows.
    std::optional<FrameArray<OptionsMenuRow>> unfilteredRows;
    if (showSearch && !state.controlsFilter.empty()) {
        auto unfiltered = state;
        unfiltered.controlsFilter.clear();
        unfilteredRows =
            optionsMenuFrameRows(unfiltered, settings, &ui.frameArena());
    }
    const auto& measurementRows = unfilteredRows ? *unfilteredRows : rows;

    // Measure first so short pages still fit in one panel. Long pages scroll
    // below the title once further scaling would make controls hard to read.
    menuKit::MenuPage measurement(afterHeader, false, 1.0f, &ui.frameArena());
    FrameArray<RowLayout> measuredRows(ui.frameArena(), measurementRows.size());
    for (std::size_t index = 0; index < measurementRows.size(); ++index) {
        measuredRows.push_back({});
    }
    UiLayoutNode measuredControlsPrompt {};
    if (showSearch) {
        (void)measurement.tree.item(measurement.tree.root(), searchHeight);
        measurement.tree.spacer(measurement.tree.root(), searchGap);
    }
    const std::string_view messageText = pageMessage(state);
    const float uiScale = settings.video.uiScale();
    const float panelWidth = (compactGraphics || showSearch ? 560.0f : 456.0f) * uiScale;
    const float textWidth = std::max(1.0f, std::min(panelWidth, viewport.x - 32.0f) / uiScale - 84.0f);
    const auto& messageLines = ui.wrapText(messageText, textWidth, 20.0f);
    const float messageHeight = messageText.empty() ? 0.0f :
        26.0f * static_cast<float>(messageLines.size()) + 16.0f;
    (void)measurement.tree.item(measurement.tree.root(), messageHeight);
    layoutOptionsRows(
        measurement,
        measurementRows,
        measuredRows,
        state,
        compactGraphics,
        measuredControlsPrompt,
        1.0f);
    const float requiredHeight = measurement.tree.minimumSize().y;
    const float maximumPanelHeight = std::max(viewport.y - 32.0f, 1.0f);
    constexpr float minimumReadableScale = 0.85f;
    const float verticalScale = uiScale * std::clamp(
        maximumPanelHeight / std::max(requiredHeight, 1.0f),
        minimumReadableScale,
        1.0f);
    const UiRect panel = menuKit::centeredPanel(
        viewport, panelWidth, requiredHeight * verticalScale);
    ui.panel(panel, UiPanelPattern::Diamonds);

    menuKit::MenuPage layout(
        afterHeader, false, verticalScale, &ui.frameArena());
    FrameArray<RowLayout> rowLayouts(ui.frameArena(), rows.size());
    for (std::size_t index = 0; index < rows.size(); ++index) {
        rowLayouts.push_back({});
    }
    UiLayoutNode search {};
    if (showSearch) {
        search =
            layout.tree.item(layout.tree.root(), searchHeight * verticalScale);
        layout.tree.spacer(layout.tree.root(), searchGap * verticalScale);
    }
    const auto message = layout.tree.item(layout.tree.root(), messageHeight * verticalScale);
    UiLayoutNode controlsPrompt {};
    layoutOptionsRows(
        layout,
        rows,
        rowLayouts,
        state,
        compactGraphics,
        controlsPrompt,
        verticalScale);
    UiRect contentPanel = panel;
    contentPanel.size.y = std::max(panel.size.y, layout.tree.minimumSize().y);
    layout.tree.arrange(contentPanel);
    layout.drawHeader(ui, pageTitle(state.page), 36.0f * verticalScale);

    const UiRect divider = layout.tree.rect(layout.divider);
    float bodyTop = divider.position.y + divider.size.y;
    if (showSearch) {
        const UiRect bounds = layout.tree.rect(search);
        const bool pressHandled = std::exchange(searchPressHandled_, false);
        if (const auto press = ui.mousePressPosition();
            press && !pressHandled && !state.capturingAction) {
            if (ui.contains(ui.visibleRect(bounds), *press)) {
                searchFocused_ = true;
            } else {
                blurControlsSearch();
            }
        }
        searchBounds_ = bounds;
        searchTextSize_ = 18.0f * verticalScale;
        const auto field = controlsSearchField_.draw(
            ui,
            "options.controls.search",
            bounds,
            controlsSearch_,
            {
                .focused = controlsSearchFocused(state),
                .enabled = !state.capturingAction,
                .extendSelection = input.extendTextSelection,
                .pressAlreadyHandled = pressHandled,
                .placeholder = tr(ShellText::OptionsSearchActions),
                .textSize = searchTextSize_,
            });
        textCaret_ = field.caret;
        bodyTop = bounds.position.y + bounds.size.y + searchGap * verticalScale;
    }

    const bool pageChanged = scrollPage_ != state.page;
    const bool filterChanged = lastControlsFilter_ != state.controlsFilter;
    if (pageChanged || filterChanged) {
        scroll_ = {};
        scrollPage_ = state.page;
        lastControlsFilter_ = state.controlsFilter;
    }
    const std::size_t selected = static_cast<std::size_t>(state.selectedRow);
    const std::optional<OptionsMenuRowId> selectedId = selected < rows.size()
        ? std::optional { rows[selected].id }
        : std::nullopt;
    const bool revealSelection = input.revealSelection || pageChanged ||
        filterChanged || lastSelectedRow_ != selectedId ||
        lastScrollViewport_ != viewport || lastUiScale_ != uiScale;
    lastSelectedRow_ = selectedId;
    lastScrollViewport_ = viewport;
    lastUiScale_ = uiScale;
    const bool scrollable = contentPanel.size.y > panel.size.y + 0.01f;
    if (scrollable) {
        const float edgeInset = 8.0f * uiScale;
        const float top = bodyTop;
        const UiRect body {
            { panel.position.x + 1.0f, top },
            { panel.size.x - 2.0f,
              std::max(
                  panel.position.y + panel.size.y - edgeInset - top, 0.0f) },
        };
        const float contentHeight =
            body.size.y + contentPanel.size.y - panel.size.y;
        scroll_.setExtents(body.size.y, contentHeight);
        if (revealSelection && selectedId) {
            const RowLayout& row = rowLayouts[selected];
            scroll_.reveal(
                layout.tree.rect(row.primary).position.y - top,
                optionsRowBottom(layout.tree, row) - top);
        }
        scroll_.scrollWheel(ui, body, input.wheelY, input.wheelPosition, 52.0f * uiScale);

        const UiRect track {
            { panel.position.x + panel.size.x - 2.0f * edgeInset, top },
            { edgeInset, body.size.y },
        };
        scroll_.drawScrollbar(ui, "options.scroll", track);
        if (scroll_.offset() > 0.0f) {
            contentPanel.position.y -= scroll_.offset();
            layout.tree.arrange(contentPanel);
        }
        ui.pushClip(body);
    } else {
        scroll_.setExtents(0.0f, 0.0f);
    }

    if (!messageText.empty()) {
        auto lineRect = layout.tree.rect(message);
        lineRect.size.y = 26.0f * verticalScale;
        for (const auto& line : messageLines) {
            ui.centeredText(lineRect, line, uiTheme::ink, 20.0f * verticalScale);
            lineRect.position.y += lineRect.size.y;
        }
    }
    if (showSearch) {
        const bool editorPage = state.page == OptionsMenuPage::EditorControls;
        const bool empty = !state.controlsFilter.empty() &&
            std::ranges::none_of(rows, [](const OptionsMenuRow& row) {
                return row.kind == OptionsMenuRowKind::Binding;
            });
        const std::string_view hint = state.capturingAction
            ? (editorPage ? tr(ShellText::OptionsChordHint)
                          : tr(ShellText::OptionsCaptureCancelHint))
            : (empty ? tr(ShellText::OptionsNoMatchingActions)
                     : tr(ShellText::OptionsRemapHint));
        const auto bounds = layout.tree.rect(controlsPrompt);
        ui.centeredText(bounds, hint, uiTheme::mutedInk,
            fittedTextSize(ui, hint, 17.0f * verticalScale, bounds.size.x));
    }

    std::optional<OptionsMenuIntent> intent;
    for (std::size_t index = 0; index < rows.size(); ++index) {
        const OptionsMenuRow& row = rows[index];
        const RowLayout& rowLayout = rowLayouts[index];
        const bool focused = !controlsSearchFocused(state) &&
            state.selectedRow == static_cast<int>(index);
        const std::string controlId = rowControlId(row.id);
        if (hasNode(rowLayout.divider)) {
            ui.divider(layout.tree.rect(rowLayout.divider));
        }
        const OptionsRowDraw rowDraw {
            ui,           layout,  viewport,      state,     settings,
            inputPrompts, gamepad, row,           rowLayout, focused,
            controlId,    intent,  verticalScale,
        };
        switch (row.kind) {
        case OptionsMenuRowKind::Tabs: {
            drawTabsRow(rowDraw);
            break;
        }
        case OptionsMenuRowKind::Button:
            drawButtonRow(rowDraw);
            break;
        case OptionsMenuRowKind::Toggle: {
            drawToggleRow(rowDraw);
            break;
        }
        case OptionsMenuRowKind::SegmentedChoice: {
            drawSegmentedChoiceRow(rowDraw);
            break;
        }
        case OptionsMenuRowKind::StepperChoice: {
            drawStepperChoiceRow(rowDraw);
            break;
        }
        case OptionsMenuRowKind::Slider: {
            drawSliderRow(rowDraw);
            break;
        }
        case OptionsMenuRowKind::CustomRenderScale: {
            drawCustomRenderScaleRow(rowDraw);
            break;
        }
        case OptionsMenuRowKind::Binding: {
            drawBindingRow(rowDraw);
            break;
        }
        }
    }
    if (scrollable) {
        ui.popClip();
    }
    return intent;
}

} // namespace sokoban
