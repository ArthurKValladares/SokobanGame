#include "engine/AnimationCatalog.hpp"
#include "engine/AssetManifest.hpp"
#include "engine/BoardGroundGeometry.hpp"
#include "engine/CampaignMetadata.hpp"
#include "engine/ContentPipelineParts.hpp"
#include "engine/DemoList.hpp"
#include "engine/Localization.hpp"
#include "engine/LocalizationConfig.hpp"
#include "engine/Log.hpp"
#include "engine/OverworldMap.hpp"
#include "engine/PathText.hpp"
#include "engine/Paths.hpp"
#include "engine/Puzzle.hpp"
#include "engine/PuzzleCatalog.hpp"
#include "engine/TileThumbnailPaths.hpp"
#include "engine/TileTypes.hpp"
#include "engine/render/GltfMesh.hpp"
#include "engine/render/SelectorRenderConfig.hpp"
#include "engine/render/ShaderCatalog.hpp"
#include "engine/ui/UiConfig.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <system_error>
#include <unordered_set>
#include <utility>

namespace sokoban {
namespace fs = std::filesystem;

namespace contentPipeline {

fs::path normalizedRelativePath(const fs::path& path, std::string_view label)
{
    const fs::path normalized = path.lexically_normal();
    if (normalized.empty() || normalized.is_absolute() || normalized.has_root_path()) {
        throw std::runtime_error(std::string(label) + " must be a non-empty relative path: " + path.string());
    }
    if (*normalized.begin() == "..") {
        throw std::runtime_error(std::string(label) + " escapes its content root: " + path.string());
    }
    return normalized;
}

fs::path canonicalRoot(const fs::path& root, std::string_view label)
{
    std::error_code error;
    fs::path result = fs::weakly_canonical(root, error);
    if (error || !fs::is_directory(result)) {
        throw std::runtime_error(std::string(label) + " directory is unavailable: " + root.string());
    }
    return result;
}

bool isWithin(const fs::path& root, const fs::path& candidate)
{
    const fs::path relative = candidate.lexically_relative(root);
    return relative.empty() ? candidate == root : *relative.begin() != "..";
}

fs::path sourceFile(const fs::path& root, const fs::path& relative, std::string_view label, bool allowMissing)
{
    std::error_code error;
    fs::path file = fs::weakly_canonical(root / normalizedRelativePath(relative, label), error);
    if (error || !isWithin(root, file)) {
        throw std::runtime_error(std::string(label) + " escapes its content root: " + relative.string());
    }
    if (fs::is_regular_file(file)) return file;
    if (allowMissing && !fs::exists(file)) return {};
    throw std::runtime_error(std::string(label) + " is missing: " + file.string());
}

bool isNoticeFile(const fs::path& path)
{
    constexpr std::array<std::string_view, 10> names { "license", "license.txt", "ofl.txt", "copying",
        "copying.txt", "readme", "readme.txt", "readme.html", "copyright", "copyright.txt" };
    return std::ranges::find(names, lowercase(path.filename().string())) != names.end();
}

} // namespace contentPipeline

namespace {

using namespace contentPipeline;

class InventoryBuilder {
public:
    explicit InventoryBuilder(const ContentSourceRoots& roots)
        : roots_ {
              canonicalRoot(roots.assets, "asset source"),
              canonicalRoot(roots.campaign, "campaign source"),
              canonicalRoot(roots.shaders, "shader source"),
          }
        , manifest_(AssetManifest::loadFromFile(roots_.assets / "manifest.json"))
    {
    }

    ContentInventory build()
    {
        addInterfaceAssets();
        checkAnimationCatalog();
        addManifestAssets();
        addTileThumbnails();
        addCampaign();
        addShaders();

        inventory_.files.reserve(files_.size());
        for (auto& [key, file] : files_) {
            file.size = fs::file_size(file.source);
            inventory_.totalBytes += file.size;
            inventory_.files.push_back(std::move(file));
        }
        std::ranges::sort(inventory_.groundGeometrySources, {},
            [](const ContentGroundGeometrySource& source) { return source.source.generic_string(); });
        return std::move(inventory_);
    }

private:
    void addFile(const fs::path& sourceRoot, const fs::path& relative, const fs::path& destination,
        std::string_view label, bool includeNotices = true)
    {
        const fs::path safeDestination = normalizedRelativePath(destination, "content destination");
        const fs::path source = sourceFile(sourceRoot, relative, label);
        const auto [it, inserted] = files_.try_emplace(
            pathKey(safeDestination), ContentFile { .source = source, .destination = safeDestination });
        if (!inserted && it->second.source != source) {
            throw std::runtime_error("multiple content files map to " + safeDestination.generic_string());
        }
        if (includeNotices) addNotices(sourceRoot, source.parent_path());
    }

