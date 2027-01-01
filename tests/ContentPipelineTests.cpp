#include "ScopedTestDirectory.hpp"
#include "TestHarness.hpp"

#include "engine/ContentPipeline.hpp"
#include "engine/DemoList.hpp"
#include "engine/Localization.hpp"
#include "engine/BoardGroundGeometry.hpp"
#include "engine/CampaignContent.hpp"
#include "engine/CampaignLibrary.hpp"
#include "engine/LocalizationConfig.hpp"
#include "engine/MakerDraftStore.hpp"
#include "engine/PuzzleEditor.hpp"
#include "engine/OverworldMap.hpp"
#include "engine/TileThumbnailBake.hpp"
#include "engine/TileThumbnailPaths.hpp"
#include "engine/TileTypes.hpp"
#include "engine/render/ShaderCatalog.hpp"
#include "engine/render/CompressedTextureArtifact.hpp"
#include "engine/render/PngWriter.hpp"
#include "engine/render/ProcessedGroundArtifact.hpp"
#include "engine/ui/UiConfig.hpp"

#include <array>
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <map>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

template <typename Fn>
void checkThrowsContaining(
    Fn&& fn,
    std::initializer_list<std::string_view> expected,
    const char* label)
{
    try {
        fn();
        ++failures;
        std::cerr << "FAIL (no throw): " << label << '\n';
    } catch (const std::exception& error) {
        const std::string message = error.what();
        for (const std::string_view text : expected) {
            if (message.find(text) == std::string::npos) {
                ++failures;
                std::cerr << "FAIL (missing '" << text << "'): " << label
                          << "\n  " << message << '\n';
            }
        }
    }
}

void writeFile(const std::filesystem::path& path, std::string_view contents = "data")
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::binary);
    stream << contents;
}

void writeTinyPng(const std::filesystem::path& path)
{
    std::filesystem::create_directories(path.parent_path());
    const std::vector<std::byte> png = sokoban::encodeRgbaPng(
        2,
        2,
        {
            255, 32, 16, 255,
            16, 255, 32, 255,
            32, 16, 255, 255,
            255, 255, 255, 128,
        });
    std::ofstream stream(path, std::ios::binary);
    stream.write(
        reinterpret_cast<const char*>(png.data()),
        static_cast<std::streamsize>(png.size()));
}

void appendUint32(std::vector<uint8_t>& bytes, uint32_t value)
{
    bytes.push_back(static_cast<uint8_t>(value));
    bytes.push_back(static_cast<uint8_t>(value >> 8U));
    bytes.push_back(static_cast<uint8_t>(value >> 16U));
    bytes.push_back(static_cast<uint8_t>(value >> 24U));
}

void writeGlb(
    const std::filesystem::path& path,
    std::string json,
    std::span<const uint8_t> binary)
{
    while (json.size() % 4 != 0) {
        json.push_back(' ');
    }
    std::vector<uint8_t> paddedBinary(binary.begin(), binary.end());
    while (paddedBinary.size() % 4 != 0) {
        paddedBinary.push_back(0);
    }

    constexpr uint32_t headerSize = 12;
    constexpr uint32_t chunkHeaderSize = 8;
    const uint32_t totalSize = headerSize + chunkHeaderSize +
        static_cast<uint32_t>(json.size()) + chunkHeaderSize +
        static_cast<uint32_t>(paddedBinary.size());
    std::vector<uint8_t> bytes;
    bytes.reserve(totalSize);
    appendUint32(bytes, 0x46546C67);
    appendUint32(bytes, 2);
    appendUint32(bytes, totalSize);
    appendUint32(bytes, static_cast<uint32_t>(json.size()));
    appendUint32(bytes, 0x4E4F534A);
    bytes.insert(bytes.end(), json.begin(), json.end());
    appendUint32(bytes, static_cast<uint32_t>(paddedBinary.size()));
    appendUint32(bytes, 0x004E4942);
    bytes.insert(bytes.end(), paddedBinary.begin(), paddedBinary.end());

    std::filesystem::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::binary);
    stream.write(
        reinterpret_cast<const char*>(bytes.data()),
        static_cast<std::streamsize>(bytes.size()));
}

std::string replaceFirst(
    std::string text,
    std::string_view from,
    std::string_view to)
{
    const std::size_t position = text.find(from);
    if (position == std::string::npos) {
        throw std::logic_error("fixture text to replace was not found");
    }
    text.replace(position, from.size(), to);
    return text;
}

std::string readFile(const std::filesystem::path& path)
{
    std::ifstream stream(path, std::ios::binary);
    return { std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>() };
}

std::string manifest(std::string_view texturePath = "textures/hero.png")
{
    return R"json({
  "format": 1,
  "textures": [
    { "name": "HeroTexture", "path": ")json" + std::string(texturePath) + R"json(" },
    { "name": "BoardGameBits", "path": "textures/boardgame.png" }
  ],
  "models": [
    {
      "name": "Hero",
      "path": "models/hero.gltf",
      "geometry": "skinned",
      "material": { "mode": "texture", "texture": "HeroTexture" },
      "attachments": [
        { "path": "models/sword.gltf", "node": "handslot.r" }
      ],
      "role": "player"
    },
    {
      "name": "PuzzleSelectorAPlayable",
      "path": "models/flag-a-blue.gltf",
      "material": { "mode": "texture", "texture": "BoardGameBits" }
    },
    {
      "name": "PuzzleSelectorASolved",
      "path": "models/flag-a-green.gltf",
      "material": { "mode": "texture", "texture": "BoardGameBits" }
    },
    {
      "name": "PuzzleSelectorAUnavailable",
      "path": "models/flag-a-red.gltf",
      "material": { "mode": "texture", "texture": "BoardGameBits" }
    },
    {
      "name": "PuzzleSelectorBPlayable",
      "path": "models/flag-b-blue.gltf",
      "material": { "mode": "texture", "texture": "BoardGameBits" }
    },
    {
      "name": "PuzzleSelectorBSolved",
      "path": "models/flag-b-green.gltf",
      "material": { "mode": "texture", "texture": "BoardGameBits" }
    },
    {
      "name": "PuzzleSelectorBUnavailable",
      "path": "models/flag-b-red.gltf",
      "material": { "mode": "texture", "texture": "BoardGameBits" }
    }
  ],
  "animations": [
    { "name": "Idle", "path": "animations/all.gltf", "role": "player-idle" },
    { "name": "Move", "path": "animations/all.gltf", "role": "player-move" },
    { "name": "Push", "path": "animations/all.gltf", "role": "player-push" },
    { "name": "Death", "path": "animations/all.gltf", "role": "player-death" },
    { "name": "DeadIdle", "path": "animations/static.gltf", "role": "player-dead-idle" }
  ],
  "sounds": [
    { "name": "footsteps", "files": ["audio/step.ogg"] }
  ],
  "music": [
    { "puzzle": 0, "file": "audio/music.ogg" }
  ]
})json";
}

std::string animationCatalog()
{
    return R"json({
  "format": 2,
  "clips": [
    { "animation": "Idle", "speed": 1.0, "duration": 1.0 },
    { "animation": "Move", "speed": 1.0, "duration": 1.0 },
    { "animation": "Push", "speed": 1.0, "duration": 1.0 },
    { "animation": "Death", "speed": 1.0, "duration": 1.0 },
    { "animation": "DeadIdle", "speed": 1.0, "duration": 0.0 }
  ],
  "uses": [
    { "id": "player.idle", "animation": "Idle", "speed": 1.0 },
    { "id": "player.move", "animation": "Move", "speed": 1.0 },
    { "id": "player.push", "animation": "Push", "speed": 1.0 },
    { "id": "player.pull", "animation": "Push", "speed": 1.0 },
    { "id": "player.death", "animation": "Death", "speed": 1.0 },
    { "id": "player.dead-idle", "animation": "DeadIdle", "speed": 1.0 },
    { "id": "enemy.idle", "animation": "Idle", "speed": 1.0 },
    { "id": "enemy.attack", "animation": "Idle", "speed": 1.0 },
    { "id": "song.dance", "animation": "Idle", "speed": 1.0 },
    { "id": "song.dance-move", "animation": "Move", "speed": 1.0 },
    { "id": "mirror-preview.player-idle", "animation": "Idle", "speed": 1.0 },
    { "id": "mirror-preview.player-dead-idle", "animation": "DeadIdle", "speed": 1.0 },
    { "id": "editor.player-idle", "animation": "Idle", "speed": 1.0 },
    { "id": "editor.enemy-idle", "animation": "Idle", "speed": 1.0 },
    { "id": "thumbnail.player-idle", "animation": "Idle", "speed": 1.0 },
    { "id": "thumbnail.enemy-idle", "animation": "Idle", "speed": 1.0 }
  ]
})json";
}

// A language file with one translated string, or with `strings` as given.
std::string languageFile(
    std::string_view language,
    std::string_view strings = R"({"Common":{"Back":"Voltar"}})")
{
    return R"({"format":1,"language":")" + std::string(language) +
        R"(","name":"Fixture","strings":)" + std::string(strings) + "}";
}

