#include "engine/ui/MakerViewParts.hpp"

#include "engine/ArenaText.hpp"
#include "engine/CampaignLibrary.hpp"
#include "engine/EditorTilePalette.hpp"
#include "engine/FrameArray.hpp"
#include "engine/text/CommonText.hpp"
#include "engine/ui/MakerTileGuide.hpp"
#include "engine/ui/UiControls.hpp"
#include "engine/ui/UiDialog.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

namespace sokoban {

using namespace makerView;

namespace {

using Mode = MakerDraftDialogMode;
using Command = MakerDraftDialogAction::Command;
using Tone = uiControls::ButtonTone;

constexpr Vec4 removedTileInk { 0.94f, 0.07f, 0.09f, 1.0f };
constexpr Vec4 addedTileInk { 0.05f, 0.33f, 0.98f, 1.0f };

constexpr UiControlId draftCancelId = 1;
constexpr UiControlId draftSubmitId = 2;
// Each is followed by its increase.
constexpr UiControlId widthDecreaseId = 3;
constexpr UiControlId heightDecreaseId = 5;
constexpr UiControlId discardAutosaveId = 7;
constexpr UiControlId campaignNameId = 8;
// Three each, in the order of BoardResizeSide.
constexpr UiControlId firstColumnSideId = 9;
constexpr UiControlId firstRowSideId = 12;

enum class DialogKind : uint8_t {
    // Type a name or a number.
    Name,
    // Choose from a list with a search field.
    Picker,
    // Set the size of a board.
    Size,
    // Answer a question, some of which take more room.
    Question,
    LongQuestion,
    Campaigns,
};

struct DialogInfo {
    Mode mode;
    DialogKind kind;
    Text title;
    Text submitLabel;
    std::string_view scope;
};

// In the order of the modes.
constexpr std::array dialogs {
    DialogInfo { Mode::Save, DialogKind::Name, MakerText::SaveDraft, CommonText::Save, "Maker Draft Save" },
    DialogInfo { Mode::Load, DialogKind::Picker, MakerText::LoadDraft, MakerText::Load, "Maker Draft Load" },
    DialogInfo { Mode::Overwrite, DialogKind::Question, MakerText::ReplaceDraft, MakerText::Replace,
                 "Maker Draft Overwrite" },
    DialogInfo { Mode::Discard, DialogKind::Question, MakerText::DiscardChanges, MakerText::DiscardAndLoad,
                 "Maker Draft Discard" },
    DialogInfo { Mode::NewDraft, DialogKind::Size, MakerText::NewDraft, MakerText::Create, "Maker New Draft" },
    DialogInfo { Mode::DiscardNew, DialogKind::Question, MakerText::DiscardChanges, MakerText::DiscardAndCreate,
                 "Maker Discard for New Draft" },
    DialogInfo { Mode::ResizeBoard, DialogKind::Size, MakerText::ResizeBoard, MakerText::Resize,
                 "Maker Resize Board" },
    DialogInfo { Mode::ConfirmCrop, DialogKind::Question, MakerText::CropBoard, MakerText::CropAndResize,
                 "Maker Confirm Crop" },
    DialogInfo { Mode::NameLinkGroup, DialogKind::Name, MakerText::NewGroup, MakerText::Create,
                 "Maker New Link Group" },
    DialogInfo { Mode::RenameLinkGroup, DialogKind::Name, MakerText::RenameGroup, CommonText::Rename,
                 "Maker Rename Link Group" },
    DialogInfo { Mode::LecternText, DialogKind::Name, MakerText::LecternText, CommonText::Apply,
                 "Maker Lectern Text" },
    DialogInfo { Mode::SelectorTarget, DialogKind::Picker, MakerText::AttachPuzzle, CommonText::Apply,
                 "Maker Selector Target" },
    DialogInfo { Mode::ConfirmDeleteLayer, DialogKind::LongQuestion, MakerText::DeleteLayer,
                 MakerText::DeleteLayerTitle, "Maker Delete Layer" },
    DialogInfo { Mode::RenameDraft, DialogKind::Name, MakerText::RenamePuzzle, CommonText::Rename,
                 "Maker Rename Draft" },
    DialogInfo { Mode::RecoverAutosave, DialogKind::LongQuestion, MakerText::RecoverAutosave,
                 MakerText::Recover, "Maker Recover Autosave" },
    DialogInfo { Mode::DiscardAutosave, DialogKind::Question, MakerText::DiscardAutosave,
                 MakerText::DiscardAutosaveTitle, "Maker Discard Autosave" },
    DialogInfo { Mode::DeleteDraft, DialogKind::LongQuestion, MakerText::DeletePuzzle, CommonText::Delete,
                 "Maker Delete Draft" },
    DialogInfo { Mode::Campaigns, DialogKind::Campaigns, MakerText::Campaigns, {}, "Maker Campaigns" },
    DialogInfo { Mode::OpenCampaign, DialogKind::Picker, MakerText::OpenCampaign, MakerText::Edit,
                 "Maker Open Campaign" },
    DialogInfo { Mode::NewCampaign, DialogKind::Name, MakerText::CreateCampaign, MakerText::Create,
                 "Maker New Campaign" },
    DialogInfo { Mode::RenameCampaign, DialogKind::Name, MakerText::RenameCampaign, CommonText::Rename,
                 "Maker Rename Campaign" },
    DialogInfo { Mode::CampaignFromOverworld, DialogKind::Name, MakerText::CampaignFromThisOverworld,
                 MakerText::Create, "Maker Campaign from Overworld" },
    DialogInfo { Mode::ConfirmRemoveCampaign, DialogKind::LongQuestion, MakerText::DeleteCampaign,
                 CommonText::Delete, "Maker Remove Campaign" },
    DialogInfo { Mode::ConfirmPublishToRepository, DialogKind::LongQuestion, MakerText::PublishToRepository,
                 MakerText::Publish, "Maker Publish to Repository" },
    DialogInfo { Mode::ArchivedPuzzles, DialogKind::Picker, MakerText::ArchivedPuzzles, CommonText::Restore,
                 "Maker Archived Puzzles" },
    DialogInfo { Mode::ConfirmPurgePuzzle, DialogKind::LongQuestion, MakerText::PermanentlyDeletePuzzle,
                 MakerText::DeleteForever, "Maker Purge Puzzle" },
    DialogInfo { Mode::ArchivedScreens, DialogKind::Picker, MakerText::ArchivedScreens, MakerText::ChooseSlot,
                 "Maker Archived Screens" },
    DialogInfo { Mode::RenameGroundMap, DialogKind::Name, MakerText::RenameSplatMap, CommonText::Rename,
                 "Maker Rename Ground Map" },
    DialogInfo { Mode::GroundTexture, DialogKind::Picker, MakerText::ChooseGroundTexture, MakerText::Choose,
                 "Maker Ground Texture" },
    DialogInfo { Mode::GroundBrushValue, DialogKind::Name, MakerText::SetBrushValue, CommonText::Apply,
                 "Maker Ground Brush Value" },
    DialogInfo { Mode::MeshModel, DialogKind::Picker, MakerText::ChooseMesh, MakerText::Choose,
                 "Maker Choose Mesh" },
    DialogInfo { Mode::MeshValue, DialogKind::Name, MakerText::EditValue, CommonText::Apply,
                 "Maker Mesh Value" },
};
static_assert([] {
    for (std::size_t i = 0; i < dialogs.size(); ++i)
        if (dialogs[i].mode != static_cast<Mode>(i)) return false;
    return dialogs.size() == static_cast<std::size_t>(Mode::MeshValue) + 1;
}(), "Every dialog needs an entry, in the order of the modes.");

constexpr const DialogInfo& dialogInfo(Mode mode)
{
    return dialogs[static_cast<std::size_t>(mode)];
}

// A few dialogs have other words for what they act on.
DialogInfo dialogFor(const MakerDraftDialogState& state)
{
    DialogInfo info = dialogInfo(state.mode);
    if (state.overworld && state.mode == Mode::RenameDraft)
        info.title = MakerText::RenameOverworld;
    if (state.overworld && state.mode == Mode::DeleteDraft)
        info.title = MakerText::DeleteOverworld;
    if (state.bundledCampaign && state.mode == Mode::ConfirmRemoveCampaign) {
        info.title = MakerText::RestoreShippedCampaign;
        info.submitLabel = CommonText::Restore;
    }
    if (state.mode == Mode::GroundTexture) {
        constexpr std::array titles { MakerText::ChooseRedTexture,
                                      MakerText::ChooseGreenTexture,
                                      MakerText::ChooseBlueTexture,
                                      MakerText::ChooseAlphaTexture,
                                      MakerText::ChooseBlendMask };
        if (state.groundField < titles.size())
            info.title = titles[state.groundField];
    }
    return info;
}

struct PickerText {
    MakerText placeholder;
    MakerText empty;
    MakerText noMatches;
};

PickerText pickerText(Mode mode, bool puzzleTabs)
{
    switch (mode) {
    case Mode::ArchivedPuzzles:
        return { MakerText::SearchArchivedPuzzles,
                 MakerText::NoArchivedPuzzlesHere,
                 MakerText::NoMatchingPuzzles };
    case Mode::ArchivedScreens:
        return { MakerText::SearchArchivedScreens,
                 MakerText::NoArchivedScreensInThisOverworld,
                 MakerText::NoMatchingScreens };
    case Mode::OpenCampaign:
        return { MakerText::SearchCampaigns,
                 MakerText::NoCampaignsAvailable,
                 MakerText::NoMatchingCampaigns };
    case Mode::GroundTexture:
        return { MakerText::SearchTextures,
                 MakerText::NoTexturesAvailable,
                 MakerText::NoMatchingTextures };
    case Mode::MeshModel:
        return { MakerText::SearchMeshes,
                 MakerText::NoMeshesAvailable,
                 MakerText::NoMatchingMeshes };
    default:
        break;
    }
    if (puzzleTabs)
        return { MakerText::SearchPuzzles,
                 MakerText::NoPuzzlesInThisTab,
                 MakerText::NoMatchingPuzzles };
    if (mode == Mode::SelectorTarget)
        return { MakerText::SearchSavedPuzzles,
                 MakerText::NoSavedPuzzlesYet,
                 MakerText::NoMatchingPuzzles };
    return { MakerText::SearchSavedDrafts,
             MakerText::NoSavedDraftsYet,
             MakerText::NoMatchingDrafts };
}

struct NamePrompt {
    std::string_view label;
    std::string_view placeholder;
};

NamePrompt namePrompt(const MakerDraftDialogState& state)
{
    switch (state.mode) {
    case Mode::LecternText:
        return { R"(Message (use \n for a new line))",
                 tr(MakerText::WriteTheMessageForThisLectern) };
    case Mode::RenameGroundMap:
        return { tr(MakerText::MapName), tr(MakerText::NameThisMap) };
    case Mode::MeshValue:
        return { makerMeshFieldInfo(state.meshField).label,
                 tr(MakerText::EnterANumber) };
    case Mode::GroundBrushValue: {
        return { splatBrushFieldName(static_cast<SplatBrushField>(state.groundField)),
                 tr(MakerText::EnterANumber) };
    }
    case Mode::NewCampaign:
    case Mode::RenameCampaign:
    case Mode::CampaignFromOverworld:
        return { tr(MakerText::CampaignName), tr(MakerText::NameThisCampaign) };
    case Mode::Save:
    case Mode::RenameDraft:
        return { state.overworld ? tr(MakerText::OverworldName)
                                 : tr(MakerText::DraftName),
                 tr(MakerText::NameThisDraft) };
    default:
        return { tr(MakerText::GroupName), tr(MakerText::NameThisGroup) };
    }
}

std::string_view deleteLayerMessage(
    FrameArena& arena,
    const MakerDraftDialogState& state)
{
    auto message = trf(
        arena,
        state.overworld ? MakerText::DeleteLayerOverworldQuestion
                        : MakerText::DeleteLayerQuestion,
        { { "layer", state.layer + 1 } });
    const std::array losses {
        std::pair { state.removedTileCount, MakerText::LossTiles },
        std::pair { state.removedSelectorCount, MakerText::LossSelectors },
        std::pair { state.removedDecorationCount, MakerText::LossDecorations },
        std::pair { state.removedElevatorStopCount,
                    MakerText::LossElevatorStops },
    };
    std::string_view removed;
    for (const auto& [count, text] : losses) {
        if (count == 0) continue;
        const auto loss = trn(arena, text, static_cast<long long>(count));
        removed = removed.empty()
            ? loss
            : joinText(arena, { removed, tr(MakerText::ListSeparator), loss });
    }
    if (!removed.empty()) {
        message = joinText(
            arena,
            { message,
              " ",
              trf(arena, MakerText::ThisRemoves, { { "items", removed } }) });
    }
    if (state.removesWaterLayer)
        message = joinText(
            arena, { message, " ", tr(MakerText::WaterLayerWillBeCleared) });
    return message;
}

std::string_view recoveryMessage(
    FrameArena& arena,
    const MakerDraftDialogState& state)
{
    const auto message = state.canRecoverAutosave
        ? trf(arena,
              MakerText::RecoverAutosaveBody,
              { { "name", state.pendingName } })
        : tr(MakerText::MakerFoundAnAutosaveItCould);
    if (!state.otherAutosaveAvailable) return message;
    return joinText(
        arena,
        { message,
          " ",
          tr(state.overworld ? MakerText::PuzzleAutosaveAlsoAvailable
                             : MakerText::OverworldAutosaveAlsoAvailable) });
}

// `width` and `height` are those of the board to create or crop to.
std::string_view questionMessage(
    FrameArena& arena,
    const MakerDraftDialogState& state,
    uint32_t width,
    uint32_t height)
{
    const auto named = [&](MakerText text) {
        return trf(arena, text, { { "name", state.pendingName } });
    };
    switch (state.mode) {
    case Mode::RecoverAutosave:
        return recoveryMessage(arena, state);
    case Mode::DiscardAutosave:
        return named(MakerText::RemoveAutosaveQuestion);
    case Mode::ConfirmRemoveCampaign:
        return named(
            state.bundledCampaign ? MakerText::RestoreCampaignBody
                                  : MakerText::DeleteCampaignBody);
    case Mode::ConfirmPublishToRepository:
        return tr(MakerText::UpdateTheOfficialCampaignSDisplay);
    case Mode::ConfirmPurgePuzzle:
        return named(
            state.repositoryArchive ? MakerText::PurgeFromRepositoryArchive
                                    : MakerText::PurgeFromDraftArchive);
    case Mode::DeleteDraft:
        return named(
            state.overworld ? MakerText::DeleteSavedOverworldQuestion
                            : MakerText::DeleteSavedPuzzleQuestion);
    case Mode::DiscardNew:
        return trf(
            arena,
            MakerText::DiscardForNewQuestion,
            { { "width", width }, { "height", height } });
    case Mode::ConfirmCrop:
        return trn(
            arena,
            MakerText::CropRemovesTiles,
            static_cast<long long>(state.removedTileCount),
            { { "width", width }, { "height", height } });
    case Mode::ConfirmDeleteLayer:
        return deleteLayerMessage(arena, state);
    case Mode::Overwrite:
        return named(MakerText::ReplaceSavedDraftQuestion);
    default:
        return named(MakerText::LoadAndDiscardQuestion);
    }
}

std::string_view puzzleTileSummary(
    UiContext& ui,
    const UiDialogLayout& layout,
    const MakerPuzzleTileFilter& filter)
{
    std::string_view summary;
    const std::string_view separator = filter.any ? tr(MakerText::TileFilterOr) : ", ";
    auto remaining = filter.tiles.count();
    for (const auto& tile : tileTypeDefinitions()) {
        if (remaining == 0) break;
        if (!filter.tiles.test(static_cast<std::size_t>(tile.type))) continue;
        const auto label = makerTileGuide::familyName(tile.type);
        if (!summary.empty()) {
            const auto width = ui.measureText(summary, 15.0f * layout.scale).x +
                ui.measureText(label, 15.0f * layout.scale).x;
            if (width + 44.0f * layout.scale > layout.content.size.x) {
                return joinText(ui.frameArena(), { summary, " +", remaining });
            }
        }
        summary = joinText(ui.frameArena(), { summary, summary.empty() ? "" : separator, label });
        --remaining;
    }
    return summary;
}

// The controls for one axis of a board: a slider with a step at each end, and
// for a resize the side to work from.
class LengthControls {
public:
    struct Look {
        MakerText label;
        std::string_view sliderId;
        std::array<MakerText, 3> sides;
        UiControlId decreaseId;
        UiControlId firstSideId;
        float top;
    };

