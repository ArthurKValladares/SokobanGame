#include "engine/MakerSession.hpp"

#include "engine/AuthoredRecords.hpp"
#include "engine/Character.hpp"
#include "engine/LinkColors.hpp"
#include "engine/PieceVisibility.hpp"
#include "engine/Rules.hpp"
#include "engine/TileTypes.hpp"
#include "engine/text/MakerText.hpp"

#include <array>
#include <map>
#include <utility>

// What would keep a draft from being played as its author means it to.
namespace sokoban {
namespace {

using Problem = MakerSession::Problem;
using ProblemKind = MakerSession::ProblemKind;
using PuzzleLookup = std::function<bool(std::string_view)>;

// What there is to check about a tile.
enum class Role : uint8_t { None, Portal, Player, Hero, SignalSource, Device };

constexpr Role roleOf(TileType tile)
{
    if (tileTypeIsPortal(tile)) return Role::Portal;
    if (tile == TileType::Player) return Role::Player;
    if (tileTypeIsPlayerStart(tile)) return Role::Hero;
    if (tileTypeIsSignalSource(tile)) return Role::SignalSource;
    if (tile == TileType::Gate || tileTypeIsPiston(tile) || tileTypeIsRotator(tile) ||
        tileTypeIsLockPlate(tile) || tileTypeIsMinecart(tile))
        return Role::Device;
    return Role::None;
}

// Whole boards are looked through after every edit.
constexpr auto roles = [] {
    std::array<Role, tileTypeCount> result {};
    for (std::size_t index = 0; index < result.size(); ++index)
        result[index] = roleOf(static_cast<TileType>(index));
    return result;
}();

// Whether a device's record is for the tile, which can cover another device.
bool isRecordOf(const Puzzle::Gate&, TileType tile) { return tile == TileType::Gate; }
bool isRecordOf(const Puzzle::Rotator&, TileType tile) { return tileTypeIsRotator(tile); }
bool isRecordOf(const Puzzle::LockPlate&, TileType tile) { return tile == TileType::LockPlate; }
bool isRecordOf(const Puzzle::Minecart&, TileType tile) { return tile == TileType::Minecart; }
bool isRecordOf(const Puzzle::Piston&, TileType tile) { return tileTypeIsPiston(tile); }

std::string_view wiringTileName(TileType tile)
{
    if (tile == TileType::PressurePlate) return tr(MakerText::PressurePlate);
    if (tileTypeIsButton(tile)) return tr(MakerText::Button);
    if (tileTypeIsLever(tile)) return tr(MakerText::Lever);
    if (tileTypeIsRotator(tile)) return tr(MakerText::RotatorPlate);
    return tileTypeLocalizedName(tile);
}

// A puzzle, or one screen of an overworld and where that is on the map.
struct Screen {
    std::optional<OverworldScreenId> id;
    GridPosition origin;
    const Puzzle::Definition& definition;
};

class ProblemFinder {
public:
    explicit ProblemFinder(std::span<const Screen> screens)
        : screens_(screens)
    {
        for (const Screen& screen : screens_) findTiles(screen);
        // A device can be driven from another screen.
        for (const Screen& screen : screens_) connectDevices(screen);
    }

    std::vector<Problem> find(const PuzzleLookup& nameExists, const PuzzleLookup& idExists)
    {
        if (!hasStart_) {
            const auto& first = screens_.front().id;
            report(ProblemKind::MissingPlayerStart, first, std::nullopt,
                tr(first ? MakerText::PlaceALorekeeperStartInThe : MakerText::PlaceAPlayerStartOnThe));
        }
        reportPortals();
        reportLoose(sources_, ProblemKind::UnusedSignalSource, MakerText::DrivesNoDevices);
        reportLoose(devices_, ProblemKind::UnwiredDevice, MakerText::NoConnectedSignalSource);
        reportSelectors(nameExists, idExists);
        reportUnlockLinks();
        reportStartsUnderFire();
        reportHidden();
        return std::move(problems_);
    }

private:
    // The portals that are linked to each other share one: the number of their
    // pair, or a color on one screen.
    struct PortalGroup {
        uint32_t pair = 0;
        uint32_t scope = 0;
        linkColors::Key color {};
        auto operator<=>(const PortalGroup&) const = default;
    };
    struct Portal {
        std::optional<OverworldScreenId> screen;
        GridPosition3 cell;
        std::optional<PortalGroup> group;
    };
    struct WiredTile {
        std::optional<OverworldScreenId> screen;
        GridPosition3 cell;
        TileType tile = TileType::Air;
        bool connected = false;
    };
    // By layer, row and column, of the whole map.
    using CellOrder = std::array<int, 3>;
    using WiredTiles = std::map<CellOrder, WiredTile>;

