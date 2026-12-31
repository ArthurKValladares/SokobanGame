#include "TestAssetRoot.hpp"
#include "TestHarness.hpp"

#include "engine/AssetManifest.hpp"
#include "engine/PuzzleCatalog.hpp"
#include "engine/GroundTileGeometry.hpp"
#include "engine/render/GltfMesh.hpp"
#include "engine/render/RuntimeTextureCatalog.hpp"
#include "engine/render/TextureSourceLoader.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

using Json = nlohmann::json;

constexpr const char* validManifest = R"json(
{
  "format": 1,
  "textures": [
    { "name": "Unused", "path": "textures/unused.png" },
    { "name": "Tex", "path": "textures/tex.png" },
    { "name": "PrimitiveA", "path": "textures/a.png" },
    { "name": "Spacer", "path": "textures/spacer.png" },
    { "name": "PrimitiveB", "path": "textures/b.png" }
  ],
  "models": [
    {
      "name": "Box",
      "path": "models/box.gltf",
      "preserveSourceScale": true
    },
    {
      "name": "Hero",
      "path": "models/hero.glb",
      "geometry": "skinned",
      "material": { "mode": "texture", "texture": "Tex" },
      "attachments": [
        {
          "path": "models/sword.gltf",
          "node": "handslot.r",
          "rotateHalfTurn": true
        }
      ],
      "preserveAspectRatio": true,
      "rotateHalfTurn": true,
      "role": "player"
    },
    {
      "name": "Belt",
      "path": "models/belt.gltf",
      "material": {
        "mode": "primitive-materials",
        "slots": [
          { "texture": "PrimitiveA" },
          { "texture": "PrimitiveB", "scrollV": true }
        ]
      }
    }
  ],
  "animations": [
    { "name": "Idle", "path": "anims/idle.glb", "clip": 8, "role": "player-idle" },
    { "name": "Move", "path": "anims/move.glb", "clip": 7, "role": "player-move" },
    { "name": "Push", "path": "anims/push.glb", "clip": 1, "role": "player-push" },
    { "name": "Death", "path": "anims/death.glb", "clip": 3, "role": "player-death" },
    { "name": "DeadIdle", "path": "anims/death.glb", "clip": 4, "role": "player-dead-idle" }
  ],
  "tiles": [
    { "tile": "Wall", "model": "Box", "scale": 1.25 },
    { "tile": "Player", "model": "Hero", "scale": 1.1 },
    { "tile": "Ground", "scale": 0.9 }
  ],
  "sounds": [
    {
      "name": "footsteps",
      "volume": 0.3,
      "files": ["audio/step with spaces 1.ogg", "audio/step2.ogg"]
    }
  ],
  "music": [
    { "puzzle": 0, "file": "audio/track zero.ogg" },
    { "puzzle": 2, "file": "audio/track two.ogg", "volume": 0.8 }
  ]
}
)json";

void checkJsonThrows(const auto& mutate, const char* label)
{
    Json json = Json::parse(validManifest);
    mutate(json);
    checkThrows([&] { (void)sokoban::AssetManifest::parse(json.dump()); }, label);
}

void testValidManifest()
{
    using sokoban::AssetManifest;
    const AssetManifest manifest = AssetManifest::parse(validManifest);

    CHECK_MESSAGE(manifest.textures().size() == 5, "five textures");
    CHECK_MESSAGE(!manifest.textures()[0].tiling, "textures clamp unless marked tiling");
    CHECK_MESSAGE(manifest.textures()[0].filter == sokoban::TextureFilter::Nearest,
        "textures point sample unless asked for linear");
    CHECK_MESSAGE(manifest.textures()[0].colorSpace == sokoban::TextureColorSpace::Srgb,
        "textures are colour unless declared linear data");

    // Address mode, filtering, and colour space are independent: the splat
    // map wants clamped + linear + linear-data, which no single flag covers.
    const AssetManifest sampled = AssetManifest::parse(R"({
  "format": 1,
  "textures": [
    { "name": "Tex", "path": "t.png", "tiling": true, "filter": "linear" },
    { "name": "Data", "path": "d.png", "filter": "linear", "colorSpace": "linear" },
    { "name": "CustomMask", "path": "mask.png", "tiling": true, "splatWeights": true }
  ],
  "models": [ { "name": "Hero", "path": "h.glb", "geometry": "skinned", "role": "player" } ],
  "animations": [
    { "name": "Idle", "path": "a.glb", "role": "player-idle" },
    { "name": "Move", "path": "a.glb", "role": "player-move" },
    { "name": "Push", "path": "a.glb", "role": "player-push" },
    { "name": "Death", "path": "a.glb", "role": "player-death" },
    { "name": "DeadIdle", "path": "a.glb", "role": "player-dead-idle" }
  ]
})");
    CHECK_MESSAGE(sampled.textures()[0].tiling, "tiling flag parsed");
    CHECK_MESSAGE(sampled.textures()[0].filter == sokoban::TextureFilter::Linear,
        "linear filter parsed");
    CHECK_MESSAGE(sampled.textures()[0].colorSpace == sokoban::TextureColorSpace::Srgb,
        "tiling does not imply linear colour space");
    CHECK_MESSAGE(!sampled.textures()[1].tiling,
        "linear filtering does not imply repeat addressing");
    CHECK_MESSAGE(sampled.textures()[1].filter == sokoban::TextureFilter::Linear,
        "linear filter parsed on data texture");
    CHECK_MESSAGE(sampled.textures()[1].colorSpace == sokoban::TextureColorSpace::Linear,
        "linear colour space parsed");
    CHECK(sampled.textures()[2].splatWeights);
    const auto customMask = sokoban::manifestTextureSourceIdentity(sampled.textures()[2], "mask.png");
    CHECK(customMask.interpretation.splatWeights);
    CHECK(customMask.interpretation.colorSpace == sokoban::TextureColorSpace::Linear);
    CHECK(customMask.interpretation.wrapU == sokoban::TextureAddressMode::ClampToEdge);
    CHECK(customMask.interpretation.wrapV == sokoban::TextureAddressMode::ClampToEdge);
    CHECK(customMask.interpretation.magFilter == sokoban::TextureMagnificationFilter::Linear);
    CHECK_MESSAGE(manifest.models().size() == 3, "three models");
    CHECK_MESSAGE(manifest.animations().size() == 5, "five animations");

    const sokoban::RenderModel box = manifest.modelIdByName("Box");
    CHECK_MESSAGE(manifest.model(box).preserveSourceScale,
        "box preserves authored source scale");
    CHECK_MESSAGE(
        manifest.model(box).materialMode == sokoban::ModelMaterialMode::Auto,
        "models use their authored glTF material by default");

    Json explicitNone = Json::parse(validManifest);
    explicitNone["models"][0]["material"] = { { "mode", "none" } };
    const sokoban::AssetManifest withoutAuthoredMaterial =
        sokoban::AssetManifest::parse(explicitNone.dump());
    CHECK_MESSAGE(
        withoutAuthoredMaterial.model(box).materialMode ==
            sokoban::ModelMaterialMode::Untextured,
        "explicit none disables authored glTF material textures");

    const sokoban::RenderModel hero = manifest.modelIdByName("Hero");
    CHECK_MESSAGE(!hero.isCube(), "hero id valid");
    CHECK_MESSAGE(manifest.playerModel() == hero, "player role resolved");
    CHECK_MESSAGE(manifest.model(hero).geometry == sokoban::ModelGeometry::Skinned, "hero skinned");
    CHECK_MESSAGE(manifest.model(hero).preserveAspectRatio, "hero preserves aspect");
    CHECK_MESSAGE(manifest.model(hero).rotateHalfTurn, "hero rotates half turn");
    CHECK_MESSAGE(manifest.model(hero).materialMode == sokoban::ModelMaterialMode::SingleTexture,
        "hero single texture");
    CHECK_MESSAGE(manifest.model(hero).textureIndex == 1, "hero texture index resolved by name");
    CHECK_MESSAGE(manifest.model(hero).attachments.size() == 1,
        "hero attachment parsed");
    CHECK_MESSAGE(manifest.model(hero).attachments[0].path == "models/sword.gltf" &&
            manifest.model(hero).attachments[0].node == "handslot.r",
        "attachment path and node preserved");
    CHECK_MESSAGE(manifest.model(hero).attachments[0].rotateHalfTurn,
        "attachment local half turn parsed");

    const sokoban::RenderModel belt = manifest.modelIdByName("Belt");
    CHECK_MESSAGE(manifest.model(belt).hasScrollingMaterial(), "scrolling material flag");
    CHECK_MESSAGE(manifest.model(belt).materialMode == sokoban::ModelMaterialMode::PrimitiveMaterials,
        "belt primitive material");
    CHECK_MESSAGE(manifest.model(belt).primitiveMaterials.size() == 2,
        "belt material slot count");
    CHECK_MESSAGE(manifest.model(belt).primitiveMaterials[0].textureIndex == 2 &&
            manifest.model(belt).primitiveMaterials[1].textureIndex == 4,
        "each primitive texture resolved independently by name");
    CHECK_MESSAGE(!manifest.model(belt).primitiveMaterials[0].scrollV &&
            manifest.model(belt).primitiveMaterials[1].scrollV,
        "per-material behavior stays independent of descriptor index");

    CHECK_MESSAGE(manifest.playerIdleAnimation() == manifest.animationIdByName("Idle"), "idle role");
    CHECK_MESSAGE(manifest.playerMoveAnimation() == manifest.animationIdByName("Move"), "move role");
    CHECK_MESSAGE(manifest.playerPushAnimation() == manifest.animationIdByName("Push"), "push role");
    CHECK_MESSAGE(manifest.playerDeathAnimation() == manifest.animationIdByName("Death"), "death role");
    CHECK_MESSAGE(manifest.playerDeadIdleAnimation() == manifest.animationIdByName("DeadIdle"),
        "dead idle role");
    CHECK_MESSAGE(manifest.animation(manifest.playerDeathAnimation()).clip == 3, "death clip number");
    CHECK_MESSAGE(manifest.animation(manifest.playerDeadIdleAnimation()).clip == 4,
        "dead idle clip number");
    CHECK_MESSAGE(manifest.animation(manifest.playerIdleAnimation()).clip == 8, "idle clip");
    CHECK_MESSAGE(manifest.animation(manifest.playerIdleAnimation()).path == "anims/idle.glb",
        "animation path parsed");

    CHECK_MESSAGE(manifest.modelForTile(sokoban::TileType::Wall) == manifest.modelIdByName("Box"),
        "wall tile model");
    CHECK_MESSAGE(manifest.tileScale(sokoban::TileType::Wall) == 1.25f, "wall tile scale");
    CHECK_MESSAGE(manifest.tileEntries().size() == 3, "authored tile entries retained");
    CHECK_MESSAGE(manifest.modelForTile(sokoban::TileType::Ground).isCube(), "ground stays cube");
    CHECK_MESSAGE(manifest.tileScale(sokoban::TileType::Ground) == 0.9f, "ground scale without model");
    CHECK_MESSAGE(manifest.modelForTile(sokoban::TileType::End).isCube(), "unlisted tile defaults to cube");
    CHECK_MESSAGE(manifest.tileScale(sokoban::TileType::End) == 1.0f, "unlisted tile default scale");

    CHECK_MESSAGE(manifest.soundSet("footsteps").size() == 2, "footstep files");
    CHECK_MESSAGE(manifest.soundSet("footsteps")[0] == "audio/step with spaces 1.ogg",
        "sound path with spaces");
    CHECK_MESSAGE(manifest.soundSet("missing").empty(), "unknown sound set is empty");
    CHECK_MESSAGE(manifest.soundSetVolume("footsteps") == 0.3f, "sound set volume");
    CHECK_MESSAGE(manifest.soundSetVolume("missing") == 1.0f, "unknown sound set volume defaults to 1");

    CHECK_MESSAGE(manifest.musicForPuzzle(0) != nullptr && *manifest.musicForPuzzle(0) == "audio/track zero.ogg",
        "music puzzle 0");
    CHECK_MESSAGE(manifest.musicForPuzzle(1) == nullptr, "no music for puzzle 1");
    CHECK_MESSAGE(manifest.musicForPuzzle(2) != nullptr, "music puzzle 2");
    CHECK_MESSAGE(manifest.musicTracks()[0].volume == 1.0f, "music volume defaults to 1");
    CHECK_MESSAGE(manifest.musicTracks()[1].volume == 0.8f, "music track volume parsed");
}

