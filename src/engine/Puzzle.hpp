#pragma once

#include "engine/Character.hpp"
#include "engine/GroundBlendMask.hpp"
#include "engine/GroundBody.hpp"
#include "engine/LevelBackground.hpp"
#include "engine/CameraAngles.hpp"
#include "engine/Math.hpp"
#include "engine/PuzzleId.hpp"
#include "engine/BoardLighting.hpp"
#include "engine/BoardWater.hpp"
#include "engine/BoardWeather.hpp"
#include "engine/BoardZoom.hpp"
#include "engine/TileType.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sokoban {

class Puzzle {
public:
    using LayerRows = std::vector<std::vector<std::string>>;

    struct SelectorRef {
        uint32_t screen = 0;
        uint32_t id = 0;

        auto operator<=>(const SelectorRef&) const = default;
    };

    struct PuzzleSelector {
        uint32_t id = 0;
        GridPosition3 cell {};
        std::optional<PuzzleId> target;
        std::optional<std::string> draftName;
        std::optional<std::string> draftId;
        std::vector<SelectorRef> prerequisites;

        bool operator==(const PuzzleSelector&) const = default;
    };

    // The legacy pressurePlates field names include both pressure plates and
    // pulse buttons. Every linked source must provide input to the device.
    struct Gate {
        GridPosition3 cell {};
        std::vector<GridPosition3> pressurePlates;
        Vec3 color { 1.0f, 0.72f, 0.12f };
        // Inverts the gate: open (empty) while its plates are not all
        // pressed and closed (solid) once they are. Enemy gates instead
        // invert the all-enemies-defeated condition. Written as `startOpen`
        // in the `@gate` record only when set.
        bool startOpen = false;
        // Reacts to no living enemies/turrets instead of linked plates.
        // Crystallized enemies are absent from the live enemy population.
        bool enemyGate = false;
        // Comes up out of the floor and takes what stands in its cell with it.
        // Any other gate destroys that.
        bool lifts = false;

        // Part of the board, on every layer, from one corner to the other.
        struct Area {
            GridPosition from;
            GridPosition to;

            [[nodiscard]] bool contains(GridPosition3 position) const
            {
                return position.x >= from.x && position.x <= to.x && position.y >= from.y && position.y <= to.y;
            }
            bool operator==(const Area&) const = default;
        };
        // The enemies and turrets that an enemy gate counts. All when there is none.
        std::optional<Area> enemyArea;

        bool operator==(const Gate&) const = default;
    };

    // A Rotator tile's authored links. Direction comes from the tile type;
    // the record says which pressure plates activate it and which color the
    // plate and its linked pressure plates share. Linking follows the gate
    // rule: the rotator activates when every linked plate becomes occupied.
    struct Rotator {
        GridPosition3 cell {};
        std::vector<GridPosition3> pressurePlates;
        Vec3 color { 0.24f, 0.62f, 0.92f };

        bool operator==(const Rotator&) const = default;
    };

    // A fixed directional base. Every linked source must be active to extend.
    struct Piston {
        GridPosition3 cell {};
        std::vector<GridPosition3> pressurePlates;
        Vec3 color { 0.95f, 0.55f, 0.16f };

        bool operator==(const Piston&) const = default;
    };

    // Holds occupants in place while enabled; linked plates invert the start state.
    struct LockPlate {
        GridPosition3 cell {};
        std::vector<GridPosition3> pressurePlates;
        Vec3 color { 0.70f, 0.48f, 0.90f };
        bool startEnabled = false;

        bool operator==(const LockPlate&) const = default;
    };

    // A lift occupies the same layer as its rider. Its two stops share a
    // column, with the platform initially at cell. Color is purely visual.
    struct Elevator {
        GridPosition3 cell {};
        Vec3 color { 0.38f, 0.80f, 0.44f };
        std::vector<int> levels;

        // Index of the starting layer (cell.z) in `levels`.
        [[nodiscard]] std::size_t startStop() const;

        bool operator==(const Elevator&) const = default;
    };

