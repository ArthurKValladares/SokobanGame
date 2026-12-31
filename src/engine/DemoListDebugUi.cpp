#include "engine/DemoListDebugUi.hpp"

#include "engine/DebugUiColors.hpp"
#include "engine/DebugUiWidgets.hpp"
#include "engine/DemoList.hpp"
#include "engine/Lookup.hpp"
#include "engine/PathText.hpp"
#include "engine/ui/UiTextEdit.hpp"

#include <imgui.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cstdlib>
#include <exception>
#include <utility>

namespace sokoban {
namespace {

using debugUi::button;
using debugUi::Label;
using debugUi::smallButton;

// What was pressed among the groups or levels, to do once they are drawn.
struct Edit {
    enum class Kind { None, Up, Down, Remove, MoveToGroup };
    Kind kind = Kind::None;
    std::size_t group = 0;
    std::optional<std::size_t> level;
    std::size_t target = 0;
};

template <class T>
void reorder(std::vector<T>& list, std::size_t index, Edit::Kind kind)
{
    if (kind == Edit::Kind::Remove) list.erase(list.begin() + static_cast<std::ptrdiff_t>(index));
    else std::swap(list[index], list[kind == Edit::Kind::Up ? index - 1 : index + 1]);
}

} // namespace

struct DemoListDebugUi::Impl {
    explicit Impl(const std::filesystem::path& repository)
        : file(repository / "demo" / "demo.json")
        , fileText(pathText(file))
        , script(repository / "tools" / "build_demo.ps1")
    {
        reload();
    }

    struct Choice {
        Level level;
        std::string label;
    };

    const std::filesystem::path file;
    const std::string fileText;
    const std::filesystem::path script;

    DemoList draft;
    DemoList saved;
    // Why the list can be neither saved nor packaged as it is, or nothing.
    // Worked out again when the list changes.
    std::string saveProblem;
    std::string buildProblem;

    std::vector<Choice> choices;
    bool choicesListed = false;
    std::string filter;
    std::size_t targetGroup = 0;
    bool hideUsed = false;

    std::string status;
    bool statusError = false;

    void setStatus(std::string text, bool error = false)
    {
        status = std::move(text);
        statusError = error;
    }

    void changed()
    {
        saveProblem = demoListProblem(draft, false);
        buildProblem = demoListProblem(draft, true);
        if (buildProblem.empty() && choicesListed) {
            for (const DemoGroup& group : draft.groups) {
                for (const DemoLevel& level : group.levels) {
                    if (find(level.puzzle) == nullptr) {
                        buildProblem = "The level '" + level.originalName + "' is not in the Maker any more.";
                    }
                }
            }
        }
        targetGroup = std::min(targetGroup, draft.groups.empty() ? 0 : draft.groups.size() - 1);
    }

    [[nodiscard]] const Choice* find(std::string_view puzzle) const
    {
        const auto found = std::ranges::find_if(choices,
            [&](const Choice& choice) { return choice.level.puzzle == puzzle; });
        return found == choices.end() ? nullptr : &*found;
    }

    void reload()
    {
        try {
            saved = std::filesystem::exists(file) ? loadDemoList(file) : DemoList {};
            draft = saved;
            setStatus({});
        } catch (const std::exception& error) {
            setStatus(error.what(), true);
        }
        changed();
    }

    void save()
    {
        try {
            saveDemoList(file, draft);
            saved = draft;
            setStatus("Saved.");
        } catch (const std::exception& error) {
            setStatus("Could not save the list: " + std::string(error.what()), true);
        }
    }

    void build()
    {
#ifdef _WIN32
        // In a window of its own, which stays open to show how it went.
        const std::wstring command = L"start \"Sokoban demo\" powershell -NoExit -ExecutionPolicy Bypass -File \"" +
            script.wstring() + L"\"";
        if (_wsystem(command.c_str()) != 0) setStatus("Could not start tools\\build_demo.ps1.", true);
        else setStatus("The demo is being made in another window.");
#else
        setStatus("Run tools/build_demo.ps1 on Windows to make the demo.");
#endif
    }

