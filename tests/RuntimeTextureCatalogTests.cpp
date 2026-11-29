#include "TestHarness.hpp"
#include "ScopedTestDirectory.hpp"

#include "engine/AssetManifest.hpp"
#include "engine/render/RuntimeTextureCatalog.hpp"
#include "engine/render/RuntimeTextureCatalogCache.hpp"
#include "engine/render/TextureSourceLoader.hpp"
#include "engine/render/PngWriter.hpp"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace sokoban;

template <typename Function>
void checkThrows(Function&& function)
{
    try {
        function();
        CHECK(false);
    } catch (const std::exception&) {
        CHECK(true);
    }
}

constexpr std::string_view manifestJson = R"json({
  "format": 1,
  "textures": [
    {"name":"HeroBase","path":"textures/hero.png"},
    {"name":"BeltA","path":"textures/belt-a.png"},
    {"name":"BeltB","path":"textures/belt-b.png"}
  ],
  "models": [
    {"name":"Hero","path":"models/shared.glb","geometry":"skinned","role":"player","material":{"mode":"texture","texture":"HeroBase"}},
    {"name":"Belt","path":"models/shared.glb","material":{"mode":"primitive-materials","slots":[{"texture":"BeltA"},{"texture":"BeltB","scrollV":true}]}},
    {"name":"Crate","path":"models/crate.glb"}
  ],
  "animations": [
    {"name":"Idle","path":"anims/a.glb","role":"player-idle"},
    {"name":"Move","path":"anims/a.glb","role":"player-move"},
    {"name":"Push","path":"anims/a.glb","role":"player-push"},
    {"name":"Death","path":"anims/a.glb","role":"player-death"},
    {"name":"DeadIdle","path":"anims/a.glb","role":"player-dead-idle"}
  ]
})json";

constexpr std::string_view initialManifestJson = R"json({
  "format": 1,
  "textures": [
    {"name":"HeroBase","path":"textures/hero.png"},
    {"name":"BeltA","path":"textures/belt-a.png"},
    {"name":"BeltB","path":"textures/belt-b.png"}
  ],
  "models": [
    {"name":"Hero","path":"models/shared.glb","geometry":"skinned","role":"player","material":{"mode":"texture","texture":"HeroBase"}},
    {"name":"Belt","path":"models/shared.glb","material":{"mode":"primitive-materials","slots":[{"texture":"BeltA"},{"texture":"BeltB","scrollV":true}]}}
  ],
  "animations": [
    {"name":"Idle","path":"anims/a.glb","role":"player-idle"},
    {"name":"Move","path":"anims/a.glb","role":"player-move"},
    {"name":"Push","path":"anims/a.glb","role":"player-push"},
    {"name":"Death","path":"anims/a.glb","role":"player-death"},
    {"name":"DeadIdle","path":"anims/a.glb","role":"player-dead-idle"}
  ]
})json";

TextureSourceIdentity identity(
    std::string path,
    TextureColorSpace colorSpace = TextureColorSpace::Linear)
{
    return {
        .source = ExternalTextureSource { std::move(path) },
        .interpretation = { .colorSpace = colorSpace },
    };
}

ResolvedMaterialTexture materialTexture(
    std::string document,
    uint32_t material,
    MaterialTextureSemantic semantic,
    TextureSourceIdentity source)
{
    return {
        .document = std::move(document),
        .assetLabel = "test model",
        .materialIndex = material,
        .materialName = "test material",
        .textureName = "test texture",
        .semantic = semantic,
        .identity = std::move(source),
    };
}

bool contains(const std::vector<uint32_t>& values, uint32_t value)
{
    return std::ranges::find(values, value) != values.end();
}

void testBuildsDeduplicatedPerModelCatalog()
{
    TEST("buildsDeduplicatedPerModelCatalog");
    const AssetManifest manifest = AssetManifest::parse(manifestJson);
    const TextureSourceIdentity packed = identity("maps/packed.png");
    const TextureSourceIdentity emissive =
        identity("maps/packed.png", TextureColorSpace::Srgb);
    const TextureSourceIdentity crateNormal = identity("maps/crate.png");
    const TextureSourceIdentity crateBase =
        identity("maps/crate-base.png", TextureColorSpace::Srgb);
    const TextureSourceIdentity ignoredBase =
        identity("maps/gltf-base.png", TextureColorSpace::Srgb);
    const std::vector<ResolvedMaterialTexture> materialTextures {
        materialTexture("models/shared.glb", 0,
            MaterialTextureSemantic::Normal, packed),
        materialTexture("models/shared.glb", 0,
            MaterialTextureSemantic::Occlusion, packed),
        materialTexture("models/shared.glb", 1,
            MaterialTextureSemantic::Emissive, emissive),
        materialTexture("models/shared.glb", 0,
            MaterialTextureSemantic::BaseColor, ignoredBase),
        materialTexture("models/crate.glb", 0,
            MaterialTextureSemantic::Normal, crateNormal),
        materialTexture("models/crate.glb", 0,
            MaterialTextureSemantic::BaseColor, crateBase),
    };

    const RuntimeTextureCatalog catalog =
        buildRuntimeTextureCatalog(manifest, materialTextures);
    CHECK(catalog.manifestTextureCount() == 3U);
    CHECK(catalog.discoveredTextureCount() == 4U);
    CHECK(catalog.textures().size() == 7U);

    const RuntimeModelTextures& hero = catalog.model(0);
    const RuntimeModelTextures& belt = catalog.model(1);
    const RuntimeModelTextures& crate = catalog.model(2);
    CHECK(contains(hero.requiredTextures, 0U));
    CHECK(contains(hero.requiredTextures, 3U));
    CHECK(contains(hero.requiredTextures, 4U));
    CHECK(!contains(hero.requiredTextures, 5U));
    CHECK(contains(belt.requiredTextures, 1U));
    CHECK(contains(belt.requiredTextures, 2U));
    CHECK(contains(belt.requiredTextures, 3U));
    CHECK(contains(belt.requiredTextures, 4U));
    CHECK(!contains(belt.requiredTextures, 5U));
    CHECK(crate.requiredTextures.size() == 2U);
    CHECK(contains(crate.requiredTextures, 5U));
    CHECK(contains(crate.requiredTextures, 6U));

    CHECK(hero.primitiveMaterials[0].normalTextureIndex == 3U);
    CHECK(hero.primitiveMaterials[0].occlusionTextureIndex == 3U);
    CHECK(hero.primitiveMaterials[1].emissiveTextureIndex == 4U);
    CHECK(!hero.primitiveMaterials[0].bindBaseColorTexture);
    CHECK(belt.primitiveMaterials[0].bindBaseColorTexture);
    CHECK(belt.primitiveMaterials[0].textureIndex == 1U);
    CHECK(belt.primitiveMaterials[1].textureIndex == 2U);
    CHECK(belt.primitiveMaterials[1].flags == PrimitiveMaterialScrollV);
    CHECK(crate.materialMode == ModelMaterialMode::PrimitiveMaterials);
    CHECK(crate.primitiveMaterials[0].bindBaseColorTexture);
    CHECK(crate.primitiveMaterials[0].textureIndex == 6U);
    CHECK(crate.primitiveMaterials[0].normalTextureIndex == 5U);

    CHECK(catalog.descriptorIndex(0, 12) == 0U);
    CHECK(catalog.descriptorIndex(2, 12) == 2U);
    CHECK(catalog.descriptorIndex(3, 12) == 8U);
    CHECK(catalog.descriptorIndex(5, 12) == 10U);
    CHECK(catalog.descriptorIndex(6, 12) == 11U);
    checkThrows([&] { (void)catalog.descriptorIndex(7, 12); });
    checkThrows([&] { (void)catalog.descriptorIndex(3, 5); });
}

std::vector<uint32_t> installStartupCatalog(
    const RuntimeTextureCatalog& catalog,
    TextureDescriptorSpace& space,
    std::vector<std::optional<RuntimeTextureDefinition>>& definitions)
{
    const uint32_t capacity = static_cast<uint32_t>(definitions.size());
    space.reset(
        capacity,
        catalog.manifestTextureCount(),
        catalog.discoveredTextureCount());
    std::vector<uint32_t> mapping(catalog.textures().size());
    for (uint32_t logicalIndex = 0;
         logicalIndex < catalog.textures().size();
         ++logicalIndex) {
        const uint32_t descriptor =
            catalog.descriptorIndex(logicalIndex, capacity);
        definitions[descriptor] = catalog.textures()[logicalIndex];
        space.markActive(descriptor);
        mapping[logicalIndex] = descriptor;
    }
    return mapping;
}