    // A minecart's authored start and pressure links. `initialDirection` is
    // 0/1/2/3 for north/east/south/west and chooses which side of its start
    // stop the active route follows. Open tracks ping-pong on that side;
    // closed tracks keep circling in that orientation.
    struct Minecart {
        GridPosition3 cell {};
        std::vector<GridPosition3> pressurePlates;
        Vec3 color { 0.86f, 0.54f, 0.18f };
        uint8_t initialDirection = 0;

        bool operator==(const Minecart&) const = default;
    };

    // Runtime route derived from the oriented rail tiles. Cells are ordered
    // from the cart's start along its selected direction; stops are a subset
    // in that same order and always begin with the starting stop.
    struct MinecartRoute {
        std::vector<GridPosition3> cells;
        std::vector<GridPosition3> stops;
        std::vector<std::size_t> stopCellIndices;
        bool loop = false;

        bool operator==(const MinecartRoute&) const = default;
    };

    // Shared by validated puzzles and unfinished editor drafts. The lookup
    // supplies the underlying rail even when a cart or unit covers it.
    [[nodiscard]] static MinecartRoute buildMinecartRoute(
        const Minecart& minecart,
        const std::function<TileType(GridPosition3)>& railAt);

    // A plate (see TileProperty::Plate) authored underneath something already
    // standing on it: the layer grid holds the occupant, this record the
    // plate. Plates with nothing on them stay in the grid as usual.
    struct Plate {
        GridPosition3 cell {};
        TileType tile = TileType::PressurePlate;

        bool operator==(const Plate&) const = default;
    };

    struct Powerup {
        GridPosition3 cell {};
        TileType type = TileType::PowerupForcePush;

        bool operator==(const Powerup&) const = default;
    };

    // Puzzle-editor bookkeeping, never read by gameplay. In the editor a
    // pressure plate drives every gate, rotator, lock plate, minecart and piston of its color;
    // saving turns those color groups into the explicit `pressurePlates`
    // lists above, which are what gameplay uses. Linked plates take their
    // color back from their device when a board is loaded, so only a
    // pressure plate that drives nothing yet needs its color written down,
    // here, to survive a save.
    struct LinkColor {
        GridPosition3 cell {};
        Vec3 color {};

        bool operator==(const LinkColor&) const = default;
    };

    enum class LinkGroupKind : uint8_t {
        Device,
        Object,
    };

    // A board-local editor label for a group, keyed by kind and 8-bit RGB.
    struct LinkGroupName {
        LinkGroupKind kind = LinkGroupKind::Device;
        Vec3 color;
        std::string name;

        bool operator==(const LinkGroupName&) const = default;
    };

    static constexpr std::size_t maxLinkGroupNameBytes = 256;
    [[nodiscard]] static bool isValidLinkGroupName(std::string_view name);

    // A movable object participating in a color-linked group. Objects in the
    // same authored board with the same 8-bit editor color repeat one
    // another's successful moves when their own destination is available.
    // On the start of a hero it joins heroes of one kind instead, which then
    // take every step together.
    struct ObjectLink {
        GridPosition3 cell {};
        Vec3 color {};
        // Runtime-only namespace used when independently authored overworld
        // screens are composed. Zero is the ordinary standalone puzzle namespace;
        // it is deliberately not written to .scr files.
        uint32_t scope = 0;

        bool operator==(const ObjectLink&) const = default;
    };

    struct Portal {
        GridPosition3 cell {};
        Vec3 color {};
        uint32_t scope = 0; // Runtime screen namespace for color-based pairs.
        // Explicit pair shared across overworld screens. Zero keeps the
        // original board-local color-based pairing.
        uint32_t overworldPair = 0;

        bool operator==(const Portal&) const = default;
    };

    struct Decoration {
        struct PointLight {
            // Offset in the decoration's local space. It is scaled and
            // rotated with the mesh, so the light remains attached while the
            // decoration is transformed in the editor.
            Vec3 offset { 0.0f, 0.0f, 1.0f };
            Vec3 color { 1.0f, 0.85f, 0.65f };
            float intensity = 2.0f;
            float range = 5.0f;
            bool castsShadows = true;
            // Minimum receiver offset in world units. Shaders increase it
            // automatically on surfaces viewed at a grazing light angle.
            float shadowBias = 0.01f;
            float shadowOpacity = 1.0f;

