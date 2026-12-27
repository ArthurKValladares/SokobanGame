#pragma once

#include <iosfwd>
#include <span>
#include <string>

namespace sokoban {

// Makes, reads, checks and plays boards without the game's window, for anyone
// who designs levels from a terminal. The words are those after the program's
// name; docs/level-tools.md describes them. Returns the exit code: 0 if all is
// well, 1 if a board or a file is not, 2 if the words make no sense.
[[nodiscard]] int runLevelTool(std::span<const std::string> words, std::ostream& out);

} // namespace sokoban