    void report(ProblemKind kind, std::optional<OverworldScreenId> screen,
        std::optional<GridPosition3> cell, std::string_view message)
    {
        problems_.push_back({ kind, screen, cell, std::string(message) });
    }

    void findTiles(const Screen& screen)
    {
        const auto& definition = screen.definition;
        std::map<CellOrder, Portal> portals;
        const auto visit = [&](GridPosition3 cell, TileType tile) {
            const Role role = roles[static_cast<std::size_t>(tile)];
            if (role == Role::None) return;
            // An overworld is played by its own hero only.
            hasStart_ |= role == Role::Player || (role == Role::Hero && !screen.id);
            if (role == Role::Portal) portals.try_emplace(gridOrder(cell), Portal { screen.id, cell, {} });
            if (role == Role::SignalSource || role == Role::Device) {
                (role == Role::Device ? devices_ : sources_)
                    .try_emplace(gridOrder(cell + screen.origin), WiredTile { screen.id, cell, tile });
            }
        };
        authored::forEachCell(definition.layers, [&](GridPosition3 cell, char symbol) {
            visit(cell, charToTileType(symbol).value_or(TileType::Air));
        });
        for (const auto& plate : definition.plates) visit(plate.cell, plate.tile);

        for (const auto& record : definition.portals) {
            const auto portal = portals.find(gridOrder(record.cell));
            if (portal == portals.end()) continue;
            // On the composed map, colors link the portals of one screen.
            portal->second.group = record.overworldPair != 0
                ? PortalGroup { .pair = record.overworldPair }
                : PortalGroup { .scope = screen.id.value_or(record.scope), .color = linkColors::key(record.color) };
        }
        for (const auto& [order, portal] : portals) {
            portals_.push_back(portal);
            if (portal.group) ++groupSizes_[*portal.group];
        }
    }

    // Use the authored input lists, which also preserve legacy connections
    // between different colors and explicit coordinates spanning screens.
    void connectDevices(const Screen& screen)
    {
        linkColors::forEachDevice(screen.definition, [&](const auto& record) {
            const auto device = devices_.find(gridOrder(record.cell + screen.origin));
            if (device == devices_.end() || !isRecordOf(record, device->second.tile)) return;
            for (const auto cell : record.pressurePlates) {
                const auto source = sources_.find(gridOrder(cell + screen.origin));
                if (source == sources_.end()) continue;
                source->second.connected = true;
                device->second.connected = true;
            }
        });
    }

    void reportPortals()
    {
        for (const Portal& portal : portals_) {
            const std::size_t count = portal.group ? groupSizes_.at(*portal.group) : 0;
            if (count == 2) continue;
            report(ProblemKind::UnpairedPortal, portal.screen, portal.cell,
                tr(count > 2 ? MakerText::ThisPortalHasMultipleExitsA : MakerText::UseConnectToPairThisPortal));
        }
    }

    void reportLoose(const WiredTiles& tiles, ProblemKind kind, MakerText message)
    {
        for (const auto& [order, wired] : tiles) {
            if (wired.connected) continue;
            report(kind, wired.screen, wired.cell, trf(message, { { "tile", wiringTileName(wired.tile) } }));
        }
    }

