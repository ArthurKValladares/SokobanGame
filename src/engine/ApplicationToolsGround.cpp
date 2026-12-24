// Making the blend masks of splat maps, and opening them to be painted.

#include "engine/ApplicationTools.hpp"

#include "engine/ContentPipeline.hpp"
#include "engine/EditorParts.hpp"
#include "engine/LinkColors.hpp"
#include "engine/Log.hpp"
#include "engine/Lookup.hpp"
#include "engine/OverworldSplatTiling.hpp"
#include "engine/Paths.hpp"
#include "engine/PuzzleCatalog.hpp"
#include "engine/PuzzleProjectStore.hpp"
#include "engine/render/CompressedTextureArtifact.hpp"
#include "engine/render/ImageData.hpp"
#include "engine/render/PngWriter.hpp"

#include <exception>
#include <span>
#include <stdexcept>
#include <utility>

namespace sokoban {
namespace {

constexpr const char* noTextureRoom = "The runtime texture descriptor heap is full.";

AssetManifest::Texture maskTexture(std::string name, std::string relativePath)
{
    return {
        .name = std::move(name),
        .path = std::move(relativePath),
        .tiling = false,
        .filter = TextureFilter::Linear,
        .colorSpace = TextureColorSpace::Linear,
        .splatWeights = true,
    };
}

// The paint a new mask starts with: what the mask it copies has, fitted to the
// board, or none.
SplatCanvas copiedPaint(const OverworldSplatTilingPlan::Copy& copy, const OverworldLayout& layout,
    const std::vector<std::filesystem::path>& roots, const AssetManifest& manifest)
{
    if (!copy.sourceTextureName.empty()) {
        const RenderTexture source = manifest.findTextureIdByName(copy.sourceTextureName);
        const auto& relative = manifest.textures().at(source.index()).path;
        for (const auto& root : roots) {
            const auto path = root / relative;
            if (!std::filesystem::exists(path)) continue;
            auto canvas = SplatCanvas::fromImage(loadRgbaImage(path));
            if (!canvas) throw std::runtime_error("Could not decode " + path.string());
            (void)canvas->resizeToBoard(layout.screenWidth, layout.screenHeight);
            return std::move(*canvas);
        }
    }
    return SplatCanvas::createForBoard(layout.screenWidth, layout.screenHeight);
}

// The masks of every puzzle of a campaign. They may be shared with the
// overworld's screens.
std::vector<std::string> puzzleMasks(const PuzzleEditor& editor)
{
    std::vector<std::string> masks;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(editor.browserRoot())) {
        if (!entry.is_regular_file() || entry.path().extension() != ".scr") continue;
        if (*entry.path().lexically_relative(editor.browserRoot()).begin() == "overworld") continue;
        if (const auto definition = editor.definitionForDocument(entry.path())) {
            for (const auto& splat : definition->groundSplats) masks.push_back(splat.mask);
        }
    }
    return masks;
}

} // namespace

bool ApplicationTools::closeSavedGroundPainting()
{
    if (splatPainter.dirty() && !splatPainter.save()) return false;
    splatPainter.close();
    return true;
}

bool ApplicationTools::roomForTextures(std::size_t count) const
{
    return manifest_.textures().size() + count <= renderer_.textureDescriptorCapacity();
}

std::vector<std::filesystem::path> ApplicationTools::assetRoots() const
{
    std::vector<std::filesystem::path> roots { sourceAssetRoot_ };
    if (!runtimeAssetRoot_.empty() && !samePath(runtimeAssetRoot_, sourceAssetRoot_)) {
        roots.push_back(runtimeAssetRoot_);
    }
    return roots;
}