sokoban::ContentSourceRoots createValidContent(const std::filesystem::path& root)
{
    const std::filesystem::path assets = root / "source-assets";
    const std::filesystem::path campaign = root / "source-campaign";
    const std::filesystem::path shaders = root / "compiled-shaders";

    writeFile(assets / "manifest.json", manifest());
    writeFile(assets / "animation_catalog.json", animationCatalog());
    writeTinyPng(assets / "textures/hero.png");
    writeTinyPng(assets / "textures/boardgame.png");
    for (const auto& font : sokoban::config::uiFonts) {
        writeFile(assets / font.path);
        writeFile(assets / font.license, "font license");
    }
    writeFile(
        assets / "kenney_input-prompts_1.5/License.txt",
        "input prompt license");
    for (const std::string_view language : sokoban::config::shippedLanguages) {
        writeFile(sokoban::languageFilePath(assets, language), languageFile(language));
    }
    writeFile(
        assets / "models/hero.gltf",
        R"({"asset":{"version":"2.0"},"buffers":[{"uri":"hero.bin","byteLength":4}]})");
    writeFile(assets / "models/hero.bin");
    writeFile(
        assets / "models/sword.gltf",
        R"({"asset":{"version":"2.0"},"buffers":[{"uri":"sword.bin","byteLength":4}]})");
    writeFile(assets / "models/sword.bin");
    for (std::string_view flag : {
            "flag-a-blue",
            "flag-a-green",
            "flag-a-red",
            "flag-b-blue",
            "flag-b-green",
            "flag-b-red",
        }) {
        writeFile(
            assets / "models" / (std::string(flag) + ".gltf"),
            "{\"asset\":{\"version\":\"2.0\"},\"buffers\":[{\"uri\":\"" +
                std::string(flag) + ".bin\",\"byteLength\":4}]}");
        writeFile(assets / "models" / (std::string(flag) + ".bin"));
    }
    writeFile(assets / "models/LICENSE.txt", "model license");
    const std::string animationGltf = R"json({
      "asset":{"version":"2.0"},
      "buffers":[{"uri":"clip.bin","byteLength":32}],
      "bufferViews":[
        {"buffer":0,"byteOffset":0,"byteLength":8},
        {"buffer":0,"byteOffset":8,"byteLength":24}
      ],
      "accessors":[
        {"bufferView":0,"componentType":5126,"count":2,"type":"SCALAR"},
        {"bufferView":1,"componentType":5126,"count":2,"type":"VEC3"}
      ],
      "nodes":[{"name":"root"}],
      "animations":[{
        "name":"Test",
        "samplers":[{"input":0,"output":1,"interpolation":"LINEAR"}],
        "channels":[{"sampler":0,"target":{"node":0,"path":"translation"}}]
      }]
    })json";
    const std::string staticAnimationGltf = R"json({
      "asset":{"version":"2.0"},
      "buffers":[{"uri":"static.bin","byteLength":16}],
      "bufferViews":[
        {"buffer":0,"byteOffset":0,"byteLength":4},
        {"buffer":0,"byteOffset":4,"byteLength":12}
      ],
      "accessors":[
        {"bufferView":0,"componentType":5126,"count":1,"type":"SCALAR"},
        {"bufferView":1,"componentType":5126,"count":1,"type":"VEC3"}
      ],
      "nodes":[{"name":"root"}],
      "animations":[{
        "name":"Static",
        "samplers":[{"input":0,"output":1,"interpolation":"STEP"}],
        "channels":[{"sampler":0,"target":{"node":0,"path":"translation"}}]
      }]
    })json";
    writeFile(assets / "animations/all.gltf", animationGltf);
    writeFile(assets / "animations/static.gltf", staticAnimationGltf);
    std::string clipBuffer(32, '\0');
    const float oneSecond = 1.0f;
    std::memcpy(clipBuffer.data() + sizeof(float),
        &oneSecond, sizeof(oneSecond));
    writeFile(assets / "animations/clip.bin", clipBuffer);
    writeFile(assets / "animations/static.bin", std::string(16, '\0'));
    writeFile(assets / "audio/step.ogg");
    writeFile(assets / "audio/music.ogg");
    writeFile(campaign / "puzzles/puzzle0.scr", "@layer 0\n...\n\n@layer 1\n.CE\n");
    writeFile(
        campaign / "overworld.scr",
        "@selector {\"id\":1,\"cell\":[1,0,1],"
        "\"target\":{\"puzzle\":0}}\n\n"
        "@layer 0\n...\n\n@layer 1\nC  \n");
    writeFile(
        campaign / "puzzles/puzzle0.json",
        R"json({"format":1,"name":"First Light"})json");
    writeFile(campaign / "Deleted/puzzle9.scr", "not shipped");

    // From the catalog rather than a copy of it: a fixture that restates the
    // list would keep passing after someone adds a shader and forgets to
    // stage it, which is the failure this test is here to catch.
    for (const std::string_view shader : sokoban::shaderCatalog::sources) {
        writeFile(shaders / sokoban::shaderCatalog::compiledName(shader));
    }
    return { assets, campaign, shaders };
}

bool contains(const sokoban::ContentInventory& inventory, std::string_view destination)
{
    for (const auto& file : inventory.files) {
        if (file.destination.generic_string() == destination) {
            return true;
        }
    }
    return false;
}

std::size_t countExternalTextureSources(
    const sokoban::ContentInventory& inventory,
    const std::filesystem::path& path,
    sokoban::TextureColorSpace colorSpace)
{
    std::size_t count = 0;
    for (const sokoban::TextureSourceIdentity& identity :
         inventory.textureSources) {
        const auto* source =
            std::get_if<sokoban::ExternalTextureSource>(&identity.source);
        if (source && source->path == path &&
            identity.interpretation.colorSpace == colorSpace) {
            ++count;
        }
    }
    return count;
}

std::size_t countDataUriTextureSources(
    const sokoban::ContentInventory& inventory,
    std::string_view uri,
    sokoban::TextureColorSpace colorSpace)
{
    std::size_t count = 0;
    for (const sokoban::TextureSourceIdentity& identity :
         inventory.textureSources) {
        const auto* source =
            std::get_if<sokoban::DataUriTextureSource>(&identity.source);
        if (source && source->uri == uri &&
            identity.interpretation.colorSpace == colorSpace) {
            ++count;
        }
    }
    return count;
}

std::size_t countBufferViewTextureSources(
    const sokoban::ContentInventory& inventory,
    const std::filesystem::path& document,
    uint32_t bufferViewIndex,
    sokoban::TextureColorSpace colorSpace)
{
    std::size_t count = 0;
    for (const sokoban::TextureSourceIdentity& identity :
         inventory.textureSources) {
        const auto* source =
            std::get_if<sokoban::GltfBufferViewTextureSource>(
                &identity.source);
        if (source && source->document == document &&
            source->bufferViewIndex == bufferViewIndex &&
            identity.interpretation.colorSpace == colorSpace) {
            ++count;
        }
    }
    return count;
}

const sokoban::ResolvedMaterialTexture* findMaterialTexture(
    const sokoban::ContentInventory& inventory,
    const std::filesystem::path& document,
    sokoban::MaterialTextureSemantic semantic)
{
    for (const sokoban::ResolvedMaterialTexture& texture :
         inventory.materialTextures) {
        if (texture.document == document && texture.semantic == semantic) {
            return &texture;
        }
    }
    return nullptr;
}