    void addNotices(const fs::path& root, fs::path directory)
    {
        for (; isWithin(root, directory) && directory != root; directory = directory.parent_path()) {
            // An earlier asset in this directory already collected its
            // notices and those of every ancestor up to this source root.
            if (!noticeDirectories_.emplace(root, directory).second) return;
            for (const auto& entry : fs::directory_iterator(directory)) {
                if (!isNoticeFile(entry.path()) || !entry.is_regular_file()) continue;
                const fs::path relative = entry.path().lexically_relative(root);
                addFile(root, relative, relative, "content notice", false);
            }
        }
    }

    void addTextureSource(TextureSourceIdentity identity)
    {
        if (textureSourceKeys_.insert(textureSourceIdentityKey(identity)).second) {
            inventory_.textureSources.push_back(std::move(identity));
        }
    }

    // An asset at the same place in the package, along with all that it needs
    // itself if it is a model.
    void addAsset(const fs::path& path, std::string_view label)
    {
        const fs::path relative = normalizedRelativePath(path, label);
        addFile(roots_.assets, relative, relative, label);
        const std::string extension = lowercase(relative.extension().string());
        if (extension != ".gltf" && extension != ".glb") return;
        if (!inspectedGltf_.insert(pathKey(relative)).second) return;

        const GltfAssetDependencies dependencies =
            inspectGltfAssetDependencies(sourceFile(roots_.assets, relative, label));
        // Stage every external dependency, including images that are present
        // but currently unused. A package should never depend on whether a
        // future material edit happens to make an already-authored image live.
        for (const fs::path& file : externalGltfFiles(dependencies, relative)) {
            addFile(roots_.assets, file, file,
                "external glTF dependency referenced by " + relative.string());
        }
        for (ResolvedMaterialTexture& texture : materialTextures(dependencies, relative, label)) {
            addTextureSource(texture.identity);
            inventory_.materialTextures.push_back(std::move(texture));
        }
    }

    // What the game needs whatever the manifest lists.
    void addInterfaceAssets()
    {
        addFile(roots_.assets, "manifest.json", "manifest.json", "asset manifest");
        addFile(roots_.assets, "animation_catalog.json", "animation_catalog.json", "animation catalog");
        for (const auto& font : config::uiFonts) {
            addAsset(font.path, "UI font");
            addAsset(font.license, "UI font license");
        }
        // SVG prompts are compiled into the UI. Only their license ships as a file.
        addAsset("kenney_input-prompts_1.5/License.txt", "Kenney Input Prompts license");
        for (const std::string_view tag : config::shippedLanguages) addLanguage(tag);
    }

    // Language files are checked here as well as copied: a key the registry no
    // longer has, or a placeholder that differs from the English, fails the
    // build instead of reaching a player.
    void addLanguage(std::string_view tag)
    {
        const fs::path relative = fs::path(config::localizationDirectory) / (std::string(tag) + ".json");
        const std::string label = "language file '" + std::string(tag) + "'";
        addAsset(relative, label);
        LanguageParseResult language = loadLanguageCatalog(sourceFile(roots_.assets, relative, label));
        if (language.ok() && language.catalog.tag != tag) {
            language.problems.push_back(
                "\"language\" is " + language.catalog.tag + ", not " + std::string(tag));
        }
        if (language.ok()) return;
        std::string message = label + " (" + relative.generic_string() + ") is not valid:";
        for (const std::string& problem : language.problems) message += "\n  " + problem;
        throw std::runtime_error(message);
    }

    // Missing code-owned use IDs, stale IDs, clip names that no longer exist
    // and changed clips fail the build instead of reaching a shipped runtime.
    void checkAnimationCatalog() const
    {
        const auto catalog =
            AnimationCatalog::loadFromFile(roots_.assets / "animation_catalog.json", manifest_);
        for (std::size_t i = 0; i < manifest_.animations().size(); ++i) {
            const AssetManifest::Animation& definition = manifest_.animations()[i];
            const float listed = catalog.clipDuration(RenderAnimation { static_cast<uint32_t>(i + 1) });
            const float actual = loadGltfAnimationClip(
                sourceFile(roots_.assets, definition.path, "animation '" + definition.name + "'"),
                animationIndexFromManifestClip(definition.clip)).durationSeconds;
            if (std::abs(actual - listed) > 0.0001f) {
                throw std::runtime_error("animation catalog duration for '" + definition.name +
                    "' is stale: catalog=" + std::to_string(listed) + ", source=" + std::to_string(actual));
            }
        }
    }