bool ApplicationTools::openGroundPainting()
{
    // Painting targets the editor document, so make that document visible
    // whenever a session is opened from a tool callback.
    puzzleEditor.setEditingDocument(true);
    if (!closeSavedGroundPainting()) return false;
    puzzleEditor.setGroundAssignmentPainting(false);
    puzzleEditor.showGroundAssignmentColors() = false;
    std::optional<Puzzle::GroundSplat> selected;
    if (const auto index = puzzleEditor.selectedGroundSplatIndex()) {
        selected = puzzleEditor.groundSplats()[*index];
        auto mask = prepareGroundBlendMask(selected->mask);
        if (!mask) return false;
        if (*mask != selected->mask) {
            selected->mask = std::move(*mask);
            if (!puzzleEditor.updateGroundSplat(*index, *selected)) return false;
        }
    }
    const auto screen = puzzleEditor.overworldScreenId();
    SplatPainter::OpenRequest request {
        .documentPath = puzzleEditor.loadedDocumentPath(),
        .boardTilesWide = puzzleEditor.documentWidth(),
        .boardTilesHigh = puzzleEditor.documentHeight(),
        .sourceAssetRoot = sourceAssetRoot_,
        .runtimeAssetRoot = runtimeAssetRoot_,
    };
    if (selected) request.textureName = selected->mask;
    else if (screen) request.textureName = groundSplatMapTextureNameForOverworldScreen(*screen);
    paintedScreens_.clear();
    paintedLayout_.reset();
    if (screen && !prepareOverworldPainting(request, std::move(selected))) return false;
    if (!splatPainter.open(request, manifest_)) return false;
    RenderAssetRequirements requirements;
    for (std::size_t index = 0; index < splatPainter.mapCount(); ++index) {
        requirements.requireTexture(splatPainter.mapTexture(index));
    }
    renderer_.waitForAssets(requirements);
    // Opening may resize a mask or start one that is not on disk yet.
    uploadedPaintRevision_ = 0;
    uploadPaint();
    return true;
}

const Puzzle::Definition* ApplicationTools::groundPaintingNeighborDefinition(OverworldScreenId screen) const
{
    if (splatPainter.active() && splatPainter.documentPath() == puzzleEditor.loadedDocumentPath()) {
        if (const auto* painted = findIn(paintedScreens_, screen, &OverworldDefinitionOverride::screen)) {
            return &painted->definition;
        }
    }
    return overworldMapEditor.definition(screen);
}

// Painting on an overworld screen goes on over its edges, which takes a mask
// of its own for every screen that can be painted from here.
bool ApplicationTools::prepareOverworldPainting(
    SplatPainter::OpenRequest& request, std::optional<Puzzle::GroundSplat> selected)
{
    try {
        const bool useTopology = overworldMapEditor.loaded() && matchingOverworldEditorRoot();
        const auto folder = puzzleEditor.browserRoot() / "overworld";
        const OverworldLayout layout =
            useTopology ? overworldMapEditor.layout() : loadOverworldLayout(folder / "layout.json");
        std::vector<OverworldSplatScreen> screens;
        for (const OverworldScreenSpec& spec : layout.screens) {
            auto definition = puzzleEditor.definitionForDocument(folder / spec.file);
            if (!definition && useTopology) {
                if (const auto* draft = overworldMapEditor.definition(spec.id)) definition = *draft;
            }
            if (!definition) {
                throw std::runtime_error("Could not read overworld screen " + std::to_string(spec.id));
            }
            screens.push_back({ spec.id, spec.slot, std::move(*definition) });
        }
        const std::vector<std::string> externalMasks = puzzleMasks(puzzleEditor);
        const OverworldSplatTilingPlan plan = planOverworldSplatTiling({
            .screens = screens,
            .activeScreen = *puzzleEditor.overworldScreenId(),
            .selectedSplat = std::move(selected),
            .screenWidth = layout.screenWidth,
            .screenHeight = layout.screenHeight,
            .manifest = manifest_,
            .sourceAssetRoot = sourceAssetRoot_,
            .runtimeAssetRoot = runtimeAssetRoot_,
            .externalMaskNames = externalMasks,
        });
        if (!plan.valid) throw std::runtime_error(plan.status);
        copyMasks(plan, layout);
        assignMasks(plan, layout, useTopology);

        request.textureName = plan.maps.front().textureName;
        for (const auto& map : std::span(plan.maps).subspan(1)) {
            request.tiledMaps.push_back({ map.textureName, map.originTiles });
        }
        for (const auto& change : plan.maskChanges) {
            auto* screen = findIn(screens, change.screen, &OverworldSplatScreen::id);
            (void)editorParts::remapGroundSplat(screen->definition.groundSplats, change.before, change.after);
        }
        for (auto& screen : screens) {
            paintedScreens_.push_back({ screen.id, std::move(screen.definition) });
        }
        if (useTopology) paintedLayout_ = layout;
        log::info(log::Category::Assets) << plan.status;
        return true;
    } catch (const std::exception& error) {
        log::error(log::Category::Assets) << "Could not connect overworld blend masks: " << error.what();
        return false;
    }
}

