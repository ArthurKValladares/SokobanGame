#pragma once

#include "engine/AssetManifest.hpp"
#include "engine/BoardResize.hpp"
#include "engine/GameplayPresentation.hpp"
#include "engine/Puzzle.hpp"
#include "engine/PuzzleEditor.hpp"
#include "engine/PresentationSettings.hpp"
#include "engine/PuzzleSelectorState.hpp"
#include "engine/render/RenderTypes.hpp"

#include <cstdint>
#include <optional>
#include <functional>
#include <span>

namespace sokoban {

class AnimationCatalog;
class GroundGeometryCache;
class MoodLibrary;

enum class DecorationPickFilter : uint8_t { None, All, Mesh, Tile };

// How a tile type looks: footprint, height, colour, model, rotation and scale.
//
// The single definition of that, shared by the editor and the thumbnail bake.
// It exists because the bake originally re-derived these rules and quietly got
// them wrong - conveyors lost their rotation and their height, so all four
// baked identically and squashed. Anything that needs to draw a lone tile
// should come through here rather than restating the branches.
//
// Callers own placement: `baseElevation` is set from the cell, and preview or
// pick-only flags are theirs to apply afterwards.
[[nodiscard]] RenderFrameData::Tile tileVisual(
    TileType tile,
    GridPosition3 cell,
    const AssetManifest& manifest,
    const PresentationSettings& settings);

// Gives a frame the background its level stands in, once its lighting is
// set. A Grounded level's frame draws no sky and nothing that belongs to
// one, and clears to the flat colour its level is meant to cover. A
// Floating level's frame takes the level's baked islands, or stands them on
// the world's grid when it is given none to take: a composed overworld.
// Either way they are the islands of the level's biome.
void applyLevelBackground(
    RenderFrameData& frame,
    LevelType type,
    IslandBiome biome,
    std::optional<std::span<const BackgroundIsland>> bakedIslands,
    const AssetManifest& manifest);

class RenderFrameBuilder {
public:
    using GroundMaskPreview = sokoban::GroundMaskPreview;
    struct GameplayInput {
        struct GroundSplatRegion {
            uint32_t screenId = 0;
            GridPosition origin {};
            uint32_t width = 0;
            uint32_t height = 0;
            const Puzzle::Definition* definition = nullptr;

            [[nodiscard]] bool contains(GridPosition3 cell) const
            {
                return inRectangle(cell, origin, width, height);
            }
        };

        const AssetManifest& manifest;
        const Puzzle& puzzle;
        const GameState& state;
        EntityId activeHeroController = invalidEntityId;
        bool moving = false;
        // The world as it will stand once everything in flight has committed.
        //
        // This used to be "the" active action's `before` and `after` read as
        // whole states, which was fine while exactly one action existed and
        // `before` was simply the live state. Now that the active action is
        // merely the oldest of several, its `after` describes a world that
        // never existed - it is a snapshot taken when that action started, with
        // no knowledge of what the others are doing. Projecting the live state
        // through every in-flight delta is the honest version of the same idea.
        const GameState& projectedState;
        const GameplayPresentation& presentation;
        const PresentationSettings& settings;
        // Ambient life is no part of the game's state: the motes in the air
        // today. The frames the player watches ask for it, and get it if the
        // session's switch is on. Nothing else does, so a preview stays
        // still and a test that counts an effect's particles counts only
        // those.
        bool ambientLife = false;
        const AnimationCatalog* animations = nullptr;
        float conveyorBeltScrollOffset = 0.0f;
        // A composed overworld takes its lighting and the look of its water
        // from the active component.
        std::optional<BoardLighting> overworldLighting;
        std::optional<BoardWater> overworldWaterLook;
        // Likewise its weather, and how much of it blows while the view moves
        // from one screen to the next. Used with worldGridBackgroundIslands,
        // where the composed board has no weather of its own.
        std::optional<BoardWeather> overworldWeather;
        float overworldWeatherStrength = 1.0f;
        // And its level type. A composed overworld is also too wide to bake
        // islands for from one camera, so its frames stand them on the
        // world's grid instead of reading the board's own.
        std::optional<LevelType> overworldLevelType;
        std::optional<IslandBiome> overworldIslandBiome;
        bool worldGridBackgroundIslands = false;
        std::optional<float> cameraPitchDegrees;
        std::optional<float> cameraYawDegrees;
        // Optional authored viewport. Composed overworlds provide the current
        // screen extent and a sub-cell offset while crossing a seam.
        std::optional<RenderFrameData::CameraExtent> cameraExtent;
        std::optional<RenderFrameData::CameraExtent>
            cameraExtentTransitionTarget;
        float cameraExtentTransitionProgress = 0.0f;
        Vec2 cameraOffset {};
        // Optional composed-world render eligibility. Cells outside the
        // active (or transitioning source/destination) neighborhood are not
        // emitted into the frame at all.
        std::function<bool(GridPosition3)> visibleCell;
        std::span<const GroundSplatRegion> groundSplatRegions;
        // Selects this puzzle's ground splat map. Unset falls back to the
        // shared map, which is also what draft playback outside a campaign
        // gets.
        std::optional<PuzzleId> puzzleId;
        // Numbered fallback masks belong to the shipped campaign.
        // Other campaigns can use the same puzzle IDs.
        bool useNumberedGroundMaps = true;
        std::function<PuzzleSelectorViewState(PuzzleId)> selectorState;
        std::function<std::optional<PuzzleSelectorViewState>(const Puzzle::PuzzleSelector&)> selectorInstanceState;
        // Live callers cache the owning rules result across presentation frames.
        bool cachedActivationPreviews = false;
        const rules::MirrorActivationPreview* activationPreview = nullptr;
        const rules::MirrorActivationPreview* projectedActivationPreview = nullptr;
        std::span<const rules::MirrorBeamSegment> invalidMirrorBeams;
        std::span<const rules::MirrorBeamSegment> projectedInvalidMirrorBeams;
        std::span<const rules::MirrorEntityPreview> invalidMirrorEntities;
        std::span<const rules::MirrorEntityPreview> projectedInvalidMirrorEntities;
        GroundGeometryCache* groundGeometryCache = nullptr;
        const MoodLibrary* moodLibrary = nullptr;
    };

