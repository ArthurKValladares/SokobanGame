#pragma once

#include "engine/Log.hpp"

#include <array>
#include <cstddef>
#include <vector>

namespace sokoban {

class LogDebugUi {
public:
    LogDebugUi();

    void draw();

private:
    // Both return whether other entries may be visible now.
    [[nodiscard]] bool refresh();
    [[nodiscard]] bool drawFilters();
    void updateVisible();
    void drawActions();
    void drawEntries();

    std::array<char, 256> search_ {};
    std::array<bool, 4> enabledLevels_ {};
    std::array<bool, log::categoryCount> enabledCategories_ {};
    log::HistorySnapshot history_;
    // The entries that pass the filters.
    std::vector<std::size_t> visible_;
    bool paused_ = false;
    bool autoScroll_ = true;
    bool scrollToBottom_ = true;
};

} // namespace sokoban
