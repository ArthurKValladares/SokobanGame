#pragma once

#include "engine/Math.hpp"

namespace sokoban::uiTheme {

// Linear RGB for the native UI compositor. Ink and paper are paired so text
// retains its contrast regardless of the light level in the underlying world.
inline constexpr Vec4 paper { 0.894f, 0.847f, 0.738f, 1.0f };
inline constexpr Vec4 paperShade { 0.742f, 0.698f, 0.584f, 1.0f };
inline constexpr Vec4 field { 0.952f, 0.922f, 0.840f, 1.0f };
inline constexpr Vec4 selectedField { 0.776f, 0.793f, 0.676f, 1.0f };
inline constexpr Vec4 ink { 0.017f, 0.048f, 0.055f, 1.0f };
inline constexpr Vec4 mutedInk { 0.103f, 0.140f, 0.133f, 1.0f };
inline constexpr Vec4 accent { 0.025f, 0.110f, 0.110f, 1.0f };
inline constexpr Vec4 brass { 0.458f, 0.281f, 0.097f, 1.0f };
inline constexpr Vec4 focusKnob { 0.338f, 0.183f, 0.051f, 1.0f };
inline constexpr Vec4 rule { 0.462f, 0.420f, 0.319f, 1.0f };
inline constexpr Vec4 onAccent { 0.975f, 0.943f, 0.856f, 1.0f };
inline constexpr Vec4 danger { 0.275f, 0.063f, 0.047f, 1.0f };
inline constexpr Vec4 veil { 0.008f, 0.021f, 0.024f, 0.40f };

} // namespace sokoban::uiTheme
