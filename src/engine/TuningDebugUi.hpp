#pragma once

#include <cstddef>
#include <filesystem>
#include <string>

namespace sokoban {

namespace tuning {
struct Section;
}

// The Tuning tab: every value registered through engine/Tuning.hpp, grouped
// by section, editable while the game runs. Save writes a section's edited
// values back into its header so they become the compiled defaults.
class TuningDebugUi {
public:
    explicit TuningDebugUi(std::filesystem::path sourceRoot);

    void draw();

private:
    void drawSection(const tuning::Section& section);
    void save(const tuning::Section& section, std::size_t modifiedCount);

    std::filesystem::path sourceRoot_;
    std::string status_;
    bool statusIsError_ = false;
};

} // namespace sokoban
