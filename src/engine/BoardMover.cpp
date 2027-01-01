#include "engine/BoardMover.hpp"

#include "engine/GameplayLoop.hpp"
#include "engine/GameplayPresentation.hpp"
#include "engine/GameplaySession.hpp"
#include "engine/Lookup.hpp"
#include "engine/StateUnits.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace sokoban {
namespace {

// Nothing on a board takes this long, unless it goes on for ever.
constexpr float longestMotionSeconds = 10.0f;

GameplayLoop::InputFrame inputFor(char key)
{
    // Not held, or the hero would go on walking.
    constexpr GameplayLoop::ButtonState pressed { .pressed = true, .down = false };
    GameplayLoop::InputFrame input;
    switch (key) {
    case 'U': input.up = pressed; break;
    case 'D': input.down = pressed; break;
    case 'L': input.left = pressed; break;
    case 'R': input.right = pressed; break;
    case 'A': input.interactPressed = true; break;
    case 'G': input.handleGemPressed = true; break;
    default: break;
    }
    return input;
}

bool hasAbility(const Puzzle& puzzle, const GameState::Player& hero, CharacterAbility ability)
{
    return hero.abilities(puzzle.character()).has(ability);
}

// The lowest layer where a hero can stand and live.
int lowestStanding(const Puzzle& puzzle)
{
    for (int z = 1; z <= static_cast<int>(puzzle.depth()); ++z) {
        for (int y = 0; y < static_cast<int>(puzzle.height()); ++y) {
            for (int x = 0; x < static_cast<int>(puzzle.width()); ++x) {
                const TileType tile = puzzle.tileAt({ x, y, z });
                const bool open = rules::staticCellAllowsEntity(puzzle, { x, y, z }) || tile == TileType::CrumblingFloor;
                if (open && !tileTypeIsWater(tile) && puzzle.tileAt({ x, y, z - 1 }) != TileType::Air) return z;
            }
        }
    }
    return 0;
}

bool hasMagicMirror(const Puzzle& puzzle)
{
    return std::ranges::any_of(puzzle.movableTiles(), [](const auto& thing) { return tileTypeIsMagicMirror(thing.type); });
}

bool usesPowerups(const Puzzle& puzzle, const GameState::Player& hero)
{
    return std::ranges::any_of(powerupDefinitions,
        [&](const auto& powerup) { return hasAbility(puzzle, hero, powerup.ability); });
}

// A hero uses some powers where it looks. It also turns what it carries on its
// head, for which a thing that has a direction must first get up there.
bool headingsMatterOn(const Puzzle& puzzle)
{
    if (!puzzle.powerups().empty() || !puzzle.wardrobes().empty()) return true;
    // These bring a turret onto a head, or a hero under one. A plain mirror can
    // turn what a magic one reflects up or down.
    if (hasMagicMirror(puzzle) && std::ranges::any_of(puzzle.movableTiles(), [](const auto& thing) {
            return tileTypeIsVerticalMirror(thing.type);
        })) return true;
    const auto usesHeading = [&](const auto& hero) {
        return usesPowerups(puzzle, hero);
    };
    if (std::ranges::any_of(rules::initialState(puzzle).players, usesHeading)) return true;
    int highest = std::numeric_limits<int>::min();
    for (const auto& thing : puzzle.movableTiles()) {
        if (hasDirection(thing.type)) highest = std::max(highest, thing.position.z);
    }
    if (highest == std::numeric_limits<int>::min()) return false;
    // These can lift it. Nothing else can.
    if (!puzzle.elevators().empty() || !puzzle.minecarts().empty() || !puzzle.portals().empty()) return true;
    return highest > lowestStanding(puzzle);
}

// Whether the activate key can ever do anything but use a magic mirror.
bool canActivateOtherwise(const Puzzle& puzzle)
{
    if (!puzzle.powerups().empty() || !puzzle.wardrobes().empty() || !puzzle.elevators().empty()) return true;
    return std::ranges::any_of(puzzle.pressurePlates(), [&](GridPosition3 cell) {
            const TileType plate = puzzle.plateAt(cell).value_or(TileType::Air);
            return tileTypeIsButton(plate) || tileTypeIsLever(plate);
        }) ||
        std::ranges::any_of(rules::initialState(puzzle).players, [&](const auto& hero) {
            return usesPowerups(puzzle, hero);
        });
}

} // namespace

std::optional<MoveDirection> directionOf(BoardMove move)
{
    switch (move.key) {
    case 'U': return MoveDirection::Up;
    case 'D': return MoveDirection::Down;
    case 'L': return MoveDirection::Left;
    case 'R': return MoveDirection::Right;
    default: return std::nullopt;
    }
}

bool hasDirection(TileType tile)
{
    return tileTypeIsMirror(tile) || tileTypeIsTurret(tile) || tileTypeIsRobot(tile) || tileTypeIsBeamEmitter(tile);
}

