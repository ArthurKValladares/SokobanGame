#include "engine/AssetManifestDebugUi.hpp"

#include "engine/AudioSystem.hpp"
#include "engine/DebugUiWidgets.hpp"
#include "engine/PathText.hpp"
#include "engine/TileTypes.hpp"

#include <SDL3/SDL_dialog.h>
#include <SDL3/SDL_error.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <exception>
#include <limits>
#include <mutex>

namespace sokoban {
namespace {

using debugUi::Label;

// A list of the entries of one kind, under a button that adds one. Each entry
// is a line that opens to drawFields(entry, index), which returns whether it
// changed the entry.
template <class Item, class LabelOf, class DrawFields>
void drawEntries(AssetManifestEditor& editor, const char* kind, const LabelOf& labelOf, const DrawFields& drawFields)
{
    const std::vector<Item>& entries = editor.items<Item>();
    if (entries.empty()) ImGui::TextDisabled("No %s entries.", kind);
    for (std::size_t index = 0; index < entries.size(); ++index) {
        ImGui::PushID(static_cast<int>(index));
        // Editable labels must not become IDs: changing one would close the
        // tree and replace every child widget's identity on each keystroke.
        const bool open = ImGui::TreeNode(kind, "%s", static_cast<const char*>(labelOf(entries[index])));
        ImGui::SameLine();
        const bool up = debugUi::smallButton("Up", index > 0);
        ImGui::SameLine();
        const bool down = debugUi::smallButton("Down", index + 1 < entries.size());
        ImGui::SameLine();
        const bool remove = ImGui::SmallButton("Delete");
        const bool rearranged = up || down || remove;
        if (open) {
            if (!rearranged) editor.edit<Item>(index, [&](Item& entry) { return drawFields(entry, index); });
            ImGui::TreePop();
        }
        ImGui::PopID();
        if (remove) {
            (void)editor.remove<Item>(index);
        } else if (up || down) {
            (void)editor.move<Item>(index, up ? -1 : 1);
        }
        if (rearranged) break;
    }
}

const char* nameOf(const auto& entry)
{
    return entry.name.c_str();
}

bool drawNameAndPath(auto& entry)
{
    const bool renamed = ImGui::InputText("Name", &entry.name);
    return ImGui::InputText("Path", &entry.path) || renamed;
}

bool drawAtLeast(const char* label, float& value, float speed, float minimum, float maximum)
{
    if (!ImGui::DragFloat(label, &value, speed, minimum, maximum, "%.2f")) return false;
    value = std::max(value, minimum);
    return true;
}

bool drawVolume(float& volume)
{
    return drawAtLeast("Volume", volume, 0.01f, 0.0f, 4.0f);
}

// Chooses one of `entries` by name. With `none`, the first line has that
// label and stands for an empty name.
template <class Item>
bool drawReference(const char* label, std::string& name, const std::vector<Item>& entries, const char* none,
    const char* unset)
{
    const std::size_t first = none != nullptr ? 1 : 0;
    std::optional<std::size_t> selected;
    if (name.empty()) {
        if (none != nullptr) selected = 0;
    } else if (const auto found = std::ranges::find(entries, name, &Item::name); found != entries.end()) {
        selected = static_cast<std::size_t>(found - entries.begin()) + first;
    }
    const auto clicked = debugUi::combo(label, name.empty() ? unset : name.c_str(), entries.size() + first, selected,
        [&](std::size_t line) { return line < first ? none : entries[line - first].name.c_str(); });
    if (!clicked) return false;
    if (*clicked < first) name.clear();
    else name = entries[*clicked - first].name;
    return true;
}

bool drawTextureReference(const char* label, std::string& name, const AssetManifestEditor& editor)
{
    return drawReference(label, name, editor.textures(), nullptr, "<Select Texture>");
}

bool drawPrimitiveMaterials(AssetManifest::Model& model, const AssetManifestEditor& editor)
{
    bool changed = false;
    auto& materials = model.primitiveMaterials;
    std::optional<std::size_t> removed;
    for (std::size_t index = 0; index < materials.size() && !removed; ++index) {
        ImGui::PushID(static_cast<int>(index));
        ImGui::Text("glTF Material %zu", index);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(220.0f);
        changed |= drawTextureReference("##Texture", materials[index].textureName, editor);
        ImGui::SameLine();
        changed |= ImGui::Checkbox("Scroll V", &materials[index].scrollV);
        ImGui::SameLine();
        if (ImGui::SmallButton("Remove")) removed = index;
        ImGui::PopID();
    }
    if (removed) {
        materials.erase(materials.begin() + static_cast<std::ptrdiff_t>(*removed));
        changed = true;
    }
    if (ImGui::Button("+ Material Slot")) {
        auto& added = materials.emplace_back();
        if (!editor.textures().empty()) added.textureName = editor.textures().front().name;
        changed = true;
    }
    return changed;
}

bool drawAttachments(AssetManifest::Model& model)
{
    bool changed = false;
    auto& attachments = model.attachments;
    std::optional<std::size_t> removed;
    ImGui::SeparatorText("Attachments");
    for (std::size_t index = 0; index < attachments.size() && !removed; ++index) {
        ImGui::PushID(static_cast<int>(index));
        changed |= ImGui::InputText("Path", &attachments[index].path);
        changed |= ImGui::InputText("Node", &attachments[index].node);
        changed |= ImGui::Checkbox("Rotate Half Turn", &attachments[index].rotateHalfTurn);
        if (ImGui::SmallButton("Remove Attachment")) removed = index;
        else ImGui::Separator();
        ImGui::PopID();
    }
    if (removed) {
        attachments.erase(attachments.begin() + static_cast<std::ptrdiff_t>(*removed));
        changed = true;
    }
    if (ImGui::Button("+ Attachment")) {
        attachments.emplace_back();
        changed = true;
    }
    return changed;
}

bool drawModelFields(AssetManifest::Model& model, const AssetManifestEditor& editor)
{
    bool changed = drawNameAndPath(model);
    changed |= debugUi::enumCombo("Geometry", model.geometry, "Static\0Skinned\0");
    changed |= debugUi::enumCombo("Material", model.materialMode,
        "None\0Texture Override\0Per-Material Overrides\0Authored glTF\0");
    if (model.materialMode == ModelMaterialMode::SingleTexture) {
        changed |= drawTextureReference("Texture", model.materialTextureName, editor);
    } else if (model.materialMode == ModelMaterialMode::PrimitiveMaterials) {
        changed |= drawPrimitiveMaterials(model, editor);
    }
    changed |= ImGui::Checkbox("Preserve Aspect Ratio", &model.preserveAspectRatio);
    changed |= ImGui::Checkbox("Preserve Source Scale", &model.preserveSourceScale);
    changed |= ImGui::Checkbox("Rotate Half Turn", &model.rotateHalfTurn);
    if (model.geometry == ModelGeometry::Skinned) changed |= drawAttachments(model);
    // A model has one role at most.
    if (ImGui::Checkbox("Player Role", &model.playerRole)) {
        if (model.playerRole) model.enemyRole = false;
        changed = true;
    }
    if (ImGui::Checkbox("Enemy Role", &model.enemyRole)) {
        if (model.enemyRole) model.playerRole = false;
        changed = true;
    }
    return changed;
}

bool drawAnimationFields(AssetManifest::Animation& animation)
{
    bool changed = drawNameAndPath(animation);
    int clip = static_cast<int>(std::min<uint32_t>(animation.clip, std::numeric_limits<int>::max()));
    if (ImGui::InputInt("Clip", &clip)) {
        animation.clip = static_cast<uint32_t>(std::max(clip, 0));
        changed = true;
    }
    constexpr std::array roles {
        "", "player-idle", "player-move", "player-push", "player-pull", "player-death", "player-dead-idle",
        "enemy-attack",
    };
    const auto found = std::ranges::find(roles, animation.role);
    int role = found == roles.end() ? 0 : static_cast<int>(found - roles.begin());
    if (ImGui::Combo("Role", &role,
            "None\0Player Idle\0Player Move\0Player Push\0Player Pull\0Player Death\0Player Dead Idle\0"
            "Enemy Attack\0")) {
        animation.role = roles[static_cast<std::size_t>(role)];
        changed = true;
    }
    return changed;
}

bool drawTileFields(AssetManifest::TileEntry& tile, const AssetManifestEditor& editor)
{
    bool changed = false;
    const auto definitions = tileTypeDefinitions();
    if (const auto clicked = debugUi::combo("Tile", tileTypeDisplayName(tile.tile).data(), definitions.size(),
            static_cast<std::size_t>(tile.tile),
            [&](std::size_t index) { return tileTypeDisplayName(definitions[index].type).data(); })) {
        tile.tile = definitions[*clicked].type;
        changed = true;
    }
    changed |= drawReference("Model", tile.modelName, editor.models(), "Procedural Cube", "Procedural Cube");
    return drawAtLeast("Scale", tile.scale, 0.01f, 0.01f, 10.0f) || changed;
}

// The sets that play as something moves cannot loop with the surroundings.
bool playsDuringMovement(const AssetManifest::SoundSet& sound)
{
    return sound.name == "footsteps" || sound.name == "stone-drag" || sound.name == "minecart-travel" ||
        sound.name == "elevator-moving";
}

bool drawAtmosphere(AssetManifest::SoundSet& sound)
{
    bool changed = false;
    bool looping = sound.atmosphere.has_value();
    const bool moving = playsDuringMovement(sound);
    ImGui::BeginDisabled(moving);
    if (ImGui::Checkbox("Atmospheric loop", &looping)) {
        sound.atmosphere = looping ? std::optional(AssetManifest::Atmosphere {}) : std::nullopt;
        changed = true;
    }
    ImGui::EndDisabled();
    if (moving) {
        debugUi::tooltip("This set plays during movement. Add a separate set for ambience.",
            ImGuiHoveredFlags_AllowWhenDisabled);
    }
    if (!sound.atmosphere) return changed;

    constexpr float gap = 0.01f;
    AssetManifest::Atmosphere& atmosphere = *sound.atmosphere;
    changed |= debugUi::enumCombo("Tile source", atmosphere.source, "Portal\0Conveyor\0");
    if (ImGui::DragFloat("Audible distance (tiles)", &atmosphere.audibleDistanceTiles, 0.05f, gap, 100.0f, "%.2f")) {
        atmosphere.audibleDistanceTiles =
            std::max(atmosphere.audibleDistanceTiles, atmosphere.fullVolumeDistanceTiles + gap);
        changed = true;
    }
    const float nearest = atmosphere.audibleDistanceTiles - gap;
    if (ImGui::DragFloat("Full-volume distance (tiles)", &atmosphere.fullVolumeDistanceTiles, 0.05f, 0.0f, nearest,
            "%.2f")) {
        atmosphere.fullVolumeDistanceTiles = std::clamp(atmosphere.fullVolumeDistanceTiles, 0.0f, nearest);
        changed = true;
    }
    changed |= drawAtLeast("Falloff exponent", atmosphere.falloffExponent, 0.05f, gap, 8.0f);
    ImGui::TextDisabled("1 = linear; higher values fade faster with distance.");
    ImGui::TextWrapped("Nearby tiles share one loop at the nearest tile's volume.");
    return changed;
}

Label musicTrackLabel(const AssetManifest::MusicTrack& track)
{
    return track.character ? Label("Character: %s", characterDefinition(*track.character).displayName.data())
                           : Label("Puzzle %d", track.puzzle);
}

bool drawMusicFields(AssetManifest::MusicTrack& track)
{
    bool changed = false;
    bool characterTrack = track.character.has_value();
    if (ImGui::Checkbox("Character soundtrack", &characterTrack)) {
        track.character = characterTrack ? std::optional(CharacterType::Bard) : std::nullopt;
        changed = true;
    }
    if (track.character) {
        const auto selected = std::ranges::find(characterRoster, *track.character, &CharacterDefinition::type);
        if (const auto clicked = debugUi::combo("Character", characterDefinition(*track.character).displayName.data(),
                characterRoster.size(), static_cast<std::size_t>(selected - characterRoster.begin()),
                [](std::size_t index) { return characterRoster[index].displayName.data(); })) {
            track.character = characterRoster[*clicked].type;
            changed = true;
        }
    } else if (ImGui::InputInt("Puzzle", &track.puzzle)) {
        track.puzzle = std::max(track.puzzle, 0);
        changed = true;
    }
    changed |= ImGui::InputText("File", &track.file);
    return drawVolume(track.volume) || changed;
}

} // namespace

struct AssetManifestDebugUi::SoundFileDialog {
    SoundFileRequest request;
    std::filesystem::path manifestPath;
    std::string document;
    std::string defaultLocation;
    std::mutex mutex;
    bool finished = false;
    std::filesystem::path selected;
    std::string error;

