#include "engine/AssetManifestEditor.hpp"

#include "engine/AtomicFile.hpp"
#include "engine/ContentPipeline.hpp"
#include "engine/Lookup.hpp"
#include "engine/TileTypes.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cwctype>
#include <stdexcept>
#include <utility>

namespace sokoban {
namespace {

using Json = nlohmann::ordered_json;

bool samePath(
    const std::filesystem::path& left,
    const std::filesystem::path& right)
{
    if (left.empty() || right.empty()) {
        return false;
    }
    // A replacement breaks hard links, so equivalent inodes at distinct
    // filenames still need publication. Resolve path aliases instead.
    const auto leftAbsolute = std::filesystem::absolute(left);
    const auto rightAbsolute = std::filesystem::absolute(right);
    auto leftKey = (std::filesystem::weakly_canonical(leftAbsolute.parent_path()) /
        leftAbsolute.filename()).native();
    auto rightKey = (std::filesystem::weakly_canonical(rightAbsolute.parent_path()) /
        rightAbsolute.filename()).native();
#ifdef _WIN32
    const auto foldCase = [](wchar_t character) {
        return static_cast<wchar_t>(std::towlower(character));
    };
    std::ranges::transform(leftKey, leftKey.begin(), foldCase);
    std::ranges::transform(rightKey, rightKey.begin(), foldCase);
#endif
    return leftKey == rightKey;
}

template <typename Item>
std::string uniqueName(const std::string& base, const std::vector<Item>& items)
{
    std::string name = base;
    for (std::size_t suffix = 2; contains(items, name, &Item::name); ++suffix) {
        name = base + std::to_string(suffix);
    }
    return name;
}

// Only what differs from the default is written, so an entry that was not
// edited goes back byte for byte.
Json toJson(const AssetManifest::Texture& texture)
{
    Json entry {
        { "name", texture.name },
        { "path", texture.path },
    };
    if (texture.tiling) entry["tiling"] = true;
    if (texture.filter == TextureFilter::Linear) entry["filter"] = "linear";
    if (texture.colorSpace == TextureColorSpace::Linear) entry["colorSpace"] = "linear";
    if (texture.splatWeights) entry["splatWeights"] = true;
    return entry;
}

// Null for the materials authored in the glTF.
Json materialJson(const AssetManifest::Model& model)
{
    switch (model.materialMode) {
    case ModelMaterialMode::Untextured:
        return { { "mode", "none" } };
    case ModelMaterialMode::SingleTexture:
        return { { "mode", "texture" }, { "texture", model.materialTextureName } };
    case ModelMaterialMode::PrimitiveMaterials: {
        Json slots = Json::array();
        for (const auto& material : model.primitiveMaterials) {
            Json slot { { "texture", material.textureName } };
            if (material.scrollV) slot["scrollV"] = true;
            slots.push_back(std::move(slot));
        }
        return { { "mode", "primitive-materials" }, { "slots", std::move(slots) } };
    }
    case ModelMaterialMode::Auto:
        break;
    }
    return nullptr;
}

Json toJson(const AssetManifest::Model& model)
{
    Json entry {
        { "name", model.name },
        { "path", model.path },
    };
    if (model.geometry == ModelGeometry::Skinned) entry["geometry"] = "skinned";
    if (Json material = materialJson(model); !material.is_null()) entry["material"] = std::move(material);
    if (model.preserveAspectRatio) entry["preserveAspectRatio"] = true;
    if (model.preserveSourceScale) entry["preserveSourceScale"] = true;
    if (model.rotateHalfTurn) entry["rotateHalfTurn"] = true;
    for (const auto& attachment : model.attachments) {
        Json item {
            { "path", attachment.path },
            { "node", attachment.node },
        };
        if (attachment.rotateHalfTurn) item["rotateHalfTurn"] = true;
        entry["attachments"].push_back(std::move(item));
    }
    if (model.playerRole || model.enemyRole) entry["role"] = model.playerRole ? "player" : "enemy";
    return entry;
}

Json toJson(const AssetManifest::Animation& animation)
{
    Json entry {
        { "name", animation.name },
        { "path", animation.path },
    };
    if (animation.clip != 0) entry["clip"] = animation.clip;
    if (!animation.role.empty()) entry["role"] = animation.role;
    return entry;
}

Json toJson(const AssetManifest::TileEntry& tile)
{
    Json entry { { "tile", tileTypeName(tile.tile) } };
    if (!tile.modelName.empty()) entry["model"] = tile.modelName;
    if (tile.scale != 1.0f) entry["scale"] = tile.scale;
    return entry;
}

Json toJson(const AssetManifest::SoundSet& sound)
{
    Json entry {
        { "name", sound.name },
        { "files", sound.files },
    };
    if (sound.volume != 1.0f) entry["volume"] = sound.volume;
    if (sound.atmosphere) {
        entry["atmosphere"] = {
            { "source", sound.atmosphere->source == AssetManifest::AtmosphericSource::Portal
                ? "portal" : "conveyor" },
            { "audibleDistanceTiles", sound.atmosphere->audibleDistanceTiles },
            { "fullVolumeDistanceTiles", sound.atmosphere->fullVolumeDistanceTiles },
            { "falloffExponent", sound.atmosphere->falloffExponent },
        };
    }
    return entry;
}

Json toJson(const AssetManifest::MusicTrack& track)
{
    Json entry { { "file", track.file } };
    if (track.character) {
        entry["character"] = characterTypeName(*track.character);
    } else {
        entry["puzzle"] = track.puzzle;
    }
    if (track.volume != 1.0f) entry["volume"] = track.volume;
    return entry;
}

template <class Item>
Json listJson(const std::vector<Item>& items)
{
    Json entries = Json::array();
    for (const Item& item : items) entries.push_back(toJson(item));
    return entries;
}

} // namespace

std::filesystem::path AssetManifestEditor::soundFilePath(std::string_view file) const
{
    const std::filesystem::path relative(file);
    if (relative.empty() || relative.has_root_path()) {
        throw std::runtime_error("Choose a sound file relative to the assets folder.");
    }
    const auto root = std::filesystem::canonical(filePath_.parent_path());
    const auto absolute = std::filesystem::weakly_canonical(root / relative);
    const auto contained = absolute.lexically_relative(root);
    if (contained.empty() || *contained.begin() == "..") {
        throw std::runtime_error("Sound file escapes the assets folder.");
    }
    if (!std::filesystem::is_regular_file(absolute)) {
        throw std::runtime_error("Sound file is missing: " + relative.string());
    }
    return absolute;
}

bool AssetManifestEditor::chooseSoundFile(
    std::size_t soundIndex,
    std::size_t fileIndex,
    const std::filesystem::path& selected)
{
    try {
        auto& sounds = list<AssetManifest::SoundSet>();
        if (soundIndex >= sounds.size() || fileIndex > sounds[soundIndex].files.size()) {
            throw std::out_of_range("sound file selection no longer matches the document");
        }
        const auto source = std::filesystem::canonical(selected);
        if (!std::filesystem::is_regular_file(source)) {
            throw std::runtime_error("selected sound is not a regular file");
        }
        const auto root = std::filesystem::canonical(filePath_.parent_path());
        auto relative = source.lexically_relative(root);
        if (relative.empty() || relative.has_root_path() || *relative.begin() == "..") {
            const auto importDirectory = root / "custom/audio";
            const auto canonicalImport = std::filesystem::weakly_canonical(importDirectory);
            const auto contained = canonicalImport.lexically_relative(root);
            if (contained.empty() || contained.has_root_path() || *contained.begin() == "..") {
                throw std::runtime_error("audio import folder escapes the assets folder");
            }
            std::filesystem::create_directories(canonicalImport);
            auto destination = canonicalImport / source.filename();
            for (std::size_t suffix = 2; std::filesystem::exists(destination); ++suffix) {
                destination = canonicalImport /
                    (source.stem().string() + "_" + std::to_string(suffix) + source.extension().string());
            }
            std::filesystem::copy_file(source, destination);
            relative = destination.lexically_relative(root);
        }
        const std::string file = relative.generic_string();
        auto& files = sounds[soundIndex].files;
        if (fileIndex == files.size()) files.emplace_back();
        files[fileIndex] = file;
        markChanged();
        status_ = "Selected " + file;
        return true;
    } catch (const std::exception& error) {
        status_ = "Sound selection failed: " + std::string(error.what());
        return false;
    }
}

void AssetManifestEditor::initialize(
    std::filesystem::path filePath,
    std::filesystem::path runtimePath)
{
    runtimePath_ = std::move(runtimePath);
    (void)load(std::move(filePath));
}

bool AssetManifestEditor::load(std::filesystem::path filePath)
{
    try {
        const AssetManifest manifest = AssetManifest::loadFromFile(filePath);
        filePath_ = std::move(filePath);
        items_ = {
            manifest.textures(),
            manifest.models(),
            manifest.animations(),
            manifest.tileEntries(),
            manifest.soundSets(),
            manifest.musicTracks(),
        };
        dirty_ = false;
        status_ = "Loaded " + filePath_.string();
        return true;
    } catch (const std::exception& error) {
        status_ = "Load failed: " + std::string(error.what());
        return false;
    }
}

bool AssetManifestEditor::reload()
{
    if (filePath_.empty()) {
        status_ = "Reload failed: no manifest path is configured.";
        return false;
    }
    return load(filePath_);
}

bool AssetManifestEditor::validate()
{
    try {
        (void)AssetManifest::parse(serialize());
        status_ = "Manifest is valid.";
        return true;
    } catch (const std::exception& error) {
        status_ = "Validation failed: " + std::string(error.what());
        return false;
    }
}

bool AssetManifestEditor::save()
{
    try {
        if (filePath_.empty()) {
            throw std::runtime_error("no manifest path is configured");
        }
        const std::string contents = serialize();
        (void)AssetManifest::parse(contents);

        if (!runtimePath_.empty() && !samePath(filePath_, runtimePath_)) {
            publishAssetManifest(filePath_, runtimePath_, contents);
        } else {
            atomicFile::write(filePath_, contents);
        }
        dirty_ = false;
        status_ = "Saved " + filePath_.string();
        return true;
    } catch (const std::exception& error) {
        dirty_ = true;
        status_ = "Save failed: " + std::string(error.what());
        return false;
    }
}

std::string AssetManifestEditor::serialize() const
{
    Json root = Json::object();
    root["format"] = 2;
    root["textures"] = listJson(textures());
    root["models"] = listJson(models());
    root["animations"] = listJson(animations());
    root["tiles"] = listJson(tileEntries());
    root["sounds"] = listJson(soundSets());
    root["music"] = listJson(musicTracks());
    return root.dump(2) + '\n';
}

void AssetManifestEditor::markChanged()
{
    dirty_ = true;
    status_.clear();
}

void AssetManifestEditor::addTexture()
{
    add(AssetManifest::Texture { .name = uniqueName("Texture", textures()), .path = "textures/texture.png" });
}

void AssetManifestEditor::addModel()
{
    add(AssetManifest::Model { .name = uniqueName("Model", models()), .path = "models/model.gltf" });
}

void AssetManifestEditor::addAnimation()
{
    add(AssetManifest::Animation {
        .name = uniqueName("Animation", animations()), .path = "animations/animation.glb" });
}

void AssetManifestEditor::addTile()
{
    // The first tile without a visual, or a second one for the ground.
    const auto unused = std::ranges::find_if(tileTypeDefinitions(), [&](const TileTypeDefinition& definition) {
        return !contains(tileEntries(), definition.type, &AssetManifest::TileEntry::tile);
    });
    add(AssetManifest::TileEntry {
        .tile = unused == tileTypeDefinitions().end() ? TileType::Ground : unused->type });
}

void AssetManifestEditor::addSoundSet()
{
    add(AssetManifest::SoundSet { .name = uniqueName("sound", soundSets()) });
}

void AssetManifestEditor::addMusicTrack()
{
    int puzzle = 0;
    while (std::ranges::any_of(musicTracks(), [&](const AssetManifest::MusicTrack& track) {
        return !track.character && track.puzzle == puzzle;
    })) {
        ++puzzle;
    }
    add(AssetManifest::MusicTrack { .puzzle = puzzle, .file = "audio/music.ogg" });
}

} // namespace sokoban