BoardMover::BoardMover(const Puzzle& puzzle)
    : puzzle_(puzzle), headingsMatter_(headingsMatterOn(puzzle)),
      canActivate_(hasMagicMirror(puzzle) || canActivateOtherwise(puzzle)),
      onlyMirrorsActivate_(!canActivateOtherwise(puzzle))
{
    // These answer to a hero from afar, or try again after every step.
    if (!puzzle.pistons().empty() || !puzzle.elevators().empty() || !puzzle.minecarts().empty()) return;
    constexpr std::array directions { MoveDirection::Up, MoveDirection::Down, MoveDirection::Left, MoveDirection::Right };
    floors_.reserve(std::size_t { puzzle.width() } * puzzle.height() * puzzle.depth());
    for (int z = 0; z < static_cast<int>(puzzle.depth()); ++z) {
        for (int y = 0; y < static_cast<int>(puzzle.height()); ++y) {
            for (int x = 0; x < static_cast<int>(puzzle.width()); ++x) {
                const GridPosition3 cell { x, y, z };
                const TileType tile = puzzle.tileAt(cell);
                const auto leadsAway = [&](MoveDirection direction) {
                    return puzzle.portalCrossing(cell, rules::directionOffset(direction)).has_value();
                };
                // A thing on a belt waits until the hero in its way is gone.
                const auto mayWait = [&](MoveDirection direction) {
                    const GridPosition3 beside = rules::movementTarget(cell, direction);
                    return tileTypeIsConveyor(puzzle.tileAt(beside)) ||
                        tileTypeIsWaterStream(puzzle.tileAt({ beside.x, beside.y, beside.z - 1 }));
                };
                const bool plain = tile == TileType::Air && z > 0 && tileTypeIsGround(puzzle.tileAt({ x, y, z - 1 })) &&
                    !puzzle.plateAt(cell) && !puzzle.isEnd(cell) &&
                    !contains(puzzle.powerups(), cell, &Puzzle::Powerup::cell) &&
                    !contains(puzzle.wardrobes(), cell, &Puzzle::Wardrobe::cell) &&
                    std::ranges::none_of(directions, leadsAway) && std::ranges::none_of(directions, mayWait);
                floors_.push_back(plain ? Floor::Plain : tileTypeIsWall(tile) ? Floor::Wall
                    : tileTypeIsWater(tile) && !tileTypeIsWaterStream(tile) ? Floor::Water : Floor::Other);
            }
        }
    }
    // A fence stands between two cells, which makes neither of them plain.
    for (const auto& fence : puzzle.fences()) {
        for (std::size_t index = 0; index < floors_.size(); ++index) {
            const auto width = static_cast<std::size_t>(puzzle.width());
            const auto height = static_cast<std::size_t>(puzzle.height());
            const GridPosition3 cell { static_cast<int>(index % width), static_cast<int>(index / width % height),
                static_cast<int>(index / (width * height)) };
            if (std::abs(cell.x - fence.cell.x) <= 1 && std::abs(cell.y - fence.cell.y) <= 1) floors_[index] = Floor::Other;
        }
    }
}

std::optional<GameState> BoardMover::playUntilRest(const Puzzle& puzzle, GameplaySession& session, char key)
{
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    const auto result = GameplayLoop::update(puzzle, session, presentation, inputFor(key), longestMotionSeconds, false);
    if (result.puzzleSolved) return session.state();
    // The time can end just between two rides on a belt.
    (void)GameplayLoop::update(puzzle, session, presentation, {}, 0.001f, false);
    if (session.moving()) return std::nullopt;
    return session.state();
}

std::optional<GameState> BoardMover::start() const
{
    GameplaySession session;
    session.reset(puzzle_);
    return playUntilRest(puzzle_, session, ' ');
}

std::optional<GameState> BoardMover::after(const GameState& state, BoardMove move) const
{
    // Most moves are over at once, and need none of what shows them.
    if (const auto direction = directionOf(move)) {
        rules::StepScope scope { .singer = move.hero };
        for (std::size_t index = 0; index < state.players.size(); ++index) {
            if (!state.players[index].dead && rules::playerControllerId(state, index) == move.hero)
                scope.actors.push_back(resolvedEntityId(EntityKind::Player, state.players[index].id, index));
        }
        if (scope.actors.empty()) return state;
        GameState after = rules::scopedStep(puzzle_, state, *direction, {}, scope);
        if (!rules::hasPendingMotion(puzzle_, after)) return after;
    } else {
        auto after = move.key == 'A' ? rules::activate(puzzle_, state) : rules::handleGem(puzzle_, state, move.hero);
        if (!after) return state;
        if (!rules::hasPendingMotion(puzzle_, *after)) return after;
    }
    GameplaySession session;
    session.resetToState(state, move.hero);
    return playUntilRest(puzzle_, session, move.key);
}

