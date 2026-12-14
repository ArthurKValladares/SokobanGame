#pragma once

#include <imgui.h>

namespace sokoban::debugUiColors {

// ImGui has no status text colors. Use darker inks on paper and other light themes.
inline bool lightBackground()
{
    const ImVec4& bg = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
    return 0.299f * bg.x + 0.587f * bg.y + 0.114f * bg.z > 0.5f;
}

inline ImVec4 warning()
{
    return lightBackground() ? ImVec4(0.52f, 0.32f, 0.09f, 1.0f)
                             : ImVec4(1.0f, 0.72f, 0.25f, 1.0f);
}

inline ImVec4 error()
{
    return lightBackground() ? ImVec4(0.62f, 0.18f, 0.13f, 1.0f)
                             : ImVec4(1.0f, 0.38f, 0.32f, 1.0f);
}

} // namespace sokoban::debugUiColors