void testSyntaxAndSchemaFailures()
{
    using sokoban::AssetManifest;
    checkThrows([&] { (void)AssetManifest::parse("{]"); }, "malformed JSON");
    checkThrows([&] { (void)AssetManifest::parse("[]"); }, "root must be object");
    checkThrows([&] { (void)AssetManifest::parse("{}"); }, "format is required");
    checkJsonThrows([](Json& json) { json["format"] = 3; }, "unsupported format");

    checkJsonThrows([](Json& json) { json["bogus"] = true; }, "unknown root property");
    checkJsonThrows([](Json& json) { json["textures"] = "wrong"; }, "array type enforced");
    // A typo in these must not silently fall back to the default sampling.
    checkJsonThrows([](Json& json) { json["textures"][0]["filter"] = "bilinear"; },
        "unknown texture filter");
    checkJsonThrows([](Json& json) { json["textures"][0]["colorSpace"] = "rec709"; },
        "unknown texture colour space");
    checkJsonThrows([](Json& json) { json["textures"][0]["path"] = 42; }, "string type enforced");
    checkJsonThrows([](Json& json) { json["models"][0]["mystery"] = true; },
        "unknown model property");
    checkJsonThrows([](Json& json) { json["models"][0]["preserveAspectRatio"] = 1; },
        "boolean type enforced");
    checkJsonThrows([](Json& json) { json["models"][0]["preserveSourceScale"] = 1; },
        "source scale boolean type enforced");
    checkJsonThrows([](Json& json) { json["animations"][0]["clip"] = -1; },
        "non-negative clip enforced");
    checkJsonThrows([](Json& json) { json["music"][0]["puzzle"] = -1; },
        "non-negative puzzle enforced");
    checkJsonThrows([](Json& json) {
        json["models"][0]["material"] = {
            { "mode", "none" }, { "texture", "Tex" },
        };
    }, "material mode fields enforced");
    checkJsonThrows([](Json& json) {
        json["models"][0]["material"] = {
            { "mode", "primitive-materials" },
        };
    }, "primitive material mappings required");
    checkJsonThrows([](Json& json) {
        json["models"][0]["material"] = {
            { "mode", "primitive-materials" },
            { "slots", Json::array() },
        };
    }, "primitive material mappings cannot be empty");
    checkJsonThrows([](Json& json) {
        json["models"][0]["attachments"] = {
            { { "path", "models/sword.gltf" }, { "node", "hand" } },
        };
    }, "static models cannot own skeleton attachments");
    checkJsonThrows([](Json& json) {
        json["models"][1]["attachments"] = {
            { { "path", "models/sword.gltf" } },
        };
    }, "attachment node is required");
}

void testDomainValidationFailures()
{
    checkJsonThrows([](Json& json) {
        json["tiles"].push_back({ { "tile", "Wall" }, { "model", "Missing" } });
    }, "unknown tile model");
    checkJsonThrows([](Json& json) {
        json["tiles"].push_back({ { "tile", "Bogus" }, { "scale", 2 } });
    }, "unknown tile name");
    checkJsonThrows([](Json& json) {
        json["tiles"].push_back({ { "tile", "Wall" }, { "scale", 2 } });
    }, "duplicate tile");
    checkJsonThrows([](Json& json) {
        json["models"].push_back({
            { "name", "Hero2" }, { "path", "p.glb" }, { "geometry", "skinned" },
            { "role", "player" },
        });
    }, "duplicate player role");
    checkJsonThrows([](Json& json) {
        json["models"].push_back({ { "name", "Box" }, { "path", "q.gltf" } });
    }, "duplicate model name");
    checkJsonThrows([](Json& json) {
        json["music"].push_back({ { "puzzle", 0 }, { "file", "again.ogg" } });
    }, "duplicate music puzzle");
    Json draft = Json::parse(validManifest);
    draft["sounds"].push_back({ { "name", "laser" }, { "files", Json::array() } });
    const auto draftManifest = sokoban::AssetManifest::parse(draft.dump());
    CHECK_MESSAGE(draftManifest.soundSet("laser").empty(), "draft sound set may have no files");
    checkJsonThrows([](Json& json) { json["sounds"][0]["volume"] = -1; },
        "negative sound volume");
    checkJsonThrows([](Json& json) {
        json["models"].push_back({
            { "name", "NoTex" }, { "path", "p.gltf" },
            { "material", { { "mode", "texture" }, { "texture", "Ghost" } } },
        });
    }, "unknown material texture");
    checkJsonThrows([](Json& json) {
        json["models"].push_back({
            { "name", "BadPrimitiveTexture" }, { "path", "p.gltf" },
            { "material", {
                { "mode", "primitive-materials" },
                { "slots", {
                    { { "texture", "PrimitiveA" } },
                    { { "texture", "Ghost" } },
                } },
            } },
        });
    }, "unknown primitive texture base");
    checkJsonThrows([](Json& json) { json["animations"].erase(2); },
        "missing player-push role");
    checkJsonThrows([](Json& json) { json["animations"].erase(3); },
        "missing player-death role");
    checkJsonThrows([](Json& json) { json["animations"].erase(4); },
        "missing player-dead-idle role");
}

// A splat map is weight data covering the board once, so all three sampling
// options differ from a normal colour atlas. Getting any one wrong is visible
// but easy to misdiagnose: repeat echoes painted spots across the board,
// nearest makes brush edges blocky, and sRGB silently skews every weight.
bool splatMapSamplingIsCorrect(
    const sokoban::AssetManifest& manifest,
    std::string_view name)
{
    const sokoban::RenderTexture id = manifest.findTextureIdByName(name);
    if (id.isNone()) {
        return false;
    }
    const sokoban::AssetManifest::Texture& texture =
        manifest.textures()[id.index()];
    return !texture.tiling &&
        texture.filter == sokoban::TextureFilter::Linear &&
        texture.colorSpace == sokoban::TextureColorSpace::Linear;
}

void testRuntimeTextureRegistration()
{
    using sokoban::AssetManifest;
    AssetManifest manifest = AssetManifest::parse(validManifest);
    const std::size_t original = manifest.textures().size();

    // Appending yields a fresh id and leaves existing ids alone, which is what
    // makes runtime registration safe: ids are indices into this list.
    const sokoban::RenderTexture existing =
        manifest.findTextureIdByName(manifest.textures()[0].name);
    const sokoban::RenderTexture added = manifest.addTexture({
        .name = "GroundSplatMapPuzzle47",
        .path = "custom/textures/GroundSplatMapPuzzle47.png",
        .filter = sokoban::TextureFilter::Linear,
        .colorSpace = sokoban::TextureColorSpace::Linear,
    });
    CHECK_MESSAGE(!added.isNone(), "runtime texture registered");
    CHECK_MESSAGE(manifest.textures().size() == original + 1, "texture list grew");
    CHECK_MESSAGE(manifest.findTextureIdByName("GroundSplatMapPuzzle47") == added,
        "registered texture resolves by name");
    CHECK_MESSAGE(manifest.findTextureIdByName(manifest.textures()[0].name) == existing,
        "existing texture ids are undisturbed");
    CHECK_MESSAGE(manifest.textures()[added.index()].colorSpace ==
            sokoban::TextureColorSpace::Linear,
        "registered sampling options are kept");

    // The same rules parsing enforces, since these would otherwise surface as
    // a duplicate name or an out-of-bounds descriptor index at draw time.
    CHECK_MESSAGE(manifest.addTexture({ .name = "GroundSplatMapPuzzle47", .path = "x.png" })
              .isNone(),
        "duplicate texture name rejected");
    CHECK_MESSAGE(manifest.addTexture({ .name = "", .path = "x.png" }).isNone(),
        "empty texture name rejected");
    CHECK_MESSAGE(manifest.addTexture({ .name = "NoPath", .path = "" }).isNone(),
        "empty texture path rejected");

    while (manifest.textures().size() < 80) {
        const sokoban::RenderTexture filler = manifest.addTexture({
            .name = "Filler" + std::to_string(manifest.textures().size()),
            .path = "filler.png",
        });
        CHECK_MESSAGE(!filler.isNone(), "filler texture registered");
    }
    CHECK_MESSAGE(manifest.textures().size() == 80,
        "manifest registration is not capped by the retired 64-slot layout");
    CHECK_MESSAGE(manifest.findTextureIdByName(manifest.textures()[0].name) == existing,
        "growing beyond the old descriptor cap preserves existing ids");

    Json largeManifestJson = Json::parse(validManifest);
    while (largeManifestJson["textures"].size() < 80) {
        const std::string suffix =
            std::to_string(largeManifestJson["textures"].size());
        largeManifestJson["textures"].push_back({
            { "name", "ParsedFiller" + suffix },
            { "path", "textures/filler" + suffix + ".png" },
        });
    }
    const AssetManifest largeManifest =
        AssetManifest::parse(largeManifestJson.dump());
    CHECK_MESSAGE(largeManifest.textures().size() == 80,
        "a parsed manifest may exceed the retired 64-texture cap");
}

void testRuntimeDecorationModelRegistration()
{
    using sokoban::AssetManifest;
    AssetManifest manifest = AssetManifest::parse(validManifest);
    const std::size_t original = manifest.models().size();
    const sokoban::RenderModel existing =
        manifest.modelIdByName(manifest.models().front().name);

    const sokoban::RenderModel added = manifest.addModel({
        .name = "Decoration_Tree",
        .path = "scenery/tree.gltf",
        .preserveSourceScale = true,
    });
    CHECK_MESSAGE(!added.isCube(), "runtime decoration model registered");
    CHECK_MESSAGE(manifest.models().size() == original + 1, "model list grew");
    CHECK_MESSAGE(manifest.modelIdByName("Decoration_Tree") == added,
        "registered model resolves by name");
    CHECK_MESSAGE(manifest.model(added).preserveSourceScale,
        "runtime decoration retains authored scale policy");
    CHECK_MESSAGE(manifest.modelIdByName(manifest.models().front().name) == existing,
        "existing model ids are undisturbed");
    CHECK_MESSAGE(manifest.addModel({
              .name = "Decoration_Tree",
              .path = "other.gltf",
          }).isCube(),
        "duplicate runtime model name rejected");
    CHECK_MESSAGE(manifest.addModel({ .name = "", .path = "x.gltf" }).isCube(),
        "empty runtime model name rejected");
    CHECK_MESSAGE(manifest.addModel({ .name = "NoPath", .path = "" }).isCube(),
        "empty runtime model path rejected");
}

void testDecorationMeshCanPreserveAuthoredScale()
{
    const std::optional<std::filesystem::path> root =
        configuredTestAssetRoot();
    if (!root.has_value()) {
        return;
    }

    const std::filesystem::path desk =
        *root / "KayKit Furniture Bits 1.0/Assets/gltf/desk.gltf";
    const sokoban::MeshData normalized = sokoban::loadGltfMesh(desk);
    const sokoban::MeshData authored = sokoban::loadGltfMesh(
        desk,
        {
            .preserveSourceScale = true,
        });

    bool normalizedInsideUnitCube = true;
    for (const sokoban::MeshVertex& vertex : normalized.vertices) {
        normalizedInsideUnitCube =
            normalizedInsideUnitCube &&
            vertex.position.x >= -0.0001f && vertex.position.x <= 1.0001f &&
            vertex.position.y >= -0.0001f && vertex.position.y <= 1.0001f &&
            vertex.position.z >= -0.0001f && vertex.position.z <= 1.0001f;
    }
    bool authoredKeepsWideBounds = false;
    for (const sokoban::MeshVertex& vertex : authored.vertices) {
        authoredKeepsWideBounds =
            authoredKeepsWideBounds ||
            vertex.position.x < -1.0f || vertex.position.x > 1.0f;
    }
    CHECK_MESSAGE(normalizedInsideUnitCube,
        "default mesh loading still normalizes into one tile");
    CHECK_MESSAGE(authoredKeepsWideBounds,
        "decoration mesh loading retains authored dimensions");
}

