#include "BeamPower.hpp"
#include "ScopedTestDirectory.hpp"
#include "TestHarness.hpp"

#include "engine/GraphicsPresets.hpp"
#include "engine/ActionFeedbackEffects.hpp"
#include "engine/AnimationCatalog.hpp"
#include "engine/BeamEffects.hpp"
#include "engine/SourceWatcher.hpp"
#include "engine/TaskSystem.hpp"
#include "engine/TurretParticleEffect.hpp"
#include "engine/render/BackgroundIslands.hpp"
#include "engine/render/GltfMesh.hpp"
#include "engine/FrameArray.hpp"
#include "engine/TileTypes.hpp"
#include "engine/render/IsoScenePreparer.hpp"
#include "engine/render/WeatherLook.hpp"
#include "engine/render/GroundChunkGeometry.hpp"
#include "engine/render/ProcessedGroundArtifact.hpp"
#include "engine/render/AnimationController.hpp"
#include "engine/AssetManifest.hpp"
#include "engine/GameplayLoop.hpp"
#include "engine/RenderFrameBuilder.hpp"
#include "engine/OverworldView.hpp"
#include "engine/Profiler.hpp"
#include "engine/TurretRayTrace.hpp"
#include "engine/AnimationPreviewScene.hpp"
#include "engine/PuzzleEditor.hpp"
#include "engine/InputRouter.hpp"
#include "engine/render/RenderAssetRequirements.hpp"
#include "engine/DemoList.hpp"
#include "engine/DemoOpinions.hpp"
#include "engine/ui/DemoScreen.hpp"
#include "engine/ui/FontAtlas.hpp"
#include "engine/ui/TitleScreen.hpp"
#include "engine/ui/OptionsMenu.hpp"
#include "engine/ui/InputPrompts.hpp"
#include "engine/ui/SelectorPrompt.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <iostream>
#include <limits>
#include <memory>
#include <new>
#include <span>
#include <string>
#include <vector>

namespace allocationTracking {

struct Header {
    void* base = nullptr;
};

std::atomic_bool measuring = false;
std::atomic_uint64_t allocationCount = 0;
std::atomic_uint64_t allocatedBytes = 0;

void* allocate(std::size_t size, std::size_t alignment)
{
    const std::size_t storedSize = std::max(size, std::size_t { 1 });
    if (storedSize > std::numeric_limits<std::size_t>::max() -
            sizeof(Header) - alignment) {
        throw std::bad_alloc();
    }
    void* const base = std::malloc(
        storedSize + sizeof(Header) + alignment - 1);
    if (!base) {
        throw std::bad_alloc();
    }
    const std::uintptr_t first = reinterpret_cast<std::uintptr_t>(base) +
        sizeof(Header);
    const std::uintptr_t aligned =
        (first + alignment - 1) & ~(alignment - 1);
    auto* const header = reinterpret_cast<Header*>(aligned) - 1;
    header->base = base;
    if (measuring.load(std::memory_order_relaxed)) {
        allocationCount.fetch_add(1, std::memory_order_relaxed);
        allocatedBytes.fetch_add(size, std::memory_order_relaxed);
    }
    return reinterpret_cast<void*>(aligned);
}

void deallocate(void* pointer) noexcept
{
    if (!pointer) {
        return;
    }
    const auto* const header =
        reinterpret_cast<const Header*>(pointer) - 1;
    std::free(header->base);
}

struct Sample {
    uint64_t allocations = 0;
    uint64_t bytes = 0;
};

template <typename Function>
Sample measure(Function&& function)
{
    allocationCount.store(0, std::memory_order_relaxed);
    allocatedBytes.store(0, std::memory_order_relaxed);
    measuring.store(true, std::memory_order_release);
    try {
        function();
    } catch (...) {
        measuring.store(false, std::memory_order_release);
        throw;
    }
    measuring.store(false, std::memory_order_release);
    return {
        .allocations = allocationCount.load(std::memory_order_relaxed),
        .bytes = allocatedBytes.load(std::memory_order_relaxed),
    };
}

} // namespace allocationTracking

void* operator new(std::size_t size)
{
    return allocationTracking::allocate(size, alignof(std::max_align_t));
}

void* operator new[](std::size_t size)
{
    return allocationTracking::allocate(size, alignof(std::max_align_t));
}

void* operator new(std::size_t size, std::align_val_t alignment)
{
    return allocationTracking::allocate(
        size, static_cast<std::size_t>(alignment));
}

void* operator new[](std::size_t size, std::align_val_t alignment)
{
    return allocationTracking::allocate(
        size, static_cast<std::size_t>(alignment));
}

// The nothrow forms are replaced too. A standard library may allocate with
// them (libstdc++'s stable_sort temporary buffer does) and release through
// the ordinary operator delete above. Under a sanitizer the default nothrow
// forms do not forward to the replacements, so leaving them out pairs the
// sanitizer's allocation with this file's header-reading deallocation.
namespace allocationTracking {

void* allocateOrNull(std::size_t size, std::size_t alignment) noexcept
{
    try {
        return allocate(size, alignment);
    } catch (...) {
        return nullptr;
    }
}

} // namespace allocationTracking

void* operator new(std::size_t size, const std::nothrow_t&) noexcept
{
    return allocationTracking::allocateOrNull(
        size, alignof(std::max_align_t));
}

void* operator new[](std::size_t size, const std::nothrow_t&) noexcept
{
    return allocationTracking::allocateOrNull(
        size, alignof(std::max_align_t));
}

void* operator new(
    std::size_t size,
    std::align_val_t alignment,
    const std::nothrow_t&) noexcept
{
    return allocationTracking::allocateOrNull(
        size, static_cast<std::size_t>(alignment));
}

void* operator new[](
    std::size_t size,
    std::align_val_t alignment,
    const std::nothrow_t&) noexcept
{
    return allocationTracking::allocateOrNull(
        size, static_cast<std::size_t>(alignment));
}

void operator delete(void* pointer, const std::nothrow_t&) noexcept
{
    allocationTracking::deallocate(pointer);
}

void operator delete[](void* pointer, const std::nothrow_t&) noexcept
{
    allocationTracking::deallocate(pointer);
}

void operator delete(
    void* pointer,
    std::align_val_t,
    const std::nothrow_t&) noexcept
{
    allocationTracking::deallocate(pointer);
}

void operator delete[](
    void* pointer,
    std::align_val_t,
    const std::nothrow_t&) noexcept
{
    allocationTracking::deallocate(pointer);
}

void operator delete(void* pointer) noexcept
{
    allocationTracking::deallocate(pointer);
}

void operator delete[](void* pointer) noexcept
{
    allocationTracking::deallocate(pointer);
}

void operator delete(void* pointer, std::size_t) noexcept
{
    allocationTracking::deallocate(pointer);
}

void operator delete[](void* pointer, std::size_t) noexcept
{
    allocationTracking::deallocate(pointer);
}

void operator delete(void* pointer, std::align_val_t) noexcept
{
    allocationTracking::deallocate(pointer);
}

void operator delete[](void* pointer, std::align_val_t) noexcept
{
    allocationTracking::deallocate(pointer);
}

void operator delete(void* pointer, std::size_t, std::align_val_t) noexcept
{
    allocationTracking::deallocate(pointer);
}

void operator delete[](
    void* pointer,
    std::size_t,
    std::align_val_t) noexcept
{
    allocationTracking::deallocate(pointer);
}