    // `content` is the top of the dialog, as wide as its contents.
    LengthControls(
        MakerBoardLength& length,
        const Look& look,
        UiRect content,
        float scale,
        bool resize)
        : length_(length)
        , look_(look)
        , content_(content)
        , scale_(scale)
        , resize_(resize)
        , most_(resize ? std::max(maximum, length.original) : maximum)
        , step_(resize && length.side == BoardResizeSide::Both ? 2U : 1U)
    {
    }

    void drawSlider(UiContext& ui);
    void addRegions(FrameArray<UiControlRegion>& regions) const;
    void draw(UiContext& ui, const UiInteraction& interaction);

private:
    static constexpr auto minimum = MakerSession::minDraftDimension;
    static constexpr auto maximum = MakerSession::maxDraftDimension;

    [[nodiscard]] bool canDecrease() const
    {
        return length_.value >= minimum + step_;
    }
    [[nodiscard]] bool canIncrease() const
    {
        return length_.value + step_ <= most_;
    }
    void set(uint32_t value)
    {
        length_.value = resize_
            ? BoardResize::reachableLength(
                  length_.original, value, length_.side, minimum, most_)
            : value;
    }
    [[nodiscard]] UiRect stepButton(bool increase) const;
    [[nodiscard]] UiRect sideButton(std::size_t index) const;