void testRealGameplayAudio(const std::filesystem::path& root,
    const sokoban::AssetManifest& manifest)
{
    struct RequiredCue {
        const char* name;
        std::size_t minimumVariations;
        bool loop = false;
    };
    constexpr std::array required {
        RequiredCue { "turret-fire", 2 }, RequiredCue { "enemy-attack", 2 },
        RequiredCue { "hero-death", 1 }, RequiredCue { "void-fall", 1 },
        RequiredCue { "unit-destroyed", 2 }, RequiredCue { "hero-landing", 2 },
        RequiredCue { "stone-impact", 2 }, RequiredCue { "metal-impact", 2 },
        RequiredCue { "wood-impact", 2 }, RequiredCue { "ice-impact", 2 },
        RequiredCue { "water-splash-light", 2 }, RequiredCue { "water-splash-heavy", 2 },
        RequiredCue { "water-skip", 2 }, RequiredCue { "witch-swap", 1 },
        RequiredCue { "crystal-form", 2 }, RequiredCue { "crystal-release", 2 },
        RequiredCue { "wardrobe-change", 1 }, RequiredCue { "protection-on", 1 },
        RequiredCue { "protection-off", 1 }, RequiredCue { "protection-hit", 2 },
        RequiredCue { "puzzle-complete", 1 }, RequiredCue { "campaign-complete", 1 },
        RequiredCue { "blocked-bump", 2 }, RequiredCue { "hero-select", 1 },
        RequiredCue { "undo", 1 }, RequiredCue { "restart", 1 },
        RequiredCue { "lock-engage", 1 }, RequiredCue { "lock-release", 1 },
        RequiredCue { "goal-enter", 1 }, RequiredCue { "goal-leave", 1 },
        RequiredCue { "lever-on", 1 }, RequiredCue { "lever-off", 1 },
        RequiredCue { "minecart-depart", 1 }, RequiredCue { "minecart-arrive", 1 },
        RequiredCue { "elevator-depart", 1 }, RequiredCue { "elevator-arrive", 1 },
        RequiredCue { "minecart-gate-close", 1 }, RequiredCue { "robot-reverse", 1 },
        RequiredCue { "bard-move", 2 }, RequiredCue { "ladder-step", 2 },
        RequiredCue { "robot-travel", 1, true }, RequiredCue { "ice-slide", 1, true },
        RequiredCue { "lily-drift", 1, true }, RequiredCue { "ui-navigate", 2 },
        RequiredCue { "ui-confirm", 1 }, RequiredCue { "ui-back", 1 },
        RequiredCue { "ui-adjust", 1 }, RequiredCue { "ui-error", 1 },
        RequiredCue { "ui-binding-accepted", 1 }, RequiredCue { "book-open", 1 },
        RequiredCue { "book-close", 1 }, RequiredCue { "book-page", 1 },
        RequiredCue { "world-enter", 1 }, RequiredCue { "world-return", 1 },
        RequiredCue { "world-discover", 1 },
    };
    for (const auto& cue : required) {
        const auto& files = manifest.soundSet(cue.name);
        CHECK_MESSAGE(files.size() >= cue.minimumVariations, cue.name);
        CHECK(manifest.soundSetVolume(cue.name) > 0.0f);
        CHECK(manifest.soundSetVolume(cue.name) <= 1.0f);
        std::vector<unsigned char> previousVariation;
        for (const auto& path : files) {
            CHECK(path.starts_with("custom/audio/") && path.ends_with(".wav"));
            CHECK(std::filesystem::is_regular_file(root / path));
            std::ifstream stream(root / path, std::ios::binary);
            const std::vector<unsigned char> data(
                (std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
            CHECK_MESSAGE(data.size() >= 46, path.c_str());
            if (data.size() < 46) {
                continue;
            }
            const auto u16 = [&](std::size_t offset) -> std::uint32_t {
                return static_cast<std::uint32_t>(data[offset]) |
                    (static_cast<std::uint32_t>(data[offset + 1]) << 8);
            };
            const auto u32 = [&](std::size_t offset) -> std::uint32_t {
                return u16(offset) | (u16(offset + 2) << 16);
            };
            const auto tag = [&](std::size_t offset) {
                return std::string(reinterpret_cast<const char*>(data.data() + offset), 4);
            };
            CHECK(tag(0) == "RIFF" && tag(8) == "WAVE");
            CHECK(tag(12) == "fmt " && u32(16) == 16);
            CHECK(u16(20) == 1 && u16(22) == 1); // PCM, mono.
            CHECK(u32(24) == 44100 && u16(34) == 16);
            CHECK(tag(36) == "data" && u32(40) + 44 == data.size());
            CHECK((data.size() - 44) % 2 == 0);
            const double seconds = static_cast<double>(data.size() - 44) / 88200.0;
            CHECK(seconds >= 0.05 && seconds <= 5.0);
            int peak = 0;
            int firstSample = 0;
            int previousSample = 0;
            int maximumAdjacentStep = 0;
            double squareSum = 0.0;
            for (std::size_t offset = 44; offset + 1 < data.size(); offset += 2) {
                const auto encoded = static_cast<int>(u16(offset));
                const int sample = encoded >= 32768 ? encoded - 65536 : encoded;
                peak = std::max(peak, std::abs(sample));
                squareSum += static_cast<double>(sample) * sample;
                if (offset == 44) {
                    firstSample = sample;
                } else {
                    maximumAdjacentStep = std::max(maximumAdjacentStep,
                        std::abs(sample - previousSample));
                }
                previousSample = sample;
            }
            CHECK(peak > 0 && peak < 32767);
            const double rms = std::sqrt(squareSum / ((data.size() - 44) / 2)) / 32768.0;
            CHECK(rms > 0.001 && rms < 0.5);
            if (cue.loop) {
                // A periodic loop may start between zero crossings. Its seam
                // must be no steeper than ordinary adjacent PCM samples.
                CHECK(seconds >= 1.0);
                const int wrapStep = std::abs(firstSample - previousSample);
                CHECK(wrapStep <= maximumAdjacentStep + 2);
                CHECK(wrapStep < 1638); // Below 5% of full scale.
            } else {
                CHECK(u16(44) == 0 && u16(data.size() - 2) == 0);
            }
            if (!previousVariation.empty()) {
                CHECK_MESSAGE(data != previousVariation, "gameplay sound variations contain different PCM");
            }
            previousVariation = data;
        }
    }
}

void testRealManifestFile()
{
    const std::optional<std::filesystem::path> root = configuredTestAssetRoot();
    if (!root.has_value()) {
        return;
    }
    using sokoban::AssetManifest;
    const AssetManifest manifest =
        AssetManifest::loadFromFile(*root / "manifest.json");
    CHECK_MESSAGE(!manifest.playerModel().isCube(), "real manifest has a player model");
    CHECK_MESSAGE(
        manifest.characterModel(sokoban::CharacterType::Lorekeeper) ==
            manifest.modelIdByName("Lorekeeper"),
        "real manifest resolves the lorekeeper character model");
    CHECK_MESSAGE(
        manifest.characterModel(sokoban::CharacterType::Knight) ==
            manifest.modelIdByName("Knight"),
        "real manifest resolves the knight character model");
    CHECK_MESSAGE(
        manifest.characterModel(sokoban::CharacterType::Thief) ==
            manifest.modelIdByName("Thief"),
        "real manifest resolves the thief character model");
    CHECK_MESSAGE(
        manifest.characterModel(sokoban::CharacterType::Rogue) ==
            manifest.modelIdByName("Paladin"),
        "real manifest resolves the paladin character model");
    CHECK(manifest.model(manifest.modelIdByName("Thief")).path ==
        "custom/pbr/models/Thief.glb");
    const auto& paladinModel = manifest.model(manifest.playerModel());
    CHECK(paladinModel.path == "custom/pbr/models/Paladin.glb");
    const auto paladinMesh = sokoban::loadGltfSkinnedMesh(*root / paladinModel.path);
    CHECK(!paladinMesh.jointNodeIndices.empty());
    CHECK(paladinMesh.nodes.at(paladinMesh.jointNodeIndices.back()).name ==
        "Paladin_Cape");
    const auto ranger = manifest.characterModel(sokoban::CharacterType::Ranger);
    CHECK(!ranger.isCube());
    CHECK(manifest.model(ranger).path ==
        "custom/pbr/models/Ranger.glb");
    CHECK(!sokoban::loadGltfSkinnedMesh(*root / manifest.model(ranger).path).vertices.empty());
    const auto druid = manifest.characterModel(sokoban::CharacterType::Druid);
    CHECK(manifest.model(druid).path ==
        "custom/pbr/models/Druid.glb");
    CHECK(!sokoban::loadGltfSkinnedMesh(*root / manifest.model(druid).path).vertices.empty());
    const auto engineer = manifest.characterModel(sokoban::CharacterType::Engineer);
    const auto& engineerModel = manifest.model(engineer);
    CHECK(engineerModel.path ==
        "custom/pbr/models/Engineer.glb");
    CHECK(engineerModel.preserveAspectRatio && engineerModel.rotateHalfTurn);
    const auto engineerMesh = sokoban::loadGltfSkinnedMesh(*root / engineerModel.path);
    CHECK(!engineerMesh.vertices.empty());
    CHECK(!engineerMesh.jointNodeIndices.empty());
    CHECK(manifest.tileVisual(sokoban::TileType::WardrobeEngineer).model ==
        manifest.modelIdByName("Wardrobe"));
    const auto checkPowerup = [&](sokoban::TileType tile, const char* name, const char* path) {
        const auto& model = manifest.model(manifest.modelForTile(tile));
        CHECK(model.name == name);
        CHECK(model.path == path);
        CHECK(model.preserveSourceScale);
        const auto mesh = sokoban::loadGltfMesh(*root / model.path, { .preserveSourceScale = true });
        CHECK(!mesh.vertices.empty() && !mesh.indices.empty());
        CHECK(mesh.materials.size() >= 5);
        for (const auto& vertex : mesh.vertices) {
            CHECK(vertex.position.x >= 0.0f && vertex.position.x <= 1.0f);
            CHECK(vertex.position.y >= 0.0f && vertex.position.y <= 1.0f);
            CHECK(vertex.position.z >= 0.0f && vertex.position.z < 0.4f);
        }
    };
    checkPowerup(sokoban::TileType::PowerupForcePush, "PowerupForcePush", "custom/pbr/models/PowerupForcePush.glb");
    checkPowerup(sokoban::TileType::PowerupRotator, "PowerupRotator", "custom/pbr/models/PowerupRotator.glb");
    checkPowerup(sokoban::TileType::PowerupPrism, "PowerupPrism", "custom/pbr/models/PowerupPrism.glb");
    CHECK_MESSAGE(
        manifest.characterModel(sokoban::CharacterType::Witch) ==
            manifest.modelIdByName("Witch"),
        "real manifest resolves the witch character model");
    CHECK_MESSAGE(
        manifest.characterModel(sokoban::CharacterType::Bard) ==
            manifest.modelIdByName("Bard"),
        "real manifest resolves the bard character model");
    const AssetManifest::Model& bardModel = manifest.model(
        manifest.characterModel(sokoban::CharacterType::Bard));
    CHECK(manifest.characterModel(sokoban::CharacterType::Cleric) == manifest.modelIdByName("Cleric"));
    const auto& clericModel = manifest.model(manifest.characterModel(sokoban::CharacterType::Cleric));
    CHECK(clericModel.path == "custom/pbr/models/Cleric.glb");
    const auto clericMesh = sokoban::loadGltfSkinnedMesh(*root / clericModel.path,
        { .preserveAspectRatio = true, .rotateHalfTurn = true });
    CHECK(!clericMesh.vertices.empty());
    CHECK(!clericMesh.jointNodeIndices.empty());
    const sokoban::SkinnedMeshData bardMesh = sokoban::loadGltfSkinnedMesh(
        *root / bardModel.path,
        {
            .preserveAspectRatio = bardModel.preserveAspectRatio,
            .preserveSourceScale = bardModel.preserveSourceScale,
            .rotateHalfTurn = bardModel.rotateHalfTurn,
        });
    CHECK_MESSAGE(!bardMesh.vertices.empty(),
        "real bard asset contains skinned geometry");
    CHECK_MESSAGE(!bardMesh.jointNodeIndices.empty(),
        "real bard asset contains a skeleton");
    const AssetManifest::Animation& idleAnimation = manifest.animation(
        manifest.playerIdleAnimation());
    const sokoban::GltfAnimationClip idleClip =
        sokoban::loadGltfAnimationClip(
            *root / idleAnimation.path, idleAnimation.clip - 1);
    CHECK_MESSAGE(!idleClip.channels.empty(),
        "shared idle animation contains channels");
    for (const sokoban::AnimationChannel& channel : idleClip.channels) {
        bool targetExists = false;
        for (const sokoban::SkeletonNode& node : bardMesh.nodes) {
            targetExists = targetExists || node.name == channel.targetNodeName;
        }
        CHECK_MESSAGE(targetExists,
            "shared idle animation targets the bard skeleton");
    }
    const sokoban::SkinnedPoseMatrices idlePose = sokoban::sampleGltfSkinPose(
        bardMesh, idleClip, 0.25f);
    CHECK_MESSAGE(
        idlePose.jointMatrices.size() == bardMesh.jointNodeIndices.size(),
        "shared idle animation samples a complete bard pose");
    CHECK_MESSAGE(
        manifest.playerPullAnimation() ==
            manifest.animationIdByName("ThiefPull"),
        "real manifest resolves the thief pull animation");
    CHECK_MESSAGE(manifest.soundSet("footsteps").size() == 5, "real manifest footsteps");
    CHECK_MESSAGE(manifest.soundSet("stone-drag").size() == 4, "real manifest drags");
    CHECK_MESSAGE(manifest.soundSet("mirror-swap").size() == 1, "real manifest mirror swap");
    CHECK_MESSAGE(manifest.soundSet("mirror-swap")[0].ends_with("Woosh/woosh1.ogg"),
        "real manifest mirror swap uses woosh1");
    testRealGameplayAudio(*root, manifest);
    // The material layers are sampled in world-tile UVs that leave 0..1, so
    // they must repeat; without it the ground is smeared edge texels.
    for (std::string_view name : {
             sokoban::groundSplatBaseTextureName,
             sokoban::groundSplatDetailTextureName,
         }) {
        const sokoban::RenderTexture id = manifest.findTextureIdByName(name);
        CHECK_MESSAGE(!id.isNone(), "real manifest declares the ground material layer");
        const AssetManifest::Texture& texture = manifest.textures()[id.index()];
        CHECK_MESSAGE(texture.tiling, "real manifest ground material layer tiles");
        CHECK_MESSAGE(texture.filter == sokoban::TextureFilter::Linear,
            "real manifest ground material layer filters smoothly");
    }
    for (std::string_view name : { "WallSlateRock", "WallMoss" }) {
        const std::string stem = name == "WallSlateRock" ? "wall_slate_rock" : "wall_moss";
        for (std::string_view suffix : { "", "Normal", "Orm" }) {
            const sokoban::RenderTexture id = manifest.findTextureIdByName(std::string(name)+std::string(suffix));
            CHECK_MESSAGE(!id.isNone(), "real manifest declares the wall paint material and PBR maps");
            if (id.isNone()) continue;
            const AssetManifest::Texture& texture = manifest.textures()[id.index()];
            const std::string path = suffix.empty() ? "custom/textures/"+stem+".png"
                : "custom/pbr/"+stem+(suffix == "Normal" ? "_normal.png" : "_orm.png");
            CHECK(texture.path == path);
            CHECK(texture.tiling && texture.filter == sokoban::TextureFilter::Linear);
            CHECK(texture.colorSpace == (suffix.empty() ? sokoban::TextureColorSpace::Srgb
                : sokoban::TextureColorSpace::Linear));
            CHECK(std::filesystem::is_regular_file(*root / texture.path));
        }
    }
    const auto wallPaint = sokoban::groundSplatTexturesForMaterials(
        [&manifest](std::string_view name) { return manifest.findTextureIdByName(name); },
        "WallMoss", "WallSlateRock", manifest.textureIdByName(sokoban::groundSplatMapTextureName));
    CHECK(wallPaint.valid());
    CHECK(wallPaint.baseNormal == manifest.textureIdByName("WallMossNormal"));
    CHECK(wallPaint.baseOrm == manifest.textureIdByName("WallMossOrm"));
    CHECK(wallPaint.detailNormal == manifest.textureIdByName("WallSlateRockNormal"));
    CHECK(wallPaint.detailOrm == manifest.textureIdByName("WallSlateRockOrm"));
    // Splat maps are the opposite: weight data spanning the board once. They
    // must NOT repeat (a painted spot would echo across the board) and must
    // NOT be sRGB (a painted 0.5 has to reach the shader as a 0.5 weight).
    CHECK_MESSAGE(splatMapSamplingIsCorrect(
              manifest, sokoban::groundSplatMapTextureName),
        "real manifest shared splat map samples as clamped linear data");
    // Every painted puzzle has a stable mask whose path matches the editor.
    const auto puzzles = sokoban::loadPuzzleCatalog(root->parent_path() / "campaign");
    CHECK(!puzzles.puzzles.empty());
    int painted = 0;
    for (const auto& puzzle : puzzles.puzzles) {
        const auto name = sokoban::groundSplatMapTextureNameForPuzzle(puzzle.id);
        const auto id = manifest.findTextureIdByName(name);
        if (id.isNone()) continue;
        CHECK(splatMapSamplingIsCorrect(manifest, name));
        CHECK(manifest.textures()[id.index()].path == sokoban::groundSplatMapAssetPathForPuzzle(puzzle.id));
        ++painted;
    }
    CHECK(painted > 0);
    const sokoban::RenderTexture overworldSplat =
        manifest.findTextureIdByName(
            sokoban::groundSplatMapTextureNameForOverworldScreen(1));
    CHECK_MESSAGE(!overworldSplat.isNone(),
        "real manifest declares migrated overworld splat map");
    CHECK_MESSAGE(splatMapSamplingIsCorrect(
              manifest,
              sokoban::groundSplatMapTextureNameForOverworldScreen(1)),
        "real manifest overworld splat map samples as clamped linear data");
    CHECK_MESSAGE(manifest.textures()[overworldSplat.index()].path ==
            sokoban::groundSplatMapAssetPathForOverworldScreen(1),
        "overworld splat map path uses stable screen ID convention");
    CHECK_MESSAGE(!manifest.textureIdByName("Smoke01").isNone(),
        "real manifest has first mirror smoke texture");
    CHECK_MESSAGE(!manifest.textureIdByName("Smoke10").isNone(),
        "real manifest has last mirror smoke texture");
    CHECK_MESSAGE(!manifest.textureIdByName("LaserBeam").isNone(),
        "real manifest has the turret laser texture");
    for (const auto& puzzle : puzzles.puzzles) {
        const auto* track = manifest.musicTrackFor(puzzle.id.value);
        CHECK_MESSAGE(track != nullptr, "every campaign puzzle has a soundtrack");
        if (track != nullptr) {
            CHECK(track->puzzle == puzzle.id.value && !track->character);
            CHECK(std::filesystem::is_regular_file(*root / track->file));
        }
    }
    CHECK_MESSAGE(!manifest.modelForTile(sokoban::TileType::Wall).isCube(), "real manifest wall model");
    constexpr std::array wallTiles {
        sokoban::TileType::Wall, sokoban::TileType::WallStone02,
        sokoban::TileType::WallStone03, sokoban::TileType::WallStone04,
        sokoban::TileType::WallStone05, sokoban::TileType::WallStone06,
        sokoban::TileType::WallStone07, sokoban::TileType::WallStone08,
    };
    for (std::size_t index = 0; index < wallTiles.size(); ++index) {
        const auto tile = wallTiles[index];
        const std::string suffix = "0" + std::to_string(index + 1);
        const auto model = manifest.modelForTile(tile);
        CHECK(model == manifest.modelIdByName("WallStone" + suffix));
        CHECK(manifest.model(model).path == "custom/models/wall_stone_" + suffix + ".glb");
        CHECK(manifest.model(model).materialMode == sokoban::ModelMaterialMode::Auto);
        CHECK(manifest.tileScale(tile) == 1.0f);
        CHECK(sokoban::tileColor(tile) == sokoban::Vec4({ 1, 1, 1, 1 }));
        const auto mesh = sokoban::loadGltfMesh(*root / manifest.model(model).path);
        CHECK(!mesh.vertices.empty() && !mesh.indices.empty());
        CHECK(mesh.indices.size() % 3 == 0);
        CHECK(!mesh.materials.empty());
        for (const auto& material : mesh.materials) {
            CHECK(material.metallicFactor == 0.0f);
            CHECK(material.roughnessFactor >= 0.85f && material.roughnessFactor <= 1.0f);
            CHECK(material.alphaMode == sokoban::MaterialAlphaMode::Opaque);
        }
        for (const auto& vertex : mesh.vertices) {
            CHECK(std::isfinite(vertex.position.x) && std::isfinite(vertex.position.y) &&
                std::isfinite(vertex.position.z));
            CHECK(vertex.position.x >= -0.00001f && vertex.position.x <= 1.00001f);
            CHECK(vertex.position.y >= -0.00001f && vertex.position.y <= 1.00001f);
            CHECK(vertex.position.z >= -0.00001f && vertex.position.z <= 1.00001f);
            CHECK(std::isfinite(vertex.normal.x) && std::isfinite(vertex.normal.y) &&
                std::isfinite(vertex.normal.z));
            CHECK(std::abs(sokoban::dot(vertex.normal, vertex.normal) - 1.0f) < 0.0001f);
            CHECK(std::isfinite(vertex.tangent.x) && std::isfinite(vertex.tangent.y) &&
                std::isfinite(vertex.tangent.z) && std::isfinite(vertex.tangent.w));
        }
    }

    // The static slab and the first frame must share every fracture line.
    const auto& slab = manifest.model(manifest.modelForTile(sokoban::TileType::CrumblingFloor));
    const auto& shards = manifest.model(manifest.modelIdByName("CrumblingFloorShards"));
    const auto& crumble = manifest.animation(manifest.animationIdByName("FloorCrumble"));
    CHECK(slab.geometry == sokoban::ModelGeometry::Static);
    CHECK(shards.geometry == sokoban::ModelGeometry::Skinned);
    CHECK(slab.path == shards.path && slab.path == crumble.path);
    const auto intact = sokoban::loadGltfMesh(*root / slab.path);
    const auto rig = sokoban::loadGltfSkinnedMesh(*root / shards.path);
    const auto clip = sokoban::loadGltfAnimationClip(*root / crumble.path, crumble.clip);
    CHECK(rig.jointNodeIndices.size() > 1);
    const auto first = sokoban::skinGltfMesh(rig, clip, 0.0f);
    CHECK(std::ranges::equal(first.vertices, intact.vertices, [](const auto& a, const auto& b) {
        return sokoban::length(a.position - b.position) < 0.0001f;
    }));
    const auto fallen = sokoban::skinGltfMesh(rig, clip, clip.durationSeconds * 0.9f);
    CHECK(std::ranges::all_of(fallen.vertices, [](const auto& v) { return v.position.z < 0.0f; }));

    const sokoban::RenderModel wall = manifest.modelIdByName("BricksA");
    const sokoban::RenderModel rock = manifest.modelIdByName("Stone");
    CHECK_MESSAGE(
        manifest.model(wall).materialMode ==
            sokoban::ModelMaterialMode::Auto,
        "wall uses PBR maps while its variant preserves the bright engine tint");
    CHECK_MESSAGE(
        manifest.model(rock).materialMode ==
            sokoban::ModelMaterialMode::Auto,
        "painted boulder uses its authored glTF material without a manifest override");

    CHECK(manifest.modelIdByName("ScreenSelectorAPlayable") ==
          manifest.modelIdByName("PuzzleSelectorAPlayable"));
    const sokoban::RenderModel turret = manifest.modelIdByName("Turret");
    CHECK_MESSAGE(
        manifest.model(turret).materialMode == sokoban::ModelMaterialMode::Auto,
        "turret uses its authored glTF material without a manifest override");
    // Check the actual rim after loading. A change to the tank or feet can
    // shift the normalized barrel even when the emitter hasn't moved.
    const auto& turretModel = manifest.model(turret);
    const auto turretMesh = sokoban::loadGltfMesh(*root / turretModel.path, {
        .preserveAspectRatio = turretModel.preserveAspectRatio,
        .preserveSourceScale = turretModel.preserveSourceScale,
        .rotateHalfTurn = turretModel.rotateHalfTurn,
    });
    std::array<bool, 4> rimQuadrants {};
    for (const auto& vertex : turretMesh.vertices) {
        const auto& p = vertex.position;
        if (std::abs(p.y - 1.0f) > .0001f) continue;
        const float x = p.x - .5f;
        const float z = p.z - .71f;
        const float radius = std::hypot(x, z);
        CHECK_MESSAGE(radius > .10f && radius < .19f, "one open rim surrounds the flame socket");
        rimQuadrants[(x > 0 ? 1 : 0) + (z > 0 ? 2 : 0)] = true;
    }
    CHECK(std::ranges::all_of(rimQuadrants, [](bool present) { return present; }));
    const sokoban::RuntimeTextureCatalog runtimeTextures =
        sokoban::collectRuntimeTextureCatalog(*root, manifest);
    const std::array<std::pair<std::string_view, std::string_view>, 6> cliffShapes {{
        { "Island", "island" }, { "End", "end" }, { "Strip", "strip" },
        { "Corner", "corner" }, { "Edge", "edge" }, { "Interior", "interior" },
    }};
    for (const auto& [name, file] : cliffShapes) {
        for (const bool second : { false, true }) {
            const std::string modelName = "CliffWall" + std::string(name) + (second ? "B" : "A");
            const auto model = manifest.modelIdByName(modelName);
            CHECK(!model.isCube());
            if (model.isCube()) continue;
            const auto& asset = manifest.model(model);
            CHECK(asset.path == "custom/models/cliff_walls/cliff_wall_" + std::string(file) + (second ? "_b.glb" : "_a.glb"));
            CHECK(asset.preserveSourceScale && !asset.rotateHalfTurn);
            const auto mesh = sokoban::loadGltfMesh(*root / asset.path, { .preserveSourceScale = true });
            CHECK(!mesh.vertices.empty() && !mesh.indices.empty());
            CHECK(std::ranges::all_of(mesh.materials, [](const auto& material) {
                return !material.doubleSided && material.alphaMode == sokoban::MaterialAlphaMode::Opaque;
            }));
            const auto& textures = runtimeTextures.model(static_cast<uint32_t>(model.index()));
            CHECK(textures.materialMode == sokoban::ModelMaterialMode::PrimitiveMaterials);
            if (name != "Interior") {
                CHECK(std::ranges::any_of(textures.primitiveMaterials, [](const auto& binding) {
                    return binding.bindBaseColorTexture && binding.normalTextureIndex.has_value() &&
                        binding.metallicRoughnessTextureIndex.has_value();
                }));
            }
        }
    }
    for (const auto tile : { sokoban::TileType::CliffWall, sokoban::TileType::CliffWall02 }) {
        CHECK(manifest.modelForTile(tile) == manifest.modelIdByName(
            tile == sokoban::TileType::CliffWall ? "CliffWallIslandA" : "CliffWallIslandB"));
        CHECK(manifest.tileScale(tile) == 1.0f);
        CHECK(sokoban::tileColor(tile) == sokoban::Vec4({ 1, 1, 1, 1 }));
    }
    for (const auto tile : wallTiles) {
        const auto model = manifest.modelForTile(tile);
        const auto& textures =
            runtimeTextures.model(static_cast<uint32_t>(model.index()));
        CHECK_MESSAGE(textures.materialMode == sokoban::ModelMaterialMode::PrimitiveMaterials,
            "stone wall uses its authored quarry-marble material");
        CHECK_MESSAGE(!textures.primitiveMaterials.empty(), "stone wall has material bindings");
        for (const auto& binding : textures.primitiveMaterials) {
            CHECK_MESSAGE(binding.bindBaseColorTexture, "stone wall binds its authored albedo");
            CHECK_MESSAGE(binding.normalTextureIndex.has_value() &&
                    binding.metallicRoughnessTextureIndex.has_value() &&
                    binding.occlusionTextureIndex.has_value(),
                "stone wall binds normal, roughness/metallic and ambient occlusion maps");
            if (binding.bindBaseColorTexture) {
                CHECK(runtimeTextures.textures().at(binding.textureIndex)
                          .identity.interpretation.colorSpace == sokoban::TextureColorSpace::Srgb);
            }
            for (const auto dataMap : std::array { binding.normalTextureIndex,
                     binding.metallicRoughnessTextureIndex, binding.occlusionTextureIndex }) {
                if (dataMap) {
                    const auto& interpretation =
                        runtimeTextures.textures().at(*dataMap).identity.interpretation;
                    CHECK(interpretation.colorSpace == sokoban::TextureColorSpace::Linear);
                    CHECK(interpretation.magFilter == sokoban::TextureMagnificationFilter::Linear);
                    CHECK(interpretation.minFilter == sokoban::TextureMinificationFilter::LinearMipmapLinear);
                    CHECK(interpretation.wrapU == sokoban::TextureAddressMode::Repeat);
                    CHECK(interpretation.wrapV == sokoban::TextureAddressMode::Repeat);
                }
            }
        }
    }
    CHECK_MESSAGE(
        runtimeTextures.model(static_cast<uint32_t>(wall.index())).materialMode ==
            sokoban::ModelMaterialMode::PrimitiveMaterials,
        "wall runtime binding enables authored PBR maps");
    CHECK_MESSAGE(
        runtimeTextures.model(static_cast<uint32_t>(rock.index())).materialMode ==
            sokoban::ModelMaterialMode::PrimitiveMaterials,
        "painted boulder runtime binding enables its authored material");
    const auto& wallTextures = runtimeTextures.model(static_cast<uint32_t>(wall.index()));
    CHECK_MESSAGE(!wallTextures.primitiveMaterials.empty(), "BricksA has a PBR binding");
    if (!wallTextures.primitiveMaterials.empty()) {
        const auto& binding = wallTextures.primitiveMaterials.front();
        CHECK_MESSAGE(!binding.bindBaseColorTexture,
            "BricksA does not restore the dark vendor palette");
        CHECK_MESSAGE(binding.normalTextureIndex.has_value() &&
                binding.metallicRoughnessTextureIndex.has_value(),
            "BricksA resolves its normal and metallic-roughness maps");
    }

    const auto& rockAsset = manifest.model(rock);
    CHECK_MESSAGE(rockAsset.path == "custom/pbr/models/Stone.glb",
        "Stone resolves the art pass detail maps over the painted boulder");
    CHECK(rockAsset.geometry == sokoban::ModelGeometry::Static);
    CHECK(rockAsset.preserveAspectRatio && !rockAsset.preserveSourceScale && !rockAsset.rotateHalfTurn);
    CHECK(manifest.modelForTile(sokoban::TileType::Rock) == rock);
    CHECK(std::abs(manifest.tileScale(sokoban::TileType::Rock) - .93f) < .000001f);
    CHECK(sokoban::tileColor(sokoban::TileType::Rock) == sokoban::Vec4({ 1, 1, 1, 1 }));
    const auto& rockTextures = runtimeTextures.model(static_cast<uint32_t>(rock.index()));
    CHECK_MESSAGE(rockTextures.primitiveMaterials.size() == 1 && rockTextures.requiredTextures.size() == 3,
        "painted boulder has one material, its authored albedo and the art pass's detail normal and ORM");
    if (rockTextures.primitiveMaterials.size() == 1) {
        const auto& binding = rockTextures.primitiveMaterials.front();
        CHECK_MESSAGE(binding.bindBaseColorTexture,
            "painted boulder binds its terracotta-and-slate albedo");
        CHECK_MESSAGE(binding.normalTextureIndex && binding.metallicRoughnessTextureIndex &&
                binding.occlusionTextureIndex && !binding.emissiveTextureIndex,
            "painted boulder carries stone detail normal, ORM and cavity occlusion maps");
        if (binding.bindBaseColorTexture) {
            const auto& texture = runtimeTextures.textures().at(binding.textureIndex);
            const auto* embedded = std::get_if<sokoban::GltfBufferViewTextureSource>(&texture.identity.source);
            CHECK_MESSAGE(embedded != nullptr && embedded->document == rockAsset.path && embedded->mimeType == "image/png",
                "painted boulder albedo comes from its embedded PNG");
            CHECK(texture.identity.interpretation.colorSpace == sokoban::TextureColorSpace::Srgb);
            CHECK(texture.identity.interpretation.magFilter == sokoban::TextureMagnificationFilter::Linear);
            CHECK(texture.identity.interpretation.minFilter == sokoban::TextureMinificationFilter::LinearMipmapLinear);
            const auto albedo = sokoban::loadRgbaTextureSource(*root, texture.identity.source);
            const auto paintedSource = sokoban::loadRgbaImage(
                *root / "custom/source/chunky_boulder/boulder_albedo.png");
            CHECK_MESSAGE(albedo.width == 1024 && albedo.height == 1024 &&
                    albedo.width == paintedSource.width && albedo.height == paintedSource.height &&
                    albedo.rgba == paintedSource.rgba,
                "embedded boulder albedo exactly preserves the current artist-painted source pixels");
        }
    }
    const auto rockMesh = sokoban::loadGltfMesh(*root / rockAsset.path, {
        .preserveAspectRatio = rockAsset.preserveAspectRatio,
        .preserveSourceScale = rockAsset.preserveSourceScale,
        .rotateHalfTurn = rockAsset.rotateHalfTurn,
        .primitiveMaterials = rockTextures.primitiveMaterials,
    });
    CHECK(!rockMesh.vertices.empty() && !rockMesh.indices.empty());
    CHECK(rockMesh.materials.size() == 1);
    if (rockMesh.materials.size() == 1) {
        const auto& material = rockMesh.materials.front();
        CHECK(material.baseColorFactor == sokoban::Vec4({ 1, 1, 1, 1 }));
        CHECK(material.baseColorTexture != 0 && material.baseColorUvSet == 0);
        // The detail ORM's roughness channel is centred on 0.94, and the
        // art pass divides the authored factor by it.
        CHECK_MESSAGE(material.metallicFactor == 0 && std::abs(material.roughnessFactor * .94f - .92f) < .00001f,
            "painted boulder remains dielectric around its authored 0.92 roughness");
        CHECK(material.normalTexture != 0 && material.metallicRoughnessTexture != 0 &&
            material.occlusionTexture != 0 && material.emissiveTexture == 0);
        CHECK(material.normalUvSet == 1 && material.metallicRoughnessUvSet == 1);
        CHECK(material.emissiveFactor == sokoban::Vec3({ 0, 0, 0 }));
        CHECK(material.doubleSided && material.alphaMode == sokoban::MaterialAlphaMode::Opaque);
    }
    const sokoban::RuntimeModelTextures& turretTextures =
        runtimeTextures.model(static_cast<uint32_t>(turret.index()));
    CHECK_MESSAGE(
        turretTextures.materialMode ==
            sokoban::ModelMaterialMode::PrimitiveMaterials,
        "turret authored material resolves to the glTF draw path");
    CHECK_MESSAGE(
        !turretTextures.primitiveMaterials.empty() &&
            turretTextures.primitiveMaterials[0].bindBaseColorTexture,
        "turret authored base-color image is bound automatically");
    if (!turretTextures.primitiveMaterials.empty() &&
        turretTextures.primitiveMaterials[0].bindBaseColorTexture) {
        const sokoban::RuntimeTextureDefinition& texture =
            runtimeTextures.textures().at(
                turretTextures.primitiveMaterials[0].textureIndex);
        const auto* external = std::get_if<sokoban::ExternalTextureSource>(
            &texture.identity.source);
        CHECK_MESSAGE(
            external != nullptr &&
                external->path.filename() == "fittings_albedo.png",
            "turret glTF resolves the painted machinery atlas");
        CHECK_MESSAGE(
            texture.identity.interpretation.magFilter ==
                    sokoban::TextureMagnificationFilter::Linear &&
                texture.identity.interpretation.minFilter ==
                    sokoban::TextureMinificationFilter::LinearMipmapLinear,
            "turret glTF sampler settings survive runtime discovery");
    }
    const auto& belt = runtimeTextures.model(static_cast<uint32_t>(manifest.modelIdByName("Conveyor").index()));
    CHECK(belt.primitiveMaterials.size() == 2);
    if (belt.primitiveMaterials.size() == 2 && !turretTextures.primitiveMaterials.empty()) {
        const auto& frame = belt.primitiveMaterials[0];
        const auto& tread = belt.primitiveMaterials[1];
        CHECK(frame.flags == sokoban::PrimitiveMaterialNone);
        CHECK(frame.textureIndex == turretTextures.primitiveMaterials[0].textureIndex);
        CHECK(tread.flags == sokoban::PrimitiveMaterialScrollV);
        CHECK(tread.normalTextureIndex && tread.metallicRoughnessTextureIndex &&
            tread.occlusionTextureIndex == tread.metallicRoughnessTextureIndex);
        const auto& texture = runtimeTextures.textures().at(tread.textureIndex);
        const auto* source = std::get_if<sokoban::ExternalTextureSource>(&texture.identity.source);
        CHECK(source && source->path.filename() == "tread_albedo.png");
        CHECK(texture.identity.interpretation.wrapV == sokoban::TextureAddressMode::Repeat);
    }
    const auto& ice = runtimeTextures.model(static_cast<uint32_t>(manifest.modelIdByName("Glass").index()));
    CHECK(ice.primitiveMaterials.size() == 1);
    if (!ice.primitiveMaterials.empty()) {
        const auto& frost = ice.primitiveMaterials.front();
        CHECK(frost.bindBaseColorTexture && frost.normalTextureIndex &&
            frost.metallicRoughnessTextureIndex && frost.occlusionTextureIndex);
        const auto& texture = runtimeTextures.textures().at(frost.textureIndex);
        const auto* source = std::get_if<sokoban::ExternalTextureSource>(&texture.identity.source);
        CHECK(source && source->path.filename() == "ice_albedo.png");
    }

    const sokoban::RenderModel witch = manifest.modelIdByName("Witch");
    const sokoban::RuntimeModelTextures& witchTextures =
        runtimeTextures.model(static_cast<uint32_t>(witch.index()));
    CHECK_MESSAGE(
        witchTextures.materialMode ==
            sokoban::ModelMaterialMode::PrimitiveMaterials,
        "witch authored material resolves to the glTF draw path");
    CHECK_MESSAGE(
        !witchTextures.primitiveMaterials.empty() &&
            witchTextures.primitiveMaterials[0].bindBaseColorTexture,
        "witch embedded base-color image is bound automatically");

    const AssetManifest::Animation& death =
        manifest.animation(manifest.playerDeathAnimation());
    const uint32_t deathIndex =
        sokoban::animationIndexFromManifestClip(death.clip);
    const sokoban::GltfAnimationClip deathClip =
        sokoban::loadGltfAnimationClip(*root / death.path, deathIndex);
    CHECK_MESSAGE(
        deathClip.name == "Death_B",
        "real manifest death role resolves to Death_B");
    CHECK_MESSAGE(deathClip.durationSeconds > 0.0f, "real death clip has a duration");

    const AssetManifest::Animation& deadIdle =
        manifest.animation(manifest.playerDeadIdleAnimation());
    const uint32_t deadIdleIndex =
        sokoban::animationIndexFromManifestClip(deadIdle.clip);
    const sokoban::GltfAnimationClip deadIdleClip =
        sokoban::loadGltfAnimationClip(*root / deadIdle.path, deadIdleIndex);
    CHECK_MESSAGE(
        deadIdleClip.name == "Death_B_Pose",
        "real manifest dead idle role resolves to Death_B_Pose");
}

} // namespace

void testCharacterSoundtracks()
{
    TEST("characterSoundtracks");
    using sokoban::CharacterType;
    Json json = Json::parse(validManifest);
    json["music"].push_back({ { "character", "bard" }, { "file", "audio/Alpha Dance.ogg" } });
    auto manifest = sokoban::AssetManifest::parse(json.dump());
    CHECK(manifest.musicTrackFor(0, CharacterType::Bard)->file == "audio/Alpha Dance.ogg");
    CHECK(manifest.musicTrackFor(2, CharacterType::Bard)->file == "audio/Alpha Dance.ogg");
    CHECK(manifest.musicTrackFor(99, CharacterType::Bard)->file == "audio/Alpha Dance.ogg");
    CHECK(manifest.musicTrackFor(0, CharacterType::Knight)->file == "audio/track zero.ogg");
    CHECK(manifest.musicTrackFor(2)->file == "audio/track two.ogg");
    CHECK(manifest.musicTrackFor(99, CharacterType::Knight) == nullptr);
    CHECK(*manifest.musicForPuzzle(0) == "audio/track zero.ogg");
    CHECK(manifest.musicForPuzzle(99) == nullptr);
    CHECK(manifest.musicTracks().back().volume == 1.0f);
    json["music"].back()["volume"] = 0.3;
    CHECK(manifest.adoptLiveFields(sokoban::AssetManifest::parse(json.dump())));
    CHECK(manifest.musicTracks().back().volume == 0.3f);
    const auto rejects = [&](const auto& mutate, const char* label) {
        Json invalid = json;
        mutate(invalid["music"]);
        checkThrows([&] { (void)sokoban::AssetManifest::parse(invalid.dump()); }, label);
    };
    rejects([](Json& music) { music.back()["puzzle"] = 0; }, "mixed character and puzzle selectors");
    rejects([](Json& music) { music.back()["character"] = "wizard"; }, "unknown music character");
    rejects([](Json& music) { music.push_back(music.back()); }, "duplicate character soundtrack");
    rejects([](Json& music) { music.back().erase("character"); }, "music needs a selector");
    json["music"].back()["character"] = "rogue";
    CHECK(!manifest.adoptLiveFields(sokoban::AssetManifest::parse(json.dump())));
}

void testPullAnimationNameAliases()
{
    TEST("pullAnimationNameAliases");
    Json json = Json::parse(validManifest);
    auto& animations = json["animations"];
    animations.push_back({ { "name", "DruidPull" }, { "path", "old.glb" } });
    auto manifest = sokoban::AssetManifest::parse(json.dump());
    CHECK(manifest.animation(manifest.animationIdByName("ThiefPull")).path == "old.glb");
    animations.push_back({ { "name", "ThiefPull" }, { "path", "new.glb" } });
    manifest = sokoban::AssetManifest::parse(json.dump());
    CHECK(manifest.animation(manifest.animationIdByName("DruidPull")).path == "old.glb");
    CHECK(manifest.animation(manifest.animationIdByName("ThiefPull")).path == "new.glb");
}

void testAtmosphericSchema()
{
    TEST("atmosphericSchema");
    Json json = Json::parse(validManifest);
    json["sounds"].push_back({ { "name", "ambience" }, { "files", Json::array() },
        { "atmosphere", { { "source", "conveyor" } } } });
    const auto defaults = sokoban::AssetManifest::parse(json.dump()).soundSets().back().atmosphere;
    CHECK(defaults.has_value());
    CHECK(defaults->source == sokoban::AssetManifest::AtmosphericSource::Conveyor);
    CHECK(defaults->audibleDistanceTiles == 2.0f);
    CHECK(defaults->fullVolumeDistanceTiles == 0.0f);
    CHECK(defaults->falloffExponent == 1.0f);
    const auto rejects = [&](Json atmosphere, const char* label) {
        Json invalid = json;
        invalid["sounds"].back()["atmosphere"] = std::move(atmosphere);
        checkThrows([&] { (void)sokoban::AssetManifest::parse(invalid.dump()); }, label);
    };
    rejects({ { "source", "wind" } }, "unknown atmospheric source");
    rejects(Json::object(), "missing atmospheric source");
    rejects(nullptr, "atmosphere must be an object");
    rejects({ { "source", "portal" }, { "audibleDistanceTiles", 0.0 } }, "empty audible range");
    rejects({ { "source", "portal" }, { "fullVolumeDistanceTiles", -1.0 } }, "negative full volume range");
    rejects({ { "source", "portal" }, { "fullVolumeDistanceTiles", 2.0 } }, "overlapping range endpoints");
    rejects({ { "source", "portal" }, { "falloffExponent", 0.0 } }, "zero falloff exponent");
    rejects({ { "source", "portal" }, { "falloffExponent", -1.0 } }, "negative falloff exponent");
    rejects({ { "source", "portal" }, { "audibleDistanceTiles", 1e100 } }, "non-finite atmospheric range");
    rejects({ { "source", "portal" }, { "audibleDistanceTiles", "two" } }, "non-numeric atmospheric range");
    rejects({ { "source", "portal" }, { "radius", 2.0 } }, "misspelled atmospheric field");
    json["sounds"].back()["name"] = "stone-drag";
    checkThrows([&] { (void)sokoban::AssetManifest::parse(json.dump()); },
        "movement orchestration cannot share an atmospheric voice");
}

void testLiveFieldsAdoptOnlyWhenNothingStructuralChanged()
{
    Json base = Json::parse(validManifest);
    base["sounds"].push_back({ { "name", "ambience" }, { "files", Json::array() },
        { "atmosphere", { { "source", "portal" } } } });
    sokoban::AssetManifest live = sokoban::AssetManifest::parse(base.dump());

    Json tuned = base;
    tuned["tiles"][0]["scale"] = 1.5;
    tuned["sounds"][0]["volume"] = 0.6;
    tuned["music"][1]["volume"] = 0.4;
    tuned["sounds"][1]["atmosphere"] = { { "source", "conveyor" },
        { "audibleDistanceTiles", 4.0 }, { "fullVolumeDistanceTiles", 0.5 }, { "falloffExponent", 2.0 } };
    const sokoban::AssetManifest tunedManifest =
        sokoban::AssetManifest::parse(tuned.dump());
    CHECK(!(live == tunedManifest));
    CHECK(live.adoptLiveFields(tunedManifest));
    CHECK(live == tunedManifest);
    CHECK(live.tileScale(sokoban::TileType::Wall) == 1.5f);
    CHECK(live.soundSetVolume("footsteps") == 0.6f);
    CHECK(live.soundSets()[1].atmosphere->audibleDistanceTiles == 4.0f);
    CHECK(live.soundSets()[1].atmosphere->fullVolumeDistanceTiles == 0.5f);
    CHECK(live.soundSets()[1].atmosphere->falloffExponent == 2.0f);
    CHECK(live.soundSets()[1].atmosphere->source == sokoban::AssetManifest::AtmosphericSource::Conveyor);

    Json structural = tuned;
    structural["textures"][1]["path"] = "textures/other.png";
    const sokoban::AssetManifest before = live;
    CHECK(!live.adoptLiveFields(
        sokoban::AssetManifest::parse(structural.dump())));
    CHECK(live == before);

    Json retiled = tuned;
    retiled["tiles"][0]["model"] = "Belt";
    CHECK(!live.adoptLiveFields(
        sokoban::AssetManifest::parse(retiled.dump())));
    CHECK(live == before);

    tuned["sounds"][1].erase("atmosphere");
    CHECK(live.adoptLiveFields(sokoban::AssetManifest::parse(tuned.dump())));
    CHECK(!live.soundSets()[1].atmosphere);
    CHECK(live.adoptLiveFields(before));
    CHECK(live.soundSets()[1].atmosphere.has_value());
}

void testRealMechanicalControlComponents(
    const std::filesystem::path& root,
    const sokoban::AssetManifest& manifest,
    const sokoban::MeshData& onLever)
{
    TEST("realMechanicalControlComponents");
    constexpr std::array<std::string_view, 6> names {
        "LeverBase", "LeverHandle", "PulseButtonBase", "PulseButtonCap",
        "PressurePlateBase", "PressurePlatePad" };
    std::array<sokoban::MeshData, names.size()> parts;
    for (std::size_t index = 0; index < names.size(); ++index) {
        const auto& asset = manifest.model(manifest.modelIdByName(names[index]));
        CHECK(asset.preserveSourceScale);
        parts[index] = sokoban::loadGltfMesh(root / asset.path,
            { .preserveSourceScale = true });
        const auto& mesh = parts[index];
        CHECK(!mesh.vertices.empty() && !mesh.indices.empty());
        CHECK(mesh.indices.size() % 3 == 0);
        for (const auto& vertex : mesh.vertices) {
            const auto p = vertex.position;
            const auto n = vertex.normal;
            CHECK(std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z));
            CHECK(std::isfinite(n.x) && std::isfinite(n.y) && std::isfinite(n.z));
            CHECK(p.x >= 0 && p.x <= 1 && p.y >= 0 && p.y <= 1);
            CHECK(p.z >= 0 && p.z < 1.2f);
            CHECK(vertex.materialIndex < mesh.materials.size());
        }
        for (const auto vertexIndex : mesh.indices) CHECK(vertexIndex < mesh.vertices.size());
    }
    const auto& [leverBase, leverHandle, buttonBase, buttonCap, pressureBase, pressurePad] = parts;
    const auto wood = [](const sokoban::MeshMaterial& material) {
        const auto color = material.baseColorFactor;
        return material.emissiveFactor == sokoban::Vec3 {} &&
            material.metallicFactor < .1f && color.x > color.y * 1.3f &&
            color.y > color.z * 1.25f && color.x > .15f;
    };
    const auto grip = [](const sokoban::MeshMaterial& material) {
        const auto emission = material.emissiveFactor;
        return emission.x > 0 && emission.x <= .5f &&
            std::abs(emission.x - emission.y) < .00001f &&
            std::abs(emission.x - emission.z) < .00001f &&
            material.baseColorFactor.x > .7f;
    };
    CHECK(std::ranges::none_of(leverBase.materials, wood));
    CHECK(std::ranges::none_of(leverBase.materials, grip));
    CHECK(std::ranges::any_of(leverHandle.materials, wood));
    CHECK(std::ranges::any_of(leverHandle.materials, grip));
    CHECK(std::ranges::all_of(leverHandle.materials, [&](const auto& material) {
        return wood(material) || grip(material);
    }));

    // Compare the real rigidly transformed off assembly to the independently
    // authored on model, including normals and the wood/grip material order.
    constexpr sokoban::Vec3 pivot { .5f, .20f, .135f };
    constexpr sokoban::Vec3 rotation { 0, 40.0f * 3.14159265358979323846f / 180.0f, 0 };
    std::size_t movingIndex = 0;
    for (const auto& endpoint : onLever.vertices) {
        const auto& material = onLever.materials[endpoint.materialIndex];
        if (!wood(material) && !grip(material)) continue;
        CHECK(movingIndex < leverHandle.vertices.size());
        if (movingIndex >= leverHandle.vertices.size()) break;
        const auto& source = leverHandle.vertices[movingIndex++];
        const auto& sourceMaterial = leverHandle.materials[source.materialIndex];
        CHECK(sourceMaterial.baseColorFactor == material.baseColorFactor);
        CHECK(sourceMaterial.emissiveFactor == material.emissiveFactor);
        CHECK(sokoban::distance(pivot + sokoban::rotateEulerXyz(source.position - pivot, rotation),
            endpoint.position) < .00002f);
        CHECK(sokoban::distance(sokoban::rotateEulerXyz(source.normal, rotation),
            endpoint.normal) < .00002f);
    }
    CHECK(movingIndex == leverHandle.vertices.size());

    // The pad and its ornaments descend into a closed well, with the skirt
    // still above its floor at full press; the rim stays in the base model.
    CHECK(std::ranges::none_of(pressureBase.materials, [](const auto& material) {
        return material.emissiveFactor.x > 0;
    }));
    CHECK(std::ranges::any_of(pressureBase.vertices, [&](const auto& vertex) {
        return std::abs(vertex.position.z - .30f) < .00001f && vertex.normal.z > .99f &&
            pressureBase.materials[vertex.materialIndex].baseColorFactor.x < .1f;
    }));
    for (const auto& vertex : pressurePad.vertices) CHECK(vertex.position.z - .30f > .30f);

    // The moving round cap owns the luminous press face and its grooves.
    // Stationary bezel/status inlays stay separate from that face material.
    CHECK(std::ranges::none_of(buttonBase.materials, [](const auto& material) {
        return material.emissiveFactor.x > 1 && material.emissiveFactor.x < 3;
    }));
    CHECK(std::ranges::any_of(buttonCap.materials, [](const auto& material) {
        return material.emissiveFactor.x > 1 && material.emissiveFactor.x < 3;
    }));
    const float tilt = std::sqrt(.5f);
    const sokoban::Vec3 faceOrigin { .5f, .20f, .60f - .041f * tilt };
    const sokoban::Vec3 faceNormal { 0, tilt, tilt };
    const sokoban::Vec3 press = faceNormal * -.024f;
    float maximumPressedDepth = -1;
    for (const auto& vertex : buttonCap.vertices) {
        const float depth = sokoban::dot(vertex.position + press - faceOrigin, faceNormal);
        CHECK(depth > -.035f); // The hidden barrel clears the recessed floor.
        maximumPressedDepth = std::max(maximumPressedDepth, depth);
    }
    CHECK(maximumPressedDepth > .013f && maximumPressedDepth < .020f);
}

