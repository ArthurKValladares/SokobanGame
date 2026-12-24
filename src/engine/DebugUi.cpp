#include "engine/DebugUi.hpp"

#include "engine/DebugUiThemes.hpp"
#include "engine/DebugUiWidgets.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace sokoban {
namespace {

constexpr char gameViewportName[] = "Game Viewport";

struct Tab {
    std::string name;
    DebugUi::DrawCallback draw;
    bool open = true;
};

struct Menu {
    std::string name;
    DebugUi::DrawCallback draw;
};

struct Appearance {
    // ImGui's style before a theme or a scale changed it.
    std::optional<ImGuiStyle> baseStyle;
    float scale = 1.0f;
    const DebugUiTheme* theme = &defaultDebugUiTheme();

    void apply();
    void change(const DebugUiTheme& newTheme, float newScale);
};

struct Workspace {
    std::vector<Tab> tabs;
    std::vector<Menu> menus;
    std::vector<DebugUi::DrawCallback> topBarControls;
    // The window to select once it exists.
    std::string requestedFocus;
    bool gameViewportOpen = true;
    bool gameplayFullWindow = false;
    bool resetLayout = false;

    // Arrangements of the windows, saved by name.
    std::array<char, 64> layoutName {};
    std::vector<std::string> layouts;
    std::string activeLayout;
    std::string status;
};

Appearance& appearance()
{
    static Appearance state;
    return state;
}

Workspace& workspace()
{
    static Workspace state;
    return state;
}

void Appearance::apply()
{
    if (!baseStyle) baseStyle = ImGui::GetStyle();
    scale = std::clamp(scale, 1.0f, 3.0f);
    ImGuiStyle style = *baseStyle;
    theme->apply(style);
    style.ScaleAllSizes(scale);
    style.FontScaleMain = baseStyle->FontScaleMain * scale;
    ImGui::GetStyle() = style;
}

void Appearance::change(const DebugUiTheme& newTheme, float newScale)
{
    theme = &newTheme;
    scale = newScale;
    apply();
    ImGui::MarkIniSettingsDirty();
}

// The part of imgui.ini that remembers the theme and the scale.
void addAppearanceSettings()
{
    if (ImGui::FindSettingsHandler("DebugUi")) return;
    ImGuiSettingsHandler handler;
    handler.TypeName = "DebugUi";
    handler.TypeHash = ImHashStr("DebugUi");
    handler.ReadInitFn = [](ImGuiContext*, ImGuiSettingsHandler*) {
        appearance().scale = 1.0f;
        appearance().theme = &defaultDebugUiTheme();
    };
    handler.ReadOpenFn = [](ImGuiContext*, ImGuiSettingsHandler*, const char* name) -> void* {
        return std::string_view(name) == "Settings" ? &appearance() : nullptr;
    };
    handler.ReadLineFn = [](ImGuiContext*, ImGuiSettingsHandler*, void*, const char* text) {
        const std::string_view line = text;
        constexpr std::string_view scaleKey = "Scale=";
        constexpr std::string_view themeKey = "Theme=";
        if (line.starts_with(scaleKey)) {
            const char* number = text + scaleKey.size();
            char* end = nullptr;
            const float scale = std::strtof(number, &end);
            if (end != number && *end == '\0') appearance().scale = std::clamp(scale, 1.0f, 3.0f);
        } else if (line.starts_with(themeKey)) {
            if (const DebugUiTheme* theme = findDebugUiTheme(line.substr(themeKey.size()))) {
                appearance().theme = theme;
            }
        }
    };
    handler.ApplyAllFn = [](ImGuiContext*, ImGuiSettingsHandler*) { appearance().apply(); };
    handler.WriteAllFn = [](ImGuiContext*, ImGuiSettingsHandler*, ImGuiTextBuffer* output) {
        output->appendf("[DebugUi][Settings]\nScale=%.3f\nTheme=%s\n\n", appearance().scale, appearance().theme->key);
    };
    ImGui::AddSettingsHandler(&handler);
}

std::filesystem::path layoutDirectory()
{
    const char* iniFilename = ImGui::GetIO().IniFilename;
    const std::filesystem::path iniPath = iniFilename && *iniFilename ? iniFilename : "imgui.ini";
    return iniPath.parent_path() / "imgui-layouts";
}

std::filesystem::path layoutPath(std::string_view name)
{
    return layoutDirectory() / (std::string(name) + ".ini");
}

// A name that is safe as a file's. Empty when there is nothing to it.
std::string normalizedLayoutName(std::string_view input)
{
    const auto isSpace = [](unsigned char value) { return std::isspace(value) != 0; };
    std::string name(input);
    for (char& character : name) {
        const auto value = static_cast<unsigned char>(character);
        if (!std::isalnum(value) && value != ' ' && value != '-' && value != '_') character = '_';
    }
    name.erase(name.begin(), std::ranges::find_if_not(name, isSpace));
    while (!name.empty() && isSpace(static_cast<unsigned char>(name.back()))) name.pop_back();
    name.resize(std::min<std::size_t>(name.size(), 48));
    return name;
}

void refreshLayouts()
{
    auto& layouts = workspace().layouts;
    layouts.clear();
    std::error_code error;
    for (std::filesystem::directory_iterator entry(layoutDirectory(), error), end; !error && entry != end;
         entry.increment(error)) {
        if (entry->is_regular_file(error) && entry->path().extension() == ".ini") {
            layouts.push_back(entry->path().stem().string());
        }
    }
    std::ranges::sort(layouts);
}

void saveLayout(std::string_view requestedName)
{
    Workspace& state = workspace();
    const std::string name = normalizedLayoutName(requestedName);
    if (name.empty()) {
        state.status = "Enter a layout name first.";
        return;
    }
    std::error_code error;
    std::filesystem::create_directories(layoutDirectory(), error);
    if (error) {
        state.status = "Could not create the layout directory.";
        return;
    }
    ImGui::SaveIniSettingsToDisk(layoutPath(name).string().c_str());
    state.activeLayout = name;
    state.status = "Saved layout '" + name + "'.";
    refreshLayouts();
}

void loadLayout(const std::string& name)
{
    Workspace& state = workspace();
    const std::filesystem::path path = layoutPath(name);
    std::error_code error;
    if (!std::filesystem::exists(path, error)) {
        state.status = "The selected layout no longer exists.";
        refreshLayouts();
        return;
    }
    ImGui::ClearIniSettings();
    ImGui::LoadIniSettingsFromDisk(path.string().c_str());
    state.activeLayout = name;
    state.status = "Loaded layout '" + name + "'.";
}

void deleteLayout(const std::string& name)
{
    Workspace& state = workspace();
    std::error_code error;
    if (std::filesystem::remove(layoutPath(name), error) && !error) {
        state.status = "Deleted layout '" + name + "'.";
        if (state.activeLayout == name) state.activeLayout.clear();
    } else {
        state.status = "Could not delete layout '" + name + "'.";
    }
    refreshLayouts();
}

// The game on the left, and every tool in one stack on the right.
void buildDefaultLayout(ImGuiID dockspaceId)
{
    ImGui::DockBuilderRemoveNode(dockspaceId);
    ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspaceId, ImGui::GetMainViewport()->WorkSize);