void testInventoryAndStaging()
{
    ScopedTestDirectory temp("sokoban-content-pipeline");
    const auto roots = createValidContent(temp.path());
    const sokoban::ContentInventory inventory = sokoban::collectContentInventory(roots);

    CHECK_MESSAGE(contains(inventory, "manifest.json"), "manifest included");
    CHECK_MESSAGE(
        contains(inventory, "animation_catalog.json"),
        "animation catalog included");
    CHECK_MESSAGE(contains(inventory, "models/hero.gltf"), "model included");
    CHECK_MESSAGE(contains(inventory, "models/hero.bin"), "external glTF buffer included");
    CHECK_MESSAGE(contains(inventory, "models/sword.gltf"), "attachment mesh included");
    CHECK_MESSAGE(contains(inventory, "models/sword.bin"), "attachment dependency included");
    CHECK_MESSAGE(contains(inventory, "models/LICENSE.txt"), "nearby asset license included");
    for (const auto& font : sokoban::config::uiFonts) {
        CHECK_MESSAGE(contains(inventory, font.path), "UI font included");
        CHECK_MESSAGE(contains(inventory, font.license), "UI font license included");
    }
    CHECK_MESSAGE(
        contains(inventory, "kenney_input-prompts_1.5/License.txt"),
        "input prompt license included");
    for (const std::string_view language : sokoban::config::shippedLanguages) {
        CHECK_MESSAGE(
            contains(inventory, "localization/" + std::string(language) + ".json"),
            "language file included");
    }
    CHECK_MESSAGE(contains(inventory, "campaign/puzzles/puzzle0.scr"), "playable puzzle included");
    CHECK_MESSAGE(contains(inventory, "campaign/overworld.scr"), "overworld included");
    CHECK_MESSAGE(contains(inventory, "campaign/puzzles/puzzle0.json"),
        "puzzle names included");
    CHECK_MESSAGE(!contains(inventory, "campaign/Deleted/puzzle9.scr"), "deleted puzzle excluded");
    CHECK_MESSAGE(contains(inventory, "shaders/model.vert.glsl.spv"), "compiled shader included");
    CHECK_MESSAGE(contains(inventory, "shaders/ui.frag.glsl.spv"),
        "dedicated UI fragment shader included");

    const std::filesystem::path output = temp.path() / "package/assets";
    writeFile(output / "stale.file");
    const sokoban::ContentInventory staged = sokoban::stageContent(roots, output, "1.2.3");
    CHECK_MESSAGE(
        staged.files.size() ==
            inventory.files.size() + inventory.textureSources.size() +
                inventory.groundGeometrySources.size(),
        "stage returns source and generated texture and geometry artifacts");
    CHECK_MESSAGE(std::filesystem::is_regular_file(output / "content.index"), "content index written");
    CHECK_MESSAGE(
        std::ifstream(output / "content.index").good(),
        "content index readable");
    CHECK_MESSAGE(std::filesystem::is_regular_file(output / "models/hero.bin"), "dependency staged");
    for (const sokoban::TextureSourceIdentity& identity :
         inventory.textureSources) {
        const std::filesystem::path artifact =
            sokoban::compressedTextureArtifactPath(identity);
        CHECK_MESSAGE(
            std::filesystem::is_regular_file(output / artifact),
            "BC7 KTX2 artifact staged for every texture identity");
        const sokoban::CompressedTextureArtifact parsed =
            sokoban::loadBc7Ktx2(output / artifact);
        CHECK_MESSAGE(parsed.width == 2 && parsed.height == 2,
            "staged KTX2 dimensions preserved");
    }
    CHECK_MESSAGE(!std::filesystem::exists(output / "stale.file"), "stale output removed");
}

void testStagedContentIndexValidation()
{
    ScopedTestDirectory temp("sokoban-content-pipeline");
    const auto roots = createValidContent(temp.path());
    const std::filesystem::path output = temp.path() / "package/assets";

    (void)sokoban::stageContent(roots, output, "1.2.3");
    sokoban::validateContentPackage(output, "1.2.3");
    checkThrows(
        [&] { sokoban::validateContentPackage(output, "wrong-version"); },
        "content index rejects a different game version");

    const auto texturePath = output / "textures/hero.png";
    const auto externalTexture = temp.path() / "external.png";
    std::filesystem::rename(texturePath, externalTexture);
    std::error_code linkError;
    std::filesystem::create_symlink(externalTexture, texturePath, linkError);
    if (!linkError) {
        checkThrows(
            [&] { sokoban::validateContentPackage(output, "1.2.3"); },
            "content index rejects a symbolic link to a same-size external file");
        std::filesystem::remove(texturePath);
    }
    checkThrows(
        [&] { sokoban::validateContentPackage(output, "1.2.3"); },
        "content index rejects a missing declared file");

    std::filesystem::rename(externalTexture, texturePath);
    const auto modelPath = output / "models/hero.gltf";
    const std::string textureBytes = readFile(texturePath);
    const std::string modelBytes = readFile(modelPath);
    CHECK(textureBytes.size() != modelBytes.size());
    writeFile(texturePath, modelBytes);
    writeFile(modelPath, textureBytes);
    checkThrows(
        [&] { sokoban::validateContentPackage(output, "1.2.3"); },
        "content index rejects changed file sizes even when package size and count match");

    (void)sokoban::stageContent(roots, output, "1.2.3");
    writeFile(output / "unindexed-artifact.bin");
    checkThrows(
        [&] { sokoban::validateContentPackage(output, "1.2.3"); },
        "content index rejects an unindexed package file");

    (void)sokoban::stageContent(roots, output, "1.2.3");
    const std::string validIndex = readFile(output / "content.index");
    writeFile(output / "content.index", replaceFirst(validIndex, " textures/hero.png\n", " textures/HERO.png\n"));
#ifdef _WIN32
    const bool alternateSpellingAllowed = std::filesystem::exists(output / "textures/HERO.png");
#else
    constexpr bool alternateSpellingAllowed = false;
#endif
    if (alternateSpellingAllowed) {
        sokoban::validateContentPackage(output, "1.2.3");
    } else {
        checkThrows(
            [&] { sokoban::validateContentPackage(output, "1.2.3"); },
            "index rejects an unmatched path spelling");
    }
    const std::size_t finalEntry = validIndex.rfind("file ");
    writeFile(output / "content.index", validIndex.substr(0, finalEntry));
    checkThrows(
        [&] { sokoban::validateContentPackage(output, "1.2.3"); },
        "content index rejects a truncated file list");
}

// Every regular file under root, relative path -> bytes.
std::map<std::string, std::string> packageFiles(const std::filesystem::path& root)
{
    std::map<std::string, std::string> files;
    for (const auto& entry :
         std::filesystem::recursive_directory_iterator(root)) {
        if (entry.is_regular_file()) {
            files.emplace(
                entry.path().lexically_relative(root).generic_string(),
                readFile(entry.path()));
        }
    }
    return files;
}

