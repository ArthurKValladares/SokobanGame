#pragma once

#include "engine/Math.hpp"

#include <SDL3/SDL_video.h>

#include <functional>
#include <string>

namespace sokoban {

class Window {
public:
    // `videoReady`, when set, runs once SDL's video subsystem and the Vulkan
    // loader are up, before the slower input start-up and the window itself.
    // Work it hands to another thread overlaps both.
    Window(
        const std::string& title,
        int width,
        int height,
        const std::function<void()>& videoReady = {});
    ~Window();

    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    [[nodiscard]] SDL_Window* nativeHandle() const { return window_; }
    [[nodiscard]] Vec2 size() const;
    [[nodiscard]] Vec2 sizeInPixels() const;
    void setFullscreen(bool fullscreen);
    void setWindowedMaximized();
    void setWindowedSize(int width, int height);

private:
    SDL_Window* window_ = nullptr;
};

} // namespace sokoban
