#pragma once

#include "engine/SettingsTypes.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace sokoban {

// One choice that sets every setting the GPU feels. A profile does not store
// it: the preset shown is the one whose values the settings have, and none
// when the player made a mix of their own.
enum class GraphicsPreset : uint8_t { Lowest, Low, Medium, High };
inline constexpr std::size_t graphicsPresetCount = 4;

void applyGraphicsPreset(UserSettings::Video& video, GraphicsPreset preset);
[[nodiscard]] std::optional<GraphicsPreset> graphicsPresetOf(const UserSettings::Video& video);

// Whether two settings ask the same of the GPU: the preset's values, the
// frame rate limit and the presentation.
[[nodiscard]] bool sameGraphics(const UserSettings::Video& a, const UserSettings::Video& b);

// What is known of the computer before anything was drawn on it.
struct GraphicsHardware {
    // Shares the processor's memory and power, or is the processor.
    bool integratedGpu = false;
    bool laptop = false;
    std::uint64_t screenPixels = 0;
};

[[nodiscard]] GraphicsPreset suggestedGraphicsPreset(const GraphicsHardware& hardware);

// The first launch: a preset that suits the computer and a frame rate limit,
// in place of the defaults that nobody chose, and power saving where the
// player hears or pays for the GPU's work. Returns whether it changed them,
// which it does only while the game may choose and has not yet.
bool chooseFirstGraphics(UserSettings::Video& video, const GraphicsHardware& hardware);

// Watches how long the GPU takes for a frame while the game still chooses the
// graphics, and asks for a lower preset when that leaves it too little rest.
// It never asks for a higher one, so it cannot swing back and forth.
class GraphicsTuner {
public:
    enum class Advice : uint8_t { None, Lower, Finished };

    // Frames that are not counted after a start or a change: pipelines and
    // assets are still arriving, and the GPU is still raising its clock.
    static constexpr std::uint32_t settlingFrames = 45;
    static constexpr std::size_t windowFrames = 90;
    // Slow windows in a row before anything is lowered. Another program that
    // uses the GPU for a moment should not cost the player the picture.
    static constexpr std::uint32_t slowWindows = 4;
    // About three minutes at 60 frames per second.
    static constexpr std::uint32_t watchedFrames = 3 * 60 * 60;
    // Nothing lower is chosen for the player: below this the weather and the
    // shadows are gone, and that is the player's to decide.
    static constexpr GraphicsPreset lowest = GraphicsPreset::Low;
    // The share of a frame's time the GPU may be busy for.
    static constexpr double busiestShare = 0.8;

    void start();
    void stop() { watching_ = false; }
    [[nodiscard]] bool watching() const { return watching_; }
    // Skips ahead to settled frames, for when something else is loading.
    void disturb();
    [[nodiscard]] Advice observe(double gpuMilliseconds, double frameBudgetMilliseconds);

private:
    bool watching_ = false;
    std::uint32_t settling_ = 0;
    std::uint32_t watched_ = 0;
    std::uint32_t slow_ = 0;
    std::size_t count_ = 0;
    std::array<double, windowFrames> window_ {};
};

} // namespace sokoban