void writeGroundArtifact(const std::filesystem::path& path,
    const sokoban::ProcessedGroundArtifact& artifact)
{
    const std::vector<std::byte> bytes = sokoban::serializeProcessedGroundArtifact(artifact);
    writeFile(path, std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
}

void addProcessableGroundFixture(const sokoban::ContentSourceRoots& roots)
{
    std::string contents = readFile(roots.assets / "manifest.json");
    contents = replaceFirst(std::move(contents), "\"models\": [", R"json("models": [
      {"name":"GroundRock01","path":"custom/models/ground_rock_01.gltf",
       "preserveSourceScale":true,"material":{"mode":"none"}},)json");
    contents = replaceFirst(std::move(contents), "\"animations\": [", R"json(
      "tiles":[{"tile":"Ground","model":"GroundRock01"}],
      "animations": [)json");
    writeFile(roots.assets / "manifest.json", contents);
    // Cap generation uses the validated authored ground family contract and
    // needs no GPU upload or mesh decode. Staging still resolves this document.
    writeFile(roots.assets / "custom/models/ground_rock_01.gltf",
        R"json({"asset":{"version":"2.0"}})json");
}

void testNativeGroundModulesNeedNoGeneratedGroundArtifacts()
{
    TEST("nativeGroundModulesNeedNoGeneratedGroundArtifacts");
    ScopedTestDirectory temp("sokoban-content-native-ground");
    const auto roots = createValidContent(temp.path());
    addProcessableGroundFixture(roots);
    constexpr std::string_view nativePath = "custom/models/ground_modules/ground_island_01.glb";
    auto contents = readFile(roots.assets / "manifest.json");
    contents = replaceFirst(std::move(contents), "custom/models/ground_rock_01.gltf", std::string(nativePath));
    writeFile(roots.assets / "manifest.json", contents);
    writeGlb(roots.assets / nativePath, R"json({"asset":{"version":"2.0"}})json", {});
    const auto inventory = sokoban::collectContentInventory(roots);
    CHECK(inventory.groundGeometrySources.empty());
    CHECK(contains(inventory, nativePath));
    const auto authored = readFile(roots.campaign / "puzzles/puzzle0.scr");
    const auto output = temp.path() / "package/assets";
    const auto staged = sokoban::stageContent(roots, output, "1.2.3");
    CHECK(contains(staged, nativePath));
    CHECK(!std::filesystem::exists(output / "geometry/ground"));
    CHECK(readFile(output / "campaign/puzzles/puzzle0.scr") == authored);
    sokoban::validateContentPackage(output, "1.2.3");
}

void testGroundArtifactsAreGeneratedAndIndexed()
{
    TEST("groundArtifactsAreGeneratedAndIndexed");
    ScopedTestDirectory temp("sokoban-content-pipeline");
    const auto roots = createValidContent(temp.path());
    const auto inventory = sokoban::collectContentInventory(roots);
    CHECK(inventory.groundGeometrySources.size() == 2);
    const std::filesystem::path output = temp.path() / "ground-package/assets";
    const std::string authored = readFile(roots.campaign / "puzzles/puzzle0.scr");
    const auto staged = sokoban::stageContent(roots, output, "1.2.3");
    for (const auto& source : inventory.groundGeometrySources) {
        CHECK(!source.composedOverworld);
        const auto relative = sokoban::groundGeometryArtifactPath(source.source);
        CHECK(contains(staged, relative.generic_string()));
        CHECK_MESSAGE(readFile(output / "content.index").find(relative.generic_string()) != std::string::npos,
            "every generated ground artifact is indexed");
        const auto artifact = sokoban::loadProcessedGroundArtifact(output / relative);
        CHECK_MESSAGE(artifact.entries.empty(), "procedural ground produces a valid empty artifact");
        const auto puzzleBoard = sokoban::Puzzle::loadFromFile(roots.campaign / source.source);
        const auto manifestData = sokoban::AssetManifest::loadFromFile(roots.assets / "manifest.json");
        CHECK(artifact.sourceFingerprint == sokoban::boardGroundGeometryFingerprint(puzzleBoard, manifestData));
    }
    CHECK(readFile(roots.campaign / "puzzles/puzzle0.scr") == authored);
    CHECK(readFile(output / "campaign/puzzles/puzzle0.scr") == authored);
    sokoban::validateContentPackage(output, "1.2.3");

    std::string customManifest = readFile(roots.assets / "manifest.json");
    customManifest = replaceFirst(std::move(customManifest), "\"animations\": [",
        "\"tiles\":[{\"tile\":\"Ground\",\"model\":\"PuzzleSelectorAPlayable\"}],\n\"animations\": [");
    writeFile(roots.assets / "manifest.json", customManifest);
    (void)sokoban::stageContent(roots, output, "1.2.3");
    const auto customGround = sokoban::loadProcessedGroundArtifact(
        output / sokoban::groundGeometryArtifactPath("puzzles/puzzle0.scr"));
    CHECK_MESSAGE(customGround.entries.empty(), "custom ground also produces a valid empty artifact");
}

void testGroundArtifactSkipRecoversMissingCorruptAndStaleOutput()
{
    TEST("groundArtifactSkipRecoversMissingCorruptAndStaleOutput");
    ScopedTestDirectory temp("sokoban-content-pipeline");
    const auto roots = createValidContent(temp.path());
    addProcessableGroundFixture(roots);
    const auto output = temp.path() / "ground-package/assets";
    const auto cleanOutput = temp.path() / "ground-clean/assets";
    sokoban::ContentStageOptions options {
        .textureCache = temp.path() / "texture-cache",
        .skipWhenUpToDate = true,
        .toolIdentity = "ground-tool",
        .encoderThreads = 1,
    };
    const auto artifactPath = output / sokoban::groundGeometryArtifactPath("puzzles/puzzle0.scr");
    (void)sokoban::stageContent(roots, output, "1.2.3", options);
    CHECK(!sokoban::loadProcessedGroundArtifact(artifactPath).entries.empty());
    (void)sokoban::stageContent(roots, cleanOutput, "1.2.3");
    CHECK(packageFiles(output) == packageFiles(cleanOutput));
    const auto skipped = sokoban::stageContent(roots, output, "1.2.3", options);
    const auto clean = sokoban::stageContent(roots, cleanOutput, "1.2.3");
    CHECK(skipped.upToDate);
    CHECK(skipped.inventory.files.size() == clean.files.size());
    CHECK(skipped.inventory.totalBytes == clean.totalBytes);

    std::filesystem::remove(artifactPath);
    CHECK(!sokoban::stageContent(roots, output, "1.2.3", options).upToDate);
    CHECK(packageFiles(output) == packageFiles(cleanOutput));

    std::string corrupt = readFile(artifactPath);
    CHECK(!corrupt.empty());
    if (!corrupt.empty()) corrupt.back() ^= 1;
    writeFile(artifactPath, corrupt);
    // Same-sized output damage leaves content.index and its stage digest
    // untouched. Full artifact parsing, not the index alone, detects it.
    CHECK(!sokoban::stageContent(roots, output, "1.2.3", options).upToDate);
    CHECK(packageFiles(output) == packageFiles(cleanOutput));

    // Format 1 records the canonical rim width at byte 32. A package with
    // incompatible baked-profile metadata must be regenerated, too.
    std::string outdatedProfile = readFile(artifactPath);
    CHECK(outdatedProfile.size() > 32);
    if (outdatedProfile.size() > 32) outdatedProfile[32] ^= 1;
    writeFile(artifactPath, outdatedProfile);
    CHECK(!sokoban::stageContent(roots, output, "1.2.3", options).upToDate);
    CHECK(packageFiles(output) == packageFiles(cleanOutput));

    auto stale = sokoban::loadProcessedGroundArtifact(artifactPath);
    stale.sourceFingerprint ^= uint64_t { 1 };
    writeGroundArtifact(artifactPath, stale);
    CHECK(!sokoban::stageContent(roots, output, "1.2.3", options).upToDate);
    CHECK(packageFiles(output) == packageFiles(cleanOutput));

    const auto sourcePath = roots.campaign / "puzzles/puzzle0.scr";
    const auto modified = std::filesystem::last_write_time(sourcePath);
    const auto originalFingerprint = sokoban::loadProcessedGroundArtifact(artifactPath).sourceFingerprint;
    std::string edited = readFile(sourcePath);
    edited = replaceFirst(std::move(edited), "@layer 0\n...", "@layer 0\n ..");
    writeFile(sourcePath, edited);
    std::filesystem::last_write_time(sourcePath, modified);
    // A size/mtime preserving geometry edit defeats the old stage record, but
    // its semantic fingerprint still forces a fresh bake.
    CHECK(!sokoban::stageContent(roots, output, "1.2.3", options).upToDate);
    CHECK(sokoban::loadProcessedGroundArtifact(artifactPath).sourceFingerprint != originalFingerprint);
    CHECK(sokoban::stageContent(roots, output, "1.2.3", options).upToDate);
    (void)sokoban::stageContent(roots, cleanOutput, "1.2.3");
    CHECK(packageFiles(output) == packageFiles(cleanOutput));

    const std::string record = readFile(temp.path() / "ground-package/assets.stage-record");
    CHECK(record.find("ground-format ") != std::string::npos);
    CHECK(record.find("ground-compiler ") != std::string::npos);
    CHECK(record.find("ground-profile ") != std::string::npos);
}

void testIncrementalStagingMatchesACleanStage()
{
    ScopedTestDirectory temp("sokoban-content-pipeline");
    const auto roots = createValidContent(temp.path());
    const std::filesystem::path output = temp.path() / "package/assets";
    const std::filesystem::path cleanOutput = temp.path() / "clean/assets";
    const std::filesystem::path record =
        temp.path() / "package/assets.stage-record";
    sokoban::ContentStageOptions options {
        .textureCache = temp.path() / "texture-cache",
        .skipWhenUpToDate = true,
        .toolIdentity = "tool-a",
        .encoderThreads = 2,
    };
    const std::size_t textureCount =
        sokoban::collectContentInventory(roots).textureSources.size();
    CHECK_MESSAGE(textureCount >= 2, "fixture exercises parallel encoding");

    TEST("a cold incremental stage encodes everything and matches a clean one");
    {
        const sokoban::ContentStageReport first =
            sokoban::stageContent(roots, output, "1.2.3", options);
        CHECK(!first.upToDate);
        CHECK(first.texturesEncoded == textureCount);
        CHECK(first.texturesFromCache == 0);
        CHECK(std::filesystem::is_regular_file(record));
        (void)sokoban::stageContent(roots, cleanOutput, "1.2.3");
        CHECK_MESSAGE(
            packageFiles(output) == packageFiles(cleanOutput),
            "cached, parallel staging produces the clean package");
    }

    TEST("an unchanged stage is skipped and still reports the package");
    {
        const std::string indexBefore = readFile(output / "content.index");
        const sokoban::ContentStageReport skipped =
            sokoban::stageContent(roots, output, "1.2.3", options);
        CHECK(skipped.upToDate);
        CHECK(skipped.texturesEncoded == 0);
        const sokoban::ContentInventory clean =
            sokoban::stageContent(roots, cleanOutput, "1.2.3");
        CHECK(skipped.inventory.files.size() == clean.files.size());
        CHECK(skipped.inventory.totalBytes == clean.totalBytes);
        CHECK(readFile(output / "content.index") == indexBefore);
    }

    TEST("a new tool restages entirely from the cache");
    {
        options.toolIdentity = "tool-b";
        const sokoban::ContentStageReport restaged =
            sokoban::stageContent(roots, output, "1.2.3", options);
        CHECK(!restaged.upToDate);
        CHECK(restaged.texturesEncoded == 0);
        CHECK(restaged.texturesFromCache == textureCount);
        CHECK(packageFiles(output) == packageFiles(cleanOutput));
    }

    TEST("a changed game version restages");
    {
        const sokoban::ContentStageReport restaged =
            sokoban::stageContent(roots, output, "1.2.4", options);
        CHECK(!restaged.upToDate);
        sokoban::validateContentPackage(output, "1.2.4");
        CHECK(sokoban::stageContent(roots, output, "1.2.4", options).upToDate);
    }

    TEST("an editor publication into the staged tree forces the next stage");
    {
        writeFile(output / "custom/editor-added.bin", "new editor asset");
        CHECK(sokoban::refreshContentPackageIndex(output));
        const sokoban::ContentStageReport restaged =
            sokoban::stageContent(roots, output, "1.2.4", options);
        CHECK(!restaged.upToDate);
        CHECK(!std::filesystem::exists(output / "custom/editor-added.bin"));
    }

    TEST("a removed output tree is staged again");
    {
        std::filesystem::remove_all(output);
        const sokoban::ContentStageReport restaged =
            sokoban::stageContent(roots, output, "1.2.4", options);
        CHECK(!restaged.upToDate);
        sokoban::validateContentPackage(output, "1.2.4");
    }

    TEST("a changed texture source re-encodes only what reads it");
    {
        const std::filesystem::path texture =
            roots.assets / "textures/hero.png";
        const std::vector<std::byte> png = sokoban::encodeRgbaPng(
            2,
            2,
            {
                0, 0, 0, 255,
                255, 255, 255, 255,
                255, 255, 255, 255,
                0, 0, 0, 255,
            });
        writeFile(
            texture,
            std::string(reinterpret_cast<const char*>(png.data()), png.size()));
        const sokoban::ContentStageReport restaged =
            sokoban::stageContent(roots, output, "1.2.4", options);
        CHECK(!restaged.upToDate);
        CHECK(restaged.texturesEncoded >= 1);
        CHECK(restaged.texturesEncoded < textureCount);
        CHECK(restaged.texturesEncoded + restaged.texturesFromCache ==
            textureCount);
        (void)sokoban::stageContent(roots, cleanOutput, "1.2.4");
        CHECK(packageFiles(output) == packageFiles(cleanOutput));
    }

    TEST("a damaged cache entry is re-encoded, not staged");
    {
        for (const auto& entry : std::filesystem::directory_iterator(
                 options.textureCache)) {
            if (entry.path().extension() == ".ktx2") {
                writeFile(entry.path(), "truncated");
            }
        }
        options.toolIdentity = "tool-c";
        const sokoban::ContentStageReport restaged =
            sokoban::stageContent(roots, output, "1.2.4", options);
        CHECK(restaged.texturesEncoded == textureCount);
        CHECK(packageFiles(output) == packageFiles(cleanOutput));
        CHECK(sokoban::stageContent(roots, output, "1.2.4", options).upToDate);
    }

    TEST("the plain overload never skips or writes a record");
    {
        std::filesystem::remove(record);
        (void)sokoban::stageContent(roots, output, "1.2.4");
        CHECK(!std::filesystem::exists(record));
    }
}

void testRuntimeIndexRefreshTracksEditorMutations()
{
    ScopedTestDirectory temp("sokoban-content-pipeline");
    const auto roots = createValidContent(temp.path());
    const std::filesystem::path output = temp.path() / "package/assets";
    (void)sokoban::stageContent(roots, output, "1.2.3");

    std::ofstream(output / "textures/hero.png", std::ios::app | std::ios::binary)
        << "edited";
    writeFile(output / "custom/editor-added.bin", "new editor asset");
    std::filesystem::remove(output / "models/LICENSE.txt");
    checkThrows(
        [&] { sokoban::validateContentPackage(output, "1.2.3"); },
        "runtime changes invalidate the previous content index");
    CHECK_MESSAGE(
        sokoban::refreshContentPackageIndex(output),
        "an existing staged package refreshes its index");
    sokoban::validateContentPackage(output, "1.2.3");
    CHECK_MESSAGE(
        readFile(output / "content.index").find("game-version 1.2.3\n") !=
            std::string::npos,
        "index refresh preserves the staged game version");

    const std::filesystem::path sourceOnly = temp.path() / "source-only";
    std::filesystem::create_directories(sourceOnly);
    CHECK_MESSAGE(
        !sokoban::refreshContentPackageIndex(sourceOnly),
        "source-only editor roots do not acquire a package index");
    CHECK_MESSAGE(
        !std::filesystem::exists(sourceOnly / "content.index"),
        "source-only roots remain unchanged");
}

void testPuzzleEditorPublishesAStartupValidPackage()
{
    ScopedTestDirectory temp("sokoban-content-pipeline");
    const auto roots = createValidContent(temp.path());
    const std::filesystem::path output = temp.path() / "package/assets";
    (void)sokoban::stageContent(roots, output, "1.2.3");

    sokoban::PuzzleEditor editor;
    editor.initialize(roots.campaign, output / "campaign", {});
    const std::filesystem::path screen =
        roots.campaign / "puzzles/puzzle0.scr";
    editor.resizeDocument(4, 2, false);
    CHECK_MESSAGE(editor.saveDocument(screen), "puzzle resize publishes successfully");
    sokoban::validateContentPackage(output, "1.2.3");

    editor.addPuzzle();
    CHECK_MESSAGE(
        std::filesystem::is_regular_file(output / "campaign/puzzles/puzzle1.scr"),
        "added puzzle reaches the runtime package");
    sokoban::validateContentPackage(output, "1.2.3");

    const auto puzzles = editor.collectPuzzles();
    editor.deletePuzzle(puzzles.at(1));
    CHECK_MESSAGE(
        !std::filesystem::exists(output / "campaign/puzzles/puzzle1.scr"),
        "deleted puzzle leaves the runtime package");
    sokoban::validateContentPackage(output, "1.2.3");
}

void testMakerPublishesToAFreshShippingPackage()
{
    using namespace sokoban;
    const ScopedTestDirectory temp("sokoban-maker-shipping");
    const auto roots = createValidContent(temp.path());
    const auto world = roots.campaign / "overworld";
    std::filesystem::create_directory(world);
    std::filesystem::rename(roots.campaign / "overworld.scr", world / "screen1.scr");
    writeOverworldLayout(world / "layout.json", {
        .screenWidth = 3, .screenHeight = 1, .screens = {{1, "screen1.scr", {0, 0}}}
    });
    const auto devAssets = temp.path() / "developer/assets";
    (void)stageContent(roots, devAssets, "1.2.3");
    const auto saves = temp.path() / "saves";
    const CampaignLibrary library(saves, devAssets / "campaign");
    const auto official = library.shipped();
    const MakerDraftStore drafts(saves / "maker-drafts", library.openWorkspace(official) / "maker-drafts");
    const auto puzzle = drafts.findPuzzleByName("First Light").value();
    auto edited = drafts.loadById(puzzle.id);
    edited.layers = {{"...."}, {"C E "}};
    drafts.saveById(puzzle.id, edited);
    const auto renamed = library.rename(official.id, "First Light Campaign");
    library.publishToSource(renamed, roots.campaign, official.contentRoot);
    validateContentPackage(devAssets, "1.2.3");
    CHECK(library.shipped().name == renamed.name);

    const auto shippingAssets = temp.path() / "shipping/assets";
    (void)stageContent(roots, shippingAssets, "1.2.3");
    validateContentPackage(shippingAssets, "1.2.3");
    const CampaignLibrary installed(temp.path() / "new-player", shippingAssets / "campaign");
    const auto defaultCampaign = installed.get(CampaignLibrary::defaultId);
    CHECK(defaultCampaign.name == renamed.name);
    auto content = loadCampaignContent(defaultCampaign.contentRoot);
    PlayerProfile profile;
    content.session.startNewGame(profile);
    const auto& flag = content.overworld.value().selectors().at(0);
    CHECK(content.session.enterSelector(profile, flag.target.value(), {}, flag.runtimeId));
    const auto* entry = content.puzzles.find(content.session.currentPuzzle());
    CHECK(entry && entry->id.value == 0 && entry->name == "First Light");
    if (entry) CHECK(Puzzle::loadDefinitionFromFile(entry->path) == edited);
}

void testDemoIsStagedWithoutWhatPlayDoesNotRead()
{
    TEST("a demo's package has its list and no source images of compressed textures");
    ScopedTestDirectory temp("sokoban-content-pipeline");
    const auto roots = createValidContent(temp.path());
    sokoban::DemoList list;
    list.groups = { { .name = "Only", .levels = {} } };
    list.add(0, "a", "A");
    std::filesystem::copy_file(roots.campaign / "puzzles/puzzle0.scr", roots.campaign / "puzzles/puzzle1001.scr");
    sokoban::saveDemoList(sokoban::demoListPath(roots.campaign), list);
    const std::filesystem::path output = temp.path() / "package/assets";
    (void)sokoban::stageContent(roots, output, "1.2.3");
    CHECK(std::filesystem::exists(output / "textures/hero.png"));
    (void)sokoban::stageContent(roots, output, "1.2.3", { .playOnly = true });
    sokoban::validateContentPackage(output, "1.2.3");
    CHECK(std::filesystem::exists(output / "campaign/demo.json"));
    CHECK(!std::filesystem::exists(output / "textures/hero.png"));
    CHECK(std::filesystem::exists(output / "models/hero.gltf"));

    list.add(0, "b", "B");
    sokoban::saveDemoList(sokoban::demoListPath(roots.campaign), list);
    checkThrows([&] { (void)sokoban::collectContentInventory(roots); }, "a demo's level without a board");
}

void testUnassignedLegacySelectorIsStaged()
{
    ScopedTestDirectory temp("sokoban-content-pipeline");
    const auto roots = createValidContent(temp.path());
    writeFile(
        roots.campaign / "overworld.scr",
        "@selector {\"id\":1,\"cell\":[1,0,1],"
        "\"target\":{\"puzzle\":0}}\n"
        "@selector {\"id\":2,\"cell\":[2,0,1],\"target\":null}\n\n"
        "@layer 0\n...\n\n@layer 1\nC  \n");

    const std::filesystem::path output =
        temp.path() / "unassigned-legacy-package/assets";
    (void)sokoban::stageContent(roots, output, "1.2.3");
    CHECK_MESSAGE(
        std::filesystem::is_regular_file(output / "campaign/overworld.scr"),
        "legacy overworld with an unassigned selector is staged");
}

void testComposedOverworldIsValidatedAndStaged()
{
    ScopedTestDirectory temp("sokoban-content-pipeline");
    const auto roots = createValidContent(temp.path());
    std::filesystem::remove(roots.campaign / "overworld.scr");
    writeFile(
        roots.campaign / "puzzles/puzzle1.scr",
        "@layer 0\n...\n\n@layer 1\n.CE\n");
    writeFile(
        roots.campaign / "puzzles/puzzle0.json",
        R"json({"format":1,"name":"First Light"})json");
    writeFile(
        roots.campaign / "overworld/screen1.scr",
        "@selector {\"id\":1,\"cell\":[1,0,1],"
        "\"target\":{\"puzzle\":0}}\n"
        "@selector {\"id\":2,\"cell\":[2,0,1],\"target\":null}\n\n"
        "@layer 0\n...\n\n@layer 1\nC  \n");
    writeFile(
        roots.campaign / "overworld/layout.json",
        R"json({
          "format":3,
          "screenSize":[3,1],
          "screens":[{"id":1,"file":"screen1.scr","slot":[0,0]}]
        })json");

    const sokoban::ContentInventory inventory =
        sokoban::collectContentInventory(roots);
    CHECK_MESSAGE(
        contains(inventory, "campaign/overworld/layout.json"),
        "composed overworld layout included");
    CHECK_MESSAGE(
        contains(inventory, "campaign/overworld/screen1.scr"),
        "composed overworld screen included");
    CHECK_MESSAGE(
        contains(inventory, "campaign/puzzles/puzzle1.scr"),
        "unlinked puzzle does not block composed staging");
    CHECK_MESSAGE(
        !contains(inventory, "campaign/overworld.scr"),
        "legacy overworld omitted when layout exists");
    CHECK(inventory.groundGeometrySources.size() == 3);
    CHECK(std::ranges::count_if(inventory.groundGeometrySources,
        [](const auto& source) { return source.composedOverworld; }) == 1);

    const std::filesystem::path output =
        temp.path() / "composed-package/assets";
    (void)sokoban::stageContent(roots, output, "1.2.3");
    CHECK_MESSAGE(
        std::filesystem::is_regular_file(
            output / "campaign/overworld/layout.json"),
        "composed layout staged");
    CHECK_MESSAGE(
        std::filesystem::is_regular_file(
            output / "campaign/overworld/screen1.scr"),
        "composed screen staged");
    const auto composedArtifact = sokoban::loadProcessedGroundArtifact(
        output / sokoban::groundGeometryArtifactPath("overworld/layout.json"));
    const auto map = sokoban::OverworldMap::load(roots.campaign / "overworld");
    const auto manifestData = sokoban::AssetManifest::loadFromFile(roots.assets / "manifest.json");
    CHECK(composedArtifact.sourceFingerprint ==
        sokoban::boardGroundGeometryFingerprint(map.board(), manifestData));
    CHECK(sokoban::groundGeometryArtifactPath("overworld/layout.json") ==
        sokoban::groundGeometryArtifactPath("overworld.scr"));
}

void testBakedThumbnailsAreStaged()
{
    ScopedTestDirectory temp("sokoban-content-pipeline");
    const auto roots = createValidContent(temp.path());

    // Nothing declares thumbnails - they are editor pictures, not manifest
    // assets - so they used to be dropped. Staging wipes the output root and
    // copies only what it was told about, and every build re-stages, so a bake
    // survived until the next build and the palette then fell back to coloured
    // squares while the files sat untouched in the source tree.
    const std::string wall =
        sokoban::tileThumbnails::assetPathFor(sokoban::TileType::Wall);
    const std::string player =
        sokoban::tileThumbnails::assetPathFor(sokoban::TileType::Player);
    writeFile(roots.assets / wall, "png");
    writeFile(roots.assets / player, "png");

    const sokoban::ContentInventory inventory =
        sokoban::collectContentInventory(roots);
    CHECK_MESSAGE(contains(inventory, wall), "baked thumbnail included");
    CHECK_MESSAGE(contains(inventory, player), "second baked thumbnail included");

    const std::filesystem::path output = temp.path() / "thumbnails/assets";
    (void)sokoban::stageContent(roots, output, "1.2.3");
    CHECK_MESSAGE(
        std::filesystem::is_regular_file(output / wall),
        "baked thumbnail staged to the runtime root");
}

void testMissingThumbnailsAreNotFatal()
{
    ScopedTestDirectory temp("sokoban-content-pipeline");
    const auto roots = createValidContent(temp.path());

    // Before the first bake there is nothing to copy. Unlike a manifest asset,
    // a thumbnail that is not there must cost the palette a picture rather
    // than refuse to stage the game at all.
    const sokoban::ContentInventory inventory =
        sokoban::collectContentInventory(roots);
    CHECK_MESSAGE(
        !contains(
            inventory,
            sokoban::tileThumbnails::assetPathFor(sokoban::TileType::Wall)),
        "absent thumbnail is not staged");
    CHECK_MESSAGE(contains(inventory, "manifest.json"), "staging still succeeds");

    // A partial bake is normal too: one tile present must not drag in the rest.
    const std::string wall =
        sokoban::tileThumbnails::assetPathFor(sokoban::TileType::Wall);
    writeFile(roots.assets / wall, "png");
    const sokoban::ContentInventory partial =
        sokoban::collectContentInventory(roots);
    CHECK_MESSAGE(contains(partial, wall), "the one baked thumbnail is staged");
    CHECK_MESSAGE(
        !contains(
            partial,
            sokoban::tileThumbnails::assetPathFor(sokoban::TileType::Player)),
        "the tiles never baked are still skipped");
}

void testGltfTextureSourcesAreCanonicalAndInterpretationAware()
{
    ScopedTestDirectory temp("sokoban-content-pipeline");
    const auto roots = createValidContent(temp.path());
    constexpr std::string_view inlinePng = "data:image/png;base64,AAAA";
    writeFile(roots.assets / "textures/shared.png", "png");
    writeFile(
        roots.assets / "models/hero.gltf",
        R"json({
  "asset":{"version":"2.0"},
  "buffers":[{"uri":"hero.bin","byteLength":4}],
  "images":[
    {"name":"Shared A","uri":"../textures/shared.png"},
    {"name":"Shared B","uri":"../textures/./shared.png"},
    {"name":"Inline","uri":"data:image/png;base64,AAAA"}
  ],
  "samplers":[{
    "name":"Authored sampler",
    "magFilter":9728,
    "minFilter":9985,
    "wrapS":33071,
    "wrapT":33648
  }],
  "textures":[
    {"name":"Color A","source":0,"sampler":0},
    {"name":"Color B","source":1,"sampler":0},
    {"name":"Inline data","source":2},
    {"name":"Default data reuse","source":0}
  ],
  "materials":[{
    "name":"Mixed interpretation",
    "pbrMetallicRoughness":{
      "baseColorTexture":{"index":0,"texCoord":1},
      "metallicRoughnessTexture":{"index":2}
    },
    "normalTexture":{"index":1},
    "occlusionTexture":{"index":3,"strength":0.6},
    "emissiveTexture":{"index":1}
  }]
})json");

    const sokoban::ContentInventory inventory =
        sokoban::collectContentInventory(roots);

    CHECK_MESSAGE(
        contains(inventory, "textures/shared.png"),
        "external glTF image included once at its canonical path");
    CHECK_MESSAGE(
        countExternalTextureSources(
            inventory,
            "textures/shared.png",
            sokoban::TextureColorSpace::Srgb) == 1,
        "duplicate external URI spellings deduplicate in sRGB");
    CHECK_MESSAGE(
        countExternalTextureSources(
            inventory,
            "textures/shared.png",
            sokoban::TextureColorSpace::Linear) == 2,
        "same external bytes retain distinct linear sampling interpretations");
    CHECK_MESSAGE(
        countDataUriTextureSources(
            inventory, inlinePng, sokoban::TextureColorSpace::Linear) == 1,
        "supported data URI enters the linear texture inventory");
    CHECK_MESSAGE(
        inventory.textureSources.size() == 6,
        "source, color and sampling interpretation form unique identities");
    const sokoban::ResolvedMaterialTexture* baseColor = findMaterialTexture(
        inventory,
        "models/hero.gltf",
        sokoban::MaterialTextureSemantic::BaseColor);
    CHECK_MESSAGE(baseColor != nullptr, "base-color material use is preserved");
    if (baseColor) {
        CHECK_MESSAGE(baseColor->assetLabel == "model 'Hero'", "model label preserved");
        CHECK_MESSAGE(baseColor->materialName == "Mixed interpretation",
            "material name preserved");
        CHECK_MESSAGE(baseColor->textureName == "Color A", "texture name preserved");
        CHECK_MESSAGE(baseColor->texcoord == 1U, "TEXCOORD_1 selection preserved");
        CHECK_MESSAGE(baseColor->identity.interpretation.colorSpace ==
                sokoban::TextureColorSpace::Srgb,
            "base color is interpreted as sRGB");
        CHECK_MESSAGE(baseColor->identity.interpretation.wrapU ==
                sokoban::TextureAddressMode::ClampToEdge,
            "wrap S preserved");
        CHECK_MESSAGE(baseColor->identity.interpretation.wrapV ==
                sokoban::TextureAddressMode::MirroredRepeat,
            "wrap T preserved");
        CHECK_MESSAGE(baseColor->identity.interpretation.magFilter ==
                sokoban::TextureMagnificationFilter::Nearest,
            "magnification filter preserved");
        CHECK_MESSAGE(baseColor->identity.interpretation.minFilter ==
                sokoban::TextureMinificationFilter::LinearMipmapNearest,
            "minification and mip filtering preserved");
    }
    const sokoban::ResolvedMaterialTexture* metallicRoughness =
        findMaterialTexture(
            inventory,
            "models/hero.gltf",
            sokoban::MaterialTextureSemantic::MetallicRoughness);
    CHECK_MESSAGE(metallicRoughness != nullptr,
        "metallic-roughness material use is preserved");
    if (metallicRoughness) {
        CHECK_MESSAGE(metallicRoughness->identity.interpretation.colorSpace ==
                sokoban::TextureColorSpace::Linear,
            "metallic-roughness is interpreted as linear data");
        CHECK_MESSAGE(metallicRoughness->identity.interpretation.magFilter ==
                sokoban::TextureMagnificationFilter::Linear,
            "absent sampler uses deterministic linear magnification");
        CHECK_MESSAGE(metallicRoughness->identity.interpretation.minFilter ==
                sokoban::TextureMinificationFilter::LinearMipmapLinear,
            "absent sampler uses deterministic trilinear minification");
    }
    const sokoban::ResolvedMaterialTexture* normal = findMaterialTexture(
        inventory,
        "models/hero.gltf",
        sokoban::MaterialTextureSemantic::Normal);
    const sokoban::ResolvedMaterialTexture* occlusion = findMaterialTexture(
        inventory,
        "models/hero.gltf",
        sokoban::MaterialTextureSemantic::Occlusion);
    CHECK_MESSAGE(normal != nullptr && occlusion != nullptr,
        "normal and occlusion material uses are preserved");
    if (normal && occlusion) {
        CHECK_MESSAGE(normal->identity != occlusion->identity,
            "different sampler interpretations do not deduplicate");
        CHECK_MESSAGE(normal->identity.interpretation.colorSpace ==
                sokoban::TextureColorSpace::Linear,
            "normal map is interpreted as linear data");
        CHECK_MESSAGE(occlusion->identity.interpretation.colorSpace ==
                sokoban::TextureColorSpace::Linear,
            "occlusion map is interpreted as linear data");
        CHECK_MESSAGE(occlusion->scale == 0.6f, "occlusion strength preserved");
    }
    const sokoban::ResolvedMaterialTexture* emissive = findMaterialTexture(
        inventory,
        "models/hero.gltf",
        sokoban::MaterialTextureSemantic::Emissive);
    CHECK_MESSAGE(emissive != nullptr, "emissive material use is preserved");
    if (emissive) {
        CHECK_MESSAGE(emissive->identity.interpretation.colorSpace ==
                sokoban::TextureColorSpace::Srgb,
            "emissive map is interpreted as sRGB");
    }
}