namespace {

[[nodiscard]] bool sameAllocations(
    allocationTracking::Sample actual, allocationTracking::Sample expected)
{
    return actual.allocations == expected.allocations && actual.bytes == expected.bytes;
}

struct NoContainerBookkeeping {
    void operator()() const {}
};

// MSVC checked iterators allocate bookkeeping even for empty vectors and
// small strings. Compare against independent, payload-free container
// operations, rather than excluding allocation sizes or learning a budget
// from the production operation. On unchecked standard libraries these
// baselines are zero. Every unlisted path still requires exactly zero.
template <typename Function, typename Bookkeeping = NoContainerBookkeeping>
void checkNoFrameAllocations(
    const char* name, Function&& function, Bookkeeping&& bookkeeping = {})
{
    for (int index = 0; index < 8; ++index) {
        function();
    }
    const auto expected = allocationTracking::measure([&] {
        for (int index = 0; index < 64; ++index) {
            bookkeeping();
        }
    });
    const auto sample = allocationTracking::measure([&] {
        for (int index = 0; index < 64; ++index) {
            function();
        }
    });
    std::cout << name << " count=" << sample.allocations
              << " bytes=" << sample.bytes
              << " bookkeeping_count=" << expected.allocations
              << " bookkeeping_bytes=" << expected.bytes << '\n';
    CHECK_MESSAGE(sameAllocations(sample, expected), name);
}

void testAllocationContractDetectsPayloads()
{
    const auto emptyVector = [] { std::vector<int> values; };
    const auto baseline = allocationTracking::measure(emptyVector);
    for (const std::size_t bytes : { std::size_t { 16 }, std::size_t { 256 } }) {
        const auto withPayload = allocationTracking::measure([&] {
            emptyVector();
            // Call the replacement directly so allocation elision cannot
            // remove this control. Sixteen bytes also matches MSVC's usual
            // proxy size; it must still fail the exact comparison.
            void* const payload = ::operator new(bytes);
            ::operator delete(payload);
        });
        CHECK(withPayload.allocations == baseline.allocations + 1);
        CHECK(withPayload.bytes == baseline.bytes + bytes);
        CHECK(!sameAllocations(withPayload, baseline));
    }

    const auto vectorPayload = allocationTracking::measure([] {
        std::vector<int> values;
        values.reserve(4);
    });
    CHECK(vectorPayload.allocations > baseline.allocations);
    CHECK(vectorPayload.bytes >= baseline.bytes + 4 * sizeof(int));
    CHECK(!sameAllocations(vectorPayload, baseline));
}

void testLazyAndArenaFrameArrayAllocations()
{
    using namespace sokoban;
    FrameArena arena("lazy arrays", arenaBytesFor<int>(4));
    checkNoFrameAllocations("empty_and_arena_frame_arrays", [&] {
        FrameArray<int> empty;
        empty.reserve(0);
        empty.clear();
        CHECK(empty.erase(empty.begin(), empty.end()) == empty.end());
        auto copied = empty.clone();
        auto moved = std::move(copied);
        empty = moved;
        CHECK(std::ranges::empty(empty));
        CHECK(std::ranges::equal(empty, moved));

        arena.reset();
        FrameArray<int> arenaValues(arena, 4);
        auto emptyEscape = arenaValues.clone();
        auto movedArena = std::move(arenaValues);
        CHECK(movedArena.push_back(1));
        CHECK(movedArena.push_back(2));
        CHECK(movedArena.erase(movedArena.begin(), movedArena.begin()) == movedArena.begin());
        CHECK(emptyEscape.empty());
        CHECK(!emptyEscape.arenaBacked());
        CHECK(!arena.exhausted());
    });
}

void testPaintedGroundMaskFrameStorage()
{
    using namespace sokoban;
    const auto makeMask = [](std::byte red) {
        return GroundBlendMask::fromImage({
            .width = 1, .height = 1,
            .rgba = { red, std::byte{}, std::byte{}, std::byte{255} },
        });
    };
    const auto first = makeMask(std::byte{12});
    const auto second = makeMask(std::byte{24});
    FrameArena arena("painted ground", renderFrameArenaBytes());
    checkNoFrameAllocations("painted_ground_masks", [&] {
        arena.reset();
        RenderFrameData frame(arena);
        CHECK(frame.registerPaintedGroundMask({}) == 0);
        CHECK(frame.registerPaintedGroundMask(first) == 1);
        CHECK(frame.registerPaintedGroundMask(second) == 2);
        CHECK(frame.registerPaintedGroundMask(first) == 1);
        CHECK(frame.paintedGroundMasks().size() == 2);
    });

    RenderFrameData retained;
    std::weak_ptr<const RenderTexture> descriptor;
    {
        arena.reset();
        RenderFrameData frame(arena);
        for (std::size_t i = 0; i <= RenderFrameData::groundSplatRegionCapacity; ++i) {
            CHECK(frame.registerPaintedGroundMask(makeMask(static_cast<std::byte>(i))) == i + 1);
        }
        auto& last = frame.paintedGroundMasks().back();
        last.texture = std::make_shared<RenderTexture>(RenderTexture{7});
        descriptor = last.texture;
        retained = frame;
        last.texture.reset();
    }
    arena.reset();
    CHECK(!descriptor.expired());
    CHECK(retained.paintedGroundMasks().size() == RenderFrameData::groundSplatRegionCapacity + 1);
    const auto& last = retained.paintedGroundMasks().back();
    CHECK(last.mask.image().rgba[0] == static_cast<std::byte>(RenderFrameData::groundSplatRegionCapacity));
    CHECK(last.texture && *last.texture == RenderTexture{7});
    retained = {};
    CHECK(descriptor.expired());
}

void emptyGameplayResultBookkeeping(int readyPolls)
{
    sokoban::GameplayLoop::UpdateResult result;
    for (int poll = 0; poll < readyPolls; ++poll) {
        std::vector<sokoban::GameplaySession::TurretShotEvent> shots;
        std::vector<sokoban::GameplaySoundEvent> sounds;
    }
}

void testGameplayFrameAllocations()
{
    using namespace sokoban;
    const auto manifest = AssetManifest::loadFromFile(
        std::filesystem::path(SOKOBAN_TEST_ASSET_DIR) / "manifest.json");
    // A valid mirror preview exercises cached rules data and interpolated beams.
    const Puzzle puzzle = Puzzle::loadFromLayers({
        { ".....", ".....", ".....", ".....", "....." },
        { "     ", "     ", "     ", "C 1  ", "     " },
    }, "allocation fixture");
    GameplaySession session;
    session.reset(puzzle);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    PresentationSettings settings;
    FrameArena arena("test render", renderFrameArenaBytes());
    CHECK(session.activationPreview(puzzle).has_value());
    const auto draw = [&] {
        arena.reset();
        const auto& preview = session.activationPreview(puzzle);
        const auto& endPreview = session.activationPreview(puzzle, true);
        const auto frame = RenderFrameBuilder::buildGameplay({
            .manifest = manifest,
            .puzzle = puzzle,
            .state = session.state(),
            .moving = session.moving(),
            .projectedState = session.projectedStateView(),
            .presentation = presentation,
            .settings = settings,
            .puzzleId = PuzzleId { 0 },
            .cachedActivationPreviews = true,
            .activationPreview = preview ? &*preview : nullptr,
            .projectedActivationPreview = endPreview ? &*endPreview : nullptr,
            .invalidMirrorBeams = session.invalidMirrorBeams(puzzle),
            .projectedInvalidMirrorBeams = session.invalidMirrorBeams(puzzle, true),
            .invalidMirrorEntities = session.invalidMirrorPreview(puzzle).entities,
            .projectedInvalidMirrorEntities = session.invalidMirrorPreview(puzzle, true).entities,
        }, arena);
        CHECK(frame.tiles.arenaBacked());
        CHECK(!arena.exhausted());
    };
    checkNoFrameAllocations("gameplay_render", draw);
    // A draft from before the selector and numbered mask renames.
    const auto island = Puzzle::loadFromDefinition({
        .layers = { { " ... ", ".....", " ... " }, { "  C  ", "     ", "     " } },
        .waterLayer = 0,
        .decorations = { { .model = "ScreenSelectorAPlayable", .position = { 1, 1, 1 } } },
        .groundSplats = { { .name = "Ground", .base = "GroundGrass", .detail = "GroundRock",
            .mask = "GroundSplatMap0_0", .body = GroundBodySet::Ledges } },
    }, "painted island");
    GameplaySession islandSession;
    islandSession.reset(island);
    GameplayPresentation islandPresentation;
    islandPresentation.resetEntities(islandSession.state());
    const auto selectorModel = manifest.modelIdByName("PuzzleSelectorAPlayable");
    const auto islandMask = manifest.textureIdByName("GroundSplatMapPuzzle0");
    checkNoFrameAllocations("painted_island_with_water_and_motes", [&] {
        arena.reset();
        islandPresentation.advanceClocks(0.016f, false);
        const auto frame = RenderFrameBuilder::buildGameplay({
            .manifest = manifest, .puzzle = island, .state = islandSession.state(),
            .projectedState = islandSession.state(), .presentation = islandPresentation,
            .settings = settings, .ambientLife = true, .cachedActivationPreviews = true,
        }, arena);
        CHECK(std::ranges::any_of(frame.tiles, [&](const auto& tile) {
            return tile.groundBody && tile.groundSplat && tile.groundSplat->splatMap == islandMask;
        }));
        CHECK(std::ranges::find(frame.tiles, selectorModel, &RenderFrameData::Tile::model) != frame.tiles.end());
        CHECK(!frame.waterSurfaces.empty());
        CHECK(!frame.particles.empty());
        CHECK(!arena.exhausted());
    });
    checkNoFrameAllocations("idle_gameplay_update", [&] {
        (void)GameplayLoop::update(puzzle, session, presentation, {}, 0.0001f, false);
    }, [] { emptyGameplayResultBookkeeping(1); });

    session.queueMove(MoveDirection::Down);
    (void)GameplayLoop::update(puzzle, session, presentation, {}, 0.0001f, false);
    CHECK(session.moving());
    checkNoFrameAllocations("prompts_of_a_moving_board", [&] {
        (void)session.nextHero();
        (void)session.offersActivate(puzzle);
    });
    checkNoFrameAllocations("moving_gameplay_update", [&] {
        (void)GameplayLoop::update(puzzle, session, presentation, {}, 0.0001f, false);
        (void)session.projectedStateView();
        (void)session.activationPreview(puzzle);
        (void)session.activationPreview(puzzle, true);
    }, [] { emptyGameplayResultBookkeeping(2); });
    checkNoFrameAllocations("moving_gameplay_render", draw);
    checkNoFrameAllocations("held_move_update", [&] {
        GameplayLoop::InputFrame input;
        input.down.down = true;
        (void)GameplayLoop::update(puzzle, session, presentation, input, 0.0001f, false);
    }, [] { emptyGameplayResultBookkeeping(2); });

    GameplaySession walled;
    walled.reset(puzzle);
    GameplayPresentation walledPresentation;
    walledPresentation.resetEntities(walled.state());
    checkNoFrameAllocations("held_against_an_edge_update", [&] {
        GameplayLoop::InputFrame input;
        input.left.down = true;
        (void)GameplayLoop::update(puzzle, walled, walledPresentation, input, 0.05f, false);
    }, [] { emptyGameplayResultBookkeeping(1); });
    // The first presses may still move something; by now nothing can.
    CHECK(!walled.moving());

    // Whether something falls takes a trace of the light and a look at who is
    // protected. It is asked once for each state and not in every frame.
    const std::string lit = std::string("C ") + tileTypeToChar(TileType::BeamEmitterPinkEast) + " R ";
    const Puzzle lamps = loadWithBeamPower({ .layers = { { "......" }, { lit } } }, "light allocation fixture");
    GameplaySession lampSession;
    lampSession.reset(lamps);
    GameplayPresentation lampPresentation;
    lampPresentation.resetEntities(lampSession.state());
    checkNoFrameAllocations("idle_update_in_pink_light", [&] {
        (void)GameplayLoop::update(lamps, lampSession, lampPresentation, {}, 0.05f, false);
    }, [] { emptyGameplayResultBookkeeping(1); });

    const auto previewModel = manifest.playerModel();
    checkNoFrameAllocations("animation_preview_scene", [&] {
        arena.reset();
        const auto frame = animationPreviewScene::build(previewModel, manifest, settings, &arena);
        CHECK(frame.tiles.arenaBacked());
    });

    std::vector<std::vector<std::string>> upLayers { { "....." }, { "C    " }, { "     " }, { "     " } };
    upLayers[1][0][2] = tileTypeToChar(TileType::MagicMirrorUpWest);
    upLayers[2][0][2] = tileTypeToChar(TileType::GrateFloor);
    const Puzzle upward = Puzzle::loadFromLayers(upLayers, "vertical mirror allocation fixture");
    GameplaySession upwardSession;
    upwardSession.reset(upward);
    GameplayPresentation upwardPresentation;
    upwardPresentation.resetEntities(upwardSession.state());
    const auto& upwardPreview = upwardSession.activationPreview(upward);
    CHECK(upwardPreview.has_value());
    checkNoFrameAllocations("vertical_mirror_render", [&] {
        arena.reset();
        const auto frame = RenderFrameBuilder::buildGameplay({
            .manifest = manifest, .puzzle = upward, .state = upwardSession.state(),
            .projectedState = upwardSession.projectedStateView(),
            .presentation = upwardPresentation, .settings = settings,
            .cachedActivationPreviews = true,
            .activationPreview = upwardPreview ? &*upwardPreview : nullptr,
        }, arena);
        CHECK(!frame.isoFaces.empty());
        CHECK(!arena.exhausted());
    });

    const Puzzle conflict = Puzzle::loadFromLayers({
        { ".....", ".....", ".....", ".....", "....." },
        { "     ", "     ", "R 3  ", "     ", "  C  " },
    }, "invalid mirror allocation fixture");
    GameplaySession conflictSession;
    conflictSession.reset(conflict);
    GameplayPresentation conflictPresentation;
    conflictPresentation.resetEntities(conflictSession.state());
    CHECK(!conflictSession.invalidMirrorBeams(conflict).empty());
    checkNoFrameAllocations("invalid_mirror_render", [&] {
        arena.reset();
        const auto frame = RenderFrameBuilder::buildGameplay({
            .manifest = manifest, .puzzle = conflict, .state = conflictSession.state(),
            .projectedState = conflictSession.projectedStateView(),
            .presentation = conflictPresentation, .settings = settings,
            .cachedActivationPreviews = true,
            .invalidMirrorBeams = conflictSession.invalidMirrorBeams(conflict),
            .invalidMirrorEntities = conflictSession.invalidMirrorPreview(conflict).entities,
        }, arena);
        CHECK(!frame.isoFaces.empty());
        CHECK(!arena.exhausted());
    });
}

void testClericGameplayFrameAllocations()
{
    using namespace sokoban;
    const auto manifest = AssetManifest::loadFromFile(
        std::filesystem::path(SOKOBAN_TEST_ASSET_DIR) / "manifest.json");
    const auto puzzle = Puzzle::loadFromDefinition({
        .layers = { { "...." }, { "e KC" } },
        .character = CharacterType::Cleric,
    }, "cleric allocation fixture");
    const auto state = rules::initialState(puzzle);
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    const PresentationSettings settings;
    const RenderFrameBuilder::GameplayInput input {
        .manifest = manifest,
        .puzzle = puzzle,
        .state = state,
        .projectedState = state,
        .presentation = presentation,
        .settings = settings,
        .cachedActivationPreviews = true,
    };
    const auto heap = RenderFrameBuilder::buildGameplay(input);
    CHECK(!heap.tiles.arenaBacked());
    CHECK(!heap.particles.empty());

    FrameArena arena("cleric gameplay", renderFrameArenaBytes());
    checkNoFrameAllocations("cleric_gameplay_render", [&] {
        arena.reset();
        const auto frame = RenderFrameBuilder::buildGameplay(input, arena);
        CHECK(frame.tiles.arenaBacked());
        CHECK(!arena.exhausted());
        CHECK(std::ranges::equal(frame.tiles, heap.tiles));
        CHECK(std::ranges::equal(frame.particles, heap.particles, [](const auto& a, const auto& b) {
            return a.position == b.position && a.size == b.size && a.color == b.color &&
                a.texture == b.texture && a.emissiveStrength == b.emissiveStrength;
        }));
    });
}

void testBardGameplayFrameAllocations()
{
    using namespace sokoban;
    const auto manifest = AssetManifest::loadFromFile(
        std::filesystem::path(SOKOBAN_TEST_ASSET_DIR) / "manifest.json");
    const auto puzzle = Puzzle::loadFromDefinition({
        .layers = { { "....." }, { "RB N " }, { "I    " } },
        .character = CharacterType::Bard,
    }, "bard allocation fixture");
    const auto catalog = AnimationCatalog::loadFromFile(
        std::filesystem::path(SOKOBAN_TEST_ASSET_DIR) / "animation_catalog.json", manifest);
    const auto state = rules::initialState(puzzle);
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    const PresentationSettings settings;
    const RenderFrameBuilder::GameplayInput input {
        .manifest = manifest,
        .puzzle = puzzle,
        .state = state,
        .projectedState = state,
        .presentation = presentation,
        .settings = settings,
        .animations = &catalog,
        .cachedActivationPreviews = true,
    };
    FrameArena arena("bard gameplay", renderFrameArenaBytes());
    checkNoFrameAllocations("bard_gameplay_render", [&] {
        arena.reset();
        const auto frame = RenderFrameBuilder::buildGameplay(input, arena);
        CHECK(!arena.exhausted());
        CHECK(std::ranges::count(frame.isoFaces, RenderSurfaceEffect::SongCarpet,
            &RenderFrameData::IsoFace::effect) == 1);
        CHECK(std::ranges::count(frame.tiles, catalog.animation(AnimationUse::SongDance),
            &RenderFrameData::Tile::animation) == 2);
        presentation.followPlayedHero(state.players[0].controller, 0.016f);
        presentation.advanceClocks(0.016f, false);
    });
}

void testDualSceneFrameAllocations()
{
    using namespace sokoban;
    const auto manifest = AssetManifest::loadFromFile(
        std::filesystem::path(SOKOBAN_TEST_ASSET_DIR) / "manifest.json");
    const auto puzzle = Puzzle::loadFromLayers({ { "....." }, { "C 1  " } }, "preview fixture");
    GameplaySession session;
    session.reset(puzzle);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    FrameArena arena("main and preview", 2 * renderFrameArenaBytes());
    IsoScenePreparer mainPreparer;
    IsoScenePreparer previewPreparer;
    PreparedRenderScene mainScene;
    PreparedRenderScene previewScene;
    RenderAssetRequirements mainRequirements;
    RenderAssetRequirements previewRequirements;
    TaskSystem tasks(2);
    checkNoFrameAllocations("main_and_selector_preview", [&] {
        arena.reset();
        const auto& activation = session.activationPreview(puzzle);
        const auto build = [&] {
            return RenderFrameBuilder::buildGameplay({
                .manifest = manifest, .puzzle = puzzle, .state = session.state(),
                .projectedState = session.projectedStateView(), .presentation = presentation,
                .settings = {}, .cachedActivationPreviews = true,
                .activationPreview = activation ? &*activation : nullptr,
                .invalidMirrorBeams = session.invalidMirrorBeams(puzzle),
                .invalidMirrorEntities = session.invalidMirrorPreview(puzzle).entities,
            }, arena);
        };
        const auto main = build();
        const auto preview = build();
        tasks.parallelFor(2, 1, [&](std::size_t begin, std::size_t end) {
            for (std::size_t index = begin; index < end; ++index) {
                if (index == 0) mainPreparer.prepare(main, { 1280, 720 }, mainScene);
                else previewPreparer.prepare(preview, { 960, 540 }, previewScene);
            }
        });
        renderAssetRequirementsForFrame(main, mainRequirements);
        renderAssetRequirementsForFrame(preview, previewRequirements);
        mainRequirements.merge(previewRequirements);
        CHECK(main.tiles.arenaBacked());
        CHECK(preview.tiles.arenaBacked());
        CHECK(!arena.exhausted());
    });
}

void testEditorFrameAllocations()
{
    using namespace sokoban;
    const auto manifest = AssetManifest::loadFromFile(
        std::filesystem::path(SOKOBAN_TEST_ASSET_DIR) / "manifest.json");
    PuzzleEditor editor;
    editor.newDocument(5, 3, false);
    CHECK(editor.setCell({ 1, 1, 1 }, TileType::TurretEast));
    CHECK(editor.setCell({ 2, 1, 1 }, TileType::PressurePlate));
    CHECK(editor.setCell({ 3, 1, 1 }, TileType::Gate));
    // Walls that choose their modules by their neighbours.
    CHECK(editor.setCell({ 4, 1, 1 }, TileType::CliffWall));
    CHECK(editor.setCell({ 4, 2, 1 }, TileType::CliffWall02));
    CHECK(editor.setCell({ 2, 2, 1 }, TileType::HedgeWall));
    CHECK(editor.setCell({ 3, 2, 1 }, TileType::HedgeWall02));
    CHECK(editor.setCell({ 1, 0, 1 }, TileType::RailStopEastWest));
    CHECK(editor.setCell({ 1, 0, 1 }, TileType::Minecart));
    CHECK(editor.setCell({ 2, 0, 1 }, TileType::RailStraightEastWest));
    CHECK(editor.setCell({ 3, 0, 1 }, TileType::RailStopEastWest));
    CHECK(editor.minecartRoutesView().size() == 1);
    CHECK(editor.minecartRoutesView().front().has_value());
    const auto originalRoute = *editor.minecartRoutesView().front();
    CHECK(editor.setCell({ 2, 0, 1 }, TileType::Air));
    CHECK(editor.minecartRoutesView().front()->cells.size() == 1);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.minecartRoutesView().front() == originalRoute);
    const auto originalGroups = editor.linkGroups();
    CHECK(editor.setLinkColor({ 3, 1, 1 }, { 0.1f, 0.2f, 0.3f }));
    CHECK(editor.linkGroupsView().size() == originalGroups.size() + 1);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.linkGroupsView().size() == originalGroups.size());
    Puzzle::Definition neighbor;
    neighbor.layers = { { "....." }, { "C    " } };
    neighbor.layers[1][0][3] = tileTypeToChar(TileType::Gate);
    neighbor.gates.push_back({ .cell = { 3, 0, 1 }, .pressurePlates = { { 2, 0, 1 } } });
    const auto decorationModel = std::ranges::find_if(manifest.models(),
        [](const auto& model) { return model.name.size() > 15; });
    CHECK(decorationModel != manifest.models().end());
    neighbor.decorations.push_back({ .model = decorationModel->name,
        .position = { 0.5f, 0.5f, 1.0f } });
    const std::array neighbors { RenderFrameBuilder::EditorInput::OverworldNeighbor {
        .screen = 1, .origin = { 5, 0 }, .width = 5, .height = 1, .definition = &neighbor,
    } };
    FrameArena arena("editor test", renderFrameArenaBytes());
    checkNoFrameAllocations("editor_render_with_neighbors", [&] {
        arena.reset();
        const auto frame = RenderFrameBuilder::buildEditor({
            .manifest = manifest, .editor = editor, .settings = {},
            .showDebugView = true,
            .overworldNeighbors = neighbors,
        }, arena);
        CHECK(frame.tiles.arenaBacked());
        CHECK(!arena.exhausted());
    }, [] {
        // One neighbor visual and one local fallback each construct an empty
        // pressurePlates vector; no device links are copied during rendering.
        const Puzzle::Gate neighborVisual;
        const Puzzle::Gate localFallback;
    });
}