            bool operator==(const PointLight&) const = default;
        };

        // Stable manifest model name. Board files never embed source asset
        // paths or renderer ids, so manifest reordering cannot corrupt them.
        std::string model;
        // World-space pivot. A freshly placed decoration uses the centre of
        // the supporting tile at its top surface.
        Vec3 position {};
        // Euler angles in degrees, applied X then Y then Z.
        Vec3 rotationDegrees {};
        Vec3 scale { 1.0f, 1.0f, 1.0f };
        std::optional<PointLight> pointLight;

        bool operator==(const Decoration&) const = default;
    };

    struct Lectern {
        GridPosition3 cell {};
        std::string text;

        bool operator==(const Lectern&) const = default;
    };

    // Stable manifest names, with a board-local name and editor assignment color.
    // The first entry is used by ground tiles without an explicit assignment.
    struct GroundSplat {
        std::string name;
        std::string base;
        std::string detail;
        std::string mask;
        Vec3 color { 0.25f, 0.75f, 0.35f };
        // Optional blue/alpha layers. Empty legacy entries use the default
        // autumn materials; base/detail remain the red/green layers.
        std::string texture2;
        std::string texture3;
        GroundBlendMask paintedMask {};
        // The rock of tiles this map covers that choose none themselves.
        GroundBodySet body = GroundBodySet::Classic;
        Vec3 rockColor = defaultGroundRockColor;

        [[nodiscard]] GroundRock rock() const { return { body, rockColor }; }

        bool operator==(const GroundSplat&) const = default;
    };

    // What one ground or cliff tile chooses for itself. No splat name leaves it
    // on the first map, and no rock leaves it on its map's rock.
    struct GroundPaint {
        GridPosition3 cell {};
        std::string splat;
        std::optional<GroundRock> rock {};

        bool operator==(const GroundPaint&) const = default;
    };

    // Additional authored mesh rotation for a tile. Directional tile types
    // retain their gameplay orientation; this turns a tile's visual variation.
    // Zero is represented by the absence of a record.
    struct TileRotation {
        GridPosition3 cell {};
        uint8_t quarterTurns = 0;

        bool operator==(const TileRotation&) const = default;
    };

    // Occupants and plates keep their own cells. Each side can independently
    // carry a fence at the height of the occupant, and the top a grate. A grate
    // over a cell with nothing in it is that cell's tile instead.
    struct Fence {
        GridPosition3 cell {};
        TileType tile = TileType::FenceNorth;

        // Upper/left endpoint and axis, identical from either adjacent cell.
        [[nodiscard]] constexpr std::array<int, 4> edgeKey() const
        {
            if (tile == TileType::GrateFloor) return { cell.z, cell.y, cell.x, 2 };
            return { cell.z, cell.y + (tile == TileType::FenceSouth),
                cell.x + (tile == TileType::FenceEast),
                tile == TileType::FenceWest || tile == TileType::FenceEast };
        }

        bool operator==(const Fence&) const = default;
    };

    struct Definition {
        LayerRows layers;
        std::optional<uint32_t> waterLayer;
        std::optional<CameraAngles> cameraAngles;
        // The `@zoom` record. Without one the board is framed automatically.
        std::optional<BoardZoom> zoom;
        std::optional<BoardLighting> lighting;
        // The `@waterlook` record; `waterLayer` says where the water is.
        std::optional<BoardWater> waterLook;
        // The `@weather` record. Without one the air is still and clear.
        std::optional<BoardWeather> weather;
        std::vector<Decoration> decorations;
        std::vector<PuzzleSelector> selectors;
        std::vector<Lectern> lecterns;
        std::vector<Gate> gates;
        std::vector<Rotator> rotators;
        std::vector<Piston> pistons;
        std::vector<LockPlate> lockPlates;
        std::vector<Plate> plates;
        std::vector<Elevator> elevators;
        std::vector<Minecart> minecarts;
        std::vector<ObjectLink> objectLinks;
        std::vector<Portal> portals;
        // Editor-only (see LinkColor); Puzzle::loadFromDefinition ignores it.
        std::vector<LinkColor> linkColors;
        std::vector<LinkGroupName> linkGroupNames;
        // Missing only for backwards-compatible legacy documents. Runtime
        // puzzles always resolve it to Rogue.
        std::optional<CharacterType> character;

