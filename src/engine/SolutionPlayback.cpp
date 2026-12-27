#include "engine/SolutionPlayback.hpp"

#include "engine/GameplayPresentation.hpp"
#include "engine/GameplaySession.hpp"

#include <algorithm>
#include <iterator>
#include <utility>

namespace sokoban::solution {
namespace {

constexpr float scriptFrameSeconds = 1.0f / 60.0f;
// A moment to look at the board before the first move.
constexpr std::string_view lookFirst = "..";
// More than any move takes on a board that comes to rest.
constexpr int longestMoveFrames = 600;

// A board at its start, played without a window.
struct Game {
    Game(const Puzzle& board, const AnimationCatalog* animations)
        : puzzle(board)
    {
        session.reset(puzzle);
        presentation.setAnimationCatalog(animations);
        presentation.resetEntities(session.state());
    }

    // Returns whether this solved the puzzle.
    [[nodiscard]] bool update(const GameplayLoop::InputFrame& input, float seconds)
    {
        return GameplayLoop::update(puzzle, session, presentation, input, seconds, true).draftSolved;
    }

    const Puzzle& puzzle;
    GameplaySession session;
    GameplayPresentation presentation;
};

// Plays on until nothing has moved for a few frames.
void comeToRest(Playback::Board board)
{
    // Done after the frames that MoveScript waits for before a key.
    MoveScript nothing { std::string {} };
    GameplayLoop::InputFrame input;
    for (int frame = 0; frame < longestMoveFrames; ++frame) {
        if (nothing.advance(board.session, input) == MoveScript::Step::Done) return;
        (void)GameplayLoop::update(
            board.puzzle, board.session, board.presentation, {}, scriptFrameSeconds, true);
    }
}

char keyFor(PlayerInput input)
{
    switch (input) {
    case PlayerInput::Up: return 'U';
    case PlayerInput::Down: return 'D';
    case PlayerInput::Left: return 'L';
    case PlayerInput::Right: return 'R';
    case PlayerInput::CycleHero: return 'C';
    case PlayerInput::Interact: return 'A';
    case PlayerInput::Undo: return 'Z';
    case PlayerInput::HandleGem: return 'G';
    }
    return '.';
}

// What the player pressed.
struct Pressed {
    // In the attempt that solved the puzzle.
    std::string keys;
    // From the first frame on, with the frame on which each began.
    std::string all;
    std::vector<std::size_t> starts;
};

// Nothing if it does not solve the puzzle.
std::optional<Pressed> pressedIn(
    const Puzzle& puzzle, const TimedRun& run, const AnimationCatalog* animations)
{
    Game game(puzzle, animations);
    Pressed pressed;
    std::size_t logged = 0;
    for (std::size_t frame = 0; frame < run.frames.size(); ++frame) {
        const TimedFrame& recorded = run.frames[frame];
        const bool solved = game.update(recorded.input, recorded.elapsedSeconds);
        const auto& log = game.session.inputLog();
        if (log.size() != logged) {
            // Starting over empties it.
            pressed.all += log.size() < logged ? 'S' : keyFor(log.back());
            pressed.starts.push_back(frame);
            logged = log.size();
        }
        if (!solved) continue;
        std::ranges::transform(log, std::back_inserter(pressed.keys), keyFor);
        return pressed;
    }
    return std::nullopt;
}

} // namespace

// Presses the keys one by one and leaves out all those between two times that
// the board was the same, which covers undone moves as well as detours. No
// answer if the keys do not solve the puzzle.
std::optional<Playback::Moves> Playback::withoutDetours(const Puzzle& puzzle, const std::string& keys,
    bool headingsMatter, const AnimationCatalog* animations)
{
    Game game(puzzle, animations);
    MoveScript script(keys);
    Moves kept;
    for (;;) {
        GameplayLoop::InputFrame input;
        const auto step = script.advance(game.session, input);
        if (step == MoveScript::Step::Done || script.gaveUpWaiting()) return std::nullopt;
        if (step == MoveScript::Step::Press) {
            Position here { game.session.state(), game.session.activeHeroController() };
            if (!headingsMatter) {
                for (auto& hero : here.state.players) {
                    hero.facing.reset();
                    hero.quarterTurns = 0;
                }
            }
            const auto before = std::ranges::find(kept.positions, here);
            kept.keys.resize(static_cast<std::size_t>(before - kept.positions.begin()));
            kept.positions.erase(before, kept.positions.end());
            kept.positions.push_back(std::move(here));
            kept.keys += script.key();
        }
        if (game.update(input, scriptFrameSeconds)) break;
    }
    comeToRest({ puzzle, game.session, game.presentation });
    kept.positions.push_back({ game.session.state(), game.session.activeHeroController() });
    return kept;
}

std::optional<Playback::Moves> Playback::movesOf(
    const Puzzle& puzzle, const std::string& pressed, const AnimationCatalog* animations)
{
    // Which way a hero looks seldom matters, and walking up to something and
    // back is then the detour it looks like.
    for (const bool headingsMatter : { false, true }) {
        const auto moves = withoutDetours(puzzle, pressed, headingsMatter, animations);
        if (!moves) continue;
        // The rest has to solve the puzzle by itself.
        if (auto checked = withoutDetours(puzzle, moves->keys, true, animations)) return checked;
    }
    return std::nullopt;
}

std::optional<std::string> keysOf(
    const Puzzle& puzzle, const Solution& solution, const AnimationCatalog* animations)
{
    const auto pressed = pressedIn(puzzle, solution.run, animations);
    if (!pressed) return std::nullopt;
    auto moves = Playback::movesOf(puzzle, pressed->keys, animations);
    if (!moves) return std::nullopt;
    return std::move(moves->keys);
}

std::optional<Playback> Playback::of(
    const Puzzle& puzzle, Solution solution, const AnimationCatalog* animations)
{
    auto pressed = pressedIn(puzzle, solution.run, animations);
    if (!pressed) return std::nullopt;
    if (auto moves = movesOf(puzzle, pressed->keys, animations)) {
        MoveScript keys(std::string(lookFirst) + moves->keys);
        return Playback(std::move(moves->keys),
            Script { .positions = std::move(moves->positions), .keys = std::move(keys) });
    }
    return Playback(std::move(pressed->all),
        Recording { .frames = std::move(solution.run.frames), .starts = std::move(pressed->starts) });
}

std::size_t Playback::Recording::frameAfter(std::size_t moves) const
{
    if (moves == 0) return 0;
    return moves < starts.size() ? starts[moves] : frames.size();
}

void Playback::advance(Board board, GameplayLoop::InputFrame& input, float& seconds)
{
    input = {};
    if (std::holds_alternative<Script>(source_)) advanceScript(board, input);
    else advanceRecording(input, seconds);
}

void Playback::advanceScript(Board board, GameplayLoop::InputFrame& input)
{
    auto& script = std::get<Script>(source_);
    switch (script.step) {
    case Script::Step::Press:
        if (script.keys.advance(board.session, input) == MoveScript::Step::Press) script.step = Script::Step::None;
        return;
    case Script::Step::TakeBack:
        input.undoPressed = true;
        script.step = Script::Step::TakingBack;
        return;
    case Script::Step::TakingBack:
        if (board.session.moving()) return;
        script.step = Script::Step::None;
        if (!settled(board)) put(board, made_);
        break;
    case Script::Step::None: break;
    }
    if (!playing_) return;
    const auto step = script.keys.advance(board.session, input);
    if (step == MoveScript::Step::Press) ++made_;
    if (step == MoveScript::Step::Done) playing_ = false;
}

void Playback::advanceRecording(GameplayLoop::InputFrame& input, float& seconds)
{
    auto& recording = std::get<Recording>(source_);
    // After the end, the board goes on by itself.
    if (recording.next == recording.frames.size()) return;
    if (!playing_ && !recording.stop) {
        seconds = 0.0f;
        return;
    }
    // One frame at most, as each brings its own sounds. A screen that is
    // slower than the recorded one shows it a little slower.
    const TimedFrame& frame = recording.frames[recording.next];
    recording.waited += seconds;
    seconds = 0.0f;
    if (recording.waited < frame.elapsedSeconds) return;
    recording.waited = std::min(recording.waited - frame.elapsedSeconds, frame.elapsedSeconds);
    input = frame.input;
    seconds = frame.elapsedSeconds;
    ++recording.next;
    if (recording.stop) {
        if (recording.next == *recording.stop) recording.stop.reset();
        return;
    }
    if (made_ < moves_.size() && recording.next > recording.starts[made_]) ++made_;
    if (recording.next == recording.frames.size()) playing_ = false;
}

bool Playback::settled(Board board) const
{
    if (const auto* recording = std::get_if<Recording>(&source_)) return !recording->stop;
    const auto& script = std::get<Script>(source_);
    const auto& position = script.positions[made_];
    return script.step == Script::Step::None && !board.session.moving() &&
        board.session.state() == position.state && board.session.activeHeroController() == position.hero;
}

void Playback::put(Board board, std::size_t made)
{
    made_ = made;
    if (auto* script = std::get_if<Script>(&source_)) {
        const auto& position = script->positions[made];
        script->step = Script::Step::None;
        board.session.resetToState(position.state, position.hero);
        board.presentation.resetEntities(board.session.state());
        return;
    }
    auto& recording = std::get<Recording>(source_);
    recording.stop.reset();
    recording.waited = 0.0f;
    const std::size_t end = recording.frameAfter(made);
    if (end < recording.next) {
        recording.next = 0;
        board.session.reset(board.puzzle);
        board.presentation.resetEntities(board.session.state());
    }
    for (; recording.next < end; ++recording.next) {
        const TimedFrame& frame = recording.frames[recording.next];
        (void)GameplayLoop::update(
            board.puzzle, board.session, board.presentation, frame.input, frame.elapsedSeconds, true);
    }
}

bool Playback::play(Board board)
{
    const bool again = made_ == moves_.size();
    if (again) put(board, 0);
    playing_ = true;
    if (auto* script = std::get_if<Script>(&source_)) {
        script->keys.seek(made_ == 0 ? 0 : lookFirst.size() + made_);
    }
    return again;
}

bool Playback::stepForward(Board board)
{
    playing_ = false;
    if (made_ == moves_.size()) return false;
    const bool jumped = !settled(board);
    if (jumped) put(board, made_);
    if (auto* script = std::get_if<Script>(&source_)) {
        script->keys.seek(lookFirst.size() + made_);
        script->step = Script::Step::Press;
    } else {
        auto& recording = std::get<Recording>(source_);
        recording.stop = recording.frameAfter(made_ + 1);
    }
    ++made_;
    return jumped;
}

bool Playback::stepBack(Board board)
{
    playing_ = false;
    if (made_ == 0) return false;
    const bool jumped = !settled(board);
    put(board, made_ - 1);
    auto* script = std::get_if<Script>(&source_);
    if (!script) return true;
    // Makes the move out of sight and takes it back in front of everyone.
    GameplayLoop::InputFrame input;
    script->keys.seek(lookFirst.size() + made_);
    while (script->keys.advance(board.session, input) != MoveScript::Step::Press) { }
    (void)GameplayLoop::update(
        board.puzzle, board.session, board.presentation, input, scriptFrameSeconds, true);
    comeToRest(board);
    // Changing the hero is not a move that can be undone.
    if (board.session.undoCount() == 0) {
        put(board, made_);
        return true;
    }
    board.presentation.resetEntities(board.session.state());
    script->step = Script::Step::TakeBack;
    return jumped;
}

bool Playback::show(Board board, std::size_t made)
{
    playing_ = false;
    put(board, std::min(made, moves_.size()));
    return true;
}

} // namespace sokoban::solution