// Shared masks can also be used by puzzles. Copies their paint before screens
// get identities of their own; never overwrites the original.
void ApplicationTools::copyMasks(const OverworldSplatTilingPlan& plan, const OverworldLayout& layout)
{
    if (!roomForTextures(plan.copies.size())) throw std::runtime_error(noTextureRoom);
    if (plan.copies.empty()) return;
    const auto roots = assetRoots();
    AssetManifestEditor manifestEditor = assetManifestEditor;
    for (const auto& copy : plan.copies) {
        const SplatCanvas canvas = copiedPaint(copy, layout, roots, manifest_);
        for (const auto& root : roots) {
            const auto path = root / copy.relativePath;
            if (std::filesystem::exists(path)) {
                throw std::runtime_error("The new blend mask already exists: " + path.string());
            }
            std::filesystem::create_directories(path.parent_path());
            writeRgbaPng(path, canvas.width(), canvas.height(), canvas.weights());
        }
        manifestEditor.add(maskTexture(copy.newTextureName, copy.relativePath));
    }
    if (!manifestEditor.save()) throw std::runtime_error(manifestEditor.status());
    assetManifestEditor = std::move(manifestEditor);
    for (const auto& copy : plan.copies) {
        (void)manifest_.addTexture(maskTexture(copy.newTextureName, copy.relativePath));
        if (!runtimeAssetRoot_.empty()) {
            invalidateCompressedTextureArtifactsForSource(runtimeAssetRoot_, copy.relativePath);
        }
    }
    if (!runtimeAssetRoot_.empty()) (void)refreshContentPackageIndex(runtimeAssetRoot_);
    renderer_.syncManifestTextures();
}

// Writes only which mask a screen uses into the latest files. Parked and
// active tile drafts remain in memory, with their edits.
void ApplicationTools::assignMasks(
    const OverworldSplatTilingPlan& plan, const OverworldLayout& layout, bool useTopology)
{
    if (plan.maskChanges.empty()) return;
    const auto fileOf = [&](OverworldScreenId screen) -> const std::filesystem::path& {
        return findIn(layout.screens, screen, &OverworldScreenSpec::id)->file;
    };
    std::optional<std::filesystem::path> runtimeCampaign;
    if (!puzzleEditor.runtimeCampaignRoot().empty() &&
        samePath(puzzleEditor.browserRoot(), puzzleEditor.sourceCampaignRoot())) {
        runtimeCampaign = puzzleEditor.runtimeCampaignRoot();
    }
    const auto result = PuzzleProjectStore::transact(puzzleEditor.browserRoot(), runtimeCampaign,
        [&](const std::filesystem::path& root) {
            for (const auto& change : plan.maskChanges) {
                const auto path = root / "overworld" / fileOf(change.screen);
                if (!std::filesystem::is_regular_file(path)) continue;
                auto definition = Puzzle::loadDefinitionFromFile(path);
                if (editorParts::remapGroundSplat(definition.groundSplats, change.before, change.after)) {
                    editorParts::writeBoard(path, definition);
                }
            }
        });
    if (!result.succeeded) throw std::runtime_error(result.message);
    for (const auto& change : plan.maskChanges) {
        (void)puzzleEditor.remapGroundSplatMask(
            puzzleEditor.browserRoot() / "overworld" / fileOf(change.screen), change.before, change.after);
        if (useTopology) {
            (void)overworldMapEditor.remapGroundSplatMask(change.screen, change.before, change.after);
        }
    }
}