        std::vector<GroundSplat> groundSplats;
        std::vector<GroundPaint> groundPaint;
        std::vector<TileRotation> tileRotations;
        std::vector<Fence> fences;

        // Floating unless the `@level` record says otherwise.
        LevelType levelType = LevelType::Floating;
        // What the islands under a Floating level look like, also in the
        // `@level` record. A Grounded level keeps its choice and shows none.
        IslandBiome islandBiome = IslandBiome::Woodland;
        // The `@islands` record: where the islands under a Floating level
        // stand. Written when the level is saved, by whoever saves it
        // (PuzzleEditor::bakedDocumentDefinition); a level without one has
        // no islands. Never part of a comparison: see BakedBackgroundIslands.
        BakedBackgroundIslands backgroundIslands;

        bool operator==(const Definition&) const = default;
    };

    struct MovableTile {
        TileType type = TileType::Rock;
        GridPosition3 position {};
    };

    struct PlayerStart {
        GridPosition3 position {};
        CharacterType character = CharacterType::Rogue;

        bool operator==(const PlayerStart&) const = default;
    };

    // A character exchanger to walk through: from side to side, or from top to
    // bottom when its tile is turned by a quarter (rules::leadsThroughWardrobe).
    // From the other sides it is only in the way. The authored character is copied
    // into GameState and becomes mutable there so undo, replay and saves can
    // preserve which character the wardrobe currently offers.
    struct Wardrobe {
        GridPosition3 cell {};
        CharacterType character = CharacterType::Lorekeeper;

        bool operator==(const Wardrobe&) const = default;
    };

    static Puzzle loadFromFile(const std::filesystem::path& path);
    [[nodiscard]] static Definition loadDefinitionFromFile(
        const std::filesystem::path& path, bool* hasLegacySelectorTargets = nullptr);
    static Puzzle loadFromLines(const std::vector<std::string>& lines, std::string_view sourceName);
    static Puzzle loadFromDefinition(Definition definition, std::string_view sourceName);
    static Puzzle loadFromLayers(LayerRows layers, std::string_view sourceName)
    {
        return loadFromDefinition({ .layers = std::move(layers) }, sourceName);
    }
    [[nodiscard]] static Definition parseDefinition(
        const std::vector<std::string>& lines,
        std::string_view sourceName);
    [[nodiscard]] static std::vector<std::string> serializeDefinition(
        const Definition& definition);
    // The contents of a board file with these lines.
    [[nodiscard]] static std::string fileText(const std::vector<std::string>& lines);
    // The box around everything on the board but air and water, which is what
    // the camera frames without a `@zoom` record. Empty for an empty board.
    [[nodiscard]] static std::optional<BoardZoom> automaticZoom(const Definition& definition);
    static void validateGroundSplats(const Definition& definition, std::string_view sourceName);
    // How a ground or cliff tile looks: its map, if the board has any, and the
    // rock it shows, which is its own, else its map's, else the classic one.
    struct GroundLook {
        const GroundSplat* splat = nullptr;
        GroundRock rock {};
    };
    [[nodiscard]] static GroundLook groundLookAt(
        const std::vector<GroundSplat>& splats,
        const std::vector<GroundPaint>& paint, GridPosition3 cell);
    [[nodiscard]] static const GroundSplat* groundSplatAt(
        const std::vector<GroundSplat>& splats,
        const std::vector<GroundPaint>& paint, GridPosition3 cell)
    {
        return groundLookAt(splats, paint, cell).splat;
    }
    [[nodiscard]] static GroundRock groundRockAt(
        const std::vector<GroundSplat>& splats,
        const std::vector<GroundPaint>& paint, GridPosition3 cell)
    {
        return groundLookAt(splats, paint, cell).rock;
    }
    // The tile written at a cell: Air outside the rows, and for a symbol that
    // stands for no tile.
    [[nodiscard]] static TileType authoredTile(const LayerRows& layers, GridPosition3 cell);
    [[nodiscard]] static LayerRows parseLayerRows(const std::vector<std::string>& lines, std::string_view sourceName);
    [[nodiscard]] static std::vector<std::string> serializeLayerRows(const LayerRows& layers);