void testTurretQueryAllocations()
{
    using namespace sokoban;
    const auto openCell = [](GridPosition3) { return rules::TurretRayCell::Open; };
    const auto loopPortal = [](GridPosition3 cell, rules::LightDirection)
        -> std::optional<Puzzle::PortalCrossing> {
        return cell.x == 1
            ? std::optional<Puzzle::PortalCrossing> { { { 0, 0, 0 }, { 1, 0 }, 0 } }
            : std::nullopt;
    };
    checkNoFrameAllocations("turret_loop_detection", [&] {
        std::size_t segments = 0;
        CHECK(!rules::traceTurretRayWithSegments({ 0, 0, 0 }, MoveDirection::Right,
            std::nullopt, openCell, loopPortal,
            [](GridPosition3, rules::LightDirection) { return std::optional<rules::LightDirection>(); },
            [&](const auto&) { ++segments; }));
        CHECK(segments < 16);
    });
    const std::string row = std::string("C ") +
        tileTypeToChar(TileType::TurretEast) + "  " + tileTypeToChar(TileType::TurretWest);
    const auto puzzle = Puzzle::loadFromLayers({ { "......" }, { row } }, "turret query");
    const auto state = rules::initialState(puzzle);
    checkNoFrameAllocations("turret_pending_motion", [&] {
        CHECK(rules::hasPendingMotion(puzzle, state));
    });
}