    void list(const std::function<std::vector<Level>()>& levels)
    {
        choicesListed = true;
        choices.clear();
        try {
            for (Level& level : levels()) {
                std::string label = level.name;
                if (level.number) label += " (puzzle " + std::to_string(*level.number) + ")";
                choices.push_back({ std::move(level), std::move(label) });
            }
        } catch (const std::exception& error) {
            setStatus("Could not list the levels: " + std::string(error.what()), true);
        }
        std::ranges::stable_sort(choices, [](const Choice& a, const Choice& b) {
            const auto order = [](const Choice& choice) {
                return std::pair(!choice.level.number.has_value(), choice.level.number.value_or(0));
            };
            return order(a) < order(b);
        });
        // The levels can have been renamed since.
        for (DemoList* each : { &draft, &saved }) {
            for (DemoGroup& group : each->groups) {
                for (DemoLevel& level : group.levels) {
                    if (const Choice* choice = find(level.puzzle)) level.originalName = choice->level.name;
                }
            }
        }
        changed();
    }

    void drawFile()
    {
        if (ImGui::InputText("Title of the demo", &draft.title)) changed();
        const bool edited = draft != saved;
        if (button("Save", edited && saveProblem.empty())) save();
        ImGui::SameLine();
        if (button("Revert", edited)) {
            draft = saved;
            setStatus({});
            changed();
        }
        ImGui::SameLine();
        if (button("Build demo", !edited && buildProblem.empty())) build();
        debugUi::tooltip("Runs tools\\build_demo.ps1 in another window. It makes one zip file to send to people. "
                         "Save the list first.", ImGuiHoveredFlags_AllowWhenDisabled);
        ImGui::SameLine();
        debugUi::note(edited ? "Unsaved changes" : "Saved");
        const std::string& problem = saveProblem.empty() ? buildProblem : saveProblem;
        if (!problem.empty()) ImGui::TextColored(debugUiColors::warning(), "%s", problem.c_str());
        if (!status.empty()) {
            if (statusError) ImGui::TextColored(debugUiColors::warning(), "%s", status.c_str());
            else debugUi::paragraph(status);
        }
        debugUi::note(fileText);
    }

    // The buttons that move an entry of a list and take it out.
    static void drawOrderButtons(Edit& edit, std::size_t count, std::size_t group, std::optional<std::size_t> level)
    {
        const std::size_t index = level.value_or(group);
        const auto offer = [&](const char* label, Edit::Kind kind, bool enabled) {
            if (smallButton(label, enabled)) edit = { .kind = kind, .group = group, .level = level };
        };
        offer("Up", Edit::Kind::Up, index > 0);
        ImGui::SameLine();
        offer("Down", Edit::Kind::Down, index + 1 < count);
        ImGui::SameLine();
        offer("Remove", Edit::Kind::Remove, true);
    }

