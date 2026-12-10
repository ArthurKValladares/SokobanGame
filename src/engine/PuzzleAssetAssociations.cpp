#include "engine/PuzzleAssetAssociations.hpp"

#include "engine/AssetManifestEditor.hpp"
#include "engine/render/RenderTypes.hpp"

#include <nlohmann/json.hpp>

#include <fstream>
#include <stdexcept>

namespace sokoban {
namespace {

using Json = nlohmann::ordered_json;

std::filesystem::path associationPath(const std::filesystem::path& archivedPuzzle)
{
    auto path = archivedPuzzle;
    return path.replace_extension(".assets.json");
}

void saveEditor(AssetManifestEditor& editor)
{
    if (!editor.save()) {
        throw std::runtime_error(editor.status());
    }
}

AssetManifestEditor loadEditor(const std::filesystem::path& path)
{
    AssetManifestEditor editor;
    if (!editor.load(path)) {
        throw std::runtime_error(editor.status());
    }
    return editor;
}

Json textureJson(const AssetManifest::Texture& texture)
{
    return {
        { "name", texture.name },
        { "path", texture.path },
        { "tiling", texture.tiling },
        { "filter", texture.filter == TextureFilter::Linear
            ? "linear" : "nearest" },
        { "colorSpace", texture.colorSpace == TextureColorSpace::Linear
            ? "linear" : "srgb" },
        { "splatWeights", texture.splatWeights },
    };
}

AssetManifest::Texture textureFromJson(const Json& value)
{
    return {
        .name = value.at("name").get<std::string>(),
        .path = value.at("path").get<std::string>(),
        .tiling = value.value("tiling", false),
        .filter = value.value("filter", std::string("nearest")) == "linear"
            ? TextureFilter::Linear : TextureFilter::Nearest,
        .colorSpace = value.value("colorSpace", std::string("srgb")) ==
                "linear"
            ? TextureColorSpace::Linear : TextureColorSpace::Srgb,
        .splatWeights = value.value("splatWeights", false),
    };
}

} // namespace

void removePuzzleAssetAssociations(const std::filesystem::path& manifestPath, PuzzleId puzzle)
{
    auto editor = loadEditor(manifestPath);
    const auto name = groundSplatMapTextureNameForPuzzle(puzzle);
    for (std::size_t i = editor.textures().size(); i > 0; --i) {
        if (editor.textures()[i - 1].name == name) (void)editor.removeTexture(i - 1);
    }
    for (std::size_t i = editor.musicTracks().size(); i > 0; --i) {
        const auto& track = editor.musicTracks()[i - 1];
        if (!track.character && track.puzzle == puzzle.value) (void)editor.removeMusicTrack(i - 1);
    }
    saveEditor(editor);
}

DeletedPuzzleAssetAssociations capturePuzzleAssetAssociations(
    const std::filesystem::path& manifestPath,
    PuzzleId puzzle)
{
    const AssetManifest manifest = AssetManifest::loadFromFile(manifestPath);
    DeletedPuzzleAssetAssociations result { .puzzle = puzzle };
    const auto name = groundSplatMapTextureNameForPuzzle(puzzle);
    for (const AssetManifest::Texture& texture : manifest.textures()) {
        if (texture.name == name) {
            result.splatMaps.push_back(texture);
        }
    }
    for (const AssetManifest::MusicTrack& track : manifest.musicTracks()) {
        if (!track.character && track.puzzle == puzzle.value) {
            result.music = track;
            break;
        }
    }
    return result;
}

void writeDeletedPuzzleAssetAssociations(
    const std::filesystem::path& archivedPuzzle,
    const DeletedPuzzleAssetAssociations& associations)
{
    Json root {
        { "format", 1 },
        { "puzzle", associations.puzzle.value },
        { "splatMaps", Json::array() },
    };
    for (const AssetManifest::Texture& texture : associations.splatMaps) {
        root["splatMaps"].push_back(textureJson(texture));
    }
    if (associations.music) {
        root["music"] = {
            { "file", associations.music->file },
            { "volume", associations.music->volume },
        };
    }
    std::ofstream stream(
        associationPath(archivedPuzzle),
        std::ios::binary | std::ios::trunc);
    stream << root.dump(2) << '\n';
    if (!stream) {
        throw std::runtime_error(
            "cannot archive deleted puzzle asset associations");
    }
}

std::optional<DeletedPuzzleAssetAssociations>
readDeletedPuzzleAssetAssociations(const std::filesystem::path& archivedPuzzle)
{
    const std::filesystem::path path =
        associationPath(archivedPuzzle);
    if (!std::filesystem::is_regular_file(path)) {
        return std::nullopt;
    }
    std::ifstream stream(path, std::ios::binary);
    const Json root = Json::parse(stream);
    if (root.at("format").get<int>() != 1) {
        throw std::runtime_error(
            "unsupported deleted puzzle asset association format");
    }
    DeletedPuzzleAssetAssociations result {
        .puzzle = { root.at("puzzle").get<int>() },
    };
    for (const Json& texture : root.at("splatMaps")) {
        result.splatMaps.push_back(textureFromJson(texture));
    }
    if (root.contains("music")) {
        result.music = AssetManifest::MusicTrack {
            .puzzle = result.puzzle.value,
            .file = root.at("music").at("file").get<std::string>(),
            .volume = root.at("music").value("volume", 1.0f),
        };
    }
    return result;
}

void removeDeletedPuzzleAssetAssociations(
    const std::filesystem::path& archivedPuzzle)
{
    std::error_code error;
    (void)std::filesystem::remove(
        associationPath(archivedPuzzle), error);
    if (error) {
        throw std::runtime_error(
            "cannot remove restored asset association archive: " +
            error.message());
    }
}

void restorePuzzleAssetAssociations(
    const std::filesystem::path& manifestPath,
    const DeletedPuzzleAssetAssociations& associations)
{
    AssetManifestEditor editor = loadEditor(manifestPath);
    for (AssetManifest::Texture texture : associations.splatMaps) {
        editor.addTexture();
        editor.updateTexture(editor.textures().size() - 1, std::move(texture));
    }
    if (associations.music) {
        AssetManifest::MusicTrack track = *associations.music;
        editor.addMusicTrack();
        editor.updateMusicTrack(editor.musicTracks().size() - 1, std::move(track));
    }
    saveEditor(editor);
}

} // namespace sokoban
