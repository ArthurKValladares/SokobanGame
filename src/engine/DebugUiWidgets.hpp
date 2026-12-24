#pragma once

// Small widgets the developer windows share. None of them takes memory from
// the heap, so they are fit to be drawn every frame.

#include "engine/DebugUiColors.hpp"
#include <imgui.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string_view>

namespace sokoban::debugUi {

// Text put together for one widget, on the stack.
class Label {
public:
    Label() = default;
    template <class... Arguments>
        requires(sizeof...(Arguments) > 0)
    explicit Label(const char* format, Arguments... arguments)
    {
        append(format, arguments...);
    }

    // What does not fit is left out.
    template <class... Arguments>
        requires(sizeof...(Arguments) > 0)
    void append(const char* format, Arguments... arguments)
    {
        const int written = std::snprintf(text_ + length_, sizeof(text_) - length_, format, arguments...);
        length_ = std::min(length_ + static_cast<std::size_t>(std::max(written, 0)), sizeof(text_) - 1);
    }

    [[nodiscard]] bool empty() const { return length_ == 0; }
    operator const char*() const { return text_; } // NOLINT(google-explicit-constructor)
    operator std::string_view() const { return { text_, length_ }; } // NOLINT(google-explicit-constructor)

private:
    char text_[256] {};
    std::size_t length_ = 0;
};

inline void text(std::string_view line)
{
    ImGui::TextUnformatted(line.data(), line.data() + line.size());
}

inline void paragraph(std::string_view line)
{
    ImGui::TextWrapped("%.*s", static_cast<int>(line.size()), line.data());
}

// Text in the quiet color, on one line.
inline void note(std::string_view line)
{
    ImGui::TextDisabled("%.*s", static_cast<int>(line.size()), line.data());
}

// Explains the widget before it.
inline void tooltip(std::string_view explanation, ImGuiHoveredFlags flags = ImGuiHoveredFlags_None)
{
    if (ImGui::IsItemHovered(flags)) {
        ImGui::SetTooltip("%.*s", static_cast<int>(explanation.size()), explanation.data());
    }
}

[[nodiscard]] inline bool button(const char* label, bool enabled)
{
    ImGui::BeginDisabled(!enabled);
    const bool pressed = ImGui::Button(label);
    ImGui::EndDisabled();
    return pressed;
}

[[nodiscard]] inline bool smallButton(const char* label, bool enabled)
{
    ImGui::BeginDisabled(!enabled);
    const bool pressed = ImGui::SmallButton(label);
    ImGui::EndDisabled();
    return pressed;
}

// While it lives, buttons look pressed if `selected`.
class SelectedButton {
public:
    explicit SelectedButton(bool selected)
        : selected_(selected)
    {
        if (selected_) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
    }
    ~SelectedButton()
    {
        if (selected_) ImGui::PopStyleColor();
    }
    SelectedButton(const SelectedButton&) = delete;
    SelectedButton& operator=(const SelectedButton&) = delete;

private:
    bool selected_;
};

// A combo box with a line for each index up to `count`, named by
// nameOf(index), which leaves an index out by returning null. Returns the
// line that was clicked.
template <class NameOf>
[[nodiscard]] std::optional<std::size_t> combo(const char* label, const char* preview,
    std::size_t count, std::optional<std::size_t> selected, const NameOf& nameOf)
{
    if (!ImGui::BeginCombo(label, preview)) return std::nullopt;
    std::optional<std::size_t> clicked;
    for (std::size_t index = 0; index < count; ++index) {
        const char* name = nameOf(index);
        if (name == nullptr) continue;
        ImGui::PushID(static_cast<int>(index));
        if (ImGui::Selectable(name, index == selected)) clicked = index;
        if (index == selected) ImGui::SetItemDefaultFocus();
        ImGui::PopID();
    }
    ImGui::EndCombo();
    return clicked;
}

// A combo box over an enum whose values count up from zero. `names` lists them
// the way ImGui wants it, each ended by a \0. Returns whether it changed.
template <class Enum>
[[nodiscard]] bool enumCombo(const char* label, Enum& value, const char* names)
{
    int index = static_cast<int>(value);
    if (!ImGui::Combo(label, &index, names)) return false;
    value = static_cast<Enum>(index);
    return true;
}

[[nodiscard]] constexpr double mebibytes(std::uint64_t bytes)
{
    return static_cast<double>(bytes) / (1024.0 * 1024.0);
}

// For %llu, which std::uint64_t does not fit on every platform.
[[nodiscard]] constexpr unsigned long long count(std::uint64_t value)
{
    return value;
}

} // namespace sokoban::debugUi
