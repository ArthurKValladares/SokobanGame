#include "engine/MoveScript.hpp"

#include "engine/GameplaySession.hpp"

namespace sokoban {
namespace {

// A belt, a turret or a cart starts on the frame after what set it off.
constexpr int framesAtRest = 3;
// Dust and sparks are gone, and the hero stands still.
constexpr int framesForPicture = 45;
constexpr int framesOfPause = 30;
constexpr int longestWait = 600;
constexpr int framesOfFilm = 48;

void press(char key, GameplayLoop::InputFrame& input)
{
    switch (key) {
    case 'U': input.up = { true, true }; break;
    case 'D': input.down = { true, true }; break;
    case 'L': input.left = { true, true }; break;
    case 'R': input.right = { true, true }; break;
    case 'A': input.interactPressed = true; break;
    case 'G': input.handleGemPressed = true; break;
    case 'C': input.cycleHeroPressed = true; break;
    case 'Z': input.undoPressed = input.undoDown = true; break;
    case 'S': input.restartPressed = true; break;
    default: break;
    }
}

} // namespace

std::optional<std::string> MoveScript::parse(std::string_view text)
{
    std::string keys;
    for (char key : text) {
        if (key == ' ' || key == '\t' || key == '\r' || key == '\n') continue;
        if (key >= 'a' && key <= 'z') key = static_cast<char>(key - 'a' + 'A');
        if (std::string_view("UDLRAGCZS.*!").find(key) == std::string_view::npos) return std::nullopt;
        keys += key;
    }
    return keys;
}

void MoveScript::seek(std::size_t next)
{
    next_ = next;
    pressed_ = 0;
    restingFrames_ = 0;
    waitedFrames_ = 0;
    filmFrames_ = 0;
    gaveUpWaiting_ = false;
}

MoveScript::Step MoveScript::advance(const GameplaySession& session, GameplayLoop::InputFrame& input)
{
    restingFrames_ = session.moving() ? 0 : restingFrames_ + 1;
    ++waitedFrames_;
    if (filmFrames_ > 0) --filmFrames_;
    const char next = next_ < keys_.size() ? keys_[next_] : '\0';
    const int needed = next == '*' ? framesForPicture : next == '.' ? framesOfPause : framesAtRest;
    if (restingFrames_ < needed) {
        if (waitedFrames_ < longestWait) return Step::Wait;
        gaveUpWaiting_ = true;
    }
    if (next == '\0') return filmFrames_ > 0 ? Step::Wait : Step::Done;
    ++next_;
    restingFrames_ = 0;
    waitedFrames_ = 0;
    if (next == '*') return Step::Picture;
    if (next == '.') return Step::Wait;
    if (next == '!') {
        // The key it films is pressed right away: the board rests already.
        filmFrames_ = framesOfFilm + 1;
        restingFrames_ = framesAtRest;
        return Step::Wait;
    }
    ++pressed_;
    press(next, input);
    return Step::Press;
}

} // namespace sokoban