    MakerBoardLength& length_;
    const Look& look_;
    UiRect content_;
    float scale_;
    bool resize_;
    uint32_t most_;
    uint32_t step_;
};

UiRect LengthControls::stepButton(bool increase) const
{
    const float right = content_.position.x + content_.size.x;
    const float top = content_.position.y + look_.top * scale_;
    if (resize_)
        return { { right - (increase ? 28.0f : 104.0f) * scale_, top },
                 { 28.0f * scale_, 30.0f * scale_ } };
    const float offset = increase ? 36.0f : 120.0f;
    return { { right - offset * scale_, top },
             { 36.0f * scale_, 34.0f * scale_ } };
}

UiRect LengthControls::sideButton(std::size_t index) const
{
    const float gap = 6.0f * scale_;
    const float width = (content_.size.x - 2.0f * gap) / 3.0f;
    return { { content_.position.x + static_cast<float>(index) * (width + gap),
               content_.position.y + (look_.top + 61.0f) * scale_ },
             { width, 28.0f * scale_ } };
}

void LengthControls::drawSlider(UiContext& ui)
{
    const auto [position, size] = content_;
    const UiRect bounds = resize_
        ? UiRect { { position.x + 7.0f * scale_,
                     position.y + (look_.top + 33.0f) * scale_ },
                   { size.x - 14.0f * scale_, 22.0f * scale_ } }
        : UiRect { { position.x + 78.0f * scale_,
                     position.y + (look_.top + 1.0f) * scale_ },
                   { size.x - 218.0f * scale_, 32.0f * scale_ } };
    float value = static_cast<float>(length_.value);
    if (uiControls::slider(
            ui,
            look_.sliderId,
            bounds,
            value,
            static_cast<float>(minimum),
            static_cast<float>(most_),
            false,
            true,
            scale_))
        set(static_cast<uint32_t>(std::lround(value)));
}

void LengthControls::addRegions(FrameArray<UiControlRegion>& regions) const
{
    regions.push_back({ look_.decreaseId, stepButton(false), canDecrease() });
    regions.push_back({ look_.decreaseId + 1, stepButton(true), canIncrease() });
    for (std::size_t i = 0; resize_ && i < look_.sides.size(); ++i)
        regions.push_back({ look_.firstSideId + i, sideButton(i) });
}

void LengthControls::draw(UiContext& ui, const UiInteraction& interaction)
{
    const UiRect decrease = stepButton(false);
    const UiRect increase = stepButton(true);
    const auto button = [&](UiControlId id, UiRect bounds, std::string_view label, bool enabled) {
        return uiControls::button(
            ui, interaction, id, bounds, label, Tone::Normal, 0.76f * scale_, enabled);
    };
    if (button(look_.decreaseId, decrease, "\xe2\x88\x92", canDecrease()))
        length_.value -= step_;
    if (button(look_.decreaseId + 1, increase, "+", canIncrease()))
        length_.value += step_;
    if (resize_) {
        const auto chosen = interaction.activated - look_.firstSideId;
        if (chosen < look_.sides.size()) {
            length_.side = static_cast<BoardResizeSide>(chosen);
            set(length_.value);
        }
        for (std::size_t i = 0; i < look_.sides.size(); ++i) {
            const UiRect bounds = sideButton(i);
            const auto face = uiControls::drawButtonSurface(
                ui,
                interaction,
                look_.firstSideId + i,
                bounds,
                { .selected = length_.side == static_cast<BoardResizeSide>(i),
                  .choice = true },
                scale_);
            const auto label = tr(look_.sides[i]);
            const auto labelBounds =
                uiControls::buttonLabelBounds(bounds, scale_);
            ui.centeredText(
                labelBounds,
                label,
                face.ink,
                fitLabel(ui, label, 15.0f * scale_, labelBounds.size.x));
        }
    }
    ui.text(
        { content_.position.x, decrease.position.y + 6.0f * scale_ },
        tr(look_.label),
        ink,
        18.0f * scale_);
    const Vec2 number = decrease.position + Vec2 { decrease.size.x, 0.0f };
    ui.centeredText(
        { number, { increase.position.x - number.x, decrease.size.y } },
        joinText(ui.frameArena(), { length_.value }),
        ink,
        20.0f * scale_);
}

} // namespace

void MakerView::beginDraftDialog(
    MakerDraftDialogMode mode,
    std::string_view initialName,
    bool resumeSearch)
{
    search_.blur();
    draftPicker_.blurSearch();
    if (std::exchange(keepsPuzzleSearch_, resumeSearch)) {
        (void)closePuzzleTileFilter();
        lastPuzzleSearch_ = { std::move(draftPicker_), puzzleTileFilter_ };
    }
    // Only the dialogs that ask for a name draw the field again.
    draftName_.hide();
    savedPuzzlePicker_.reset();
    puzzleTileFilter_ = {};
    draftDialogFocus_ = 0;
    draftMode_ = mode;
    const auto kind = dialogInfo(mode).kind;
    if (kind == DialogKind::Name) {
        const bool lectern = mode == Mode::LecternText;
        draftName_ = UiTextInput(
            lectern ? std::numeric_limits<std::size_t>::max() : 256U);
        draftName_.edit().setText(initialName);
        if (!lectern) draftName_.edit().selectAll();
        draftName_.focus();
        draftDialogFocus_ = draftNameId();
        if (mode == Mode::NewCampaign) {
            draftWidth_ = { CampaignLibrary::defaultScreenWidth };
            draftHeight_ = { CampaignLibrary::defaultScreenHeight };
        }
    } else if (kind == DialogKind::Picker && resumeSearch && lastPuzzleSearch_) {
        draftPicker_ = std::move(lastPuzzleSearch_->picker);
        puzzleTileFilter_ = lastPuzzleSearch_->filter;
        lastPuzzleSearch_.reset();
        draftPicker_.resume(initialName);
    } else if (kind == DialogKind::Picker) {
        draftPicker_.open(initialName);
    } else if (mode == Mode::ConfirmPurgePuzzle ||
               mode == Mode::ConfirmRemoveCampaign ||
               mode == Mode::ConfirmPublishToRepository) {
        draftDialogFocus_ = draftCancelId;
    } else if (mode == Mode::RecoverAutosave) {
        draftDialogFocus_ = draftSubmitId;
    } else if (mode == Mode::NewDraft) {
        draftWidth_ = { MakerSession::defaultDraftWidth };
        draftHeight_ = { MakerSession::defaultDraftHeight };
        resumeBoardSizeDialog();
    }
}

void MakerView::beginPuzzleTileFilter()
{
    draftPicker_.blurSearch();
    savedPuzzlePicker_ = std::move(draftPicker_);
    pendingTileFilter_ = puzzleTileFilter_;
    draftPicker_.open();
    draftPicker_.chooseTab(pendingTileFilter_.any ? 1 : 0);
}

bool MakerView::closePuzzleTileFilter()
{
    if (!savedPuzzlePicker_) return false;
    draftPicker_ = std::move(*savedPuzzlePicker_);
    savedPuzzlePicker_.reset();
    return true;
}

void MakerView::drawPuzzleTileFilter(
    UiContext& ui,
    const UiDialogLayout& layout,
    std::span<const MakerPuzzleRow> puzzles,
    const MakerViewInput& input,
    const UiSearchPickerInput& pickerInput)
{
    // Offer tiles from both tabs, independent of the current puzzle name
    // search.
    MakerPuzzleTiles available;
    for (const auto& puzzle : puzzles)
        available |= puzzle.tiles;
    ArenaArray<UiSearchPickerEntry> entries(ui.frameArena(), available.count());
    // The tabs choose between all of the tiles and any of them, and both list
    // the same tiles.
    pendingTileFilter_.any = draftPicker_.tab() == 1;
    for (const auto& tile : tileTypeDefinitions()) {
        if (available.test(static_cast<std::size_t>(tile.type)))
            entries.push_back(
                { .label = makerTileGuide::familyName(tile.type),
                  .key = tile.name,
                  .tab = draftPicker_.tab() });
    }
    std::ranges::sort(entries, { }, &UiSearchPickerEntry::label);
    const float scale = layout.scale;
    const auto drawTile = [&](const UiSearchPickerEntry& entry,
                              UiRect row,
                              bool focused,
                              bool activated) {
        const auto tile = tileTypeFromName(entry.key);
        if (!tile) return;
        const auto index = static_cast<std::size_t>(*tile);
        bool checked = pendingTileFilter_.tiles.test(index);
        const UiRect icon { row.position + Vec2 { 4.0f, 4.0f } * scale,
                            Vec2 { 28.0f, 28.0f } * scale };
        drawTileThumbnail(ui, icon, *tile, 16.0f * scale, input);
        row.position.x += 34.0f * scale;
        row.size.x -= 34.0f * scale;
        if (uiControls::checkbox(
                ui,
                row,
                entry.label,
                checked,
                focused,
                activated,
                0.74f * scale,
                input.interactive))
            pendingTileFilter_.tiles.set(index, checked);
    };
    const auto summary = puzzleTileSummary(ui, layout, pendingTileFilter_);
    const auto result = draftPicker_.draw(
        ui,
        layout,
        {
            .scope = "maker.puzzle.tiles",
            .title = tr(MakerText::FilterByTiles),
            .submitLabel = tr(CommonText::Apply),
            .description = tr(pendingTileFilter_.any ? MakerText::MatchAnyTile : MakerText::MatchAllTiles),
            .placeholder = tr(MakerText::SearchTiles),
            .emptyMessage = tr(MakerText::NoTilesUsed),
            .noMatchesMessage = tr(MakerText::NoMatchingTiles),
            .tabs = { tr(MakerText::AllTilesTab), tr(MakerText::AnyTileTab) },
            .entries = entries,
            .secondaryLabel = tr(MakerText::Clear),
            .filterSummary = summary,
            .drawToggle = std::ref(drawTile),
        },
        pickerInput);
    using Result = UiSearchPickerResult::Command;
    if (result.command == Result::Secondary) {
        pendingTileFilter_.tiles.reset();
    } else if (
        result.command == Result::Cancel || result.command == Result::Apply) {
        (void)closePuzzleTileFilter();
        if (result.command == Result::Apply &&
            puzzleTileFilter_ != pendingTileFilter_) {
            puzzleTileFilter_ = pendingTileFilter_;
            draftPicker_.resetResults();
        }
        ui.cancelPointerInteraction();
    }
}

void MakerView::beginResizeBoardDialog(uint32_t width, uint32_t height)
{
    beginDraftDialog(Mode::ResizeBoard);
    draftWidth_ = { width, width };
    draftHeight_ = { height, height };
    resumeBoardSizeDialog();
}

BoardResize MakerView::boardResize() const
{
    const auto length = [](uint32_t value) { return static_cast<int>(value); };
    const GridPosition before { length(draftWidth_.original),
                                length(draftHeight_.original) };
    const GridPosition after { length(draftWidth_.value),
                               length(draftHeight_.value) };
    return { { BoardResize::originFor(before.x, after.x, draftWidth_.side),
               BoardResize::originFor(before.y, after.y, draftHeight_.side) },
             after };
}

void MakerView::resumeBoardSizeDialog()
{
    draftDialogFocus_ = draftSubmitId;
}

bool MakerView::isPicker(MakerDraftDialogMode mode)
{
    return dialogInfo(mode).kind == DialogKind::Picker;
}

bool MakerView::usesDraftPicker() const
{
    return isPicker(draftMode_);
}

bool MakerView::draftNameFocused() const
{
    return usesDraftPicker() ? draftPicker_.searchFocused()
                             : draftName_.focused();
}

UiTextEdit* MakerView::activeDraftNameEdit()
{
    return usesDraftPicker() ? draftPicker_.activeTextEdit()
                             : draftName_.activeEdit();
}

UiRect MakerView::draftNameCaret() const
{
    return usesDraftPicker() ? draftPicker_.caret() : draftName_.caret();
}

void MakerView::blurDraftName()
{
    draftPicker_.blurSearch();
    draftName_.blur();
}

bool MakerView::focusDraftSearch()
{
    if (!usesDraftPicker()) return false;
    draftPicker_.focusSearch();
    return true;
}

// Typing in the only field of a dialog leaves the focus on its answer, so that
// Return submits it.
UiControlId MakerView::draftNameId() const
{
    return draftMode_ == Mode::NewCampaign ? campaignNameId : draftSubmitId;
}

bool MakerView::handleDraftNamePress(
    UiContext& ui,
    Vec2 position,
    bool extendSelection)
{
    if (usesDraftPicker())
        return draftPicker_.handleSearchPress(ui, position, extendSelection);
    const bool taken = draftName_.handlePress(ui, position, extendSelection);
    if (draftName_.focused()) draftDialogFocus_ = draftNameId();
    return taken;
}

MakerDraftDialogAction MakerView::submitDraftName() const
{
    if (usesDraftPicker() ||
        (draftMode_ != Mode::LecternText && draftName_.text().empty()) ||
        !draftName_.edit().composition().text.empty())
        return {};
    MakerDraftDialogAction action { Command::Submit, draftName_.text() };
    if (draftMode_ == Mode::NewCampaign) {
        action.width = draftWidth_.value;
        action.height = draftHeight_.value;
    }
    return action;
}

MakerDraftDialogAction MakerView::drawDraftDialog(
    UiContext& ui,
    Vec2 viewport,
    float scale,
    const MakerDraftDialogState& state,
    const MakerViewInput& input)
{
    const UiContext::PlainStyle plain(ui);
    switch (dialogInfo(state.mode).kind) {
    case DialogKind::Campaigns:
        return drawCampaignsDialog(ui, viewport, scale, state, input);
    case DialogKind::Picker:
        return drawPickerDialog(ui, viewport, scale, state, input);
    default:
        return drawFormDialog(ui, viewport, scale, state, input);
    }
}

MakerDraftDialogAction MakerView::drawCampaignsDialog(
    UiContext& ui,
    Vec2 viewport,
    float scale,
    const MakerDraftDialogState& state,
    const MakerViewInput& input)
{
    const auto info = dialogFor(state);
    const float extraRow = state.canPublishToRepository ? 41.0f : 0.0f;
    const auto dialog = UiDialogLayout::centered(
        viewport, scale, { 500, 589 + extraRow }, 617 + extraRow);
    if (dialog.scale <= 0.0f) return {};
    const bool inCampaign = !state.campaignName.empty();
    const UiContext::Popup popup(ui, UiPopup::MakerDraft);
    dialog.draw(ui, info.title);
    const auto& bounds = dialog.content;
    const float unit = dialog.scale;
    const auto location = inCampaign
        ? trf(ui.frameArena(),
              MakerText::EditingCampaign,
              { { "name", state.campaignName } })
        : tr(MakerText::EditingStandaloneDrafts);
    ui.text(
        bounds.position,
        location,
        ink,
        fitLabel(ui, location, 19.0f * unit, bounds.size.x));

    struct Row {
        Command command;
        MakerText label;
        bool enabled = true;
    };
    const std::array rows {
        Row { Command::NewCampaign, MakerText::CreateCampaign },
        Row { Command::CampaignFromOverworld,
              MakerText::CreateFromThisOverworld,
              !inCampaign && state.overworld },
        Row { Command::OpenCampaign, MakerText::OpenCampaign },
        Row { Command::SaveCampaign,
              MakerText::SaveCampaignForPlay,
              inCampaign },
        Row { Command::SubmitCampaign, MakerText::SubmitCampaign, inCampaign },
        Row { Command::StandaloneDrafts,
              MakerText::ReturnToStandaloneDrafts,
              inCampaign },
        Row { Command::Rename, MakerText::RenameCampaign, inCampaign },
        Row { Command::Delete,
              state.bundledCampaign ? MakerText::RestoreShippedCampaignTitle
                                    : MakerText::DeleteCampaignTitle,
              inCampaign },
        Row { Command::PublishToRepository,
              MakerText::PublishToRepositoryTitle },
    };
    struct Button {
        Command command;
        std::string_view label;
        UiControlRegion region;
    };
    FrameArray<Button> buttons(ui.frameArena(), rows.size() + 2);
    const auto add = [&](Command command, std::string_view label, UiRect at, bool enabled = true) {
        buttons.push_back(
            { command, label, { buttons.size() + 1, at, enabled } });
    };
    for (const auto& row : rows) {
        if (row.command == Command::PublishToRepository &&
            !state.canPublishToRepository)
            continue;
        const float top = 34.0f + 41.0f * static_cast<float>(buttons.size());
        add(row.command,
            tr(row.label),
            { bounds.position + Vec2 { 0.0f, top * unit },
              { bounds.size.x, 34.0f * unit } },
            row.enabled);
    }
    add(Command::BrowseArchivedPuzzles,
        tr(MakerText::ArchivedPuzzles),
        dialog.footerButton(160, 106));
    add(Command::Cancel, tr(CommonText::Back), dialog.footerButton(96));
    FrameArray<UiControlRegion> regions(ui.frameArena(), buttons.size());
    for (const auto& button : buttons) regions.push_back(button.region);
    const auto interaction = ui.resolveControls(
        info.scope,
        regions,
        draftDialogFocus_,
        ui.mousePressPosition() ? UiNavigation {} : input.navigation);
    draftDialogFocus_ = interaction.focused;
    for (const auto& [command, label, region] : buttons) {
        if (uiControls::button(
                ui,
                interaction,
                region.id,
                region.bounds,
                label,
                command == Command::Delete ? Tone::Danger : Tone::Normal,
                0.8f * unit,
                region.enabled))
            return { .command = command };
    }
    drawWrappedText(
        ui,
        { bounds.position + Vec2 { 0, (370 + extraRow) * unit },
          { bounds.size.x, 88 * unit } },
        state.error.empty() ? state.campaignStatus : state.error,
        state.error.empty() ? mutedInk : errorInk,
        16 * unit);
    return {};
}

MakerDraftDialogAction MakerView::drawPickerDialog(
    UiContext& ui,
    Vec2 viewport,
    float scale,
    const MakerDraftDialogState& state,
    const MakerViewInput& input)
{
    const auto info = dialogFor(state);
    const bool loading = state.mode == Mode::Load;
    const bool chooseTarget = state.mode == Mode::SelectorTarget;
    const bool archivedPuzzles = state.mode == Mode::ArchivedPuzzles;
    const bool puzzleTabs = (!state.puzzles.empty() || state.names.empty()) &&
        (chooseTarget || (loading && !state.overworld));
    const bool archiveTabs = archivedPuzzles && state.repositoryArchive;
    const float height = (chooseTarget ? 490.0f : 432.0f) +
        (puzzleTabs || archiveTabs ? 40.0f : 0.0f);
    const bool tall = chooseTarget || puzzleTabs || archivedPuzzles ||
        state.mode == Mode::ArchivedScreens;
    const auto dialog = UiDialogLayout::centered(
        viewport, scale, { 510.0f, height }, tall ? height + 30.0f : 260.0f);
    const UiContext::Popup popup(ui, UiPopup::MakerDraft);
    const UiSearchPickerInput pickerInput {
        .navigation = input.navigation,
        .wheelPosition = input.wheelPosition,
        .wheelY = input.wheelY,
        .extendSelection = input.extendTextSelection,
        .interactive = input.interactive,
        .rowActionStep = input.pickerRowActionStep,
        .doubleClick = loading && input.primaryReleaseClicks >= 2,
    };
    if (savedPuzzlePicker_) {
        drawPuzzleTileFilter(ui, dialog, state.puzzles, input, pickerInput);
        return {};
    }
    ArenaArray<UiSearchPickerEntry> entries(
        ui.frameArena(), state.puzzles.size() + state.archivedPuzzles.size());
    for (const auto& puzzle : state.puzzles) {
        if (!puzzleTileFilter_.matches(puzzle.tiles)) continue;
        const std::string_view number = puzzle.number
            ? trf(ui.frameArena(), MakerText::PuzzleNumber, { { "number", puzzle.number->value } })
            : std::string_view {};
        entries.push_back({ .label = puzzle.name,
                            .key = puzzle.id,
                            .tab = puzzle.defaultPuzzle ? 1U : 0U,
                            .canDelete = !puzzle.shippedPuzzle,
                            // A puzzle that nobody named is already called this.
                            .note = number == puzzle.name ? std::string_view {} : number });
    }
    for (const auto& puzzle : state.archivedPuzzles) {
        entries.push_back({ .label = puzzle.name,
                            .key = puzzle.key,
                            .tab = puzzle.repositoryId ? 1U : 0U });
    }

    std::string_view description;
    bool canDetach = false;
    if (chooseTarget) {
        canDetach = true;
        if (state.missingSelectorTarget) {
            description = tr(MakerText::AttachedSavedPuzzleMissingProblem);
        } else if (state.legacySelectorTarget) {
            description = tr(MakerText::AttachedToALegacyPuzzle);
        } else if (state.pendingName.empty()) {
            description = tr(MakerText::NoPuzzleAttached);
            canDetach = false;
        } else {
            description = trf(
                ui.frameArena(),
                MakerText::AttachedTo,
                { { "name", state.pendingName } });
        }
    }
    using Tabs = std::array<std::string_view, 2>;
    const auto text = pickerText(state.mode, puzzleTabs);
    const auto result = draftPicker_.draw(
        ui,
        dialog,
        {
            .scope = info.scope,
            .title = info.title,
            .submitLabel = info.submitLabel,
            .choices = state.names,
            .currentChoice = state.missingSelectorTarget
                ? std::string_view {}
                : state.pendingName,
            .emptyChoiceLabel = canDetach ? tr(MakerText::DetachPuzzle) : "",
            .description = description,
            .placeholder = tr(text.placeholder),
            .emptyMessage = tr(text.empty),
            .noMatchesMessage = tr(text.noMatches),
            .error = state.error,
            .rowRenameLabel = loading ? tr(CommonText::Rename) : "",
            .rowDeleteLabel =
                loading || archivedPuzzles ? tr(CommonText::Delete) : "",
            .selectEmptyChoiceInitially = state.missingSelectorTarget,
            .tabs = archiveTabs ? Tabs { tr(MakerText::SharedDrafts),
                                         tr(MakerText::Repository) }
                : puzzleTabs    ? Tabs { tr(MakerText::SavedPuzzles),
                                         tr(MakerText::DefaultPuzzles) }
                                : Tabs {},
            .entries = entries,
            .secondaryLabel = puzzleTabs ? tr(MakerText::ArchivedPuzzles) : "",
            .filterLabel = puzzleTabs ? tr(MakerText::FilterByTiles) : "",
            .filterSummary = puzzleTileSummary(ui, dialog, puzzleTileFilter_),
        },
        pickerInput);
    using Result = UiSearchPickerResult::Command;
    const auto onChoice = [&](Command command) {
        return MakerDraftDialogAction { .command = command,
                                        .name = std::string(result.choice),
                                        .puzzleId = std::string(result.key) };
    };
    switch (result.command) {
    case Result::Filter:
        return { .command = Command::FilterPuzzleTiles };
    case Result::Cancel:
        return { .command = Command::Cancel };
    case Result::Secondary:
        return { .command = Command::BrowseArchivedPuzzles };
    case Result::Choose:
        return onChoice(Command::Submit);
    case Result::Rename:
        return onChoice(Command::Rename);
    case Result::Delete:
        return onChoice(Command::Delete);
    default:
        return {};
    }
}

namespace {

// Where the parts of a form go.
struct FormLayout {
    // Not positive when there is no room for the form.
    float scale = 0.0f;
    // A resize and its question stand in the sidebar, beside the board that
    // shows the outcome.
    bool docked = false;
    UiDialogLayout dialog;
    UiRect sidebar;
    UiRect panel;
    UiRect content;
    UiRect submit;
    UiRect cancel;
    UiRect discard;
    UiRect error;
};

FormLayout formLayout(Vec2 viewport, float scale, const MakerDraftDialogState& state, DialogKind kind)
{
    const bool crop = state.mode == Mode::ConfirmCrop;
    const bool newCampaign = state.mode == Mode::NewCampaign;
    const bool chooseSize = newCampaign || kind == DialogKind::Size;
    const bool longQuestion = kind == DialogKind::LongQuestion;
    FormLayout form;
    form.docked = crop || state.mode == Mode::ResizeBoard;
    float inset = 20.0f;
    float errorTop = 0.0f;
    if (form.docked) {
        form.sidebar = state.resizePreviewPanel.value_or(MakerView::layout(viewport, scale).palette);
        const float height = crop ? 300.0f : 400.0f;
        form.scale = std::min({ scale, form.sidebar.size.x / 190.0f, form.sidebar.size.y / height });
        form.panel = { form.sidebar.position, { form.sidebar.size.x, height * form.scale } };
        inset = 14.0f;
        errorTop = crop ? 178.0f : 315.0f;
    } else {
        const float height = newCampaign ? 370.0f : chooseSize ? 278.0f : longQuestion ? 286.0f : 230.0f;
        form.dialog = UiDialogLayout::centered(viewport, scale, { 510.0f, height },
            chooseSize || longQuestion ? height + 30.0f : 260.0f);
        form.scale = form.dialog.scale;
        form.panel = form.dialog.panel;
        errorTop = newCampaign ? 255.0f : longQuestion ? 190.0f : chooseSize ? 155.0f : 130.0f;
    }
    scale = form.scale;
    form.content = { form.panel.position + Vec2 { inset * scale, 0.0f },
        { form.panel.size.x - 2.0f * inset * scale, form.panel.size.y } };

    const auto [left, top] = form.content.position;
    const float width = form.content.size.x;
    const float buttonTop = top + form.panel.size.y - 54.0f * scale;
    const float buttonHeight = 34.0f * scale;
    float errorBottom = buttonTop;
    if (crop) {
        form.submit = { { left, buttonTop }, { width, buttonHeight } };
        form.cancel = { { left, buttonTop - 42.0f * scale }, { width, buttonHeight } };
        errorBottom = form.cancel.position.y;
    } else if (form.docked) {
        const float submitWidth = width * 0.53f;
        form.submit = { { left + width - submitWidth, buttonTop }, { submitWidth, buttonHeight } };
        form.cancel = { { left, buttonTop }, { width - submitWidth - 8.0f * scale, buttonHeight } };
    } else {
        const float submitWidth = longQuestion || kind == DialogKind::Question ? 166.0f : 110.0f;
        form.submit = form.dialog.footerButton(submitWidth);
        form.cancel = form.dialog.footerButton(96.0f, submitWidth + 10.0f);
        form.discard = form.dialog.footerButton(132.0f);
        form.discard.position.x = left;
    }
    form.error = { { left, top + errorTop * scale },
        { width, errorBottom - top - (errorTop + 5.0f) * scale } };
    return form;
}

// One of the colors that the board shows a resize with, and what it means.
void drawLegend(UiContext& ui, Vec2 position, Vec4 color, MakerText meaning, float scale)
{
    ui.paperRect({ position + Vec2 { 0.0f, 3.0f } * scale, Vec2 { 11.0f, 11.0f } * scale },
        color, UiPaper::Swatch, scale);
    ui.text(position + Vec2 { 18.0f, 0.0f } * scale, tr(meaning), ink, 15.0f * scale);
}

} // namespace

MakerDraftDialogAction MakerView::drawFormDialog(
    UiContext& ui,
    Vec2 viewport,
    float scale,
    const MakerDraftDialogState& state,
    const MakerViewInput& input)
{
    const auto info = dialogFor(state);
    const FormLayout form = formLayout(viewport, scale, state, info.kind);
    scale = form.scale;
    if (scale <= 0.0f) return {};
    const bool enterName = info.kind == DialogKind::Name;
    const bool longQuestion = info.kind == DialogKind::LongQuestion;
    const bool question = longQuestion || info.kind == DialogKind::Question;
    const bool newCampaign = state.mode == Mode::NewCampaign;
    const bool chooseSize = newCampaign || info.kind == DialogKind::Size;
    const bool resize = state.mode == Mode::ResizeBoard;
    const bool crop = state.mode == Mode::ConfirmCrop;
    const bool recovering = state.mode == Mode::RecoverAutosave;
    const float contentX = form.content.position.x;
    const float top = form.content.position.y;
    const float contentWidth = form.content.size.x;

    if (form.docked) ui.paperRect(form.sidebar, chrome, UiPaper::Strip, scale);
    const UiContext::Popup popup(ui, UiPopup::MakerDraft);
    if (form.docked) {
        drawDialogPanel(ui, form.panel, info.title, contentX - form.panel.position.x, scale);
        ui.pushClip(form.sidebar);
    } else {
        form.dialog.draw(ui, info.title);
    }

    const UiRect nameBounds { { contentX, top + 86.0f * scale },
                              { contentWidth, 38.0f * scale } };
    if (enterName) {
        const auto prompt = namePrompt(state);
        const UiRect labelBounds { { contentX, top + 63.0f * scale },
                                   { contentWidth, 21.0f * scale } };
        ui.pushClip(labelBounds);
        ui.text(labelBounds.position, prompt.label, mutedInk, 15.0f * scale);
        ui.popClip();
        if (draftName_.draw(
                ui,
                "maker.draft.name",
                nameBounds,
                {
                    .extendSelection = input.extendTextSelection,
                    .placeholder = prompt.placeholder,
                    .textSize = 18.0f * scale,
                }))
            draftDialogFocus_ = draftNameId();
        if (newCampaign) {
            ui.text(
                { contentX, top + 138.0f * scale },
                tr(MakerText::OverworldScreenSizeTiles),
                mutedInk,
                15.0f * scale);
        }
    } else if (question) {
        const float height = longQuestion ? 122.0f : crop ? 67.0f : 58.0f;
        drawWrappedText(
            ui,
            { { contentX, top + 65.0f * scale },
              { contentWidth, height * scale } },
            questionMessage(
                ui.frameArena(), state, draftWidth_.value, draftHeight_.value),
            mutedInk,
            17.0f * scale);
    }

    const bool submitEnabled = enterName
        ? state.mode == Mode::LecternText || !draftName_.text().empty()
        : !recovering || state.canRecoverAutosave;
    FrameArray<UiControlRegion> regions(ui.frameArena(), 14);
    if (newCampaign) regions.push_back({ campaignNameId, nameBounds });
    const LengthControls::Look widthLook {
        .label = MakerText::Width,
        .sliderId = "maker.draft.width",
        .sides = { MakerText::ResizeLeft,
                   MakerText::ResizeBothSides,
                   MakerText::ResizeRight },
        .decreaseId = widthDecreaseId,
        .firstSideId = firstColumnSideId,
        .top = newCampaign ? 165.0f : resize ? 63.0f : 65.0f,
    };
    const LengthControls::Look heightLook {
        .label = MakerText::Height,
        .sliderId = "maker.draft.height",
        .sides = { MakerText::ResizeTop,
                   MakerText::ResizeBothSides,
                   MakerText::ResizeBottom },
        .decreaseId = heightDecreaseId,
        .firstSideId = firstRowSideId,
        .top = newCampaign ? 211.0f : resize ? 165.0f : 111.0f,
    };
    std::array lengths {
        LengthControls(draftWidth_, widthLook, form.content, scale, resize),
        LengthControls(draftHeight_, heightLook, form.content, scale, resize),
    };
    if (chooseSize) {
        for (auto& length : lengths) {
            length.drawSlider(ui);
            length.addRegions(regions);
        }
    }
    regions.push_back({ draftCancelId, form.cancel });
    regions.push_back({ draftSubmitId, form.submit, submitEnabled });
    if (recovering) regions.push_back({ discardAutosaveId, form.discard });

    UiNavigation navigation = input.navigation;
    if (ui.mousePressPosition()) navigation = {};
    // With no name typed yet there is nothing to submit, but the focus stays
    // there for when there is.
    const bool waitingForName = enterName && draftName_.focused() &&
        !submitEnabled && draftDialogFocus_ == draftSubmitId &&
        !navigation.previous && !navigation.next;
    if (waitingForName) navigation.activate = false;
    const UiInteraction interaction =
        ui.resolveControls(info.scope, regions, draftDialogFocus_, navigation);
    if (!waitingForName || interaction.pressed != 0 ||
        interaction.activated != 0)
        draftDialogFocus_ = interaction.focused;
    if (newCampaign &&
        (navigation.next || navigation.previous ||
         interaction.activated == campaignNameId)) {
        if (draftDialogFocus_ == campaignNameId)
            draftName_.focus();
        else
            blurDraftName();
    }

    if (form.docked) {
        const Vec2 legend { contentX, top + (crop ? 136.0f : 272.0f) * scale };
        drawLegend(ui, legend, removedTileInk, MakerText::RemovedTiles, scale);
        drawLegend(ui, legend + Vec2 { 0.0f, 21.0f * scale }, addedTileInk, MakerText::AddedGround, scale);
    }
    drawWrappedText(ui, form.error, state.error, errorInk, 15.0f * scale);
    if (chooseSize) {
        for (auto& length : lengths) length.draw(ui, interaction);
    }

    const auto drawButton = [&](UiControlId id,
                                UiRect bounds,
                                std::string_view label,
                                Tone tone,
                                bool enabled = true) {
        return uiControls::button(
            ui, interaction, id, bounds, label, tone, 0.76f * scale, enabled);
    };
    const bool cancel = drawButton(
        draftCancelId,
        form.cancel,
        recovering ? tr(MakerText::BackToTitle) : tr(CommonText::Cancel),
        Tone::Normal);
    if (recovering &&
        drawButton(
            discardAutosaveId,
            form.discard,
            tr(MakerText::DiscardAutosaveTitle),
            Tone::Danger))
        return { .command = Command::Discard };
    const bool submit = drawButton(
        draftSubmitId,
        form.submit,
        info.submitLabel,
        question && !recovering ? Tone::Danger : Tone::Accent,
        submitEnabled);
    if (form.docked) ui.popClip();
    if (cancel) return { .command = Command::Cancel };
    if (!submit) return {};
    if (enterName) return submitDraftName();
    if (chooseSize || crop || state.mode == Mode::DiscardNew) {
        return { .command = Command::Submit,
                 .width = draftWidth_.value,
                 .height = draftHeight_.value };
    }
    return { .command = Command::Submit,
             .name = std::string(state.pendingName) };
}

} // namespace sokoban
