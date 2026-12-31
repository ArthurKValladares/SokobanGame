#pragma once

#include "engine/DemoList.hpp"
#include "engine/DemoOpinions.hpp"
#include "engine/ui/DemoScreen.hpp"

#include <SDL3/SDL_dialog.h>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

struct SDL_Window;

namespace sokoban {

struct PlayerProfile;

// Whether the package this program runs from is a demo.
[[nodiscard]] bool runtimeContentIsDemo();
// Where the player's files go. A demo has a place of its own, so that it never
// touches what a player of the game has on the same computer.
[[nodiscard]] std::filesystem::path defaultSaveDirectory();

// What the game has besides its usual parts when it is a demo.
class DemoMode {
public:
    DemoMode(DemoList levels, std::filesystem::path opinionsFile);

    DemoMode(const DemoMode&) = delete;
    DemoMode& operator=(const DemoMode&) = delete;

    void refreshSolved(const PlayerProfile& profile);
    // Keeps what the player changed on the opinion page, if anything.
    void keepOpinion();
    // Asks where to save the opinions. Nothing if it is already asking.
    void share(SDL_Window* window);
    // Saves them there once the player has said where.
    void finishSharing();

    const DemoList list;
    DemoOpinions opinions;
    std::vector<DemoResult> solved;
    DemoScreen screen { list, opinions, solved };

private:
    struct SaveDialog;

    // Shared with the dialog, which can outlive this.
    std::shared_ptr<SaveDialog> dialog_;
};

} // namespace sokoban
