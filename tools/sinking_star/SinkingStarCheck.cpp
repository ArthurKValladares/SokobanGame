// Plays positions and solutions of another game's puzzles with the rules of
// this one. sinking_star.py writes the jobs and reads the results: one JSON
// object a line, in and out. docs/sinking-star-checks.md says how to use it.

#include "engine/BoardSketch.hpp"
#include "engine/GameplayLoop.hpp"
#include "engine/GameplayPresentation.hpp"
#include "engine/GameplaySession.hpp"
#include "engine/MoveScript.hpp"
#include "engine/Puzzle.hpp"
#include "engine/Rules.hpp"
#include "engine/StateDelta.hpp"
#include "engine/TileTypes.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace {

using namespace sokoban;
using nlohmann::json;

constexpr float frameSeconds = 1.0f / 60.0f;

GridPosition3 cellOf(const json& value) { return { value.at(0), value.at(1), value.at(2) }; }

const json& listIn(const json& job, const char* name)
{
    static const json none = json::array();
    const auto found = job.find(name);
    return found == job.end() ? none : *found;
}

TileType tileNamed(const std::string& name)
{
    for (const TileTypeDefinition& tile : tileTypeDefinitions()) {
        if (boardSketch::nameOf(tile.type) == name) return tile.type;
    }
    throw std::runtime_error("no tile is called " + name);
}

// A key of the solution, and the group of heroes that it moves.
struct Key {
    int group = 0;
    char key = ' ';
};

// ------------------------------------------------------------------ The board

// The drawing, with what a drawing has no words for.
Puzzle::Definition definitionOf(const json& job)
{
    Puzzle::Definition board = boardSketch::parse(job.at("drawing").get<std::string>());
    for (const json& fence : listIn(job, "fences")) {
        board.fences.push_back({ cellOf(fence), tileNamed("fence " + fence.at(3).get<std::string>()) });
    }
    for (const json& cell : listIn(job, "grates")) {
        board.fences.push_back({ cellOf(cell), TileType::GrateFloor });
    }
    const auto gateAt = [&](GridPosition3 cell) -> Puzzle::Gate& {
        const auto gate = std::ranges::find(board.gates, cell, &Puzzle::Gate::cell);
        if (gate == board.gates.end()) throw std::runtime_error("no gate where the job names one");
        return *gate;
    };
    for (const json& cell : listIn(job, "openGates")) gateAt(cellOf(cell)).startOpen = true;
    for (const json& cell : listIn(job, "liftingGates")) gateAt(cellOf(cell)).lifts = true;
    for (const json& area : listIn(job, "gateAreas")) {
        gateAt(cellOf(area)).enemyArea = Puzzle::Gate::Area {
            { area.at(3), area.at(4) }, { area.at(5), area.at(6) } };
    }
    return board;
}

// Links the heroes that walk together, for a board that is played in the game.
void linkGroups(Puzzle::Definition& board, const json& job)
{
    std::map<int, std::vector<GridPosition3>> groups;
    for (const json& hero : listIn(job, "heroes")) groups[hero.at(3)].push_back(cellOf(hero));
    float hue = 0.2f;
    for (const auto& [group, cells] : groups) {
        if (cells.size() < 2) continue;
        for (const GridPosition3 cell : cells) board.objectLinks.push_back({ .cell = cell, .color = { hue, 0.6f, 1.0f } });
        hue += 0.2f;
    }
}

// ------------------------------------------------------------------- Playing it

struct Play {
    GameplaySession session;
    GameplayPresentation presentation;
};