void testEmbeddedGlbTextureSourcesEnterInventory()
{
    ScopedTestDirectory temp("sokoban-content-pipeline");
    const auto roots = createValidContent(temp.path());
    writeFile(
        roots.assets / "manifest.json",
        replaceFirst(
            manifest(),
            "models/flag-a-blue.gltf",
            "models/flag-a-blue.glb"));
    constexpr uint8_t imageBytes[] { 1, 2, 3, 4 };
    writeGlb(
        roots.assets / "models/flag-a-blue.glb",
        R"json({
  "asset":{"version":"2.0"},
  "buffers":[{"byteLength":4}],
  "bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":4}],
  "images":[{"name":"Embedded","bufferView":0,"mimeType":"image/png"}],
  "textures":[{"name":"Embedded texture","source":0}],
  "materials":[{
    "name":"Dual use",
    "pbrMetallicRoughness":{"baseColorTexture":{"index":0}},
    "normalTexture":{"index":0}
  }]
})json",
        imageBytes);

    const sokoban::ContentInventory inventory =
        sokoban::collectContentInventory(roots);

    CHECK_MESSAGE(
        contains(inventory, "models/flag-a-blue.glb"),
        "GLB containing an embedded image is staged");
    CHECK_MESSAGE(
        countBufferViewTextureSources(
            inventory,
            "models/flag-a-blue.glb",
            0,
            sokoban::TextureColorSpace::Srgb) == 1,
        "embedded buffer view has an unambiguous sRGB identity");
    CHECK_MESSAGE(
        countBufferViewTextureSources(
            inventory,
            "models/flag-a-blue.glb",
            0,
            sokoban::TextureColorSpace::Linear) == 1,
        "embedded bytes used as data have a separate identity");
}

