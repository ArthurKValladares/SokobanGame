#pragma once

#include "engine/GameplayLoop.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace sokoban {

class GameplaySession;

// Plays a list of moves by pressing each key as soon as the board has come to
// rest from the one before, so that nobody has to time them. The game's own
// pictures of a board and the level tool share it.
//
//   U D L R  walk        A  activate       G  pick up or place a gem
//   C  next hero         Z  undo           S  start over
//   .  wait half a second                  *  take a picture
//   !  film what comes next: many pictures, a thirtieth of a second apart
//
// Lower case and spaces are fine.
class MoveScript {
public:
    enum class Step : uint8_t {
        // The board is still busy, or is given time to settle.
        Wait,
        // key() is pressed on this frame.
        Press,
        // The board has settled for a picture.
        Picture,
        Done,
    };

    // The keys of a list of moves, or nothing if it has any other character.
    [[nodiscard]] static std::optional<std::string> parse(std::string_view text);

    // The keys come from parse().
    explicit MoveScript(std::string keys)
        : keys_(std::move(keys))
    {
    }

    // Call once a frame, before the board is updated. The frames are steps of
    // a sixtieth of a second.
    [[nodiscard]] Step advance(const GameplaySession& session, GameplayLoop::InputFrame& input);

    // Goes on with this key, counting every character.
    void seek(std::size_t next);

    // The one that was pressed last.
    [[nodiscard]] char key() const { return keys_[next_ - 1]; }
    // How many keys have been pressed since the last seek, without pictures
    // and waits.
    [[nodiscard]] std::size_t pressed() const { return pressed_; }
    // A picture is due on this frame of a film, whatever else happens on it.
    [[nodiscard]] bool filming() const { return filmFrames_ > 0 && filmFrames_ % 2 == 0; }
    // From the key before a picture or a film until it is over. What is drawn
    // fades from one animation to the next, so a picture depends on the
    // frames before it.
    [[nodiscard]] bool nearPicture() const
    {
        return filmFrames_ > 0 || (next_ < keys_.size() && (keys_[next_] == '*' || keys_[next_] == '!'));
    }
    // A board that moves for ever, such as one with a robot, was not waited
    // for any longer.
    [[nodiscard]] bool gaveUpWaiting() const { return gaveUpWaiting_; }

private:
    std::string keys_;
    std::size_t next_ = 0;
    std::size_t pressed_ = 0;
    int restingFrames_ = 0;
    int waitedFrames_ = 0;
    int filmFrames_ = 0;
    bool gaveUpWaiting_ = false;
};

} // namespace sokoban
