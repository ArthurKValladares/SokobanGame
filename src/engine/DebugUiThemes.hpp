#pragma once

#include <imgui.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace sokoban {

// The colors a theme picks, as 0xRRGGBB. Every widget takes one of them.
struct DebugUiThemePalette {
    std::uint32_t text, textDisabled;
    std::uint32_t window, child, popup, border;
    std::uint32_t surface, surfaceHovered, surfaceActive;
    std::uint32_t accent, accentHovered, accentActive;
    std::uint32_t warning, positive;
};

// A color of one theme alone, in place of what its palette gives.
struct DebugUiThemeColor {
    ImGuiCol item;
    std::uint32_t rgb;
    float alpha = 1.0f;
};

// Sizes and corners. These are the ones most themes keep.
struct DebugUiThemeShape {
    ImVec2 windowPadding { 8.0f, 8.0f };
    ImVec2 framePadding { 5.0f, 3.0f };
    ImVec2 cellPadding { 6.0f, 4.0f };
    ImVec2 itemSpacing { 6.0f, 4.0f };
    ImVec2 itemInnerSpacing { 6.0f, 4.0f };
    float indentSpacing = 20.0f;
    float scrollbarSize = 13.0f;
    float grabMinSize = 10.0f;
    float windowBorderSize = 1.0f;
    float childBorderSize = 1.0f;
    float popupBorderSize = 1.0f;
    float frameBorderSize = 0.0f;
    float tabBorderSize = 0.0f;
    float tabBarBorderSize = 1.0f;
    float tabBarOverlineSize = 2.0f;
    float dockingSeparatorSize = 1.0f;
    ImVec2 windowTitleAlign { 0.0f, 0.5f };
    ImGuiDir windowMenuButtonPosition = ImGuiDir_Left;
    float windowRounding = 4.0f;
    float childRounding = 3.0f;
    float popupRounding = 3.0f;
    float frameRounding = 3.0f;
    float scrollbarRounding = 9.0f;
    float grabRounding = 3.0f;
    float tabRounding = 3.0f;
};

// A look of the developer tools.
struct DebugUiTheme {
    enum class Group : std::uint8_t {
        BuiltIn,
        Curated,
        ImGuiGallery,
    };

    const char* label;
    // The name imgui.ini remembers it by, so it must not change.
    const char* key;
    const char* description;
    Group group;
    // ImGui's own theme that this one starts from.
    void (*base)(ImGuiStyle*);
    std::optional<DebugUiThemePalette> palette {};
    std::span<const DebugUiThemeColor> overrides {};
    std::optional<DebugUiThemeShape> shape {};

    void apply(ImGuiStyle& style) const;
};

// In the order the menu lists them.
[[nodiscard]] std::span<const DebugUiTheme> debugUiThemes();
[[nodiscard]] const DebugUiTheme& defaultDebugUiTheme();
// Null for a key no theme has.
[[nodiscard]] const DebugUiTheme* findDebugUiTheme(std::string_view key);

} // namespace sokoban