std::string textureIdentityAt(
    const std::vector<std::optional<RuntimeTextureDefinition>>& definitions,
    const std::optional<uint32_t>& descriptor)
{
    if (!descriptor || *descriptor >= definitions.size() ||
        !definitions[*descriptor]) {
        return {};
    }
    return textureSourceIdentityKey(definitions[*descriptor]->identity);
}

void writeGlb(
    const std::filesystem::path& path,
    std::string json,
    std::span<const uint8_t> binary);

// The three documents manifestJson names: two models with material maps and
// one animation file.
void writePbrFixture(const std::filesystem::path& root)
{
    std::filesystem::create_directories(root / "models");
    std::filesystem::create_directories(root / "anims");
    writeGlb(
        root / "models/shared.glb",
        R"json({
  "asset":{"version":"2.0"},
  "images":[
    {"uri":"../maps/shared-normal.png"},
    {"uri":"../maps/shared-emissive.png"}
  ],
  "textures":[{"source":0},{"source":1}],
  "materials":[{
    "normalTexture":{"index":0},
    "emissiveTexture":{"index":1}
  }]
})json",
        {});
    writeGlb(
        root / "models/crate.glb",
        R"json({
  "asset":{"version":"2.0"},
  "images":[
    {"uri":"../maps/crate-normal.png"},
    {"uri":"../maps/crate-metallic-roughness.png"},
    {"uri":"../maps/crate-emissive.png"},
    {"uri":"../maps/crate-occlusion.png"}
  ],
  "textures":[{"source":0},{"source":1},{"source":2},{"source":3}],
  "materials":[{
    "pbrMetallicRoughness":{"metallicRoughnessTexture":{"index":1}},
    "normalTexture":{"index":0},
    "emissiveTexture":{"index":2},
    "occlusionTexture":{"index":3}
  }]
})json",
        {});
    writeGlb(
        root / "anims/a.glb",
        R"json({
  "asset":{"version":"2.0"},
  "animations":[{"name":"Idle","samplers":[],"channels":[]}]
})json",
        {});
}

void testEditorAppendedModelMatchesStartupPbrBindings()
{
    TEST("editorAppendedModelMatchesStartupPbrBindings");
    constexpr uint32_t descriptorCapacity = 16;
    ScopedTestDirectory temp("sokoban-appended-pbr");
    writePbrFixture(temp.path());
    const AssetManifest initialManifest =
        AssetManifest::parse(initialManifestJson);
    const AssetManifest expandedManifest = AssetManifest::parse(manifestJson);

    const RuntimeTextureCatalog initialCatalog =
        collectRuntimeTextureCatalog(temp.path(), initialManifest);
    TextureDescriptorSpace incrementalSpace;
    std::vector<std::optional<RuntimeTextureDefinition>> incrementalDefinitions(
        descriptorCapacity);
    const std::vector<uint32_t> initialMapping = installStartupCatalog(
        initialCatalog, incrementalSpace, incrementalDefinitions);
    const uint32_t originalNormalDescriptor = initialMapping[3];
    const uint32_t originalEmissiveDescriptor = initialMapping[4];

    const RuntimeTextureCatalog expandedCatalog =
        collectRuntimeTextureCatalog(temp.path(), expandedManifest);
    const std::vector<uint32_t> incrementalMapping =
        reconcileRuntimeTextureCatalog(
            expandedCatalog, incrementalSpace, incrementalDefinitions);
    CHECK(incrementalMapping[3] == originalNormalDescriptor);
    CHECK(incrementalMapping[4] == originalEmissiveDescriptor);
    CHECK(incrementalSpace.discoveredBase() == 10U);

    const RuntimeModelTextures incrementalModel = remapRuntimeModelTextures(
        expandedCatalog.model(2), incrementalMapping);
    CHECK(incrementalModel.requiredTextures.size() == 4U);
    CHECK(incrementalModel.primitiveMaterials.size() == 1U);
    const PrimitiveMaterialBinding& incrementalBinding =
        incrementalModel.primitiveMaterials[0];
    CHECK(incrementalBinding.normalTextureIndex.has_value());
    CHECK(incrementalBinding.metallicRoughnessTextureIndex.has_value());
    CHECK(incrementalBinding.emissiveTextureIndex.has_value());
    CHECK(incrementalBinding.occlusionTextureIndex.has_value());

    TextureDescriptorSpace startupSpace;
    std::vector<std::optional<RuntimeTextureDefinition>> startupDefinitions(
        descriptorCapacity);
    const std::vector<uint32_t> startupMapping = installStartupCatalog(
        expandedCatalog, startupSpace, startupDefinitions);
    const RuntimeModelTextures startupModel = remapRuntimeModelTextures(
        expandedCatalog.model(2), startupMapping);
    const PrimitiveMaterialBinding& startupBinding =
        startupModel.primitiveMaterials[0];

    CHECK(incrementalBinding.bindBaseColorTexture ==
        startupBinding.bindBaseColorTexture);
    CHECK(incrementalBinding.flags == startupBinding.flags);
    CHECK(textureIdentityAt(
        incrementalDefinitions, incrementalBinding.normalTextureIndex) ==
        textureIdentityAt(startupDefinitions, startupBinding.normalTextureIndex));
    CHECK(textureIdentityAt(
        incrementalDefinitions,
        incrementalBinding.metallicRoughnessTextureIndex) ==
        textureIdentityAt(
            startupDefinitions,
            startupBinding.metallicRoughnessTextureIndex));
    CHECK(textureIdentityAt(
        incrementalDefinitions, incrementalBinding.emissiveTextureIndex) ==
        textureIdentityAt(startupDefinitions, startupBinding.emissiveTextureIndex));
    CHECK(textureIdentityAt(
        incrementalDefinitions, incrementalBinding.occlusionTextureIndex) ==
        textureIdentityAt(startupDefinitions, startupBinding.occlusionTextureIndex));
}

void testReconciliationRejectsDescriptorExhaustionWithoutMutation()
{
    TEST("reconciliationRejectsDescriptorExhaustionWithoutMutation");
    const AssetManifest initialManifest =
        AssetManifest::parse(initialManifestJson);
    const AssetManifest expandedManifest = AssetManifest::parse(manifestJson);
    const std::vector<ResolvedMaterialTexture> initialTextures {
        materialTexture("models/shared.glb", 0,
            MaterialTextureSemantic::Normal, identity("maps/shared.png")),
    };
    std::vector<ResolvedMaterialTexture> expandedTextures = initialTextures;
    expandedTextures.push_back(materialTexture("models/crate.glb", 0,
        MaterialTextureSemantic::Normal, identity("maps/crate-a.png")));
    expandedTextures.push_back(materialTexture("models/crate.glb", 0,
        MaterialTextureSemantic::Occlusion, identity("maps/crate-b.png")));

    const RuntimeTextureCatalog initialCatalog =
        buildRuntimeTextureCatalog(initialManifest, initialTextures);
    TextureDescriptorSpace space;
    std::vector<std::optional<RuntimeTextureDefinition>> definitions(5);
    (void)installStartupCatalog(initialCatalog, space, definitions);
    const std::vector<uint32_t> activeBefore = space.active();
    const uint32_t baseBefore = space.discoveredBase();

    const RuntimeTextureCatalog expandedCatalog =
        buildRuntimeTextureCatalog(expandedManifest, expandedTextures);
    checkThrows([&] {
        (void)reconcileRuntimeTextureCatalog(
            expandedCatalog, space, definitions);
    });
    CHECK(space.discoveredBase() == baseBefore);
    CHECK(space.active() == activeBefore);
}

std::vector<uint8_t> readBytes(const std::filesystem::path& path)
{
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    if (!stream) {
        throw std::runtime_error("Could not open test image");
    }
    const std::streamsize size = stream.tellg();
    std::vector<uint8_t> bytes(static_cast<std::size_t>(size));
    stream.seekg(0);
    stream.read(reinterpret_cast<char*>(bytes.data()), size);
    return bytes;
}

