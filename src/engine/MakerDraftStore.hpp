#pragma once

#include "engine/Puzzle.hpp"
#include "engine/OverworldMap.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace sokoban {

class MakerDraftStore {
public:
    static constexpr std::size_t maxNameBytes = 64;

    class NameExists : public std::runtime_error {
    public:
        NameExists()
            : std::runtime_error("A draft with this name already exists.")
        {
        }
    };

    struct DraftVersion {
        std::filesystem::file_time_type modified;
        std::uintmax_t bytes;

        bool operator==(const DraftVersion&) const = default;
    };

    struct SavedPuzzle {
        std::string id;
        std::string name;
        std::optional<std::string> legacyName;
        bool defaultPuzzle = false;
        std::string importKey {};
        std::optional<PuzzleId> soundtrack {};
        // Fingerprint of the shipped board this copy was made from. While the
        // saved board still matches it, nobody has edited the copy.
        std::string importBoard {};

        bool operator==(const SavedPuzzle&) const = default;
    };

    // Persists a campaign binding after name and identity resolution, before
    // making the draft visible to other readers.
    using BindPuzzle = std::function<void(const SavedPuzzle&)>;

    explicit MakerDraftStore(std::filesystem::path root);
    MakerDraftStore(std::filesystem::path puzzleRoot, std::filesystem::path overworldRoot);

    [[nodiscard]] std::vector<std::string> list() const;
    // Retired names reserve older name-only selector references after deletion.
    [[nodiscard]] std::vector<SavedPuzzle> listPuzzles(
        std::vector<std::string>* retiredNames = nullptr) const;
    [[nodiscard]] std::optional<SavedPuzzle> findPuzzleByName(
        std::string_view name) const;
    [[nodiscard]] std::optional<SavedPuzzle> findPuzzleById(
        std::string_view id) const;
    [[nodiscard]] std::optional<SavedPuzzle> findImportedPuzzle(std::string_view sourceKey) const;
    [[nodiscard]] bool puzzleRetired(std::string_view id) const;
    [[nodiscard]] bool importRetired(std::string_view sourceKey) const;
    // Re-importing the same source preserves its identity, name and local edits.
    SavedPuzzle importPuzzle(std::string_view sourceKey, std::string_view preferredId,
        std::string_view name, const Puzzle::Definition& definition, bool defaultPuzzle = false,
        std::optional<PuzzleId> soundtrack = {}, const BindPuzzle& bind = {}) const;
    // Bring the copy of a shipped puzzle up to date with a new shipped board,
    // unless it was edited. Returns true when the board was replaced.
    bool refreshImportedPuzzle(std::string_view sourceKey, const Puzzle::Definition& definition) const;
    // Legacy links resolve against the old name's original identity before
    // looking for a current display name. An explicit ID never falls back.
    [[nodiscard]] std::optional<SavedPuzzle> resolvePuzzle(
        std::optional<std::string_view> id,
        std::optional<std::string_view> legacyName) const;
    SavedPuzzle save(
        std::string_view name,
        const Puzzle::Definition& definition,
        bool overwrite = false) const;
    SavedPuzzle saveById(
        std::string_view id,
        const Puzzle::Definition& definition) const;
    SavedPuzzle renamePuzzle(std::string_view id, std::string_view name) const;
    void deletePuzzle(std::string_view id) const;
    [[nodiscard]] std::vector<SavedPuzzle> archivedPuzzles() const;
    SavedPuzzle restoreArchivedPuzzle(std::string_view id,
        const Puzzle::Definition* sourceFallback = nullptr, const BindPuzzle& bind = {}) const;
    void purgeArchivedPuzzle(std::string_view id) const;
    [[nodiscard]] std::string expectedImportId(std::string_view sourceKey) const;
    [[nodiscard]] Puzzle::Definition load(std::string_view name) const;
    [[nodiscard]] Puzzle::Definition loadById(std::string_view id) const;
    [[nodiscard]] std::optional<DraftVersion> draftVersion(
        std::string_view name) const;
    [[nodiscard]] std::optional<DraftVersion> draftVersionById(
        std::string_view id) const;

    [[nodiscard]] std::vector<std::string> listOverworlds() const;
    void saveOverworld(
        std::string_view name,
        const OverworldDraftOverride& draft,
        bool overwrite = false) const;
    void renameOverworld(std::string_view oldName, std::string_view newName)
        const;
    void deleteOverworld(std::string_view name) const;
    [[nodiscard]] OverworldDraftOverride loadOverworld(
        std::string_view name) const;

private:
    std::filesystem::path root_;
    std::filesystem::path overworldRoot_;
};

} // namespace sokoban
