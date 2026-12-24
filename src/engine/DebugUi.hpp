#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace sokoban {

// The developer tools' workspace: a menu bar over docked windows, one of which
// shows the game. Only developer builds have it.
class DebugUi {
public:
    using DrawCallback = std::function<void()>;

    struct GameViewport {
        uint64_t texture = 0;
        uint32_t width = 0;
        uint32_t height = 0;
    };

    struct DrawResult {
        float viewportX = 0.0f;
        float viewportY = 0.0f;
        float viewportWidth = 0.0f;
        float viewportHeight = 0.0f;
        bool viewportHovered = false;
        bool viewportFocused = false;
        bool gameplayFullWindow = false;
    };

    static void initialize();
    static void addTab(std::string name, DrawCallback callback);
    // Select a docked tool once its window exists, including on first launch.
    static void requestTabFocus(std::string name);
    static void requestGameViewportFocus();
    // A menu in the workspace's main menu bar; the callback draws its items.
    static void addMenu(std::string name, DrawCallback callback);
    // A control drawn directly in the workspace's main menu bar.
    static void addTopBarControl(DrawCallback callback);
    // Removes every tab, menu, and top-bar control.
    static void clearTabs();
    [[nodiscard]] static DrawResult draw(GameViewport gameViewport);
};

} // namespace sokoban