    void reportSelectors(const PuzzleLookup& nameExists, const PuzzleLookup& idExists)
    {
        // Several selectors can lead to one puzzle, whose file is opened to
        // see whether it can be played.
        std::map<std::pair<bool, std::string_view>, bool> looked;
        const auto isMissing = [&](const std::string& puzzle, bool byId) {
            const auto& exists = byId ? idExists : nameExists;
            if (!exists) return false;
            const auto [found, first] = looked.try_emplace(std::pair { byId, std::string_view(puzzle) });
            if (first) found->second = exists(puzzle);
            return !found->second;
        };
        const auto problemOf = [&](const Puzzle::PuzzleSelector& selector) -> std::string {
            const auto& puzzle = selector.draftId ? selector.draftId : selector.draftName;
            if (!puzzle) {
                return std::string(tr(selector.target ? MakerText::ReplaceTheLegacyTargetWithA
                                                      : MakerText::AttachASavedMakerPuzzleTo));
            }
            if (!isMissing(*puzzle, selector.draftId.has_value())) return {};
            return selector.draftName
                ? trf(MakerText::NamedPuzzleMissing, { { "name", *selector.draftName } })
                : std::string(tr(MakerText::TheAttachedSavedPuzzleIsMissing));
        };
        for (const Screen& screen : screens_) {
            for (const auto& selector : screen.definition.selectors) {
                const auto problem = problemOf(selector);
                usable_.emplace(Puzzle::SelectorRef { screen.id.value_or(0), selector.id }, problem.empty());
                if (!problem.empty())
                    report(ProblemKind::BrokenPuzzleSelector, screen.id, selector.cell, problem);
            }
        }
    }

    // One problem for each selector that waits for one which cannot be
    // completed.
    void reportUnlockLinks()
    {
        for (const Screen& screen : screens_) {
            for (const auto& selector : screen.definition.selectors) {
                for (const auto source : selector.prerequisites) {
                    const auto found = usable_.find(source);
                    if (found != usable_.end() && found->second) continue;
                    report(ProblemKind::BrokenPuzzleSelector, screen.id, selector.cell,
                        tr(found == usable_.end() ? MakerText::AnUnlockLinkPointsToA
                                                  : MakerText::AnUnlockLinkDependsOnA));
                    break;
                }
            }
        }
    }

    void reportStartsUnderFire()
    {
        for (const Screen& screen : screens_) {
            std::optional<Puzzle> puzzle;
            try {
                puzzle = Puzzle::loadFromDefinition(screen.definition, "draft");
            } catch (const std::exception&) {
                // Play says why it does not load.
                continue;
            }
            for (const auto& hero : rules::initialState(*puzzle).players) {
                if (!hero.dead) continue;
                report(ProblemKind::StartsDead, screen.id, hero.cell, trf(MakerText::StartsDead,
                    { { "hero", characterLocalizedName(hero.character.value_or(puzzle->character())) } }));
            }
        }
    }

    // An overworld's camera follows the hero, so nothing on it stays hidden.
    void reportHidden()
    {
        for (const Screen& screen : screens_) {
            if (screen.id) continue;
            for (const PieceView& piece : pieceViews(screen.definition)) {
                if (!piece.hidden()) continue;
                report(ProblemKind::HiddenPiece, std::nullopt, piece.cell,
                    trf(MakerText::HiddenFromTheCamera, { { "tile", wiringTileName(piece.tile) } }));
            }
        }
    }

    std::span<const Screen> screens_;
    std::vector<Problem> problems_;
    bool hasStart_ = false;
    std::vector<Portal> portals_;
    std::map<PortalGroup, std::size_t> groupSizes_;
    WiredTiles sources_;
    WiredTiles devices_;
    std::map<Puzzle::SelectorRef, bool> usable_;
};

} // namespace

std::vector<MakerSession::Problem> MakerSession::problemsOf(const Puzzle::Definition& puzzle)
{
    const Screen screen { std::nullopt, {}, puzzle };
    return ProblemFinder({ &screen, 1 }).find({}, {});
}

std::vector<MakerSession::Problem> MakerSession::problems(
    const std::function<bool(std::string_view)>& savedDraftExists,
    const std::function<bool(std::string_view)>& savedDraftIdExists) const
{
    std::vector<Screen> screens;
    if (overworld_) {
        const auto& layout = overworld_->layout;
        const OverworldSlot current = currentScreenSlot();
        // The component definitions already include edits made during a stroke.
        for (const auto& component : overworld_->components) {
            const auto& slot = findIn(layout.screens, component.screen, &OverworldScreenSpec::id)->slot;
            screens.push_back({ component.screen, layout.screenOrigin(slot, current), *component.definition });
        }
    } else {
        screens.push_back({ std::nullopt, {}, editor_.definition() });
    }
    return ProblemFinder(screens).find(savedDraftExists, savedDraftIdExists);
}

} // namespace sokoban