bool ApplicationTools::createGroundSplatMap()
{
    const std::optional<PuzzleId> puzzle = puzzleIdFromPath(puzzleEditor.loadedDocumentPath());
    const std::optional<OverworldScreenId> screen = puzzleEditor.overworldScreenId();
    if (!puzzle && !screen) {
        log::warning(log::Category::Assets)
            << "Save the document as a puzzle or overworld screen "
               "before painting the ground.";
        return false;
    }
    if (splatPainter.dirty() && !splatPainter.save()) return false;

    const auto& splats = puzzleEditor.groundSplats();
    std::string texture = screen ? groundSplatMapTextureNameForOverworldScreen(*screen)
                                 : groundSplatMapTextureNameForPuzzle(*puzzle);
    std::string path = screen ? groundSplatMapAssetPathForOverworldScreen(*screen)
                              : groundSplatMapAssetPathForPuzzle(*puzzle);
    std::string name = "Ground";
    if (!splats.empty()) {
        const std::string prefix = texture;
        std::size_t suffix = 1;
        do {
            texture = prefix + "_" + std::to_string(suffix);
            name = "Ground " + std::to_string(suffix + 1);
            ++suffix;
        } while (!manifest_.findTextureIdByName(texture).isNone() ||
            contains(splats, name, &Puzzle::GroundSplat::name));
        path = "custom/textures/" + texture + ".png";
    }
    const CreatedSplatMap created = createBlankSplatMapAt(std::move(path),
        puzzleEditor.documentWidth(), puzzleEditor.documentHeight(), sourceAssetRoot_, runtimeAssetRoot_);
    log::info(log::Category::Assets) << created.message;
    if (!created.created) return false;
    if (manifest_.findTextureIdByName(texture).isNone() && !registerMask(texture, created.relativePath)) {
        return false;
    }

    // A second map starts with the materials of the selected one.
    const auto* selected = puzzleEditor.selectedGroundSplat();
    Puzzle::GroundSplat splat = selected ? *selected : Puzzle::GroundSplat {
        .base = std::string(groundSplatBaseTextureName),
        .detail = std::string(groundSplatDetailTextureName),
        .texture2 = std::string(groundSplatTexture2Name),
        .texture3 = std::string(groundSplatTexture3Name),
    };
    splat.name = std::move(name);
    splat.mask = std::move(texture);
    splat.paintedMask = {};
    // A color of its own to assign ground with; authors can change it later.
    linkColors::Keys taken;
    for (const auto& other : splats) taken.insert(linkColors::key(other.color));
    splat.color = linkColors::unusedFrom(0x40bf59, taken);
    if (!puzzleEditor.addGroundSplat(std::move(splat))) return false;
    splatPainter.close();
    puzzleEditor.setGroundAssignmentPainting(true);
    return true;
}

bool ApplicationTools::createGroundBlendMask()
{
    const auto index = puzzleEditor.selectedGroundSplatIndex();
    if (!index) {
        log::warning(log::Category::Assets)
            << "Select or add a splat map before creating its blend mask.";
        return false;
    }
    Puzzle::GroundSplat edited = puzzleEditor.groundSplats()[*index];
    if (splatPainter.dirty() && !splatPainter.save()) return false;
    const CreatedSplatMap created = createUniqueMask(edited.mask);
    if (!created.created) {
        log::error(log::Category::Assets) << "Could not create a blend mask: " << created.message;
        return false;
    }
    log::info(log::Category::Assets) << created.message;
    if (!registerMask(created.textureName, created.relativePath)) return false;
    edited.mask = created.textureName;
    return puzzleEditor.updateGroundSplat(*index, edited) && openGroundPainting();
}