std::string base64Encode(std::span<const uint8_t> bytes)
{
    constexpr std::string_view alphabet =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string result;
    result.reserve(((bytes.size() + 2) / 3) * 4);
    for (std::size_t offset = 0; offset < bytes.size(); offset += 3) {
        const uint32_t a = bytes[offset];
        const uint32_t b = offset + 1 < bytes.size() ? bytes[offset + 1] : 0;
        const uint32_t c = offset + 2 < bytes.size() ? bytes[offset + 2] : 0;
        const uint32_t packed = (a << 16U) | (b << 8U) | c;
        result.push_back(alphabet[(packed >> 18U) & 63U]);
        result.push_back(alphabet[(packed >> 12U) & 63U]);
        result.push_back(offset + 1 < bytes.size()
            ? alphabet[(packed >> 6U) & 63U]
            : '=');
        result.push_back(offset + 2 < bytes.size()
            ? alphabet[packed & 63U]
            : '=');
    }
    return result;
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
    std::vector<uint8_t> padded(binary.begin(), binary.end());
    while (padded.size() % 4 != 0) {
        padded.push_back(0);
    }
    const uint32_t totalSize = 12U + 8U +
        static_cast<uint32_t>(json.size()) + 8U +
        static_cast<uint32_t>(padded.size());
    std::vector<uint8_t> bytes;
    appendUint32(bytes, 0x46546C67);
    appendUint32(bytes, 2);
    appendUint32(bytes, totalSize);
    appendUint32(bytes, static_cast<uint32_t>(json.size()));
    appendUint32(bytes, 0x4E4F534A);
    bytes.insert(bytes.end(), json.begin(), json.end());
    appendUint32(bytes, static_cast<uint32_t>(padded.size()));
    appendUint32(bytes, 0x004E4942);
    bytes.insert(bytes.end(), padded.begin(), padded.end());
    std::ofstream stream(path, std::ios::binary);
    stream.write(reinterpret_cast<const char*>(bytes.data()),
        static_cast<std::streamsize>(bytes.size()));
}

void testAutoBindingsIncludeConstantOnlyMaterialSlots()
{
    TEST("autoBindingsIncludeConstantOnlyMaterialSlots");
    ScopedTestDirectory temp("sokoban-mixed-materials");
    std::vector<uint8_t> binary;
    for (float value : {
             0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f,
             0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f,
             0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f }) {
        appendUint32(binary, std::bit_cast<uint32_t>(value));
    }
    for (uint32_t index : { 0U, 1U, 2U }) {
        appendUint32(binary, index);
    }
    const auto writeFixture = [&](std::string_view name, bool textured) {
        const std::string firstMaterial = textured
            ? R"json({"pbrMetallicRoughness":{"baseColorTexture":{"index":0}}})json"
            : "{}";
        writeGlb(temp.path() / name,
            std::string(R"json({
  "asset":{"version":"2.0"},
  "buffers":[{"byteLength":108}],
  "bufferViews":[
    {"buffer":0,"byteOffset":0,"byteLength":36},
    {"buffer":0,"byteOffset":36,"byteLength":36},
    {"buffer":0,"byteOffset":72,"byteLength":24},
    {"buffer":0,"byteOffset":96,"byteLength":12}
  ],
  "accessors":[
    {"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},
    {"bufferView":1,"componentType":5126,"count":3,"type":"VEC3"},
    {"bufferView":2,"componentType":5126,"count":3,"type":"VEC2"},
    {"bufferView":3,"componentType":5125,"count":3,"type":"SCALAR"}
  ],
  "images":[{"uri":"base.png"}],
  "textures":[{"source":0}],
  "materials":[)json") + firstMaterial + R"json(,{},
    {"pbrMetallicRoughness":{"baseColorFactor":[0.25,0.5,0.75,1],"metallicFactor":0,"roughnessFactor":0.875}}
  ],
  "meshes":[{"primitives":[
    {"attributes":{"POSITION":0,"NORMAL":1,"TEXCOORD_0":2},"indices":3,"material":0},
    {"attributes":{"POSITION":0,"NORMAL":1,"TEXCOORD_0":2},"indices":3,"material":2}
  ]}]
})json", binary);
    };
    writeFixture("mixed.glb", true);
    writeFixture("constant.glb", false);

    AssetManifest manifest;
    (void)manifest.addTexture({ .name = "Override", .path = "override.png" });
    const RenderModel automatic = manifest.addModel({
        .name = "Automatic", .path = "mixed.glb",
    });
    const RenderModel explicitMapping = manifest.addModel({
        .name = "Explicit", .path = "mixed.glb",
        .materialMode = ModelMaterialMode::PrimitiveMaterials,
        .primitiveMaterials = { { .textureName = "Override" } },
    });
    const RenderModel constant = manifest.addModel({
        .name = "Constant", .path = "constant.glb",
    });
    const RuntimeTextureCatalog catalog =
        collectRuntimeTextureCatalog(temp.path(), manifest);
    CHECK(catalog.discoveredTextureCount() == 1U);
    const RuntimeModelTextures& automaticModel = catalog.model(
        static_cast<uint32_t>(automatic.index()));
    CHECK(automaticModel.requiredTextures.size() == 1U);
    CHECK(automaticModel.primitiveMaterials.size() == 3U);
    CHECK(automaticModel.primitiveMaterials[0].bindBaseColorTexture);
    CHECK(!automaticModel.primitiveMaterials[1].bindBaseColorTexture);
    CHECK(!automaticModel.primitiveMaterials[2].bindBaseColorTexture);

    const std::vector<uint32_t> descriptorMapping { 7U, 9U };
    GltfMeshLoadOptions options;
    options.preserveSourceScale = true;
    options.primitiveMaterials = remapRuntimeModelTextures(
        automaticModel, descriptorMapping).primitiveMaterials;
    const MeshData mesh = loadGltfMesh(temp.path() / "mixed.glb", options);
    CHECK(mesh.materials.size() == 3U);
    CHECK(mesh.vertices.size() == 6U);
    CHECK(mesh.vertices.back().materialIndex == 2U);
    CHECK(mesh.materials[0].baseColorTexture == 10U);
    CHECK(mesh.materials[1].baseColorTexture == 0U);
    const MeshMaterial& untextured = mesh.materials[2];
    CHECK(untextured.baseColorTexture == 0U);
    CHECK(untextured.normalTexture == 0U);
    CHECK(untextured.metallicRoughnessTexture == 0U);
    CHECK(untextured.emissiveTexture == 0U);
    CHECK(untextured.occlusionTexture == 0U);
    CHECK(untextured.baseColorFactor.x == 0.25f);
    CHECK(untextured.baseColorFactor.y == 0.5f);
    CHECK(untextured.baseColorFactor.z == 0.75f);
    CHECK(untextured.metallicFactor == 0.0f);
    CHECK(untextured.roughnessFactor == 0.875f);

    const RuntimeModelTextures& constantModel = catalog.model(
        static_cast<uint32_t>(constant.index()));
    CHECK(constantModel.requiredTextures.empty());
    CHECK(constantModel.primitiveMaterials.size() == 3U);
    for (const PrimitiveMaterialBinding& binding : constantModel.primitiveMaterials) {
        CHECK(!binding.bindBaseColorTexture);
    }
    options.primitiveMaterials = constantModel.primitiveMaterials;
    CHECK(loadGltfMesh(temp.path() / "constant.glb", options).materials[0]
        .baseColorTexture == 0U);

    options.primitiveMaterials = catalog.model(
        static_cast<uint32_t>(explicitMapping.index())).primitiveMaterials;
    CHECK(options.primitiveMaterials.size() == 1U);
    checkThrows([&] {
        (void)loadGltfMesh(temp.path() / "mixed.glb", options);
    });
}

// The catalog inspects its documents on several threads. What it returns, and
// which failure it reports, must still follow the order of the manifest.
void testCollectsManyDocumentsInManifestOrder()
{
    TEST("collectsManyDocumentsInManifestOrder");
    ScopedTestDirectory temp("sokoban-catalog-order");
    constexpr uint32_t documentCount = 64;
    const auto documentName = [](uint32_t index) {
        return "doc" + std::string(index < 10 ? "0" : "") +
            std::to_string(index) + ".glb";
    };
    const auto writeDocument = [&](uint32_t index) {
        const std::string image = "map" + std::to_string(index) + ".png";
        writeGlb(temp.path() / documentName(index),
            R"json({
  "asset":{"version":"2.0"},
  "images":[{"uri":")json" + image + R"json("}],
  "textures":[{"source":0}],
  "materials":[{"pbrMetallicRoughness":{"baseColorTexture":{"index":0}}}]
})json", {});
    };

    AssetManifest manifest;
    for (uint32_t index = 0; index < documentCount; ++index) {
        writeDocument(index);
        (void)manifest.addModel({
            .name = "Model" + std::to_string(index),
            .path = documentName(index),
        });
    }

    const RuntimeTextureCatalog catalog =
        collectRuntimeTextureCatalog(temp.path(), manifest);
    CHECK(catalog.manifestTextureCount() == 0U);
    CHECK(catalog.discoveredTextureCount() == documentCount);
    for (uint32_t index = 0;
         index < documentCount && index < catalog.textures().size();
         ++index) {
        // Discovered textures are numbered in the order models name them.
        const std::string key =
            textureSourceIdentityKey(catalog.textures()[index].identity);
        CHECK(key.find("map" + std::to_string(index) + ".png") !=
            std::string::npos);
        const RuntimeModelTextures& model = catalog.model(index);
        CHECK(model.requiredTextures.size() == 1U);
        CHECK(!model.requiredTextures.empty() &&
            model.requiredTextures[0] == index);
    }

    const auto failureMessage = [&] {
        try {
            (void)collectRuntimeTextureCatalog(temp.path(), manifest);
        } catch (const std::runtime_error& error) {
            return std::string(error.what());
        }
        return std::string();
    };
    // Two broken documents far apart in the manifest. Whichever worker
    // reaches its document first, the earlier one is the one reported.
    {
        std::ofstream corrupt(
            temp.path() / documentName(9), std::ios::binary | std::ios::trunc);
        corrupt << "not a glTF document";
    }
    std::filesystem::remove(temp.path() / documentName(47));
    for (int attempt = 0; attempt < 16; ++attempt) {
        const std::string message = failureMessage();
        CHECK(message.find(documentName(9)) != std::string::npos);
        CHECK(message.find(documentName(47)) == std::string::npos);
    }
    writeDocument(9);
    for (int attempt = 0; attempt < 4; ++attempt) {
        CHECK(failureMessage().find(documentName(47)) != std::string::npos);
    }
    writeDocument(47);
    CHECK(failureMessage().empty());
}

