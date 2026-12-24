#include "engine/PuzzleEditor.hpp"

#include "engine/AuthoredRecords.hpp"

#include <algorithm>
#include <limits>
#include <string>
#include <utility>

// Undo and redo: strokes that are one edit, and how much of the past is kept.
namespace sokoban {
namespace {

std::size_t addBytes(std::size_t left, std::size_t right)
{
    const auto most = std::numeric_limits<std::size_t>::max();
    return right > most - left ? most : left + right;
}

} // namespace

bool PuzzleEditor::beginStroke()
{
    if (strokeBefore_) return false;
    strokeBefore_ = captureDocumentSnapshot();
    strokeChanges_ = 0;
    return true;
}

bool PuzzleEditor::endStroke()
{
    if (!strokeBefore_) return false;
    DocumentVersion before = std::move(*strokeBefore_);
    const std::size_t changes = strokeChanges_;
    discardStroke();
    if (changes == 0) return false;
    if (changes > 1) document_.status = "Edited " + std::to_string(changes) + " cells in one stroke.";
    recordDocumentChange(std::move(before));
    return true;
}

void PuzzleEditor::discardStroke()
{
    strokeBefore_.reset();
    strokeChanges_ = 0;
}

bool PuzzleEditor::tryUndoEdit()
{
    endStroke();
    pendingMove_.reset();
    if (editHistory_.empty()) return false;
    applyDocumentSnapshot(editHistory_.back().before);
    redoHistory_.push_back(std::move(editHistory_.back()));
    editHistory_.pop_back();
    if (editHistory_.empty()) clearHistory(editHistory_);
    document_.status = "Undid editor change.";
    return true;
}

bool PuzzleEditor::tryRedoEdit()
{
    endStroke();
    pendingMove_.reset();
    if (redoHistory_.empty()) return false;
    applyDocumentSnapshot(redoHistory_.back().after);
    editHistory_.push_back(std::move(redoHistory_.back()));
    redoHistory_.pop_back();
    if (redoHistory_.empty()) clearHistory(redoHistory_);
    document_.status = "Redid editor change.";
    return true;
}

bool PuzzleEditor::canUndo() const
{
    return !editHistory_.empty() || strokeChanges_ != 0;
}

bool PuzzleEditor::canRedo() const
{
    return !redoHistory_.empty() && strokeChanges_ == 0;
}

std::optional<PuzzleEditor::DocumentVersion> PuzzleEditor::captureBeforeDocumentChange() const
{
    return historySuppressed_ || strokeBefore_ ? std::nullopt : std::optional(captureDocumentSnapshot());
}

void PuzzleEditor::recordDocumentChange(std::optional<DocumentVersion> before)
{
    if (historySuppressed_) return;
    if (strokeBefore_) {
        // Folded into the stroke's single record by endStroke().
        ++strokeChanges_;
        return;
    }
    if (!before) return;
    if (static_cast<const Puzzle::Definition&>(*before) == document_ &&
        before->filePath == document_.filePath &&
        before->loadedPath == document_.loadedPath &&
        before->requestedWidth == document_.requestedWidth &&
        before->requestedHeight == document_.requestedHeight &&
        before->activeLayer == document_.activeLayer) return;

    EditActionRecord record {
        .before = std::move(*before),
        .after = captureDocumentSnapshot(),
        .sequence = ++historySequence_,
    };
    record.retainedBytes = recordStorageBytes(record);
    if (historyLimits_.maxRecords == 0 || record.retainedBytes > historyLimits_.maxBytes) {
        // The document changed, but retaining this transaction would exceed
        // the whole budget. Older edits cannot be undone across that gap.
        clearHistory();
        return;
    }
    editHistory_.push_back(std::move(record));
    if (!redoHistory_.empty()) clearHistory(redoHistory_);
    trimHistory();
}

void PuzzleEditor::applyDocumentSnapshot(const DocumentVersion& snapshot)
{
    pendingMove_.reset();
    // The seed a document's islands are arranged by is chosen once and is
    // no edit: going back to before it was chosen keeps it.
    const uint32_t islandSeed = document_.backgroundIslands.seed;
    static_cast<DocumentVersion&>(document_) = snapshot;
    if (document_.backgroundIslands.seed == 0) document_.backgroundIslands.seed = islandSeed;
    document_.playingDraft = false;
    document_.editingDocument = true;
}

void PuzzleEditor::setHistoryLimits(HistoryLimits limits)
{
    historyLimits_ = limits;
    trimHistory();
}

PuzzleEditor::HistoryStats PuzzleEditor::historyStats() const
{
    HistoryStats stats;
    const auto add = [&](const EditHistory& undo, const EditHistory& redo) {
        stats.undoRecords += undo.size();
        stats.redoRecords += redo.size();
        for (const auto* history : { &undo, &redo }) {
            for (const EditActionRecord& record : *history) {
                stats.retainedBytes = addBytes(stats.retainedBytes, record.retainedBytes);
            }
        }
    };
    add(editHistory_, redoHistory_);
    for (const auto& [path, draft] : drafts_) add(draft.editHistory, draft.redoHistory);
    return stats;
}

void PuzzleEditor::clearHistory(EditHistory& history)
{
    // Some deque implementations keep all previously allocated blocks after
    // clear/pop. Empty inactive histories should not retain those buffers.
    EditHistory empty;
    history.swap(empty);
}

void PuzzleEditor::clearHistory()
{
    clearHistory(editHistory_);
    clearHistory(redoHistory_);
}

void PuzzleEditor::trimHistory()
{
    for (;;) {
        const HistoryStats stats = historyStats();
        if (stats.undoRecords + stats.redoRecords <= historyLimits_.maxRecords &&
            stats.retainedBytes <= historyLimits_.maxBytes) return;
        EditHistory* oldest = nullptr;
        const auto consider = [&](EditHistory& history) {
            if (!history.empty() &&
                (!oldest || history.front().sequence < oldest->front().sequence)) oldest = &history;
        };
        consider(editHistory_);
        consider(redoHistory_);
        for (auto& [path, draft] : drafts_) {
            consider(draft.editHistory);
            consider(draft.redoHistory);
        }
        if (!oldest) return;
        // Undo's oldest past and redo's farthest future are the boundaries
        // that can be dropped without skipping an intermediate document.
        oldest->pop_front();
        if (oldest->empty()) clearHistory(*oldest);
    }
}

std::size_t PuzzleEditor::snapshotStorageBytes(const DocumentVersion& snapshot)
{
    std::size_t bytes = 0;
    const auto add = [&](std::size_t count, std::size_t elementBytes) {
        const auto most = std::numeric_limits<std::size_t>::max();
        bytes = count > most / elementBytes ? most : addBytes(bytes, count * elementBytes);
    };
    const auto list = [&](const auto& values) { add(values.capacity(), sizeof(values[0])); };
    const auto text = [&](const auto& value) { add(value.capacity() + 1, sizeof(value[0])); };
    list(snapshot.layers);
    for (const auto& layer : snapshot.layers) {
        list(layer);
        for (const auto& row : layer) text(row);
    }
    authored::forEachRecordList([&](auto records) {
        list(snapshot.*records);
        for (const auto& record : snapshot.*records) {
            if constexpr (requires { record.pressurePlates; }) list(record.pressurePlates);
            if constexpr (requires { record.levels; }) list(record.levels);
            if constexpr (requires { record.text; }) text(record.text);
            if constexpr (requires { record.splat; }) text(record.splat);
        }
    });
    list(snapshot.decorations);
    for (const auto& decoration : snapshot.decorations) text(decoration.model);
    list(snapshot.groundSplats);
    for (const auto& splat : snapshot.groundSplats) {
        for (const auto* name : { &splat.name, &splat.base, &splat.detail, &splat.mask,
                 &splat.texture2, &splat.texture3 }) text(*name);
    }
    list(snapshot.linkGroupNames);
    for (const auto& group : snapshot.linkGroupNames) text(group.name);
    text(snapshot.filePath.native());
    text(snapshot.loadedPath.native());
    return bytes;
}

std::size_t PuzzleEditor::recordStorageBytes(const EditActionRecord& record)
{
    auto bytes = addBytes(sizeof(EditActionRecord),
        addBytes(snapshotStorageBytes(record.before), snapshotStorageBytes(record.after)));
    // Unchanged maps share pixels between snapshots. A brush edit retains
    // both versions until the user releases this undo/redo record.
    const auto countReplaced = [&](const DocumentVersion& from, const DocumentVersion& to) {
        for (const auto& map : from.groundSplats) {
            if (map.paintedMask && std::ranges::none_of(to.groundSplats, [&](const auto& other) {
                    return map.paintedMask.sharesImage(other.paintedMask);
                })) bytes = addBytes(bytes, map.paintedMask.image().rgba.size());
        }
    };
    countReplaced(record.before, record.after);
    countReplaced(record.after, record.before);
    return bytes;
}

} // namespace sokoban
