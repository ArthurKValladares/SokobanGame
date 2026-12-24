#include "engine/LogDebugUi.hpp"

#include "engine/DebugUiColors.hpp"
#include "engine/DebugUiWidgets.hpp"
#include "engine/ui/UiTextEdit.hpp"

#include <algorithm>
#include <ctime>
#include <string>
#include <string_view>

namespace sokoban {
namespace {

using debugUi::count;
using debugUi::Label;

ImVec4 levelColor(log::Level level)
{
    switch (level) {
    case log::Level::Debug: return ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
    case log::Level::Info: break;
    case log::Level::Warning: return debugUiColors::warning();
    case log::Level::Error: return debugUiColors::error();
    }
    return ImGui::GetStyleColorVec4(ImGuiCol_Text);
}

Label timeLabel(std::chrono::system_clock::time_point time)
{
    const std::time_t seconds = std::chrono::system_clock::to_time_t(time);
    std::tm local {};
#if defined(_WIN32)
    localtime_s(&local, &seconds);
#else
    localtime_r(&seconds, &local);
#endif
    const auto milliseconds =
        std::chrono::duration_cast<std::chrono::milliseconds>(time.time_since_epoch()) % std::chrono::seconds(1);
    return Label("%02d:%02d:%02d.%03lld", local.tm_hour, local.tm_min, local.tm_sec,
        static_cast<long long>(milliseconds.count()));
}

void appendLine(std::string& text, const log::Entry& entry)
{
    text.append("[").append(timeLabel(entry.timestamp)).append("] [");
    text.append(log::levelName(entry.level)).append("] [");
    text.append(log::categoryName(entry.category)).append("] ");
    text.append(entry.message).append("\n");
}

// Only the first line; the tooltip has the rest.
void drawMessage(const log::Entry& entry)
{
    const std::string_view message = entry.message;
    const std::size_t lineEnd = message.find_first_of("\r\n");
    debugUi::text(message.substr(0, lineEnd));
    bool hovered = ImGui::IsItemHovered();
    if (lineEnd != std::string_view::npos) {
        ImGui::SameLine(0.0f, 4.0f);
        ImGui::TextDisabled("[multiline]");
        hovered |= ImGui::IsItemHovered();
    }
    if (!hovered) return;
    ImGui::SetTooltip("Double-click to copy\n%s", entry.message.c_str());
    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        std::string line;
        appendLine(line, entry);
        ImGui::SetClipboardText(line.c_str());
    }
}

void drawDiagnostics(const log::Diagnostics& diagnostics)
{
    if (diagnostics.droppedMessages != 0 || diagnostics.fileSinkFailures != 0 ||
        diagnostics.fileRotationFailures != 0) {
        ImGui::TextColored(debugUiColors::warning(), "Dropped %llu | Sink failures %llu | Rotation failures %llu",
            count(diagnostics.droppedMessages), count(diagnostics.fileSinkFailures),
            count(diagnostics.fileRotationFailures));
        return;
    }
    ImGui::TextDisabled("File sink: %s | Writer: %s | Flushes: %llu",
        diagnostics.fileSinkOpen ? "open" : "closed",
        diagnostics.writerActive ? "active" : diagnostics.writerRunning ? "idle" : "stopped",
        count(diagnostics.flushes));
}

} // namespace

LogDebugUi::LogDebugUi()
{
    enabledLevels_.fill(true);
    enabledCategories_.fill(true);
}

bool LogDebugUi::refresh()
{
    if (paused_ || !log::updateHistory(history_)) return false;
    scrollToBottom_ = autoScroll_;
    return true;
}