void testLoadsEverySupportedSourceForm()
{
    TEST("loadsEverySupportedSourceForm");
    const std::filesystem::path assets = SOKOBAN_TEST_ASSET_DIR;
    const std::filesystem::path relative =
        "KayKit Adventurers 2.0/Characters/gltf/rogue_texture.png";
    const std::vector<uint8_t> png = readBytes(assets / relative);

    const ImageData external = loadRgbaTextureSource(
        assets, ExternalTextureSource { relative });
    const TextureSourceIdentity inlineSource {
        .source = DataUriTextureSource {
            "data:image/png;base64," + base64Encode(png),
        },
    };
    const ImageData inlineImage = loadRgbaTextureSource(
        assets, inlineSource.source);
    CHECK(inlineImage.width == external.width);
    CHECK(inlineImage.height == external.height);
    CHECK(inlineImage.rgba == external.rgba);
    CHECK(inspectPreparedTextureSourceBytes(assets, inlineSource, false) ==
        inlineImage.rgba.size());

    ScopedTestDirectory temp("sokoban-runtime-textures");
    const std::filesystem::path glb = temp.path() / "embedded.glb";
    writeGlb(glb,
        "{\"asset\":{\"version\":\"2.0\"},\"buffers\":[{\"byteLength\":" +
            std::to_string(png.size()) +
            "}],\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":" +
            std::to_string(png.size()) +
            "}],\"images\":[{\"bufferView\":0,\"mimeType\":\"image/png\"}]}",
        png);
    const TextureSourceIdentity embeddedSource {
        .source = GltfBufferViewTextureSource {
            .document = "embedded.glb",
            .bufferViewIndex = 0,
            .mimeType = "image/png",
        },
    };
    const ImageData embedded = loadRgbaTextureSource(
        temp.path(), embeddedSource.source);
    CHECK(embedded.width == external.width);
    CHECK(embedded.height == external.height);
    CHECK(embedded.rgba == external.rgba);
    CHECK(inspectPreparedTextureSourceBytes(
        temp.path(), embeddedSource, false) == embedded.rgba.size());

    checkThrows([&] {
        (void)loadRgbaTextureSource(
            assets,
            DataUriTextureSource { "data:image/png;base64,***=" });
    });
}

void writeBytes(
    const std::filesystem::path& path,
    std::span<const std::byte> bytes)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::binary);
    stream.write(
        reinterpret_cast<const char*>(bytes.data()),
        static_cast<std::streamsize>(bytes.size()));
}

void testPreparedTextureSelectsArtifactOrSourceFallback()
{
    TEST("preparedTextureSelectsArtifactOrSourceFallback");
    ScopedTestDirectory temp("sokoban-runtime-textures");
    const std::filesystem::path relative = "textures/test.png";
    const std::vector<std::byte> png = encodeRgbaPng(
        2, 2,
        {
            255, 0, 0, 255,
            0, 255, 0, 255,
            0, 0, 255, 255,
            255, 255, 255, 255,
        });
    writeBytes(temp.path() / relative, png);
    const TextureSourceIdentity source =
        identity(relative.generic_string(), TextureColorSpace::Srgb);
    const ImageData rgba = loadRgbaTextureSource(temp.path(), source.source);
    const std::filesystem::path artifactPath =
        temp.path() / compressedTextureArtifactPath(source);
    const std::vector<std::byte> ktx =
        buildBc7Ktx2(rgba, source.interpretation);
    writeBytes(artifactPath, ktx);

    const PreparedTextureSource compressed =
        loadPreparedTextureSource(temp.path(), source, true);
    CHECK(std::holds_alternative<CompressedTextureArtifact>(compressed));
    CHECK(std::get<CompressedTextureArtifact>(compressed).residentBytes() == 32U);
    CHECK(inspectPreparedTextureSourceBytes(temp.path(), source, true) ==
        preparedTexturePayloadBytes(compressed));

    const PreparedTextureSource unsupported =
        loadPreparedTextureSource(temp.path(), source, false);
    CHECK(std::holds_alternative<ImageData>(unsupported));
    CHECK(std::get<ImageData>(unsupported).rgba == rgba.rgba);
    CHECK(inspectPreparedTextureSourceBytes(temp.path(), source, false) ==
        preparedTexturePayloadBytes(unsupported));

    std::filesystem::remove(artifactPath);
    const PreparedTextureSource missing =
        loadPreparedTextureSource(temp.path(), source, true);
    CHECK(std::holds_alternative<ImageData>(missing));
    CHECK(inspectPreparedTextureSourceBytes(temp.path(), source, true) ==
        preparedTexturePayloadBytes(missing));

    writeBytes(artifactPath, std::span<const std::byte>(ktx).first(20));
    checkThrows([&] {
        (void)loadPreparedTextureSource(temp.path(), source, true);
    });
    checkThrows([&] {
        (void)inspectPreparedTextureSourceBytes(temp.path(), source, true);
    });

    TextureInterpretation linear = source.interpretation;
    linear.colorSpace = TextureColorSpace::Linear;
    writeBytes(artifactPath, buildBc7Ktx2(rgba, linear));
    checkThrows([&] {
        (void)loadPreparedTextureSource(temp.path(), source, true);
    });
    checkThrows([&] {
        (void)inspectPreparedTextureSourceBytes(temp.path(), source, true);
    });
}

void testManifestTextureIdentityIsShared()
{
    TEST("manifestTextureIdentityIsShared");
    const AssetManifest::Texture texture {
        .name = "Stone",
        .path = "textures/intermediate/../stone.png",
        .tiling = true,
        .filter = TextureFilter::Linear,
        .colorSpace = TextureColorSpace::Linear,
    };

    const TextureSourceIdentity identity = manifestTextureSourceIdentity(
        texture, texture.path);
    const RuntimeTextureDefinition runtime =
        runtimeTextureDefinitionFor(texture);
    CHECK(runtime.identity == identity);
    CHECK(std::get<ExternalTextureSource>(identity.source).path ==
        std::filesystem::path("textures/stone.png"));
    CHECK(identity.interpretation.colorSpace == TextureColorSpace::Linear);
    CHECK(identity.interpretation.wrapU == TextureAddressMode::Repeat);
    CHECK(identity.interpretation.wrapV == TextureAddressMode::Repeat);
    CHECK(identity.interpretation.magFilter ==
        TextureMagnificationFilter::Linear);
    CHECK(identity.interpretation.minFilter ==
        TextureMinificationFilter::LinearMipmapLinear);

    AssetManifest::Texture mask = texture;
    mask.name = "GroundSplatMapCustom";
    CHECK(manifestTextureSourceIdentity(mask, mask.path).interpretation.splatWeights);
    mask.name = "ImportedMask";
    mask.splatWeights = true;
    CHECK(manifestTextureSourceIdentity(mask, mask.path).interpretation.splatWeights);
}