    void addManifestAssets()
    {
        for (const auto& texture : manifest_.textures()) {
            const std::string label = "texture '" + texture.name + "'";
            addAsset(texture.path, label);
            addTextureSource(
                manifestTextureSourceIdentity(texture, normalizedRelativePath(texture.path, label)));
        }
        for (const auto& model : manifest_.models()) {
            addAsset(model.path, "model '" + model.name + "'");
            for (const auto& attachment : model.attachments) {
                addAsset(attachment.path, "attachment on model '" + model.name + "'");
            }
        }
        for (const auto& animation : manifest_.animations()) {
            addAsset(animation.path, "animation '" + animation.name + "'");
        }
        for (const auto& soundSet : manifest_.soundSets()) {
            const std::string label = "sound set '" + soundSet.name + "'";
            for (const auto& file : soundSet.files) {
                // Sound sets may be authored before their files are chosen.
                // AudioSystem already skips missing sounds at runtime. Still
                // validate containment, including symlinks, before skipping.
                if (sourceFile(roots_.assets, file, label, true).empty()) {
                    log::warning(log::Category::Audio)
                        << "Skipping missing file for " << label << ": " << file;
                } else {
                    addAsset(file, label);
                }
            }
        }
        for (const auto& music : manifest_.musicTracks()) {
            addAsset(music.file, "music for puzzle " + std::to_string(music.puzzle));
        }
    }

    // Baked pictures of the tiles, for the Maker's palette. The manifest does
    // not name them, since the game does not load them as assets. A bake
    // writes to the source tree and to the staged one, which is made anew by
    // the next launch, so without this they would be gone by then.
    //
    // Missing files are skipped rather than fatal, unlike manifest assets:
    // before the first bake there is nothing to copy, and the palette then
    // shows a coloured square. They need no notices, being our own.
    void addTileThumbnails()
    {
        const auto add = [&](const fs::path& relative) {
            std::error_code error;
            if (fs::is_regular_file(roots_.assets / relative, error)) {
                addFile(roots_.assets, relative, relative, "tile thumbnail", false);
            }
        };
        for (const TileTypeDefinition& definition : tileTypeDefinitions()) {
            if (tileThumbnails::shouldBake(definition.type)) add(tileThumbnails::assetPathFor(definition.type));
        }
        for (const GroundBodySet rock : groundBodySets) {
            if (rock != GroundBodySet::Classic) add(tileThumbnails::assetPathFor(rock));
        }
    }

    void addCampaign()
    {
        const fs::path& root = roots_.campaign;
        if (fs::exists(root / "campaign.json")) {
            (void)shippedCampaignName(root);
            addFile(root, "campaign.json", "campaign/campaign.json", "campaign metadata");
        }
        for (const std::string_view modelName : selectorRender::modelNames) {
            if (!manifest_.findModelIdByName(modelName)) {
                throw std::runtime_error("overworld selectors require all flag A/B playable, solved, "
                                         "and unavailable manifest models");
            }
        }

        const PuzzleCatalog catalog = loadPuzzleCatalog(root, PuzzleCatalogEntries::RejectUnrelated);
        if (catalog.puzzles.empty()) {
            throw std::runtime_error("No playable puzzles were found in " + pathText(root));
        }
        if (fs::exists(demoListPath(root))) addDemoList(catalog);
        if (fs::is_regular_file(root / "overworld" / "layout.json")) addOverworld(catalog);
        else addOldOverworld(catalog);
        for (const auto& entry : catalog.puzzles) addPuzzle(entry);
    }

    // What makes the package a demo.
    void addDemoList(const PuzzleCatalog& catalog)
    {
        const fs::path file = demoListPath(roots_.campaign);
        for (const DemoGroup& group : loadDemoList(file, true).groups) {
            for (const DemoLevel& level : group.levels) {
                if (!catalog.find({ level.number })) {
                    throw std::runtime_error("the demo's level '" + level.name + "' has no board: " + pathText(file));
                }
            }
        }
        addFile(roots_.campaign, file.filename(), "campaign" / file.filename(), "demo levels");
    }

