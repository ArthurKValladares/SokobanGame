#include "engine/PuzzleEditor.hpp"

#include "engine/AuthoredRecords.hpp"
#include "engine/EditorParts.hpp"
#include "engine/TileTypes.hpp"
#include "engine/render/GroundSplatNames.hpp"

#include <algorithm>
#include <exception>
#include <string>
#include <utility>

// The splat maps that ground is painted with, and the rock under each tile.
namespace sokoban {

GroundRock PuzzleEditor::selectedGroundRock() const
{
    if (document_.selectedGroundRock) return *document_.selectedGroundRock;
    return document_.groundSplats.empty() ? GroundRock {} : document_.groundSplats.front().rock();
}

GroundRock PuzzleEditor::groundRockAt(GridPosition3 cell) const
{
    return Puzzle::groundRockAt(document_.groundSplats, document_.groundPaint, cell);
}

bool PuzzleEditor::applySelectedGroundRock(bool cliffs)
{
    endStroke();
    auto before = captureBeforeDocumentChange();
    const GroundRock rock = selectedGroundRock();
    bool changed = false;
    authored::forEachCell(document_.layers, [&](GridPosition3 cell, char symbol) {
        const auto tile = charToTileType(symbol).value_or(TileType::Air);
        if (!tileTypeHasSplatTop(tile) || tileTypeIsGround(tile) == cliffs ||
            groundRockAt(cell).sameLook(rock)) return;
        editorParts::assignGroundRock(document_, cell, rock);
        changed = true;
    });
    if (!changed) return false;
    pendingMove_.reset();
    recordDocumentChange(std::move(before));
    return true;
}

Puzzle::GroundSplat PuzzleEditor::defaultGroundSplat()
{
    return {
        .name = "Ground",
        .base = std::string(groundSplatBaseTextureName),
        .detail = std::string(groundSplatDetailTextureName),
        .mask = std::string(groundSplatMapTextureName),
    };
}

std::optional<std::size_t> PuzzleEditor::selectedGroundSplatIndex() const
{
    const auto& maps = document_.groundSplats;
    if (maps.empty()) return std::nullopt;
    const auto found = std::ranges::find(maps, selectedGroundSplatName_, &Puzzle::GroundSplat::name);
    return found == maps.end() ? 0 : static_cast<std::size_t>(found - maps.begin());
}

const Puzzle::GroundSplat* PuzzleEditor::selectedGroundSplat() const
{
    return editorParts::entryAt(document_.groundSplats, selectedGroundSplatIndex());
}

void PuzzleEditor::selectGroundSplat(std::size_t index)
{
    if (index >= document_.groundSplats.size()) return;
    endStroke();
    selectedGroundSplatName_ = document_.groundSplats[index].name;
}

void PuzzleEditor::setGroundAssignmentPainting(bool enabled)
{
    endStroke();
    groundAssignmentPainting_ = enabled && selectedGroundSplat();
    if (!groundAssignmentPainting_) return;
    document_.editingDocument = true;
    showGroundAssignmentColors_ = true;
}

bool PuzzleEditor::groundSplatsUsable(const Puzzle::Definition& candidate)
{
    try {
        Puzzle::validateGroundSplats(candidate, "editor ground splats");
        return true;
    } catch (const std::exception& error) {
        return refuse(error.what());
    }
}

bool PuzzleEditor::addGroundSplat(Puzzle::GroundSplat splat)
{
    Puzzle::Definition candidate = document_;
    candidate.groundSplats.push_back(std::move(splat));
    return groundSplatsUsable(candidate) && edit([&] {
        document_.groundSplats = std::move(candidate.groundSplats);
        selectedGroundSplatName_ = document_.groundSplats.back().name;
    });
}

bool PuzzleEditor::updateGroundSplat(std::size_t index, const Puzzle::GroundSplat& splat)
{
    if (index >= document_.groundSplats.size() || document_.groundSplats[index] == splat) return false;
    Puzzle::Definition candidate = document_;
    const std::string oldName = std::exchange(candidate.groundSplats[index], splat).name;
    for (Puzzle::GroundPaint& paint : candidate.groundPaint) {
        if (paint.splat == oldName) paint.splat = splat.name;
    }
    return groundSplatsUsable(candidate) && edit([&] {
        document_.groundSplats = std::move(candidate.groundSplats);
        document_.groundPaint = std::move(candidate.groundPaint);
        if (selectedGroundSplatName_ == oldName) selectedGroundSplatName_ = splat.name;
    });
}

bool PuzzleEditor::removeGroundSplat(std::size_t index)
{
    if (index >= document_.groundSplats.size()) return false;
    // Keep a default for all unassigned ground. Deleting an additional map
    // returns its tiles to that default without changing their geometry.
    if (index == 0) {
        return refuse("The first splat map is the default for unpainted ground. Edit it instead.");
    }
    return edit([&] {
        const std::string name = document_.groundSplats[index].name;
        // Losing the map must not change the rock a tile stands on. That can
        // erase a tile's record, so this goes through them from the end.
        for (std::size_t at = document_.groundPaint.size(); at-- > 0;) {
            Puzzle::GroundPaint& paint = document_.groundPaint[at];
            if (paint.splat != name) continue;
            const GridPosition3 cell = paint.cell;
            const GroundRock rock = groundRockAt(cell);
            paint.splat.clear();
            editorParts::assignGroundRock(document_, cell, rock);
        }
        document_.groundSplats.erase(document_.groundSplats.begin() + static_cast<std::ptrdiff_t>(index));
    });
}

bool PuzzleEditor::paintGroundSplat(GridPosition3 cell)
{
    const Puzzle::GroundSplat* splat = selectedGroundSplat();
    if (!splat || !tileTypeHasSplatTop(authoredTileAt(cell)) ||
        splat == Puzzle::groundSplatAt(document_.groundSplats, document_.groundPaint, cell)) return false;
    return edit([&] {
        // A map paints the top; the rock under it stays what it was.
        const GroundRock rock = groundRockAt(cell);
        auto* paint = editorParts::recordAt(document_.groundPaint, cell);
        if (!paint) paint = &document_.groundPaint.emplace_back(Puzzle::GroundPaint { .cell = cell });
        const bool isDefault = splat == &document_.groundSplats.front();
        paint->splat = isDefault ? std::string() : splat->name;
        editorParts::assignGroundRock(document_, cell, rock);
    });
}

bool PuzzleEditor::remapGroundSplatMask(const std::filesystem::path& path,
    const std::optional<Puzzle::GroundSplat>& before, const Puzzle::GroundSplat& after)
{
    const std::filesystem::path key = documentKey(path);
    if (key.empty()) return false;
    bool changed = false;
    const auto remap = [&](Puzzle::Definition& content) {
        changed |= editorParts::remapGroundSplat(content.groundSplats, before, after);
    };
    if (const auto saved = savedDocuments_.find(key); saved != savedDocuments_.end()) {
        remap(saved->second.content);
    }
    reviseEveryVersion([&](DocumentVersion& version) {
        if (version.loadedPath == key) remap(version);
    });
    if (changed) trimHistory();
    return changed;
}

} // namespace sokoban