    void drawLevels(std::size_t groupIndex, Edit& edit)
    {
        DemoGroup& group = draft.groups[groupIndex];
        if (group.levels.empty()) {
            debugUi::note("No levels yet. Add some from the list below.");
            return;
        }
        if (!ImGui::BeginTable("Levels", 4, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp)) return;
        ImGui::TableSetupColumn("Name in the demo", ImGuiTableColumnFlags_WidthStretch, 3.0f);
        ImGui::TableSetupColumn("Level", ImGuiTableColumnFlags_WidthStretch, 2.5f);
        ImGui::TableSetupColumn("Group", ImGuiTableColumnFlags_WidthStretch, 1.5f);
        ImGui::TableSetupColumn("Order", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableHeadersRow();
        for (std::size_t index = 0; index < group.levels.size(); ++index) {
            DemoLevel& level = group.levels[index];
            ImGui::PushID(level.number);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-1.0f);
            if (ImGui::InputText("##Name", &level.name)) changed();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            if (const Choice* choice = find(level.puzzle)) debugUi::note(choice->label);
            else ImGui::TextColored(debugUiColors::warning(), "%s (deleted)", level.originalName.c_str());
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-1.0f);
            const auto target = debugUi::combo("##Group", group.name.c_str(), draft.groups.size(), groupIndex,
                [&](std::size_t each) { return draft.groups[each].name.c_str(); });
            if (target && *target != groupIndex) {
                edit = { .kind = Edit::Kind::MoveToGroup, .group = groupIndex, .level = index, .target = *target };
            }
            ImGui::TableNextColumn();
            drawOrderButtons(edit, group.levels.size(), groupIndex, index);
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    void drawGroups()
    {
        ImGui::SeparatorText("Levels of the demo");
        Edit edit;
        for (std::size_t index = 0; index < draft.groups.size(); ++index) {
            DemoGroup& group = draft.groups[index];
            ImGui::PushID(static_cast<int>(index));
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.5f);
            if (ImGui::InputText("##GroupName", &group.name)) changed();
            ImGui::SameLine();
            ImGui::TextDisabled("Group %zu, %zu levels", index + 1, group.levels.size());
            ImGui::SameLine();
            drawOrderButtons(edit, draft.groups.size(), index, std::nullopt);
            ImGui::Indent();
            drawLevels(index, edit);
            ImGui::Unindent();
            ImGui::Spacing();
            ImGui::PopID();
        }
        if (ImGui::Button("Add group")) {
            draft.groups.push_back({ .name = "Group " + std::to_string(draft.groups.size() + 1), .levels = {} });
            targetGroup = draft.groups.size() - 1;
            changed();
        }
        if (edit.kind == Edit::Kind::None) return;
        if (edit.kind == Edit::Kind::MoveToGroup) {
            auto& from = draft.groups[edit.group].levels;
            draft.groups[edit.target].levels.push_back(std::move(from[*edit.level]));
            from.erase(from.begin() + static_cast<std::ptrdiff_t>(*edit.level));
        } else if (edit.level) {
            reorder(draft.groups[edit.group].levels, *edit.level, edit.kind);
        } else {
            reorder(draft.groups, edit.group, edit.kind);
        }
        changed();
    }

    void drawChoices(const std::function<std::vector<Level>()>& levels)
    {
        ImGui::SeparatorText("Add levels");
        if (draft.groups.empty()) {
            debugUi::note("Add a group first.");
            return;
        }
        if (const auto group = debugUi::combo("Add to", draft.groups[targetGroup].name.c_str(), draft.groups.size(),
                targetGroup, [&](std::size_t each) { return draft.groups[each].name.c_str(); })) {
            targetGroup = *group;
        }
        ImGui::InputTextWithHint("Search", "a name or a puzzle number", &filter);
        ImGui::Checkbox("Hide levels that are in the demo", &hideUsed);
        ImGui::SameLine();
        if (ImGui::Button("Refresh")) list(levels);
        debugUi::tooltip("Lists the Maker's levels again.");
        const Choice* added = nullptr;
        if (ImGui::BeginChild("AllLevels", { 0.0f, 320.0f }, ImGuiChildFlags_Borders)) {
            for (const Choice& choice : choices) {
                const bool used = draft.uses(choice.level.puzzle);
                if ((used && hideUsed) || !matchesSearchTerms(choice.label, filter)) continue;
                ImGui::PushID(choice.level.puzzle.c_str());
                if (smallButton(used ? "Added" : " Add ", !used)) added = &choice;
                ImGui::SameLine();
                if (used) debugUi::note(choice.label);
                else debugUi::text(choice.label);
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
        if (added != nullptr) {
            draft.add(targetGroup, added->level.puzzle, added->level.name);
            changed();
        }
    }
};

DemoListDebugUi::DemoListDebugUi(const std::filesystem::path& repository)
    : impl_(std::make_unique<Impl>(repository))
{
}

DemoListDebugUi::~DemoListDebugUi() = default;

bool DemoListDebugUi::dirty() const { return impl_->draft != impl_->saved; }

void DemoListDebugUi::draw(const std::function<std::vector<Level>()>& levels)
{
    if (!impl_->choicesListed) impl_->list(levels);
    ImGui::PushID(this);
    ImGui::TextWrapped("Choose the levels of the demo, put them in groups, and name them as the players will see them.");
    impl_->drawFile();
    impl_->drawGroups();
    impl_->drawChoices(levels);
    ImGui::PopID();
}

} // namespace sokoban
