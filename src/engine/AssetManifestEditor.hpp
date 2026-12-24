#pragma once

#include "engine/AssetManifest.hpp"

#include <cstddef>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace sokoban {

// Headless editable document for assets/manifest.json. UI adapters issue
// mutations through this API; parsing, validation, dirty state, and filesystem
// replacement remain independent of ImGui.
class AssetManifestEditor {
public:
    void initialize(
        std::filesystem::path filePath,
        std::filesystem::path runtimePath = {});
    [[nodiscard]] bool load(std::filesystem::path filePath);
    [[nodiscard]] bool reload();
    [[nodiscard]] bool validate();
    [[nodiscard]] bool save();

    [[nodiscard]] const std::filesystem::path& filePath() const { return filePath_; }
    [[nodiscard]] const std::filesystem::path& runtimePath() const { return runtimePath_; }
    [[nodiscard]] bool dirty() const { return dirty_; }
    [[nodiscard]] const std::string& status() const { return status_; }
    [[nodiscard]] std::string serialize() const;

    // The entries of one kind, which is one of AssetManifest's Texture, Model,
    // Animation, TileEntry, SoundSet and MusicTrack, in the order of the file.
    template <class Item>
    [[nodiscard]] const std::vector<Item>& items() const
    {
        return std::get<std::vector<Item>>(items_);
    }
    [[nodiscard]] const auto& textures() const { return items<AssetManifest::Texture>(); }
    [[nodiscard]] const auto& models() const { return items<AssetManifest::Model>(); }
    [[nodiscard]] const auto& animations() const { return items<AssetManifest::Animation>(); }
    [[nodiscard]] const auto& tileEntries() const { return items<AssetManifest::TileEntry>(); }
    [[nodiscard]] const auto& soundSets() const { return items<AssetManifest::SoundSet>(); }
    [[nodiscard]] const auto& musicTracks() const { return items<AssetManifest::MusicTrack>(); }

    template <class Item>
    void add(Item item)
    {
        list<Item>().push_back(std::move(item));
        markChanged();
    }

    // Lets `change` work on an entry in place; it returns whether it did.
    template <class Item, class Change>
    void edit(std::size_t index, Change&& change)
    {
        auto& entries = list<Item>();
        if (index >= entries.size()) {
            throw std::out_of_range("asset manifest editor item index out of range");
        }
        if (change(entries[index])) markChanged();
    }

    template <class Item>
    void update(std::size_t index, Item item)
    {
        edit<Item>(index, [&](Item& entry) {
            entry = std::move(item);
            return true;
        });
    }

    // Both return whether there was anything to do.
    template <class Item>
    [[nodiscard]] bool remove(std::size_t index)
    {
        auto& entries = list<Item>();
        if (index >= entries.size()) return false;
        entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(index));
        markChanged();
        return true;
    }
    template <class Item>
    [[nodiscard]] bool move(std::size_t index, int direction)
    {
        auto& entries = list<Item>();
        // Before the first wraps around to past the last.
        const std::size_t other = direction < 0 ? index - 1 : index + 1;
        if (direction == 0 || index >= entries.size() || other >= entries.size()) return false;
        std::swap(entries[index], entries[other]);
        markChanged();
        return true;
    }

    // Each adds an entry to fill in, with a name of its own.
    void addTexture();
    void addModel();
    void addAnimation();
    void addTile();
    void addSoundSet();
    void addMusicTrack();

    // fileIndex == files.size() appends a file. Files outside the source
    // asset root are imported into custom/audio without overwriting assets.
    [[nodiscard]] bool chooseSoundFile(
        std::size_t soundIndex,
        std::size_t fileIndex,
        const std::filesystem::path& selected);
    [[nodiscard]] std::filesystem::path soundFilePath(std::string_view file) const;

private:
    template <class Item>
    [[nodiscard]] std::vector<Item>& list()
    {
        return std::get<std::vector<Item>>(items_);
    }
    void markChanged();

    std::filesystem::path filePath_;
    std::filesystem::path runtimePath_;
    std::tuple<
        std::vector<AssetManifest::Texture>,
        std::vector<AssetManifest::Model>,
        std::vector<AssetManifest::Animation>,
        std::vector<AssetManifest::TileEntry>,
        std::vector<AssetManifest::SoundSet>,
        std::vector<AssetManifest::MusicTrack>> items_;
    std::string status_;
    bool dirty_ = false;
};

} // namespace sokoban
