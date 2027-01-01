#pragma once

#include "engine/Application.hpp"
#include "engine/MoveScript.hpp"

#include <chrono>
#include <utility>

namespace sokoban {

struct Application::BoardPictures {
    explicit BoardPictures(MoveScript moves)
        : script(std::move(moves))
    {
    }

    MoveScript script;
    MoveScript::Step step = MoveScript::Step::Wait;
    int loadedFrames = 0;
    // The picture that is due waits for something that was not needed before.
    bool waitingForAssets = false;
    int taken = 0;
    std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
};

} // namespace sokoban
