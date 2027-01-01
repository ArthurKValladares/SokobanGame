#pragma once

#include "engine/GraphicsQuality.hpp"

#include <array>

namespace sokoban::config {

inline constexpr bool fullscreen = true;
// FIFO is available on every Vulkan presentation surface and provides stable
// pacing out of the box. Mailbox is used only when the player opts out.
inline constexpr bool vsync = true;
inline constexpr bool allowTearing = false;
// Zero means no CPU cap: FIFO/mailbox remains responsible for pacing.
inline constexpr int frameRateLimit = 0;
// What a first launch limits itself to. A puzzle game gains little from more,
// and without a limit it keeps a laptop's GPU and fans at full speed.
inline constexpr int firstLaunchFrameRateLimit = 60;
// With power saving on, the rate while nobody presses anything, and how long
// that has to last: on a board where nothing moves, and on one with a patrol
// or a belt that never stops.
inline constexpr int restingFrameRateLimit = 30;
inline constexpr int restingAfterSeconds = 3;
inline constexpr int restingInMotionAfterSeconds = 10;
inline constexpr bool powerSaving = false;
inline constexpr std::array frameRateLimitOptions { 0, 30, 60, 120, 144, 240 };
// ImGui presents this over a convenient 0x-10x slider range. Ctrl-click text
// entry may deliberately set a larger finite value; only negative and
// non-finite values are invalid settings.
inline constexpr float simulationSpeed = 1.0f;
inline constexpr float simulationSpeedSliderMinimum = 0.0f;
inline constexpr float simulationSpeedSliderMaximum = 10.0f;
inline constexpr int unfocusedFrameRateLimit = 20;
inline constexpr int minimizedFrameRateLimit = 5;
inline constexpr std::array antiAliasingSampleOptions { 1, 2, 4, 8 };
// 4x is the default because the scene pass is fragment-bound: opaque geometry
// is depth-prepassed by ordering rather than by a prepass, and every extra
// sample multiplies shading the rasterizer cannot reject. 8x stays available
// and is worth re-measuring now that opaque draws no longer blend and models
// cull back faces. Existing profiles keep whatever they already stored; only
// a fresh profile picks this up.
inline constexpr int antiAliasingSamples = 4;
inline constexpr int renderScalePercent = 100;
inline constexpr bool customRenderScale = false;
inline constexpr int customRenderScalePercent = 100;
inline constexpr int uiScalePercent = 125;
inline constexpr int makerUiScalePercent = 100;
inline constexpr int minimumUiScalePercent = 75;
inline constexpr int maximumUiScalePercent = 175;
// The defaults are the game as authored. The first launch lowers them to what
// suits the computer; see GraphicsPresets.hpp.
inline constexpr GraphicsQuality shadowQuality = GraphicsQuality::High;
inline constexpr GraphicsQuality weatherQuality = GraphicsQuality::High;
inline constexpr GraphicsQuality fogQuality = GraphicsQuality::High;
inline constexpr bool waterReflections = true;
inline constexpr bool bloom = true;
inline constexpr bool backgroundIslands = true;
inline constexpr bool ambientOcclusion = true;
inline constexpr float userAmbientOcclusionStrength = 0.55f;
inline constexpr float minimumUserAmbientOcclusionStrength = 0.0f;
inline constexpr float maximumUserAmbientOcclusionStrength = 1.0f;
inline constexpr int windowWidth = 1280;
inline constexpr int windowHeight = 720;
inline constexpr bool windowMaximized = true;
inline constexpr int minimumWindowWidth = 640;
inline constexpr int maximumWindowWidth = 7680;
inline constexpr int minimumWindowHeight = 480;
inline constexpr int maximumWindowHeight = 4320;

} // namespace sokoban::config