class Position {
public:
    Position(const json& job, const Puzzle& puzzle)
    {
        GameState state = rules::initialState(puzzle);
        // A level kills whoever starts in the line of a turret. A recorded board is
        // no start: it says itself who is alive, and some units are put in place below.
        for (auto& hero : state.players) hero.dead = false;
        for (auto& enemy : state.enemies) enemy.dead = false;
        for (auto& thing : state.movables) thing.dead = false;
        // The job names a unit by its cell in the drawing, where what is on a pad is above it.
        std::vector<GridPosition3> heroCells, thingCells, enemyCells = puzzle.enemyStarts();
        for (const auto& start : puzzle.playerStarts()) heroCells.push_back(start.position);
        for (const auto& tile : puzzle.movableTiles()) thingCells.push_back(tile.position);
        const auto putAll = [](auto& units, std::vector<GridPosition3>& cells, GridPosition3 from, GridPosition3 to,
                                auto&& also) {
            for (std::size_t i = 0; i < units.size(); ++i) {
                if (cells[i] != from) continue;
                units[i].cell = cells[i] = to;
                also(units[i]);
            }
        };
        // Units that the drawing had to put elsewhere: in an open gate, or
        // sunk in water.
        for (const json& put : listIn(job, "put")) {
            const GridPosition3 from = cellOf(put.at("from")), to = cellOf(put.at("to"));
            putAll(state.players, heroCells, from, to, [](auto&) {});
            putAll(state.enemies, enemyCells, from, to, [](auto&) {});
            putAll(state.movables, thingCells, from, to, [&](auto& thing) { thing.fallen = put.at("sunk"); });
        }
        std::map<std::vector<int>, int> groups;
        std::map<std::vector<int>, std::string> facings;
        for (const json& hero : listIn(job, "heroes")) {
            const std::vector<int> cell { hero.at(0), hero.at(1), hero.at(2) };
            groups[cell] = hero.at(3);
            if (hero.size() > 4) facings[cell] = hero.at(4);
        }
        for (auto& hero : state.players) {
            const GridPosition3 drawn = heroCells[static_cast<std::size_t>(&hero - state.players.data())];
            const auto group = groups.find({ drawn.x, drawn.y, drawn.z });
            if (group == groups.end()) throw std::runtime_error("a hero of the board is not in the job");
            hero.controller = controllers_.try_emplace(group->second, hero.id).first->second;
            if (const auto facing = facings.find({ drawn.x, drawn.y, drawn.z }); facing != facings.end()) {
                hero.facing = facing->second == "north" ? MoveDirection::Up : facing->second == "east" ? MoveDirection::Right
                    : facing->second == "south" ? MoveDirection::Down : MoveDirection::Left;
            }
        }
        for (const json& origin : listIn(job, "origins")) {
            const auto thing = std::ranges::find_if(state.movables, [&](const auto& movable) {
                return thingCells[static_cast<std::size_t>(&movable - state.movables.data())] ==
                    cellOf(origin.at("cell")) && !movable.fallen;
            });
            if (thing != state.movables.end()) thing->crystalOrigin = originOf(origin.at("was"), state);
        }
        // Gems in a hand, in the order in which they were taken.
        for (const json& carried : listIn(job, "carried")) {
            const auto gem = std::ranges::find(state.movables, cellOf(carried.at("gem")), &GameState::Movable::cell);
            const auto hero = std::ranges::find(state.players, cellOf(carried.at("by")), &GameState::Player::cell);
            if (gem == state.movables.end() || hero == state.players.end()) throw std::runtime_error("no gem or no hand for it");
            gem->dead = true;
            hero->carriedGems.push_back(gem->id);
        }
        for (const json& owned : listIn(job, "owned")) {
            const auto hero = std::ranges::find(state.players, cellOf(owned.at("by")), &GameState::Player::cell);
            const PowerupDefinition* power = powerupDefinition(tileNamed(owned.at("power")));
            if (hero == state.players.end() || !power) throw std::runtime_error("no hero or no such power");
            hero->abilityGrants.grant(power->ability);
        }
        play_.session.resetToState(state, state.players.front().controller);
        play_.presentation.resetEntities(play_.session.state());
    }

    [[nodiscard]] Play& play() { return play_; }
    [[nodiscard]] EntityId controllerOf(int group) const { return controllers_.at(group); }

private:
    static GameState::CrystalOrigin originOf(const std::string& name, const GameState& state)
    {
        GameState::CrystalOrigin origin;
        if (name.starts_with("turret")) {
            origin.turret = tileNamed(name);
        } else if (name != "enemy") {
            for (const auto& character : characterRoster) {
                if (character.name == name) origin.character = character.type;
            }
            origin.controller = state.players.front().id;
        }
        return origin;
    }