    [[nodiscard]] uint32_t width() const { return width_; }
    [[nodiscard]] uint32_t height() const { return height_; }
    [[nodiscard]] uint32_t depth() const { return depth_; }
    [[nodiscard]] GridPosition3 playerStart() const { return playerStart_; }
    [[nodiscard]] CharacterType character() const { return character_; }
    [[nodiscard]] const std::vector<PlayerStart>& playerStarts() const
    {
        return playerStarts_;
    }
    [[nodiscard]] const std::vector<Wardrobe>& wardrobes() const
    {
        return wardrobes_;
    }
    [[nodiscard]] const Wardrobe* wardrobeAt(GridPosition3 cell) const;
    [[nodiscard]] const std::vector<MovableTile>& movableTiles() const { return movableTiles_; }
    // The first hero of those that `playerIndex` moves as one with, or itself.
    [[nodiscard]] std::size_t leadingStart(std::size_t playerIndex) const;
    [[nodiscard]] const std::vector<ObjectLink>& objectLinks() const
    {
        return objectLinks_;
    }
    [[nodiscard]] std::optional<Vec3> movableLinkColor(
        std::size_t movableIndex) const;
    [[nodiscard]] const std::vector<Portal>& portals() const
    {
        return portals_;
    }
    [[nodiscard]] const Portal* portalAt(GridPosition3 cell) const;
    [[nodiscard]] std::optional<GridPosition3> portalExit(
        GridPosition3 cell) const;
    struct PortalCrossing {
        GridPosition3 exit {};
        GridPosition direction {};
        int quarterTurns = 0;
    };
    // Crossing from the owning tile through its outward edge activates the
    // portal. Standing on it, entering its tile, and crossing its back do not.
    [[nodiscard]] std::optional<PortalCrossing> portalCrossing(
        GridPosition3 from,
        GridPosition direction) const;
    // What going in along `direction` becomes at the portal `tile` in `exit`.
    [[nodiscard]] static PortalCrossing crossingInto(
        GridPosition3 exit, TileType tile, GridPosition direction);
    [[nodiscard]] bool movablesAreLinked(
        std::size_t left, std::size_t right) const;
    [[nodiscard]] const std::vector<GridPosition3>& enemyStarts() const { return enemyStarts_; }
    [[nodiscard]] const std::vector<GridPosition3>& pressurePlates() const { return pressurePlates_; }
    // Every gem receiver, including receivers authored beneath a unit.
    // These are global beam-power sockets, independent of signal-source wires.
    [[nodiscard]] const std::vector<GridPosition3>& gemReceivers() const { return gemReceivers_; }
    // Calls `visit(cell)` for everything that signals the board: plates,
    // buttons and levers first, then gem receivers.
    template <typename Visitor>
    void forEachSignalCell(Visitor visit) const
    {
        for (const GridPosition3 cell : pressurePlates_) visit(cell);
        for (const GridPosition3 cell : gemReceivers_) visit(cell);
    }
    // Authored collectibles in canonical layer/row/column order, including
    // those placed beneath an initial unit. Consumption belongs to GameState.
    [[nodiscard]] const std::vector<Powerup>& powerups() const { return powerups_; }
    [[nodiscard]] const std::vector<Gate>& gates() const { return gates_; }
    [[nodiscard]] const Gate* gateAt(GridPosition3 cell) const;
    // Whether water stands beside a gate, directly or through the gates next
    // to it. Such a gate is water while it is open: see rules::liveTileAt.
    [[nodiscard]] bool gateHoldsWater(GridPosition3 cell) const;
    [[nodiscard]] const Gate* gateForPressurePlate(GridPosition3 cell) const;
    [[nodiscard]] const std::vector<Rotator>& rotators() const { return rotators_; }
    [[nodiscard]] const Rotator* rotatorAt(GridPosition3 cell) const;
    [[nodiscard]] const Rotator* rotatorForPressurePlate(GridPosition3 cell) const;
    [[nodiscard]] const std::vector<Piston>& pistons() const { return pistons_; }
    [[nodiscard]] const Piston* pistonAt(GridPosition3 cell) const;
    [[nodiscard]] const Piston* pistonForPressurePlate(GridPosition3 cell) const;
    [[nodiscard]] const std::vector<LockPlate>& lockPlates() const { return lockPlates_; }
    [[nodiscard]] const LockPlate* lockPlateAt(GridPosition3 cell) const;
    [[nodiscard]] const LockPlate* lockPlateForPressurePlate(GridPosition3 cell) const;
    [[nodiscard]] const std::vector<Elevator>& elevators() const { return elevators_; }
    // The elevator authored at `cell` (its starting cell), if any.
    [[nodiscard]] const Elevator* elevatorAt(GridPosition3 cell) const;
    [[nodiscard]] const std::vector<Minecart>& minecarts() const { return minecarts_; }
    [[nodiscard]] const std::vector<MinecartRoute>& minecartRoutes() const
    {
        return minecartRoutes_;
    }
    [[nodiscard]] const Minecart* minecartAt(GridPosition3 cell) const;
    [[nodiscard]] const Minecart* minecartForPressurePlate(GridPosition3 cell) const;
    // The color a pressure plate takes from the gate, rotator, lock plate, minecart or piston it
    // drives, in that order of precedence. Empty for unlinked plates.
    [[nodiscard]] std::optional<Vec3> pressurePlateLinkColor(GridPosition3 cell) const;
    // The plate at `cell`, whether it is uncovered or has something authored
    // on top of it. Movable units, including mirrors, leave it in tileAt().
    [[nodiscard]] std::optional<TileType> plateAt(GridPosition3 cell) const;
    // Every `@plate` record (plates authored beneath an occupant).
    [[nodiscard]] const std::vector<Plate>& coveredPlates() const { return coveredPlates_; }
    [[nodiscard]] const std::vector<Fence>& fences() const { return fences_; }
    [[nodiscard]] bool hasFenceBetween(GridPosition3 from, GridPosition3 to) const;
    // Whether a grate lies on top of a cell: it holds what is above it and lets
    // nothing through but light and roots. The cell itself is open.
    [[nodiscard]] bool hasGrate(GridPosition3 cell) const;
    [[nodiscard]] const std::vector<GridPosition3>& ends() const { return ends_; }
    [[nodiscard]] std::optional<uint32_t> waterLayer() const { return waterLayer_; }
    [[nodiscard]] std::optional<CameraAngles> cameraAngles() const { return cameraAngles_; }
    // What the camera frames: the zoom chosen by hand, or the whole board.
    [[nodiscard]] const BoardZoom& framedBox() const { return framedBox_; }
    [[nodiscard]] const std::optional<BoardLighting>& lighting() const & { return lighting_; }
    [[nodiscard]] std::optional<BoardLighting> lighting() && { return std::move(lighting_); }
    [[nodiscard]] const std::optional<BoardWater>& waterLook() const { return waterLook_; }
    [[nodiscard]] const std::optional<BoardWeather>& weather() const { return weather_; }
    [[nodiscard]] LevelType levelType() const { return levelType_; }
    [[nodiscard]] IslandBiome islandBiome() const { return islandBiome_; }
    // The islands baked for this level, none if it was never baked.
    [[nodiscard]] const std::vector<BackgroundIsland>& backgroundIslands() const
    {
        return backgroundIslands_;
    }
    [[nodiscard]] const std::vector<Decoration>& decorations() const { return decorations_; }
    [[nodiscard]] const std::vector<PuzzleSelector>& selectors() const { return selectors_; }
    [[nodiscard]] const PuzzleSelector* selectorAt(GridPosition3 cell) const;
    [[nodiscard]] const std::vector<Lectern>& lecterns() const { return lecterns_; }
    [[nodiscard]] const Lectern* lecternAt(GridPosition3 cell) const;
    [[nodiscard]] const std::vector<GroundSplat>& groundSplats() const { return groundSplats_; }
    [[nodiscard]] const std::vector<GroundPaint>& groundPaint() const { return groundPaint_; }
    [[nodiscard]] const std::vector<TileRotation>& tileRotations() const { return tileRotations_; }
    [[nodiscard]] uint32_t tileRotationQuarterTurns(GridPosition3 cell) const;
    [[nodiscard]] TileType authoredTileAt(GridPosition3 position) const;
    // The same for any cell. There is only air off the board.
    [[nodiscard]] TileType tileAt(GridPosition3 position) const;
    // Calls `visit(cell)` for every cell in authored order.
    template <typename Visitor>
    void forEachCell(Visitor visit) const
    {
        GridPosition3 cell;
        for (cell.z = 0; cell.z < static_cast<int>(depth_); ++cell.z) {
            for (cell.y = 0; cell.y < static_cast<int>(height_); ++cell.y) {
                for (cell.x = 0; cell.x < static_cast<int>(width_); ++cell.x) {
                    visit(static_cast<const GridPosition3&>(cell));
                }
            }
        }
    }
    [[nodiscard]] std::optional<TileType> supportingTileAt(GridPosition3 position) const;
    [[nodiscard]] bool inBounds(GridPosition3 position) const;
    // Bounds that include the plane units stand in on top of the highest layer.
    [[nodiscard]] bool inStandingBounds(GridPosition3 position) const;
    [[nodiscard]] bool isWalkable(GridPosition3 position) const;
    [[nodiscard]] bool isEnd(GridPosition3 position) const;

private:
    void layGrates();
    void readTiles(const Definition& definition);
    void requireRecords() const;
    void findWaterGates();
    void findMinecartRoutes();
    void finishLecterns();
    [[nodiscard]] std::size_t tileIndex(GridPosition3 cell) const
    {
        return (static_cast<std::size_t>(cell.z) * height_ + static_cast<std::size_t>(cell.y)) * width_ +
            static_cast<std::size_t>(cell.x);
    }