    ImGuiID toolsNode = 0;
    ImGuiID gameNode = dockspaceId;
    ImGui::DockBuilderSplitNode(gameNode, ImGuiDir_Right, 0.32f, &toolsNode, &gameNode);
    ImGui::DockBuilderDockWindow(gameViewportName, gameNode);
    for (const Tab& tab : workspace().tabs) ImGui::DockBuilderDockWindow(tab.name.c_str(), toolsNode);
    ImGui::DockBuilderFinish(dockspaceId);
}

// A menu of the saved layouts. Returns a copy of the name that was clicked,
// since what is done with it changes the list.
std::optional<std::string> drawLayoutList(const char* label, bool markActive)
{
    if (!ImGui::BeginMenu(label)) return std::nullopt;
    const Workspace& state = workspace();
    if (state.layouts.empty()) ImGui::TextDisabled("No saved layouts");
    std::optional<std::string> clicked;
    for (const std::string& layout : state.layouts) {
        if (ImGui::MenuItem(layout.c_str(), nullptr, markActive && layout == state.activeLayout)) clicked = layout;
    }
    ImGui::EndMenu();
    return clicked;
}

void drawLayoutsMenu()
{
    Workspace& state = workspace();
    ImGui::SetNextItemWidth(220.0f);
    const bool submitted = ImGui::InputText("##LayoutName", state.layoutName.data(), state.layoutName.size(),
        ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if (ImGui::Button("Save") || submitted) saveLayout(state.layoutName.data());

    if (const auto clicked = drawLayoutList("Load", true)) loadLayout(*clicked);
    if (const auto clicked = drawLayoutList("Delete", false)) deleteLayout(*clicked);
    ImGui::Separator();
    if (ImGui::MenuItem("Reset to Default")) {
        state.resetLayout = true;
        state.activeLayout.clear();
        state.status = "Restored the default layout.";
    }
    if (!state.status.empty()) {
        ImGui::Separator();
        debugUi::note(state.status);
    }
}

void drawPanelsMenu()
{
    Workspace& state = workspace();
    ImGui::MenuItem(gameViewportName, nullptr, &state.gameViewportOpen);
    for (Tab& tab : state.tabs) ImGui::MenuItem(tab.name.c_str(), nullptr, &tab.open);
}

void drawViewMenu()
{
    Appearance& look = appearance();
    float scale = look.scale;
    ImGui::SetNextItemWidth(140.0f * look.scale);
    bool changed = ImGui::SliderFloat("UI Scale", &scale, 1.0f, 3.0f, "%.2fx", ImGuiSliderFlags_AlwaysClamp);
    if (ImGui::MenuItem("Reset UI Scale")) {
        scale = 1.0f;
        changed = true;
    }
    if (changed) look.change(*look.theme, scale);
}

void drawThemesMenu()
{
    Appearance& look = appearance();
    const auto drawGroup = [&](const char* label, DebugUiTheme::Group group) {
        if (!ImGui::BeginMenu(label)) return;
        for (const DebugUiTheme& theme : debugUiThemes()) {
            if (theme.group != group) continue;
            const bool selected = look.theme == &theme;
            if (ImGui::MenuItem(theme.label, nullptr, selected) && !selected) look.change(theme, look.scale);
            debugUi::tooltip(theme.description);
        }
        ImGui::EndMenu();
    };
    drawGroup("Built-in", DebugUiTheme::Group::BuiltIn);
    drawGroup("Curated", DebugUiTheme::Group::Curated);
    drawGroup("ImGui Gallery", DebugUiTheme::Group::ImGuiGallery);
}

void drawMenuBar()
{
    if (!ImGui::BeginMainMenuBar()) return;
    Workspace& state = workspace();
    const auto menu = [](const char* name, const auto& draw) {
        if (!ImGui::BeginMenu(name)) return;
        draw();
        ImGui::EndMenu();
    };
    menu("Layouts", drawLayoutsMenu);
    menu("Panels", drawPanelsMenu);
    menu("View", drawViewMenu);
    menu("Themes", drawThemesMenu);
    if (ImGui::Button("Full Game View (F11)")) state.gameplayFullWindow = true;
    debugUi::tooltip("Hide the debug workspace and fill this window with the gameplay view. Press F11 to return.");
    for (const Menu& added : state.menus) menu(added.name.c_str(), added.draw);
    for (const DebugUi::DrawCallback& control : state.topBarControls) control();
    ImGui::EndMainMenuBar();
}

DebugUi::DrawResult drawGameViewport(DebugUi::GameViewport viewport)
{
    DebugUi::DrawResult result;
    Workspace& state = workspace();
    if (!state.gameViewportOpen) return result;
    if (state.requestedFocus == gameViewportName) {
        ImGui::SetNextWindowFocus();
        state.requestedFocus.clear();
    }
    if (ImGui::Begin(gameViewportName, &state.gameViewportOpen,
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        result.viewportFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
        const ImVec2 available = ImGui::GetContentRegionAvail();
        if (viewport.texture == 0 || viewport.width == 0 || viewport.height == 0) {
            ImGui::TextDisabled("The game render target is not available.");
        } else if (available.x > 0.0f && available.y > 0.0f) {
            // As large as fits, in the middle.
            const float aspect = static_cast<float>(viewport.width) / static_cast<float>(viewport.height);
            ImVec2 size { available.x, available.x / aspect };
            if (size.y > available.y) size = { available.y * aspect, available.y };
            const ImVec2 cursor = ImGui::GetCursorPos();
            ImGui::SetCursorPos({
                cursor.x + std::max(0.0f, (available.x - size.x) * 0.5f),
                cursor.y + std::max(0.0f, (available.y - size.y) * 0.5f),
            });
            ImGui::Image(viewport.texture, size);
            const ImVec2 minimum = ImGui::GetItemRectMin();
            const ImVec2 maximum = ImGui::GetItemRectMax();
            result.viewportX = minimum.x;
            result.viewportY = minimum.y;
            result.viewportWidth = maximum.x - minimum.x;
            result.viewportHeight = maximum.y - minimum.y;
            result.viewportHovered = ImGui::IsItemHovered();
        }
    }
    ImGui::End();
    return result;
}

const ImGuiWindowSettings* savedPlacement(const Tab& tab)
{
    return ImGui::FindWindowSettingsByID(ImHashStr(tab.name.c_str()));
}

// Where the first tab that has a dock node is.
// Read the placement from the loaded settings as well as from live windows: on
// the first frame no window exists yet, and that is exactly when a new tab must
// be told where to go.
ImGuiID toolsDock()
{
    for (const Tab& tab : workspace().tabs) {
        const ImGuiWindow* window = ImGui::FindWindowByName(tab.name.c_str());
        if (window != nullptr && window->DockId != 0) return window->DockId;
        const ImGuiWindowSettings* settings = savedPlacement(tab);
        if (settings != nullptr && settings->DockId != 0) return settings->DockId;
    }
    return 0;
}

void drawTabs()
{
    Workspace& state = workspace();
    const ImGuiID dock = toolsDock();
    for (Tab& tab : state.tabs) {
        if (!tab.open) continue;
        const bool exists = ImGui::FindWindowByName(tab.name.c_str()) != nullptr;
        if (exists && tab.name == state.requestedFocus) {
            ImGui::SetNextWindowFocus();
            state.requestedFocus.clear();
        }
        // A tab added after imgui.ini was written has no saved placement and
        // would open as a floating window over the game. Dock it beside the
        // others instead, which is where the default layout puts every tab.
        if (dock != 0 && !exists && savedPlacement(tab) == nullptr) {
            ImGui::SetNextWindowDockID(dock, ImGuiCond_FirstUseEver);
        }
        if (ImGui::Begin(tab.name.c_str(), &tab.open)) {
            // Begin permits hidden, newly created dock tabs to submit their
            // contents for first-frame sizing. Their dock already supplies a
            // size, and callbacks can load editor files and GPU thumbnails.
            // Keep that work lazy until the tab is actually selected.
            const ImGuiWindow* window = ImGui::GetCurrentWindow();
            if (!window->DockIsActive || window->DockTabIsVisible) tab.draw();
        }
        ImGui::End();
    }
}

} // namespace

void DebugUi::initialize()
{
    appearance() = {};
    appearance().apply();
    workspace().gameplayFullWindow = false;
    refreshLayouts();
    addAppearanceSettings();
}

void DebugUi::addTab(std::string name, DrawCallback callback)
{
    workspace().tabs.push_back({ std::move(name), std::move(callback) });
}

void DebugUi::requestTabFocus(std::string name)
{
    workspace().requestedFocus = std::move(name);
}

void DebugUi::requestGameViewportFocus()
{
    workspace().gameViewportOpen = true;
    requestTabFocus(gameViewportName);
}

void DebugUi::addMenu(std::string name, DrawCallback callback)
{
    workspace().menus.push_back({ std::move(name), std::move(callback) });
}

void DebugUi::addTopBarControl(DrawCallback callback)
{
    workspace().topBarControls.push_back(std::move(callback));
}

void DebugUi::clearTabs()
{
    Workspace& state = workspace();
    state.tabs.clear();
    state.menus.clear();
    state.topBarControls.clear();
    state.requestedFocus.clear();
}

DebugUi::DrawResult DebugUi::draw(GameViewport gameViewport)
{
    if (!appearance().baseStyle) appearance().apply();

    Workspace& state = workspace();
    if (ImGui::Shortcut(ImGuiKey_F11,
            ImGuiInputFlags_RouteGlobal | ImGuiInputFlags_RouteOverFocused | ImGuiInputFlags_RouteOverActive)) {
        state.gameplayFullWindow = !state.gameplayFullWindow;
    }
    if (!state.gameplayFullWindow) drawMenuBar();
    // Its button may have been pressed just now.
    if (state.gameplayFullWindow) return { .gameplayFullWindow = true };

    const ImGuiID dockspaceId = ImGui::GetID("SokobanDockSpace");
    const bool dockspaceExisted = ImGui::DockBuilderGetNode(dockspaceId) != nullptr;
    ImGui::DockSpaceOverViewport(dockspaceId, ImGui::GetMainViewport(), ImGuiDockNodeFlags_None);
    if (state.resetLayout || !dockspaceExisted) {
        buildDefaultLayout(dockspaceId);
        state.resetLayout = false;
    }

    const DrawResult result = drawGameViewport(gameViewport);
    drawTabs();
    return result;
}

} // namespace sokoban
