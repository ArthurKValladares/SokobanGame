#include "engine/AssetManifestDebugUi.hpp"

#include "engine/AudioSystem.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <array>
#include <exception>
#include <limits>
#include <mutex>
#include <string>

#ifndef SOKOBAN_ENABLE_DEBUG_UI
// Deliberately fatal rather than defaulting to 0. This flag decides whether
// Application and DebugUi declare some of their members, so a translation unit
// that quietly assumed a value would disagree with the rest of the program
// about those class layouts - and link anyway. CMake defines it PUBLIC on
// sokoban_core, so anything linking a Sokoban library already has it.
#error "SOKOBAN_ENABLE_DEBUG_UI must be defined by the build (see CMakeLists.txt)"
#endif

#if SOKOBAN_ENABLE_DEBUG_UI
#include <SDL3/SDL_dialog.h>
#include <SDL3/SDL_error.h>
#include <imgui.h>
#include <imgui_stdlib.h>
#endif

namespace sokoban {
namespace {

#if SOKOBAN_ENABLE_DEBUG_UI
bool drawGeometry(ModelGeometry& geometry)
{
    constexpr std::array labels { "Static", "Skinned" };
    int selected = geometry == ModelGeometry::Skinned ? 1 : 0;
    if (!ImGui::Combo("Geometry", &selected, labels.data(), static_cast<int>(labels.size()))) {
        return false;
    }
    geometry = selected == 1 ? ModelGeometry::Skinned : ModelGeometry::Static;
    return true;
}

bool drawMaterialMode(ModelMaterialMode& mode)
{
    constexpr std::array labels {
        "None", "Texture Override", "Per-Material Overrides", "Authored glTF"
    };
    int selected = static_cast<int>(mode);
    if (!ImGui::Combo("Material", &selected, labels.data(), static_cast<int>(labels.size()))) {
        return false;
    }
    mode = static_cast<ModelMaterialMode>(selected);
    return true;
}

bool drawTextureReference(
    const char* label,
    std::string& textureName,
    const std::vector<AssetManifest::Texture>& textures)
{
    const char* preview = textureName.empty() ? "<Select Texture>" : textureName.c_str();
    bool changed = false;
    if (ImGui::BeginCombo(label, preview)) {
        for (const AssetManifest::Texture& texture : textures) {
            const bool selected = textureName == texture.name;
            if (ImGui::Selectable(texture.name.c_str(), selected)) {
                textureName = texture.name;
                changed = true;
            }
            if (selected) {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
    return changed;
}

bool drawAnimationRole(std::string& role)
{
    constexpr std::array values {
        "",
        "player-idle",
        "player-move",
        "player-push",
        "player-pull",
        "player-death",
        "player-dead-idle",
        "enemy-attack",
    };
    constexpr std::array labels {
        "None",
        "Player Idle",
        "Player Move",
        "Player Push",
        "Player Pull",
        "Player Death",
        "Player Dead Idle",
        "Enemy Attack",
    };
    int selected = 0;
    for (std::size_t i = 1; i < values.size(); ++i) {
        if (role == values[i]) {
            selected = static_cast<int>(i);
            break;
        }
    }
    if (!ImGui::Combo("Role", &selected, labels.data(), static_cast<int>(labels.size()))) {
        return false;
    }
    role = values[static_cast<std::size_t>(selected)];
    return true;
}

bool drawTileType(TileType& tile)
{
    const std::string preview(tileTypeDisplayName(tile));
    bool changed = false;
    if (ImGui::BeginCombo("Tile", preview.c_str())) {
        for (const TileTypeDefinition& definition : tileTypeDefinitions()) {
            const bool selected = tile == definition.type;
            ImGui::PushID(static_cast<int>(definition.type));
            if (ImGui::Selectable(tileTypeDisplayName(definition.type).data(), selected)) {
                tile = definition.type;
                changed = true;
            }
            if (selected) {
                ImGui::SetItemDefaultFocus();
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    return changed;
}

bool drawModelReference(
    std::string& modelName,
    const std::vector<AssetManifest::Model>& models)
{
    const char* preview = modelName.empty() ? "Procedural Cube" : modelName.c_str();
    bool changed = false;
    if (ImGui::BeginCombo("Model", preview)) {
        const bool cubeSelected = modelName.empty();
        if (ImGui::Selectable("Procedural Cube", cubeSelected)) {
            modelName.clear();
            changed = true;
        }
        if (cubeSelected) {
            ImGui::SetItemDefaultFocus();
        }
        for (const AssetManifest::Model& model : models) {
            const bool selected = modelName == model.name;
            if (ImGui::Selectable(model.name.c_str(), selected)) {
                modelName = model.name;
                changed = true;
            }
            if (selected) {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
    return changed;
}

void drawEmptySection(const char* label)
{
    ImGui::TextDisabled("No %s entries.", label);
}
#endif

} // namespace

#if SOKOBAN_ENABLE_DEBUG_UI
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

void AssetManifestDebugUi::beginSoundFileDialog(
    AssetManifestEditor& editor, SDL_Window* window)
{
    if (!soundFileRequest_) {
        return;
    }
    auto dialog = std::make_shared<SoundFileDialog>();
    dialog->request = *soundFileRequest_;
    dialog->manifestPath = editor.filePath();
    dialog->document = editor.serialize();
    const auto location = editor.filePath().parent_path().u8string();
    dialog->defaultLocation.assign(location.begin(), location.end());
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
    if (!soundFileDialog_) {
        return;
    }
    const auto dialog = soundFileDialog_;
    const std::lock_guard lock(dialog->mutex);
    if (!dialog->finished) {
        return;
    }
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
#endif

void AssetManifestDebugUi::draw(
    AssetManifestEditor& editor, AudioSystem& audio, SDL_Window* window)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    finishSoundFileDialog(editor);
    ImGui::BeginDisabled(soundFileDialog_ != nullptr);
    ImGui::TextUnformatted(editor.filePath().string().c_str());
    ImGui::SameLine();
    ImGui::TextDisabled(editor.dirty() ? "modified" : "clean");

    if (ImGui::Button("Save")) {
        (void)editor.save();
    }
    ImGui::SameLine();
    if (ImGui::Button("Validate")) {
        (void)editor.validate();
    }
    ImGui::SameLine();
    if (ImGui::Button("Reload")) {
        if (editor.dirty()) {
            reloadConfirmationOpen_ = true;
        } else {
            (void)editor.reload();
        }
    }

    constexpr const char* popupName = "Discard Manifest Changes?";
    if (reloadConfirmationOpen_) {
        ImGui::OpenPopup(popupName);
    }
    if (ImGui::BeginPopupModal(
            popupName,
            &reloadConfirmationOpen_,
            ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("Reload the manifest and discard unsaved changes?");
        ImGui::Separator();
        if (ImGui::Button("Discard", ImVec2(90.0f, 0.0f))) {
            (void)editor.reload();
            reloadConfirmationOpen_ = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(90.0f, 0.0f))) {
            reloadConfirmationOpen_ = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (!editor.status().empty()) {
        ImGui::TextWrapped("%s", editor.status().c_str());
    }
    ImGui::Separator();

    if (ImGui::BeginTabBar("ManifestSections")) {
        if (ImGui::BeginTabItem("Textures")) {
            drawTextures(editor);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Models")) {
            drawModels(editor);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Animations")) {
            drawAnimations(editor);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Tiles")) {
            drawTiles(editor);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Sounds")) {
            drawSounds(editor, audio);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Music")) {
            drawMusic(editor);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::EndDisabled();
    beginSoundFileDialog(editor, window);
#else
    (void)editor;
    (void)audio;
    (void)window;
#endif
}

AssetManifestDebugUi::ItemAction AssetManifestDebugUi::drawItemActions(
    std::size_t index,
    std::size_t count) const
{
    ItemAction action;
#if SOKOBAN_ENABLE_DEBUG_UI
    ImGui::SameLine();
    ImGui::BeginDisabled(index == 0);
    if (ImGui::SmallButton("Up")) {
        action.moveDirection = -1;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(index + 1 >= count);
    if (ImGui::SmallButton("Down")) {
        action.moveDirection = 1;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    action.remove = ImGui::SmallButton("Delete");
#else
    (void)index;
    (void)count;
#endif
    return action;
}

void AssetManifestDebugUi::drawTextures(AssetManifestEditor& editor)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    if (ImGui::Button("+ Texture")) {
        editor.addTexture();
    }
    if (editor.textures().empty()) {
        drawEmptySection("texture");
    }
    for (std::size_t i = 0; i < editor.textures().size(); ++i) {
        AssetManifest::Texture texture = editor.textures()[i];
        ImGui::PushID(static_cast<int>(i));
        // Editable labels must not become IDs: changing one would close the
        // tree and replace every child widget's identity on each keystroke.
        const bool open = ImGui::TreeNode("Texture", "%s", texture.name.c_str());
        const ItemAction action = drawItemActions(i, editor.textures().size());
        if (action.remove) {
            (void)editor.removeTexture(i);
            if (open) {
                ImGui::TreePop();
            }
            ImGui::PopID();
            break;
        }
        if (action.moveDirection != 0) {
            (void)editor.moveTexture(i, action.moveDirection);
            if (open) {
                ImGui::TreePop();
            }
            ImGui::PopID();
            break;
        }
        if (open) {
            bool changed = ImGui::InputText("Name", &texture.name);
            changed = ImGui::InputText("Path", &texture.path) || changed;
            if (changed) {
                editor.updateTexture(i, std::move(texture));
            }
            ImGui::TreePop();
        }
        ImGui::PopID();
    }
#else
    (void)editor;
#endif
}

void AssetManifestDebugUi::drawModels(AssetManifestEditor& editor)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    if (ImGui::Button("+ Model")) {
        editor.addModel();
    }
    if (editor.models().empty()) {
        drawEmptySection("model");
    }
    for (std::size_t i = 0; i < editor.models().size(); ++i) {
        AssetManifest::Model model = editor.models()[i];
        ImGui::PushID(static_cast<int>(i));
        const bool open = ImGui::TreeNode("Model", "%s", model.name.c_str());
        const ItemAction action = drawItemActions(i, editor.models().size());
        if (action.remove) {
            (void)editor.removeModel(i);
            if (open) {
                ImGui::TreePop();
            }
            ImGui::PopID();
            break;
        }
        if (action.moveDirection != 0) {
            (void)editor.moveModel(i, action.moveDirection);
            if (open) {
                ImGui::TreePop();
            }
            ImGui::PopID();
            break;
        }
        if (open) {
            bool changed = ImGui::InputText("Name", &model.name);
            changed = ImGui::InputText("Path", &model.path) || changed;
            changed = drawGeometry(model.geometry) || changed;
            changed = drawMaterialMode(model.materialMode) || changed;
            if (model.materialMode == ModelMaterialMode::SingleTexture) {
                changed = drawTextureReference(
                    "Texture", model.materialTextureName, editor.textures()) ||
                    changed;
            } else if (model.materialMode == ModelMaterialMode::PrimitiveMaterials) {
                for (std::size_t materialIndex = 0;
                     materialIndex < model.primitiveMaterials.size();
                     ++materialIndex) {
                    AssetManifest::Model::PrimitiveMaterial& material =
                        model.primitiveMaterials[materialIndex];
                    ImGui::PushID(static_cast<int>(materialIndex));
                    ImGui::Text("glTF Material %zu", materialIndex);
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(220.0f);
                    changed = drawTextureReference(
                        "##Texture",
                        material.textureName,
                        editor.textures()) || changed;
                    ImGui::SameLine();
                    changed = ImGui::Checkbox("Scroll V", &material.scrollV) || changed;
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Remove")) {
                        model.primitiveMaterials.erase(
                            model.primitiveMaterials.begin() +
                            static_cast<std::ptrdiff_t>(materialIndex));
                        changed = true;
                        ImGui::PopID();
                        break;
                    }
                    ImGui::PopID();
                }
                if (ImGui::Button("+ Material Slot")) {
                    model.primitiveMaterials.push_back({
                        .textureName = editor.textures().empty()
                            ? std::string {}
                            : editor.textures().front().name,
                    });
                    changed = true;
                }
            }
            changed = ImGui::Checkbox("Preserve Aspect Ratio", &model.preserveAspectRatio) || changed;
            changed = ImGui::Checkbox("Preserve Source Scale", &model.preserveSourceScale) || changed;
            changed = ImGui::Checkbox("Rotate Half Turn", &model.rotateHalfTurn) || changed;
            if (model.geometry == ModelGeometry::Skinned) {
                ImGui::SeparatorText("Attachments");
                for (std::size_t attachmentIndex = 0;
                     attachmentIndex < model.attachments.size();
                     ++attachmentIndex) {
                    AssetManifest::Model::Attachment& attachment =
                        model.attachments[attachmentIndex];
                    ImGui::PushID(static_cast<int>(attachmentIndex));
                    changed = ImGui::InputText("Path", &attachment.path) || changed;
                    changed = ImGui::InputText("Node", &attachment.node) || changed;
                    changed = ImGui::Checkbox(
                        "Rotate Half Turn", &attachment.rotateHalfTurn) || changed;
                    if (ImGui::SmallButton("Remove Attachment")) {
                        model.attachments.erase(
                            model.attachments.begin() +
                            static_cast<std::ptrdiff_t>(attachmentIndex));
                        changed = true;
                        ImGui::PopID();
                        break;
                    }
                    ImGui::Separator();
                    ImGui::PopID();
                }
                if (ImGui::Button("+ Attachment")) {
                    model.attachments.push_back({});
                    changed = true;
                }
            }
            if (ImGui::Checkbox("Player Role", &model.playerRole)) {
                if (model.playerRole) {
                    model.enemyRole = false;
                }
                changed = true;
            }
            if (ImGui::Checkbox("Enemy Role", &model.enemyRole)) {
                if (model.enemyRole) {
                    model.playerRole = false;
                }
                changed = true;
            }
            if (changed) {
                editor.updateModel(i, std::move(model));
            }
            ImGui::TreePop();
        }
        ImGui::PopID();
    }
#else
    (void)editor;
#endif
}

void AssetManifestDebugUi::drawAnimations(AssetManifestEditor& editor)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    if (ImGui::Button("+ Animation")) {
        editor.addAnimation();
    }
    if (editor.animations().empty()) {
        drawEmptySection("animation");
    }
    for (std::size_t i = 0; i < editor.animations().size(); ++i) {
        AssetManifest::Animation animation = editor.animations()[i];
        ImGui::PushID(static_cast<int>(i));
        const bool open = ImGui::TreeNode("Animation", "%s", animation.name.c_str());
        const ItemAction action = drawItemActions(i, editor.animations().size());
        if (action.remove) {
            (void)editor.removeAnimation(i);
            if (open) {
                ImGui::TreePop();
            }
            ImGui::PopID();
            break;
        }
        if (action.moveDirection != 0) {
            (void)editor.moveAnimation(i, action.moveDirection);
            if (open) {
                ImGui::TreePop();
            }
            ImGui::PopID();
            break;
        }
        if (open) {
            bool changed = ImGui::InputText("Name", &animation.name);
            changed = ImGui::InputText("Path", &animation.path) || changed;
            int clip = static_cast<int>(std::min<uint32_t>(
                animation.clip,
                static_cast<uint32_t>(std::numeric_limits<int>::max())));
            if (ImGui::InputInt("Clip", &clip)) {
                animation.clip = static_cast<uint32_t>(std::max(clip, 0));
                changed = true;
            }
            changed = drawAnimationRole(animation.role) || changed;
            if (changed) {
                editor.updateAnimation(i, std::move(animation));
            }
            ImGui::TreePop();
        }
        ImGui::PopID();
    }
#else
    (void)editor;
#endif
}

void AssetManifestDebugUi::drawTiles(AssetManifestEditor& editor)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    if (ImGui::Button("+ Tile Visual")) {
        editor.addTile();
    }
    if (editor.tileEntries().empty()) {
        drawEmptySection("tile visual");
    }
    for (std::size_t i = 0; i < editor.tileEntries().size(); ++i) {
        AssetManifest::TileEntry tile = editor.tileEntries()[i];
        const std::string label(tileTypeDisplayName(tile.tile));
        ImGui::PushID(static_cast<int>(i));
        const bool open = ImGui::TreeNode("Tile", "%s", label.c_str());
        const ItemAction action = drawItemActions(i, editor.tileEntries().size());
        if (action.remove) {
            (void)editor.removeTile(i);
            if (open) {
                ImGui::TreePop();
            }
            ImGui::PopID();
            break;
        }
        if (action.moveDirection != 0) {
            (void)editor.moveTile(i, action.moveDirection);
            if (open) {
                ImGui::TreePop();
            }
            ImGui::PopID();
            break;
        }
        if (open) {
            bool changed = drawTileType(tile.tile);
            changed = drawModelReference(tile.modelName, editor.models()) || changed;
            if (ImGui::DragFloat("Scale", &tile.scale, 0.01f, 0.01f, 10.0f, "%.2f")) {
                tile.scale = std::max(tile.scale, 0.01f);
                changed = true;
            }
            if (changed) {
                editor.updateTile(i, std::move(tile));
            }
            ImGui::TreePop();
        }
        ImGui::PopID();
    }
#else
    (void)editor;
#endif
}

void AssetManifestDebugUi::drawSounds(AssetManifestEditor& editor, AudioSystem& audio)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    if (ImGui::Button("+ Sound Set")) {
        editor.addSoundSet();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!audio.soundPreviewPlaying());
    if (ImGui::Button("Stop Preview")) {
        audio.stopSoundPreview();
        soundStatus_.clear();
    }
    ImGui::EndDisabled();
    ImGui::TextDisabled("Empty sets and missing sound files are allowed while authoring.");
    if (!soundStatus_.empty()) {
        ImGui::TextWrapped("%s", soundStatus_.c_str());
    }
    if (editor.soundSets().empty()) {
        drawEmptySection("sound set");
    }
    for (std::size_t i = 0; i < editor.soundSets().size(); ++i) {
        AssetManifest::SoundSet sound = editor.soundSets()[i];
        ImGui::PushID(static_cast<int>(i));
        const bool open = ImGui::TreeNode("Sound", "%s", sound.name.c_str());
        const ItemAction action = drawItemActions(i, editor.soundSets().size());
        if (action.remove) {
            (void)editor.removeSoundSet(i);
            if (open) {
                ImGui::TreePop();
            }
            ImGui::PopID();
            break;
        }
        if (action.moveDirection != 0) {
            (void)editor.moveSoundSet(i, action.moveDirection);
            if (open) {
                ImGui::TreePop();
            }
            ImGui::PopID();
            break;
        }
        if (open) {
            bool changed = ImGui::InputText("Name", &sound.name);
            if (ImGui::DragFloat("Volume", &sound.volume, 0.01f, 0.0f, 4.0f, "%.2f")) {
                sound.volume = std::max(sound.volume, 0.0f);
                changed = true;
            }
            bool atmospheric = sound.atmosphere.has_value();
            const bool movementSound = sound.name == "footsteps" || sound.name == "stone-drag" ||
                sound.name == "minecart-travel" || sound.name == "elevator-moving";
            ImGui::BeginDisabled(movementSound);
            if (ImGui::Checkbox("Atmospheric loop", &atmospheric)) {
                sound.atmosphere = atmospheric
                    ? std::optional(AssetManifest::Atmosphere {}) : std::nullopt;
                changed = true;
            }
            ImGui::EndDisabled();
            if (movementSound && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("This set plays during movement. Add a separate set for ambience.");
            }
            if (sound.atmosphere) {
                auto& atmosphere = *sound.atmosphere;
                int source = static_cast<int>(atmosphere.source);
                if (ImGui::Combo("Tile source", &source, "Portal\0Conveyor\0")) {
                    atmosphere.source = static_cast<AssetManifest::AtmosphericSource>(source);
                    changed = true;
                }
                if (ImGui::DragFloat("Audible distance (tiles)", &atmosphere.audibleDistanceTiles,
                        0.05f, 0.01f, 100.0f, "%.2f")) {
                    atmosphere.audibleDistanceTiles = std::max(
                        atmosphere.audibleDistanceTiles, atmosphere.fullVolumeDistanceTiles + 0.01f);
                    changed = true;
                }
                if (ImGui::DragFloat("Full-volume distance (tiles)", &atmosphere.fullVolumeDistanceTiles,
                        0.05f, 0.0f, atmosphere.audibleDistanceTiles - 0.01f, "%.2f")) {
                    atmosphere.fullVolumeDistanceTiles = std::clamp(
                        atmosphere.fullVolumeDistanceTiles, 0.0f, atmosphere.audibleDistanceTiles - 0.01f);
                    changed = true;
                }
                if (ImGui::DragFloat("Falloff exponent", &atmosphere.falloffExponent,
                        0.05f, 0.01f, 8.0f, "%.2f")) {
                    atmosphere.falloffExponent = std::max(atmosphere.falloffExponent, 0.01f);
                    changed = true;
                }
                ImGui::TextDisabled("1 = linear; higher values fade faster with distance.");
                ImGui::TextWrapped("Nearby tiles share one loop at the nearest tile's volume.");
            }
            ImGui::SeparatorText("Files");
            for (std::size_t fileIndex = 0; fileIndex < sound.files.size(); ++fileIndex) {
                ImGui::PushID(static_cast<int>(fileIndex));
                ImGui::SetNextItemWidth(-180.0f);
                changed = ImGui::InputText("##File", &sound.files[fileIndex]) || changed;
                ImGui::SameLine();
                if (ImGui::SmallButton("Browse")) {
                    soundFileRequest_ = SoundFileRequest { i, fileIndex };
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Play")) {
                    try {
                        const auto path = editor.soundFilePath(sound.files[fileIndex]);
                        if (audio.previewSoundFile(path, sound.volume, soundStatus_)) {
                            soundStatus_ = "Playing " + sound.files[fileIndex];
                        }
                    } catch (const std::exception& error) {
                        soundStatus_ = error.what();
                    }
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("X")) {
                    sound.files.erase(
                        sound.files.begin() + static_cast<std::ptrdiff_t>(fileIndex));
                    changed = true;
                    ImGui::PopID();
                    break;
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("Remove file");
                }
                ImGui::PopID();
            }
            if (ImGui::SmallButton("+ File")) {
                soundFileRequest_ = SoundFileRequest { i, sound.files.size() };
            }
            if (changed) {
                editor.updateSoundSet(i, std::move(sound));
            }
            ImGui::TreePop();
        }
        ImGui::PopID();
    }
#else
    (void)editor;
    (void)audio;
#endif
}

void AssetManifestDebugUi::drawMusic(AssetManifestEditor& editor)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    if (ImGui::Button("+ Music Track")) {
        editor.addMusicTrack();
    }
    if (editor.musicTracks().empty()) {
        drawEmptySection("music track");
    }
    for (std::size_t i = 0; i < editor.musicTracks().size(); ++i) {
        AssetManifest::MusicTrack track = editor.musicTracks()[i];
        const std::string label = track.character
            ? "Character: " + std::string(characterDefinition(*track.character).displayName)
            : "Puzzle " + std::to_string(track.puzzle);
        ImGui::PushID(static_cast<int>(i));
        const bool open = ImGui::TreeNode("Music", "%s", label.c_str());
        const ItemAction action = drawItemActions(i, editor.musicTracks().size());
        if (action.remove) {
            (void)editor.removeMusicTrack(i);
            if (open) {
                ImGui::TreePop();
            }
            ImGui::PopID();
            break;
        }
        if (action.moveDirection != 0) {
            (void)editor.moveMusicTrack(i, action.moveDirection);
            if (open) {
                ImGui::TreePop();
            }
            ImGui::PopID();
            break;
        }
        if (open) {
            bool changed = false;
            bool characterTrack = track.character.has_value();
            if (ImGui::Checkbox("Character soundtrack", &characterTrack)) {
                track.character = characterTrack ? std::optional(CharacterType::Bard) : std::nullopt;
                changed = true;
            }
            if (track.character) {
                int character = static_cast<int>(*track.character);
                const auto characterLabel = [](void*, int index) {
                    return characterRoster[static_cast<std::size_t>(index)].displayName.data();
                };
                if (ImGui::Combo("Character", &character, characterLabel, nullptr, static_cast<int>(characterRoster.size()))) {
                    track.character = characterRoster[static_cast<std::size_t>(character)].type;
                    changed = true;
                }
            } else if (ImGui::InputInt("Puzzle", &track.puzzle)) {
                track.puzzle = std::max(track.puzzle, 0);
                changed = true;
            }
            changed = ImGui::InputText("File", &track.file) || changed;
            if (ImGui::DragFloat("Volume", &track.volume, 0.01f, 0.0f, 4.0f, "%.2f")) {
                track.volume = std::max(track.volume, 0.0f);
                changed = true;
            }
            if (changed) {
                editor.updateMusicTrack(i, std::move(track));
            }
            ImGui::TreePop();
        }
        ImGui::PopID();
    }
#else
    (void)editor;
#endif
}

} // namespace sokoban
