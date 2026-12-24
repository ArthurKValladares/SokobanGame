#include "engine/TuningDebugUi.hpp"

#include "engine/DebugUiColors.hpp"
#include "engine/DebugUiWidgets.hpp"
#include "engine/Log.hpp"
#include "engine/Lookup.hpp"
#include "engine/Tuning.hpp"

#include <algorithm>
#include <cctype>
#include <ranges>
#include <span>
#include <string_view>
#include <utility>

namespace sokoban {
namespace {

using debugUi::Label;

// "fogOfWarNoiseScale" in a section with prefix "fogOfWar" reads as
// "Noise Scale".
Label displayName(const tuning::Entry& entry)
{
    std::string_view name = entry.name;
    const std::string_view prefix = entry.section->namePrefix;
    if (name.starts_with(prefix) && name.size() > prefix.size()) name.remove_prefix(prefix.size());
    Label label;
    for (const char character : name) {
        const auto letter = static_cast<unsigned char>(character);
        if (label.empty()) {
            label.append("%c", std::toupper(letter));
        } else {
            label.append(std::isupper(letter) ? " %c" : "%c", character);
        }
    }
    return label;
}

void drawEntry(tuning::Entry& entry)
{
    ImGui::PushID(entry.name.data(), entry.name.data() + entry.name.size());
    const Label label = displayName(entry);
    switch (entry.kind) {
    case tuning::Kind::Float:
        ImGui::DragFloat(label, static_cast<float*>(entry.value),
            std::max((entry.maximum - entry.minimum) / 500.0f, 0.0001f),
            entry.minimum, entry.maximum, "%.4g", ImGuiSliderFlags_AlwaysClamp);
        break;
    case tuning::Kind::UInt: {
        const auto minimum = static_cast<uint32_t>(entry.minimum);
        const auto maximum = static_cast<uint32_t>(entry.maximum);
        ImGui::SliderScalar(label, ImGuiDataType_U32, entry.value, &minimum, &maximum, "%u",
            ImGuiSliderFlags_AlwaysClamp);
        break;
    }
    case tuning::Kind::Color3:
        ImGui::ColorEdit3(label, &static_cast<Vec3*>(entry.value)->x, ImGuiColorEditFlags_Float);
        break;
    }
    if (tuning::modified(entry)) {
        ImGui::SameLine();
        if (ImGui::SmallButton("Revert")) tuning::revert(entry);
        debugUi::tooltip("Back to the value in the header.");
    }
    ImGui::PopID();
}

auto entriesOf(const tuning::Section& section)
{
    return tuning::entries() |
        std::views::filter([&section](const tuning::Entry& entry) { return entry.section == &section; });
}

} // namespace

TuningDebugUi::TuningDebugUi(std::filesystem::path sourceRoot)
    : sourceRoot_(std::move(sourceRoot))
{
}

void TuningDebugUi::save(const tuning::Section& section, std::size_t modifiedCount)
{
    const tuning::SaveResult result = tuning::saveToSource(sourceRoot_, section);
    statusIsError_ = !result.errors.empty();
    if (statusIsError_) {
        status_ = "Save failed: " + result.errors.front();
        log::error(log::Category::Editor) << status_;
    } else {
        status_ = "Saved " + std::to_string(modifiedCount) + " value(s) to " + std::string(section.sourceFile) + ".";
        log::info(log::Category::Editor) << status_;
    }
}

void TuningDebugUi::drawSection(const tuning::Section& section)
{
    auto entries = entriesOf(section);
    const auto modifiedCount = static_cast<std::size_t>(std::ranges::count_if(entries, tuning::modified));
    Label header("%.*s", static_cast<int>(section.title.size()), section.title.data());
    if (modifiedCount != 0) header.append(" (%zu unsaved)", modifiedCount);
    header.append("%s", "###section");
    if (!ImGui::CollapsingHeader(header, ImGuiTreeNodeFlags_DefaultOpen)) return;

    if (debugUi::button("Save to header", modifiedCount != 0)) save(section, modifiedCount);
    ImGui::SameLine();
    if (debugUi::button("Revert all", modifiedCount != 0)) std::ranges::for_each(entries, tuning::revert);
    ImGui::SameLine();
    debugUi::note(section.sourceFile);
    std::ranges::for_each(entries, drawEntry);
}

void TuningDebugUi::draw()
{
    ImGui::TextWrapped("Values apply immediately. Save writes a section's edited values "
        "into its header, where they become the defaults of the next build.");
    if (!status_.empty()) {
        if (statusIsError_) {
            ImGui::TextColored(debugUiColors::error(), "%s", status_.c_str());
        } else {
            debugUi::paragraph(status_);
        }
    }

    const std::span entries = tuning::entries();
    if (entries.empty()) ImGui::TextDisabled("No tunable values are registered.");
    for (std::size_t index = 0; index < entries.size(); ++index) {
        // A section is drawn whole at the first of its entries.
        const tuning::Section* section = entries[index].section;
        if (contains(entries.first(index), section, &tuning::Entry::section)) continue;
        ImGui::PushID(section);
        drawSection(*section);
        ImGui::PopID();
    }
}

} // namespace sokoban
