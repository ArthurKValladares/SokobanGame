#include "engine/PlayerProfile.hpp"

#include "engine/AnimationUse.hpp"
#include "engine/GameStateJson.hpp"
#include "engine/GraphicsPresets.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <new>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

// Serialization and versioned parsing for PlayerProfile. The model lives in
// PlayerProfile.cpp, and the parts of a GameState are in GameStateJson.hpp.
//
// Save-slot files carry only progress and the shared settings.json
// carries only settings (ProfileSections selects the shape at serialize
// time); pre-split combined files simply contain both.
//
// JsonFields.hpp explains the `fields` functions: each describes a structure
// for reading and for writing, in the order it is written in. They are not in
// an unnamed namespace because they are found through their arguments.

namespace sokoban {

using ProfileJson = nlohmann::json;

// ---- Values with names -----------------------------------------------------

template <>
struct JsonForm<SaveJson, EntityKind> {
    // In the order of EntityKind.
    static constexpr std::array<std::string_view, 5> names { "player", "movable", "enemy", "elevator",
        "minecart" };
    static std::string_view to(EntityKind kind) { return names[static_cast<std::size_t>(kind)]; }
    static std::optional<EntityKind> from(std::string_view name)
    {
        const auto found = std::ranges::find(names, name);
        if (found == names.end()) return std::nullopt;
        return static_cast<EntityKind>(found - names.begin());
    }
};

template <>
struct JsonForm<SaveJson, AnimationUse> {
    static std::string_view to(AnimationUse use) { return animationUseId(use); }
    static std::optional<AnimationUse> from(std::string_view id)
    {
        const auto definitions = animationUseDefinitions();
        const auto* found = findIn(definitions, id, &AnimationUseDefinition::id);
        return found ? std::optional(found->use) : std::nullopt;
    }
};

template <>
struct JsonForm<SaveJson, BeamColor> {
    static std::string_view to(BeamColor color) { return beamColorName(color); }
    static auto from(std::string_view name) { return beamColorFromName(name); }
};

template <>
struct JsonForm<SaveJson, PuzzleId> {
    static int to(PuzzleId puzzle) { return puzzle.value; }
    static std::optional<PuzzleId> from(int value)
    {
        return value >= 0 ? std::optional(PuzzleId { value }) : std::nullopt;
    }
};

template <>
struct JsonForm<SaveJson, PlayerProfile::WorldContext> {
    using Context = PlayerProfile::WorldContext;
    static std::string_view to(Context context) { return context == Context::Puzzle ? "puzzle" : "overworld"; }
    static std::optional<Context> from(std::string_view name)
    {
        for (const Context context : { Context::Overworld, Context::Puzzle }) {
            if (to(context) == name) return context;
        }
        return std::nullopt;
    }
};

template <>
struct JsonForm<SaveJson, KeyModifier> {
    static constexpr std::array all { keyModifierCtrl, keyModifierShift, keyModifierAlt };
    static std::string_view to(KeyModifier modifier) { return keyModifierName(modifier); }
    static std::optional<KeyModifier> from(std::string_view name)
    {
        const auto found = std::ranges::find(all, name, keyModifierName);
        return found != all.end() ? std::optional(*found) : std::nullopt;
    }
};

template <>
struct JsonForm<SaveJson, AxisDirection> {
    static std::string_view to(AxisDirection direction) { return axisDirectionName(direction); }
    static std::optional<AxisDirection> from(std::string_view name)
    {
        for (const AxisDirection direction : { AxisDirection::Negative, AxisDirection::Positive }) {
            if (to(direction) == name) return direction;
        }
        return std::nullopt;
    }
};

template <>
struct JsonForm<SaveJson, GraphicsQuality> {
    static std::string_view to(GraphicsQuality quality) { return graphicsQualityName(quality); }
    static auto from(std::string_view name) { return graphicsQualityFromName(name); }
};

// ---- Undo history ----------------------------------------------------------

template <class Archive>
void fields(Archive& json, Field<Archive, Vec3>& vector)
{
    json("x", vector.x);
    json("y", vector.y);
    json("z", vector.z);
}

template <class Archive>
void fields(Archive& json, Field<Archive, EntityTarget>& target)
{
    json("kind", target.kind);
    json("id", target.id);
    json.check(target.id != invalidEntityId, "'id' cannot be 0");
}

template <class Archive>
void fields(Archive& json, Field<Archive, ActionMotionTrack>& motion)
{
    json("target", motion.target);
    json("from", motion.from);
    json("to", motion.to);
    json("startSeconds", motion.startSeconds);
    json("durationSeconds", motion.durationSeconds);
    json.optional("arcHeight", motion.arcHeight);
    json.optional("teleport", motion.teleport);
    json.optional("teleportBeam", motion.teleportBeam);
    json.optional("swap", motion.swap);
    json.check(motion.arcHeight >= 0.0f, "'arcHeight' cannot be negative");
    json.check(motion.teleport || !motion.teleportBeam, "'teleportBeam' needs a teleport");
}

template <class Archive>
void fields(Archive& json, Field<Archive, ActionAnimationSegment>& segment)
{
    json("use", segment.use);
    json("completionUse", segment.completionUse);
    json("fallbackUse", segment.fallbackUse);
    json("startSeconds", segment.startSeconds);
    json("durationSeconds", segment.durationSeconds);
    json("clipStartSeconds", segment.clipStartSeconds);
    json.optional("clipSpeedup", segment.clipSpeedup);
    json("loops", segment.loops);
    json.check(segment.clipStartSeconds >= 0.0f, "'clipStartSeconds' cannot be negative");
    json.check(segment.clipSpeedup >= 0.0f, "'clipSpeedup' cannot be negative");
}

template <class Archive>
void fields(Archive& json, Field<Archive, ActionAnimationTrack>& track)
{
    json("target", track.target);
    json("initialUse", track.initialUse);
    json("initialClipTimeSeconds", track.initialClipTimeSeconds);
    json("segments", track.segments);
    json.check(track.initialClipTimeSeconds >= 0.0f, "'initialClipTimeSeconds' cannot be negative");
}

template <class Archive>
void fields(Archive& json, Field<Archive, ActionControlTrack>& control)
{
    json("cell", control.cell);
    json("from", control.from);
    json("to", control.to);
    json("startSeconds", control.startSeconds);
    json("durationSeconds", control.durationSeconds);
    json.check(std::min(control.from, control.to) >= 0.0f && std::max(control.from, control.to) <= 1.0f,
        "'from' and 'to' have to be from 0 to 1");
}

template <class Archive>
void fields(Archive& json, Field<Archive, ActionOverturnTrack>& track)
{
    json("target", track.target);
    json("x", track.axes[0]);
    json("y", track.axes[1]);
    json("z", track.axes[2]);
    json("startSeconds", track.startSeconds);
}

template <class Archive>
void fields(Archive& json, Field<Archive, ActionPresentationTimeline>& timeline)
{
    json("durationSeconds", timeline.durationSeconds);
    json("motions", timeline.motions);
    json("animations", timeline.animations);
    json("controls", timeline.controls);
    json.optional("overturned", timeline.overturned);
    json.check(timeline.durationSeconds >= 0.0f, "'durationSeconds' cannot be negative");
    const auto checkInside = [&](const auto& tracks) {
        for (const auto& track : tracks) {
            json.check(track.startSeconds >= 0.0f && track.durationSeconds >= 0.0f &&
                    track.startSeconds + track.durationSeconds <= timeline.durationSeconds + 0.0001f,
                "has a track outside its duration");
        }
    };
    checkInside(timeline.motions);
    checkInside(timeline.controls);
    for (const ActionOverturnTrack& track : timeline.overturned) {
        json.check(track.startSeconds >= 0.0f && track.startSeconds <= timeline.durationSeconds + 0.0001f,
            "has a track outside its duration");
    }
    for (const ActionAnimationTrack& track : timeline.animations) checkInside(track.segments);
}

// What only a state that is played on has to fulfil.
void checkPlayable(auto& json, const GameState& state)
{
    json.check(!state.players.empty(), "needs a player");
    std::vector<EntityId> carried;
    const auto add = [&](const std::vector<EntityId>& gems) {
        carried.insert(carried.end(), gems.begin(), gems.end());
    };
    for (const GameState::Player& player : state.players) {
        if (!player.carriedGems.empty()) add(player.carriedGems);
    }
    for (const GameState::Movable& movable : state.movables) {
        if (movable.crystalOrigin && !movable.crystalOrigin->carriedGems.empty()) {
            add(movable.crystalOrigin->carriedGems);
        }
    }
    json.check(allDifferent(carried) && std::ranges::all_of(carried, [&](EntityId id) {
        const GameState::Movable* gem = findIn(state.movables, id, &GameState::Movable::id);
        return gem && gem->type == TileType::Gem && gem->dead && !gem->fallen && !gem->sliding;
    }), "carried gems need unique identities of hidden gems");
}

// Where the action started is not written: the one before it ended there.
template <class Archive>
void fields(Archive& json, Field<Archive, GameplaySession::Action>& action)
{
    json("after", action.after);
    json("playerPushing", action.playerPushing);
    json("playerPulling", action.playerPulling);
    json.optional("playerRunning", action.playerRunning);
    json.optional("rotatedEmitters", action.rotatedEmitters);
    json("moveCountBefore", action.playerMoveCountBefore);
    json("moveCountAfter", action.playerMoveCountAfter);
    json("presentation", action.presentation);
    json.check(action.playerMoveCountBefore >= 0 && action.playerMoveCountAfter >= 0,
        "a move count cannot be negative");
    checkPlayable(json, action.after);
}

template <class Archive>
void fields(Archive& json, Field<Archive, GameplaySession::Snapshot>& snapshot)
{
    json("state", snapshot.state);
    if constexpr (Archive::reading) {
        std::optional<GameState> before;
        json("undoBaseState", before);
        json("undoStack", snapshot.undoStack);
        json.check(before.has_value() != snapshot.undoStack.empty(),
            "'undoBaseState' has to be null exactly when 'undoStack' is empty");
        const GameState* previous = before ? &*before : nullptr;
        for (GameplaySession::Action& action : snapshot.undoStack) {
            action.before = *previous;
            previous = &action.after;
        }
    } else {
        json("undoBaseState", snapshot.undoStack.empty() ? nullptr : &snapshot.undoStack.front().before);
        json("undoStack", snapshot.undoStack);
    }
    json("playerMoveCount", snapshot.playerMoveCount);
    json("automaticMotionPaused", snapshot.automaticMotionPaused);
    json("activeHeroController", snapshot.activeHeroController);
    json.check(snapshot.playerMoveCount >= 0, "'playerMoveCount' cannot be negative");
    if (!snapshot.undoStack.empty()) checkPlayable(json, snapshot.undoStack.front().before);
    checkPlayable(json, snapshot.state);
}

// ---- Progress --------------------------------------------------------------

template <class Archive>
void fields(Archive& json, Field<Archive, PlayerProfile::PuzzleProgress>& record)
{
    json("puzzle", record.puzzle);
    json("completed", record.completed);
    json.optional("bestMoves", record.bestMoves);
    json.optional("bestTimeSeconds", record.bestTimeSeconds);
    json.check(record.bestMoves.value_or(0) >= 0 && record.bestTimeSeconds.value_or(0.0) >= 0.0,
        "a best result cannot be negative");
    json.check(record.completed || (!record.bestMoves && !record.bestTimeSeconds),
        "only a completed puzzle has best results");
}

template <class Archive>
void fields(Archive& json, Field<Archive, PlayerProfile::ActivePuzzle>& checkpoint)
{
    json("puzzle", checkpoint.puzzle);
    json("elapsedSeconds", checkpoint.elapsedSeconds);
    json("session", checkpoint.session);
    json.check(checkpoint.elapsedSeconds >= 0.0, "'elapsedSeconds' cannot be negative");
}

template <class Archive>
void fields(Archive& json, Field<Archive, PlayerProfile::OverworldCheckpoint>& checkpoint)
{
    json("topologyFingerprint", checkpoint.topologyFingerprint);
    json("activeScreen", checkpoint.activeScreen);
    json("session", checkpoint.session);
    json.check(checkpoint.activeScreen != 0, "'activeScreen' cannot be 0");
}

template <class Archive>
void fields(Archive& json, Field<Archive, PlayerProfile::OverworldDiscovery>& discovery)
{
    json("topologyFingerprint", discovery.topologyFingerprint);
    json("screens", discovery.screens);
    json.check(!contains(discovery.screens, 0U) && allDifferent(discovery.screens),
        "'screens' has to name different screens");
}

namespace {

// The checkpoints are given apart from the profile, because a copy of one can
// hold a long undo history.
template <class Archive>
void progressFields(Archive& json, Field<Archive, PlayerProfile>& profile,
    auto& activePuzzle, auto& overworldCheckpoint)
{
    json("currentPuzzle", profile.currentPuzzle);
    json("puzzles", profile.puzzles);
    json("activePuzzle", activePuzzle);
    json("overworldCheckpoint", overworldCheckpoint);
    json("overworldDiscovery", profile.overworldDiscovery);
    json("worldContext", profile.worldContext);
    for (std::size_t i = 1; i < profile.puzzles.size(); ++i) {
        const auto earlier = std::span(profile.puzzles).first(i);
        json.check(!contains(earlier, profile.puzzles[i].puzzle, &PlayerProfile::PuzzleProgress::puzzle),
            "'puzzles' names a puzzle twice");
    }
    json.check(!activePuzzle || activePuzzle->puzzle == profile.currentPuzzle,
        "'activePuzzle' has to be of the current puzzle");
    json.check((profile.worldContext == PlayerProfile::WorldContext::Puzzle) == static_cast<bool>(activePuzzle),
        "'activePuzzle' is there exactly when 'worldContext' is a puzzle");
}

} // namespace

// ---- Settings --------------------------------------------------------------

template <class Archive>
void fields(Archive& json, Field<Archive, UserSettings::Gameplay>& gameplay)
{
    json("simulationSpeed", gameplay.simulationSpeed);
}

template <class Archive>
void fields(Archive& json, Field<Archive, UserSettings::Audio>& audio)
{
    json("masterVolume", audio.masterVolume);
    json("musicVolume", audio.musicVolume);
    json("soundVolume", audio.soundVolume);
}

template <class Archive>
void fields(Archive& json, Field<Archive, UserSettings::Video>& video)
{
    json("fullscreen", video.fullscreen);
    json("vsync", video.vsync);
    json("allowTearing", video.allowTearing);
    json("frameRateLimit", video.frameRateLimit);
    json("antiAliasingSamples", video.antiAliasingSamples);
    json("renderScalePercent", video.renderScalePercent);
    json("customRenderScale", video.customRenderScale);
    json("customRenderScalePercent", video.customRenderScalePercent);
    if (json.has("uiScalePercent")) json("uiScalePercent", video.uiScalePercent);
    if (json.has("makerUiScalePercent")) {
        json("makerUiScalePercent", video.makerUiScalePercent);
    } else if constexpr (Archive::reading) {
        // Before format 44, Maker shared the player's saved UI scale. Keep
        // that size on upgrade, then save both preferences independently.
        if (json.has("uiScalePercent")) video.makerUiScalePercent = video.uiScalePercent;
    }
    json("ambientOcclusion", video.ambientOcclusion);
    json("ambientOcclusionStrength", video.ambientOcclusionStrength);
    json("exposureEv", video.exposureEv);
    json("windowWidth", video.windowWidth);
    json("windowHeight", video.windowHeight);
    json("windowMaximized", video.windowMaximized);
    if (json.has("automaticGraphics")) {
        json("shadowQuality", video.shadowQuality);
        json("weatherQuality", video.weatherQuality);
        json("fogQuality", video.fogQuality);
        json("waterReflections", video.waterReflections);
        json("bloom", video.bloom);
        json("backgroundIslands", video.backgroundIslands);
        json("powerSaving", video.powerSaving);
        json("automaticGraphics", video.automaticGraphics);
    } else if constexpr (Archive::reading) {
        // Before format 46 nothing chose the graphics for the player. Settings
        // that are still the defaults were not chosen by the player either.
        video.automaticGraphics = sameGraphics(video, UserSettings::Video {});
    }
    for (const int number : { video.frameRateLimit, video.antiAliasingSamples, video.renderScalePercent,
             video.customRenderScalePercent, video.uiScalePercent, video.makerUiScalePercent,
             video.windowWidth, video.windowHeight }) {
        json.check(number >= 0, "has a negative number");
    }
}

template <class Archive>
void fields(Archive& json, Field<Archive, UserSettings::Locale>& locale)
{
    // Absent means "follow the system".
    json.optional("language", locale.language);
}

template <class Archive>
void fields(Archive& json, Field<Archive, InputBinding>& binding)
{
    // In the order of the variant.
    constexpr std::array<std::string_view, 3> types { "keyboard", "gamepadButton", "gamepadAxis" };
    static_assert(types.size() == std::variant_size_v<InputBinding>);
    if constexpr (Archive::reading) {
        std::string type;
        json("type", type);
        if (type == types[0]) binding = KeyboardBinding {};
        else if (type == types[1]) binding = GamepadButtonBinding {};
        else if (type == types[2]) binding = GamepadAxisBinding {};
        else json.check(false, "'type' cannot be '" + type + "'");
    } else {
        json("type", types[binding.index()]);
    }
    if (auto* key = std::get_if<KeyboardBinding>(&binding)) {
        json("control", key->scancode);
        json.check(!key->scancode.empty(), "'control' cannot be empty");
        json.check((key->modifiers & ~keyModifierAll) == 0U, "has an unknown key modifier");
        std::vector<KeyModifier> modifiers;
        for (const KeyModifier modifier : JsonForm<SaveJson, KeyModifier>::all) {
            if ((key->modifiers & modifier) != 0U) modifiers.push_back(modifier);
        }
        json.optional("modifiers", modifiers);
        if constexpr (Archive::reading) {
            json.check(!json.has("modifiers") || !modifiers.empty(), "'modifiers' cannot be empty");
            json.check(allDifferent(modifiers), "'modifiers' names one twice");
            for (const KeyModifier modifier : modifiers) {
                key->modifiers = static_cast<uint8_t>(key->modifiers | modifier);
            }
        }
    } else if (auto* button = std::get_if<GamepadButtonBinding>(&binding)) {
        json("control", button->button);
        json.check(isKnownGamepadButtonName(button->button), "'control' is not a gamepad button");
    } else if (auto* axis = std::get_if<GamepadAxisBinding>(&binding)) {
        json("control", axis->axis);
        json("direction", axis->direction);
        json("threshold", axis->threshold);
        json.check(isKnownGamepadAxisName(axis->axis), "'control' is not a gamepad axis");
        json.check(axis->threshold >= 0.1f && axis->threshold <= 1.0f, "'threshold' has to be from 0.1 to 1");
    }
}

template <class Archive>
void fields(Archive& json, Field<Archive, InputBindings>& bindings)
{
    for (std::size_t i = 0; i < inputActionCount; ++i) {
        const auto action = static_cast<InputAction>(i);
        auto& list = bindings.forAction(action);
        json(inputActionName(action), list);
        json.check(!list.empty(), "every action needs a binding");
        json.check(allDifferent(list), "an action has the same binding twice");
    }
    if constexpr (Archive::reading) {
        json.check(restoreMenuBindings(bindings), "has no unused control left for the menus");
    }
}

template <class Archive>
void fields(Archive& json, Field<Archive, UserSettings>& settings)
{
    json("gameplay", settings.gameplay);
    json("audio", settings.audio);
    json("video", settings.video);
    json("input", settings.input);
    // Added in format 43. A format 42 document has none, and the language
    // then follows the system.
    if (json.has("locale")) json("locale", settings.locale);
}

namespace {

// ---- Older formats ---------------------------------------------------------

void rename(ProfileJson& object, const char* from, const char* to)
{
    ProfileJson value = std::move(object.at(from));
    object.erase(from);
    if (!object.emplace(to, std::move(value)).second) {
        throw std::runtime_error("has both '" + std::string(from) + "' and '" + to + "'");
    }
}

// Puzzles were numbered by their level and the screen in it.
void migratePuzzleId(ProfileJson& object, const char* level, const char* screen, const char* puzzle)
{
    const auto number = [&](const char* key) {
        const auto value = wholeNumber<int>(object.at(key), 0);
        if (!value) throw std::runtime_error("'" + std::string(key) + "' has to be a whole number");
        return *value;
    };
    const PuzzleId id = legacyPuzzleId(number(level), number(screen));
    object.erase(level);
    object.erase(screen);
    object[puzzle] = id.value;
}

// Convert only the identities in a format-41 document. The undo history may
// be large, so the checkpoint is moved rather than copied.
void migrateFormat41(ProfileJson& root)
{
    if (root.contains("progress")) {
        ProfileJson& progress = root.at("progress");
        migratePuzzleId(progress, "currentLevel", "currentScreen", "currentPuzzle");
        rename(progress, "screens", "puzzles");
        for (ProfileJson& record : progress.at("puzzles")) {
            migratePuzzleId(record, "level", "screen", "puzzle");
        }
        rename(progress, "activeScreen", "activePuzzle");
        if (ProfileJson& active = progress.at("activePuzzle"); !active.is_null()) {
            migratePuzzleId(active, "level", "screen", "puzzle");
            rename(active, "levelElapsedSeconds", "elapsedSeconds");
        }
    }
    if (root.contains("settings")) {
        ProfileJson& input = root.at("settings").at("input");
        if (input.contains("previewScreen")) rename(input, "previewScreen", "previewPuzzle");
    }
}

constexpr JsonPlace documentPlace { .name = "player profile" };

// Format 45 added the keys of the ground paint brush. An older document has
// none, and every action needs a binding, so it is given the default ones.
void addBrushBindings(ProfileJson& root)
{
    if (!root.contains("settings")) return;
    ProfileJson& input = root.at("settings").at("input");
    const ProfileJson defaults = ProfileJson::parse(PlayerProfile {}.serialize(ProfileSections::SettingsOnly));
    for (const InputAction action : { InputAction::BrushSmaller, InputAction::BrushLarger,
             InputAction::BrushSofter, InputAction::BrushHarder, InputAction::BrushSwapTexture }) {
        const std::string name(inputActionName(action));
        if (!input.contains(name)) input[name] = defaults.at("settings").at("input").at(name);
    }
}

} // namespace

std::string PlayerProfile::serialize(ProfileSections sections) const
{
    const bool withProgress = sections != ProfileSections::SettingsOnly;
    const bool withSettings = sections != ProfileSections::ProgressOnly;
    // Normalize only the small sections that serialization may rewrite. The
    // gameplay checkpoints are immutable here and can be written directly;
    // copying them can duplicate an entire long undo history.
    PlayerProfile normalized;
    if (withProgress) {
        normalized.currentPuzzle = currentPuzzle;
        normalized.puzzles = puzzles;
        normalized.overworldDiscovery = overworldDiscovery;
        normalized.worldContext = worldContext;
    }
    if (withSettings) normalized.settings = settings;
    normalized.normalize();
    const ActivePuzzle* active =
        activePuzzle && activePuzzle->puzzle == normalized.currentPuzzle ? &*activePuzzle : nullptr;

    std::string text;
    writeJsonObject<SaveJson>(text, documentPlace, [&](auto& json) {
        json("format", currentPlayerProfileFormat);
        if (withProgress) {
            json.object("progress", [&](auto& progress) {
                progressFields(progress, normalized, active, overworldCheckpoint);
            });
        }
        if (withSettings) json("settings", normalized.settings);
    });
    text += '\n';
    return text;
}

UnsupportedPlayerProfileFormat::UnsupportedPlayerProfileFormat(int format)
    : std::runtime_error(
          "player profile root: unsupported format " + std::to_string(format))
    , format_(format)
{
}

ObsoletePlayerProfileFormat::ObsoletePlayerProfileFormat(int format)
    : std::runtime_error(
          "player profile root: format " + std::to_string(format) +
          " is from an older build and is no longer read (current format " +
          std::to_string(currentPlayerProfileFormat) + ")")
    , format_(format)
{
}

PlayerProfile decodePlayerProfile(std::string_view text)
{
    try {
        ProfileJson root = ProfileJson::parse(text);
        PlayerProfile profile;
        int format = 0;
        if (root.is_object() && root.contains("format")) {
            readJson<SaveJson>(root["format"], format, { &documentPlace, "format" });
            if (format < 1 || format > currentPlayerProfileFormat) throw UnsupportedPlayerProfileFormat(format);
            if (format < oldestReadablePlayerProfileFormat) throw ObsoletePlayerProfileFormat(format);
            if (format == 41) migrateFormat41(root);
            if (format < 45) addBrushBindings(root);
        }
        readJsonObject<SaveJson>(root, documentPlace, [&](auto& json) {
            json("format", format);
            if (json.has("progress")) {
                json.object("progress", [&](auto& progress) {
                    progressFields(progress, profile, profile.activePuzzle, profile.overworldCheckpoint);
                });
            }
            if (json.has("settings")) json("settings", profile.settings);
        });
        profile.normalize();
        return profile;
    } catch (const UnsupportedPlayerProfileFormat&) {
        throw;
    } catch (const ObsoletePlayerProfileFormat&) {
        throw;
    } catch (const std::bad_alloc&) {
        throw;
    } catch (const std::exception& error) {
        throw InvalidPlayerProfileData(error.what());
    }
}

} // namespace sokoban