bool LogDebugUi::drawFilters()
{
    ImGui::SetNextItemWidth(300.0f);
    bool changed = ImGui::InputTextWithHint(
        "##LogSearch", "Search messages, levels, or categories", search_.data(), search_.size());
    ImGui::SameLine();
    if (ImGui::Checkbox("Pause", &paused_)) changed |= refresh();
    ImGui::SameLine();
    if (ImGui::Checkbox("Auto-scroll", &autoScroll_) && autoScroll_) scrollToBottom_ = true;

    ImGui::TextUnformatted("Levels:");
    for (std::size_t index = 0; index < enabledLevels_.size(); ++index) {
        const auto level = static_cast<log::Level>(index);
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Text, levelColor(level));
        changed |= ImGui::Checkbox(log::levelName(level).data(), &enabledLevels_[index]);
        ImGui::PopStyleColor();
    }

    const auto enabled = std::ranges::count(enabledCategories_, true);
    ImGui::SetNextItemWidth(180.0f);
    if (ImGui::BeginCombo("Category", enabled == std::ssize(enabledCategories_) ? "All categories"
            : Label("%d of %d categories", static_cast<int>(enabled), static_cast<int>(enabledCategories_.size())))) {
        const bool all = ImGui::Button("All");
        ImGui::SameLine();
        const bool none = ImGui::Button("None");
        if (all || none) enabledCategories_.fill(all);
        changed |= all || none;
        ImGui::Separator();
        for (std::size_t index = 0; index < enabledCategories_.size(); ++index) {
            changed |= ImGui::Checkbox(log::categoryName(static_cast<log::Category>(index)).data(),
                &enabledCategories_[index]);
        }
        ImGui::EndCombo();
    }
    return changed;
}

void LogDebugUi::updateVisible()
{
    visible_.clear();
    for (std::size_t index = 0; index < history_.entries.size(); ++index) {
        const log::Entry& entry = history_.entries[index];
        const std::array<std::string_view, 3> fields {
            entry.message, log::levelName(entry.level), log::categoryName(entry.category) };
        if (enabledLevels_[static_cast<std::size_t>(entry.level)] &&
            enabledCategories_[static_cast<std::size_t>(entry.category)] &&
            matchesSearchTerms(fields, search_.data())) {
            visible_.push_back(index);
        }
    }
}

void LogDebugUi::drawActions()
{
    if (ImGui::Button("Copy visible")) {
        std::string text;
        for (const std::size_t index : visible_) appendLine(text, history_.entries[index]);
        ImGui::SetClipboardText(text.c_str());
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear")) {
        log::clearHistory();
        history_.entries.clear();
        visible_.clear();
    }
    ImGui::SameLine();
    if (ImGui::Button("Flush sinks")) log::flush();
}

void LogDebugUi::drawEntries()
{
    constexpr ImGuiTableFlags flags = ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_BordersInnerV |
        ImGuiTableFlags_Resizable | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY |
        ImGuiTableFlags_SizingFixedFit;
    if (!ImGui::BeginTable("LogEntries", 4, flags)) return;
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Time", ImGuiTableColumnFlags_WidthFixed, 92.0f);
    ImGui::TableSetupColumn("Level", ImGuiTableColumnFlags_WidthFixed, 58.0f);
    ImGui::TableSetupColumn("Category", ImGuiTableColumnFlags_WidthFixed, 78.0f);
    ImGui::TableSetupColumn("Message", ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ImGui::TableHeadersRow();

    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(visible_.size()));
    while (clipper.Step()) {
        for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
            const log::Entry& entry = history_.entries[visible_[static_cast<std::size_t>(row)]];
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(timeLabel(entry.timestamp));
            ImGui::TableNextColumn();
            ImGui::TextColored(levelColor(entry.level), "%s", log::levelName(entry.level).data());
            ImGui::TableNextColumn();
            debugUi::text(log::categoryName(entry.category));
            ImGui::TableNextColumn();
            drawMessage(entry);
        }
    }
    if (scrollToBottom_) {
        ImGui::SetScrollY(ImGui::GetScrollMaxY());
        scrollToBottom_ = false;
    }
    ImGui::EndTable();
}

void LogDebugUi::draw()
{
    bool changed = refresh();
    changed |= drawFilters();
    if (changed) updateVisible();
    ImGui::SameLine();
    drawActions();

    const log::Diagnostics diagnostics = log::diagnostics();
    ImGui::Text("%zu visible / %zu retained | Queue %zu/%zu | Written %llu | Filtered %llu",
        visible_.size(), history_.entries.size(), diagnostics.queuedMessages, diagnostics.queueCapacity,
        count(diagnostics.writtenMessages), count(diagnostics.filteredMessages));
    drawDiagnostics(diagnostics);
    drawEntries();
}

} // namespace sokoban