void testGltfTextureTraversalIsRejected()
{
    ScopedTestDirectory temp("sokoban-content-pipeline");
    const auto roots = createValidContent(temp.path());
    writeFile(temp.path() / "outside.png", "outside");
    writeFile(
        roots.assets / "models/hero.gltf",
        R"json({
  "asset":{"version":"2.0"},
  "images":[{"uri":"../../outside.png"}],
  "textures":[{"source":0}],
  "materials":[{
    "pbrMetallicRoughness":{"baseColorTexture":{"index":0}}
  }]
})json");
    checkThrows(
        [&] { (void)sokoban::collectContentInventory(roots); },
        "external glTF image cannot traverse outside the asset root");

    writeFile(
        roots.assets / "models/hero.gltf",
        R"json({
  "asset":{"version":"2.0"},
  "images":[{"uri":"%2e%2e/outside.png"}],
  "textures":[{"source":0}],
  "materials":[{
    "pbrMetallicRoughness":{"baseColorTexture":{"index":0}}
  }]
})json");
    checkThrows(
        [&] { (void)sokoban::collectContentInventory(roots); },
        "percent-encoded glTF traversal is rejected rather than reinterpreted");
}

void testUnsupportedGltfTextureSemanticsHaveContext()
{
    ScopedTestDirectory temp("sokoban-content-pipeline");
    const auto roots = createValidContent(temp.path());
    writeFile(
        roots.assets / "models/hero.gltf",
        R"json({
  "asset":{"version":"2.0"},
  "extensionsUsed":["KHR_texture_transform"],
  "images":[{"name":"Paint image","uri":"data:image/png;base64,AAAA"}],
  "textures":[{"name":"Paint texture","source":0}],
  "materials":[{
    "name":"Paint material",
    "pbrMetallicRoughness":{"baseColorTexture":{
      "index":0,
      "extensions":{"KHR_texture_transform":{"offset":[0.25,0.5]}}
    }}
  }]
})json");
    checkThrowsContaining(
        [&] { (void)sokoban::collectContentInventory(roots); },
        {
            "model 'Hero'",
            "Paint material",
            "Paint texture",
            "KHR_texture_transform",
        },
        "unsupported texture transform reports model, material and texture");

    // A transform that changes nothing (the Kenney kits attach one naming
    // only the texture coordinate set already in use) is accepted.
    writeFile(
        roots.assets / "models/hero.gltf",
        R"json({
  "asset":{"version":"2.0"},
  "extensionsUsed":["KHR_texture_transform"],
  "images":[{"name":"Paint image","uri":"data:image/png;base64,AAAA"}],
  "textures":[{"name":"Paint texture","source":0}],
  "materials":[{
    "name":"Paint material",
    "pbrMetallicRoughness":{"baseColorTexture":{
      "index":0,
      "extensions":{"KHR_texture_transform":{"texCoord":0}}
    }}
  }]
})json");
    bool identityAccepted = true;
    try {
        (void)sokoban::collectContentInventory(roots);
    } catch (const std::exception&) {
        identityAccepted = false;
    }
    CHECK_MESSAGE(identityAccepted, "identity texture transform is accepted");

    writeFile(
        roots.assets / "models/hero.gltf",
        R"json({
  "asset":{"version":"2.0"},
  "images":[{"uri":"data:image/png;base64,AAAA"}],
  "textures":[{"name":"UV2 texture","source":0}],
  "materials":[{
    "name":"UV2 material",
    "normalTexture":{"index":0,"texCoord":2}
  }]
})json");
    checkThrowsContaining(
        [&] { (void)sokoban::collectContentInventory(roots); },
        {
            "model 'Hero'",
            "UV2 material",
            "UV2 texture",
            "TEXCOORD_0 and TEXCOORD_1",
        },
        "unsupported UV set reports model, material and texture");
}