std::vector<BoardMove> BoardMover::moves(const GameState& state) const
{
    std::vector<BoardMove> result;
    std::vector<EntityId> heroes;
    for (std::size_t index = 0; index < state.players.size(); ++index) {
        const EntityId hero = rules::playerControllerId(state, index);
        if (!state.players[index].dead && !contains(heroes, hero)) heroes.push_back(hero);
    }
    const bool gems = std::ranges::any_of(state.movables, [](const auto& thing) { return thing.type == TileType::Gem; });
    for (const EntityId hero : heroes) {
        for (const char key : { 'U', 'D', 'L', 'R' }) result.push_back({ key, hero });
        if (gems) result.push_back({ 'G', hero });
    }
    if (mayActivate(state) && !heroes.empty()) result.push_back({ 'A', heroes.front() });
    return result;
}

BoardMover::Floor BoardMover::floorAt(GridPosition3 cell) const
{
    return puzzle_.inBounds(cell) ? floors_[static_cast<std::size_t>(cell.x) +
        puzzle_.width() * (static_cast<std::size_t>(cell.y) + std::size_t { puzzle_.height() } * static_cast<std::size_t>(cell.z))]
        : Floor::Other;
}

std::optional<GridPosition3> BoardMover::plainStep(
    const GameState& state, std::size_t hero, MoveDirection direction) const
{
    const GameState::Player& walker = state.players[hero];
    const GridPosition3 from = walker.cell;
    const GridPosition offset = rules::directionOffset(direction);
    const GridPosition3 to { from.x + offset.x, from.y + offset.y, from.z };
    if (floors_.empty() || floorAt(from) != Floor::Plain || !state.activeButtons.empty()) return std::nullopt;
    const Floor floor = floorAt(to);
    // A hero only turns to a wall, and to water, where it would drown.
    if (floor == Floor::Other || (floor != Floor::Plain && headingsMatter_)) return std::nullopt;

    const CharacterAbilities abilities = walker.abilities(puzzle_.character());
    if (abilities.has(CharacterAbility::Swap) && seesSomething(state, from, direction)) return std::nullopt;
    if (abilities.has(CharacterAbility::MovementAura)) {
        const auto close = [&](const auto& unit) {
            // One further than the aura reaches, as it is also there after the step.
            return !unit.dead && std::abs(unit.cell.x - from.x) <= 3 && std::abs(unit.cell.y - from.y) <= 3 &&
                unit.cell != from;
        };
        if (std::ranges::any_of(state.movables, close) || std::ranges::any_of(state.players, close)) return std::nullopt;
    }
    const bool pulls = abilities.has(CharacterAbility::Pull);
    // In front, on the hero's head, and behind a hero that pulls.
    const auto near = [&](GridPosition3 cell) {
        return (cell.x == to.x && cell.y == to.y && (cell.z >= to.z || floor == Floor::Water)) ||
            (cell.x == from.x && cell.y == from.y && cell.z > from.z) ||
            (pulls && cell == GridPosition3 { from.x - offset.x, from.y - offset.y, from.z });
    };
    // Enemies attack, and turrets and beams reach a hero from anywhere.
    if (std::ranges::any_of(state.enemies, [](const auto& enemy) { return !enemy.dead; })) return std::nullopt;
    for (const auto& thing : state.movables) {
        if (!thing.dead && (near(thing.cell) || tileTypeIsTurret(thing.type) || tileTypeIsRobot(thing.type) ||
                tileTypeIsBeamEmitter(thing.type))) return std::nullopt;
    }
    for (std::size_t other = 0; other < state.players.size(); ++other) {
        if (other == hero || state.players[other].dead) continue;
        if (near(state.players[other].cell) ||
            rules::playerControllerId(state, other) == rules::playerControllerId(state, hero) ||
            (floor == Floor::Water && hasAbility(puzzle_, state.players[other], CharacterAbility::ProtectionAura))) return std::nullopt;
    }
    if (plainSteps_.fetch_add(1, std::memory_order_relaxed) % 4096 == 0) checkPlainStep(state, hero, direction, floor);
    return floor == Floor::Plain ? to : from;
}

bool BoardMover::seesSomething(const GameState& state, GridPosition3 from, MoveDirection direction) const
{
    const GridPosition offset = rules::directionOffset(direction);
    const auto ahead = [&](const auto& unit) {
        const int x = unit.cell.x - from.x;
        const int y = unit.cell.y - from.y;
        return !unit.dead && unit.cell.z == from.z && x * offset.y == y * offset.x && x * offset.x + y * offset.y > 0;
    };
    if (std::ranges::any_of(state.movables, ahead) || std::ranges::any_of(state.enemies, ahead) ||
        std::ranges::any_of(state.players, ahead)) return true;
    if (puzzle_.portals().empty()) return false;
    // It may be anywhere behind a portal.
    for (GridPosition3 cell = from; puzzle_.inBounds(cell); cell.x += offset.x, cell.y += offset.y) {
        if (puzzle_.portalCrossing(cell, offset)) return true;
    }
    return false;
}

