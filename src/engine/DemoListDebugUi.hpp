#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace sokoban {

// Developer editor for the levels of the demo: which of the Maker's levels it
// has, in which groups and order, and what they are called there.
class DemoListDebugUi {
public:
    // A level that the demo can have.
    struct Level {
        std::string puzzle;
        std::string name;
        // Only for a level of the game.
        std::optional<int> number;
    };

    // The list is demo/demo.json in the repository.
    explicit DemoListDebugUi(const std::filesystem::path& repository);
    ~DemoListDebugUi();
    DemoListDebugUi(const DemoListDebugUi&) = delete;
    DemoListDebugUi& operator=(const DemoListDebugUi&) = delete;

    // `levels` is asked for all levels there are when they are to be listed
    // again, not in every frame.
    void draw(const std::function<std::vector<Level>()>& levels);

    [[nodiscard]] bool dirty() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace sokoban