void testGrayscaleSplatSourceAndArtifactUseTheSameRgbaWeights()
{
    TEST("grayscaleSplatSourceAndArtifactUseTheSameRgbaWeights");
    ScopedTestDirectory temp("sokoban-splat-texture-source");
    const std::filesystem::path relative = "textures/custom-mask.png";
    writeBytes(temp.path() / relative, encodeGrayscalePng(3, 1, { 0, 128, 255 }));
    TextureSourceIdentity source = identity(relative.generic_string());
    const ImageData grayscale = loadRgbaTextureSource(temp.path(), source.source);
    CHECK(grayscale.sourceChannels == 1);
    const auto ordinary = loadPreparedTextureSource(temp.path(), source, false);
    CHECK(std::get<ImageData>(ordinary).rgba == grayscale.rgba);

    source.interpretation.splatWeights = true;
    const auto weights = loadPreparedTextureSource(temp.path(), source, false);
    ImageData expected = grayscale;
    convertLegacySplatWeights(expected);
    CHECK(std::get<ImageData>(weights).rgba == expected.rgba);
    CHECK(std::get<ImageData>(weights).sourceChannels == 4);
    const auto encoded = buildBc7Ktx2(grayscale, source.interpretation);
    writeBytes(temp.path() / compressedTextureArtifactPath(source), encoded);
    const auto compressed = loadPreparedTextureSource(temp.path(), source, true);
    CHECK(std::holds_alternative<CompressedTextureArtifact>(compressed));
    CHECK(std::get<CompressedTextureArtifact>(compressed).mips[0].bytes ==
        parseBc7Ktx2(buildBc7Ktx2(expected, source.interpretation)).mips[0].bytes);
}

void testCollectsProductionCatalog()
{
    TEST("collectsProductionCatalog");
    const std::filesystem::path assets = SOKOBAN_TEST_ASSET_DIR;
    const AssetManifest manifest =
        AssetManifest::loadFromFile(assets / "manifest.json");
    const RuntimeTextureCatalog catalog =
        collectRuntimeTextureCatalog(assets, manifest);

    CHECK(catalog.manifestTextureCount() == manifest.textures().size());
    CHECK(catalog.textures().size() >= manifest.textures().size());
    CHECK(catalog.descriptorIndex(
        static_cast<uint32_t>(catalog.textures().size() - 1), 1024) < 1024U);
    for (uint32_t index = 0; index < manifest.models().size(); ++index) {
        const RuntimeModelTextures& runtime = catalog.model(index);
        CHECK(runtime.preparedBytes > 0);
    }

    for (uint32_t index = 0; index < manifest.animations().size(); ++index) {
        const AssetManifest::Animation& definition =
            manifest.animations()[index];
        const GltfAnimationClip clip = loadGltfAnimationClip(
            assets / definition.path,
            animationIndexFromManifestClip(definition.clip));
        CHECK(catalog.animationPreparedBytes(index) ==
            preparedPayloadBytes(clip));
    }
}

// A catalog is not kept if any of its documents was written in the last few
// seconds, and every fixture has just been written.
void age(
    const std::filesystem::path& path,
    std::chrono::minutes by = std::chrono::minutes(60))
{
    std::filesystem::last_write_time(
        path, std::filesystem::file_time_type::clock::now() - by);
}

void agePbrFixture(const std::filesystem::path& root)
{
    age(root / "models/shared.glb");
    age(root / "models/crate.glb");
    age(root / "anims/a.glb");
}

// crate.glb with one normal map of the given name.
void writeCrate(const std::filesystem::path& root, std::string_view image)
{
    writeGlb(
        root / "models/crate.glb",
        R"json({
  "asset":{"version":"2.0"},
  "images":[{"uri":"../maps/)json" + std::string(image) + R"json("}],
  "textures":[{"source":0}],
  "materials":[{"normalTexture":{"index":0}}]
})json",
        {});
}

using CacheOutcome = RuntimeTextureCatalogCacheReport::Outcome;

struct CachedCollection {
    RuntimeTextureCatalog catalog;
    RuntimeTextureCatalogCacheReport report;
};

CachedCollection collectCached(
    const std::filesystem::path& assets,
    const AssetManifest& manifest,
    const RuntimeTextureCatalogCache& cache)
{
    CachedCollection collection;
    collection.catalog = collectRuntimeTextureCatalog(
        assets, manifest, &cache, &collection.report);
    return collection;
}

bool anyTextureKeyContains(
    const RuntimeTextureCatalog& catalog, std::string_view text)
{
    return std::ranges::any_of(
        catalog.textures(), [text](const RuntimeTextureDefinition& texture) {
            return textureSourceIdentityKey(texture.identity).find(text) !=
                std::string::npos;
        });
}

bool anyTextureLabelContains(
    const RuntimeTextureCatalog& catalog, std::string_view text)
{
    return std::ranges::any_of(
        catalog.textures(), [text](const RuntimeTextureDefinition& texture) {
            return texture.label.find(text) != std::string::npos;
        });
}

uint64_t fnv1a(std::span<const std::byte> bytes)
{
    uint64_t digest = 14695981039346656037ULL;
    for (const std::byte value : bytes) {
        digest ^= std::to_integer<uint8_t>(value);
        digest *= 1099511628211ULL;
    }
    return digest;
}

// A catalog with every shape of entry: each kind of texture source, bound and
// unbound base colours, every optional map set and unset, each material mode.
RuntimeTextureCatalog variedCatalog()
{
    const AssetManifest manifest = AssetManifest::parse(manifestJson);
    TextureSourceIdentity embedded {
        .source = GltfBufferViewTextureSource {
            .document = std::filesystem::path("models") / "sub" / "crate.glb",
            .bufferViewIndex = 9,
            .mimeType = "image/png",
        },
        .interpretation = {
            .colorSpace = TextureColorSpace::Linear,
            .wrapU = TextureAddressMode::ClampToEdge,
            .wrapV = TextureAddressMode::MirroredRepeat,
            .magFilter = TextureMagnificationFilter::Nearest,
            .minFilter = TextureMinificationFilter::NearestMipmapLinear,
            .splatWeights = true,
        },
    };
    TextureSourceIdentity inlined {
        .source = DataUriTextureSource { "data:image/png;base64,AAAA" },
        .interpretation = {},
    };
    const std::vector<ResolvedMaterialTexture> textures {
        materialTexture(
            "models/crate.glb", 0, MaterialTextureSemantic::BaseColor,
            identity("maps/crate-base.png", TextureColorSpace::Srgb)),
        materialTexture(
            "models/crate.glb", 0, MaterialTextureSemantic::Normal,
            std::move(embedded)),
        materialTexture(
            "models/crate.glb", 2, MaterialTextureSemantic::Emissive,
            std::move(inlined)),
        materialTexture(
            "models/shared.glb", 1, MaterialTextureSemantic::Occlusion,
            identity("maps/packed.png")),
        materialTexture(
            "models/shared.glb", 1,
            MaterialTextureSemantic::MetallicRoughness,
            identity("maps/packed.png")),
    };
    return buildRuntimeTextureCatalog(manifest, textures);
}

std::vector<RuntimeTextureCatalogSnapshot::Document> variedDocuments()
{
    return {
        {
            // Outside ASCII, and given as UTF-8 so that it is the same path
            // whatever code page the test runs under.
            .path = std::filesystem::path(u8"models/sub/cr\u00E2te.glb")
                .make_preferred(),
            .fileBytes = 123456789012ULL,
            .modifiedTicks = -4567890123456789LL,
        },
        { .path = "anims/a.glb", .fileBytes = 0, .modifiedTicks = 1 },
    };
}