// A language file is checked against the registry when it is staged, so a
// stale key or a broken placeholder stops the build.
void testLanguageFilesAreValidated()
{
    ScopedTestDirectory temp("sokoban-content-languages");
    const auto roots = createValidContent(temp.path());
    const std::string_view language = sokoban::config::shippedLanguages.front();
    const auto file = sokoban::languageFilePath(roots.assets, language);

    writeFile(file, languageFile(language, R"({"Common":{"Bcak":"Voltar"}})"));
    checkThrowsContaining(
        [&] { (void)sokoban::collectContentInventory(roots); },
        { "language file", "Common.Bcak", "no such string" },
        "a key the registry lacks is reported by name");

    writeFile(file, languageFile(language, R"({"Shell":{"SlotNumber":"Espaço"}})"));
    checkThrowsContaining(
        [&] { (void)sokoban::collectContentInventory(roots); },
        { "Shell.SlotNumber", "placeholders differ", "{slot}" },
        "a dropped placeholder is reported");

    writeFile(file, languageFile("xx"));
    checkThrowsContaining(
        [&] { (void)sokoban::collectContentInventory(roots); },
        { "\"language\" is xx" },
        "a file that names another language is rejected");

    std::filesystem::remove(file);
    checkThrowsContaining(
        [&] { (void)sokoban::collectContentInventory(roots); },
        { "language file", "missing" },
        "a shipped language without a file is rejected");

    writeFile(file, languageFile(language));
    (void)sokoban::collectContentInventory(roots);
}