    uint32_t width_ = 0;
    uint32_t height_ = 0;
    uint32_t depth_ = 0;
    GridPosition3 playerStart_ {};
    CharacterType character_ = CharacterType::Rogue;
    std::vector<PlayerStart> playerStarts_;
    std::vector<Wardrobe> wardrobes_;
    std::vector<MovableTile> movableTiles_;
    std::vector<ObjectLink> objectLinks_;
    std::vector<Portal> portals_;
    std::vector<GridPosition3> enemyStarts_;
    std::vector<GridPosition3> pressurePlates_;
    std::vector<GridPosition3> gemReceivers_;
    std::vector<Powerup> powerups_;
    std::vector<Gate> gates_;
    // The cells of the gates for which gateHoldsWater is true.
    std::vector<GridPosition3> waterGates_;
    std::vector<Rotator> rotators_;
    std::vector<Piston> pistons_;
    std::vector<LockPlate> lockPlates_;
    std::vector<Elevator> elevators_;
    std::vector<Minecart> minecarts_;
    std::vector<MinecartRoute> minecartRoutes_;
    std::vector<Plate> coveredPlates_;
    std::vector<Fence> fences_;
    // By cell, or empty without any grate.
    std::vector<char> grates_;
    std::vector<GridPosition3> ends_;
    // By cell. A unit leaves the plate beneath it in the first.
    std::vector<TileType> tiles_;
    // The plate of each cell, whatever stands on it, or Air.
    std::vector<TileType> plates_;
    std::optional<uint32_t> waterLayer_;
    std::optional<CameraAngles> cameraAngles_;
    BoardZoom framedBox_;
    std::optional<BoardLighting> lighting_;
    std::optional<BoardWater> waterLook_;
    std::optional<BoardWeather> weather_;
    LevelType levelType_ = LevelType::Floating;
    IslandBiome islandBiome_ = IslandBiome::Woodland;
    std::vector<BackgroundIsland> backgroundIslands_;
    std::vector<Decoration> decorations_;
    std::vector<PuzzleSelector> selectors_;
    std::vector<Lectern> lecterns_;
    std::vector<GroundSplat> groundSplats_;
    std::vector<GroundPaint> groundPaint_;
    std::vector<TileRotation> tileRotations_;
};

} // namespace sokoban