void testCatalogSnapshotRoundTrips()
{
    TEST("catalogSnapshotRoundTrips");
    const RuntimeTextureCatalogSnapshot snapshot {
        .manifestDigest = 0xfedcba9876543210ULL,
        .documents = variedDocuments(),
        .catalog = variedCatalog(),
    };
    CHECK(snapshot.catalog.discoveredTextureCount() == 4U);
    const std::vector<std::byte> file = encodeRuntimeTextureCatalogSnapshot(
        snapshot.manifestDigest, snapshot.documents, snapshot.catalog);
    const std::optional<RuntimeTextureCatalogSnapshot> decoded =
        decodeRuntimeTextureCatalogSnapshot(file);
    CHECK(decoded.has_value());
    if (!decoded) {
        return;
    }
    CHECK(*decoded == snapshot);
    CHECK(encodeRuntimeTextureCatalogSnapshot(
        decoded->manifestDigest, decoded->documents, decoded->catalog) ==
        file);
    // Equal paths can still be spelled differently, and it is the spelling
    // that is opened and that reaches a texture's identity.
    CHECK(decoded->documents.size() == 2U &&
        decoded->documents[0].path.native() ==
            snapshot.documents[0].path.native());
    const auto externalPath = [](const RuntimeTextureCatalog& catalog) {
        const TextureSource& source = catalog.textures()[3].identity.source;
        const ExternalTextureSource* external =
            std::get_if<ExternalTextureSource>(&source);
        return external != nullptr
            ? external->path.native()
            : std::filesystem::path::string_type {};
    };
    CHECK(!externalPath(snapshot.catalog).empty());
    CHECK(externalPath(decoded->catalog) == externalPath(snapshot.catalog));

    // A catalog collected from documents carries prepared sizes as well.
    ScopedTestDirectory temp("sokoban-catalog-snapshot");
    writePbrFixture(temp.path());
    const AssetManifest manifest = AssetManifest::parse(manifestJson);
    const RuntimeTextureCatalog collected =
        collectRuntimeTextureCatalog(temp.path(), manifest);
    CHECK(collected.animationPreparedBytes(0) > 0U);
    const std::optional<RuntimeTextureCatalogSnapshot> collectedBack =
        decodeRuntimeTextureCatalogSnapshot(
            encodeRuntimeTextureCatalogSnapshot(1, {}, collected));
    CHECK(collectedBack.has_value() && collectedBack->catalog == collected &&
        collectedBack->documents.empty());
}

void testCatalogSnapshotRejectsDamageAndOtherBuilds()
{
    TEST("catalogSnapshotRejectsDamageAndOtherBuilds");
    const RuntimeTextureCatalog catalog = variedCatalog();
    const std::vector<RuntimeTextureCatalogSnapshot::Document> documents =
        variedDocuments();
    const std::vector<std::byte> file =
        encodeRuntimeTextureCatalogSnapshot(7, documents, catalog);
    CHECK(decodeRuntimeTextureCatalogSnapshot(file).has_value());

    bool everyPrefixRejected = true;
    for (std::size_t size = 0; size < file.size(); ++size) {
        everyPrefixRejected = everyPrefixRejected &&
            !decodeRuntimeTextureCatalogSnapshot(
                std::span(file).first(size)).has_value();
    }
    CHECK(everyPrefixRejected);

    bool everyFlipRejected = true;
    for (std::size_t index = 0; index < file.size(); ++index) {
        std::vector<std::byte> damaged = file;
        damaged[index] ^= std::byte { 0x20 };
        everyFlipRejected = everyFlipRejected &&
            !decodeRuntimeTextureCatalogSnapshot(damaged).has_value();
    }
    CHECK(everyFlipRejected);

    std::vector<std::byte> extended = file;
    extended.push_back(std::byte { 0 });
    CHECK(!decodeRuntimeTextureCatalogSnapshot(extended).has_value());

    // Damage that happens to keep the checksum is the reader's to survive.
    // Every byte of the contents in turn is overwritten and the file sealed
    // again: nothing may be read past its end or sized by a damaged count,
    // and whatever is accepted must be a snapshot that writes back as read.
    constexpr std::size_t checksumOffset = 20;
    constexpr std::size_t contentsOffset = 28;
    CHECK(file.size() > contentsOffset);
    std::size_t rejectedThoughSealed = 0;
    bool acceptedOnesAreConsistent = true;
    for (std::size_t index = contentsOffset; index < file.size(); ++index) {
        std::vector<std::byte> damaged = file;
        damaged[index] = std::byte { 0xff };
        const uint64_t seal =
            fnv1a(std::span(damaged).subspan(contentsOffset));
        for (std::size_t position = 0; position < 8; ++position) {
            damaged[checksumOffset + position] =
                static_cast<std::byte>((seal >> (position * 8U)) & 0xffU);
        }
        const std::optional<RuntimeTextureCatalogSnapshot> decoded =
            decodeRuntimeTextureCatalogSnapshot(damaged);
        if (!decoded) {
            ++rejectedThoughSealed;
            continue;
        }
        const std::optional<RuntimeTextureCatalogSnapshot> again =
            decodeRuntimeTextureCatalogSnapshot(
                encodeRuntimeTextureCatalogSnapshot(
                    decoded->manifestDigest,
                    decoded->documents,
                    decoded->catalog));
        acceptedOnesAreConsistent = acceptedOnesAreConsistent &&
            again.has_value() && *again == *decoded;
    }
    CHECK(rejectedThoughSealed > 0U);
    CHECK(acceptedOnesAreConsistent);

    // A catalog made by a scan that meant something else.
    const std::vector<uint64_t> sizes = runtimeTextureCatalogElementBytes();
    CHECK(!sizes.empty());
    CHECK(std::ranges::none_of(
        sizes, [](uint64_t bytes) { return bytes == 0; }));
    const std::vector<std::byte> otherRevision =
        encodeRuntimeTextureCatalogSnapshot(
            7, documents, catalog, "runtime-texture-catalog r0", sizes);
    CHECK(!decodeRuntimeTextureCatalogSnapshot(otherRevision).has_value());
    CHECK(decodeRuntimeTextureCatalogSnapshot(
        otherRevision, "runtime-texture-catalog r0", sizes).has_value());

    // A build whose containers, and so whose prepared sizes, are another
    // size: a debug standard library against a release one.
    std::vector<uint64_t> otherSizes = sizes;
    otherSizes.front() += 8;
    const std::vector<std::byte> otherLayout =
        encodeRuntimeTextureCatalogSnapshot(
            7, documents, catalog, runtimeTextureCatalogRevision, otherSizes);
    CHECK(!decodeRuntimeTextureCatalogSnapshot(otherLayout).has_value());
    CHECK(decodeRuntimeTextureCatalogSnapshot(
        otherLayout, runtimeTextureCatalogRevision, otherSizes).has_value());
    std::vector<uint64_t> fewerSizes = sizes;
    fewerSizes.pop_back();
    CHECK(!decodeRuntimeTextureCatalogSnapshot(
        encodeRuntimeTextureCatalogSnapshot(
            7, documents, catalog, runtimeTextureCatalogRevision, fewerSizes))
            .has_value());
}

