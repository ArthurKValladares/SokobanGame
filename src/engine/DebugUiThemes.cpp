#include "engine/DebugUiThemes.hpp"

#include <algorithm>
#include <array>

namespace sokoban {
namespace {

using Group = DebugUiTheme::Group;
using ColorOverride = DebugUiThemeColor;
using Palette = DebugUiThemePalette;
using Shape = DebugUiThemeShape;

ImVec4 color(std::uint32_t rgb, float alpha = 1.0f)
{
    return {
        static_cast<float>((rgb >> 16U) & 0xffU) / 255.0f,
        static_cast<float>((rgb >> 8U) & 0xffU) / 255.0f,
        static_cast<float>(rgb & 0xffU) / 255.0f,
        alpha,
    };
}

void applyPalette(const Palette& palette, ImGuiStyle& style)
{
    ImVec4* colors = style.Colors;
    colors[ImGuiCol_Text] = color(palette.text);
    colors[ImGuiCol_TextDisabled] = color(palette.textDisabled);
    colors[ImGuiCol_WindowBg] = color(palette.window);
    colors[ImGuiCol_ChildBg] = color(palette.child);
    colors[ImGuiCol_PopupBg] = color(palette.popup);
    colors[ImGuiCol_Border] = color(palette.border);
    colors[ImGuiCol_BorderShadow] = color(palette.window, 0.0f);
    colors[ImGuiCol_FrameBg] = color(palette.surface);
    colors[ImGuiCol_FrameBgHovered] = color(palette.surfaceHovered);
    colors[ImGuiCol_FrameBgActive] = color(palette.surfaceActive);
    colors[ImGuiCol_TitleBg] = color(palette.child);
    colors[ImGuiCol_TitleBgActive] = color(palette.surface);
    colors[ImGuiCol_TitleBgCollapsed] = color(palette.child);
    colors[ImGuiCol_MenuBarBg] = color(palette.child);
    colors[ImGuiCol_ScrollbarBg] = color(palette.child);
    colors[ImGuiCol_ScrollbarGrab] = color(palette.surface);
    colors[ImGuiCol_ScrollbarGrabHovered] = color(palette.surfaceHovered);
    colors[ImGuiCol_ScrollbarGrabActive] = color(palette.surfaceActive);
    colors[ImGuiCol_CheckMark] = color(palette.accent);
    colors[ImGuiCol_CheckboxSelectedBg] = color(palette.accent);
    colors[ImGuiCol_SliderGrab] = color(palette.accent);
    colors[ImGuiCol_SliderGrabActive] = color(palette.accentActive);
    colors[ImGuiCol_Button] = color(palette.surface);
    colors[ImGuiCol_ButtonHovered] = color(palette.surfaceHovered);
    colors[ImGuiCol_ButtonActive] = color(palette.surfaceActive);
    colors[ImGuiCol_Header] = color(palette.surface);
    colors[ImGuiCol_HeaderHovered] = color(palette.surfaceHovered);
    colors[ImGuiCol_HeaderActive] = color(palette.surfaceActive);
    colors[ImGuiCol_Separator] = color(palette.border);
    colors[ImGuiCol_SeparatorHovered] = color(palette.accentHovered);
    colors[ImGuiCol_SeparatorActive] = color(palette.accentActive);
    colors[ImGuiCol_ResizeGrip] = color(palette.accent, 0.25f);
    colors[ImGuiCol_ResizeGripHovered] = color(palette.accentHovered, 0.67f);
    colors[ImGuiCol_ResizeGripActive] = color(palette.accentActive);
    colors[ImGuiCol_InputTextCursor] = color(palette.accent);
    colors[ImGuiCol_TabHovered] = color(palette.surfaceHovered);
    colors[ImGuiCol_Tab] = color(palette.surface);
    colors[ImGuiCol_TabSelected] = color(palette.surfaceActive);
    colors[ImGuiCol_TabSelectedOverline] = color(palette.accent);
    colors[ImGuiCol_TabDimmed] = color(palette.child);
    colors[ImGuiCol_TabDimmedSelected] = color(palette.surface);
    colors[ImGuiCol_TabDimmedSelectedOverline] = color(palette.textDisabled);
    colors[ImGuiCol_DockingPreview] = color(palette.accent, 0.70f);
    colors[ImGuiCol_DockingEmptyBg] = color(palette.window);
    colors[ImGuiCol_PlotLines] = color(palette.textDisabled);
    colors[ImGuiCol_PlotLinesHovered] = color(palette.accentHovered);
    colors[ImGuiCol_PlotHistogram] = color(palette.positive);
    colors[ImGuiCol_PlotHistogramHovered] = color(palette.warning);
    colors[ImGuiCol_TableHeaderBg] = color(palette.surface);
    colors[ImGuiCol_TableBorderStrong] = color(palette.border);
    colors[ImGuiCol_TableBorderLight] = color(palette.border, 0.55f);
    colors[ImGuiCol_TableRowBg] = color(palette.window, 0.0f);
    colors[ImGuiCol_TableRowBgAlt] = color(palette.surface, 0.35f);
    colors[ImGuiCol_TextLink] = color(palette.accent);
    colors[ImGuiCol_TextSelectedBg] = color(palette.accent, 0.35f);
    colors[ImGuiCol_TreeLines] = color(palette.border);
    colors[ImGuiCol_DragDropTarget] = color(palette.warning);
    colors[ImGuiCol_DragDropTargetBg] = color(palette.warning, 0.15f);
    colors[ImGuiCol_UnsavedMarker] = color(palette.warning);
    colors[ImGuiCol_NavCursor] = color(palette.accent);
    colors[ImGuiCol_NavWindowingHighlight] = color(palette.text, 0.70f);
    colors[ImGuiCol_NavWindowingDimBg] = color(0x000000, 0.20f);
    colors[ImGuiCol_ModalWindowDimBg] = color(0x000000, 0.35f);
}

constexpr std::array layeredPaperOverrides {
    ColorOverride { ImGuiCol_BorderShadow, 0x503a21, 0.20f },
    ColorOverride { ImGuiCol_TabSelectedOverline, 0xb88946 },
    ColorOverride { ImGuiCol_Header, 0xd6e5d9 },
    ColorOverride { ImGuiCol_HeaderHovered, 0xc3dacf },
    ColorOverride { ImGuiCol_CheckboxSelectedBg, 0xd6e5d9 },
    ColorOverride { ImGuiCol_ScrollbarGrab, 0x859f96 },
    ColorOverride { ImGuiCol_ScrollbarGrabHovered, 0x567d76 },
    ColorOverride { ImGuiCol_ScrollbarGrabActive, 0x2c5c5d },
    // Slider values are drawn over the handle in the same ink as labels.
    ColorOverride { ImGuiCol_SliderGrab, 0xa0c2b7 },
    ColorOverride { ImGuiCol_SliderGrabActive, 0x88aea4 },
};

void applyShape(const Shape& shape, ImGuiStyle& style)
{
    style.WindowPadding = shape.windowPadding;
    style.FramePadding = shape.framePadding;
    style.CellPadding = shape.cellPadding;
    style.ItemSpacing = shape.itemSpacing;
    style.ItemInnerSpacing = shape.itemInnerSpacing;
    style.IndentSpacing = shape.indentSpacing;
    style.ScrollbarSize = shape.scrollbarSize;
    style.GrabMinSize = shape.grabMinSize;
    style.WindowBorderSize = shape.windowBorderSize;
    style.ChildBorderSize = shape.childBorderSize;
    style.PopupBorderSize = shape.popupBorderSize;
    style.FrameBorderSize = shape.frameBorderSize;
    style.TabBorderSize = shape.tabBorderSize;
    style.TabBarBorderSize = shape.tabBarBorderSize;
    style.TabBarOverlineSize = shape.tabBarOverlineSize;
    style.DockingSeparatorSize = shape.dockingSeparatorSize;
    style.WindowTitleAlign = shape.windowTitleAlign;
    style.WindowMenuButtonPosition = shape.windowMenuButtonPosition;
    style.WindowRounding = shape.windowRounding;
    style.ChildRounding = shape.childRounding;
    style.PopupRounding = shape.popupRounding;
    style.FrameRounding = shape.frameRounding;
    style.ScrollbarRounding = shape.scrollbarRounding;
    style.GrabRounding = shape.grabRounding;
    style.TabRounding = shape.tabRounding;
}

// The community themes are adapted to the current ImGui style fields from
// https://github.com/ocornut/imgui/issues/707
const auto themes = std::to_array<DebugUiTheme>({
    {
        .label = "Dear ImGui Dark",
        .key = "Dark",
        .description = "Dear ImGui's default dark palette.",
        .group = Group::BuiltIn,
        .base = ImGui::StyleColorsDark,
    },
    {
        .label = "Dear ImGui Light",
        .key = "Light",
        .description = "Dear ImGui's default light palette.",
        .group = Group::BuiltIn,
        .base = ImGui::StyleColorsLight,
    },
    {
        .label = "Dear ImGui Classic",
        .key = "Classic",
        .description = "Dear ImGui's original high-contrast palette.",
        .group = Group::BuiltIn,
        .base = ImGui::StyleColorsClassic,
    },
    {
        .label = "Layered Paper",
        .key = "LayeredPaper",
        .description = "Stacked ivory sheets with dark teal ink and fine brass accents.",
        .group = Group::Curated,
        .base = ImGui::StyleColorsLight,
        .palette = Palette {
            .text = 0x203c40, .textDisabled = 0x546560,
            .window = 0xf3eddf, .child = 0xece4d2, .popup = 0xfffbf2, .border = 0xbaae96,
            .surface = 0xfffbf2, .surfaceHovered = 0xd6e5d9, .surfaceActive = 0xafccc4,
            .accent = 0x2c5c5d, .accentHovered = 0x36726c, .accentActive = 0x20494a,
            .warning = 0x875718, .positive = 0x386343,
        },
        .overrides = layeredPaperOverrides,
        .shape = Shape {
            .windowPadding = { 12.0f, 12.0f }, .framePadding = { 6.0f, 4.0f },
            .itemSpacing = { 8.0f, 6.0f }, .scrollbarSize = 14.0f, .grabMinSize = 12.0f,
            .frameBorderSize = 1.0f, .tabBorderSize = 1.0f,
            .windowRounding = 0.0f, .childRounding = 0.0f, .popupRounding = 0.0f, .frameRounding = 0.0f,
            .scrollbarRounding = 0.0f, .grabRounding = 0.0f, .tabRounding = 0.0f,
        },
    },
    {
        .label = "High Contrast",
        .key = "HighContrast",
        .description = "Near-black surfaces, bright text, and strong focus indicators.",
        .group = Group::Curated,
        .base = ImGui::StyleColorsDark,
        .palette = Palette {
            .text = 0xffffff, .textDisabled = 0xb0b0b0,
            .window = 0x000000, .child = 0x080808, .popup = 0x101010, .border = 0xffffff,
            .surface = 0x161616, .surfaceHovered = 0x004e7a, .surfaceActive = 0x007acc,
            .accent = 0x00c8ff, .accentHovered = 0xffffff, .accentActive = 0xffd400,
            .warning = 0xffd400, .positive = 0x53ff7a,
        },
        .shape = Shape {
            .framePadding = { 6.0f, 4.0f }, .itemSpacing = { 8.0f, 5.0f }, .frameBorderSize = 1.0f,
            .windowRounding = 0.0f, .childRounding = 0.0f, .popupRounding = 0.0f, .frameRounding = 0.0f,
            .scrollbarRounding = 0.0f, .grabRounding = 0.0f, .tabRounding = 0.0f,
        },
    },
    {
        .label = "Dracula",
        .key = "Dracula",
        .description = "Deep violet surfaces with bright purple and cyan accents.",
        .group = Group::Curated,
        .base = ImGui::StyleColorsDark,
        .palette = Palette {
            .text = 0xf8f8f2, .textDisabled = 0x6272a4,
            .window = 0x282a36, .child = 0x21222c, .popup = 0x343746, .border = 0x44475a,
            .surface = 0x343746, .surfaceHovered = 0x44475a, .surfaceActive = 0x6272a4,
            .accent = 0xbd93f9, .accentHovered = 0xff79c6, .accentActive = 0x8be9fd,
            .warning = 0xffb86c, .positive = 0x50fa7b,
        },
        .shape = Shape {
            .windowPadding = { 10.0f, 10.0f }, .framePadding = { 6.0f, 4.0f },
            .itemSpacing = { 8.0f, 6.0f }, .scrollbarSize = 14.0f, .grabMinSize = 12.0f,
            .frameBorderSize = 1.0f,
            .windowRounding = 6.0f, .childRounding = 4.0f, .popupRounding = 4.0f, .frameRounding = 4.0f,
            .scrollbarRounding = 12.0f, .grabRounding = 4.0f, .tabRounding = 4.0f,
        },
    },
    {
        .label = "Nord",
        .key = "Nord",
        .description = "An arctic blue palette with muted, low-glare contrast.",
        .group = Group::Curated,
        .base = ImGui::StyleColorsDark,
        .palette = Palette {
            .text = 0xd8dee9, .textDisabled = 0x7b88a1,
            .window = 0x2e3440, .child = 0x272c36, .popup = 0x3b4252, .border = 0x4c566a,
            .surface = 0x3b4252, .surfaceHovered = 0x434c5e, .surfaceActive = 0x4c566a,
            .accent = 0x88c0d0, .accentHovered = 0x81a1c1, .accentActive = 0x5e81ac,
            .warning = 0xebcb8b, .positive = 0xa3be8c,
        },
        .shape = Shape {
            .windowRounding = 5.0f, .childRounding = 4.0f, .popupRounding = 4.0f, .tabRounding = 4.0f,
        },
    },
    {
        .label = "Catppuccin Mocha",
        .key = "CatppuccinMocha",
        .description = "A warm dark palette with pastel blue and mauve accents.",
        .group = Group::Curated,
        .base = ImGui::StyleColorsDark,
        .palette = Palette {
            .text = 0xcdd6f4, .textDisabled = 0x7f849c,
            .window = 0x1e1e2e, .child = 0x181825, .popup = 0x313244, .border = 0x45475a,
            .surface = 0x313244, .surfaceHovered = 0x45475a, .surfaceActive = 0x585b70,
            .accent = 0x89b4fa, .accentHovered = 0xb4befe, .accentActive = 0xcba6f7,
            .warning = 0xfab387, .positive = 0xa6e3a1,
        },
        .shape = Shape {
            .windowPadding = { 12.0f, 12.0f }, .framePadding = { 6.0f, 4.0f },
            .itemSpacing = { 8.0f, 6.0f }, .scrollbarSize = 14.0f, .grabMinSize = 12.0f,
            .windowRounding = 8.0f, .childRounding = 5.0f, .popupRounding = 5.0f, .frameRounding = 5.0f,
            .scrollbarRounding = 12.0f, .grabRounding = 5.0f, .tabRounding = 5.0f,
        },
    },
    {
        .label = "Gruvbox Dark",
        .key = "GruvboxDark",
        .description = "Warm retro neutrals with earthy blue and aqua accents.",
        .group = Group::Curated,
        .base = ImGui::StyleColorsDark,
        .palette = Palette {
            .text = 0xebdbb2, .textDisabled = 0x928374,
            .window = 0x282828, .child = 0x1d2021, .popup = 0x3c3836, .border = 0x665c54,
            .surface = 0x3c3836, .surfaceHovered = 0x504945, .surfaceActive = 0x665c54,
            .accent = 0x83a598, .accentHovered = 0x8ec07c, .accentActive = 0xd3869b,
            .warning = 0xfabd2f, .positive = 0xb8bb26,
        },
        .shape = Shape {
            .windowPadding = { 10.0f, 10.0f }, .framePadding = { 6.0f, 4.0f },
            .itemSpacing = { 8.0f, 4.0f }, .scrollbarSize = 14.0f, .grabMinSize = 12.0f,
            .frameBorderSize = 1.0f,
            .windowRounding = 2.0f, .childRounding = 2.0f, .popupRounding = 2.0f, .frameRounding = 2.0f,
            .scrollbarRounding = 2.0f, .grabRounding = 2.0f, .tabRounding = 2.0f,
        },
    },
    {
        .label = "Solarized Dark",
        .key = "SolarizedDark",
        .description = "Low-glare blue-green surfaces with balanced contrast.",
        .group = Group::Curated,
        .base = ImGui::StyleColorsDark,
        .palette = Palette {
            .text = 0x93a1a1, .textDisabled = 0x586e75,
            .window = 0x002b36, .child = 0x00212b, .popup = 0x073642, .border = 0x586e75,
            .surface = 0x073642, .surfaceHovered = 0x174b57, .surfaceActive = 0x586e75,
            .accent = 0x268bd2, .accentHovered = 0x2aa198, .accentActive = 0x6c71c4,
            .warning = 0xb58900, .positive = 0x859900,
        },
        .shape = Shape {
            .windowPadding = { 9.0f, 9.0f }, .framePadding = { 6.0f, 4.0f }, .itemSpacing = { 7.0f, 5.0f },
            .windowRounding = 3.0f, .scrollbarRounding = 3.0f,
        },
    },
    {
        .label = "Solarized Light",
        .key = "SolarizedLight",
        .description = "A warm light theme using Solarized's symmetric palette.",
        .group = Group::Curated,
        .base = ImGui::StyleColorsLight,
        .palette = Palette {
            .text = 0x586e75, .textDisabled = 0x93a1a1,
            .window = 0xfdf6e3, .child = 0xeee8d5, .popup = 0xfffbeb, .border = 0x93a1a1,
            .surface = 0xeee8d5, .surfaceHovered = 0xd8d2c1, .surfaceActive = 0x93a1a1,
            .accent = 0x268bd2, .accentHovered = 0x2aa198, .accentActive = 0x6c71c4,
            .warning = 0xb58900, .positive = 0x859900,
        },
        .shape = Shape {
            .windowPadding = { 9.0f, 9.0f }, .framePadding = { 6.0f, 4.0f }, .itemSpacing = { 7.0f, 5.0f },
            .windowRounding = 3.0f, .scrollbarRounding = 3.0f,
        },
    },
    {
        .label = "Tokyo Night",
        .key = "TokyoNight",
        .description = "Midnight navy surfaces with vivid blue and violet accents.",
        .group = Group::Curated,
        .base = ImGui::StyleColorsDark,
        .palette = Palette {
            .text = 0xc0caf5, .textDisabled = 0x545c7e,
            .window = 0x1a1b26, .child = 0x16161e, .popup = 0x24283b, .border = 0x414868,
            .surface = 0x24283b, .surfaceHovered = 0x292e42, .surfaceActive = 0x414868,
            .accent = 0x7aa2f7, .accentHovered = 0x2ac3de, .accentActive = 0xbb9af7,
            .warning = 0xe0af68, .positive = 0x9ece6a,
        },
        .shape = Shape {
            .windowPadding = { 9.0f, 9.0f }, .framePadding = { 6.0f, 4.0f }, .itemSpacing = { 8.0f, 5.0f },
            .windowRounding = 5.0f, .childRounding = 4.0f, .popupRounding = 4.0f, .tabRounding = 4.0f,
        },
    },
    {
        .label = "Rose Pine",
        .key = "RosePine",
        .description = "Soft ink surfaces with rose, foam, and iris accents.",
        .group = Group::Curated,
        .base = ImGui::StyleColorsDark,
        .palette = Palette {
            .text = 0xe0def4, .textDisabled = 0x6e6a86,
            .window = 0x191724, .child = 0x13111d, .popup = 0x1f1d2e, .border = 0x403d52,
            .surface = 0x1f1d2e, .surfaceHovered = 0x26233a, .surfaceActive = 0x403d52,
            .accent = 0xc4a7e7, .accentHovered = 0x9ccfd8, .accentActive = 0x31748f,
            .warning = 0xf6c177, .positive = 0x9ccfd8,
        },
        .shape = Shape {
            .windowPadding = { 11.0f, 11.0f }, .framePadding = { 6.0f, 4.0f },
            .itemSpacing = { 8.0f, 6.0f }, .scrollbarSize = 14.0f, .grabMinSize = 12.0f,
            .windowRounding = 8.0f, .childRounding = 5.0f, .popupRounding = 5.0f, .frameRounding = 5.0f,
            .scrollbarRounding = 12.0f, .grabRounding = 5.0f, .tabRounding = 5.0f,
        },
    },
    {
        .label = "One Dark",
        .key = "OneDark",
        .description = "Graphite surfaces with crisp blue and purple accents.",
        .group = Group::Curated,
        .base = ImGui::StyleColorsDark,
        .palette = Palette {
            .text = 0xabb2bf, .textDisabled = 0x5c6370,
            .window = 0x282c34, .child = 0x21252b, .popup = 0x2c323c, .border = 0x4b5263,
            .surface = 0x2c323c, .surfaceHovered = 0x3e4451, .surfaceActive = 0x4b5263,
            .accent = 0x61afef, .accentHovered = 0x56b6c2, .accentActive = 0xc678dd,
            .warning = 0xe5c07b, .positive = 0x98c379,
        },
        .shape = Shape {
            .frameBorderSize = 1.0f, .dockingSeparatorSize = 3.0f,
            .windowRounding = 3.0f, .scrollbarRounding = 3.0f,
        },
    },
    {
        .label = "Everforest",
        .key = "Everforest",
        .description = "Muted forest greens and warm, comfortable foregrounds.",
        .group = Group::Curated,
        .base = ImGui::StyleColorsDark,
        .palette = Palette {
            .text = 0xd3c6aa, .textDisabled = 0x7a8478,
            .window = 0x2d353b, .child = 0x232a2e, .popup = 0x3d484d, .border = 0x4f585e,
            .surface = 0x343f44, .surfaceHovered = 0x3d484d, .surfaceActive = 0x475258,
            .accent = 0x7fbbb3, .accentHovered = 0x83c092, .accentActive = 0xd699b6,
            .warning = 0xdbbc7f, .positive = 0xa7c080,
        },
        .shape = Shape {
            .windowPadding = { 10.0f, 10.0f }, .framePadding = { 6.0f, 4.0f },
            .itemSpacing = { 8.0f, 6.0f },
            .windowRounding = 6.0f, .childRounding = 4.0f, .popupRounding = 4.0f, .frameRounding = 4.0f,
            .scrollbarRounding = 6.0f, .grabRounding = 4.0f, .tabRounding = 4.0f,
        },
    },
    {
        .label = "Deep Blue",
        .key = "DeepBlue",
        .description = "An early ImGui gallery favorite with rounded windows and square scrollbars.",
        .group = Group::ImGuiGallery,
        .base = ImGui::StyleColorsDark,
        .palette = Palette {
            .text = 0xf2f5f8, .textDisabled = 0x8294a6,
            .window = 0x101722, .child = 0x0b111a, .popup = 0x162536, .border = 0x2d4f6c,
            .surface = 0x1b3044, .surfaceHovered = 0x245477, .surfaceActive = 0x3279a8,
            .accent = 0x65b9eb, .accentHovered = 0x8bd1ff, .accentActive = 0x3d90c2,
            .warning = 0xe6b450, .positive = 0x69c796,
        },
        .shape = Shape {
            .windowRounding = 5.3f, .frameRounding = 2.3f, .scrollbarRounding = 0.0f, .grabRounding = 2.3f,
            .tabRounding = 2.3f,
        },
    },
    {
        .label = "Black & Green",
        .key = "BlackGreen",
        .description = "Compact near-black surfaces with vivid green controls.",
        .group = Group::ImGuiGallery,
        .base = ImGui::StyleColorsDark,
        .palette = Palette {
            .text = 0xe8f5eb, .textDisabled = 0x68816f,
            .window = 0x050806, .child = 0x09100b, .popup = 0x0d1710, .border = 0x244d2d,
            .surface = 0x102517, .surfaceHovered = 0x173921, .surfaceActive = 0x205c2d,
            .accent = 0x46e36f, .accentHovered = 0x75f293, .accentActive = 0xb2ffc3,
            .warning = 0xffd166, .positive = 0x6dea8d,
        },
        .shape = Shape {
            .scrollbarSize = 10.0f, .windowMenuButtonPosition = ImGuiDir_Right,
            .childRounding = 4.0f, .popupRounding = 4.0f, .frameRounding = 4.0f, .scrollbarRounding = 4.0f,
            .tabRounding = 4.0f,
        },
    },
    {
        .label = "Forest Green",
        .key = "ForestGreen",
        .description = "Roomy dark green panels with softly rounded controls.",
        .group = Group::ImGuiGallery,
        .base = ImGui::StyleColorsDark,
        .palette = Palette {
            .text = 0xdce8d8, .textDisabled = 0x71806f,
            .window = 0x152019, .child = 0x101712, .popup = 0x1c2b21, .border = 0x405544,
            .surface = 0x24372a, .surfaceHovered = 0x31513b, .surfaceActive = 0x3f6b4c,
            .accent = 0x72b982, .accentHovered = 0x91cf9d, .accentActive = 0xb2ddb5,
            .warning = 0xd9ba73, .positive = 0x80c78b,
        },
        .shape = Shape {
            .windowPadding = { 10.0f, 10.0f }, .framePadding = { 6.0f, 4.0f },
            .itemSpacing = { 8.0f, 6.0f }, .scrollbarSize = 14.0f, .grabMinSize = 12.0f,
            .frameBorderSize = 1.0f,
            .windowRounding = 6.0f, .childRounding = 4.0f, .popupRounding = 4.0f, .frameRounding = 4.0f,
            .scrollbarRounding = 4.0f, .grabRounding = 4.0f, .tabRounding = 4.0f,
        },
    },
    {
        .label = "Amethyst",
        .key = "Amethyst",
        .description = "A dark violet interface with lilac highlights.",
        .group = Group::ImGuiGallery,
        .base = ImGui::StyleColorsDark,
        .palette = Palette {
            .text = 0xeee8f7, .textDisabled = 0x8b7d9d,
            .window = 0x1e1727, .child = 0x17111f, .popup = 0x291f35, .border = 0x58456d,
            .surface = 0x332642, .surfaceHovered = 0x49345e, .surfaceActive = 0x62427d,
            .accent = 0xbd82e6, .accentHovered = 0xd4a6f2, .accentActive = 0x9f62cc,
            .warning = 0xf1bd6b, .positive = 0x83cf9a,
        },
        .shape = Shape {
            .windowPadding = { 11.0f, 10.0f }, .framePadding = { 7.0f, 4.0f },
            .itemSpacing = { 8.0f, 6.0f },
            .windowRounding = 7.0f, .childRounding = 5.0f, .popupRounding = 5.0f, .frameRounding = 5.0f,
            .scrollbarRounding = 8.0f, .grabRounding = 5.0f, .tabRounding = 5.0f,
        },
    },
    {
        .label = "Sapphire",
        .key = "Sapphire",
        .description = "Deep blue surfaces with crisp sapphire focus states.",
        .group = Group::ImGuiGallery,
        .base = ImGui::StyleColorsDark,
        .palette = Palette {
            .text = 0xe8f0fa, .textDisabled = 0x788aa1,
            .window = 0x111a27, .child = 0x0c131d, .popup = 0x192638, .border = 0x385475,
            .surface = 0x20334a, .surfaceHovered = 0x294b70, .surfaceActive = 0x32689d,
            .accent = 0x4da3ff, .accentHovered = 0x78bdff, .accentActive = 0x267fd4,
            .warning = 0xf0b35a, .positive = 0x6dcc9a,
        },
        .shape = Shape {
            .windowPadding = { 9.0f, 9.0f }, .framePadding = { 6.0f, 4.0f }, .itemSpacing = { 7.0f, 5.0f },
            .windowRounding = 5.0f, .popupRounding = 4.0f, .scrollbarRounding = 6.0f,
        },
    },
    {
        .label = "Amber",
        .key = "Amber",
        .description = "Charcoal and warm amber with compact, gently rounded widgets.",
        .group = Group::ImGuiGallery,
        .base = ImGui::StyleColorsDark,
        .palette = Palette {
            .text = 0xf0e6d2, .textDisabled = 0x8d806b,
            .window = 0x211c16, .child = 0x191510, .popup = 0x2b241b, .border = 0x5c4b34,
            .surface = 0x392f22, .surfaceHovered = 0x554329, .surfaceActive = 0x73552b,
            .accent = 0xf0a83a, .accentHovered = 0xffc45f, .accentActive = 0xd88922,
            .warning = 0xffd166, .positive = 0x9bcf75,
        },
        .shape = Shape {
            .framePadding = { 6.0f, 3.0f }, .itemSpacing = { 7.0f, 4.0f },
            .scrollbarRounding = 4.0f,
        },
    },
    {
        .label = "Crimson Vesuvius",
        .key = "CrimsonVesuvius",
        .description = "A dense charcoal-and-crimson theme with restrained rounding.",
        .group = Group::ImGuiGallery,
        .base = ImGui::StyleColorsDark,
        .palette = Palette {
            .text = 0xf2e9e9, .textDisabled = 0x8b7375,
            .window = 0x1d1718, .child = 0x151112, .popup = 0x291f20, .border = 0x62373c,
            .surface = 0x352326, .surfaceHovered = 0x542d33, .surfaceActive = 0x76343d,
            .accent = 0xd94a5b, .accentHovered = 0xef6a78, .accentActive = 0xb92f42,
            .warning = 0xe8a34a, .positive = 0x79c98a,
        },
        .shape = Shape {
            .windowPadding = { 10.0f, 10.0f }, .itemSpacing = { 8.0f, 4.0f }, .frameBorderSize = 1.0f,
            .windowRounding = 3.0f, .childRounding = 2.0f, .popupRounding = 2.0f, .frameRounding = 2.0f,
            .scrollbarRounding = 12.0f, .grabRounding = 2.0f,
        },
    },
    {
        .label = "Cyberpunk",
        .key = "Cyberpunk",
        .description = "Hard square edges, neon cyan, and magenta accents.",
        .group = Group::ImGuiGallery,
        .base = ImGui::StyleColorsDark,
        .palette = Palette {
            .text = 0xeafcff, .textDisabled = 0x637880,
            .window = 0x080b10, .child = 0x05070b, .popup = 0x10151d, .border = 0x174e5c,
            .surface = 0x111d26, .surfaceHovered = 0x123746, .surfaceActive = 0x214f60,
            .accent = 0x00e5ff, .accentHovered = 0xff3cac, .accentActive = 0xb967ff,
            .warning = 0xffd319, .positive = 0x38f89d,
        },
        .shape = Shape {
            .windowPadding = { 10.0f, 10.0f }, .framePadding = { 6.0f, 4.0f },
            .itemSpacing = { 8.0f, 4.0f }, .frameBorderSize = 1.0f,
            .windowRounding = 0.0f, .childRounding = 0.0f, .popupRounding = 0.0f, .frameRounding = 0.0f,
            .scrollbarRounding = 0.0f, .grabRounding = 0.0f, .tabRounding = 0.0f,
        },
    },
    {
        .label = "Paper & Ink",
        .key = "PaperAndInk",
        .description = "Warm paper with dark teal ink and brass accents.",
        .group = Group::ImGuiGallery,
        .base = ImGui::StyleColorsLight,
        .palette = Palette {
            .text = 0x233e42, .textDisabled = 0x596963,
            .window = 0xf4efdf, .child = 0xe9e2cf, .popup = 0xfffbef, .border = 0x6f6a5f,
            .surface = 0xe2dac5, .surfaceHovered = 0xcbd9ce, .surfaceActive = 0xafc7be,
            .accent = 0x285756, .accentHovered = 0x3b726d, .accentActive = 0x244a4b,
            .warning = 0x9b682e, .positive = 0x4f7c4a,
        },
        .shape = Shape {
            .windowPadding = { 12.0f, 12.0f }, .framePadding = { 6.0f, 4.0f },
            .itemSpacing = { 8.0f, 6.0f }, .scrollbarSize = 14.0f, .grabMinSize = 12.0f,
            .frameBorderSize = 1.0f, .tabBorderSize = 1.0f,
            .windowRounding = 2.0f, .childRounding = 2.0f, .popupRounding = 2.0f, .frameRounding = 2.0f,
            .scrollbarRounding = 12.0f, .grabRounding = 2.0f, .tabRounding = 2.0f,
        },
    },
    {
        .label = "Rose Quartz",
        .key = "RoseQuartz",
        .description = "Generous spacing, pill-like controls, and muted rose accents.",
        .group = Group::ImGuiGallery,
        .base = ImGui::StyleColorsDark,
        .palette = Palette {
            .text = 0xf3e8ed, .textDisabled = 0x9a7f8b,
            .window = 0x241b22, .child = 0x1b151a, .popup = 0x30242d, .border = 0x604552,
            .surface = 0x3a2a34, .surfaceHovered = 0x533845, .surfaceActive = 0x714958,
            .accent = 0xe59aaa, .accentHovered = 0xf2b6c2, .accentActive = 0xc8778b,
            .warning = 0xe9b66d, .positive = 0x8bc7a2,
        },
        .shape = Shape {
            .windowPadding = { 10.0f, 10.0f }, .framePadding = { 6.0f, 4.0f },
            .itemSpacing = { 8.0f, 5.0f }, .scrollbarSize = 14.0f, .grabMinSize = 12.0f,
            .windowRounding = 10.0f, .childRounding = 6.0f, .popupRounding = 6.0f, .frameRounding = 6.0f,
            .scrollbarRounding = 12.0f, .grabRounding = 6.0f, .tabRounding = 6.0f,
        },
    },
    {
        .label = "Nuklear Gray",
        .key = "NuklearGray",
        .description = "A compact industrial gray skin with subtle warm highlights.",
        .group = Group::ImGuiGallery,
        .base = ImGui::StyleColorsDark,
        .palette = Palette {
            .text = 0xe4e4e4, .textDisabled = 0x858585,
            .window = 0x252525, .child = 0x1d1d1d, .popup = 0x303030, .border = 0x555555,
            .surface = 0x3a3a3a, .surfaceHovered = 0x505050, .surfaceActive = 0x686868,
            .accent = 0xd99a4e, .accentHovered = 0xf0b96c, .accentActive = 0xbc7a30,
            .warning = 0xe5b65b, .positive = 0x83b97b,
        },
        .shape = Shape {
            .frameBorderSize = 1.0f,
            .windowRounding = 2.0f, .childRounding = 2.0f, .popupRounding = 2.0f, .frameRounding = 2.0f,
            .scrollbarRounding = 2.0f, .grabRounding = 2.0f, .tabRounding = 2.0f,
        },
    },
});

} // namespace

void DebugUiTheme::apply(ImGuiStyle& style) const
{
    base(&style);
    if (palette) applyPalette(*palette, style);
    for (const ColorOverride& change : overrides) style.Colors[change.item] = color(change.rgb, change.alpha);
    if (shape) applyShape(*shape, style);
}

std::span<const DebugUiTheme> debugUiThemes()
{
    return themes;
}

const DebugUiTheme* findDebugUiTheme(std::string_view key)
{
    const auto found = std::ranges::find(themes, key, &DebugUiTheme::key);
    return found == themes.end() ? nullptr : &*found;
}

const DebugUiTheme& defaultDebugUiTheme()
{
    static const DebugUiTheme& theme = *findDebugUiTheme("LayeredPaper");
    return theme;
}

} // namespace sokoban