void testEffectAllocations()
{
    using namespace sokoban;
    const auto board = [](TileType near, TileType far) {
        const std::string row = std::string("C ") + tileTypeToChar(near) + "   " +
            tileTypeToChar(far);
        return loadWithBeamPower({ .layers = { { "......." }, { row } } }, "effects");
    };
    const Puzzle beamBoard = board(TileType::BeamEmitterGreenEast, TileType::Crystal);
    const GameState beamState = rules::initialState(beamBoard);
    BeamEffectSystem beams;
    checkNoFrameAllocations("beam_effects_update", [&] {
        beams.update(beamBoard, beamState, 1.0f / 60.0f);
        CHECK(!beams.runs().empty());
        CHECK(!beams.touches().empty());
    });

    // Up from a mirror and through a grate.
    std::vector<std::vector<std::string>> layers { { "....." }, { "C    " }, { "   . " }, { "     " } };
    layers[1][0][1] = tileTypeToChar(TileType::BeamEmitterGreenEast);
    layers[1][0][3] = tileTypeToChar(TileType::PlainMirrorUpWest);
    layers[2][0][3] = tileTypeToChar(TileType::GrateFloor);
    const Puzzle upBoard = loadWithBeamPower({ .layers = layers }, "vertical beam");
    const GameState upState = rules::initialState(upBoard);
    BeamEffectSystem upBeams;
    checkNoFrameAllocations("vertical_beam_effects_update", [&] {
        upBeams.update(upBoard, upState, 1.0f / 60.0f);
        CHECK(upBeams.runs().size() == 2);
    });

    // What a swap and a refused step raise.
    const AssetManifest manifest = AssetManifest::loadFromFile(
        std::filesystem::path(SOKOBAN_TEST_ASSET_DIR) / "manifest.json");
    const ActionFeedbackEffects feedback(manifest);
    ParticleSystem particles(7U);
    checkNoFrameAllocations("action_feedback_emit", [&] {
        for (const auto kind : { GameplayFeedback::SwapLeave, GameplayFeedback::SwapTrail,
                 GameplayFeedback::SwapArrive, GameplayFeedback::TeleportBlocked }) {
            feedback.emit(particles, { .kind = kind, .position = { 1.5f, 1.5f, 1.0f }, .direction = { 1.0f, 0.0f } });
        }
        particles.update(2.0f);
    }, [] {
        // Checked iterators give an empty vector a proxy on the heap, and a
        // refused step puts ten effects together that leave theirs empty.
        for (int effect = 0; effect < 10; ++effect) {
            const ParticleEffectDefinition empty;
            CHECK(empty.textures.empty());
        }
    });

    const Puzzle flameBoard = board(TileType::TurretEast, TileType::Rock);
    const GameState flameState = rules::initialState(flameBoard);
    TurretFlameSystem flames;
    checkNoFrameAllocations("turret_flames_update", [&] {
        flames.update(flameBoard, flameState, 1.0f / 60.0f);
    });
}