void testCatalogCacheReturnsTheKeptCatalog()
{
    TEST("catalogCacheReturnsTheKeptCatalog");
    ScopedTestDirectory temp("sokoban-catalog-cache");
    const std::filesystem::path assets = temp.path() / "assets";
    writePbrFixture(assets);
    agePbrFixture(assets);
    const AssetManifest manifest = AssetManifest::parse(manifestJson);
    const RuntimeTextureCatalogCache cache {
        .file = temp.path() / "state" / "texture_catalog_cache.bin",
        .manifestDigest = AssetManifest::textDigest(manifestJson),
    };
    const RuntimeTextureCatalog plain =
        collectRuntimeTextureCatalog(assets, manifest);

    // Without a cache there is nothing to report.
    RuntimeTextureCatalogCacheReport unasked;
    unasked.outcome = CacheOutcome::Reused;
    CHECK(collectRuntimeTextureCatalog(assets, manifest, nullptr, &unasked) ==
        plain);
    CHECK(unasked.outcome == CacheOutcome::NotAsked);
    const RuntimeTextureCatalogCache nowhere {};
    CHECK(collectCached(assets, manifest, nowhere).report.outcome ==
        CacheOutcome::NotAsked);

    const CachedCollection cold = collectCached(assets, manifest, cache);
    CHECK(cold.report.outcome == CacheOutcome::NoFile);
    CHECK(cold.report.documents == 3U);
    CHECK(cold.report.unsettledDocuments == 0U);
    CHECK(cold.report.written);
    CHECK(cold.catalog == plain);

    const CachedCollection warm = collectCached(assets, manifest, cache);
    CHECK(warm.report.outcome == CacheOutcome::Reused);
    CHECK(warm.report.documents == 3U);
    CHECK(warm.report.changedDocuments == 0U);
    CHECK(!warm.report.written);
    CHECK(warm.catalog == plain);

    // No document is opened for a kept catalog. These bytes parse as
    // nothing, under the size and the time recorded for the document.
    const std::filesystem::path crate = assets / "models/crate.glb";
    const std::uintmax_t size = std::filesystem::file_size(crate);
    const std::filesystem::file_time_type modified =
        std::filesystem::last_write_time(crate);
    {
        std::ofstream stream(crate, std::ios::binary | std::ios::trunc);
        stream << std::string(static_cast<std::size_t>(size), 'x');
    }
    std::filesystem::last_write_time(crate, modified);
    const CachedCollection blind = collectCached(assets, manifest, cache);
    CHECK(blind.report.outcome == CacheOutcome::Reused);
    CHECK(blind.catalog == plain);
    checkThrows([&] {
        (void)collectRuntimeTextureCatalog(assets, manifest);
    });
}

void testCatalogCacheNoticesWhatChanged()
{
    TEST("catalogCacheNoticesWhatChanged");
    ScopedTestDirectory temp("sokoban-catalog-cache-changes");
    const std::filesystem::path assets = temp.path() / "assets";
    const std::filesystem::path crate = assets / "models/crate.glb";
    writePbrFixture(assets);
    agePbrFixture(assets);
    const AssetManifest manifest = AssetManifest::parse(manifestJson);
    const RuntimeTextureCatalogCache cache {
        .file = temp.path() / "catalog.bin",
        .manifestDigest = AssetManifest::textDigest(manifestJson),
    };
    CHECK(collectCached(assets, manifest, cache).report.written);
    CHECK(collectCached(assets, manifest, cache).report.outcome ==
        CacheOutcome::Reused);

    // A document of another size.
    writeCrate(assets, "second.png");
    age(crate);
    const CachedCollection resized = collectCached(assets, manifest, cache);
    CHECK(resized.report.outcome == CacheOutcome::DocumentsChanged);
    CHECK(resized.report.changedDocuments == 1U);
    CHECK(resized.report.written);
    CHECK(anyTextureKeyContains(resized.catalog, "second.png"));
    CHECK(!anyTextureKeyContains(resized.catalog, "crate-emissive.png"));
    CHECK(resized.catalog == collectRuntimeTextureCatalog(assets, manifest));
    CHECK(collectCached(assets, manifest, cache).report.outcome ==
        CacheOutcome::Reused);

    // The same size, written at another time.
    const std::uintmax_t size = std::filesystem::file_size(crate);
    writeCrate(assets, "thirdd.png");
    age(crate, std::chrono::minutes(30));
    CHECK(std::filesystem::file_size(crate) == size);
    const CachedCollection rewritten = collectCached(assets, manifest, cache);
    CHECK(rewritten.report.outcome == CacheOutcome::DocumentsChanged);
    CHECK(rewritten.report.changedDocuments == 1U);
    CHECK(anyTextureKeyContains(rewritten.catalog, "thirdd.png"));
    CHECK(!anyTextureKeyContains(rewritten.catalog, "second.png"));

    // A document that is gone is a change like any other, and then the
    // failure the scan would have reported without a cache.
    const std::filesystem::path animation = assets / "anims/a.glb";
    const std::filesystem::path elsewhere = assets / "anims/moved.glb";
    std::filesystem::rename(animation, elsewhere);
    std::string message;
    try {
        (void)collectCached(assets, manifest, cache);
    } catch (const std::exception& error) {
        message = error.what();
    }
    CHECK(message.find("a.glb") != std::string::npos);
    std::filesystem::rename(elsewhere, animation);
    CHECK(collectCached(assets, manifest, cache).report.outcome ==
        CacheOutcome::Reused);

    // Other manifest text: a model renamed. The documents are untouched, and
    // the label a texture carries is not what was kept.
    std::string renamedJson(manifestJson);
    const std::size_t name = renamedJson.find("\"Crate\"");
    CHECK(name != std::string::npos);
    if (name == std::string::npos) {
        return;
    }
    renamedJson.replace(name, 7, "\"Chest\"");
    const AssetManifest renamed = AssetManifest::parse(renamedJson);
    const RuntimeTextureCatalogCache renamedCache {
        .file = cache.file,
        .manifestDigest = AssetManifest::textDigest(renamedJson),
    };
    CHECK(renamedCache.manifestDigest != cache.manifestDigest);
    const CachedCollection relabelled =
        collectCached(assets, renamed, renamedCache);
    CHECK(relabelled.report.outcome == CacheOutcome::ManifestChanged);
    CHECK(relabelled.report.written);
    CHECK(anyTextureLabelContains(relabelled.catalog, "model 'Chest'"));
    CHECK(!anyTextureLabelContains(relabelled.catalog, "model 'Crate'"));
    CHECK(relabelled.catalog ==
        collectRuntimeTextureCatalog(assets, renamed));
    CHECK(collectCached(assets, renamed, renamedCache).report.outcome ==
        CacheOutcome::Reused);

    // A digest handed in for a manifest it does not name. The kept catalog
    // has no entry for a model this manifest lacks, so it is not this one's.
    const AssetManifest smaller = AssetManifest::parse(initialManifestJson);
    const CachedCollection mismatched =
        collectCached(assets, smaller, renamedCache);
    CHECK(mismatched.report.outcome == CacheOutcome::ManifestChanged);
    CHECK(mismatched.report.documents == 2U);
    CHECK(mismatched.catalog ==
        collectRuntimeTextureCatalog(assets, smaller));
}

void testCatalogCacheKeepsNothingBuiltFromFreshDocuments()
{
    TEST("catalogCacheKeepsNothingBuiltFromFreshDocuments");
    ScopedTestDirectory temp("sokoban-catalog-cache-fresh");
    const std::filesystem::path assets = temp.path() / "assets";
    const std::filesystem::path crate = assets / "models/crate.glb";
    writePbrFixture(assets);
    agePbrFixture(assets);
    // Later than any scan below, as a file written during one would be.
    std::filesystem::last_write_time(
        crate,
        std::filesystem::file_time_type::clock::now() + std::chrono::hours(1));
    const AssetManifest manifest = AssetManifest::parse(manifestJson);
    const RuntimeTextureCatalogCache cache {
        .file = temp.path() / "catalog.bin",
        .manifestDigest = AssetManifest::textDigest(manifestJson),
    };
    const RuntimeTextureCatalog plain =
        collectRuntimeTextureCatalog(assets, manifest);

    for (int attempt = 0; attempt < 2; ++attempt) {
        const CachedCollection fresh = collectCached(assets, manifest, cache);
        CHECK(fresh.report.outcome == CacheOutcome::NoFile);
        CHECK(fresh.report.unsettledDocuments == 1U);
        CHECK(!fresh.report.written);
        CHECK(fresh.catalog == plain);
        CHECK(!std::filesystem::exists(cache.file));
    }

    age(crate);
    const CachedCollection settled = collectCached(assets, manifest, cache);
    CHECK(settled.report.unsettledDocuments == 0U);
    CHECK(settled.report.written);
    CHECK(collectCached(assets, manifest, cache).report.outcome ==
        CacheOutcome::Reused);
}