CreatedSplatMap ApplicationTools::createUniqueMask(const std::string& namePrefix) const
{
    if (!roomForTextures(1)) return { .message = noTextureRoom };
    return createUniqueBlankSplatMap(namePrefix, puzzleEditor.documentWidth(),
        puzzleEditor.documentHeight(), sourceAssetRoot_, runtimeAssetRoot_, manifest_);
}

// The texture to paint for a splat map's mask. An imported picture, which may
// be used for something else as well, gets a copy that holds paint.
std::optional<std::string> ApplicationTools::prepareGroundBlendMask(std::string_view textureName)
{
    try {
        const RenderTexture texture = manifest_.findTextureIdByName(textureName);
        if (texture.isNone()) throw std::runtime_error("The selected blend mask is not registered.");
        const auto& entry = manifest_.textures().at(texture.index());
        if (entry.splatWeights || entry.name.starts_with(groundSplatMapTextureName)) return entry.name;
        const auto relative = portablePath(entry.path);
        if (relative.empty() || relative.has_root_path() || *relative.begin() == "..") {
            throw std::runtime_error("The selected blend mask has an invalid asset path.");
        }
        std::filesystem::path source = sourceAssetRoot_ / relative;
        if (!std::filesystem::exists(source) && !runtimeAssetRoot_.empty()) source = runtimeAssetRoot_ / relative;
        const auto imported = SplatCanvas::fromImage(loadRgbaImage(source));
        if (!imported) throw std::runtime_error("Could not decode the selected blend mask.");
        const CreatedSplatMap created = createUniqueMask("GroundSplatMapImported");
        if (!created.created) throw std::runtime_error(created.message);
        for (const auto& root : assetRoots()) {
            writeRgbaPng(root / created.relativePath,
                imported->width(), imported->height(), imported->weights());
        }
        if (!runtimeAssetRoot_.empty()) (void)refreshContentPackageIndex(runtimeAssetRoot_);
        if (!registerMask(created.textureName, created.relativePath)) return std::nullopt;
        return created.textureName;
    } catch (const std::exception& error) {
        log::error(log::Category::Assets) << "Could not prepare blend mask: " << error.what();
        return std::nullopt;
    }
}

// Adds a new mask to the source manifest and to the running game's.
bool ApplicationTools::registerMask(const std::string& name, const std::string& relativePath)
{
    if (!roomForTextures(1)) {
        log::error(log::Category::Assets) << "Could not register " << name << ": " << noTextureRoom;
        return false;
    }
    const AssetManifest::Texture entry = maskTexture(name, relativePath);
    assetManifestEditor.add(entry);
    if (!assetManifestEditor.save()) {
        log::error(log::Category::Assets)
            << "Could not write " << name << " to the source manifest: " << assetManifestEditor.status();
        return false;
    }
    if (manifest_.addTexture(entry).isNone()) {
        log::error(log::Category::Assets) << "Could not register " << name << ".";
        return false;
    }
    renderer_.syncManifestTextures();
    return true;
}

void ApplicationTools::uploadPaint()
{
    if (!splatPainter.active() || splatPainter.revision() == uploadedPaintRevision_) return;
    try {
        bool uploaded = true;
        for (std::size_t index = 0; index < splatPainter.mapCount(); ++index) {
            uploaded &= renderer_.updateTexture(
                splatPainter.mapTexture(index), splatPainter.mapCanvas(index).toImage());
        }
        if (uploaded) uploadedPaintRevision_ = splatPainter.revision();
    } catch (const std::exception& error) {
        log::error(log::Category::Assets)
            << "Could not upload the painted splat map: " << error.what();
    }
}

} // namespace sokoban