void testRendererFrameAllocations()
{
    using namespace sokoban;
    SkinnedMeshData mesh;
    mesh.nodes = { { .name = "a root with a long name" }, { .name = "a tip with a long name", .parent = 0 } };
    mesh.jointNodeIndices = { 0, 1 };
    mesh.inverseBindMatrices = { mat4Identity, mat4Identity };
    GltfAnimationClip clip;
    clip.durationSeconds = 1.0f;
    AnimationChannel channel;
    channel.targetNodeName = mesh.nodes[1].name;
    channel.path = AnimationChannelPath::Translation;
    channel.keyframes.times = { 0.0f, 1.0f };
    channel.keyframes.values = { {}, { 1.0f, 0.0f, 0.0f, 0.0f } };
    clip.channels.push_back(channel);
    FrameArena poseArena("pose test", skinPoseArenaBytes(2, 2));
    checkNoFrameAllocations("skin_pose", [&] {
        poseArena.reset();
        const auto pose = sampleGltfSkinPoseBlended(mesh, clip, 0.25f, clip, 0.5f, 0.5f,
            AnimationPlaybackMode::Loop, AnimationPlaybackMode::Loop, &poseArena);
        CHECK(pose.nodeMatrices.arenaBacked() && pose.jointMatrices.size() == 2);
        CHECK(!poseArena.exhausted());
    });

    BackgroundIslandView view;
    view.eye = { 3.0f, 10.0f, 14.0f };
    view.cornerRays = { normalizeOr(Vec3 { -0.5f, -0.8f, -1.0f }, {}),
        normalizeOr(Vec3 { 0.5f, -0.8f, -1.0f }, {}), normalizeOr(Vec3 { 0.5f, -0.2f, -1.0f }, {}),
        normalizeOr(Vec3 { -0.5f, -0.2f, -1.0f }, {}) };
    FrameArena islandArena("island test", backgroundIslandFieldArenaBytes());
    checkNoFrameAllocations("background_islands", [&] {
        islandArena.reset();
        BackgroundIslandField field(islandArena);
        placeBackgroundIslands(7, view, 12.5f, {}, field);
        CHECK(!field.draws.empty());
        CHECK(field.draws.droppedCount() == 0 && !islandArena.exhausted());
    });
}

void testQuietWatcherAllocations()
{
    using namespace sokoban;
    const std::filesystem::path assets(SOKOBAN_TEST_ASSET_DIR);
    // Files written long ago, so that the folder reads as settled.
    const auto folder = std::filesystem::temp_directory_path() / "sokoban-quiet-watcher-test";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    std::filesystem::copy_file(assets / "manifest.json", folder / "a file with a long name.json");
    std::filesystem::last_write_time(
        folder, std::filesystem::file_time_type::clock::now() - std::chrono::hours(1));
    SourceWatcher watcher;
    watcher.watchTree(folder, { ".json" });
    watcher.watchFile(assets / "manifest.json");
    checkNoFrameAllocations("quiet_source_watcher", [&] {
        CHECK(watcher.poll().empty());
    }, [] { const std::vector<std::filesystem::path> none; });
    std::filesystem::remove_all(folder);
}

void testAnimationRequestAllocations()
{
    using namespace sokoban;
    AnimationController controller;
    controller.configure(RenderAnimation { 1 });
    GltfAnimationClip clip;
    clip.durationSeconds = 1.0f;
    clip.channels.resize(1);
    controller.setClip(RenderAnimation { 1 }, std::move(clip));
    RenderFrameData frame;
    frame.tiles.push_back({
        .model = RenderModel { 1 },
        .animation = RenderAnimation { 1 },
        .animationInstanceId = 7,
    });
    FrameArena arena("animation test", 4096);
    checkNoFrameAllocations("animation_requests", [&] {
        arena.reset();
        frame.animationTransitionTimeSeconds += 0.01f;
        frame.tiles[0].animationTimeSeconds += 0.01f;
        const auto requests = controller.updateInstances(frame, arena);
        CHECK(requests.arenaBacked());
        CHECK(requests.size() == 1);
        CHECK(!arena.exhausted());
    });
}

void testOverworldFrameAllocations()
{
    using namespace sokoban;
    const auto map = OverworldMap::load(
        std::filesystem::path(SOKOBAN_TEST_ASSET_DIR).parent_path() /
            "campaign/overworld");
    const auto state = rules::initialState(map.board());
    const auto cell = state.players.front().cell;
    FrameArena arena("overworld test", renderFrameArenaBytes());
    for (float overview : { 0.0f, 1.0f }) {
        checkNoFrameAllocations("overworld_view_and_fog", [&] {
            arena.reset();
            const auto view = calculateOverworldView(map, map.startScreen(), state,
                state, { static_cast<float>(cell.x), static_cast<float>(cell.y),
                    static_cast<float>(cell.z) }, overview, &arena);
            RenderFrameData frame(arena);
            appendOverworldFogVolumes(frame.overworldFogVolumes, map,
                view.visibleScreens, {});
            CHECK(view.visibleScreens.arenaBacked());
            CHECK(!view.visibleScreens.empty());
            CHECK(frame.overworldFogVolumes.size() == view.visibleScreens.size());
            CHECK(!arena.exhausted());
        });
    }
}