bool BoardMover::mayActivate(const GameState& state) const
{
    if (!canActivate_ || !onlyMirrorsActivate_ || !puzzle_.portals().empty()) return canActivate_;
    // A mirror needs someone or something in line with it, if only another mirror.
    return std::ranges::any_of(state.movables, [&](const auto& mirror) {
        if (mirror.dead || !tileTypeIsMagicMirror(mirror.type)) return false;
        const auto inLine = [&](const auto& unit) {
            return !unit.dead && unit.cell != mirror.cell && (unit.cell.z == mirror.cell.z
                ? unit.cell.x == mirror.cell.x || unit.cell.y == mirror.cell.y
                : xy(unit.cell) == xy(mirror.cell));
        };
        return std::ranges::any_of(state.players, inLine) || std::ranges::any_of(state.enemies, inLine) ||
            std::ranges::any_of(state.movables, inLine);
    });
}

void BoardMover::checkPlainStep(
    const GameState& state, std::size_t hero, MoveDirection direction, Floor to) const
{
    constexpr std::array keys { std::pair { MoveDirection::Up, 'U' }, std::pair { MoveDirection::Down, 'D' },
        std::pair { MoveDirection::Left, 'L' }, std::pair { MoveDirection::Right, 'R' } };
    const char key = findIn(keys, direction, &std::pair<MoveDirection, char>::first)->second;
    GameState expected = state;
    if (to == Floor::Plain) expected.players[hero].cell = rules::movementTarget(state.players[hero].cell, direction);
    expected.players[hero].facing = direction;
    const auto real = after(state, { key, rules::playerControllerId(state, hero) });
    if (!real || played(*real) != played(expected))
        throw std::logic_error("the solver takes a step for a plain one that is not (BoardMover::plainStep)");
}

GameState BoardMover::played(const GameState& state) const
{
    GameState result = state;
    const auto forgetLook = [&](auto& unit, MoveDirection facing) {
        unit.facing = headingsMatter_ ? std::optional(facing) : std::nullopt;
        unit.quarterTurns = 0;
    };
    // Things that are linked are only the same as those they are linked to.
    const auto link = [&](std::size_t index) {
        for (std::size_t other = 0; other <= index; ++other) {
            if (puzzle_.movablesAreLinked(index, other)) return static_cast<EntityId>(other + 1);
        }
        return invalidEntityId;
    };
    const auto forgetGems = [&](std::vector<EntityId>& gems) {
        for (EntityId& gem : gems) {
            const auto index = std::ranges::find(state.movables, gem, &GameState::Movable::id);
            if (index != state.movables.end()) gem = link(static_cast<std::size_t>(index - state.movables.begin()));
        }
    };
    for (std::size_t index = 0; index < result.players.size(); ++index) {
        auto& hero = result.players[index];
        // A hero that was there from the start may leave this out, unlike its copies.
        hero.controller = rules::playerControllerId(state, index);
        hero.id = invalidEntityId;
        forgetLook(hero, rules::playerFacing(hero));
        forgetGems(hero.carriedGems);
    }
    for (std::size_t index = 0; index < result.movables.size(); ++index) {
        auto& thing = result.movables[index];
        thing.id = link(index);
        if (!hasDirection(thing.type) && !(thing.crystalOrigin && thing.crystalOrigin->turret)) thing.quarterTurns = 0;
        if (!thing.crystalOrigin) continue;
        auto& origin = *thing.crystalOrigin;
        forgetLook(origin, origin.facing.value_or(rules::rotateDirection(MoveDirection::Down, origin.quarterTurns)));
        forgetGems(origin.carriedGems);
    }
    // A gem in a hero's hands is among the dead too, and is in carriedGems.
    std::erase_if(result.movables, [](const auto& thing) { return thing.dead; });
    std::erase_if(result.enemies, [](const auto& enemy) { return enemy.dead; });
    for (auto& enemy : result.enemies) {
        enemy.id = invalidEntityId;
        enemy.quarterTurns = 0;
    }
    const auto place = [](const auto& unit) { return std::tuple(unit.cell.z, unit.cell.y, unit.cell.x); };
    std::ranges::sort(result.players, {}, [&](const auto& hero) { return std::tuple(hero.controller, place(hero)); });
    std::ranges::sort(result.movables, {}, [&](const auto& thing) {
        return std::tuple(place(thing), thing.type, thing.id, thing.fallen, thing.quarterTurns);
    });
    std::ranges::sort(result.enemies, {}, place);
    return result;
}

} // namespace sokoban