void testDraftSoundSets()
{
    ScopedTestDirectory temp("sokoban-content-draft-sounds");
    const auto roots = createValidContent(temp.path());
    const auto withDraft = replaceFirst(
        manifest(),
        "{ \"name\": \"footsteps\", \"files\": [\"audio/step.ogg\"] }",
        "{ \"name\": \"footsteps\", \"files\": [\"audio/step.ogg\", \"audio/missing.ogg\"] },"
        "{ \"name\": \"laser\", \"files\": [] }");
    writeFile(roots.assets / "manifest.json", withDraft);
    const auto output = temp.path() / "staged";
    const auto inventory = sokoban::stageContent(roots, output, "draft-test");
    CHECK_MESSAGE(contains(inventory, "audio/step.ogg"), "available sound variations staged");
    CHECK_MESSAGE(!contains(inventory, "audio/missing.ogg"), "missing draft variation skipped");
    sokoban::validateContentPackage(output, "draft-test");
    writeFile(roots.assets / "audio/missing.ogg");
    CHECK_MESSAGE(contains(sokoban::collectContentInventory(roots), "audio/missing.ogg"),
        "a completed draft is included on the next build");
    writeFile(roots.assets / "manifest.json", replaceFirst(withDraft, "audio/missing.ogg", "../outside.ogg"));
    checkThrows([&] { (void)sokoban::collectContentInventory(roots); },
        "missing sound paths still cannot escape assets");
}

void testPuzzleCatalogRejectsPaddedNamesAndAliases()
{
    TEST("puzzleCatalogRejectsPaddedNamesAndAliases");
    const ScopedTestDirectory temp("sokoban-puzzle-catalog-names");
    const auto roots = createValidContent(temp.path());
    const auto puzzle = roots.campaign / "puzzles/puzzle0.scr";
    const auto padded = roots.campaign / "puzzles/puzzle00.scr";
    const auto contents = readFile(puzzle);
    const auto validate = [&] { (void)sokoban::collectContentInventory(roots); };
    std::filesystem::rename(puzzle, padded);
    checkThrows(validate, "a padded puzzle filename is invalid");
    writeFile(puzzle, contents);
    checkThrowsContaining(validate, {"puzzle00.scr"}, "padded and canonical files cannot share an ID");
}

void testValidationFailures()
{
    ScopedTestDirectory temp("sokoban-content-pipeline");
    auto roots = createValidContent(temp.path());

    std::filesystem::remove(roots.assets / "audio/music.ogg");
    checkThrows([&] { (void)sokoban::collectContentInventory(roots); }, "missing manifest file");
    writeFile(roots.assets / "audio/music.ogg");

    writeFile(roots.assets / "manifest.json", manifest("../outside.png"));
    checkThrows([&] { (void)sokoban::collectContentInventory(roots); }, "asset path traversal");
    writeFile(roots.assets / "manifest.json", manifest());

    writeFile(
        roots.campaign / "puzzles/puzzle0.scr",
        "@decoration {\"model\":\"MissingDecoration\","
        "\"position\":[0.5,0.5,1.0],\"rotation\":[0,0,0],"
        "\"scale\":[1,1,1]}\n\n"
        "@layer 0\n...\n\n@layer 1\n.CE\n");
    checkThrows(
        [&] { (void)sokoban::collectContentInventory(roots); },
        "unknown decoration model");
    writeFile(
        roots.campaign / "puzzles/puzzle0.scr",
        "@layer 0\n...\n\n@layer 1\n.CE\n");

    writeFile(
        roots.campaign / "puzzles/puzzle0.scr",
        "@selector {\"id\":1,\"cell\":[1,0,1],"
        "\"target\":{\"puzzle\":0}}\n\n"
        "@layer 0\n...\n\n@layer 1\nC E\n");
    checkThrows(
        [&] { (void)sokoban::collectContentInventory(roots); },
        "selector outside overworld");
    writeFile(
        roots.campaign / "puzzles/puzzle0.scr",
        "@layer 0\n...\n\n@layer 1\n.CE\n");

    writeFile(
        roots.campaign / "overworld.scr",
        "@selector {\"id\":1,\"cell\":[1,0,1],\"target\":null}\n\n"
        "@layer 0\n...\n\n@layer 1\nC  \n");
    CHECK_MESSAGE(
        contains(
            sokoban::collectContentInventory(roots),
            "campaign/overworld.scr"),
        "an overworld with only an unassigned selector remains stageable");
    writeFile(
        roots.campaign / "overworld.scr",
        "@selector {\"id\":1,\"cell\":[1,0,1],"
        "\"target\":{\"puzzle\":4}}\n\n"
        "@layer 0\n...\n\n@layer 1\nC  \n");
    checkThrows(
        [&] { (void)sokoban::collectContentInventory(roots); },
        "missing overworld target");
    writeFile(
        roots.campaign / "overworld.scr",
        "@selector {\"id\":1,\"cell\":[1,0,1],"
        "\"target\":{\"puzzle\":0}}\n\n"
        "@layer 0\n...\n\n@layer 1\nCE \n");
    checkThrows(
        [&] { (void)sokoban::collectContentInventory(roots); },
        "end tile in overworld");
    writeFile(
        roots.campaign / "overworld.scr",
        "@selector {\"id\":1,\"cell\":[1,0,1],"
        "\"target\":{\"puzzle\":0}}\n\n"
        "@layer 0\n...\n\n@layer 1\nC  \n");

    writeFile(
        roots.campaign / "puzzles/puzzle1.scr",
        "@layer 0\n...\n\n@layer 1\n.CE\n");
    CHECK_MESSAGE(
        contains(
            sokoban::collectContentInventory(roots),
            "campaign/puzzles/puzzle1.scr"),
        "missing selector coverage remains repairable after startup");
    std::filesystem::remove(roots.campaign / "puzzles/puzzle1.scr");


    writeFile(roots.campaign / "puzzles/puzzle3.scr", "@layer 0\n...\n\n@layer 1\n.CE\n");
    CHECK(contains(sokoban::collectContentInventory(roots), "campaign/puzzles/puzzle3.scr"));

    checkThrows(
        [&] { (void)sokoban::stageContent(roots, roots.assets, "1.0"); },
        "source root cannot be staging output");
}

} // namespace

int main()
{
    try {
        testInventoryAndStaging();
        testStagedContentIndexValidation();
        testIncrementalStagingMatchesACleanStage();
        testGroundArtifactsAreGeneratedAndIndexed();
        testNativeGroundModulesNeedNoGeneratedGroundArtifacts();
        testGroundArtifactSkipRecoversMissingCorruptAndStaleOutput();
        testRuntimeIndexRefreshTracksEditorMutations();
        testPuzzleEditorPublishesAStartupValidPackage();
        testMakerPublishesToAFreshShippingPackage();
        testDemoIsStagedWithoutWhatPlayDoesNotRead();
        testUnassignedLegacySelectorIsStaged();
        testComposedOverworldIsValidatedAndStaged();
        testBakedThumbnailsAreStaged();
        testMissingThumbnailsAreNotFatal();
        testGltfTextureSourcesAreCanonicalAndInterpretationAware();
        testEmbeddedGlbTextureSourcesEnterInventory();
        testGltfTextureTraversalIsRejected();
        testUnsupportedGltfTextureSemanticsHaveContext();
        testLanguageFilesAreValidated();
        testDraftSoundSets();
        testPuzzleCatalogRejectsPaddedNamesAndAliases();
        testValidationFailures();
    } catch (const std::exception& error) {
        std::cerr << "UNEXPECTED EXCEPTION: " << error.what() << '\n';
        return 1;
    } catch (...) {
        std::cerr << "UNEXPECTED NON-STANDARD EXCEPTION\n";
        return 1;
    }

    if (failures != 0) {
        std::cerr << failures << " content pipeline checks failed\n";
        return 1;
    }
    std::cout << "All content pipeline checks passed\n";
    return 0;
}