    // What a board of the campaign needs, whichever kind it is.
    void addBoard(const Puzzle& board, const fs::path& path, const fs::path& relative, bool composed = false)
    {
        for (const Puzzle::Decoration& decoration : board.decorations()) {
            if (!manifest_.findModelIdByName(decoration.model)) {
                throw std::runtime_error("puzzle decoration references unknown manifest model '" +
                    decoration.model + "': " + path.string());
            }
        }
        if (boardHasLegacyGroundGeometry(board, manifest_)) {
            inventory_.groundGeometrySources.push_back({ relative, composed });
        }
    }

    static void requireOverworld(const Puzzle& board, const fs::path& path)
    {
        if (board.selectors().empty()) {
            throw std::runtime_error("overworld must contain at least one puzzle selector: " + path.string());
        }
        if (!board.ends().empty()) {
            throw std::runtime_error("end tiles are not allowed in the overworld: " + path.string());
        }
    }

    void addOverworld(const PuzzleCatalog& catalog)
    {
        const fs::path root = roots_.campaign / "overworld";
        const fs::path target = "campaign/overworld";
        const fs::path layout = "layout.json";
        const auto map = OverworldMap::load(root);
        addFile(root, layout, target / layout, "overworld layout");
        for (const OverworldScreenRuntime& screen : map.screens()) {
            addFile(root, screen.file, target / screen.file, "overworld component screen");
        }
        addBoard(map.board(), root / layout, "overworld" / layout, true);
        requireOverworld(map.board(), root / layout);
        map.validatePuzzleSelectors(catalog.ids(), OverworldValidationMode::Structural);
    }

    // The overworld was one board in a file of its own.
    void addOldOverworld(const PuzzleCatalog& catalog)
    {
        const fs::path relative = "overworld.scr";
        const fs::path path = roots_.campaign / relative;
        if (!fs::is_regular_file(path)) {
            throw std::runtime_error("overworld screen or layout is missing: " + path.string());
        }
        const Puzzle board = Puzzle::loadFromFile(path);
        addFile(roots_.campaign, relative, "campaign" / relative, "overworld screen");
        addBoard(board, path, relative);
        requireOverworld(board, path);
        for (const Puzzle::PuzzleSelector& selector : board.selectors()) {
            // Project mutations preserve orphaned flags so they can be
            // reassigned or removed in the editor after the game starts.
            // They do not count toward playable-screen coverage.
            if (selector.target && !catalog.find(*selector.target)) {
                throw std::runtime_error("overworld selector " + std::to_string(selector.id) +
                    " targets missing puzzle " + std::to_string(selector.target->value) + ": " + pathText(path));
            }
        }
    }

    void addPuzzle(const PuzzleCatalog::Entry& entry)
    {
        const Puzzle board = Puzzle::loadFromFile(entry.path);
        if (!board.selectors().empty()) {
            throw std::runtime_error(
                "Puzzle selectors are only allowed in the overworld: " + pathText(entry.path));
        }
        const fs::path relative = entry.path.lexically_relative(roots_.campaign);
        const fs::path target = puzzleFilePath("campaign", entry.id);
        addFile(roots_.campaign, relative, target, "puzzle");
        addBoard(board, entry.path, relative);
        const fs::path metadata = puzzleMetadataPath(entry.path);
        if (fs::is_regular_file(metadata)) {
            addFile(roots_.campaign, metadata.lexically_relative(roots_.campaign),
                puzzleMetadataPath(target), "puzzle metadata");
        }
    }

    // A catalog entry whose module is not on disk throws out of sourceFile
    // ("compiled shader is missing: ..."), so the build fails here rather
    // than the game failing at launch. The false is includeNotices: the
    // generated SPIR-V tree has no licence files to carry.
    void addShaders()
    {
        for (const std::string_view shader : shaderCatalog::sources) {
            const std::string compiled = shaderCatalog::compiledName(shader);
            addFile(roots_.shaders, compiled, fs::path("shaders") / compiled, "compiled shader", false);
        }
    }

    ContentSourceRoots roots_;
    AssetManifest manifest_;
    ContentInventory inventory_;
    // By pathKey of their destination.
    std::map<std::string, ContentFile> files_;
    std::set<std::pair<fs::path, fs::path>> noticeDirectories_;
    std::unordered_set<std::string> inspectedGltf_;
    std::unordered_set<std::string> textureSourceKeys_;
};

} // namespace

ContentInventory collectContentInventory(const ContentSourceRoots& roots)
{
    return InventoryBuilder(roots).build();
}

} // namespace sokoban