int main()
{
    testValidManifest();
    testSyntaxAndSchemaFailures();
    testDomainValidationFailures();
    testRuntimeTextureRegistration();
    testRuntimeDecorationModelRegistration();
    testDecorationMeshCanPreserveAuthoredScale();
    if (const auto root = configuredTestAssetRoot()) {
        const auto rockManifest = sokoban::AssetManifest::loadFromFile(*root / "manifest.json");
        const auto rockTextures = sokoban::collectRuntimeTextureCatalog(*root, rockManifest);
        for (const auto& definition : sokoban::tileTypeDefinitions()) {
            if (!sokoban::tileTypeIsGround(definition.type)) continue;
            const auto model = rockManifest.modelForTile(definition.type);
            CHECK(!model.isCube());
            if (model.isCube()) continue;
            const auto& asset = rockManifest.models()[model.index()];
            CHECK(asset.preserveSourceScale);
            const auto rock = sokoban::loadGltfMesh(*root / asset.path,
                { .preserveSourceScale = true });
            CHECK(!rock.vertices.empty());
            CHECK(!rock.indices.empty());
            CHECK(rock.indices.size() % 3 == 0);
            // Native boulders reuse the original sandstone palette, but glTF
            // omits lower-plate slots no longer referenced by geometry.
            const auto variant = sokoban::groundRockVariantFor(definition.type);
            const std::string legacyName = "GroundRock" +
                std::string(variant < 9 ? "0" : "") + std::to_string(variant + 1) + ".glb";
            const auto legacyPath = *root / "custom/pbr/models" / legacyName;
            const auto legacy = sokoban::loadGltfMesh(legacyPath, { .preserveSourceScale = true });
            const auto nativeMaterials = sokoban::inspectGltfAssetDependencies(*root / asset.path);
            const auto legacyMaterials = sokoban::inspectGltfAssetDependencies(legacyPath);
            CHECK(legacy.materials.size() >= 13 && legacy.materials.size() <= 17);
            CHECK(rock.materials.size() > 1 && rock.materials.size() <= legacy.materials.size() + 1);
            CHECK(rock.materials.size() == nativeMaterials.materials.size());
            CHECK(sokoban::authoredGroundTileVariant(asset) == variant);
            const auto& textures = rockTextures.model(static_cast<uint32_t>(model.index()));
            CHECK(textures.materialMode == sokoban::ModelMaterialMode::PrimitiveMaterials);
            CHECK(textures.primitiveMaterials.size() == rock.materials.size());
            const auto expectMap = [&](std::optional<uint32_t> index, std::string_view filename,
                                       sokoban::TextureColorSpace colorSpace) {
                CHECK(index.has_value());
                if (!index) return;
                const auto& identity = rockTextures.textures().at(*index).identity;
                const auto* source = std::get_if<sokoban::ExternalTextureSource>(&identity.source);
                CHECK(source && source->path.filename() == filename);
                CHECK(identity.interpretation.colorSpace == colorSpace);
            };
            std::size_t recessCount = 0;
            for (std::size_t slot = 0; slot < rock.materials.size(); ++slot) {
                const auto& material = rock.materials[slot];
                const auto& binding = textures.primitiveMaterials.at(slot);
                std::string_view name = nativeMaterials.materials.at(slot).name;
                if (name == "GroundModuleRecess") {
                    ++recessCount;
                    CHECK(!binding.bindBaseColorTexture && !binding.normalTextureIndex &&
                        !binding.metallicRoughnessTextureIndex && !binding.occlusionTextureIndex);
                    CHECK(material.doubleSided && material.metallicFactor == 0 && material.roughnessFactor > .9f);
                    continue;
                }
                // Blender adds a numeric suffix to identically named styles.
                name = name.substr(0, name.find('.'));
                const auto original = std::ranges::find(legacyMaterials.materials, name,
                    &sokoban::GltfMaterialDependency::name);
                CHECK(original != legacyMaterials.materials.end());
                if (original == legacyMaterials.materials.end()) continue;
                const auto& palette = legacy.materials.at(static_cast<std::size_t>(original - legacyMaterials.materials.begin()));
                CHECK(std::abs(material.baseColorFactor.x - palette.baseColorFactor.x) < .00001f &&
                    std::abs(material.baseColorFactor.y - palette.baseColorFactor.y) < .00001f &&
                    std::abs(material.baseColorFactor.z - palette.baseColorFactor.z) < .00001f &&
                    std::abs(material.baseColorFactor.w - palette.baseColorFactor.w) < .00001f);
                CHECK(material.emissiveFactor == palette.emissiveFactor);
                CHECK(std::abs(material.metallicFactor - palette.metallicFactor) < .00001f);
                CHECK(std::abs(material.roughnessFactor - palette.roughnessFactor) < .00001f);
                CHECK(std::abs(material.normalScale - palette.normalScale) < .00001f);
                CHECK(std::abs(material.occlusionStrength - palette.occlusionStrength) < .00001f);
                CHECK(!material.doubleSided && material.alphaMode == sokoban::MaterialAlphaMode::Opaque);
                expectMap(binding.bindBaseColorTexture ? std::optional(binding.textureIndex) : std::nullopt,
                    "ground_rock_side.png", sokoban::TextureColorSpace::Srgb);
                expectMap(binding.normalTextureIndex, "ground_rock_side_normal.png", sokoban::TextureColorSpace::Linear);
                expectMap(binding.metallicRoughnessTextureIndex, "ground_rock_side_orm.png", sokoban::TextureColorSpace::Linear);
                CHECK(binding.occlusionTextureIndex == binding.metallicRoughnessTextureIndex);
            }
            CHECK(recessCount == 1);
            bool hasSteepChip = false;
            for (const auto& vertex : rock.vertices) {
                CHECK(vertex.materialIndex < rock.materials.size());
                // Shallow ledges stay close to the square logical footprint.
                // Native sides end at the lowered authored chamfer lip.
                CHECK(vertex.position.x >= -0.0301f && vertex.position.x <= 1.0301f);
                CHECK(vertex.position.y >= -0.0301f && vertex.position.y <= 1.0301f);
                CHECK(vertex.position.z >= -0.00001f && vertex.position.z <= 0.91002f);
                hasSteepChip |= vertex.normal.z > 0.45f && vertex.normal.z < 0.99f;
            }
            CHECK(hasSteepChip);
            CHECK(asset.path.starts_with("custom/models/ground_modules/ground_island_"));
            CHECK(std::ranges::any_of(rock.vertices, [](const auto& vertex) {
                return std::abs(vertex.position.z - .91f) < .00002f;
            }));
            const auto& cap = sokoban::groundTileCanonicalTopSurface(
                0, sokoban::groundRockVariantFor(definition.type), 0);
            CHECK(cap.count > 1 && cap.count <= sokoban::groundTileTopPatchCapacity);
            CHECK(std::ranges::any_of(cap.faces(), [](const auto& patch) {
                return patch.normal.z > 0 && patch.normal.z < .99f;
            }));
        }
        for (const auto type : { sokoban::TileType::PressurePlate, sokoban::TileType::End,
                 sokoban::TileType::Button }) {
            const auto model = rockManifest.modelForTile(type);
            CHECK(!model.isCube());
            if (model.isCube()) continue;
            const auto& asset = rockManifest.models()[model.index()];
            CHECK(asset.preserveSourceScale);
            const auto plate = sokoban::loadGltfMesh(*root / asset.path,
                { .preserveSourceScale = true });
            CHECK(!plate.vertices.empty() && !plate.indices.empty());
            bool hasGreyHousing = false;
            bool hasHdrInsert = false;
            for (const auto& material : plate.materials) {
                const auto emission = material.emissiveFactor;
                if (emission.x > 1.0f && emission.y > 1.0f && emission.z > 1.0f) {
                    hasHdrInsert = true;
                } else if (emission.x == 0.0f && emission.y == 0.0f && emission.z == 0.0f) {
                    const auto color = material.baseColorFactor;
                    hasGreyHousing |= std::abs(color.x - color.y) < 0.08f &&
                        std::abs(color.y - color.z) < 0.08f && color.x > 0.1f;
                }
            }
            CHECK(hasGreyHousing && hasHdrInsert);
            float maximumHeight = 0.0f;
            for (const auto& vertex : plate.vertices) {
                CHECK(std::isfinite(vertex.position.x) &&
                    std::isfinite(vertex.position.y) && std::isfinite(vertex.position.z));
                CHECK(vertex.position.x >= 0.0f && vertex.position.x <= 1.0f);
                CHECK(vertex.position.y >= 0.0f && vertex.position.y <= 1.0f);
                CHECK(vertex.position.z >= 0.0f);
                maximumHeight = std::max(maximumHeight, vertex.position.z);
            }
            CHECK(type == sokoban::TileType::End ? maximumHeight > 2.0f : maximumHeight < 1.2f);
            if (sokoban::tileTypeIsButton(type)) {
                CHECK(asset.path == "custom/pbr/models/PulseButton.glb");
                CHECK(maximumHeight > 0.65f && maximumHeight < 0.75f);
                // Height is measured at the middle of the round press face,
                // not the housing's top edge or the pedestal's front lip.
                CHECK(std::ranges::any_of(plate.vertices, [](const auto& vertex) {
                    return std::abs(vertex.position.x - .5f) < .00002f &&
                        std::abs(vertex.position.y - .2289914f) < .00002f &&
                        std::abs(vertex.position.z - .60f) < .00002f;
                }));
                // Authored at the north edge with enough space for a hero in
                // the center; all placements rotate this same compact model.
                for (const auto& vertex : plate.vertices) {
                    CHECK(vertex.position.x > 0.25f && vertex.position.x < 0.75f);
                    CHECK(vertex.position.y > 0.0f && vertex.position.y < 0.4f);
                }
                for (const auto variant : { sokoban::TileType::ButtonEast,
                         sokoban::TileType::ButtonSouth, sokoban::TileType::ButtonWest }) {
                    CHECK(rockManifest.modelForTile(variant) == model);
                }
            }
        }
        TEST("realLeverAssetsPreserveBothHandlePositionsAndNeutralHousing");
        std::array<sokoban::MeshData, 2> leverMeshes;
        constexpr std::array<std::string_view, 2> leverModels { "LeverOff", "LeverOn" };
        constexpr std::array<std::string_view, 2> leverPaths {
            "custom/pbr/models/LeverOff.glb", "custom/pbr/models/LeverOn.glb" };
        for (std::size_t state = 0; state < leverModels.size(); ++state) {
            const auto model = rockManifest.modelIdByName(leverModels[state]);
            CHECK(!model.isCube());
            const auto& asset = rockManifest.model(model);
            CHECK(asset.path == leverPaths[state]);
            CHECK(asset.preserveSourceScale);
            leverMeshes[state] = sokoban::loadGltfMesh(*root / asset.path,
                { .preserveSourceScale = true });
            const auto& lever = leverMeshes[state];
            CHECK(!lever.vertices.empty() && lever.indices.size() > 3000);
            bool hasNeutralHousing = false;
            std::optional<std::size_t> gripMaterial;
            std::optional<std::size_t> woodMaterial;
            std::optional<std::size_t> slotMaterial;
            for (std::size_t index = 0; index < lever.materials.size(); ++index) {
                const auto& material = lever.materials[index];
                const auto emission = material.emissiveFactor;
                if (std::max({ emission.x, emission.y, emission.z }) > 0.0f) {
                    // Positive emission selects the PlateEnergy link tint for
                    // the upper grip's albedo too; keep emission restrained.
                    CHECK(!gripMaterial.has_value());
                    gripMaterial = index;
                    CHECK(emission.x > 0.0f && emission.x <= 0.5f);
                    CHECK(std::abs(emission.x - emission.y) < 0.00001f &&
                        std::abs(emission.y - emission.z) < 0.00001f);
                    const auto color = material.baseColorFactor;
                    CHECK(color.x > 0.7f && color.x <= 1.0f);
                    CHECK(std::abs(color.x - color.y) < 0.00001f &&
                        std::abs(color.y - color.z) < 0.00001f);
                } else if (emission == sokoban::Vec3({ 0, 0, 0 })) {
                    const auto color = material.baseColorFactor;
                    hasNeutralHousing |= std::abs(color.x - color.y) < 0.08f &&
                        std::abs(color.y - color.z) < 0.08f && color.x > 0.1f;
                    if (color.x > color.y * 1.3f && color.y > color.z * 1.25f &&
                        color.x > 0.15f) {
                        CHECK(!woodMaterial.has_value());
                        woodMaterial = index;
                        CHECK(material.metallicFactor < 0.1f);
                    }
                    if (std::max({ color.x, color.y, color.z }) < 0.1f) {
                        slotMaterial = index;
                    }
                }
            }
            CHECK(hasNeutralHousing && gripMaterial.has_value() &&
                woodMaterial.has_value() && slotMaterial.has_value());
            sokoban::Vec3 minimum { 1, 1, 1 };
            sokoban::Vec3 maximum {};
            float woodMinimumZ = 1.0f;
            float woodMaximumZ = 0.0f;
            float gripMinimumZ = 1.0f;
            float gripMaximumZ = 0.0f;
            float slotMinimumZ = 1.0f;
            float housingMaximumZ = 0.0f;
            sokoban::Vec3 lowestGripPoint {};
            for (const auto& vertex : lever.vertices) {
                const auto position = vertex.position;
                CHECK(std::isfinite(position.x) && std::isfinite(position.y) &&
                    std::isfinite(position.z));
                CHECK(position.x > 0.0f && position.x < 1.0f);
                CHECK(position.y > 0.0f && position.y < 0.4f);
                CHECK(position.z >= 0.0f && position.z < 1.0f);
                minimum.x = std::min(minimum.x, position.x);
                minimum.y = std::min(minimum.y, position.y);
                minimum.z = std::min(minimum.z, position.z);
                maximum.x = std::max(maximum.x, position.x);
                maximum.y = std::max(maximum.y, position.y);
                maximum.z = std::max(maximum.z, position.z);
                if (woodMaterial == vertex.materialIndex) {
                    woodMinimumZ = std::min(woodMinimumZ, position.z);
                    woodMaximumZ = std::max(woodMaximumZ, position.z);
                }
                if (gripMaterial == vertex.materialIndex) {
                    if (position.z < gripMinimumZ) {
                        gripMinimumZ = position.z;
                        lowestGripPoint = position;
                    }
                    gripMaximumZ = std::max(gripMaximumZ, position.z);
                }
                if (slotMaterial == vertex.materialIndex) {
                    slotMinimumZ = std::min(slotMinimumZ, position.z);
                }
                if (woodMaterial != vertex.materialIndex && gripMaterial != vertex.materialIndex) {
                    housingMaximumZ = std::max(housingMaximumZ, position.z);
                }
            }
            // Wood reaches the low slot, with a separate short colored grip
            // at its top rather than tinting the whole shaft.
            const float woodSpan = woodMaximumZ - woodMinimumZ;
            const float gripSpan = gripMaximumZ - gripMinimumZ;
            CHECK(woodMinimumZ <= slotMinimumZ + 0.00001f);
            CHECK(housingMaximumZ < maximum.z * 0.5f);
            // The rounded support's crown is centered on the handle axis,
            // unlike a one-sided quarter-disc whose crown sits at one edge.
            bool hasCenteredSupportCrown = false;
            for (const auto& vertex : lever.vertices) {
                if (woodMaterial == vertex.materialIndex || gripMaterial == vertex.materialIndex ||
                    std::abs(vertex.position.z - housingMaximumZ) >= 0.00001f) {
                    continue;
                }
                CHECK(std::abs(vertex.position.x - 0.5f) < 0.00001f);
                hasCenteredSupportCrown = true;
            }
            CHECK(hasCenteredSupportCrown);
            CHECK(gripSpan > 0.0f && woodSpan > gripSpan * 2.0f);
            CHECK(gripMinimumZ > woodMinimumZ + woodSpan * 0.7f);
            CHECK(std::abs(gripMaximumZ - maximum.z) < 0.00001f);
            float closestWoodGripDistance = 1.0f;
            for (const auto& vertex : lever.vertices) {
                if (woodMaterial != vertex.materialIndex) {
                    continue;
                }
                const auto position = vertex.position;
                closestWoodGripDistance = std::min(closestWoodGripDistance,
                    std::hypot(position.x - lowestGripPoint.x,
                        position.y - lowestGripPoint.y, position.z - lowestGripPoint.z));
            }
            CHECK(closestWoodGripDistance < maximum.z * 0.05f);
            // A broad base runs parallel to the north edge; its compact
            // depth leaves the middle of the tile open in either state.
            CHECK(maximum.x - minimum.x > (maximum.y - minimum.y) * 1.5f);
            CHECK(minimum.z == 0.0f && maximum.z > 0.6f);
            if (state == 0) {
                for (const auto variant : { sokoban::TileType::LeverNorth,
                         sokoban::TileType::LeverEast, sokoban::TileType::LeverSouth,
                         sokoban::TileType::LeverWest }) {
                    CHECK(rockManifest.modelForTile(variant) == model);
                    CHECK(rockManifest.tileScale(variant) == 1.0f);
                }
            }
        }
        // The handle throws along X around a Y hinge. Comparing matching
        // authored vertices catches a diagonal throw or accidental yaw in
        // the assets without pinning the handle to an exact top height.
        const auto& offLever = leverMeshes[0];
        const auto& onLever = leverMeshes[1];
        CHECK(offLever.indices == onLever.indices);
        CHECK(offLever.vertices.size() == onLever.vertices.size());
        float maximumThrowX = 0.0f;
        float maximumTravelY = 0.0f;
        for (std::size_t index = 0;
             index < std::min(offLever.vertices.size(), onLever.vertices.size()); ++index) {
            const auto& offVertex = offLever.vertices[index];
            const auto& onVertex = onLever.vertices[index];
            CHECK(offVertex.materialIndex == onVertex.materialIndex);
            maximumThrowX = std::max(maximumThrowX,
                std::abs(onVertex.position.x - offVertex.position.x));
            maximumTravelY = std::max(maximumTravelY,
                std::abs(onVertex.position.y - offVertex.position.y));
        }
        CHECK(maximumThrowX > 0.3f);
        CHECK(maximumTravelY < 0.00002f);
        testRealMechanicalControlComponents(*root, rockManifest, onLever);
        const auto lectern = sokoban::loadGltfMesh(*root / "custom/models/lectern.glb",
            { .preserveSourceScale = true });
        CHECK(!lectern.vertices.empty());
        CHECK(!lectern.indices.empty());
        CHECK(lectern.indices.size() % 3 == 0);
        CHECK(lectern.materials.size() == 7);
        for (const auto& vertex : lectern.vertices) {
            CHECK(vertex.position.x >= 0.0f && vertex.position.x <= 1.0f);
            CHECK(vertex.position.y >= 0.0f && vertex.position.y <= 1.0f);
            CHECK(vertex.position.z >= 0.0f && vertex.position.z <= 1.1f);
        }
    }
    testRealManifestFile();
    testLiveFieldsAdoptOnlyWhenNothingStructuralChanged();
    testAtmosphericSchema();
    testCharacterSoundtracks();
    testPullAnimationNameAliases();

    if (failures != 0) {
        std::cerr << failures << " asset manifest checks failed\n";
        return 1;
    }
    std::cout << "All asset manifest checks passed\n";
    return 0;
}