    std::map<int, EntityId> controllers_;
    Play play_;
};

// The board with everything on the tile that it is on, or that it has almost reached.
GameState onTheWay(const GameplaySession& session)
{
    GameState state = session.state();
    for (const auto& action : session.inFlight()) {
        if (action.elapsedSeconds < 0.0f) continue;
        const GameState& there = action.legs.empty() ? action.plan.after
            : action.legs[std::min(action.completedLegs(), action.legs.size() - 1)];
        StateDelta::between(action.plan.before, there).applyTo(state);
    }
    return state;
}

// Everything on the board, as [name, x, y, z, sunk, dead].
json describe(const Puzzle& puzzle, const GameState& state)
{
    json result = json::array();
    const auto add = [&](std::string name, GridPosition3 cell, bool sunk, bool dead) {
        result.push_back({ std::move(name), cell.x, cell.y, cell.z, sunk, dead });
    };
    for (const auto& hero : state.players) {
        add("hero " + std::string(characterDefinition(hero.character.value_or(puzzle.character())).name),
            hero.cell, hero.drowned, hero.dead);
    }
    for (const auto& thing : state.movables) {
        add(boardSketch::nameOf(rotateTileType(thing.type, thing.quarterTurns)), thing.cell, thing.fallen, thing.dead);
    }
    for (const auto& enemy : state.enemies) add("enemy", enemy.cell, enemy.fallen, enemy.dead);
    for (const auto& gate : puzzle.gates()) {
        add(rules::isGateOpen(puzzle, state, gate) ? "gate open" : "gate shut", gate.cell, false, false);
    }
    return result;
}

// One frame, with a key or without. True once every hero is on a goal.
bool frame(const Puzzle& puzzle, Play& play, char key = ' ', bool run = false)
{
    GameplayLoop::InputFrame input;
    input.runDown = run;
    switch (key) {
    case 'U': input.up = { true, true }; break;
    case 'D': input.down = { true, true }; break;
    case 'L': input.left = { true, true }; break;
    case 'R': input.right = { true, true }; break;
    case 'A': input.interactPressed = true; break;
    case 'G': input.handleGemPressed = true; break;
    case 'C': input.cycleHeroPressed = true; break;
    default: break;
    }
    return GameplayLoop::update(puzzle, play.session, play.presentation, input, frameSeconds, true).draftSolved;
}

// Presses a key once the board is at rest, and waits until it is again. Gives
// the board on which it was pressed to `before`.
bool pressAtRest(const Puzzle& puzzle, Play& play, char key, json* before = nullptr)
{
    MoveScript script { std::string(1, key) };
    for (int count = 0; count < 4000; ++count) {
        GameplayLoop::InputFrame input;
        const MoveScript::Step step = script.advance(play.session, input);
        if (step == MoveScript::Step::Done) break;
        if (step == MoveScript::Step::Press && before) *before = describe(puzzle, play.session.state());
        if (GameplayLoop::update(puzzle, play.session, play.presentation, input, frameSeconds, true).draftSolved) {
            return true;
        }
    }
    return false;
}

// Makes the heroes of `group` the ones that the next key moves.
template <class Press>
bool selectGroup(const Position& position, const Play& play, int group, Press&& pressNextHero)
{
    for (int tries = 0; tries < 12 && play.session.activeHeroController() != position.controllerOf(group); ++tries) {
        if (pressNextHero()) return true;
    }
    return false;
}

std::vector<Key> keysOf(const json& job)
{
    std::vector<Key> keys;
    for (const json& key : listIn(job, "keys")) keys.push_back({ key.at(0), key.at(1).get<std::string>().at(0) });
    return keys;
}

// Every key at rest. With one key this is how a single move is compared.
json playAtRest(const json& job, const Puzzle& puzzle)
{
    Position position(job, puzzle);
    Play& play = position.play();
    const std::vector<Key> keys = keysOf(job);
    json before;
    std::string pressed;
    std::size_t used = 0;
    bool solved = false;
    for (const Key& key : keys) {
        solved = selectGroup(position, play, key.group, [&] {
            pressed += 'C';
            return pressAtRest(puzzle, play, 'C');
        });
        if (solved) break;
        pressed += key.key;
        solved = pressAtRest(puzzle, play, key.key, used == 0 ? &before : nullptr);
        ++used;
        if (solved) break;
    }
    return { { "solved", solved }, { "used", used }, { "pressed", pressed }, { "before", before },
        { "after", describe(puzzle, play.session.state()) } };
}