    struct EditorInput {
        struct LinkColorPreview {
            enum class Kind : uint8_t { Device, Object, Portal };
            Kind kind;
            Vec3 original;
            Vec3 color;
            uint32_t portalScope = 0;
            uint32_t overworldPortalPair = 0;
            std::optional<OverworldScreenId> overworldPortalScreen {};
        };

        struct OverworldNeighbor {
            OverworldScreenId screen = 0;
            GridPosition origin {};
            uint32_t width = 0;
            uint32_t height = 0;
            const Puzzle::Definition* definition = nullptr;

            [[nodiscard]] bool contains(GridPosition3 cell) const
            {
                return inRectangle(cell, origin, width, height);
            }
        };

        struct ElevatorRoutePreview {
            GridPosition3 cell;
            std::span<const int> levels;
        };

        const AssetManifest& manifest;
        const PuzzleEditor& editor;
        const PresentationSettings& settings;
        // As for GameplayInput: the editors the player and the developer
        // watch ask for ambient life, so a board looks the same there as in
        // play.
        bool ambientLife = false;
        const AnimationCatalog* animations = nullptr;
        bool showDebugView = false;
        std::optional<GridPosition3> hoverCell;
        std::optional<std::size_t> hoverDecoration;
        bool deleting = false;
        bool selectingMoveSource = false;
        bool allowBoardExpansion = true;
        std::optional<TileType> editorPreviewTile;
        float worldAnimationTimeSeconds = 0.0f;
        float animationTransitionTimeSeconds = 0.0f;
        float conveyorBeltScrollOffset = 0.0f;
        // The saved puzzle this document belongs to, if any. Set so the
        // editor previews (and paints on) that puzzle's own splat map rather
        // than the shared fallback; unset for scratch documents.
        std::optional<PuzzleId> puzzleId;
        std::optional<OverworldScreenId> overworldScreen;
        // The islands the puzzle being edited would be saved with, when the
        // caller keeps them up to date as it changes. Without them the
        // frame shows the ones the document was last saved with.
        std::optional<std::span<const BackgroundIsland>> backgroundIslands;
        bool useNumberedGroundMaps = true;
        // Optional read-only context around the actively edited overworld
        // screen. Origins are relative to the active screen's local origin.
        std::span<const OverworldNeighbor> overworldNeighbors;
        std::function<PuzzleSelectorViewState(PuzzleId)> selectorState;
        GroundGeometryCache* groundGeometryCache = nullptr;
        // Shows the board's present bounds and these new ones together, while
        // the document stays as it is for undo and cancellation.
        std::optional<BoardResize> resizePreview;
        bool isolateActiveLayer = false;
        std::optional<LinkColorPreview> linkColorPreview;
        // Native overworld targets may have no tile faces at all.
        bool allowOverworldScreenExpansion = false;
        bool previewOverworldSelector = false;
        bool pickOverworldPortals = false;
        bool pickOverworldSelectors = false;
        // The Maker resolves decoration surfaces across neighboring screens.
        // An empty override also suppresses placement while using its eraser.
        std::optional<std::span<const Puzzle::Decoration>> decorationPreviews;
        // A palette being adjusted before the user applies it to the board.
        std::optional<BoardLighting> lightingPreview;
        // Likewise the water, while its sliders are held.
        std::optional<BoardWater> waterLookPreview;
        std::optional<BoardWeather> weatherPreview;
        const MoodLibrary* moodLibrary = nullptr;
        std::span<const GroundMaskPreview> groundMaskPreviews {};
        DecorationPickFilter decorationPickFilter = DecorationPickFilter::All;
        std::optional<ElevatorRoutePreview> elevatorRoutePreview {};
    };

    // The camera extent that frames a board at `zoom`.
    [[nodiscard]] static RenderFrameData::CameraExtent cameraExtent(const BoardZoom& zoom);
    [[nodiscard]] static RenderFrameData buildGameplay(const GameplayInput& input);
    [[nodiscard]] static RenderFrameData buildGameplay(
        const GameplayInput& input,
        FrameArena& arena);
    [[nodiscard]] static RenderFrameData buildEditor(const EditorInput& input);
    [[nodiscard]] static RenderFrameData buildEditor(
        const EditorInput& input,
        FrameArena& arena);
};

} // namespace sokoban