void testWeatherFrameAllocations()
{
    using namespace sokoban;
    RenderFrameData frame;
    frame.viewMode = RenderViewMode::Isometric3D;
    frame.boardWidth = 12;
    frame.boardHeight = 9;
    for (int cell = 0; cell < 12 * 9; ++cell) {
        frame.tiles.push_back({
            .position = { static_cast<float>(cell % 12), static_cast<float>(cell / 12) },
            .size = { 1.0f, 1.0f },
            .height = 1.0f,
            .groundTop = true,
        });
    }
    const auto ground = std::make_unique<WeatherGround>();
    WeatherClock clock;
    float time = 0.0f;
    for (const auto& kind : weatherKinds) {
        frame.lighting.weather.board = BoardWeather::standard(kind.kind);
        checkNoFrameAllocations("weather", [&] {
            time += 0.016f;
            surveyWeatherGround(frame, *ground);
            clock.advance(time, *frame.lighting.weather.board);
            const auto uniform = weatherUniform(frame, *ground, clock);
            WeatherParticleDraws storage;
            const auto draws = weatherParticleDraws(frame, *ground, storage);
            CHECK(uniform.timeAndAmount.y > 0.0f && draws.size() <= storage.size());
        });
    }
}

void testInputFrameAllocations()
{
    using namespace sokoban;
    InputState input(false);
    InputRouter router;
    SDL_Event event {};
    event.type = SDL_EVENT_KEY_DOWN;
    event.key.scancode = SDL_SCANCODE_W;
    for (const auto context : { InputRouter::RoutingContext {},
            InputRouter::RoutingContext { .optionsOpen = true },
            InputRouter::RoutingContext { .editorEditing = true } }) {
        checkNoFrameAllocations("input_routing", [&] {
            input.beginFrame();
            input.handleEvent(event);
            (void)router.routeFrame(input, context);
            (void)input.activeGamepadPresentation();
        });
    }
}

void testGraphicsTunerAllocations()
{
    using namespace sokoban;
    GraphicsTuner tuner;
    tuner.start();
    UserSettings::Video video;
    applyGraphicsPreset(video, GraphicsPreset::Medium);
    checkNoFrameAllocations("graphics_tuner", [&] {
        for (std::size_t i = 0; i < GraphicsTuner::windowFrames; ++i) {
            CHECK(tuner.observe(5.0, 1000.0 / 60.0) == GraphicsTuner::Advice::None);
        }
        CHECK(graphicsPresetOf(video) == GraphicsPreset::Medium);
    });
}

void testMenuFrameAllocations()
{
    using namespace sokoban;
    const auto font = FontAtlas::load(
        std::filesystem::path(SOKOBAN_TEST_ASSET_DIR) / sokoban::config::uiFontPath);
    UiContext ui(font);
    OptionsMenuView view;
    UserSettings settings;
    for (const auto page : { OptionsMenuPage::Main, OptionsMenuPage::Graphics,
            OptionsMenuPage::Audio, OptionsMenuPage::Controls,
            OptionsMenuPage::EditorControls, OptionsMenuPage::QuitConfirmation }) {
        OptionsMenuState state { .open = true, .page = page };
        checkNoFrameAllocations("options_menu", [&] {
            ui.beginFrame({ 1280.0f, 720.0f }, {}, false, false);
            (void)view.draw(ui, { 1280.0f, 720.0f }, state, settings);
            ui.endFrame();
            CHECK(!ui.frameArena().exhausted());
        });
    }
    InputPromptCatalog prompts;
    for (const auto type : { SDL_GAMEPAD_TYPE_UNKNOWN, SDL_GAMEPAD_TYPE_XBOXONE,
            SDL_GAMEPAD_TYPE_PS5, SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO,
            SDL_GAMEPAD_TYPE_GAMECUBE }) {
        const GamepadPresentation gamepad {
            .type = type, .name = "A long unknown controller name for allocation testing",
        };
        OptionsMenuState state { .open = true, .page = OptionsMenuPage::Controls,
            .controlsBindingDevice = BindingDeviceClass::Gamepad };
        checkNoFrameAllocations("controller_binding_menu", [&] {
            ui.beginFrame({ 1280.0f, 720.0f }, {}, false, false);
            (void)view.draw(ui, { 1280.0f, 720.0f }, state, settings, &prompts, &gamepad);
            ui.endFrame();
            CHECK(!ui.frameArena().exhausted());
        });
    }
    OptionsMenuState controls { .open = true, .page = OptionsMenuPage::EditorControls };
    checkNoFrameAllocations("keyboard_binding_menu", [&] {
        ui.beginFrame({ 1280.0f, 720.0f }, {}, false, false);
        (void)view.draw(ui, { 1280.0f, 720.0f }, controls, settings, &prompts);
        ui.endFrame();
        CHECK(!ui.frameArena().exhausted());
    });
    controls.controlsFilter = "a search that is longer than a short string holds";
    checkNoFrameAllocations("searched_binding_menu", [&] {
        ui.beginFrame({ 1280.0f, 720.0f }, {}, false, false);
        (void)view.draw(ui, { 1280.0f, 720.0f }, controls, settings, &prompts);
        ui.endFrame();
        CHECK(!ui.frameArena().exhausted());
    });
    InputBindings bindings = defaultInputBindings();
    bindings.forAction(InputAction::MenuConfirm) = {
        KeyboardBinding { "Keypad Enter", keyModifierAll },
    };
    const auto expectedEnter = SelectorPrompt::bindingLabel(bindings,
        InputAction::MenuConfirm, BindingDeviceClass::Keyboard).value();
    checkNoFrameAllocations("selector_prompts", [&] {
        ui.beginFrame({ 1280.0f, 720.0f }, {}, false, false);
        const auto enter = SelectorPrompt::bindingLabel(bindings,
            InputAction::MenuConfirm, BindingDeviceClass::Keyboard, ui.frameArena());
        const auto preview = SelectorPrompt::bindingLabel(bindings,
            InputAction::PreviewPuzzle, BindingDeviceClass::Keyboard, ui.frameArena());
        SelectorPrompt::draw(ui, { 400.0f, 400.0f }, enter, preview);
        CHECK(enter == expectedEnter);
        ui.endFrame();
    });
    // With an icon for the key, and with a key that has none.
    for (const InputBindings& shown : { defaultInputBindings(), bindings }) {
        checkNoFrameAllocations("hero_prompts", [&] {
            ui.beginFrame({ 1280.0f, 720.0f }, {}, false, false);
            SelectorPrompt::drawSwap(ui, { 300.0f, 400.0f }, shown, BindingDeviceClass::Keyboard, {});
            SelectorPrompt::drawActivate(ui, { 400.0f, 400.0f }, shown, BindingDeviceClass::Keyboard, {});
            ui.endFrame();
        });
    }

    TitleScreen title;
    title.setSaveSlots({ { .state = SaveSlotState::Ready, .completedPuzzles = 12 },
        { .state = SaveSlotState::Recoverable }, { .state = SaveSlotState::Empty } }, 0);
    title.open();
    const auto drawTitle = [&](const TitleScreenInput& input = {}) {
        ui.beginFrame({ 1280.0f, 720.0f }, {}, false, false);
        (void)title.draw(ui, { 1280.0f, 720.0f }, input);
        ui.endFrame();
        CHECK(!ui.frameArena().exhausted());
    };
    checkNoFrameAllocations("title_menu", [&] { drawTitle(); });
    title.setCampaigns({ { .id = "test", .name = "A campaign name longer than a small string" } }, "test");
    checkNoFrameAllocations("title_menu_with_campaign", [&] { drawTitle(); });
    drawTitle({ .down = true });
    drawTitle({ .confirm = true });
    CHECK(title.page() == TitleScreen::Page::SaveSlots);
    checkNoFrameAllocations("save_slots_menu", [&] { drawTitle(); });
    drawTitle({ .right = true });
    drawTitle({ .confirm = true });
    CHECK(title.page() == TitleScreen::Page::SlotDeleteConfirmation);
    checkNoFrameAllocations("delete_slot_menu", [&] { drawTitle(); });

    DemoList demoList { .title = "A demo with a name longer than a small string" };
    demoList.groups = { { .name = "A group with a name longer than a small string", .levels = {} } };
    for (int level = 0; level < 30; ++level) demoList.add(0, std::to_string(level), "A level with a rather long name");
    const ScopedTestDirectory demoDirectory("demo_allocations");
    DemoOpinions demoOpinions(demoDirectory.path() / "opinions.json");
    demoOpinions.keep({ .level = 1001, .good = 4, .text = "What someone wrote about the level.\nIn two lines." });
    const std::vector<DemoResult> demoSolved { { 1001, 20, 90.0 } };
    const InputBindings demoBindings = defaultInputBindings();
    DemoScreen demoScreen(demoList, demoOpinions, demoSolved);
    const auto drawDemo = [&](const TitleScreenInput& input = {}) {
        ui.beginFrame({ 1280.0f, 720.0f }, {}, false, false);
        (void)demoScreen.draw(ui, { 1280.0f, 720.0f }, { .menu = input, .bindings = &demoBindings });
        ui.endFrame();
        CHECK(!ui.frameArena().exhausted());
    };
    demoScreen.openLevels(1001);
    checkNoFrameAllocations("demo_levels", [&] { drawDemo(); });
    checkNoFrameAllocations("demo_levels_navigation", [&] {
        drawDemo({ .down = true });
        drawDemo({ .up = true });
    });
    demoScreen.openSolved(1001, 20, 90.0);
    checkNoFrameAllocations("demo_opinion", [&] { drawDemo(); });
    drawDemo({ .down = true });
    drawDemo({ .down = true });
    drawDemo({ .confirm = true });
    CHECK(demoScreen.textFocused());
    checkNoFrameAllocations("demo_opinion_being_written", [&] {
        demoScreen.activeTextEdit()->requestLineMove(UiTextLineMovement::Up, false);
        drawDemo();
    });
}