// ---------------------------------------------------------- Finding the moments

// What the recording shows before a key: where the heroes are, and the things.
// The recording of a key during a fall shows them on their way.
struct Recorded {
    std::vector<GridPosition3> heroes;
    std::vector<GridPosition3> things;
    std::vector<GridPosition3> robots;
};

// Looks for the frame at which each key has to be pressed, so that the board is
// like the recording before every one of them.
class MomentSearch {
public:
    MomentSearch(const json& job, const Puzzle& puzzle)
        : puzzle_(puzzle)
        , position_(job, puzzle)
        , keys_(keysOf(job))
        , loose_(keys_.size() + 1)
        , budget_(job.value("frames", 400'000L))
        , longest_(job.value("longest", std::vector<int> {}))
        , slack_(job.value("slack", 0))
        , run_(job.value("run", false))
        , atOnce_(job.value("atOnce", false))
        , hasRobots_(std::ranges::any_of(puzzle.movableTiles(), [](const auto& thing) { return tileTypeIsRobot(thing.type); }))
    {
        for (const json& board : listIn(job, "recorded")) {
            Recorded& recorded = recorded_.emplace_back();
            for (const json& cell : board.at("heroes")) recorded.heroes.push_back(cellOf(cell));
            for (const json& cell : board.at("things")) recorded.things.push_back(cellOf(cell));
            for (const json& cell : board.at("robots")) recorded.robots.push_back(cellOf(cell));
        }
        for (const json& key : listIn(job, "loose")) loose_.at(key.get<std::size_t>()) = true;
    }

    json run()
    {
        const bool solved = search(0, position_.play(), slack_);
        const auto& waits = solved ? path_ : bestPath_;
        // What the board does after the last key that could be pressed.
        json then = json::array();
        std::string last;
        for (int wait = 0; !solved && stuck_ && wait < 400; ++wait) {
            json now = describe(puzzle_, onTheWay(stuck_->session));
            if (std::string text = now.dump(); text != last) {
                last = std::move(text);
                then.push_back({ wait, std::move(now) });
            }
            (void)advance(*stuck_);
        }
        json early = json::array();
        for (std::size_t key = 0; key < waits.size(); ++key) {
            if (waits[key] != atRest) early.push_back({ key + 1, waits[key] });
        }
        return { { "solved", solved }, { "used", solved ? keys_.size() : best_ }, { "early", early },
            { "frames", framesPlayed_ }, { "boards", bestBoards_ }, { "then", then } };
    }

private:
    static constexpr int atRest = -1;
    // A pad can take a minute to come round again.
    [[nodiscard]] int longestWait(std::size_t key) const { return key < longest_.size() ? longest_[key] : 1500; }

    struct Option {
        int wait = 0;
        int differs = 0;
        bool strange = false;
        Play play;
    };

    // How far the board is from the recording. It is strange when a hero or a
    // thing is in another place. Heights only count, as what falls is recorded
    // at some height or other. So do the places of robots, and of all that they
    // can push, as these are never as far in both games.
    void judge(Option& option, std::size_t key) const
    {
        if (key >= recorded_.size()) return;
        // Where a stone that skips or a pad that drifts is now, and not where it will end.
        const GameState now = onTheWay(option.play.session);
        const GameState& state = now;
        std::vector<GridPosition3> heroes, things, robots;
        for (const auto& hero : state.players) if (!hero.dead) heroes.push_back(hero.cell);
        for (const auto& thing : state.movables) {
            if (!thing.dead) (tileTypeIsRobot(thing.type) ? robots : things).push_back(thing.cell);
        }
        const auto missing = [&](std::vector<GridPosition3> wanted, std::vector<GridPosition3> have) {
            const auto take = [&](auto&& same) {
                std::erase_if(wanted, [&](GridPosition3 cell) {
                    const auto found = std::ranges::find_if(have, [&](GridPosition3 other) { return same(cell, other); });
                    if (found == have.end()) return false;
                    have.erase(found);
                    return true;
                });
            };
            take([](GridPosition3 a, GridPosition3 b) { return a == b; });
            option.differs += static_cast<int>(wanted.size());
            take([](GridPosition3 a, GridPosition3 b) { return a.x == b.x && a.y == b.y; });
            return !wanted.empty();
        };
        // The recording has it on one tile or the next while it slides, and so it has
        // a pad that drifts and who is on it.
        for (std::size_t i = 0; i < state.players.size(); ++i) {
            const auto& hero = state.players[i];
            if (hero.dead || !rules::lilyPadAt(state, hero.cell)) continue;
            const auto near = std::ranges::find_if(recorded_[key].heroes, [&](GridPosition3 cell) {
                return cell.z == hero.cell.z && std::abs(cell.x - hero.cell.x) + std::abs(cell.y - hero.cell.y) == 1;
            });
            const auto own = std::ranges::find(heroes, hero.cell);
            if (near != recorded_[key].heroes.end() && own != heroes.end() &&
                std::ranges::count(recorded_[key].heroes, hero.cell) == 0 &&
                std::ranges::count(recorded_[key].things, *near) != 0) {
                *own = *near;
                ++option.differs;
            }
        }
        for (const auto& thing : state.movables) {
            if (thing.dead || (!thing.sliding && !rules::lilyPadAt(state, thing.cell))) continue;
            const auto near = std::ranges::find_if(recorded_[key].things, [&](GridPosition3 cell) {
                return cell.z == thing.cell.z && std::abs(cell.x - thing.cell.x) + std::abs(cell.y - thing.cell.y) == 1;
            });
            const auto own = std::ranges::find(things, thing.cell);
            if (near != recorded_[key].things.end() && own != things.end() &&
                std::ranges::count(recorded_[key].things, thing.cell) == 0) {
                *own = *near;
                ++option.differs;
            }
        }
        option.strange = missing(recorded_[key].heroes, std::move(heroes));
        option.strange = (missing(recorded_[key].things, std::move(things)) && !hasRobots_) || option.strange;
        (void)missing(recorded_[key].robots, std::move(robots));
    }

    bool advance(Play& play, char key = ' ')
    {
        ++framesPlayed_;
        return frame(puzzle_, play, key, run_);
    }

    // The board, and what is on its way in it.
    [[nodiscard]] std::string signature(const Play& play, bool withTime) const
    {
        std::string text = describe(puzzle_, play.session.state()).dump() +
            describe(puzzle_, play.session.projectedStateView()).dump() + (play.session.moving() ? "moving" : "");
        for (const auto& action : play.session.inFlight()) {
            text += withTime ? "/" + std::to_string(static_cast<int>(action.elapsedSeconds * 20.0f))
                             : "/" + std::to_string(action.id);
            text += ":" + std::to_string(action.completedLegs());
        }
        return text;
    }

    // `slack` is how many more keys may come on a board that is not the
    // recorded one.
    bool search(std::size_t key, Play play, int slack)
    {
        std::vector<Option> options;
        std::string last;
        int resting = 0;
        for (int wait = 0; wait < longestWait(key) && framesPlayed_ <= budget_; ++wait) {
            if (rules::anyPlayerDead(play.session.projectedStateView())) break;
            const bool rests = resting >= 3;
            if (key < keys_.size()) {
                const std::string now = signature(play, false);
                if (now != last || resting == 3) {
                    last = now;
                    Option option { .wait = rests ? atRest : wait, .play = play };
                    judge(option, key);
                    if (!option.strange || loose_[key] || slack > 0) options.push_back(std::move(option));
                }
            }
            // A robot walks on, and may have to be waited for.
            if (resting >= (hasRobots_ && !atOnce_ ? 240 : 3) && !play.session.moving()) break;
            if (advance(play)) return true;
            resting = play.session.moving() ? 0 : resting + 1;
        }
        if (key == keys_.size() || framesPlayed_ > budget_) return false;
        // The one that is most like the recording first, then a board at rest,
        // then the earliest.
        std::ranges::stable_sort(options, {}, [&](const Option& option) {
            return std::tuple(option.strange, atOnce_ ? 0 : option.differs, option.wait != atRest);
        });
        for (Option& option : options) {
            Play next = option.play;
            path_.push_back(option.wait);
            boards_.push_back(describe(puzzle_, onTheWay(option.play.session)));
            if (path_.size() > best_) {
                best_ = path_.size();
                bestPath_ = path_;
                bestBoards_ = boards_;
            }
            if (selectGroup(position_, next, keys_[key].group, [&] { return advance(next, 'C'); }) ||
                advance(next, keys_[key].key)) return true;
            if (path_.size() == best_ && path_ == bestPath_) stuck_ = next;
            const int left = option.strange && !loose_[key] ? slack - 1 : slack;
            if (seen_.insert(std::to_string(key) + "/" + std::to_string(left) + signature(next, true)).second &&
                search(key + 1, next, left)) return true;
            path_.pop_back();
            boards_.pop_back();
            if (framesPlayed_ > budget_) return false;
        }
        return false;
    }

    const Puzzle& puzzle_;
    Position position_;
    std::vector<Key> keys_;
    std::vector<Recorded> recorded_;
    std::vector<char> loose_;
    long budget_;
    std::vector<int> longest_;
    int slack_;
    // Their heroes walk one tile while a stone skips one, and ours only when they run.
    bool run_;
    // Presses a key as soon as the board is at rest, however unlike the
    // recording it is. Where robots walk, this can be what works.
    bool atOnce_;
    bool hasRobots_;
    long framesPlayed_ = 0;
    std::size_t best_ = 0;
    std::vector<int> path_;
    std::vector<int> bestPath_;
    std::optional<Play> stuck_;
    std::vector<json> boards_;
    std::vector<json> bestBoards_;
    std::set<std::string> seen_;
};

// Presses the first key and then each other one after so many frames, and says
// what the board is each time that it changes.
json trace(const json& job, const Puzzle& puzzle)
{
    Position position(job, puzzle);
    Play play = position.play();
    const auto keys = keysOf(job);
    // The frame of each key after the first.
    std::vector<int> waits { 0 };
    for (const json& wait : listIn(job, "waits")) waits.push_back(wait);
    std::size_t next = 0;
    json steps = json::array();
    std::string last;
    int resting = 0;
    for (int number = 0; number < 9000 && resting < 3; ++number) {
        const bool press = next < keys.size() && next < waits.size() && number >= waits[next];
        (void)frame(puzzle, play, press ? keys[next++].key : ' ');
        json now = describe(puzzle, onTheWay(play.session));
        if (std::string text = now.dump(); text != last) {
            last = std::move(text);
            steps.push_back({ number, std::move(now) });
        }
        resting = play.session.moving() || next < std::min(keys.size(), waits.size()) ? 0 : resting + 1;
    }
    return { { "steps", std::move(steps) } };
}

json answer(const json& job)
{
    Puzzle::Definition board = definitionOf(job);
    const std::string what = job.at("do");
    if (what == "board") {
        linkGroups(board, job);
        return json::object({ { "board", Puzzle::fileText(Puzzle::serializeDefinition(board)) } });
    }
    const Puzzle puzzle = Puzzle::loadFromDefinition(std::move(board), "a Sinking Star puzzle");
    if (what == "play") return playAtRest(job, puzzle);
    if (what == "search") return MomentSearch(job, puzzle).run();
    if (what == "trace") return trace(job, puzzle);
    throw std::runtime_error("unknown job: " + what);
}

} // namespace

int main()
{
    std::string line;
    while (std::getline(std::cin, line)) {
        json result;
        json id;
        try {
            const json job = json::parse(line);
            id = job.value("id", json());
            result = answer(job);
        } catch (const std::exception& error) {
            result = json::object({ { "error", error.what() } });
        }
        result["id"] = id;
        std::cout << result.dump() << '\n' << std::flush;
    }
    return 0;
}