void testCatalogCacheIsDisposable()
{
    TEST("catalogCacheIsDisposable");
    ScopedTestDirectory temp("sokoban-catalog-cache-damage");
    const std::filesystem::path assets = temp.path() / "assets";
    writePbrFixture(assets);
    agePbrFixture(assets);
    const AssetManifest manifest = AssetManifest::parse(manifestJson);
    const RuntimeTextureCatalogCache cache {
        .file = temp.path() / "catalog.bin",
        .manifestDigest = AssetManifest::textDigest(manifestJson),
    };
    const RuntimeTextureCatalog plain =
        collectRuntimeTextureCatalog(assets, manifest);
    CHECK(collectCached(assets, manifest, cache).report.written);
    const std::optional<std::vector<std::byte>> good =
        readRuntimeTextureCatalogCacheFile(cache.file);
    CHECK(good.has_value());
    if (!good) {
        return;
    }
    CHECK(!std::filesystem::exists(
        std::filesystem::path(cache.file) += ".tmp"));

    const auto recovers = [&](std::span<const std::byte> file) {
        writeBytes(cache.file, file);
        const CachedCollection collection =
            collectCached(assets, manifest, cache);
        return collection.report.outcome == CacheOutcome::NotThisBuilds &&
            collection.report.written && collection.catalog == plain &&
            readRuntimeTextureCatalogCacheFile(cache.file) == good &&
            collectCached(assets, manifest, cache).report.outcome ==
                CacheOutcome::Reused;
    };
    // Not a cache at all, half of one, and one another build kept.
    const std::string_view garbage = "not a texture catalog cache";
    CHECK(recovers(std::as_bytes(std::span(garbage))));
    CHECK(recovers(std::span(*good).first(good->size() / 2)));
    CHECK(recovers(encodeRuntimeTextureCatalogSnapshot(
        cache.manifestDigest,
        {},
        plain,
        "runtime-texture-catalog r0",
        runtimeTextureCatalogElementBytes())));

    // Nowhere to keep the file: the collection is still the collection.
    const std::filesystem::path blocker = temp.path() / "blocker";
    {
        std::ofstream stream(blocker, std::ios::binary);
        stream << "a file where a directory is wanted";
    }
    const RuntimeTextureCatalogCache blocked {
        .file = blocker / "catalog.bin",
        .manifestDigest = cache.manifestDigest,
    };
    const CachedCollection unsaved = collectCached(assets, manifest, blocked);
    CHECK(unsaved.report.outcome == CacheOutcome::NoFile);
    CHECK(!unsaved.report.written);
    CHECK(unsaved.catalog == plain);
}

// What the catalog revision names, held still. The catalog of a fixture that
// never changes is reduced to text that is the same on every platform and in
// every build, which leaves out the prepared sizes.
void testCatalogRevisionNamesWhatTheScanMakes()
{
    TEST("catalogRevisionNamesWhatTheScanMakes");
    ScopedTestDirectory temp("sokoban-catalog-revision");
    writePbrFixture(temp.path());
    writeGlb(
        temp.path() / "models/sampled.glb",
        R"json({
  "asset":{"version":"2.0"},
  "images":[{"uri":"../maps/sampled-base.png"},{"uri":"../maps/sampled-orm.png"}],
  "samplers":[
    {"magFilter":9728,"minFilter":9986,"wrapS":33071,"wrapT":33648},
    {"magFilter":9729,"minFilter":9729}
  ],
  "textures":[{"source":0,"sampler":0},{"source":1,"sampler":1}],
  "materials":[
    {"pbrMetallicRoughness":{
      "baseColorTexture":{"index":0},
      "metallicRoughnessTexture":{"index":1,"texCoord":1}}},
    {"occlusionTexture":{"index":1,"strength":0.5}}
  ]
})json",
        {});
    std::string json(manifestJson);
    const std::size_t crate = json.find("{\"name\":\"Crate\"");
    CHECK(crate != std::string::npos);
    if (crate == std::string::npos) {
        return;
    }
    json.insert(
        crate,
        "{\"name\":\"Sampled\",\"path\":\"models/sampled.glb\"},\n    "
        "{\"name\":\"Plain\",\"path\":\"models/sampled.glb\","
        "\"material\":{\"mode\":\"none\"}},\n    ");
    const AssetManifest manifest = AssetManifest::parse(json);
    const RuntimeTextureCatalog catalog =
        collectRuntimeTextureCatalog(temp.path(), manifest);

    std::string text;
    const auto indexText = [](const std::optional<uint32_t>& index) {
        return index ? std::to_string(*index) : std::string("-");
    };
    for (const RuntimeTextureDefinition& texture : catalog.textures()) {
        text += textureSourceIdentityKey(texture.identity) + " [" +
            texture.label + "] " + (texture.manifestOwned ? "m" : "d") + '\n';
    }
    for (uint32_t index = 0; index < manifest.models().size(); ++index) {
        const RuntimeModelTextures& model = catalog.model(index);
        text += "model mode " +
            std::to_string(static_cast<uint32_t>(model.materialMode)) +
            " needs";
        for (const uint32_t required : model.requiredTextures) {
            text += ' ' + std::to_string(required);
        }
        for (const PrimitiveMaterialBinding& binding :
             model.primitiveMaterials) {
            text += " (" + std::to_string(binding.textureIndex) + ' ' +
                std::to_string(binding.flags) + ' ' +
                (binding.bindBaseColorTexture ? "b" : "-") + ' ' +
                indexText(binding.normalTextureIndex) + ' ' +
                indexText(binding.metallicRoughnessTextureIndex) + ' ' +
                indexText(binding.emissiveTextureIndex) + ' ' +
                indexText(binding.occlusionTextureIndex) + ')';
        }
        text += '\n';
    }
    const uint64_t digest = fnv1a(std::as_bytes(std::span(text)));
    const std::string message =
        "the same documents and manifest now make a different catalog, or "
        "the revision moved without this check. Change "
        "runtimeTextureCatalogRevision so that no launch reuses a catalog "
        "kept from before, then record the new revision and this digest "
        "here: " + std::to_string(digest) + "\n" + text;
    CHECK_MESSAGE(
        runtimeTextureCatalogRevision == "runtime-texture-catalog r1" &&
            digest == 3311639869426777095ULL,
        message.c_str());
}

// The real content, every document of it: the cache must give back exactly
// the catalog it was built from.
void testCatalogCacheReproducesTheProductionCatalog()
{
    TEST("catalogCacheReproducesTheProductionCatalog");
    const std::filesystem::path assets = SOKOBAN_TEST_ASSET_DIR;
    uint64_t digest = 0;
    const AssetManifest manifest =
        AssetManifest::loadFromFile(assets / "manifest.json", &digest);
    CHECK(digest != 0U);
    ScopedTestDirectory temp("sokoban-catalog-cache-production");
    const RuntimeTextureCatalogCache cache {
        .file = temp.path() / "catalog.bin",
        .manifestDigest = digest,
    };
    const RuntimeTextureCatalog plain =
        collectRuntimeTextureCatalog(assets, manifest);

    const CachedCollection cold = collectCached(assets, manifest, cache);
    CHECK(cold.report.outcome == CacheOutcome::NoFile);
    CHECK(cold.report.documents > 0U);
    CHECK(cold.report.unsettledDocuments == 0U);
    CHECK(cold.report.written);
    CHECK(cold.catalog == plain);

    const CachedCollection warm = collectCached(assets, manifest, cache);
    CHECK(warm.report.outcome == CacheOutcome::Reused);
    CHECK(warm.report.documents == cold.report.documents);
    CHECK(!warm.report.written);
    CHECK(warm.catalog == plain);
}

} // namespace

int main()
{
    testBuildsDeduplicatedPerModelCatalog();
    testEditorAppendedModelMatchesStartupPbrBindings();
    testAutoBindingsIncludeConstantOnlyMaterialSlots();
    testCollectsManyDocumentsInManifestOrder();
    testReconciliationRejectsDescriptorExhaustionWithoutMutation();
    testLoadsEverySupportedSourceForm();
    testPreparedTextureSelectsArtifactOrSourceFallback();
    testManifestTextureIdentityIsShared();
    testGrayscaleSplatSourceAndArtifactUseTheSameRgbaWeights();
    testCollectsProductionCatalog();
    testCatalogSnapshotRoundTrips();
    testCatalogSnapshotRejectsDamageAndOtherBuilds();
    testCatalogCacheReturnsTheKeptCatalog();
    testCatalogCacheNoticesWhatChanged();
    testCatalogCacheKeepsNothingBuiltFromFreshDocuments();
    testCatalogCacheIsDisposable();
    testCatalogRevisionNamesWhatTheScanMakes();
    testCatalogCacheReproducesTheProductionCatalog();

    if (failures == 0) {
        std::cout << "RuntimeTextureCatalogTests: " << checks
                  << " checks passed\n";
        return 0;
    }
    std::cerr << "RuntimeTextureCatalogTests: " << failures << " of "
              << checks << " checks failed\n";
    return 1;
}