void testProfilerFrameAllocations()
{
    using namespace sokoban;
    CpuProfiler& profiler = CpuProfiler::instance();
    profiler.setEnabled(true);
    profiler.setPaused(false);
    profiler.clearCapture();
    profiler.setCurrentThreadName("Allocation audit thread");
    uint64_t frameIndex = 0;
    const auto frame = [&] {
        profiler.beginFrame(++frameIndex);
        {
            CpuProfileScope outer("Allocation audit outer frame scope");
            CpuProfileScope inner("Allocation audit nested scope");
        }
        profiler.endFrame();
    };
    // Each ring slot owns a historical frame; warm every retained slot.
    for (std::size_t index = 0; index < CpuProfiler::capturedFrameCapacity * 2; ++index) {
        frame();
    }
    checkNoFrameAllocations("profiler_capture", frame);
    // The profiler window keeps a copy of the frame it shows.
    CpuProfileFrame shown;
    checkNoFrameAllocations("profiler_copy_latest_frame", [&] { profiler.copyLatestFrame(shown); });
    CHECK(shown.events.size() == 2);
    profiler.setEnabled(false);
}

sokoban::RenderFrameData makeScene(uint32_t edge)
{
    sokoban::RenderFrameData frame;
    frame.viewMode = sokoban::RenderViewMode::Isometric3D;
    frame.boardWidth = edge;
    frame.boardHeight = edge;
    frame.lighting.shadows.enabled = true;
    frame.lighting.pointLightCount = 4;
    frame.tiles.reserve(static_cast<std::size_t>(edge) * edge);
    for (uint32_t y = 0; y < edge; ++y) {
        for (uint32_t x = 0; x < edge; ++x) {
            frame.tiles.push_back({
                .cell = {
                    static_cast<int>(x), static_cast<int>(y), 0 },
                .position = {
                    static_cast<float>(x), static_cast<float>(y) },
                .color = { 0.4f, 0.5f, 0.3f, 1.0f },
                .height = 1.0f,
                .renderableId = static_cast<uint64_t>(y) * edge + x + 1,
            });
        }
    }
    return frame;
}

void testWarmPreparationAllocationCounts()
{
    constexpr std::size_t measuredFrames = 64;
    const sokoban::RenderFrameData frame = makeScene(32);
    sokoban::TaskSystem tasks(2);

    sokoban::IsoScenePreparer serialPreparer;
    sokoban::PreparedRenderScene serialScene;
    sokoban::IsoScenePreparer parallelPreparer;
    sokoban::PreparedRenderScene parallelScene;
    for (int warmup = 0; warmup < 8; ++warmup) {
        serialPreparer.prepare(
            frame, { 1920.0f, 1080.0f }, serialScene);
        parallelPreparer.prepare(
            frame, { 1920.0f, 1080.0f }, parallelScene, &tasks);
    }

    const allocationTracking::Sample serial =
        allocationTracking::measure([&] {
            for (std::size_t index = 0; index < measuredFrames; ++index) {
                serialPreparer.prepare(
                    frame, { 1920.0f, 1080.0f }, serialScene);
            }
        });
    const allocationTracking::Sample parallel =
        allocationTracking::measure([&] {
            for (std::size_t index = 0; index < measuredFrames; ++index) {
                parallelPreparer.prepare(
                    frame, { 1920.0f, 1080.0f }, parallelScene, &tasks);
            }
        });

    std::cout << "scene_preparation_allocations frames=" << measuredFrames
              << " serial_count=" << serial.allocations
              << " serial_bytes=" << serial.bytes
              << " parallel_count=" << parallel.allocations
              << " parallel_bytes=" << parallel.bytes << '\n';
    CHECK_MESSAGE(serial.allocations == 0,
        "warm serial scene preparation stays allocation free");
    CHECK_MESSAGE(parallel.allocations == 0,
        "warm parallel scene preparation stays allocation free");
}

void testWarmParallelForAllocationCounts()
{
    constexpr std::size_t measuredLoops = 64;
    constexpr std::size_t itemCount = 4096;
    sokoban::TaskSystem tasks(2);
    std::atomic_uint64_t checksum { 0 };
    const auto work = [&](std::size_t begin, std::size_t end) {
        uint64_t local = 0;
        for (std::size_t index = begin; index < end; ++index) {
            local += index * 2654435761ULL;
        }
        checksum.fetch_add(local, std::memory_order_relaxed);
    };
    for (int warmup = 0; warmup < 8; ++warmup) {
        tasks.parallelFor(itemCount, 128, work);
    }

    const allocationTracking::Sample parallelFor =
        allocationTracking::measure([&] {
            for (std::size_t index = 0; index < measuredLoops; ++index) {
                tasks.parallelFor(itemCount, 128, work);
            }
        });

    std::cout << "parallel_for_allocations loops=" << measuredLoops
              << " count=" << parallelFor.allocations
              << " bytes=" << parallelFor.bytes
              << " checksum="
              << checksum.load(std::memory_order_relaxed) << '\n';
    CHECK_MESSAGE(parallelFor.allocations == 0,
        "warm parallelFor coordination stays allocation free");
}

