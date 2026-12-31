#include "engine/AssetManifest.hpp"
#include "engine/JsonValues.hpp"
#include "engine/TileTypes.hpp"
#include "engine/render/GroundSplatNames.hpp"
#include "engine/PuzzleId.hpp"

#include <charconv>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <fstream>
#include <numeric>
#include <initializer_list>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

namespace sokoban {
namespace {

using Json = nlohmann::json;

[[noreturn]] void fail(std::string_view context, const std::string& message)
{
    throw std::runtime_error(
        "asset manifest " + std::string(context) + ": " + message);
}

void requireObject(const Json& value, std::string_view context)
{
    if (!value.is_object()) {
        fail(context, "expected an object");
    }
}

void rejectUnknownProperties(
    const Json& object,
    std::initializer_list<std::string_view> allowed,
    std::string_view context)
{
    requireObject(object, context);
    for (const auto& [key, value] : object.items()) {
        (void)value;
        bool known = false;
        for (const std::string_view candidate : allowed) {
            if (key == candidate) {
                known = true;
                break;
            }
        }
        if (!known) {
            fail(context, "unknown property '" + key + "'");
        }
    }
}

const Json& requiredProperty(
    const Json& object,
    std::string_view key,
    std::string_view context)
{
    const auto it = object.find(std::string(key));
    if (it == object.end()) {
        fail(context, "missing required property '" + std::string(key) + "'");
    }
    return *it;
}

const Json& optionalArray(
    const Json& object,
    std::string_view key,
    std::string_view context)
{
    static const Json empty = Json::array();
    const auto it = object.find(std::string(key));
    if (it == object.end()) {
        return empty;
    }
    if (!it->is_array()) {
        fail(context, "property '" + std::string(key) + "' must be an array");
    }
    return *it;
}

std::string requiredString(
    const Json& object,
    std::string_view key,
    std::string_view context)
{
    const Json& value = requiredProperty(object, key, context);
    if (!value.is_string()) {
        fail(context, "property '" + std::string(key) + "' must be a string");
    }
    const std::string result = value.get<std::string>();
    if (result.empty()) {
        fail(context, "property '" + std::string(key) + "' must not be empty");
    }
    return result;
}

std::optional<std::string> optionalString(
    const Json& object,
    std::string_view key,
    std::string_view context)
{
    const auto it = object.find(std::string(key));
    if (it == object.end()) {
        return std::nullopt;
    }
    if (!it->is_string()) {
        fail(context, "property '" + std::string(key) + "' must be a string");
    }
    std::string result = it->get<std::string>();
    if (result.empty()) {
        fail(context, "property '" + std::string(key) + "' must not be empty");
    }
    return result;
}

bool optionalBool(
    const Json& object,
    std::string_view key,
    bool fallback,
    std::string_view context)
{
    const auto it = object.find(std::string(key));
    if (it == object.end()) {
        return fallback;
    }
    if (!it->is_boolean()) {
        fail(context, "property '" + std::string(key) + "' must be a boolean");
    }
    return it->get<bool>();
}

float optionalFloat(
    const Json& object,
    std::string_view key,
    float fallback,
    std::string_view context)
{
    const auto it = object.find(std::string(key));
    if (it == object.end()) {
        return fallback;
    }
    if (!it->is_number()) {
        fail(context, "property '" + std::string(key) + "' must be a number");
    }
    const float result = it->get<float>();
    if (!std::isfinite(result)) {
        fail(context, "property '" + std::string(key) + "' must be finite");
    }
    return result;
}

uint32_t optionalUint(
    const Json& object,
    std::string_view key,
    uint32_t fallback,
    std::string_view context)
{
    const auto it = object.find(std::string(key));
    if (it == object.end()) {
        return fallback;
    }
    const auto value = wholeNumber<uint32_t>(*it);
    if (!value) fail(context, "property '" + std::string(key) + "' must be a non-negative integer in range");
    return *value;
}

int requiredNonNegativeInt(
    const Json& object,
    std::string_view key,
    std::string_view context)
{
    const auto value = wholeNumber<int>(requiredProperty(object, key, context), 0);
    if (!value) fail(context, "property '" + std::string(key) + "' must be a non-negative integer in range");
    return *value;
}

std::optional<TileType> tileTypeByName(std::string_view name)
{
    return tileTypeFromName(name);
}

std::string indexedContext(std::string_view array, std::size_t index)
{
    return std::string(array) + "[" + std::to_string(index) + "]";
}

} // namespace

struct AssetManifestJsonParser {
static void parseTextures(const Json& root, AssetManifest& manifest)
{
    const Json& textures = optionalArray(root, "textures", "root");
    manifest.textures_.reserve(textures.size());
    for (std::size_t i = 0; i < textures.size(); ++i) {
        const std::string context = indexedContext("textures", i);
        const Json& texture = textures[i];
        rejectUnknownProperties(
            texture,
            { "name", "path", "tiling", "filter", "colorSpace", "splatWeights" },
            context);

        const std::string filter =
            optionalString(texture, "filter", context).value_or("nearest");
        const std::string colorSpace =
            optionalString(texture, "colorSpace", context).value_or("srgb");
        if (filter != "nearest" && filter != "linear") {
            fail(context, "property 'filter' must be 'nearest' or 'linear'");
        }
        if (colorSpace != "srgb" && colorSpace != "linear") {
            fail(context, "property 'colorSpace' must be 'srgb' or 'linear'");
        }

        manifest.textures_.push_back({
            requiredString(texture, "name", context),
            requiredString(texture, "path", context),
            optionalBool(texture, "tiling", false, context),
            filter == "linear" ? TextureFilter::Linear : TextureFilter::Nearest,
            colorSpace == "linear" ? TextureColorSpace::Linear
                                   : TextureColorSpace::Srgb,
            optionalBool(texture, "splatWeights", false, context),
        });
    }
}

static void parseModelMaterial(
    const Json& modelJson,
    AssetManifest::Model& model,
    std::string_view context)
{
    const auto materialIt = modelJson.find("material");
    if (materialIt == modelJson.end()) {
        return;
    }

    const std::string materialContext = std::string(context) + ".material";
    const Json& material = *materialIt;
    rejectUnknownProperties(material, { "mode", "texture", "slots" }, materialContext);
    const std::string mode = requiredString(material, "mode", materialContext);
    const bool hasTexture = material.contains("texture");
    const bool hasSlots = material.contains("slots");

    if (mode == "none") {
        if (hasTexture || hasSlots) {
            fail(materialContext, "mode 'none' does not accept texture or slots");
        }
        model.materialMode = ModelMaterialMode::Untextured;
    } else if (mode == "texture") {
        if (hasSlots) {
            fail(materialContext, "mode 'texture' does not accept slots");
        }
        model.materialMode = ModelMaterialMode::SingleTexture;
        model.materialTextureName = requiredString(material, "texture", materialContext);
    } else if (mode == "primitive-materials") {
        if (hasTexture) {
            fail(materialContext, "mode 'primitive-materials' does not accept texture");
        }
        const Json& slots = requiredProperty(material, "slots", materialContext);
        if (!slots.is_array() || slots.empty()) {
            fail(materialContext,
                "property 'slots' must be a non-empty array");
        }
        model.materialMode = ModelMaterialMode::PrimitiveMaterials;
        model.primitiveMaterials.reserve(slots.size());
        for (std::size_t i = 0; i < slots.size(); ++i) {
            const std::string slotContext =
                materialContext + ".slots[" + std::to_string(i) + "]";
            const Json& slot = slots[i];
            rejectUnknownProperties(slot, { "texture", "scrollV" }, slotContext);
            model.primitiveMaterials.push_back({
                .textureName = requiredString(slot, "texture", slotContext),
                .scrollV = optionalBool(slot, "scrollV", false, slotContext),
            });
        }
    } else {
        fail(materialContext,
            "mode must be 'none', 'texture', or 'primitive-materials'");
    }
}

static void parseModels(const Json& root, AssetManifest& manifest)
{
    const Json& models = optionalArray(root, "models", "root");
    manifest.models_.reserve(models.size());
    for (std::size_t i = 0; i < models.size(); ++i) {
        const std::string context = indexedContext("models", i);
        const Json& modelJson = models[i];
        rejectUnknownProperties(modelJson, {
            "name", "path", "geometry", "material", "preserveAspectRatio",
            "preserveSourceScale", "rotateHalfTurn", "attachments", "role",
        }, context);

        AssetManifest::Model model;
        model.name = requiredString(modelJson, "name", context);
        model.path = requiredString(modelJson, "path", context);
        const std::string geometry = optionalString(modelJson, "geometry", context).value_or("static");
        if (geometry == "static") {
            model.geometry = ModelGeometry::Static;
        } else if (geometry == "skinned") {
            model.geometry = ModelGeometry::Skinned;
        } else {
            fail(context, "geometry must be 'static' or 'skinned'");
        }

        model.preserveAspectRatio = optionalBool(
            modelJson, "preserveAspectRatio", false, context);
        model.preserveSourceScale = optionalBool(
            modelJson, "preserveSourceScale", false, context);
        model.rotateHalfTurn = optionalBool(
            modelJson, "rotateHalfTurn", false, context);
        const Json& attachments = optionalArray(modelJson, "attachments", context);
        model.attachments.reserve(attachments.size());
        for (std::size_t attachmentIndex = 0;
             attachmentIndex < attachments.size();
             ++attachmentIndex) {
            const std::string attachmentContext = context + ".attachments[" +
                std::to_string(attachmentIndex) + "]";
            const Json& attachment = attachments[attachmentIndex];
            rejectUnknownProperties(
                attachment,
                { "path", "node", "rotateHalfTurn" },
                attachmentContext);
            model.attachments.push_back({
                .path = requiredString(attachment, "path", attachmentContext),
                .node = requiredString(attachment, "node", attachmentContext),
                .rotateHalfTurn = optionalBool(
                    attachment, "rotateHalfTurn", false, attachmentContext),
            });
        }
        if (!model.attachments.empty() && model.geometry != ModelGeometry::Skinned) {
            fail(context, "attachments require geometry 'skinned'");
        }
        parseModelMaterial(modelJson, model, context);

        const std::optional<std::string> role = optionalString(modelJson, "role", context);
        if (role) {
            if (*role == "player") {
                model.playerRole = true;
            } else if (*role == "enemy") {
                model.enemyRole = true;
            } else {
                fail(context, "model role must be 'player' or 'enemy'");
            }
        }
        manifest.models_.push_back(std::move(model));
    }
}

static void parseAnimations(const Json& root, AssetManifest& manifest)
{
    const Json& animations = optionalArray(root, "animations", "root");
    manifest.animations_.reserve(animations.size());
    for (std::size_t i = 0; i < animations.size(); ++i) {
        const std::string context = indexedContext("animations", i);
        const Json& animationJson = animations[i];
        rejectUnknownProperties(animationJson, { "name", "path", "clip", "role" }, context);

        AssetManifest::Animation animation;
        animation.name = requiredString(animationJson, "name", context);
        animation.path = requiredString(animationJson, "path", context);
        animation.clip = optionalUint(animationJson, "clip", 0, context);
        animation.role = optionalString(animationJson, "role", context).value_or("");
        if (!animation.role.empty() &&
            animation.role != "player-idle" &&
            animation.role != "player-move" &&
            animation.role != "player-push" &&
            animation.role != "player-pull" &&
            animation.role != "player-death" &&
            animation.role != "player-dead-idle" &&
            animation.role != "enemy-attack") {
            fail(context,
                "role must be 'player-idle', 'player-move', 'player-push', "
                "'player-pull', "
                "'player-death', 'player-dead-idle', or 'enemy-attack'");
        }
        manifest.animations_.push_back(std::move(animation));
    }
}

static void parseTiles(const Json& root, AssetManifest& manifest)
{
    const Json& tiles = optionalArray(root, "tiles", "root");
    std::array<bool, tileTypeCount> configured {};
    for (std::size_t i = 0; i < tiles.size(); ++i) {
        const std::string context = indexedContext("tiles", i);
        const Json& tileJson = tiles[i];
        rejectUnknownProperties(tileJson, { "tile", "model", "scale" }, context);
        const std::string tileName = requiredString(tileJson, "tile", context);
        const std::optional<TileType> type = tileTypeByName(tileName);
        if (!type) {
            fail(context, "unknown tile type '" + tileName + "'");
        }
        const std::size_t index = static_cast<std::size_t>(*type);
        if (configured[index]) {
            fail(context, "duplicate tile type '" + tileName + "'");
        }
        configured[index] = true;

        AssetManifest::TileEntry entry;
        entry.tile = *type;
        entry.scale = optionalFloat(tileJson, "scale", 1.0f, context);
        entry.modelName = optionalString(tileJson, "model", context).value_or("");
        manifest.tileVisuals_[index].scale = entry.scale;
        manifest.tileModelNames_[index] = entry.modelName;
        manifest.tiles_.push_back(std::move(entry));
    }
}

static void parseSounds(const Json& root, AssetManifest& manifest)
{
    const Json& sounds = optionalArray(root, "sounds", "root");
    manifest.sounds_.reserve(sounds.size());
    for (std::size_t i = 0; i < sounds.size(); ++i) {
        const std::string context = indexedContext("sounds", i);
        const Json& soundJson = sounds[i];
        rejectUnknownProperties(soundJson, { "name", "files", "volume", "atmosphere" }, context);

        AssetManifest::SoundSet sound;
        sound.name = requiredString(soundJson, "name", context);
        sound.volume = optionalFloat(soundJson, "volume", 1.0f, context);
        if (sound.volume < 0.0f) {
            fail(context, "volume must not be negative");
        }
        if (const auto it = soundJson.find("atmosphere"); it != soundJson.end()) {
            const std::string atmosphereContext = context + ".atmosphere";
            rejectUnknownProperties(*it,
                { "source", "audibleDistanceTiles", "fullVolumeDistanceTiles", "falloffExponent" },
                atmosphereContext);
            AssetManifest::Atmosphere atmosphere;
            const std::string source = requiredString(*it, "source", atmosphereContext);
            if (source == "portal") {
                atmosphere.source = AssetManifest::AtmosphericSource::Portal;
            } else if (source == "conveyor") {
                atmosphere.source = AssetManifest::AtmosphericSource::Conveyor;
            } else {
                fail(atmosphereContext, "source must be 'portal' or 'conveyor'");
            }
            atmosphere.audibleDistanceTiles = optionalFloat(*it, "audibleDistanceTiles",
                atmosphere.audibleDistanceTiles, atmosphereContext);
            atmosphere.fullVolumeDistanceTiles = optionalFloat(*it, "fullVolumeDistanceTiles",
                atmosphere.fullVolumeDistanceTiles, atmosphereContext);
            atmosphere.falloffExponent = optionalFloat(*it, "falloffExponent",
                atmosphere.falloffExponent, atmosphereContext);
            if (atmosphere.fullVolumeDistanceTiles < 0.0f ||
                atmosphere.audibleDistanceTiles <= atmosphere.fullVolumeDistanceTiles) {
                fail(atmosphereContext,
                    "audibleDistanceTiles must exceed non-negative fullVolumeDistanceTiles");
            }
            if (atmosphere.falloffExponent <= 0.0f) {
                fail(atmosphereContext, "falloffExponent must be positive");
            }
            if (sound.name == "footsteps" || sound.name == "stone-drag" ||
                sound.name == "minecart-travel" || sound.name == "elevator-moving") {
                fail(atmosphereContext, "movement sound sets cannot also be atmospheric loops");
            }
            sound.atmosphere = atmosphere;
        }
        const Json& files = requiredProperty(soundJson, "files", context);
        if (!files.is_array()) {
            fail(context, "property 'files' must be an array");
        }
        for (std::size_t fileIndex = 0; fileIndex < files.size(); ++fileIndex) {
            if (!files[fileIndex].is_string() || files[fileIndex].get_ref<const std::string&>().empty()) {
                fail(context,
                    "files[" + std::to_string(fileIndex) + "] must be a non-empty string");
            }
            sound.files.push_back(files[fileIndex].get<std::string>());
        }
        manifest.sounds_.push_back(std::move(sound));
    }
}

static void parseMusic(const Json& root, AssetManifest& manifest, int format)
{
    const Json& music = optionalArray(root, "music", "root");
    manifest.music_.reserve(music.size());
    for (std::size_t i = 0; i < music.size(); ++i) {
        const std::string context = indexedContext("music", i);
        const Json& musicJson = music[i];
        rejectUnknownProperties(musicJson, { "puzzle", "character", "file", "volume" }, context);

        AssetManifest::MusicTrack track;
        if (musicJson.contains("character")) {
            if (musicJson.contains("puzzle")) {
                fail(context, "choose either 'puzzle' or 'character' for a music track");
            }
            const auto name = requiredString(musicJson, "character", context);
            // Format 1 used "druid" for the pulling hero.
            track.character = format == 1 && name == "druid"
                ? CharacterType::Thief : authoredCharacterTypeFromName(name);
            if (!track.character) {
                fail(context, "unknown character soundtrack");
            }
        } else {
            track.puzzle = requiredNonNegativeInt(musicJson, "puzzle", context);
        }
        track.file = requiredString(musicJson, "file", context);
        track.volume = optionalFloat(musicJson, "volume", 1.0f, context);
        if (track.volume < 0.0f) {
            fail(context, "volume must not be negative");
        }
        manifest.music_.push_back(std::move(track));
    }
}
};

AssetManifest AssetManifest::parse(std::string_view text)
{
    Json root;
    try {
        root = Json::parse(text);
    } catch (const Json::parse_error& error) {
        throw std::runtime_error(
            "asset manifest JSON parse error at byte " +
            std::to_string(error.byte) + ": " + error.what());
    }

    rejectUnknownProperties(root, {
        "format", "textures", "models", "animations", "tiles", "sounds", "music",
    }, "root");
    const int format = requiredNonNegativeInt(root, "format", "root");
    if (format != 1 && format != 2) {
        fail("root", "property 'format' must be 1 or 2");
    }

    AssetManifest manifest;
    AssetManifestJsonParser::parseTextures(root, manifest);
    AssetManifestJsonParser::parseModels(root, manifest);
    AssetManifestJsonParser::parseAnimations(root, manifest);
    AssetManifestJsonParser::parseTiles(root, manifest);
    AssetManifestJsonParser::parseSounds(root, manifest);
    AssetManifestJsonParser::parseMusic(root, manifest, format);
    manifest.validateAndResolve();
    return manifest;
}

AssetManifest AssetManifest::loadFromFile(
    const std::filesystem::path& file,
    uint64_t* digestOfText)
{
    std::ifstream stream(file, std::ios::binary);
    if (!stream) {
        throw std::runtime_error("cannot open asset manifest: " + file.string());
    }
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    const std::string text = buffer.str();
    if (digestOfText != nullptr) {
        *digestOfText = textDigest(text);
    }
    try {
        return parse(text);
    } catch (const std::exception& error) {
        throw std::runtime_error(file.string() + ": " + error.what());
    }
}

uint64_t AssetManifest::textDigest(std::string_view text)
{
    // FNV-1a, as the other content digests in the engine are.
    uint64_t digest = 14695981039346656037ULL;
    for (const char character : text) {
        digest ^= static_cast<unsigned char>(character);
        digest *= 1099511628211ULL;
    }
    return digest;
}

namespace {

template <typename Item>
auto nameAt(const std::vector<Item>& items)
{
    return [&items](uint32_t position) -> std::string_view { return items[position].name; };
}

template <typename Item>
std::optional<uint32_t> positionOf(
    const std::vector<Item>& items, const std::vector<uint32_t>& byName, std::string_view name)
{
    const auto found = std::ranges::lower_bound(byName, name, {}, nameAt(items));
    return found != byName.end() && items[*found].name == name
        ? std::optional { *found } : std::nullopt;
}

// Old drafts can draw a renamed decoration or mask every frame. Compare the
// new prefix and the original suffix separately, so no joined name is needed.
template <typename Item>
std::optional<uint32_t> renamedPosition(
    const std::vector<Item>& items, const std::vector<uint32_t>& byName,
    std::string_view prefix, std::string_view suffix)
{
    const auto parts = [&](uint32_t position) {
        const std::string_view full = items[position].name;
        const auto split = std::min(full.size(), prefix.size());
        return std::pair { full.substr(0, split), full.substr(split) };
    };
    const std::pair key { prefix, suffix };
    const auto found = std::ranges::lower_bound(byName, key, {}, parts);
    return found != byName.end() && parts(*found) == key
        ? std::optional { *found } : std::nullopt;
}

template <typename Item>
void appendNamed(std::vector<Item>& items, std::vector<uint32_t>& byName, Item item)
{
    const auto position = static_cast<uint32_t>(items.size());
    items.push_back(std::move(item));
    byName.insert(std::ranges::lower_bound(byName, items.back().name, {}, nameAt(items)), position);
}

// Sorts a list's positions by name. No two entries may share one.
template <typename Item>
std::vector<uint32_t> indexNames(const std::vector<Item>& items, const char* kind)
{
    std::vector<uint32_t> byName(items.size());
    std::iota(byName.begin(), byName.end(), 0U);
    std::ranges::sort(byName, {}, nameAt(items));
    const auto duplicate = std::ranges::adjacent_find(byName, {}, nameAt(items));
    if (duplicate != byName.end()) {
        throw std::runtime_error(
            std::string("asset manifest: duplicate ") + kind + " '" + items[*duplicate].name + "'");
    }
    return byName;
}

} // namespace

void AssetManifest::validateAndResolve()
{
    texturesByName_ = indexNames(textures_, "texture");
    modelsByName_ = indexNames(models_, "model");
    animationsByName_ = indexNames(animations_, "animation");
    static_cast<void>(indexNames(sounds_, "sound set"));

    for (Model& model : models_) {
        const auto resolveTexture = [&](std::string_view name) {
            if (const auto position = positionOf(textures_, texturesByName_, name)) {
                return *position;
            }
            throw std::runtime_error(
                "asset manifest: model '" + model.name +
                "' references unknown texture '" + std::string(name) + "'");
        };
        if (model.materialMode == ModelMaterialMode::SingleTexture) {
            model.textureIndex = resolveTexture(model.materialTextureName);
        } else if (model.materialMode == ModelMaterialMode::PrimitiveMaterials) {
            for (Model::PrimitiveMaterial& material : model.primitiveMaterials) {
                material.textureIndex = resolveTexture(material.textureName);
            }
            if (model.primitiveMaterials.empty()) {
                throw std::runtime_error(
                    "asset manifest: model '" + model.name +
                    "' has no primitive material mappings");
            }
        }
        if (model.playerRole) {
            if (!playerModel_.isCube()) {
                throw std::runtime_error("asset manifest: multiple models with role player");
            }
            if (model.geometry != ModelGeometry::Skinned) {
                throw std::runtime_error(
                    "asset manifest: player model '" + model.name + "' must be skinned");
            }
            playerModel_ = modelIdByName(model.name);
        }
        if (model.enemyRole) {
            if (!enemyModel_.isCube()) {
                throw std::runtime_error("asset manifest: multiple models with role enemy");
            }
            if (model.geometry != ModelGeometry::Skinned) {
                throw std::runtime_error(
                    "asset manifest: enemy model '" + model.name + "' must be skinned");
            }
            enemyModel_ = modelIdByName(model.name);
        }
    }

    for (const Animation& animation : animations_) {
        RenderAnimation* role = nullptr;
        if (animation.role == "player-idle") {
            role = &playerIdle_;
        } else if (animation.role == "player-move") {
            role = &playerMove_;
        } else if (animation.role == "player-push") {
            role = &playerPush_;
        } else if (animation.role == "player-pull") {
            role = &playerPull_;
        } else if (animation.role == "player-death") {
            role = &playerDeath_;
        } else if (animation.role == "player-dead-idle") {
            role = &playerDeadIdle_;
        } else if (animation.role == "enemy-attack") {
            role = &enemyAttack_;
        }
        if (role != nullptr) {
            if (!role->isNone()) {
                throw std::runtime_error(
                    "asset manifest: duplicate animation role '" + animation.role + "'");
            }
            *role = animationIdByName(animation.name);
        }
    }

    if (playerModel_.isCube()) {
        throw std::runtime_error("asset manifest: no model has role player");
    }
    if (playerIdle_.isNone() ||
        playerMove_.isNone() ||
        playerPush_.isNone() ||
        playerDeath_.isNone() ||
        playerDeadIdle_.isNone()) {
        throw std::runtime_error(
            "asset manifest: animations with roles player-idle, player-move, "
            "player-push, player-death, and player-dead-idle are all required");
    }
    if (enemyModel_.isCube() != enemyAttack_.isNone()) {
        throw std::runtime_error(
            "asset manifest: enemy model and enemy-attack animation roles must be declared together");
    }

    for (std::size_t i = 0; i < tileModelNames_.size(); ++i) {
        if (tileModelNames_[i].empty()) {
            continue;
        }
        try {
            tileVisuals_[i].model = modelIdByName(tileModelNames_[i]);
        } catch (const std::exception&) {
            throw std::runtime_error(
                "asset manifest: tile '" +
                std::string(tileTypeName(static_cast<TileType>(i))) +
                "' references unknown model '" + tileModelNames_[i] + "'");
        }
    }

    for (const MusicTrack& track : music_) {
        std::size_t count = 0;
        for (const MusicTrack& other : music_) {
            const bool same = track.character ? other.character == track.character
                : !other.character && other.puzzle == track.puzzle;
            count += same ? 1 : 0;
        }
        if (count > 1) {
            throw std::runtime_error(
                "asset manifest: multiple music entries for " +
                (track.character ? "character " + std::string(characterTypeName(*track.character))
                                 : "puzzle " + std::to_string(track.puzzle)));
        }
    }
}

RenderModel AssetManifest::modelIdByName(std::string_view name) const
{
    if (const auto model = findModelIdByName(name)) return *model;
    throw std::runtime_error("asset manifest: unknown model '" + std::string(name) + "'");
}

RenderAnimation AssetManifest::findAnimationIdByName(std::string_view name) const
{
    const auto position = positionOf(animations_, animationsByName_, name);
    return position ? RenderAnimation { *position + 1 } : noAnimation;
}

RenderAnimation AssetManifest::animationIdByName(std::string_view name) const
{
    RenderAnimation animation = findAnimationIdByName(name);
    if (animation.isNone() && (name == "DruidPull" || name == "ThiefPull")) {
        // Catalogs can be authored separately from the manifest that names the clip.
        animation = findAnimationIdByName(name == "DruidPull" ? "ThiefPull" : "DruidPull");
    }
    if (animation.isNone()) {
        throw std::runtime_error("asset manifest: unknown animation '" + std::string(name) + "'");
    }
    return animation;
}

const AssetManifest::Model& AssetManifest::model(RenderModel id) const
{
    if (id.isCube() || id.index() >= models_.size()) {
        throw std::out_of_range("asset manifest: invalid model id");
    }
    return models_[id.index()];
}

const AssetManifest::Animation& AssetManifest::animation(RenderAnimation id) const
{
    if (id.isNone() || id.index() >= animations_.size()) {
        throw std::out_of_range("asset manifest: invalid animation id");
    }
    return animations_[id.index()];
}

const AssetManifest::TileVisual& AssetManifest::tileVisual(TileType type) const
{
    return tileVisuals_[static_cast<std::size_t>(type)];
}

RenderModel AssetManifest::characterModel(CharacterType character) const
{
    if (character == CharacterType::Rogue) return playerModel_;
    return modelIdByName(characterDefinition(character).displayName);
}

RenderTexture AssetManifest::addTexture(Texture texture)
{
    if (texture.name.empty() || texture.path.empty()) {
        return noTexture;
    }
    if (!findTextureIdByName(texture.name).isNone()) {
        return noTexture;
    }
    appendNamed(textures_, texturesByName_, std::move(texture));
    return RenderTexture { static_cast<uint32_t>(textures_.size()) };
}

RenderModel AssetManifest::addModel(Model model)
{
    if (model.name.empty() || model.path.empty() || model.playerRole || model.enemyRole ||
        model.geometry != ModelGeometry::Static || positionOf(models_, modelsByName_, model.name)) {
        return cubeModel;
    }
    if (model.materialMode == ModelMaterialMode::SingleTexture) {
        const RenderTexture texture =
            findTextureIdByName(model.materialTextureName);
        if (texture.isNone()) {
            return cubeModel;
        }
        model.textureIndex = static_cast<uint32_t>(texture.index());
    } else if (model.materialMode == ModelMaterialMode::PrimitiveMaterials) {
        for (Model::PrimitiveMaterial& material : model.primitiveMaterials) {
            const RenderTexture texture = findTextureIdByName(material.textureName);
            if (texture.isNone()) {
                return cubeModel;
            }
            material.textureIndex = static_cast<uint32_t>(texture.index());
        }
        if (model.primitiveMaterials.empty()) {
            return cubeModel;
        }
    }
    appendNamed(models_, modelsByName_, std::move(model));
    return RenderModel { static_cast<uint32_t>(models_.size()) };
}

RenderTexture AssetManifest::textureIdByName(std::string_view name) const
{
    const RenderTexture found = findTextureIdByName(name);
    if (found.isNone()) {
        throw std::runtime_error(
            "asset manifest: unknown texture '" + std::string(name) + "'");
    }
    return found;
}

std::optional<RenderModel> AssetManifest::findModelIdByName(std::string_view name) const
{
    if (const auto position = positionOf(models_, modelsByName_, name)) {
        return RenderModel { *position + 1 };
    }
    // Older decorations and asset manifests use the previous selector model names.
    constexpr std::string_view oldPrefix = "ScreenSelector";
    constexpr std::string_view newPrefix = "PuzzleSelector";
    std::optional<uint32_t> alias;
    if (name.starts_with(oldPrefix))
        alias = renamedPosition(models_, modelsByName_, newPrefix, name.substr(oldPrefix.size()));
    else if (name.starts_with(newPrefix))
        alias = renamedPosition(models_, modelsByName_, oldPrefix, name.substr(newPrefix.size()));
    if (alias) return RenderModel { *alias + 1 };
    return std::nullopt;
}

RenderTexture AssetManifest::findTextureIdByName(std::string_view name) const
{
    if (const auto position = positionOf(textures_, texturesByName_, name)) {
        return RenderTexture { *position + 1 };
    }
    // Drafts made before flat puzzle IDs can still name the old numbered mask.
    if (name.starts_with(groundSplatMapTextureName)) {
        const char* first = name.data() + groundSplatMapTextureName.size();
        const char* end = name.data() + name.size();
        int group = 0;
        const auto groupResult = std::from_chars(first, end, group);
        if (groupResult.ec == std::errc{} && group >= 0 && groupResult.ptr != end && *groupResult.ptr == '_') {
            int index = 0;
            const auto indexResult = std::from_chars(groupResult.ptr + 1, end, index);
            if (indexResult.ec == std::errc{} && index >= 0 &&
                (indexResult.ptr == end || *indexResult.ptr == '_')) {
                if (const auto puzzle = tryLegacyPuzzleId(group, index)) {
                    char prefix[64] {};
                    std::snprintf(prefix, sizeof(prefix), "GroundSplatMapPuzzle%d", puzzle->value);
                    if (const auto alias = renamedPosition(textures_, texturesByName_, prefix,
                            std::string_view(indexResult.ptr, end))) {
                        return RenderTexture { *alias + 1 };
                    }
                }
            }
        }
    }
    return noTexture;
}

const std::vector<std::string>& AssetManifest::soundSet(std::string_view name) const
{
    static const std::vector<std::string> empty;
    for (const SoundSet& set : sounds_) {
        if (set.name == name) {
            return set.files;
        }
    }
    return empty;
}

float AssetManifest::soundSetVolume(std::string_view name) const
{
    for (const SoundSet& set : sounds_) {
        if (set.name == name) {
            return set.volume;
        }
    }
    return 1.0f;
}

const std::string* AssetManifest::musicForPuzzle(int puzzle) const
{
    const MusicTrack* track = musicTrackFor(puzzle);
    return track ? &track->file : nullptr;
}

const AssetManifest::MusicTrack* AssetManifest::musicTrackFor(
    int puzzle, std::optional<CharacterType> activeCharacter) const
{
    if (activeCharacter) {
        for (const MusicTrack& track : music_) {
            if (track.character == activeCharacter) {
                return &track;
            }
        }
    }
    for (const MusicTrack& track : music_) {
        if (!track.character && track.puzzle == puzzle) {
            return &track;
        }
    }
    return nullptr;
}

TextureSourceIdentity manifestTextureSourceIdentity(
    const AssetManifest::Texture& texture,
    const std::filesystem::path& sourcePath)
{
    const bool splatWeights = texture.splatWeights || texture.name.starts_with("GroundSplatMap");
    return {
        .source = ExternalTextureSource { sourcePath.lexically_normal() },
        .interpretation = {
            .colorSpace = splatWeights ? TextureColorSpace::Linear : texture.colorSpace,
            .wrapU = texture.tiling && !splatWeights
                ? TextureAddressMode::Repeat
                : TextureAddressMode::ClampToEdge,
            .wrapV = texture.tiling && !splatWeights
                ? TextureAddressMode::Repeat
                : TextureAddressMode::ClampToEdge,
            .magFilter = splatWeights || texture.filter == TextureFilter::Linear
                ? TextureMagnificationFilter::Linear
                : TextureMagnificationFilter::Nearest,
            .minFilter = splatWeights || texture.filter == TextureFilter::Linear
                ? TextureMinificationFilter::LinearMipmapLinear
                : TextureMinificationFilter::Nearest,
            .splatWeights = splatWeights,
        },
    };
}

bool AssetManifest::adoptLiveFields(const AssetManifest& updated)
{
    // Put this manifest's live values into a copy of the update; what is
    // left over is structural and must match exactly.
    AssetManifest structural = updated;
    for (std::size_t index = 0; index < tileVisuals_.size(); ++index) {
        structural.tileVisuals_[index].scale = tileVisuals_[index].scale;
    }
    if (structural.tiles_.size() == tiles_.size()) {
        for (std::size_t index = 0; index < tiles_.size(); ++index) {
            structural.tiles_[index].scale = tiles_[index].scale;
        }
    }
    if (structural.sounds_.size() == sounds_.size()) {
        for (std::size_t index = 0; index < sounds_.size(); ++index) {
            structural.sounds_[index].volume = sounds_[index].volume;
            structural.sounds_[index].atmosphere = sounds_[index].atmosphere;
        }
    }
    if (structural.music_.size() == music_.size()) {
        for (std::size_t index = 0; index < music_.size(); ++index) {
            structural.music_[index].volume = music_[index].volume;
        }
    }
    if (!(structural == *this)) {
        return false;
    }
    *this = updated;
    return true;
}

} // namespace sokoban
