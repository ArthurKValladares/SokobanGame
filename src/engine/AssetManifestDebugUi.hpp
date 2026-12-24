#pragma once

#include "engine/AssetManifestEditor.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>

struct SDL_Window;

namespace sokoban {

class AudioSystem;

// ImGui adapter for AssetManifestEditor. It owns only window interaction state;
// all document mutations, validation, and filesystem work stay headless.
class AssetManifestDebugUi {
public:
    void draw(AssetManifestEditor& editor, AudioSystem& audio, SDL_Window* window);

private:
    struct SoundFileRequest {
        std::size_t soundIndex;
        std::size_t fileIndex;
    };
    struct SoundFileDialog;

    void drawDocumentControls(AssetManifestEditor& editor);
    void drawSounds(AssetManifestEditor& editor, AudioSystem& audio);
    [[nodiscard]] bool drawSoundFiles(const AssetManifestEditor& editor, AudioSystem& audio,
        AssetManifest::SoundSet& sound, std::size_t soundIndex);
    void beginSoundFileDialog(AssetManifestEditor& editor, SDL_Window* window);
    void finishSoundFileDialog(AssetManifestEditor& editor);

    bool reloadConfirmationOpen_ = false;
    std::optional<SoundFileRequest> soundFileRequest_;
    std::shared_ptr<SoundFileDialog> soundFileDialog_;
    std::string soundStatus_;
    // The document's path as text, kept while it stays the same.
    std::filesystem::path shownPath_;
    std::string shownPathText_;
};

} // namespace sokoban