void testWarmGroundRimPreparationAllocations()
{
    using namespace sokoban;
    constexpr uint32_t edge = 8;
    RenderFrameData frame = makeScene(edge);
    frame.cameraExtent = RenderFrameData::CameraExtent { 0, 0, 0, edge, edge, 1 };
    for (auto& tile : frame.tiles) {
        tile.model = { 1 };
        tile.groundTop = true;
        tile.effect = RenderSurfaceEffect::GroundSplat;
        tile.groundRimSides = static_cast<uint8_t>(
            (tile.cell.x == 0 ? groundWestSide : 0) |
            (tile.cell.y == 0 ? groundNorthSide : 0) |
            (tile.cell.x == static_cast<int>(edge - 1) ? groundEastSide : 0) |
            (tile.cell.y == static_cast<int>(edge - 1) ? groundSouthSide : 0));
        tile.groundRimWidth = 0.12f;
        tile.groundRimDepth = 0.10f;
        tile.groundSplat = GroundSplatTextures {
            .base = { 1 }, .detail = { 2 }, .splatMap = { 3 }, .rimWall = { 4 },
        };
    }
    TaskSystem tasks(2);
    IsoScenePreparer serialPreparer;
    IsoScenePreparer parallelPreparer;
    PreparedRenderScene serialScene;
    PreparedRenderScene parallelScene;
    frame.processedGroundArtifact = std::make_shared<const ProcessedGroundArtifact>(
        buildProcessedGroundArtifact(frame.tiles, 123));
    uint32_t step = 0;
    const auto changePaintAndCamera = [&] {
        ++step;
        const bool alternate = (step % 2) != 0;
        frame.cameraOffset = alternate ? Vec2 { 0.1f, -0.2f } : Vec2 { -0.2f, 0.1f };
        frame.cameraYawDegrees = alternate ? 31.0f : 36.0f;
        frame.tiles[0].color = alternate ? Vec4 { 0.2f, 0.4f, 0.7f, 1 } : Vec4 { 0.6f, 0.3f, 0.2f, 1 };
        frame.tiles[0].groundSplat->splatMap = RenderTexture { alternate ? 5U : 6U };
    };
    const auto prepareSerial = [&] {
        serialPreparer.prepare(frame, { 1920, 1080 }, serialScene);
    };
    const auto prepareParallel = [&] {
        parallelPreparer.prepare(frame, { 1920, 1080 }, parallelScene, &tasks);
    };
    checkNoFrameAllocations("rim_scene_camera_and_paint_serial", [&] {
        changePaintAndCamera();
        prepareSerial();
    });
    CHECK(serialScene.reusedGroundRimSurfaces == 4 * edge - 4);
    CHECK(serialScene.generatedGroundRimSurfaces == 0);
    CHECK(serialScene.bakedGroundRimSurfaces == 4 * edge - 4);
    checkNoFrameAllocations("rim_scene_camera_and_paint_parallel", [&] {
        changePaintAndCamera();
        prepareParallel();
    });
    CHECK(parallelScene.reusedGroundRimSurfaces == 4 * edge - 4);
    CHECK(parallelScene.generatedGroundRimSurfaces == 0);
    CHECK(parallelScene.bakedGroundRimSurfaces == 4 * edge - 4);
    checkNoFrameAllocations("rim_scene_reorder_serial", [&] {
        std::rotate(frame.tiles.begin(), frame.tiles.begin() + 1, frame.tiles.end());
        prepareSerial();
    });
    CHECK(serialScene.reusedGroundRimSurfaces == 4 * edge - 4);
    CHECK(serialScene.generatedGroundRimSurfaces == 0);
    checkNoFrameAllocations("rim_scene_reorder_parallel", [&] {
        std::rotate(frame.tiles.begin(), frame.tiles.begin() + 1, frame.tiles.end());
        prepareParallel();
    });
    CHECK(parallelScene.reusedGroundRimSurfaces == 4 * edge - 4);
    CHECK(parallelScene.generatedGroundRimSurfaces == 0);
    const auto editOneProfile = [&] {
        const auto tile = std::find_if(frame.tiles.begin(), frame.tiles.end(),
            [](const auto& candidate) { return candidate.cell == GridPosition3 { 0, 0, 0 }; });
        CHECK(tile != frame.tiles.end());
        if (tile != frame.tiles.end()) {
            tile->groundRimWidth = tile->groundRimWidth == 0.12f ? 0.16f : 0.12f;
            tile->groundRimDepth = tile->groundRimDepth == 0.10f ? 0.08f : 0.10f;
        }
    };
    checkNoFrameAllocations("rim_scene_profile_edit_serial", [&] {
        editOneProfile();
        prepareSerial();
    });
    CHECK(serialScene.generatedGroundRimSurfaces + serialScene.importedGroundRimSurfaces == 1);
    CHECK(serialScene.reusedGroundRimSurfaces == 4 * edge - 5);
    checkNoFrameAllocations("rim_scene_profile_edit_parallel", [&] {
        editOneProfile();
        prepareParallel();
    });
    CHECK(parallelScene.generatedGroundRimSurfaces + parallelScene.importedGroundRimSurfaces == 1);
    CHECK(parallelScene.reusedGroundRimSurfaces == 4 * edge - 5);
}

void testWarmGroundChunkPreparationAllocations()
{
    using namespace sokoban;
    constexpr uint32_t edge = 16;
    constexpr Vec2 extent { 1920, 1080 };
    RenderFrameData frame = makeScene(edge);
    frame.lighting.pointLightCount = 0;
    frame.cameraExtent = RenderFrameData::CameraExtent { 0, 0, 0, edge, edge, 1 };
    frame.groundChunksRequested = true;
    frame.groundChunksReady = true;
    frame.groundSplat = { .base = { 1 }, .detail = { 2 }, .splatMap = { 3 } };
    for (auto& tile : frame.tiles) {
        tile.model = { 1 };
        tile.renderableId = 0;
        tile.groundTop = true;
        tile.groundGeometryEligible = true;
        tile.effect = RenderSurfaceEffect::GroundSplat;
        tile.groundRimSides = static_cast<uint8_t>(
            (tile.cell.x == 0 ? groundWestSide : 0) |
            (tile.cell.y == 0 ? groundNorthSide : 0) |
            (tile.cell.x == static_cast<int>(edge - 1) ? groundEastSide : 0) |
            (tile.cell.y == static_cast<int>(edge - 1) ? groundSouthSide : 0));
        tile.groundRimWidth = 0.12f;
        tile.groundRimDepth = 0.10f;
    }
    GroundChunkGeometryCache geometryCache;
    frame.groundChunks = geometryCache.update(frame.tiles);
    const auto originalGeometry = frame.groundChunks;
    TaskSystem tasks(2);
    IsoScenePreparer serialPreparer;
    IsoScenePreparer parallelPreparer;
    PreparedRenderScene serial;
    PreparedRenderScene parallel;
    uint32_t step = 0;
    const auto updateFrame = [&] {
        ++step;
        frame.cameraYawDegrees = (step % 2) == 0 ? 31.0f : 36.0f;
        frame.groundSplat.splatMap = RenderTexture { (step % 2) == 0 ? 3U : 4U };
        std::rotate(frame.tiles.begin(), frame.tiles.begin() + 1, frame.tiles.end());
        frame.groundChunks = geometryCache.update(frame.tiles);
    };
    const auto pick = [&](const PreparedRenderScene& scene, const IsoScenePreparer& preparer) {
        const Vec3 clip = IsoScenePreparer::projectIsoPoint(scene.isoLayout, extent, { 4.5f, 4.5f, 1 });
        const Vec2 pixel { (clip.x + 1.0f) * extent.x * 0.5f, (1.0f - clip.y) * extent.y * 0.5f };
        (void)preparer.pickGridCell(scene, pixel, extent, edge, edge);
        (void)preparer.pickGroundPoint(scene, pixel, extent);
    };
    checkNoFrameAllocations("chunk_scene_camera_paint_reorder_serial", [&] {
        updateFrame();
        serialPreparer.prepare(frame, extent, serial);
        pick(serial, serialPreparer);
    });
    CHECK(serial.groundChunks == originalGeometry);
    CHECK(serial.groundChunkDraws.size() == 4);
    CHECK(serial.shadowFaces.empty());
    CHECK(serial.opaqueFaceIndices.empty());
    checkNoFrameAllocations("chunk_scene_camera_paint_reorder_parallel", [&] {
        updateFrame();
        parallelPreparer.prepare(frame, extent, parallel, &tasks);
        pick(parallel, parallelPreparer);
    });
    CHECK(parallel.groundChunks == originalGeometry);
    CHECK(parallel.groundChunkDraws.size() == 4);
    CHECK(parallel.shadowFaces.empty());
    CHECK(parallel.opaqueFaceIndices.empty());
}

} // namespace

int main()
{
    std::cout << std::unitbuf;
    testAllocationContractDetectsPayloads();
    testLazyAndArenaFrameArrayAllocations();
    testPaintedGroundMaskFrameStorage();
    testWarmPreparationAllocationCounts();
    testWarmGroundRimPreparationAllocations();
    testWarmGroundChunkPreparationAllocations();
    testWarmParallelForAllocationCounts();
    testGameplayFrameAllocations();
    testClericGameplayFrameAllocations();
    testBardGameplayFrameAllocations();
    testTurretQueryAllocations();
    testEffectAllocations();
    testRendererFrameAllocations();
    testQuietWatcherAllocations();
    testEditorFrameAllocations();
    testDualSceneFrameAllocations();
    testAnimationRequestAllocations();
    testOverworldFrameAllocations();
    testWeatherFrameAllocations();
    testInputFrameAllocations();
    testGraphicsTunerAllocations();
    testMenuFrameAllocations();
    testProfilerFrameAllocations();
    if (failures == 0) {
        std::cout << "ScenePreparationAllocationTests: " << checks
                  << " checks passed\n";
        return 0;
    }
    return 1;
}
