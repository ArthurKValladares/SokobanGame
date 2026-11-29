#include "engine/Window.hpp"
#include "engine/Log.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <chrono>
#include <stdexcept>
#include <string>
#include <utility>

namespace sokoban {
namespace {

void syncWindow(SDL_Window* window, const char* operation)
{
    if (!SDL_SyncWindow(window)) {
        throw std::runtime_error(
            std::string(operation) + " timed out: " + SDL_GetError());
    }
}

} // namespace

Window::Window(
    const std::string& title,
    int width,
    int height,
    const std::function<void()>& videoReady)
{
    using Clock = std::chrono::steady_clock;
    const Clock::time_point started = Clock::now();
#if !SOKOBAN_ENABLE_DEBUG_UI
    // The native field draws preedit while SDL and the OS keep ownership of
    // candidate selection. Developer builds also host ImGui text fields and
    // use the OS composition display.
    SDL_SetHint(SDL_HINT_IME_IMPLEMENTED_UI, "composition");
#endif
    // Video, gamepads and the Vulkan loader start apart, so that the log
    // can tell which of them a slow start belongs to.
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        throw std::runtime_error(std::string("SDL_Init failed: ") + SDL_GetError());
    }
    // A constructor that throws gets no destructor, so from here each
    // failure shuts SDL down itself, after reading the error it will clear.
    const auto failure = [](const char* operation) {
        std::string message =
            std::string(operation) + " failed: " + SDL_GetError();
        SDL_Quit();
        return std::runtime_error(std::move(message));
    };
    const Clock::time_point videoInitialized = Clock::now();

    if (videoReady) {
        try {
            videoReady();
        } catch (...) {
            SDL_Quit();
            throw;
        }
    }
    const Clock::time_point videoReadyReturned = Clock::now();

    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
        throw failure("SDL_Init");
    }
    const Clock::time_point gamepadInitialized = Clock::now();

    // The window below would load the Vulkan loader anyway; this only gives
    // it a line of its own. The call enumerates instance extensions, which
    // is slow the first time a process asks. The application has a worker
    // ask first, from videoReady, when it starts the Vulkan instance, and
    // gamepads come before the loader here to give that worker time: a call
    // made while it is still at work waits for it.
    if (!SDL_Vulkan_LoadLibrary(nullptr)) {
        throw failure("SDL_Vulkan_LoadLibrary");
    }
    const Clock::time_point loaderLoaded = Clock::now();

    window_ = SDL_CreateWindow(
        title.c_str(),
        width,
        height,
        SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);

    if (!window_) {
        throw failure("SDL_CreateWindow");
    }
    const Clock::time_point created = Clock::now();
    const auto microseconds = [](Clock::time_point from, Clock::time_point to) {
        return std::chrono::duration_cast<std::chrono::microseconds>(
            to - from).count();
    };
    log::info(log::Category::Application)
        << "Window startup phases (us): sdl-video="
        << microseconds(started, videoInitialized)
        << " video-ready=" << microseconds(videoInitialized, videoReadyReturned)
        << " sdl-gamepad="
        << microseconds(videoReadyReturned, gamepadInitialized)
        << " vulkan-loader=" << microseconds(gamepadInitialized, loaderLoaded)
        << " create=" << microseconds(loaderLoaded, created)
        << " total=" << microseconds(started, created);
}

Window::~Window()
{
    if (window_) {
        SDL_DestroyWindow(window_);
    }
    // The constructor's own hold on the loader; the window had another.
    SDL_Vulkan_UnloadLibrary();
    SDL_Quit();
}

Vec2 Window::size() const
{
    int width = 0;
    int height = 0;
    SDL_GetWindowSize(window_, &width, &height);
    return { static_cast<float>(width), static_cast<float>(height) };
}

Vec2 Window::sizeInPixels() const
{
    int width = 0;
    int height = 0;
    SDL_GetWindowSizeInPixels(window_, &width, &height);
    return { static_cast<float>(width), static_cast<float>(height) };
}

void Window::setFullscreen(bool fullscreen)
{
    if (!SDL_SetWindowFullscreen(window_, fullscreen)) {
        throw std::runtime_error(
            std::string("SDL_SetWindowFullscreen failed: ") + SDL_GetError());
    }
    syncWindow(window_, "SDL_SetWindowFullscreen");
}

void Window::setWindowedMaximized()
{
    if (!SDL_SetWindowFullscreen(window_, false)) {
        throw std::runtime_error(
            std::string("SDL_SetWindowFullscreen failed: ") + SDL_GetError());
    }
    if (!SDL_MaximizeWindow(window_)) {
        throw std::runtime_error(
            std::string("SDL_MaximizeWindow failed: ") + SDL_GetError());
    }
    syncWindow(window_, "Window maximize");
}

void Window::setWindowedSize(int width, int height)
{
    if (!SDL_SetWindowFullscreen(window_, false)) {
        throw std::runtime_error(
            std::string("SDL_SetWindowFullscreen failed: ") + SDL_GetError());
    }
    if (!SDL_RestoreWindow(window_)) {
        throw std::runtime_error(
            std::string("SDL_RestoreWindow failed: ") + SDL_GetError());
    }
    if (!SDL_SetWindowSize(window_, width, height)) {
        throw std::runtime_error(
            std::string("SDL_SetWindowSize failed: ") + SDL_GetError());
    }
    if (!SDL_SetWindowPosition(
            window_,
            SDL_WINDOWPOS_CENTERED,
            SDL_WINDOWPOS_CENTERED)) {
        throw std::runtime_error(
            std::string("SDL_SetWindowPosition failed: ") + SDL_GetError());
    }
    syncWindow(window_, "Windowed size change");
}

} // namespace sokoban
