#include "engine/RenderFrameParts.hpp"

#include "engine/CliffWallGeometry.hpp"
#include "engine/GroundBodyGeometry.hpp"
#include "engine/GroundGeometry.hpp"
#include "engine/GroundTileGeometry.hpp"
#include "engine/RobotVisuals.hpp"
#include "engine/TileDecorations.hpp"
#include "engine/render/SceneConfig.hpp"
#include "engine/render/SelectorRenderConfig.hpp"
#include "engine/render/WaterGeometry.hpp"

#include <algorithm>
#include <array>
#include <cmath>

// Stateless frame-building helpers shared by gameplay and editor scene paths.

namespace sokoban::renderFrameParts {

// -------------------------------------------------------------------- Ground

GroundSplatTextures groundTextures(
    const Puzzle::GroundSplat* splat, const GroundSplatTextures& defaultPaint,
    const GroundRock& rock, const AssetManifest& manifest)
{
    const auto find = manifest.textureFinder();
    return splat
        ? groundSplatTexturesForMaterials(find, splat->base, splat->detail, find(splat->mask),
              splat->texture2, splat->texture3, rock.body, rock.color)
        : withGroundRock(defaultPaint, find, rock);
}

void GroundPainter::paint(
    RenderFrameData::Tile& tile, const Board& board, std::optional<GroundRock> rock)
{
    if (tile.effect != RenderSurfaceEffect::GroundSplat) return;
    const auto look = Puzzle::groundLookAt(board.splats, board.paint,
        { tile.cell.x - board.origin.x, tile.cell.y - board.origin.y, tile.cell.z });
    if (!rock) rock = look.rock;
    const auto map = look.splat ? static_cast<std::size_t>(look.splat - board.splats.data()) : 0;
    const auto preview = std::ranges::find_if(previews_, [&](const GroundMaskPreview& item) {
        return item.screen == board.screen && item.mapIndex == map;
    });
    const bool masked = look.splat || preview != previews_.end();
    // The frame's default paint on the classic rock is what a tile that says
    // nothing already takes.
    if (!masked && rock->body == GroundBodySet::Classic) return;
    tile.groundSplat = texturesOf(look.splat, tile.cell, *rock);
    tile.groundSplatOrigin = board.origin;
    if (!masked) return;
    if (showColors_ && look.splat) {
        tile.color = toVec4(look.splat->color, tile.color.w);
        tile.effect = RenderSurfaceEffect::Standard;
        return;
    }
    tile.paintedGroundMask = frame_.registerPaintedGroundMask(
        preview != previews_.end() ? preview->mask : look.splat->paintedMask);
}

const GroundSplatTextures& GroundPainter::texturesOf(
    const Puzzle::GroundSplat* splat, GridPosition3 cell, const GroundRock& rock)
{
    const GroundSplatTextures* defaultPaint = nullptr;
    if (!splat) {
        const auto* region = frame_.groundSplatRegionAt(cell);
        defaultPaint = region ? &region->textures : &frame_.groundSplat;
    }
    const std::span known(looks_.data(), std::min(lookCount_, looks_.size()));
    const auto same = std::ranges::find_if(known, [&](const Look& look) {
        return look.splat == splat && look.defaultPaint == defaultPaint && look.rock == rock;
    });
    if (same != known.end()) return same->textures;
    // More looks than there is room for only costs finding some of them again.
    Look& look = looks_[lookCount_++ % looks_.size()];
    look = { splat, defaultPaint, rock,
        groundTextures(splat, defaultPaint ? *defaultPaint : GroundSplatTextures {}, rock, manifest_) };
    return look.textures;
}

void processModuleGeometry(
    std::span<RenderFrameData::Tile> tiles, const AssetManifest& manifest, FrameArena* arena)
{
    processGroundBodyGeometry(tiles, arena);
    processCliffWallGeometry(tiles, manifest, arena);
    processJoinedWallGeometry(tiles, manifest, arena);
    processGroundTileGeometry(tiles, manifest, arena);
}

void processFrameGround(
    RenderFrameData& frame,
    const AssetManifest& manifest,
    const PresentationSettings& settings,
    FrameArena* arena,
    GroundGeometryCache* cache)
{
    const std::span tiles(frame.tiles.data(), frame.tiles.size());
    processModuleGeometry(tiles, manifest, arena);
    if (!settings.geometry.processGroundGeometry) return;
    processGroundGeometry(tiles, manifest, arena, cache);
    if (!settings.geometry.smoothGroundRim) return;
    frame.requestedGroundRimWidth = settings.geometry.groundRimWidth;
    frame.requestedGroundRimDepth = settings.geometry.groundRimDepth;
    for (auto& tile : tiles) {
        if (!tile.groundGeometryEligible) continue;
        tile.groundRimWidth = frame.requestedGroundRimWidth;
        tile.groundRimDepth = frame.requestedGroundRimDepth;
    }
}

// ---------------------------------------------- Small shared shaping helpers

Vec4 shade(Vec4 color, float multiplier)
{
    return {
        color.x * multiplier,
        color.y * multiplier,
        color.z * multiplier,
        color.w,
    };
}

void appendLinkedObjectAura(
    RenderFrameData& frame,
    const RenderFrameData::Tile& object,
    Vec3 color)
{
    RenderFrameData::Tile aura = object;
    const float oldHeight = aura.height;
    applyTileScale(aura, config::linkedObjectAuraScale);
    aura.baseElevation -= (aura.height - oldHeight) * 0.5f;
    aura.color = toVec4(color, config::linkedObjectAuraOpacity);
    aura.blurBehind = false;
    aura.pickOnly = false;
    aura.pickable = false;
    aura.showGrid = false;
    aura.affectsCameraFit = false;
    aura.isPrimaryPlayer = false;
    aura.interactionOutline = false;
    aura.effect = RenderSurfaceEffect::LinkedObjectAura;
    if (aura.renderableId != 0) {
        aura.renderableId ^= uint64_t { 1 } << 63;
    }
    frame.tiles.push_back(aura);
}

void appendPortalVisual(
    RenderFrameData& frame,
    const RenderFrameData::Tile& tile,
    TileType type,
    float timeSeconds,
    RenderTexture glowTexture)
{
    const GridPosition edge = portalEdgeOffset(type);
    const Vec3 normal { static_cast<float>(edge.x),
                        static_cast<float>(edge.y),
                        0 };
    const Vec3 tangent { -normal.y, normal.x, 0 };
    const Vec3 edgeCenter {
        static_cast<float>(tile.cell.x) + 0.5f + normal.x * 0.5f,
        static_cast<float>(tile.cell.y) + 0.5f + normal.y * 0.5f,
        tile.baseElevation,
    };
    // The doorway and its pick target share the actual crossing edge. Only
    // the diffuse beam extends into the owning tile, along the facing axis.
    RenderFrameData::Tile aperture = tile;
    aperture.model = cubeModel;
    aperture.size = edge.x == 0 ? Vec2 { 1.0f, 0.12f } : Vec2 { 0.12f, 1.0f };
    aperture.position = { edgeCenter.x - aperture.size.x * 0.5f,
                          edgeCenter.y - aperture.size.y * 0.5f };
    aperture.height = 1.60f;
    aperture.pickOnly = true;
    aperture.portalAperture = true;
    aperture.interactionOutline = false;
    aperture.showGrid = false;
    frame.tiles.push_back(aperture);
    if (tile.pickOnly) {
        return;
    }

    const float seed =
        static_cast<float>(tile.cell.x) * 0.37f + static_cast<float>(tile.cell.y) * 0.61f + static_cast<float>(tile.cell.z) * 0.19f;
    const Vec3 center = edgeCenter - normal * 0.018f + Vec3 { 0, 0, 0.80f };
    const auto appendEnergyPlane = [&](Vec3 at, Vec3 right, Vec3 up,
                                       float opacity, RenderSurfaceEffect effect) {
        frame.isoFaces.push_back({
            .vertices = { at - right - up, at + right - up,
                          at + right + up, at - right + up },
            .normal = normalize(cross(right, up)),
            .color = { tile.color.x, tile.color.y, tile.color.z, tile.color.w * opacity },
            .effect = effect,
            .translucent = true,
            .castsShadows = false,
        });
    };

    // A single upright quad holds the animated nested ovals and the dark
    // aperture, so overlapping translucent disks cannot cover the rings.
    appendEnergyPlane(center, tangent * 0.53f, Vec3 { 0, 0, 0.86f },
        1.0f, RenderSurfaceEffect::PortalEnergy);

    // Radial sheets share a smooth density field. Their long axis follows
    // the cardinal facing direction, fading away from the doorway instead
    // of turning into an upward column or individual electrical trails.
    constexpr float beamLength = 1.10f;
    constexpr int beamSheetCount = 12;
    const Vec3 beamAxis = normal * -beamLength;
    const Vec3 beamCenter = center + beamAxis * 0.5f;
    for (int sheet = 0; sheet < beamSheetCount; ++sheet) {
        const float angle = static_cast<float>(sheet) * pi /
            static_cast<float>(beamSheetCount);
        const Vec3 transverse = tangent * (std::cos(angle) * 0.49f) +
            Vec3 { 0, 0, std::sin(angle) * 0.76f };
        appendEnergyPlane(beamCenter, transverse, beamAxis * 0.5f,
            0.12f, RenderSurfaceEffect::PortalBeam);
    }

    // Small round motes float slowly through the energy. Squared sampling
    // concentrates them near its center and mouth; no elongated streaks.
    constexpr int moteCount = 64;
    for (int spark = 0; spark < moteCount; ++spark) {
        const float index = static_cast<float>(spark);
        const float cycle = index / static_cast<float>(moteCount) +
            timeSeconds * (0.10f + index * 0.0007f) + seed;
        const float phase = cycle - std::floor(cycle);
        const float angle = index * 2.399963f + timeSeconds * 0.16f;
        const float sample = index * 0.618034f + 0.21f;
        const float radialSample = sample - std::floor(sample);
        const float radius = radialSample * radialSample;
        const Vec3 position = center - normal * (1.05f * std::pow(phase, 1.7f)) +
            tangent * (std::cos(angle) * radius * 0.42f +
                std::sin(timeSeconds * 0.8f + index) * 0.012f) +
            Vec3 { 0, 0, std::sin(angle) * radius * 0.62f +
                std::sin(timeSeconds * 0.63f + index * 1.3f) * 0.025f };
        const float fade = std::pow(1.0f - phase, 0.6f);
        const float twinkle = 0.75f + 0.25f * std::sin(timeSeconds * 2.1f + index * 1.9f);
        const float size = 0.008f + 0.006f * (0.5f + 0.5f * std::sin(index * 2.7f));
        frame.particles.push_back({
            .position = position,
            .size = { size, size },
            .color = { tile.color.x * 0.75f + 0.25f,
                       tile.color.y * 0.75f + 0.25f,
                       tile.color.z * 0.75f + 0.25f,
                       tile.color.w * (0.11f + std::sin(pi * phase) * 0.14f) * fade * twinkle },
            .emissiveStrength = 2.0f,
            .texture = glowTexture,
        });
    }
}

void scrollBelts(RenderFrameData& frame, const AssetManifest& manifest, float offset)
{
    for (auto& tile : frame.tiles) {
        if (!tile.model.isCube() && manifest.model(tile.model).hasScrollingMaterial()) {
            tile.beltScrollOffset = offset;
        }
    }
}

// --------------------------------------------------------- Animation lookups

namespace {

RenderAnimation manifestAnimationFor(const AssetManifest& manifest, AnimationUse use)
{
    switch (use) {
    case AnimationUse::PlayerIdle:
    case AnimationUse::EnemyIdle:
    case AnimationUse::MirrorPreviewPlayerIdle:
    case AnimationUse::EditorPlayerIdle:
    case AnimationUse::EditorEnemyIdle:
    case AnimationUse::ThumbnailPlayerIdle:
    case AnimationUse::ThumbnailEnemyIdle:
        return manifest.playerIdleAnimation();
    case AnimationUse::PlayerMove:
        return manifest.playerMoveAnimation();
    case AnimationUse::PlayerPush:
        return manifest.playerPushAnimation();
    case AnimationUse::PlayerPull:
        return manifest.playerPullAnimation();
    case AnimationUse::PlayerDeath:
        return manifest.playerDeathAnimation();
    case AnimationUse::PlayerDeadIdle:
    case AnimationUse::MirrorPreviewPlayerDeadIdle:
        return manifest.playerDeadIdleAnimation();
    case AnimationUse::EnemyAttack:
        return manifest.enemyAttackAnimation();
    default:
        return noAnimation;
    }
}

} // namespace

RenderAnimation animationFor(
    const AnimationCatalog* catalog, const AssetManifest& manifest, AnimationUse use)
{
    return catalog != nullptr ? catalog->animation(use) : manifestAnimationFor(manifest, use);
}

float animationTimeFor(const AnimationCatalog* catalog, AnimationUse use, float timeSeconds)
{
    return catalog != nullptr ? timeSeconds * catalog->effectiveSpeed(use) : timeSeconds;
}

void playAnimation(
    RenderFrameData::Tile& tile,
    const AnimationCatalog* catalog,
    const AssetManifest& manifest,
    AnimationUse use,
    float timeSeconds)
{
    tile.animation = animationFor(catalog, manifest, use);
    tile.animationTimeSeconds = animationTimeFor(catalog, use, timeSeconds);
}

uint64_t authoredAnimationInstance(TileType tile, GridPosition3 cell)
{
    const uint64_t x = static_cast<uint32_t>(cell.x);
    const uint64_t y = static_cast<uint32_t>(cell.y);
    const uint64_t z = static_cast<uint32_t>(cell.z);
    return (uint64_t { 1 } << 63) |
        (static_cast<uint64_t>(tile) << 56) |
        ((z & 0xffffU) << 40) |
        ((y & 0xfffffU) << 20) |
        (x & 0xfffffU);
}

void appendWardrobeMarker(
    RenderFrameData& frame,
    GridPosition3 cell,
    CharacterType character,
    const AssetManifest& manifest,
    const AnimationCatalog* catalog,
    AnimationUse idle,
    float timeSeconds,
    bool editorPreview)
{
    constexpr float markerSize = 0.30f;
    RenderFrameData::Tile marker {
        .cell = cell,
        .position = {
            static_cast<float>(cell.x) + (1.0f - markerSize) * 0.5f,
            static_cast<float>(cell.y) + (1.0f - markerSize) * 0.5f,
        },
        .size = { markerSize, markerSize },
        .color = { 1.0f, 1.0f, 1.0f, 1.0f },
        // The brass seat is centered on the beam joining the two arches.
        .baseElevation = static_cast<float>(cell.z) + 1.15f,
        .height = markerSize,
        .pickable = false,
        .showGrid = false,
        .isEditorPreview = editorPreview,
        .affectsCameraFit = false,
        .interactionOutline = true,
        .model = manifest.characterModel(character),
        .animationInstanceId = authoredAnimationInstance(
            wardrobeTileForCharacter(character), cell),
    };
    playAnimation(marker, catalog, manifest, idle, timeSeconds);
    frame.tiles.push_back(marker);
}

// ------------------------------------------------------------------- Ladders

void appendLadderSegment(
    RenderFrameData& frame,
    GridPosition3 ladderCell,
    GridPosition3 groundCell,
    const AssetManifest& manifest,
    bool preview)
{
    // The source section is mounted on the north edge, facing into its cell.
    // Rotate about the cell centre to reach every other ground-facing edge.
    const uint32_t quarterTurns = groundCell.x > ladderCell.x
        ? 1U
        : groundCell.y > ladderCell.y
        ? 2U
        : groundCell.x < ladderCell.x
        ? 3U
        : 0U;
    frame.tiles.push_back({
        .cell = ladderCell,
        .position = toVec2(ladderCell),
        .color = { 1.0f, 1.0f, 1.0f, preview ? 0.62f : 1.0f },
        .baseElevation = static_cast<float>(ladderCell.z),
        .height = 1.0f,
        .showGrid = false,
        .isEditorPreview = preview,
        .affectsCameraFit = false,
        .interactionOutline = true,
        .model = manifest.modelForTile(TileType::Ladder),
        .modelRotationQuarterTurns = quarterTurns,
    });
}

// --------------------------------------------------------------------- Water

RenderFrameData::WaterSurface* appendWaterSurface(
    RenderFrameData& frame, GridPosition3 cell, Vec2 position, Vec2 size)
{
    const bool appended = frame.waterSurfaces.push_back({
        .cell = cell,
        .position = position,
        .size = size,
        .color = frame.waterRendering.surfaceColor,
        .elevation = static_cast<float>(cell.z) + 1.0f - config::waterDepthBelowGround,
    });
    return appended ? &frame.waterSurfaces.back() : nullptr;
}

void OffshoreWindow::measure(int width, int height)
{
    // Along each row first, then the nearest over the rows around a corner:
    // the straight distance without searching a square for every corner.
    std::array<int, std::size_t { landCells } * (cells + 1)> alongRow {};
    for (int row = 0; row < height + 2 * limit; ++row) {
        int* const along = alongRow.data() + static_cast<std::ptrdiff_t>(row) * (cells + 1);
        int distance = limit;
        for (int x = -limit; x < width; ++x) {
            distance = landAt(x, row - limit) ? 0 : std::min(distance + 1, limit);
            if (x + 1 >= 0) along[x + 1] = distance;
        }
        distance = limit;
        for (int x = width + limit - 1; x >= 0; --x) {
            distance = landAt(x, row - limit) ? 0 : std::min(distance + 1, limit);
            if (x <= width) along[x] = std::min(along[x], distance);
        }
    }
    for (int y = 0; y <= height; ++y) {
        for (int x = 0; x <= width; ++x) {
            int nearest = limit * limit;
            for (int away = 0; away < limit; ++away) {
                // The rows before and after the corner, that many rows off.
                const int before = alongRow[index(x, y + limit - 1 - away)];
                const int after = alongRow[index(x, y + limit + away)];
                const int along = std::min(before, after);
                nearest = std::min(nearest, along * along + away * away);
            }
            distances_[index(x, y)] = std::sqrt(static_cast<float>(nearest));
        }
    }
}

uint32_t waterStreamDirectionForTile(TileType tile)
{
    return tileTypeIsWaterStream(tile) ? *tileTypeQuarterTurns(tile) + 1 : 0;
}

float lilyPadBob(Vec2 position, float timeSeconds)
{
    return std::sin(timeSeconds * 1.65f + position.x * 0.73f +
        position.y * 0.51f) * 0.012f;
}

float lilyPadRideOffset(Vec2 position, float floatingAmount, float timeSeconds)
{
    return config::lilyPadRideHeight +
        floatingAmount * (-config::waterDepthBelowGround + lilyPadBob(position, timeSeconds));
}

void applyLilyPadVisual(RenderFrameData::Tile& tile, float timeSeconds,
    float floatingAmount)
{
    const Vec2 anchor { tile.position.x + (tile.size.x - 1.0f) * 0.5f,
        tile.position.y + (tile.size.y - 1.0f) * 0.5f };
    const float phase = timeSeconds * 1.12f + anchor.x * 0.73f +
        anchor.y * 0.51f;
    tile.baseElevation += floatingAmount *
        (-config::waterDepthBelowGround + lilyPadBob(anchor, timeSeconds));
    tile.modelRotationOffsetRadians +=
        std::sin(phase) * 0.025f * floatingAmount;
    tile.showGrid = false;
    tile.pickHeight = config::lilyPadPickHeight * tile.height;
    // Authored leaf colors carry the ribs and contrasting cut edge.
    tile.color = { 1.0f, 1.0f, 1.0f, tile.color.w };
}

void aimEmitterVertically(RenderFrameData::Tile& tile, TileType type)
{
    const int vertical = beamEmitterVertical(type);
    if (vertical == 0) return;
    tile.modelTransform = RenderFrameData::ModelTransform {
        .translation = { tile.position.x + tile.size.x * 0.5f, tile.position.y + tile.size.y * 0.5f,
            tile.baseElevation + tile.height * 0.5f },
        .rotationRadians = { static_cast<float>(vertical) * 1.57079632679f, 0.0f, 0.0f },
        .scale = { tile.size.x, tile.size.y, tile.height },
        .pivot = { 0.5f, 0.5f, 0.5f },
    };
}

RenderFrameData::WaterGridBounds waterGridBoundsFor(const RenderFrameData::CameraExtent& extent)
{
    return { .originX = extent.originX, .originY = extent.originY, .width = extent.width, .height = extent.height };
}

// -------------------------------------------------------------- Ground splat

GroundSplatTextures groundSplatTextures(
    const AssetManifest& manifest, std::optional<PuzzleId> location)
{
    return groundSplatTexturesForPuzzle(manifest.textureFinder(), location);
}

GroundSplatTextures overworldGroundSplatTextures(
    const AssetManifest& manifest, OverworldScreenId screen, bool useNumberedMaps)
{
    return useNumberedMaps
        ? groundSplatTexturesForOverworldScreen(manifest.textureFinder(), screen)
        : groundSplatTexturesForPuzzle(manifest.textureFinder(), std::nullopt);
}

// --------------------------------------------------------------- Decorations

namespace {

Vec3 decorationRotationRadians(const Puzzle::Decoration& decoration)
{
    return {
        degreesToRadians(decoration.rotationDegrees.x),
        degreesToRadians(decoration.rotationDegrees.y),
        degreesToRadians(decoration.rotationDegrees.z),
    };
}

} // namespace

RenderFrameData::Tile decorationVisual(
    const Puzzle::Decoration& decoration,
    const AssetManifest& manifest,
    bool preview,
    std::optional<std::size_t> editorIndex,
    RenderFrameData::EditorDecorationHighlight highlight)
{
    const RenderModel model = manifest.modelIdByName(decoration.model);
    const bool robot = manifest.model(model).name == "Robot";
    const GridPosition3 cell {
        static_cast<int>(std::floor(decoration.position.x)),
        static_cast<int>(std::floor(decoration.position.y)),
        static_cast<int>(std::floor(decoration.position.z)),
    };
    const Vec3 pivot = manifest.model(model).preserveSourceScale
        ? Vec3 { 0.0f, 0.0f, 0.0f }
        : Vec3 { 0.5f, 0.5f, 0.0f };
    return {
        .cell = cell,
        .position = {
            decoration.position.x - decoration.scale.x * 0.5f,
            decoration.position.y - decoration.scale.y * 0.5f,
        },
        .size = { decoration.scale.x, decoration.scale.y },
        .color = { 1.0f, 1.0f, 1.0f, 1.0f },
        .baseElevation = decoration.position.z,
        .height = decoration.scale.z,
        .pickable = false,
        .showGrid = false,
        .isEditorPreview = preview,
        .affectsCameraFit = false,
        .model = model,
        .animation = robot ? robotDriveAnimation(manifest) : noAnimation,
        .animationInstanceId = robot
            ? authoredAnimationInstance(TileType::RobotNorth, cell) ^ (uint64_t { 1 } << 61)
            : uint64_t { 0 },
        .animationCrossfades = !robot,
        .modelTransform = RenderFrameData::ModelTransform {
            .translation = decoration.position,
            .rotationRadians = decorationRotationRadians(decoration),
            .scale = decoration.scale,
            .pivot = pivot,
        },
        .editorDecorationIndex = editorIndex
            ? std::optional<uint32_t>(static_cast<uint32_t>(*editorIndex))
            : std::nullopt,
        .editorDecorationHighlight = highlight,
    };
}

Vec3 decorationLightPosition(const Puzzle::Decoration& decoration)
{
    if (!decoration.pointLight) {
        return decoration.position;
    }
    const Vec3 offset {
        decoration.pointLight->offset.x * decoration.scale.x,
        decoration.pointLight->offset.y * decoration.scale.y,
        decoration.pointLight->offset.z * decoration.scale.z,
    };
    return decoration.position + rotateEulerXyz(offset, decorationRotationRadians(decoration));
}

void appendDecorations(
    RenderFrameData& frame,
    const std::vector<Puzzle::Decoration>& decorations,
    const AssetManifest& manifest,
    const DecorationView& view)
{
    using Highlight = RenderFrameData::EditorDecorationHighlight;
    const Vec2 shift = toVec2(view.origin);
    for (std::size_t index = 0; index < decorations.size(); ++index) {
        const Puzzle::Decoration& decoration = decorations[index];
        const GridPosition3 cell {
            static_cast<int>(std::floor(decoration.position.x)) + view.origin.x,
            static_cast<int>(std::floor(decoration.position.y)) + view.origin.y,
            static_cast<int>(std::floor(decoration.position.z)),
        };
        if (view.visibleCell && *view.visibleCell && !(*view.visibleCell)(cell)) {
            continue;
        }
        if (decoration.pointLight &&
            frame.lighting.pointLightCount < RenderFrameData::pointLightCapacity) {
            const Puzzle::Decoration::PointLight& source = *decoration.pointLight;
            frame.lighting.pointLights[frame.lighting.pointLightCount++] = {
                .position = decorationLightPosition(decoration) + Vec3 { shift.x, shift.y, 0.0f },
                .color = source.color,
                .intensity = source.intensity,
                .range = source.range,
                .castsShadows = source.castsShadows,
                .shadowBias = source.shadowBias,
                .shadowOpacity = source.shadowOpacity,
                .emitterTileIndex = frame.tiles.size(),
            };
        }
        const bool selectable = view.pickFilter == DecorationPickFilter::All ||
            (view.pickFilter != DecorationPickFilter::None &&
             (view.pickFilter == DecorationPickFilter::Tile) == TileDecorations::isTileDecoration(decoration.model));
        const Highlight highlight = !selectable ? Highlight::None
            : view.selected == index ? Highlight::Selected
            : view.hovered == index ? Highlight::Hovered
                                    : Highlight::None;
        auto tile = decorationVisual(decoration, manifest, false,
            selectable ? std::optional<std::size_t>(index) : std::nullopt, highlight);
        tile.cell = cell;
        tile.position += shift;
        tile.modelTransform->translation.x += shift.x;
        tile.modelTransform->translation.y += shift.y;
        frame.tiles.push_back(tile);
    }
}

// ----------------------------------------------------------- Puzzle selector

void appendSelector(
    RenderFrameData& frame,
    const Puzzle::PuzzleSelector& selector,
    const AssetManifest& manifest,
    const std::function<PuzzleSelectorViewState(PuzzleId)>& stateFor,
    bool preview,
    bool pickable,
    std::optional<PuzzleSelectorViewState> instanceState)
{
    PuzzleSelectorViewState state;
    if (instanceState) {
        state = *instanceState;
    } else if (selector.draftId || selector.draftName) {
        state.status = PuzzleSelectorStatus::Playable;
    } else if (selector.target) {
        state = stateFor
            ? stateFor(*selector.target)
            : PuzzleSelectorViewState {
                .status = PuzzleSelectorStatus::Playable,
            };
    }
    const RenderModel model = manifest.modelIdByName(
        selectorRender::modelName(state));
    const float diameter = 0.70f;
    const float height = 0.079f;
    const Vec3 translation = toVec3(selector.cell);
    const float inset = (1.0f - diameter) * 0.5f;
    const Vec2 position { translation.x + inset, translation.y + inset };
    if (preview && pickable) {
        frame.tiles.push_back({
            .cell = selector.cell,
            .position = position,
            .size = { diameter, diameter },
            .baseElevation = translation.z,
            .height = height,
            .pickOnly = true,
            .pickOutsideBoard = true,
            .showGrid = false,
            .affectsCameraFit = false,
        });
    }
    frame.tiles.push_back({
        .cell = selector.cell,
        .position = position,
        .size = { diameter, diameter },
        .color = { 1.0f, 1.0f, 1.0f, 1.0f },
        .baseElevation = translation.z,
        .height = height,
        .pickable = pickable,
        .pickOutsideBoard = true,
        .showGrid = false,
        .isEditorPreview = preview,
        .affectsCameraFit = false,
        .interactionOutline = true,
        .model = model,
        .modelTransform = RenderFrameData::ModelTransform {
            .translation = translation,
            .scale = { 1.0f, 1.0f, 1.0f },
            .pivot = { 0.0f, 0.0f, 0.0f },
        },
    });
}

} // namespace sokoban::renderFrameParts