    static void SDLCALL complete(void* userdata, const char* const* files, int)
    {
        // SDL can invoke this on another thread, even after the UI is gone.
        // The callback owns a shared reference and never touches the editor.
        const std::unique_ptr<std::shared_ptr<SoundFileDialog>> owner(
            static_cast<std::shared_ptr<SoundFileDialog>*>(userdata));
        SoundFileDialog& result = **owner;
        const std::lock_guard lock(result.mutex);
        if (files == nullptr) {
            result.error = SDL_GetError();
        } else if (files[0] != nullptr) {
            const std::string_view utf8(files[0]);
            result.selected = std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
        }
        result.finished = true;
    }
};

void AssetManifestDebugUi::beginSoundFileDialog(AssetManifestEditor& editor, SDL_Window* window)
{
    if (!soundFileRequest_) return;
    auto dialog = std::make_shared<SoundFileDialog>();
    dialog->request = *soundFileRequest_;
    dialog->manifestPath = editor.filePath();
    dialog->document = editor.serialize();
    dialog->defaultLocation = pathText(editor.filePath().parent_path());
    soundFileDialog_ = dialog;
    soundFileRequest_.reset();
    static constexpr SDL_DialogFileFilter filters[] {
        { "Audio files", "ogg;wav;mp3;flac" },
        { "All files", "*" },
    };
    SDL_ShowOpenFileDialog(
        SoundFileDialog::complete,
        new std::shared_ptr<SoundFileDialog>(dialog),
        window, filters, static_cast<int>(std::size(filters)),
        dialog->defaultLocation.c_str(), false);
}

void AssetManifestDebugUi::finishSoundFileDialog(AssetManifestEditor& editor)
{
    if (!soundFileDialog_) return;
    const auto dialog = soundFileDialog_;
    const std::lock_guard lock(dialog->mutex);
    if (!dialog->finished) return;
    soundFileDialog_.reset();
    if (!dialog->error.empty()) {
        soundStatus_ = "File picker failed: " + dialog->error;
    } else if (!dialog->selected.empty()) {
        if (editor.filePath() != dialog->manifestPath || editor.serialize() != dialog->document) {
            soundStatus_ = "The manifest changed while choosing a file. Browse again.";
        } else {
            (void)editor.chooseSoundFile(
                dialog->request.soundIndex, dialog->request.fileIndex, dialog->selected);
            soundStatus_.clear();
        }
    }
}

void AssetManifestDebugUi::drawDocumentControls(AssetManifestEditor& editor)
{
    if (shownPath_ != editor.filePath()) {
        shownPath_ = editor.filePath();
        shownPathText_ = pathText(shownPath_);
    }
    debugUi::text(shownPathText_);
    ImGui::SameLine();
    debugUi::note(editor.dirty() ? "modified" : "clean");

    if (ImGui::Button("Save")) (void)editor.save();
    ImGui::SameLine();
    if (ImGui::Button("Validate")) (void)editor.validate();
    ImGui::SameLine();
    if (ImGui::Button("Reload")) {
        if (editor.dirty()) reloadConfirmationOpen_ = true;
        else (void)editor.reload();
    }

    constexpr const char* popupName = "Discard Manifest Changes?";
    if (reloadConfirmationOpen_) ImGui::OpenPopup(popupName);
    if (ImGui::BeginPopupModal(popupName, &reloadConfirmationOpen_, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("Reload the manifest and discard unsaved changes?");
        ImGui::Separator();
        const bool discard = ImGui::Button("Discard", ImVec2(90.0f, 0.0f));
        ImGui::SameLine();
        const bool cancel = ImGui::Button("Cancel", ImVec2(90.0f, 0.0f));
        if (discard) (void)editor.reload();
        if (discard || cancel) {
            reloadConfirmationOpen_ = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (!editor.status().empty()) debugUi::paragraph(editor.status());
    ImGui::Separator();
}

void AssetManifestDebugUi::draw(AssetManifestEditor& editor, AudioSystem& audio, SDL_Window* window)
{
    finishSoundFileDialog(editor);
    ImGui::BeginDisabled(soundFileDialog_ != nullptr);
    drawDocumentControls(editor);

    if (ImGui::BeginTabBar("ManifestSections")) {
        const auto tab = [](const char* label, const auto& draw) {
            if (!ImGui::BeginTabItem(label)) return;
            draw();
            ImGui::EndTabItem();
        };
        tab("Textures", [&] {
            if (ImGui::Button("+ Texture")) editor.addTexture();
            drawEntries<AssetManifest::Texture>(editor, "texture", nameOf<AssetManifest::Texture>,
                [](AssetManifest::Texture& texture, std::size_t) { return drawNameAndPath(texture); });
        });
        tab("Models", [&] {
            if (ImGui::Button("+ Model")) editor.addModel();
            drawEntries<AssetManifest::Model>(editor, "model", nameOf<AssetManifest::Model>,
                [&](AssetManifest::Model& model, std::size_t) { return drawModelFields(model, editor); });
        });
        tab("Animations", [&] {
            if (ImGui::Button("+ Animation")) editor.addAnimation();
            drawEntries<AssetManifest::Animation>(editor, "animation", nameOf<AssetManifest::Animation>,
                [](AssetManifest::Animation& animation, std::size_t) { return drawAnimationFields(animation); });
        });
        tab("Tiles", [&] {
            if (ImGui::Button("+ Tile Visual")) editor.addTile();
            drawEntries<AssetManifest::TileEntry>(editor, "tile visual",
                [](const AssetManifest::TileEntry& tile) { return tileTypeDisplayName(tile.tile).data(); },
                [&](AssetManifest::TileEntry& tile, std::size_t) { return drawTileFields(tile, editor); });
        });
        tab("Sounds", [&] { drawSounds(editor, audio); });
        tab("Music", [&] {
            if (ImGui::Button("+ Music Track")) editor.addMusicTrack();
            drawEntries<AssetManifest::MusicTrack>(editor, "music track", musicTrackLabel,
                [](AssetManifest::MusicTrack& track, std::size_t) { return drawMusicFields(track); });
        });
        ImGui::EndTabBar();
    }
    ImGui::EndDisabled();
    beginSoundFileDialog(editor, window);
}

void AssetManifestDebugUi::drawSounds(AssetManifestEditor& editor, AudioSystem& audio)
{
    if (ImGui::Button("+ Sound Set")) editor.addSoundSet();
    ImGui::SameLine();
    if (debugUi::button("Stop Preview", audio.soundPreviewPlaying())) {
        audio.stopSoundPreview();
        soundStatus_.clear();
    }
    ImGui::TextDisabled("Empty sets and missing sound files are allowed while authoring.");
    if (!soundStatus_.empty()) debugUi::paragraph(soundStatus_);
    drawEntries<AssetManifest::SoundSet>(editor, "sound set", nameOf<AssetManifest::SoundSet>,
        [&](AssetManifest::SoundSet& sound, std::size_t index) {
            bool changed = ImGui::InputText("Name", &sound.name);
            changed |= drawVolume(sound.volume);
            changed |= drawAtmosphere(sound);
            return drawSoundFiles(editor, audio, sound, index) || changed;
        });
}

bool AssetManifestDebugUi::drawSoundFiles(const AssetManifestEditor& editor, AudioSystem& audio,
    AssetManifest::SoundSet& sound, std::size_t soundIndex)
{
    bool changed = false;
    std::optional<std::size_t> removed;
    ImGui::SeparatorText("Files");
    for (std::size_t index = 0; index < sound.files.size() && !removed; ++index) {
        std::string& file = sound.files[index];
        ImGui::PushID(static_cast<int>(index));
        ImGui::SetNextItemWidth(-180.0f);
        changed |= ImGui::InputText("##File", &file);
        ImGui::SameLine();
        if (ImGui::SmallButton("Browse")) soundFileRequest_ = SoundFileRequest { soundIndex, index };
        ImGui::SameLine();
        if (ImGui::SmallButton("Play")) {
            try {
                if (audio.previewSoundFile(editor.soundFilePath(file), sound.volume, soundStatus_)) {
                    soundStatus_ = "Playing " + file;
                }
            } catch (const std::exception& error) {
                soundStatus_ = error.what();
            }
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("X")) removed = index;
        else debugUi::tooltip("Remove file");
        ImGui::PopID();
    }
    if (removed) {
        sound.files.erase(sound.files.begin() + static_cast<std::ptrdiff_t>(*removed));
        changed = true;
    }
    if (ImGui::SmallButton("+ File")) soundFileRequest_ = SoundFileRequest { soundIndex, sound.files.size() };
    return changed;
}

} // namespace sokoban
