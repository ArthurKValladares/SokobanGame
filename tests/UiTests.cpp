#include "TestHarness.hpp"

#include "engine/GraphicsPresets.hpp"
#include "engine/Localization.hpp"
#include "engine/LocalizationConfig.hpp"
#include "engine/ui/FontAtlas.hpp"
#include "engine/ui/UiTheme.hpp"
#include "engine/ui/InputPrompts.hpp"
#include "engine/ui/OptionsMenu.hpp"
#include "engine/ui/SelectorPrompt.hpp"
#include "engine/ui/LecternDialog.hpp"
#include "engine/ui/LecternConfig.hpp"
#include "engine/ui/Ui.hpp"
#include "engine/ui/UiConfig.hpp"
#include "engine/ui/UiControls.hpp"
#include "engine/ui/UiLayout.hpp"
#include "engine/ui/UiPropertyInspector.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>

namespace {

[[nodiscard]] bool settingsChanged(const std::optional<sokoban::OptionsAction>& action)
{
    return action.has_value() &&
        std::holds_alternative<sokoban::options::SettingsChanged>(*action);
}

void applySettingsChange(
    const std::optional<sokoban::OptionsAction>& action,
    sokoban::UserSettings& settings)
{
    if (!action) {
        return;
    }
    if (const auto* changed =
            std::get_if<sokoban::options::SettingsChanged>(&*action)) {
        settings = changed->settings;
    }
}

const std::filesystem::path fontPath =
    std::filesystem::path(SOKOBAN_TEST_ASSET_DIR) / sokoban::config::uiFontPath;
const std::filesystem::path assetRoot =
    std::filesystem::path(SOKOBAN_TEST_ASSET_DIR);

void testFontAtlasAndText()
{
    const sokoban::FontAtlas font = sokoban::FontAtlas::load(fontPath);
    CHECK(font.width() == sokoban::config::uiFontAtlasSize);
    CHECK(font.height() == sokoban::config::uiFontAtlasSize);
    CHECK(font.pixels().size() == std::size_t(font.width()) * font.height());
    CHECK(std::ranges::any_of(font.pixels(), [](std::byte value) {
        return value != std::byte { 0 };
    }));
    CHECK(font.measureText("Graphics", 24.0f).x > 60.0f);

    sokoban::UiContext ui(font);
    ui.beginFrame({ 1280.0f, 720.0f }, {}, false, false);
    ui.text({ 10.0f, 10.0f }, "Audio", { 1.0f, 1.0f, 1.0f, 1.0f });
    ui.endFrame();
    CHECK(!ui.drawData().commands.empty());
    CHECK(std::ranges::all_of(ui.drawData().commands, [](const auto& command) {
        return command.kind == sokoban::UiDrawKind::FontGlyph;
    }));

    ui.beginFrame({ 1280.0f, 720.0f }, {}, false, false);
    ui.panel({ { 40.0f, 60.0f }, { 300.0f, 240.0f } }, sokoban::UiPanelPattern::Diamonds);
    ui.endFrame();
    CHECK(ui.drawData().commands.size() == 1);
    CHECK(ui.drawData().commands.back().kind == sokoban::UiDrawKind::PanelPaper);
    CHECK(ui.drawData().commands.back().paper == sokoban::UiPaper::Sheet);
    CHECK(ui.drawData().commands.back().panelPattern == sokoban::UiPanelPattern::Diamonds);

    ui.beginFrame({ 1280.0f, 720.0f }, {}, false, false);
    ui.textureImage(
        { { 20.0f, 30.0f }, { 300.0f, 120.0f } },
        sokoban::RenderTexture { 7 },
        { {}, { 1.0f, 1.0f } },
        { 1.0f, 1.0f, 1.0f, 1.0f },
        sokoban::NineSlice::preserveSourcePixels(
            { 0.1f, 0.2f, 0.3f, 0.4f }, 2.0f));
    ui.endFrame();
    CHECK(ui.drawData().commands.size() == 1);
    const sokoban::NineSlice& nineSlice =
        ui.drawData().commands.front().nineSlice;
    CHECK(nineSlice.enabled());
    CHECK(nineSlice.sourceBorders.x == 0.1f);
    CHECK(nineSlice.sourceBorders.y == 0.2f);
    CHECK(nineSlice.sourceBorders.z == 0.3f);
    CHECK(nineSlice.sourceBorders.w == 0.4f);
    CHECK(nineSlice.scaleMode ==
        sokoban::NineSliceScaleMode::PreserveSourcePixels);
    CHECK(nineSlice.sourcePixelScale == 2.0f);
}

void testHeadingTypography()
{
    using namespace sokoban;
    TEST("headingTypography");
    auto font = FontAtlas::loadDefault(assetRoot);
    UiContext ui(font);
    ui.beginFrame({ 640, 360 }, {}, false, false);
    constexpr std::string_view title = "Sokoban Maker";
    constexpr float size = 24.0f;
    const auto& body = ui.layoutText(title, size);
    const auto& heading = ui.layoutText(title, size, TextLayoutPurpose::Heading);
    const auto& editing = ui.layoutText(title, size, TextLayoutPurpose::Editing);
    CHECK(body.glyphs.front().face == 0);
    CHECK(editing.glyphs.front().face == body.glyphs.front().face);
    CHECK(heading.glyphs.front().face == config::uiHeadingFontIndex);
    CHECK(heading.ascent == body.ascent && heading.lineHeight == body.lineHeight);
    CHECK(ui.measureHeading(title, size) == heading.extent);
    CHECK(ui.measureText(title, size) == body.extent);

    // The same words in a label and a heading can wrap differently.
    CHECK(heading.extent.x > body.extent.x);
    const float width = (body.extent.x + heading.extent.x) * 0.5f;
    CHECK(ui.wrapText(title, width, size).size() == 1);
    CHECK(ui.wrapText(title, width, size, TextLayoutPurpose::Heading).size() == 2);
    CHECK(ui.wrapText(title, width, size).size() == 1);

    constexpr std::string_view arrow = "\xe2\x86\x94";
    const auto& symbol = ui.layoutText(arrow, size, TextLayoutPurpose::Heading);
    CHECK(symbol.glyphs.front().id != 0);
    CHECK(symbol.glyphs.front().face == ui.layoutText(arrow, size).glyphs.front().face);
    ui.endFrame();
}

void testShapedTextAndScalableIcons()
{
    TEST("shapedTextAndScalableIcons");
    auto font = sokoban::FontAtlas::loadDefault(assetRoot);
    CHECK(font.measureText("To", 32).x < font.measureText("T", 32).x + font.measureText("o", 32).x);
    const auto& shaped = font.layoutText("strong", 32);
    CHECK(shaped.glyphs.size() == 6);
    const auto n = shaped.glyphs[4];
    const auto bitmap = font.glyph(n, 32, sokoban::GlyphRendering::Coverage);
    const auto outline = font.glyph(n, 128);
    const auto larger = font.glyph(n, 256);
    CHECK(!bitmap.outline);
    CHECK(outline.outline);
    CHECK(outline.curveOffset == larger.curveOffset);
    CHECK(sokoban::approximately(larger.size.x - 2, (outline.size.x - 2) * 2));
    const auto x = static_cast<uint32_t>(std::lround(bitmap.uv.position.x * float(font.width())));
    const auto y = static_cast<uint32_t>(std::lround(bitmap.uv.position.y * float(font.height())));
    for (uint32_t row = 0; row < static_cast<uint32_t>(bitmap.size.y); ++row) {
        CHECK(font.pixels()[std::size_t(y + row) * font.width() + x] == std::byte {});
        CHECK(font.pixels()[std::size_t(y + row) * font.width() + x + static_cast<uint32_t>(bitmap.size.x) - 1] == std::byte {});
    }
    const auto phase = font.glyph(n, 32, sokoban::GlyphRendering::Coverage, 0.25f);
    CHECK(phase.uv.position != bitmap.uv.position);
    const uint64_t revision = font.updatesSince(0).revision;
    (void)font.glyph(n, 32, sokoban::GlyphRendering::Coverage, 0.25f);
    CHECK(font.updatesSince(revision).width == 0);

    const auto& greek = font.layoutText("\xce\x95\xce\xbb\xce\xbb\xce\xb7\xce\xbd\xce\xb9\xce\xba\xce\xac", 36);
    CHECK(!greek.glyphs.empty());
    CHECK(std::ranges::all_of(greek.glyphs, [](auto glyph) { return glyph.id != 0; }));
    // Include the bidirectional arrow used in custom text, covered by DejaVu.
    for (const std::string_view text : { "\xd9\x84\xd8\xa7", "\xd7\x90\xd7\x91\xd7\x92",
                                        "\xe0\xa4\x95\xe0\xa4\xbf", "\xe2\x86\x94" }) {
        const auto& layout = font.layoutText(text, 36);
        CHECK(!layout.glyphs.empty());
        CHECK(std::ranges::all_of(layout.glyphs, [](auto glyph) { return glyph.id != 0 && glyph.face != 0; }));
    }
    const auto& hebrew = font.layoutText("\xd7\x90\xd7\x91\xd7\x92", 36);
    CHECK(hebrew.glyphs.size() == 3);
    CHECK(hebrew.glyphs.front().cluster == 4);
    CHECK(hebrew.glyphs.back().cluster == 0);
    const auto& joined = font.layoutText("\xd9\x84\xd8\xa7", 36);
    const auto& isolatedLam = font.layoutText("\xd9\x84", 36);
    const auto& isolatedAlef = font.layoutText("\xd8\xa7", 36);
    CHECK(joined.glyphs.size() < 2 || joined.glyphs.front().id != isolatedAlef.glyphs.front().id ||
        joined.glyphs.back().id != isolatedLam.glyphs.front().id); // Contextual Arabic joining.
    CHECK(sokoban::textBoundaries("e\xcc\x81").size() == 1);
    CHECK(sokoban::textBoundaries("\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x91\xa7").size() == 1);
    CHECK(font.layoutText("bad\xff", 24).glyphs.size() == 4);
    const auto wrapped = sokoban::LecternDialog::wrapText("e\xcc\x81" "e\xcc\x81", 1,
        [](std::string_view text) { return float(sokoban::textBoundaries(text).size()); });
    CHECK(wrapped.size() == 2);
    CHECK(wrapped[0] == "e\xcc\x81");

    using Command = sokoban::IconPathCommand;
    const std::array path {
        Command { Command::Kind::Move, { { 0.1f, 0.1f } } },
        Command { Command::Kind::Line, { { 0.5f, 0.8f } } },
        Command { Command::Kind::Line, { { 0.9f, 0.1f } } },
        Command { Command::Kind::Close },
    };
    const uint32_t icon = font.registerIcon("controller.confirm", { path, 1 });
    CHECK(font.findIcon("controller.confirm") == icon);
    CHECK(font.findIcon("missing") == 0);
    sokoban::UiContext ui(font);
    const std::array runs { sokoban::UiInlineRun { .text = "Press " }, sokoban::UiInlineRun { .vectorIcon = icon },
        sokoban::UiInlineRun { .text = " to continue" } };
    const auto measured = ui.measureInlineText(runs, 64);
    CHECK(sokoban::approximately(measured.x, ui.measureText("Press ", 64).x + 64 + ui.measureText(" to continue", 64).x));
    ui.beginFrame({ 1280, 720 }, {}, false, false);
    ui.inlineText({ 10, 10 }, runs, { 1, 1, 1, 1 }, 64);
    ui.endFrame();
    CHECK(std::ranges::all_of(ui.drawData().commands, [](auto command) { return command.outlineGlyph; }));
    const auto glyph = font.iconGlyph(icon, 64);
    CHECK(std::ranges::any_of(ui.drawData().commands, [&](auto command) { return command.glyphCurveOffset == glyph.curveOffset; }));
    const auto layoutCount = font.cachedLayoutCount();
    (void)ui.measureInlineText(runs, 64);
    CHECK(font.cachedLayoutCount() == layoutCount);
}

void testPaperSurfaces()
{
    using namespace sokoban;
    const FontAtlas font = FontAtlas::load(fontPath);
    UiContext ui(font);
    const UiRect bounds { { 25, 20 }, { 100, 40 } };
    const UiRect clip { { 40, 10 }, { 160, 90 } };
    ui.beginFrame({ 320, 180 }, { 50, 62 }, false, false);
    ui.pushClip(clip);
    CHECK(!ui.hovered(bounds)); // Just below the control in its shadow.
    ui.buttonSurface(bounds, uiTheme::field, uiTheme::rule);
    {
        UiContext::PlainStyle maker(ui);
        ui.buttonSurface(bounds, uiTheme::field, uiTheme::rule);
        ui.panel(bounds);
    }
    ui.paperRect(bounds, uiTheme::accent, UiPaper::Swatch);
    ui.popClip();
    ui.endFrame();

    const auto& commands = ui.drawData().commands;
    CHECK(commands.size() == 4);
    if (commands.size() != 4) return;
    CHECK(std::ranges::all_of(commands, [&](const UiDrawCommand& command) {
        return command.rect == bounds && command.clip == clip;
    }));
    CHECK(commands[0].paper == UiPaper::Raised);
    CHECK(commands[1].paperScale > 0 && commands[1].paperScale < commands[0].paperScale);
    CHECK(commands[2].paper == UiPaper::Sheet && commands[2].panelPattern == UiPanelPattern::Plain);
    CHECK(commands[3].paper == UiPaper::Swatch && commands[3].color == uiTheme::accent);
    CHECK(commands[3].paperScale == commands[0].paperScale);
    CHECK(buttonPaper(false, true, false) == UiPaper::Hovered);
    CHECK(buttonPaper(true, true, false) == UiPaper::Focused);
    CHECK(buttonPaper(true, true, true) == UiPaper::Pressed);
    CHECK(buttonPaper(true, true, true, false) == UiPaper::Disabled);
}

void testButtonFeedback()
{
    TEST("sharedButtonFeedbackKeepsTheMarkerClearOfLabels");
    using namespace sokoban;
    using namespace uiControls;
    const auto font = FontAtlas::load(fontPath);
    UiContext ui(font);
    const UiRect box { { 10, 10 }, { 54, 32 } };
    const Vec2 pointer { 20, 20 };
    const auto markerCount = [&](Vec4 color, UiRect bounds) {
        return std::ranges::count_if(ui.drawData().commands, [&](const UiDrawCommand& cmd) {
            return cmd.kind == UiDrawKind::Solid && cmd.color == color &&
                cmd.rect.size.y > cmd.rect.size.x && ui.contains(bounds, cmd.rect.position) &&
                cmd.rect.position.x + cmd.rect.size.x <= buttonLabelBounds(bounds, 1).position.x;
        });
    };
    for (const auto tone : { ButtonTone::Normal, ButtonTone::Accent, ButtonTone::Danger }) {
        const auto draw = [&](Vec2 mouse, bool enabled) {
            ui.beginFrame({ 240, 100 }, UiPointerInput { .position = mouse });
            CHECK(!button(ui, box, "Apply", { .tone = tone, .enabled = enabled }));
            ui.endFrame();
            return ui.drawData().commands[0].color;
        };
        const auto idle = draw({}, true);
        CHECK(draw(pointer, true) != idle);
        CHECK(markerCount(uiTheme::brass, box) == 1);
        const auto disabled = draw({}, false);
        CHECK(draw(pointer, false) == disabled);
        CHECK(markerCount(uiTheme::brass, box) == 0);
    }
    constexpr std::array choices { ChoiceOption { 1, "A" }, ChoiceOption { 2, "B" } };
    int selected = 2;
    ui.beginFrame({ 240, 100 }, UiPointerInput { .position = pointer });
    CHECK(!segmentedControl(ui, { box.position, { 108, 32 } }, choices, selected));
    ui.endFrame();
    CHECK(selected == 2);
    CHECK(markerCount(uiTheme::brass, box) == 1);
    CHECK(markerCount(uiTheme::accent, { { 64, 10 }, box.size }) == 1);
}

void testPaperMotion()
{
    TEST("buttonMotionKeepsTheHitTargetAndMovesAllPrintedDetails");
    using namespace sokoban;
    const auto font = FontAtlas::load(fontPath);
    UiContext ui(font);
    const Vec2 viewport { 640, 360 };
    const UiRect box { { 20, 20 }, { 120, 40 } };
    const Vec2 edge { 32, 59.95f };
    constexpr float dt = 1.0f / 60.0f;
    const auto drawButton = [&](UiPointerInput input, bool enabled = true) {
        ui.beginFrame(viewport, input, dt);
        const bool activated = uiControls::button(ui, box, "Play", { .enabled = enabled });
        CHECK(activated == (enabled && input.pressedAt.has_value()));
        CHECK(ui.hovered(box) == UiContext::contains(box, input.position));
        ui.rect(box, uiTheme::rule);
        ui.endFrame();
        const auto& commands = ui.drawData().commands;
        CHECK(commands[commands.size() - 1].rect == box);
        const auto glyph = std::ranges::find(commands, UiDrawKind::FontGlyph, &UiDrawCommand::kind);
        CHECK(glyph != commands.end());
        return std::pair { commands[0].rect.position.y - box.position.y, glyph->rect.position.y };
    };
    const auto idle = drawButton({});
    const auto hover = drawButton({ .position = edge });
    CHECK(hover.first < 0 && hover.first > -1.5f);
    CHECK(std::abs(hover.second - idle.second - hover.first) < 0.001f);
    for (int i = 0; i < 12; ++i) (void)drawButton({ .position = edge });
    CHECK(drawButton({ .position = edge }).first == -1.5f);
    ui.beginFrame(viewport, { .position = edge, .pressedAt = edge, .releasedAt = edge }, 1.0f / 240.0f);
    CHECK(uiControls::button(ui, box, "Play"));
    ui.endFrame();
    CHECK(ui.drawData().commands[0].rect.position.y > box.position.y);
    CHECK(drawButton({ .position = edge, .down = true, .pressedAt = edge }).first > 0);
    CHECK(drawButton({ .position = edge, .releasedAt = edge }).first < 0);
    for (int i = 0; i < 12; ++i) (void)drawButton({});
    CHECK(drawButton({}) == idle);
    CHECK(drawButton({ .position = edge, .pressedAt = edge, .releasedAt = edge }).first > 0);
    CHECK(drawButton({ .position = edge }, false).first == 0);

    TEST("popupMotionReplaysOnlyPaintAndRetiresItOnClose");
    const auto drawSheet = [&](UiPopup id, float seconds) {
        ui.beginFrame(viewport, UiPointerInput {}, seconds);
        if (id != UiPopup::None) {
            const UiContext::Popup popup(ui, id);
            ui.rect({ {}, viewport }, uiTheme::veil);
            ui.panel(box);
            ui.pushClip(box);
            ui.line({ 30, 30 }, { 50, 30 }, uiTheme::ink, 2);
            ui.buttonSurface(box, uiTheme::field, uiTheme::brass);
            ui.colorGradient(box, {});
            ui.popClip();
        }
        ui.endFrame();
    };
    const auto checkTransition = [&] {
        const auto& c = ui.drawData().commands;
        CHECK(c.size() == 5);
        const float dy = c[1].rect.position.y - box.position.y;
        CHECK(dy > 0 && dy < 4);
        CHECK(c[0].rect.position.y == 0);
        CHECK(c[1].color.w > 0 && c[1].color.w < 1);
        CHECK(c[2].clip == c[1].rect);
        CHECK(std::abs(c[2].lineCorners[0].y - 29 - dy) < 0.001f);
        CHECK(c[3].effectOptions.w == c[3].color.w);
        CHECK(c[4].color.w == c[1].color.w);
        return c[1].color.w;
    };
    drawSheet(UiPopup::Title, dt);
    const float first = checkTransition();
    drawSheet(UiPopup::Title, dt);
    CHECK(checkTransition() > first);
    for (int i = 0; i < 10; ++i) drawSheet(UiPopup::Title, dt);
    CHECK(ui.drawData().commands[1].rect == box);
    ui.beginFrame(viewport, {}, dt);
    for (const auto id : { UiPopup::Title, UiPopup::Options }) {
        const UiContext::Popup popup(ui, id);
        ui.rect({ {}, viewport }, uiTheme::veil);
        ui.panel(box);
    }
    ui.endFrame();
    CHECK(ui.drawData().commands.size() == 2);
    CHECK(ui.drawData().commands[0].color == uiTheme::veil);
    CHECK(ui.drawData().commands[1].rect.position.y > box.position.y);
    drawSheet(UiPopup::Options, 0.1f);
    CHECK(ui.drawData().commands[1].rect == box);
    drawSheet(UiPopup::None, dt);
    const float fading = checkTransition();
    drawSheet(UiPopup::None, dt);
    CHECK(checkTransition() < fading);
    drawSheet(UiPopup::MakerHelp, dt);
    CHECK(checkTransition() == first);
    drawSheet(UiPopup::MakerHelp, 0.1f);
    drawSheet(UiPopup::None, 0.1f);
    CHECK(ui.drawData().commands.empty());
    drawSheet(UiPopup::Lectern, 0);
    CHECK(ui.drawData().commands[1].rect == box);
    drawSheet(UiPopup::None, 0);
    CHECK(ui.drawData().commands.empty());
    drawSheet(UiPopup::MakerOptions, 0.1f);
    ui.beginFrame({ 800, 600 }, UiPointerInput {}, dt);
    ui.endFrame();
    CHECK(ui.drawData().commands.empty());

    TEST("nestedConfirmationClosesOverTheStationaryParent");
    const auto drawMap = [&](bool confirm) {
        ui.beginFrame(viewport, {}, 0.05f);
        {
            const UiContext::Popup map(ui, UiPopup::MakerMap);
            ui.panel(box);
            if (confirm) {
                const UiContext::Popup child(ui, UiPopup::MakerMapConfirm);
                ui.panel(box);
            }
        }
        ui.endFrame();
    };
    for (int i = 0; i < 3; ++i) drawMap(true);
    drawMap(false);
    CHECK(ui.drawData().commands.size() == 2);
    CHECK(ui.drawData().commands[0].rect == box);
    CHECK(ui.drawData().commands[1].color.w < 1);
    drawMap(true);
    CHECK(ui.drawData().commands.size() == 2);
    for (int i = 0; i < 3; ++i) drawMap(false);
    CHECK(ui.drawData().commands.size() == 1);
}

void testReusableControls()
{
    const sokoban::FontAtlas font = sokoban::FontAtlas::load(fontPath);
    sokoban::UiContext ui(font);
    ui.beginFrame({ 400.0f, 200.0f }, { 50.0f, 25.0f }, true, true);
    CHECK(sokoban::uiControls::button(
        ui, { { 10.0f, 10.0f }, { 100.0f, 40.0f } }, "Button"));
    CHECK(ui.drawData().commands[0].paper == sokoban::UiPaper::Pressed);

    float value = 0.0f;
    ui.beginFrame({ 400.0f, 200.0f }, { 110.0f, 85.0f }, true, true);
    CHECK(sokoban::uiControls::slider(
        ui, "slider", { { 10.0f, 70.0f }, { 200.0f, 30.0f } },
        value, 0.0f, 1.0f));
    CHECK(value > 0.45f && value < 0.55f);
    CHECK(ui.drawData().commands[0].paper == sokoban::UiPaper::Inset);
    CHECK(ui.drawData().commands[2].paper == sokoban::UiPaper::Pressed);
    ui.endFrame();
    ui.beginFrame({ 400.0f, 200.0f }, {
        .position = { 110.0f, 85.0f },
        .releasedAt = sokoban::Vec2 { 260.0f, 120.0f },
    });
    CHECK(sokoban::uiControls::slider(
        ui, "slider", { { 10.0f, 70.0f }, { 200.0f, 30.0f } },
        value, 0.0f, 1.0f));
    CHECK(value == 1.0f);
    CHECK(ui.drawData().commands[2].paper == sokoban::UiPaper::Handle);
    ui.endFrame();

    value = 0.25f;
    ui.beginFrame({ 400.0f, 200.0f }, { 110.0f, 85.0f }, true, true);
    CHECK(!sokoban::uiControls::slider(
        ui, "disabled-slider", { { 10.0f, 70.0f }, { 200.0f, 30.0f } },
        value, 0.0f, 1.0f, false, false));
    CHECK(value == 0.25f);
    CHECK(std::ranges::all_of(ui.drawData().commands, [](const auto& command) {
        return command.kind == sokoban::UiDrawKind::Solid && command.color.w < 0.5f;
    }));

    constexpr std::array choices {
        sokoban::uiControls::ChoiceOption { 10, "Ten" },
        sokoban::uiControls::ChoiceOption { 20, "Twenty" },
        sokoban::uiControls::ChoiceOption { 30, "Thirty" },
    };
    int selectedChoice = 20;
    ui.beginFrame({ 400.0f, 200.0f }, {}, false, false);
    CHECK(sokoban::uiControls::segmentedControl(
        ui, { { 10.0f, 110.0f }, { 300.0f, 40.0f } },
        choices, selectedChoice, { .selectNext = true }));
    CHECK(selectedChoice == 30);

    ui.beginFrame({ 400.0f, 200.0f }, { 50.0f, 130.0f }, true, true);
    CHECK(sokoban::uiControls::segmentedControl(
        ui, { { 10.0f, 110.0f }, { 300.0f, 40.0f } },
        choices, selectedChoice));
    CHECK(selectedChoice == 10);

    constexpr std::array frameRateChoices {
        sokoban::uiControls::ChoiceOption { 0, "Unlimited" },
        sokoban::uiControls::ChoiceOption { 30, "30 FPS" },
        sokoban::uiControls::ChoiceOption { 60, "60 FPS" },
        sokoban::uiControls::ChoiceOption { 120, "120 FPS" },
        sokoban::uiControls::ChoiceOption { 144, "144 FPS" },
        sokoban::uiControls::ChoiceOption { 240, "240 FPS" },
    };
    constexpr std::array frameRateValues { 0, 30, 60, 120, 144, 240 };
    for (std::size_t index = 0; index < frameRateValues.size(); ++index) {
        int selectedFrameRate = frameRateValues[index];
        ui.beginFrame({ 400.0f, 200.0f }, { 20.0f, 130.0f }, true, true);
        CHECK(sokoban::uiControls::choiceStepper(
            ui, { { 10.0f, 110.0f }, { 300.0f, 40.0f } },
            frameRateChoices, selectedFrameRate));
        CHECK(selectedFrameRate == frameRateValues[
            (index + frameRateValues.size() - 1) % frameRateValues.size()]);

        selectedFrameRate = frameRateValues[index];
        ui.beginFrame({ 400.0f, 200.0f }, { 290.0f, 130.0f }, true, true);
        CHECK(sokoban::uiControls::choiceStepper(
            ui, { { 10.0f, 110.0f }, { 300.0f, 40.0f } },
            frameRateChoices, selectedFrameRate));
        CHECK(selectedFrameRate ==
            frameRateValues[(index + 1) % frameRateValues.size()]);
    }

    bool checked = false;
    ui.beginFrame({ 400.0f, 200.0f }, { 20.0f, 135.0f }, true, true);
    CHECK(sokoban::uiControls::checkbox(
        ui, { { 10.0f, 120.0f }, { 180.0f, 48.0f } },
        "Enabled", checked));
    CHECK(checked);
    CHECK(!sokoban::uiControls::checkbox(
        ui, { { 10.0f, 120.0f }, { 180.0f, 48.0f } },
        "Disabled", checked, false, true, 1.0f, false));
    CHECK(checked);
}

void testLayoutTree()
{
    sokoban::UiLayoutTree layout(
        sokoban::UiLayoutAxis::Vertical,
        { 10.0f, 10.0f, 10.0f, 10.0f });
    const sokoban::UiLayoutNode first = layout.item(layout.root(), 20.0f);
    const sokoban::UiLayoutNode group = layout.column(
        layout.root(), sokoban::UiLayoutSize::content(), 5.0f);
    (void)layout.item(group, 10.0f);
    (void)layout.item(group, 15.0f);
    const sokoban::UiLayoutNode afterGroup = layout.item(layout.root(), 20.0f);
    layout.flexibleSpacer(layout.root());
    const sokoban::UiLayoutNode bottom = layout.item(layout.root(), 30.0f);

    CHECK(layout.minimumSize().y == 120.0f);
    layout.arrange({ { 0.0f, 0.0f }, { 200.0f, 200.0f } });
    CHECK(!layout.overflowed());
    CHECK(layout.rect(first).position.y == 10.0f);
    CHECK(layout.rect(afterGroup).position.y == 60.0f);
    CHECK(layout.rect(bottom).position.y == 160.0f);

    (void)layout.item(group, 10.0f);
    CHECK(layout.minimumSize().y == 135.0f);
    layout.arrange({ { 0.0f, 0.0f }, { 200.0f, 200.0f } });
    CHECK(layout.rect(afterGroup).position.y == 75.0f);
    CHECK(layout.rect(bottom).position.y == 160.0f);

    sokoban::UiLayoutTree rowLayout(
        sokoban::UiLayoutAxis::Vertical,
        { 10.0f, 10.0f, 10.0f, 10.0f });
    const sokoban::UiLayoutNode row = rowLayout.row(
        rowLayout.root(), sokoban::UiLayoutSize::fixed(40.0f), 10.0f);
    const sokoban::UiLayoutNode fixed = rowLayout.item(row, 50.0f);
    const sokoban::UiLayoutNode fill = rowLayout.item(
        row, sokoban::UiLayoutSize::fill(), sokoban::UiLayoutSize::fill());
    rowLayout.arrange({ { 0.0f, 0.0f }, { 200.0f, 80.0f } });
    CHECK(rowLayout.rect(fixed).size.x == 50.0f);
    CHECK(rowLayout.rect(fill).position.x == 70.0f);
    CHECK(rowLayout.rect(fill).size.x == 120.0f);

    sokoban::UiLayoutTree overflowing;
    (void)overflowing.item(overflowing.root(), 80.0f);
    (void)overflowing.item(overflowing.root(), 80.0f);
    overflowing.arrange({ { 0.0f, 0.0f }, { 100.0f, 100.0f } });
    CHECK(overflowing.overflowed());
}

[[nodiscard]] bool rectInsideViewport(
    const sokoban::UiRect& rect,
    sokoban::Vec2 viewport)
{
    constexpr float tolerance = 0.01f;
    return rect.position.x >= -tolerance &&
        rect.position.y >= -tolerance &&
        rect.position.x + rect.size.x <= viewport.x + tolerance &&
        rect.position.y + rect.size.y <= viewport.y + tolerance;
}

[[nodiscard]] bool isFocusedOptionsCommand(
    const sokoban::UiDrawCommand& command)
{
    return (command.kind == sokoban::UiDrawKind::LatticeSurface &&
            command.effectOptions == sokoban::uiTheme::brass) ||
        (command.kind == sokoban::UiDrawKind::Solid && command.color == sokoban::uiTheme::focusKnob);
}

void testOptionsRemainReachableAtSupportedWindowSizes()
{
    TEST("optionsRemainReachableAtSupportedWindowSizes");
    const sokoban::FontAtlas font = sokoban::FontAtlas::load(fontPath);
    sokoban::UiContext ui(font);
    sokoban::OptionsMenuView view;
    sokoban::UserSettings settings;
    settings.video.vsync = false;
    settings.video.customRenderScale = true;
    settings.video.ambientOcclusion = true;

    constexpr std::array viewports {
        sokoban::Vec2 { 640.0f, 480.0f },
        sokoban::Vec2 { 960.0f, 600.0f },
        sokoban::Vec2 { 1280.0f, 720.0f },
        sokoban::Vec2 { 1920.0f, 1080.0f },
    };
    constexpr std::array pages {
        sokoban::OptionsMenuPage::Graphics,
        sokoban::OptionsMenuPage::Audio,
        sokoban::OptionsMenuPage::Controls,
        sokoban::OptionsMenuPage::EditorControls,
    };

    for (const sokoban::Vec2 viewport : viewports) {
        sokoban::OptionsMenuState mainState {
            .open = true,
            .allowTitleExit = true,
            .page = sokoban::OptionsMenuPage::Main,
        };
        constexpr std::array sectionRows {
            sokoban::OptionsMenuRowId::Graphics,
            sokoban::OptionsMenuRowId::Audio,
            sokoban::OptionsMenuRowId::Controls,
        };
        for (std::size_t index = 0; index < sectionRows.size(); ++index) {
            mainState.selectedRow = static_cast<int>(index);
            ui.beginFrame(viewport, {}, false, false);
            (void)view.draw(ui, viewport, mainState, settings);
            ui.endFrame();
            const auto focused = std::ranges::find_if(
                ui.drawData().commands,
                isFocusedOptionsCommand);
            CHECK(focused != ui.drawData().commands.end());
            if (focused == ui.drawData().commands.end()) {
                continue;
            }
            CHECK(focused->kind == sokoban::UiDrawKind::LatticeSurface &&
                focused->lattice.shape == sokoban::UiSurfaceShape::Plain);
            const sokoban::Vec2 clickPosition {
                focused->rect.position.x + focused->rect.size.x * 0.5f,
                focused->rect.position.y + focused->rect.size.y * 0.5f,
            };
            ui.beginFrame(viewport, clickPosition, true, true);
            const std::optional<sokoban::OptionsMenuIntent> clicked =
                view.draw(ui, viewport, mainState, settings);
            ui.endFrame();
            const auto* activate = clicked
                ? std::get_if<sokoban::options::intent::ActivateRow>(&*clicked)
                : nullptr;
            CHECK(activate != nullptr);
            CHECK(activate != nullptr &&
                activate->row == sectionRows[index]);
        }

        for (const sokoban::OptionsMenuPage page : pages) {
            sokoban::OptionsMenuState state {
                .open = true,
                .page = page,
            };
            const auto rows =
                sokoban::optionsMenuRows(state, settings);
            for (std::size_t index = 0; index < rows.size(); ++index) {
                state.selectedRow = static_cast<int>(index);
                ui.beginFrame(viewport, {}, false, false);
                CHECK(!view.draw(ui, viewport, state, settings).has_value());
                ui.endFrame();
                CHECK(std::ranges::all_of(
                    ui.drawData().commands,
                    [&](const sokoban::UiDrawCommand& command) {
                        return rectInsideViewport(
                            command.clip.value_or(command.rect), viewport);
                    }));
                CHECK(std::ranges::any_of(
                    ui.drawData().commands,
                    isFocusedOptionsCommand));
            }

            // Keyboard and controller navigation share this semantic intent.
            // Walking the complete row list proves focus does not strand an
            // item outside the responsive layout.
            state.selectedRow = 0;
            for (std::size_t index = 1; index < rows.size(); ++index) {
                const sokoban::OptionsMenuReduction reduction =
                    sokoban::reduceOptionsMenu(
                        state,
                        settings,
                        sokoban::options::intent::Navigate { 1 });
                state = reduction.state;
                CHECK(state.selectedRow == static_cast<int>(index));
            }

            // Back remains a visible pointer target at every supported size.
            state.selectedRow = static_cast<int>(rows.size()) - 1;
            CHECK(rows.back().id == sokoban::OptionsMenuRowId::Back);
            ui.beginFrame(viewport, {}, false, false);
            (void)view.draw(ui, viewport, state, settings);
            ui.endFrame();
            const auto focused = std::ranges::find_if(
                ui.drawData().commands,
                isFocusedOptionsCommand);
            CHECK(focused != ui.drawData().commands.end());
            if (focused == ui.drawData().commands.end()) {
                continue;
            }
            const sokoban::Vec2 clickPosition {
                focused->rect.position.x + focused->rect.size.x * 0.5f,
                focused->rect.position.y + focused->rect.size.y * 0.5f,
            };
            ui.beginFrame(viewport, clickPosition, true, true);
            const std::optional<sokoban::OptionsMenuIntent> clicked =
                view.draw(ui, viewport, state, settings);
            ui.endFrame();
            const auto* activate = clicked
                ? std::get_if<sokoban::options::intent::ActivateRow>(&*clicked)
                : nullptr;
            CHECK(activate != nullptr);
            CHECK(activate != nullptr &&
                activate->row == sokoban::OptionsMenuRowId::Back);
        }
    }
}

void testOptionsOverflowScrolling()
{
    TEST("optionsOverflowScrolling");
    using namespace sokoban;
    const FontAtlas font = FontAtlas::load(fontPath);
    UiContext ui(font);
    OptionsMenuView view;
    UserSettings settings;
    settings.video.uiScalePercent = 100; // Baseline scrollbar geometry at the fixture's three sizes.
    settings.video.vsync = false;
    settings.video.customRenderScale = true;
    settings.video.ambientOcclusion = true;
    OptionsMenuState state {
        .open = true,
        .page = OptionsMenuPage::Graphics,
    };
    constexpr Vec2 viewport { 640.0f, 480.0f };
    const auto draw = [&](Vec2 pointer, OptionsMenuViewInput input = {}) {
        ui.beginFrame(viewport, pointer, false, false);
        CHECK(!view.draw(ui, viewport, state, settings, nullptr, nullptr, input));
        ui.endFrame();
    };
    const auto thumb = [&] {
        const auto it = std::ranges::find_if(ui.drawData().commands,
            [](const UiDrawCommand& command) {
                return command.kind == UiDrawKind::LatticeSurface && command.color == uiTheme::mutedInk &&
                    command.rect.size.y > command.rect.size.x;
            });
        CHECK(it != ui.drawData().commands.end());
        return it == ui.drawData().commands.end() ? UiRect {} : it->rect;
    };

    draw({});
    const UiRect initialThumb = thumb();
    const auto clippedCommand = std::ranges::find_if(ui.drawData().commands,
        [](const UiDrawCommand& command) { return command.clip.has_value(); });
    CHECK(clippedCommand != ui.drawData().commands.end());
    if (clippedCommand == ui.drawData().commands.end()) {
        return;
    }
    const UiRect clip = *clippedCommand->clip;
    const Vec2 inside = clip.position + clip.size * 0.5f;
    draw({}, { .wheelY = -100.0f });
    CHECK(thumb().position == initialThumb.position);
    draw(inside, { .wheelY = -100.0f, .wheelPosition = Vec2 {} });
    CHECK(thumb().position == initialThumb.position);
    draw({}, { .wheelY = -0.5f, .wheelPosition = inside });
    const float fractionalPosition = thumb().position.y;
    CHECK(fractionalPosition > initialThumb.position.y);
    draw(inside);
    CHECK(thumb().position.y == fractionalPosition);
    draw(inside, { .wheelY = -100.0f });
    CHECK(thumb().position.y > fractionalPosition);
    draw(inside, { .revealSelection = true });
    CHECK(thumb().position.y < fractionalPosition);
    CHECK(std::ranges::any_of(ui.drawData().commands, isFocusedOptionsCommand));

    const UiRect beforeDrag = thumb();
    const Vec2 press = beforeDrag.position + beforeDrag.size * 0.25f;
    ui.beginFrame(viewport, {
        .position = press + Vec2 { 0.0f, 12.0f },
        .down = true,
        .pressedAt = press,
    });
    CHECK(!view.draw(ui, viewport, state, settings));
    ui.endFrame();
    checkNear(thumb().position.y, beforeDrag.position.y + 12.0f,
        "scrollbar keeps the original grab point");

    // A render-scale preview still commits on release after its row scrolls
    // outside the body. Drawing is clipped without skipping the control.
    state.customRenderScalePreview = 42;
    constexpr Vec2 shortViewport { 640.0f, 260.0f };
    ui.beginFrame(shortViewport, { 320.0f, 180.0f }, false, false);
    const auto released = view.draw(ui, shortViewport, state, settings,
        nullptr, nullptr, { .wheelY = -100.0f });
    ui.endFrame();
    const auto* commit = released
        ? std::get_if<options::intent::SetSlider>(&*released) : nullptr;
    CHECK(commit && commit->row == OptionsMenuRowId::CustomRenderScale &&
        commit->commit);
    state.customRenderScalePreview.reset();

    constexpr Vec2 largeViewport { 1280.0f, 1400.0f };
    ui.beginFrame(largeViewport, {}, false, false);
    CHECK(!view.draw(ui, largeViewport, state, settings));
    ui.endFrame();
    CHECK(std::ranges::none_of(ui.drawData().commands,
        [](const UiDrawCommand& command) { return command.clip.has_value(); }));
    draw({});
    CHECK(thumb().position == initialThumb.position);
}

void testControlsSearchFiltersRemappableActions()
{
    TEST("controlsSearchFiltersRemappableActions");
    using namespace sokoban;
    const auto font = FontAtlas::load(fontPath);
    UiContext ui(font);
    OptionsMenuView view;
    const UserSettings settings;
    OptionsMenuState state { .open = true, .page = OptionsMenuPage::Controls };
    constexpr Vec2 viewport { 640.0f, 480.0f };
    const auto draw = [&](UiPointerInput pointer = {}) {
        ui.beginFrame(viewport, pointer);
        CHECK(!view.draw(ui, viewport, state, settings));
        ui.endFrame();
    };

    CHECK(view.focusControlsSearch(state));
    draw();
    auto* target = view.activeTextEdit(state);
    CHECK(target != nullptr);
    if (!target) return;
    const UiRect originalCaret = view.textCaret();
    CHECK(originalCaret.size.y > 0.0f);

    target->setComposition("move", 4, 0);
    CHECK(view.controlsSearchQuery(state) == std::string_view {});
    CHECK(target->insert("doWN  move"));
    const auto query = view.controlsSearchQuery(state);
    CHECK(query == std::string_view("doWN  move"));
    if (!query) return;
    state = reduceOptionsMenu(state, settings,
        options::intent::SetControlsFilter { std::string(*query) }).state;
    draw();
    CHECK(view.textCaret().position.y == originalCaret.position.y);

    const auto rows = optionsMenuRows(state, settings);
    CHECK(std::ranges::count_if(rows, [](const OptionsMenuRow& row) {
        return row.kind == OptionsMenuRowKind::Binding;
    }) == 1);
    CHECK(rows[static_cast<std::size_t>(state.selectedRow)].id ==
        OptionsMenuRowId::MoveDown);
    CHECK(rows.back().id == OptionsMenuRowId::Back);

    view.blurControlsSearch();
    CHECK(view.activeTextEdit(state) == nullptr);
    CHECK(view.controlsSearchQuery(state) == query);
    const Vec2 click = originalCaret.position + Vec2 { 2.0f, 2.0f };
    CHECK(view.handleControlsSearchPress(ui, state, click, false));
    CHECK(view.activeTextEdit(state) == target);
    CHECK(target->insert("x"));
    const std::size_t caretAfterTyping = target->caret();
    draw({ .position = click, .down = true, .pressedAt = click });
    CHECK(view.activeTextEdit(state) == target);
    CHECK(target->caret() == caretAfterTyping);
    CHECK(view.handleControlsSearchPress(ui, state, { 0.0f, 0.0f }, false));
    CHECK(view.activeTextEdit(state) == nullptr);

    const auto capture = reduceOptionsMenu(state, settings,
        options::intent::ActivateSelected {}).state;
    CHECK(capture.capturingAction == InputAction::MoveDown);
    CHECK(!view.focusControlsSearch(capture));
    CHECK(view.activeTextEdit(capture) == nullptr);
    state = reduceOptionsMenu(state, settings,
        options::intent::SetControlsFilter { "no such action" }).state;
    CHECK(std::ranges::none_of(optionsMenuRows(state, settings), [](const OptionsMenuRow& row) {
        return row.kind == OptionsMenuRowKind::Binding;
    }));
    state = reduceOptionsMenu(state, settings, options::intent::Back {}).state;
    CHECK(state.controlsFilter.empty());
    draw();
    CHECK(!view.controlsSearchQuery(state));
}

void testOptionsNavigationAndSettings()
{
    const sokoban::FontAtlas font = sokoban::FontAtlas::load(fontPath);
    sokoban::UiContext ui(font);
    sokoban::OptionsMenu menu;
    sokoban::OptionsMenuView view;
    sokoban::UserSettings settings;
    menu.open();

    auto draw = [&](sokoban::OptionsMenuInput input = {}) {
        std::optional<sokoban::OptionsAction> result =
            menu.handleInput(settings, input);
        applySettingsChange(result, settings);
        ui.beginFrame({ 1280.0f, 720.0f }, {}, false, false);
        const std::optional<sokoban::OptionsMenuIntent> intent =
            view.draw(
                ui,
                { 1280.0f, 720.0f },
                menu.state(),
                settings);
        ui.endFrame();
        if (intent) {
            const std::optional<sokoban::OptionsAction> pointerResult =
                menu.dispatch(settings, *intent);
            applySettingsChange(pointerResult, settings);
            if (pointerResult) {
                result = pointerResult;
            }
        }
        return result;
    };

    draw({ .confirm = true });
    CHECK(menu.page() == sokoban::OptionsMenu::Page::Graphics);
    CHECK(std::ranges::all_of(
        ui.drawData().commands,
        [](const sokoban::UiDrawCommand& command) {
            if (command.kind != sokoban::UiDrawKind::FontGlyph) {
                return true;
            }
            constexpr float tolerance = 0.01f;
            return command.rect.position.x >= -tolerance &&
                command.rect.position.y >= -tolerance &&
                command.rect.position.x + command.rect.size.x <=
                    1280.0f + tolerance &&
                command.rect.position.y + command.rect.size.y <=
                    720.0f + tolerance;
        }));
    // Past the quality preset, the frame rate limit and power saving.
    draw({ .down = true });
    draw({ .down = true });
    draw({ .down = true });
    const auto graphicsChange = draw({ .left = true });
    CHECK(settingsChanged(graphicsChange));
    CHECK(settings.video.antiAliasingSamples == 2);
    draw({ .down = true });
    const auto scaleChange = draw({ .right = true });
    CHECK(settingsChanged(scaleChange));
    CHECK(settings.video.renderScalePercent == 75);
    draw({ .down = true });
    const auto customEnabled = draw({ .confirm = true });
    CHECK(settingsChanged(customEnabled));
    CHECK(settings.video.customRenderScale);

    settings.video.renderScalePercent = 75;
    settings.video.customRenderScale = true;
    settings.video.customRenderScalePercent = 100;
    menu.open();
    draw({ .confirm = true });
    draw({ .down = true });
    draw({ .down = true });
    draw({ .down = true });
    draw({ .down = true });
    draw({ .down = true });
    const auto customChange = draw({ .left = true });
    CHECK(settingsChanged(customChange));
    CHECK(settings.video.customRenderScalePercent == 99);
    const auto customDisabled = draw({ .confirm = true });
    CHECK(settingsChanged(customDisabled));
    CHECK(!settings.video.customRenderScale);
    menu.back();
    CHECK(menu.page() == sokoban::OptionsMenu::Page::Main);

    draw({ .down = true });
    draw({ .confirm = true });
    CHECK(menu.page() == sokoban::OptionsMenu::Page::Audio);
    const float oldMaster = settings.audio.masterVolume;
    const auto audioChange = draw({ .left = true });
    CHECK(settingsChanged(audioChange));
    CHECK(settings.audio.masterVolume < oldMaster);

    menu.requestQuitConfirmation();
    draw({ .down = true });
    const std::optional<sokoban::OptionsAction> quit = draw({ .confirm = true });
    CHECK(quit.has_value() && std::holds_alternative<sokoban::options::Quit>(*quit));
    menu.back();
    CHECK(menu.page() == sokoban::OptionsMenu::Page::Main);
}

void testAudioOptionsExposeAndAdjustSoundEffects()
{
    TEST("audioOptionsExposeAndAdjustSoundEffects");
    using namespace sokoban;
    UserSettings settings;
    settings.audio.soundVolume = 0.6f;
    OptionsMenu menu;
    menu.open();
    CHECK(!menu.dispatch(settings,
        options::intent::ActivateRow { OptionsMenuRowId::Audio }));

    const auto rows = optionsMenuRows(menu.state(), settings);
    CHECK(rows.size() == 4);
    CHECK(rows[0].id == OptionsMenuRowId::MasterVolume);
    CHECK(rows[1].id == OptionsMenuRowId::MusicVolume);
    CHECK(rows[2].id == OptionsMenuRowId::SoundVolume);
    CHECK(rows[2].kind == OptionsMenuRowKind::Slider);
    CHECK(rows[2].label == "Sound effects volume");
    CHECK(rows[2].sliderValue == settings.audio.soundVolume);
    CHECK(rows[2].sliderMinimum == 0.0f);
    CHECK(rows[2].sliderMaximum == 1.0f);
    CHECK(rows.back().id == OptionsMenuRowId::Back);

    // Keyboard and controller navigation share these semantic inputs.
    CHECK(!menu.handleInput(settings, { .down = true }));
    CHECK(!menu.handleInput(settings, { .down = true }));
    CHECK(menu.selectedRow() == 2);
    const auto quieter = menu.handleInput(settings, { .left = true });
    CHECK(settingsChanged(quieter));
    applySettingsChange(quieter, settings);
    checkNear(settings.audio.soundVolume, 0.55f, "sound-effects volume step");
    const auto louder = menu.handleInput(settings, { .right = true });
    CHECK(settingsChanged(louder));
    applySettingsChange(louder, settings);
    checkNear(settings.audio.soundVolume, 0.6f, "sound-effects reverse step");
    CHECK(settings.audio.masterVolume == config::masterVolume);
    CHECK(settings.audio.musicVolume == config::musicVolume);
    CHECK(!menu.handleInput(settings, { .confirm = true }));

    for (const float value : { 0.37f, -0.5f, 1.5f }) {
        const auto reduction = reduceOptionsMenu(menu.state(), settings,
            options::intent::SetSlider { OptionsMenuRowId::SoundVolume, value });
        CHECK(settingsChanged(reduction.action));
        applySettingsChange(reduction.action, settings);
        checkNear(settings.audio.soundVolume, std::clamp(value, 0.0f, 1.0f),
            "sound-effects slider uses normalized settings");
        CHECK(settings.audio.masterVolume == config::masterVolume);
        CHECK(settings.audio.musicVolume == config::musicVolume);
    }
    CHECK(!reduceOptionsMenu(menu.state(), settings,
        options::intent::SetSlider { OptionsMenuRowId::SoundVolume, 1.0f }).action);
    CHECK(!menu.handleInput(settings, { .right = true }));

    // Exercise the rendered slider and reducer together, so pointer input
    // cannot silently fall through to a different volume setting.
    settings.audio.soundVolume = 0.6f;
    const FontAtlas font = FontAtlas::load(fontPath);
    UiContext ui(font);
    OptionsMenuView view;
    constexpr Vec2 viewport { 1280.0f, 720.0f };
    ui.beginFrame(viewport, {}, false, false);
    CHECK(!view.draw(ui, viewport, menu.state(), settings));
    ui.endFrame();
    const auto knob = std::ranges::find_if(ui.drawData().commands,
        [](const UiDrawCommand& command) {
            return command.kind == UiDrawKind::Solid &&
                command.color == uiTheme::focusKnob;
        });
    CHECK(knob != ui.drawData().commands.end());
    if (knob == ui.drawData().commands.end()) {
        return;
    }
    const Vec2 press = knob->rect.position +
        Vec2 { knob->rect.size.x * 0.25f, knob->rect.size.y * 0.5f };
    ui.beginFrame(viewport, press, true, true);
    const auto pointerIntent = view.draw(ui, viewport, menu.state(), settings);
    ui.endFrame();
    const auto* slider = pointerIntent
        ? std::get_if<options::intent::SetSlider>(&*pointerIntent) : nullptr;
    CHECK(slider && slider->row == OptionsMenuRowId::SoundVolume && slider->commit);
    if (slider == nullptr) {
        return;
    }
    const auto pointerChange = menu.dispatch(settings, *pointerIntent);
    CHECK(settingsChanged(pointerChange));
    applySettingsChange(pointerChange, settings);
    CHECK(settings.audio.soundVolume < 0.6f);
    CHECK(settings.audio.soundVolume == slider->value);
    CHECK(settings.audio.masterVolume == config::masterVolume);
    CHECK(settings.audio.musicVolume == config::musicVolume);
}

void testUiScaleDragAndNavigation()
{
    TEST("uiScaleDragAndNavigation");
    using namespace sokoban;
    UserSettings settings;
    settings.video.makerUiScalePercent = 90;
    settings.video.renderScalePercent = 75;
    settings.video.customRenderScale = true;
    settings.video.customRenderScalePercent = 67;
    const auto initial = settings;
    OptionsMenu menu;
    menu.open();
    const auto rows = optionsMenuRows(menu.state(), settings);
    const auto item = std::ranges::find(rows, OptionsMenuRowId::UiScale, &OptionsMenuRow::id);
    CHECK(item != rows.end());
    if (item == rows.end()) return;
    CHECK(item->label == "UI Scale" && item->kind == OptionsMenuRowKind::Slider);
    CHECK(item->sliderMinimum == 0.75f && item->sliderValue == 1.25f && item->sliderMaximum == 1.75f);
    CHECK(std::ranges::count(rows, OptionsMenuRowKind::Slider, &OptionsMenuRow::kind) == 1);
    for (auto it = rows.begin(); it != item; ++it) (void)menu.handleInput(settings, { .down = true });
    applySettingsChange(menu.handleInput(settings, { .left = true }), settings);
    CHECK(settings.video.uiScalePercent == 120);
    applySettingsChange(menu.handleInput(settings, { .right = true }), settings);
    CHECK(settings == initial);

    const auto font = FontAtlas::load(fontPath);
    UiContext ui(font);
    OptionsMenuView view;
    Vec2 viewport {1920, 1440};
    const auto frame = [&](UiPointerInput pointer = {}) {
        ui.beginFrame(viewport, pointer);
        auto intent = view.draw(ui, viewport, menu.state(), settings);
        ui.endFrame();
        return intent;
    };
    const auto panelWidth = [&] {
        const auto& commands = ui.drawData().commands;
        const auto panel = std::ranges::find(commands, UiDrawKind::PanelPaper, &UiDrawCommand::kind);
        CHECK(panel != commands.end());
        return panel != commands.end() ? panel->rect.size.x : 0.0f;
    };
    const auto knobCenter = [&] {
        const auto& commands = ui.drawData().commands;
        const auto knob = std::ranges::find_if(commands, [](const UiDrawCommand& c) {
            return c.kind == UiDrawKind::Solid && c.color == uiTheme::focusKnob;
        });
        CHECK(knob != commands.end());
        return knob == commands.end() ? Vec2{} : knob->rect.position + knob->rect.size * 0.5f;
    };
    const auto glyphs = [&] {
        std::vector<std::pair<UiRect, uint32_t>> result;
        for (const auto& c : ui.drawData().commands)
            if (c.kind == UiDrawKind::FontGlyph) result.emplace_back(c.uvRect, c.glyphCurveOffset);
        return result;
    };
    CHECK(!frame());
    const auto start = knobCenter();
    const float originalWidth = panelWidth();
    const auto originalGlyphs = glyphs();
    const Vec2 outside {viewport.x + 10, start.y + 90};
    CHECK(!frame({ .position = start, .down = true, .pressedAt = start }));
    CHECK(!frame({ .position = outside, .down = true }));
    CHECK(knobCenter().x > start.x);
    CHECK(panelWidth() == originalWidth);
    const auto previewGlyphs = glyphs();
    CHECK(previewGlyphs != originalGlyphs);
    const auto release = frame({ .position = outside, .releasedAt = outside });
    CHECK(release.has_value());
    if (!release) return;
    applySettingsChange(menu.dispatch(settings, *release), settings);
    CHECK(settings.video.uiScalePercent == 175);
    CHECK(!frame());
    CHECK(panelWidth() > originalWidth * 1.35f);
    CHECK(!menu.handleInput(settings, { .right = true }));
    CHECK(settings.video.renderScalePercent == initial.video.renderScalePercent &&
          settings.video.customRenderScale == initial.video.customRenderScale &&
          settings.video.customRenderScalePercent == initial.video.customRenderScalePercent);

    // Loss of capture may be followed by a release anywhere in the window.
    // Discard its provisional value in that case.
    const Vec2 secondPress = knobCenter() - Vec2{100.0f, 0.0f};
    CHECK(!frame({ .position = secondPress, .down = true, .pressedAt = secondPress }));
    ui.cancelPointerInteraction();
    CHECK(!frame({ .position = secondPress, .releasedAt = secondPress }));
    CHECK(settings.video.uiScalePercent == 175);
    CHECK(settings.video.makerUiScalePercent == initial.video.makerUiScalePercent);

    // At the smallest supported viewport the enlarged page scrolls to Back.
    viewport = {640, 480};
    for (auto it = item; it != rows.end() && it->id != OptionsMenuRowId::Back; ++it)
        (void)menu.handleInput(settings, { .down = true });
    CHECK(!frame());
    const auto& commands = ui.drawData().commands;
    const auto focus = std::ranges::find_if(commands, isFocusedOptionsCommand);
    CHECK(focus != commands.end());
    if (focus == commands.end()) return;
    CHECK(focus->clip.has_value());
    const auto target = focus->rect.position + focus->rect.size * 0.5f;
    const auto back = frame({ .position = target, .down = true, .pressedAt = target });
    const auto* activation = back ? std::get_if<options::intent::ActivateRow>(&*back) : nullptr;
    CHECK(activation && activation->row == OptionsMenuRowId::Back);
}

void testOptionsSemanticSoundsAndBindingAcceptance()
{
    TEST("optionsSemanticSoundsAndBindingAcceptance");
    using namespace sokoban;
    OptionsMenu menu;
    UserSettings settings;
    menu.open();
    CHECK(menu.takeSounds().empty());
    CHECK(!menu.handleInput(settings, { .down = true }));
    CHECK(menu.takeSounds() == std::vector<UiSound> { UiSound::Navigate });
    CHECK(!menu.handleInput(settings, { .confirm = true }));
    CHECK(menu.page() == OptionsMenuPage::Audio);
    CHECK(menu.takeSounds() == std::vector<UiSound> { UiSound::Confirm });
    const auto adjusted = menu.handleInput(settings, { .right = true });
    CHECK(settingsChanged(adjusted));
    applySettingsChange(adjusted, settings);
    CHECK(menu.takeSounds() == std::vector<UiSound> { UiSound::Adjust });
    CHECK(menu.takeSounds().empty());
    CHECK(!menu.handleInput(settings, { .confirm = true }));
    CHECK(menu.takeSounds().empty()); // Confirming a slider does nothing.
    menu.back();
    CHECK(menu.takeSounds() == std::vector<UiSound> { UiSound::Back });

    // Disabled choices do not claim a successful confirmation/adjustment.
    const OptionsMenuState graphics { .open = true, .page = OptionsMenuPage::Graphics };
    const auto disabled = reduceOptionsMenu(graphics, settings,
        options::intent::SetToggle { OptionsMenuRowId::AllowTearing, true });
    CHECK(!disabled.action && !disabled.sound);
    const auto toggledByKey = reduceOptionsMenu(graphics, settings,
        options::intent::ActivateRow { OptionsMenuRowId::Vsync });
    const auto toggledByPointer = reduceOptionsMenu(graphics, settings,
        options::intent::SetToggle { OptionsMenuRowId::Vsync, false });
    CHECK(toggledByKey.sound == UiSound::Adjust);
    CHECK(toggledByPointer.sound == toggledByKey.sound);

    CHECK(!menu.dispatch(settings, options::intent::ActivateRow { OptionsMenuRowId::Controls }));
    CHECK(!menu.dispatch(settings, options::intent::ActivateRow { OptionsMenuRowId::MoveUp }));
    CHECK(menu.capturingBinding());
    (void)menu.takeSounds();
    CHECK(!menu.provideBindingCandidate(settings, GamepadButtonBinding { "east" }));
    CHECK(menu.takeSounds().empty()); // Inactive input device is ignored.
    const auto accepted = menu.provideBindingCandidate(settings, KeyboardBinding { "K" });
    CHECK(settingsChanged(accepted));
    applySettingsChange(accepted, settings);
    CHECK(!menu.capturingBinding());
    CHECK(menu.takeSounds() == std::vector<UiSound> { UiSound::BindingAccepted });
    CHECK(!menu.dispatch(settings, options::intent::ActivateRow { OptionsMenuRowId::MoveUp }));
    (void)menu.takeSounds();
    CHECK(!menu.provideBindingCandidate(settings, KeyboardBinding { "K" }));
    CHECK(menu.takeSounds() == std::vector<UiSound> { UiSound::BindingAccepted });
}

void testSliderFeedbackIsOncePerActualPointerAdjustment()
{
    TEST("sliderFeedbackIsOncePerActualPointerAdjustment");
    using namespace sokoban;
    const FontAtlas font = FontAtlas::load(fontPath);
    UiContext ui(font);
    OptionsMenuView view;
    OptionsMenu menu;
    UserSettings settings;
    settings.audio.soundVolume = 0.6f;
    menu.open();
    CHECK(!menu.dispatch(settings, options::intent::ActivateRow { OptionsMenuRowId::Audio }));
    CHECK(!menu.handleInput(settings, { .down = true }));
    CHECK(!menu.handleInput(settings, { .down = true }));
    (void)menu.takeSounds();
    constexpr Vec2 viewport { 1280, 720 };
    const auto draw = [&](UiPointerInput pointer) {
        ui.beginFrame(viewport, pointer);
        const auto intent = view.draw(ui, viewport, menu.state(), settings);
        ui.endFrame();
        if (intent) applySettingsChange(menu.dispatch(settings, *intent), settings);
    };
    draw({});
    CHECK(menu.takeSounds().empty());
    const auto knob = std::ranges::find_if(ui.drawData().commands, [](const auto& command) {
        return command.kind == UiDrawKind::Solid &&
            command.color == uiTheme::focusKnob;
    });
    CHECK(knob != ui.drawData().commands.end());
    if (knob == ui.drawData().commands.end()) return;
    const Vec2 press = knob->rect.position + knob->rect.size * 0.25f;
    draw({ .position = press, .down = true, .pressedAt = press });
    CHECK(menu.takeSounds() == std::vector<UiSound> { UiSound::Adjust });
    const float first = settings.audio.soundVolume;
    const Vec2 dragged = press - Vec2 { 20, 0 };
    draw({ .position = dragged, .down = true });
    CHECK(settings.audio.soundVolume < first);
    CHECK(menu.takeSounds().empty());
    draw({ .position = dragged, .releasedAt = dragged });
    CHECK(menu.takeSounds().empty());
    const Vec2 next = dragged - Vec2 { 20, 0 };
    draw({ .position = next, .down = true, .pressedAt = next });
    CHECK(menu.takeSounds() == std::vector<UiSound> { UiSound::Adjust });
}

void testBookPageSoundsOnlyActualTurns()
{
    TEST("bookPageSoundsOnlyActualTurns");
    using namespace sokoban;
    const FontAtlas font = FontAtlas::load(fontPath);
    UiContext ui(font);
    LecternDialog dialog;
    dialog.turnPage(true, false);
    CHECK(dialog.takeSounds().empty());
    ui.beginFrame({ 640, 360 }, {}, false, false);
    dialog.draw(ui, { 640, 360 }, std::string(4000, 'W'));
    ui.endFrame();
    CHECK(dialog.takeSounds().empty());
    dialog.turnPage(false, true);
    CHECK(dialog.takeSounds() == std::vector<UiSound> { UiSound::PageTurn });
    dialog.turnPage(true, false);
    CHECK(dialog.takeSounds() == std::vector<UiSound> { UiSound::PageTurn });
    dialog.turnPage(true, false);
    dialog.turnPage(true, true);
    CHECK(dialog.takeSounds().empty());
}

void testFrameRateStepperPreservesSemanticValues()
{
    TEST("frameRateStepperPreservesSemanticValues");
    const sokoban::FontAtlas font = sokoban::FontAtlas::load(fontPath);
    sokoban::UiContext ui(font);
    sokoban::OptionsMenuView view;
    sokoban::OptionsMenuState state {
        .open = true,
        .page = sokoban::OptionsMenuPage::Graphics,
        .selectedRow = 1,
    };
    sokoban::UserSettings settings;
    constexpr std::array frameRateValues { 0, 30, 60, 120, 144, 240 };

    const auto draw = [&](const sokoban::UserSettings& current) {
        ui.beginFrame({ 1280.0f, 720.0f }, {}, false, false);
        const std::optional<sokoban::OptionsMenuIntent> intent = view.draw(
            ui, { 1280.0f, 720.0f }, state, current);
        ui.endFrame();
        return intent;
    };

    for (std::size_t index = 0; index < frameRateValues.size(); ++index) {
        settings.video.frameRateLimit = frameRateValues[index];
        CHECK(!draw(settings).has_value());

        for (const int direction : { -1, 1 }) {
            const sokoban::OptionsMenuReduction reduction =
                sokoban::reduceOptionsMenu(
                    state,
                    settings,
                    sokoban::options::intent::AdjustSelected { direction });
            const auto* changed = reduction.action
                ? std::get_if<sokoban::options::SettingsChanged>(
                      &*reduction.action)
                : nullptr;
            CHECK(changed != nullptr);
            if (changed == nullptr) {
                continue;
            }
            const std::size_t expectedIndex = direction < 0
                ? (index + frameRateValues.size() - 1) % frameRateValues.size()
                : (index + 1) % frameRateValues.size();
            CHECK(changed->settings.video.frameRateLimit ==
                frameRateValues[expectedIndex]);
            CHECK(!draw(changed->settings).has_value());
        }
    }

    // Display choices use contiguous values. Keep one here to ensure the same
    // semantic stepper adapter still leaves their valid idle state untouched.
    state.selectedRow = 17;
    settings.video.fullscreen = false;
    settings.video.windowMaximized = false;
    settings.video.windowWidth = 1280;
    settings.video.windowHeight = 720;
    CHECK(!draw(settings).has_value());

    settings.video.fullscreen = true;
    settings.video.windowMaximized = true;
    const sokoban::OptionsMenuReduction maximized =
        sokoban::reduceOptionsMenu(
            state,
            settings,
            sokoban::options::intent::AdjustSelected { 1 });
    const auto* maximizedSettings = maximized.action
        ? std::get_if<sokoban::options::SettingsChanged>(&*maximized.action)
        : nullptr;
    CHECK(maximizedSettings != nullptr);
    if (maximizedSettings != nullptr) {
        CHECK(!maximizedSettings->settings.video.fullscreen);
        CHECK(maximizedSettings->settings.video.windowMaximized);
        CHECK(maximizedSettings->settings.video.windowWidth == 1280);
        CHECK(maximizedSettings->settings.video.windowHeight == 720);
    }
}

void testControlsRemapping()
{
    const sokoban::FontAtlas font = sokoban::FontAtlas::load(fontPath);
    sokoban::UiContext ui(font);
    sokoban::OptionsMenu menu;
    sokoban::OptionsMenuView view;
    sokoban::UserSettings settings;
    menu.open();

    auto draw = [&](sokoban::OptionsMenuInput input = {}) {
        std::optional<sokoban::OptionsAction> result =
            menu.handleInput(settings, input);
        applySettingsChange(result, settings);
        ui.beginFrame({ 1280.0f, 720.0f }, {}, false, false);
        const std::optional<sokoban::OptionsMenuIntent> intent =
            view.draw(
                ui,
                { 1280.0f, 720.0f },
                menu.state(),
                settings);
        ui.endFrame();
        if (intent) {
            const std::optional<sokoban::OptionsAction> pointerResult =
                menu.dispatch(settings, *intent);
            applySettingsChange(pointerResult, settings);
            if (pointerResult) {
                result = pointerResult;
            }
        }
        return result;
    };

    draw({ .down = true });
    draw({ .down = true });
    draw({ .confirm = true });
    CHECK(menu.page() == sokoban::OptionsMenu::Page::Controls);
    CHECK(!menu.capturingBinding());
    CHECK(menu.state().controlsBindingDevice ==
        sokoban::BindingDeviceClass::Keyboard);

    ui.beginFrame({ 580.0f, 718.0f }, {}, false, false);
    (void)view.draw(ui, { 580.0f, 718.0f }, menu.state(), settings);
    ui.endFrame();
    CHECK(std::ranges::all_of(
        ui.drawData().commands,
        [](const sokoban::UiDrawCommand& command) {
            if (command.kind != sokoban::UiDrawKind::FontGlyph) {
                return true;
            }
            constexpr float tolerance = 0.01f;
            return command.rect.position.x >= -tolerance &&
                command.rect.position.y >= -tolerance &&
                command.rect.position.x + command.rect.size.x <=
                    580.0f + tolerance &&
                command.rect.position.y + command.rect.size.y <=
                    718.0f + tolerance;
        }));

    // The tabs are the first row; move into the first keyboard binding.
    draw({ .down = true });

    // Rebind Move up to P: same-kind keyboard binding replaced, pad kept.
    draw({ .confirm = true });
    CHECK(menu.capturingBinding());
    CHECK(menu.capturingAction() == sokoban::InputAction::MoveUp);
    applySettingsChange(
        menu.provideBindingCandidate(
            settings, sokoban::KeyboardBinding { "P" }),
        settings);
    CHECK(!menu.capturingBinding());
    const auto& moveUp =
        settings.input.forAction(sokoban::InputAction::MoveUp);
    CHECK(std::ranges::count(moveUp, sokoban::InputBinding {
        sokoban::KeyboardBinding { "P" } }) == 1);
    CHECK(std::ranges::count(moveUp, sokoban::InputBinding {
        sokoban::KeyboardBinding { "W" } }) == 0);
    CHECK(std::ranges::count(moveUp, sokoban::InputBinding {
        sokoban::GamepadButtonBinding { "dpup" } }) == 1);

    // Binding P to Move down gives Move up the displaced keyboard key.
    draw({ .down = true });
    draw({ .confirm = true });
    const auto rebound = menu.provideBindingCandidate(
        settings, sokoban::KeyboardBinding { "P" });
    CHECK(settingsChanged(rebound));
    applySettingsChange(rebound, settings);
    CHECK(std::ranges::count(
        settings.input.forAction(sokoban::InputAction::MoveDown),
        sokoban::InputBinding { sokoban::KeyboardBinding { "P" } }) == 1);
    CHECK(std::ranges::count(
        settings.input.forAction(sokoban::InputAction::MoveUp),
        sokoban::InputBinding { sokoban::KeyboardBinding { "P" } }) == 0);
    CHECK(sokoban::actionBindingsDisplay(
        settings.input, sokoban::InputAction::MoveUp,
        sokoban::BindingDeviceClass::Keyboard) == "S");
    CHECK(sokoban::actionBindingsDisplay(
        settings.input, sokoban::InputAction::MoveUp,
        sokoban::BindingDeviceClass::Gamepad) ==
        "Pad dpup / Pad lefty-");

    // Escape is never bound; back() cancels the capture but stays on the page.
    draw({ .confirm = true });
    CHECK(menu.capturingBinding());
    (void)menu.provideBindingCandidate(
        settings, sokoban::KeyboardBinding { "Escape" });
    CHECK(menu.capturingBinding());
    menu.back();
    CHECK(!menu.capturingBinding());
    CHECK(menu.page() == sokoban::OptionsMenu::Page::Controls);

    // Start cancels directly without binding.
    const sokoban::UserSettings beforeStart = settings;
    draw({ .confirm = true });
    (void)menu.provideBindingCandidate(
        settings, sokoban::GamepadButtonBinding { "start" });
    CHECK(!menu.capturingBinding());
    CHECK(settings == beforeStart);

    // Navigation freezes during capture.
    const int rowBefore = menu.selectedRow();
    draw({ .confirm = true });
    draw({ .down = true });
    CHECK(menu.selectedRow() == rowBefore);
    menu.back();

    // Reset restores the defaults.
    const auto controlRows =
        sokoban::optionsMenuRows(menu.state(), settings);
    const auto resetRow = std::ranges::find(
        controlRows,
        sokoban::OptionsMenuRowId::ResetBindings,
        &sokoban::OptionsMenuRow::id);
    CHECK(resetRow != controlRows.end());
    const int resetIndex = static_cast<int>(
        std::distance(controlRows.begin(), resetRow));
    while (menu.selectedRow() != resetIndex) {
        draw({ .down = true });
    }
    const auto reset = draw({ .confirm = true });
    CHECK(settingsChanged(reset));
    CHECK(settings.input == sokoban::defaultInputBindings());
}

void drawRects(sokoban::UiContext& ui, std::size_t count)
{
    ui.beginFrame({ 1280.0f, 720.0f }, {}, false, false);
    for (std::size_t i = 0; i < count; ++i) {
        ui.rect(
            { { static_cast<float>(i), 0.0f }, { 1.0f, 1.0f } },
            { 1.0f, 1.0f, 1.0f, 1.0f });
    }
    ui.endFrame();
}

void testSelectorPromptShowsInteractAndPreviewBindings()
{
    sokoban::InputBindings bindings = sokoban::defaultInputBindings();
    CHECK(sokoban::SelectorPrompt::bindingLabel(
        bindings, sokoban::InputAction::MenuConfirm,
        sokoban::BindingDeviceClass::Keyboard) == "Space");
    CHECK(sokoban::SelectorPrompt::bindingLabel(
        bindings, sokoban::InputAction::MenuConfirm,
        sokoban::BindingDeviceClass::Gamepad) == "A");
    CHECK(sokoban::SelectorPrompt::bindingLabel(
        bindings, sokoban::InputAction::PreviewPuzzle,
              sokoban::BindingDeviceClass::Keyboard) == "B");
    CHECK(sokoban::SelectorPrompt::bindingLabel(
        bindings, sokoban::InputAction::PreviewPuzzle,
        sokoban::BindingDeviceClass::Gamepad) == "RB");

    sokoban::assignBinding(
        bindings,
        sokoban::InputAction::MenuConfirm,
        sokoban::KeyboardBinding { "X" });
    CHECK(sokoban::SelectorPrompt::bindingLabel(
        bindings, sokoban::InputAction::MenuConfirm,
        sokoban::BindingDeviceClass::Keyboard) == "X");

    const sokoban::FontAtlas font = sokoban::FontAtlas::load(fontPath);
    sokoban::UiContext ui(font);
    ui.beginFrame({ 400.0f, 240.0f }, {}, false, false);
    sokoban::SelectorPrompt::draw(ui, { 200.0f, 160.0f }, "X", "V");
    ui.endFrame();

    const auto& commands = ui.drawData().commands;
    CHECK(std::ranges::count_if(commands, [](const auto& command) {
        return command.kind == sokoban::UiDrawKind::FontGlyph;
    }) == 2);
    CHECK(std::ranges::any_of(commands, [](const auto& command) {
        return command.kind == sokoban::UiDrawKind::Line &&
            command.color == sokoban::uiTheme::onAccent;
    }));
    CHECK(std::ranges::any_of(commands, [](const auto& command) {
        return command.kind == sokoban::UiDrawKind::Solid &&
            command.rect.position.y + command.rect.size.y == 160.0f;
    }));

    const float badgeHeight = commands.front().rect.size.y;
    ui.beginFrame({ 800.0f, 480.0f }, {}, false, false);
    sokoban::SelectorPrompt::draw(ui, { 3.0f, 10.0f }, "X", "V", 1.75f);
    ui.endFrame();
    const auto badge = ui.drawData().commands.front().rect;
    CHECK(badge.size.y == badgeHeight * 1.75f);
    CHECK(badge.position.x >= 0.0f && badge.position.y >= 0.0f);
}

void testHeroPromptsShowOneKeyEach()
{
    TEST("the Activate prompt has the one key, and the swap prompt is smaller and faint");
    using namespace sokoban;
    const InputBindings bindings = defaultInputBindings();
    const FontAtlas font = FontAtlas::load(fontPath);
    UiContext ui(font);
    const auto height = [&] {
        float top = 1000.0f;
        for (const auto& command : ui.drawData().commands) top = std::min(top, command.rect.position.y);
        return 160.0f - top;
    };
    for (const auto device : { BindingDeviceClass::Keyboard, BindingDeviceClass::Gamepad }) {
        ui.beginFrame({ 400.0f, 240.0f }, {}, false, false);
        SelectorPrompt::drawActivate(ui, { 200.0f, 160.0f }, bindings, device, {});
        ui.endFrame();
        CHECK(!ui.drawData().commands.empty());
        const float activate = height();
        ui.beginFrame({ 400.0f, 240.0f }, {}, false, false);
        SelectorPrompt::drawSwap(ui, { 200.0f, 160.0f }, bindings, device, {});
        ui.endFrame();
        CHECK(!ui.drawData().commands.empty());
        CHECK(height() < activate * 0.7f);
        CHECK(std::ranges::all_of(ui.drawData().commands, [](const auto& command) { return command.color.w < 0.7f; }));
    }
}

void testCompiledSvgIcons()
{
    TEST("compiledSvgIconsKeepLayersAndShareOutlinesAcrossSizes");
    using namespace sokoban;
    const auto table = svgIcons();
    CHECK(table.size() >= 829);
    CHECK(!findSvgIcon("missing"));
    const auto font = FontAtlas::load(fontPath);
    for (const SvgIcon& icon : table) {
        CHECK(findSvgIcon(icon.name) == &icon);
        CHECK(!icon.layers.empty());
        CHECK(icon.aspectRatio > 0);
        for (const SvgLayer& layer : icon.layers) {
            const auto glyph = font.svgGlyph(layer, 32);
            CHECK(glyph.outline && glyph.size.x > 0 && glyph.size.y > 0);
        }
    }
    const auto* dpad = findSvgIcon("xbox_dpad_up");
    CHECK(dpad && dpad->layers.size() == 2);
    if (!dpad || dpad->layers.size() != 2) return;
    const auto revision = font.updatesSince(0, true).revision;
    UiContext ui(font);
    const std::array runs { UiInlineRun { .svgIcon = dpad } };
    CHECK(ui.measureInlineText(runs, 120).x == 120);
    constexpr Vec4 tint { 0.1f, 0.2f, 0.3f, 0.5f };
    ui.beginFrame({ 800, 480 }, {}, false, false);
    ui.inlineText({ 80, 64 }, runs, tint, 120);
    ui.endFrame();
    const auto& commands = ui.drawData().commands;
    CHECK(commands.size() == 2);
    if (commands.size() != 2) return;
    CHECK(commands[0].color == tint);
    CHECK(commands[1].color.w == tint.w && commands[1].color.x > 0.7f);
    CHECK(commands[1].rect.position.y < commands[0].rect.position.y);
    for (std::size_t i = 0; i < 2; ++i) {
        CHECK(commands[i].outlineGlyph);
        CHECK(commands[i].glyphCurveOffset == font.svgGlyph(dpad->layers[i], 32).curveOffset);
    }
    CHECK(font.updatesSince(0, true).revision == revision);
}

void testInputPromptCatalogUsesKeyboardAndControllerSpecificGlyphs()
{
    const sokoban::InputPromptCatalog prompts;
    const auto space = prompts.glyphForBinding(
        sokoban::KeyboardBinding { "Space" });
    const auto letter = prompts.glyphForBinding(
        sokoban::KeyboardBinding { "V" });
    const auto moveUp = prompts.glyphForBinding(
        sokoban::KeyboardBinding { "W" });
    CHECK(space && space->name == "keyboard_space");
    CHECK(letter && letter->name == "keyboard_v");
    CHECK(moveUp && moveUp->name == "keyboard_w");
    if (!space || !letter) return;
    CHECK(!prompts.glyphForBinding(sokoban::KeyboardBinding { "Unsupported Key" }));

    sokoban::GamepadPresentation xbox {
        .type = SDL_GAMEPAD_TYPE_XBOXONE,
        .name = "Xbox Wireless Controller",
        .faceButtonLabels = {
            SDL_GAMEPAD_BUTTON_LABEL_A,
            SDL_GAMEPAD_BUTTON_LABEL_B,
            SDL_GAMEPAD_BUTTON_LABEL_X,
            SDL_GAMEPAD_BUTTON_LABEL_Y,
        },
    };
    const auto xboxSouth = prompts.glyphForBinding(
        sokoban::GamepadButtonBinding { "south" }, xbox);
    const auto xboxShoulder = prompts.glyphForBinding(
        sokoban::GamepadButtonBinding { "rightshoulder" }, xbox);
    CHECK(prompts.themeForGamepad(xbox) == sokoban::InputPromptTheme::Xbox);
    CHECK(xboxSouth && xboxSouth->name == "xbox_button_a");
    CHECK(xboxShoulder && xboxShoulder->name == "xbox_rb");

    sokoban::GamepadPresentation playStation = xbox;
    playStation.type = SDL_GAMEPAD_TYPE_PS5;
    playStation.name = "DualSense Wireless Controller";
    playStation.faceButtonLabels = {
        SDL_GAMEPAD_BUTTON_LABEL_CROSS,
        SDL_GAMEPAD_BUTTON_LABEL_CIRCLE,
        SDL_GAMEPAD_BUTTON_LABEL_SQUARE,
        SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE,
    };
    const auto cross = prompts.glyphForBinding(
        sokoban::GamepadButtonBinding { "south" }, playStation);
    CHECK(cross && cross->name == "playstation_button_cross");

    sokoban::GamepadPresentation switchPad = xbox;
    switchPad.type = SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO;
    switchPad.name = "Nintendo Switch Pro Controller";
    switchPad.faceButtonLabels = {
        SDL_GAMEPAD_BUTTON_LABEL_B,
        SDL_GAMEPAD_BUTTON_LABEL_A,
        SDL_GAMEPAD_BUTTON_LABEL_Y,
        SDL_GAMEPAD_BUTTON_LABEL_X,
    };
    const auto switchSouth = prompts.glyphForBinding(
        sokoban::GamepadButtonBinding { "south" }, switchPad);
    CHECK(switchSouth && switchSouth->name == "switch_button_b");

    const sokoban::FontAtlas font = sokoban::FontAtlas::load(fontPath);
    sokoban::UiContext ui(font);
    ui.beginFrame({ 400.0f, 240.0f }, {}, false, false);
    sokoban::SelectorPrompt::draw(ui, { 200.0f, 160.0f }, *space, letter);
    ui.endFrame();
    const auto checkPrompt = [&](const sokoban::SvgIcon* icon) {
        CHECK(icon != nullptr);
        if (!icon) return;
        for (const auto& layer : icon->layers) {
            const auto offset = font.svgGlyph(layer, 32).curveOffset;
            CHECK(std::ranges::any_of(ui.drawData().commands, [&](const auto& command) {
                return command.outlineGlyph && command.glyphCurveOffset == offset;
            }));
        }
    };
    checkPrompt(space);
    checkPrompt(letter);

    sokoban::OptionsMenuState controls {
        .open = true,
        .page = sokoban::OptionsMenuPage::Controls,
    };
    sokoban::UserSettings settings;
    settings.input = sokoban::defaultInputBindings();
    sokoban::OptionsMenuView optionsView;
    ui.beginFrame({ 1280.0f, 900.0f }, {}, false, false);
    (void)optionsView.draw(
        ui, { 1280.0f, 900.0f }, controls, settings, &prompts, &xbox);
    ui.endFrame();
    checkPrompt(moveUp);
    controls.controlsBindingDevice = sokoban::BindingDeviceClass::Gamepad;
    ui.beginFrame({ 1280.0f, 900.0f }, {}, false, false);
    (void)optionsView.draw(
        ui, { 1280.0f, 900.0f }, controls, settings, &prompts, &xbox);
    ui.endFrame();
    checkPrompt(sokoban::findSvgIcon("xbox_dpad_up"));
    checkPrompt(sokoban::findSvgIcon("xbox_stick_l_up"));
}

void testScreenPreviewOverlayUsesCenteredSeventyFivePercentInset()
{
    const sokoban::UiRect inset =
        sokoban::PuzzlePreviewOverlay::previewRect({ 1280.0f, 720.0f });
    CHECK(inset.position.x == 160.0f);
    CHECK(inset.position.y == 90.0f);
    CHECK(inset.size.x == 960.0f);
    CHECK(inset.size.y == 540.0f);

    const sokoban::FontAtlas font = sokoban::FontAtlas::load(fontPath);
    sokoban::UiContext ui(font);
    ui.beginFrame({ 1280.0f, 720.0f }, {}, false, false);
    sokoban::PuzzlePreviewOverlay::draw(ui, { 1280.0f, 720.0f });
    ui.endFrame();
    CHECK(ui.drawData().commands.size() == 1);
    const sokoban::UiDrawCommand& command =
        ui.drawData().commands.front();
    CHECK(command.kind == sokoban::UiDrawKind::SceneImage);
    CHECK(command.rect.position.x == inset.position.x);
    CHECK(command.rect.position.y == inset.position.y);
    CHECK(command.rect.size.x == inset.size.x);
    CHECK(command.rect.size.y == inset.size.y);
    CHECK(command.color.w == 1.0f);
    CHECK(command.effectOptions.x == inset.size.x);
    CHECK(command.effectOptions.y == inset.size.y);
    CHECK(command.effectOptions.z == 64.0f);
    CHECK(command.effectOptions.w == 96.0f);
    CHECK(command.uvRect.position.x >= 0.0f);
    CHECK(command.uvRect.position.y >= 0.0f);
    CHECK(command.uvRect.position.x + command.uvRect.size.x <= 1.0f);
    CHECK(command.uvRect.position.y + command.uvRect.size.y <= 1.0f);
}

#if SOKOBAN_ENABLE_DEBUG_UI
void testDebugEditorControlBindings()
{
    sokoban::UserSettings settings;
    sokoban::OptionsMenuState state {
        .open = true,
        .page = sokoban::OptionsMenuPage::Controls,
    };
    const auto controlRows =
        sokoban::optionsMenuRows(state, settings);
    CHECK(std::ranges::find(
        controlRows,
        sokoban::OptionsMenuRowId::EditorControls,
        &sokoban::OptionsMenuRow::id) != controlRows.end());

    auto reduction = sokoban::reduceOptionsMenu(
        state,
        settings,
        sokoban::options::intent::ActivateRow {
            sokoban::OptionsMenuRowId::EditorControls });
    state = reduction.state;
    CHECK(state.page == sokoban::OptionsMenuPage::EditorControls);
    const auto editorRows =
        sokoban::optionsMenuRows(state, settings);
    const auto editingBindingCount = std::ranges::count_if(sokoban::inputActionDefinitions,
        [](const auto& definition) { return definition.group == sokoban::InputActionGroup::EditorEditing; });
    CHECK(std::cmp_equal(editorRows.size(), editingBindingCount + 2));
    CHECK(editorRows.front().id ==
        sokoban::OptionsMenuRowId::EditorControlsSection);
    CHECK(editorRows[1].id == sokoban::OptionsMenuRowId::EditorReplaceTile);
    CHECK(editorRows.back().id == sokoban::OptionsMenuRowId::Back);

    reduction = sokoban::reduceOptionsMenu(
        state,
        settings,
        sokoban::options::intent::ActivateRow {
            sokoban::OptionsMenuRowId::EditorMoveTile });
    CHECK(reduction.state.capturingAction ==
        sokoban::InputAction::EditorMoveTile);

    // A captured chord is stored with its modifiers.
    reduction = sokoban::reduceOptionsMenu(
        reduction.state,
        settings,
        sokoban::options::intent::ProvideBinding {
            sokoban::KeyboardBinding { "M", sokoban::keyModifierAlt } });
    CHECK(!reduction.state.capturingAction);
    CHECK(reduction.action.has_value());
    if (reduction.action) {
        const auto& changed =
            std::get<sokoban::options::SettingsChanged>(*reduction.action);
        CHECK(sokoban::actionBindingsDisplay(
                  changed.settings.input,
                  sokoban::InputAction::EditorMoveTile) == "Alt+M");
    }

    // Every editor action is reachable from exactly one section.
    int editorBindingRows = 0;
    for (const sokoban::EditorControlsSection section : {
             sokoban::EditorControlsSection::Editing,
             sokoban::EditorControlsSection::Playtest,
             sokoban::EditorControlsSection::RecentTiles,
         }) {
        reduction = sokoban::reduceOptionsMenu(
            state,
            settings,
            sokoban::options::intent::SelectChoice {
                sokoban::OptionsMenuRowId::EditorControlsSection,
                static_cast<int>(section) });
        CHECK(reduction.state.editorControlsSection == section);
        for (const sokoban::OptionsMenuRow& row :
             sokoban::optionsMenuRows(reduction.state, settings)) {
            editorBindingRows +=
                row.kind == sokoban::OptionsMenuRowKind::Binding ? 1 : 0;
        }
    }
    int editorActions = 0;
    for (std::size_t index = 0; index < sokoban::inputActionCount; ++index) {
        editorActions += sokoban::inputActionContext(
                             static_cast<sokoban::InputAction>(index)) ==
                sokoban::InputActionContext::Editor
            ? 1
            : 0;
    }
    // Play/Stop Draft is global rather than editor-only but lives here too.
    CHECK(editorBindingRows == editorActions + 1);
}
#endif

void testLineQuads()
{
    TEST("lineQuadsUsePixelThicknessAndRespectClipping");
    using namespace sokoban;
    const FontAtlas font = FontAtlas::load(fontPath);
    UiContext ui(font);
    ui.beginFrame({ 200, 120 }, {});
    const UiRect clip { { 20, 20 }, { 100, 60 } };
    ui.pushClip(clip);
    constexpr Vec4 color { 1, 0.5f, 0, 1 };

    ui.line({ 0, 25 }, { 80, 25 }, color, 4);
    ui.line({ 60, 60 }, { 30, 20 }, color, 10);
    ui.line({ 0, 0 }, { 5, 0 }, color, 4);
    ui.line({ 35, 30 }, { 35, 30 }, color, 4);
    ui.line({ 30, 30 }, { 40, 30 }, color, 0);
    ui.line({ 30, 30 }, { std::numeric_limits<float>::infinity(), 30 }, color, 4);
    ui.line({ 30, 30 }, { 40, 30 }, color, std::numeric_limits<float>::quiet_NaN());
    ui.popClip();
    ui.endFrame();

    const auto& commands = ui.drawData().commands;
    CHECK(commands.size() == 2);
    if (commands.size() != 2) return;
    for (const auto& command : commands) {
        CHECK(command.kind == UiDrawKind::Line);
        CHECK(command.clip == clip);
        CHECK(command.color == color);
    }
    CHECK((commands[0].rect == UiRect { { 0, 23 }, { 80, 4 } }));
    CHECK((commands[0].lineCorners == std::array<Vec2, 4> {
        Vec2 { 0, 23 }, { 80, 23 }, { 80, 27 }, { 0, 27 } }));
    CHECK((commands[1].rect == UiRect { { 26, 17 }, { 38, 46 } }));
    CHECK((commands[1].lineCorners == std::array<Vec2, 4> {
        Vec2 { 56, 63 }, { 26, 23 }, { 34, 17 }, { 64, 57 } }));
}

void testNestedClips()
{
    TEST("nestedClipsConstrainDrawingAndHitTesting");
    using namespace sokoban;
    const FontAtlas font = FontAtlas::load(fontPath);
    UiContext ui(font);
    const UiRect viewport { {}, { 200, 120 } };
    const UiRect outer { { 20, 20 }, { 150, 80 } };
    const UiRect inner { { 40, 30 }, { 160, 55 } };
    const UiRect overlap { { 40, 30 }, { 130, 55 } };
    constexpr Vec4 white { 1, 1, 1, 1 };

    ui.beginFrame(viewport.size, { 25, 25 }, true, true);
    CHECK(ui.currentClip() == viewport);
    ui.rect(viewport, white);
    ui.pushClip(outer);
    CHECK(ui.clicked(viewport));
    ui.rect(viewport, white);
    ui.pushClip(inner);
    CHECK(ui.currentClip() == overlap);
    CHECK(ui.visibleRect(viewport) == overlap);
    CHECK(!ui.hovered(viewport));
    CHECK(!ui.clicked(viewport));

    const UiRect imageRect { { 30, 25 }, { 90, 60 } };
    const UiRect uv { { 0.2f, 0.1f }, { 0.6f, 0.8f } };
    ui.textureImage(imageRect, RenderTexture { 7 }, uv, white,
        NineSlice::preserveSourcePixels({ 0.1f, 0.1f, 0.1f, 0.1f }));
    ui.sceneImage(imageRect, uv);
    ui.text({ 50, 35 }, "X", white);
    const std::size_t drawn = ui.drawData().commands.size();
    CHECK(drawn == 5);

    ui.rect({ { 170, 50 }, { 10, 10 } }, white);
    ui.pushClip({ { 175, 30 }, { 25, 10 } });
    CHECK(ui.currentClip().size.x == 0);
    ui.rect(viewport, white);
    CHECK(ui.drawData().commands.size() == drawn);
    ui.popClip();
    ui.popClip();
    ui.rect(viewport, white);
    ui.popClip();
    ui.rect(viewport, white);
    ui.endFrame();

    const auto& commands = ui.drawData().commands;
    if (commands.size() == 7) {
        CHECK(!commands[0].clip);
        CHECK(commands[1].clip == outer);
        for (std::size_t i = 2; i < 5; ++i) {
            CHECK(commands[i].clip == overlap);
        }
        for (std::size_t i = 2; i < 4; ++i) {
            CHECK(commands[i].rect == imageRect);
            CHECK(commands[i].uvRect == uv);
        }
        CHECK(commands[5].clip == outer);
        CHECK(!commands[6].clip);
    } else {
        CHECK(commands.size() == 7);
    }

    ui.beginFrame(viewport.size, { 170, 50 }, true, true);
    ui.pushClip(outer);
    CHECK(!ui.hovered(viewport)); // Right edge is excluded.
    ui.popClip();
    CHECK(ui.hovered(viewport));
    ui.endFrame();
}

void testUiFrameArenaCommandBudget()
{
    const sokoban::FontAtlas font = sokoban::FontAtlas::load(fontPath);
    sokoban::UiContext ui(font);

    // A full frame is one bump, and the frame after it gets the same arena
    // back. Repeated many times because the arena's original failure was a
    // reset that did not actually reclaim the buffer: a budget-sized frame
    // worked exactly once, and the game died a few seconds later. Anything
    // short of a full frame drains it slowly enough to hide that.
    bool everyFrameFitTheArena = true;
    std::size_t bytesUsedByAFullFrame = 0;
    for (int frame = 0; frame < 500; ++frame) {
        drawRects(ui, sokoban::config::uiFrameCommandBudget);
        if (frame == 0) {
            bytesUsedByAFullFrame = ui.frameArenaBytesUsed();
        }
        everyFrameFitTheArena = everyFrameFitTheArena &&
            ui.drawData().commands.size() ==
                sokoban::config::uiFrameCommandBudget &&
            ui.frameArenaBytesUsed() == bytesUsedByAFullFrame &&
            ui.droppedCommands() == 0;
    }
    CHECK(everyFrameFitTheArena);
    CHECK(bytesUsedByAFullFrame > 0);
    CHECK(ui.frameArenaHighWaterBytes() == bytesUsedByAFullFrame);

    // Past the budget the extra commands are dropped and counted, so an
    // over-busy frame loses its tail rather than the session. The arena is
    // sized from the same budget, so it is never the thing that runs out.
    drawRects(ui, sokoban::config::uiFrameCommandBudget + 100);
    CHECK(ui.drawData().commands.size() ==
        sokoban::config::uiFrameCommandBudget);
    CHECK(ui.droppedCommands() == 100);
    CHECK(ui.frameArenaBytesUsed() == bytesUsedByAFullFrame);

    // And the next frame starts clean.
    drawRects(ui, sokoban::config::uiFrameCommandBudget);
    CHECK(ui.drawData().commands.size() ==
        sokoban::config::uiFrameCommandBudget);
    CHECK(ui.droppedCommands() == 0);
}

void testOptionsReducerAndDeclarativeRows()
{
    sokoban::OptionsMenuState state;
    sokoban::UserSettings settings;

    auto reduction = sokoban::reduceOptionsMenu(
        state,
        settings,
        sokoban::options::intent::Open {
            .allowTitleExit = true,
        });
    state = reduction.state;
    CHECK(state.open);
    const auto mainRows =
        sokoban::optionsMenuRows(state, settings);
    CHECK(mainRows.size() == (SOKOBAN_ENABLE_DEBUG_UI ? 9u : 8u));
    CHECK(mainRows[3].id == sokoban::OptionsMenuRowId::ExitToTitle);
    CHECK(mainRows.back().tone == sokoban::OptionsMenuRowTone::Danger);
    CHECK(mainRows.back().dividerBefore);

    reduction = sokoban::reduceOptionsMenu(
        state,
        settings,
        sokoban::options::intent::ActivateRow {
            sokoban::OptionsMenuRowId::Graphics });
    state = reduction.state;
    CHECK(state.page == sokoban::OptionsMenuPage::Graphics);
    const auto graphicsRows =
        sokoban::optionsMenuRows(state, settings);
    CHECK(graphicsRows.size() == 19);
    CHECK(graphicsRows[0].id == sokoban::OptionsMenuRowId::GraphicsPreset);
    CHECK(graphicsRows[14].id == sokoban::OptionsMenuRowId::Vsync);
    CHECK(!graphicsRows[15].enabled);
    CHECK(graphicsRows[1].id == sokoban::OptionsMenuRowId::FrameRateLimit);
    CHECK(graphicsRows[2].id == sokoban::OptionsMenuRowId::PowerSaving && !graphicsRows[2].toggleValue);
    CHECK(graphicsRows[16].id == sokoban::OptionsMenuRowId::Exposure);
    CHECK(graphicsRows[16].sliderMinimum == sokoban::minimumExposureEv);
    CHECK(graphicsRows[16].sliderMaximum == sokoban::maximumExposureEv);
    CHECK(graphicsRows[16].sliderDisplay ==
        sokoban::OptionsMenuSliderDisplay::ExposureEv);
    CHECK(graphicsRows[12].id ==
        sokoban::OptionsMenuRowId::AmbientOcclusion);
    CHECK(graphicsRows[13].id ==
        sokoban::OptionsMenuRowId::AmbientOcclusionStrength);
    CHECK(graphicsRows[13].enabled);

    reduction = sokoban::reduceOptionsMenu(
        state,
        settings,
        sokoban::options::intent::AdjustSelected { -1 });
    CHECK(settings.video.antiAliasingSamples == 4);
    CHECK(settingsChanged(reduction.action));
    const auto* changed =
        std::get_if<sokoban::options::SettingsChanged>(
            &*reduction.action);
    CHECK(changed != nullptr);
    CHECK(changed->settings.video.antiAliasingSamples == 2);

    reduction = sokoban::reduceOptionsMenu(
        state,
        settings,
        sokoban::options::intent::SetToggle {
            sokoban::OptionsMenuRowId::Vsync, false });
    changed = std::get_if<sokoban::options::SettingsChanged>(
        &*reduction.action);
    CHECK(changed != nullptr);
    CHECK(!changed->settings.video.vsync);

    reduction = sokoban::reduceOptionsMenu(
        state,
        changed->settings,
        sokoban::options::intent::SetToggle {
            sokoban::OptionsMenuRowId::AllowTearing, true });
    changed = std::get_if<sokoban::options::SettingsChanged>(
        &*reduction.action);
    CHECK(changed != nullptr);
    CHECK(changed->settings.video.allowTearing);

    settings.video.customRenderScale = true;
    reduction = sokoban::reduceOptionsMenu(
        state,
        settings,
        sokoban::options::intent::SelectChoice {
            sokoban::OptionsMenuRowId::RenderScalePreset,
            50,
        });
    changed = std::get_if<sokoban::options::SettingsChanged>(
        &*reduction.action);
    CHECK(changed->settings.video.renderScalePercent == 50);
    CHECK(!changed->settings.video.customRenderScale);
}

// Every shipped language, and the pseudo-language developers switch to, can
// be drawn: no string asks the UI fonts for a character none of them has.
void testShippedLanguagesHaveGlyphs()
{
    const sokoban::FontAtlas font = sokoban::FontAtlas::loadDefault(assetRoot);
    auto languages = sokoban::loadShippedLanguages(assetRoot);
    CHECK(languages.size() == sokoban::config::shippedLanguages.size());
    languages.push_back(sokoban::pseudoLanguageCatalog());
    for (const sokoban::LanguageCatalog& language : languages) {
        std::size_t missing = 0;
        std::string firstMissing;
        const auto check = [&](std::string_view text) {
            if (text.empty()) return;
            for (const auto& glyph : font.layoutText(text, 24.0f).glyphs) {
                if (glyph.id != 0) continue;
                if (missing++ == 0) firstMissing = text;
            }
        };
        check(language.name);
        for (const auto& domain : language.text) {
            for (const std::string& text : domain) check(text);
        }
        for (const auto& plural : language.plurals) {
            for (const std::string& form : plural.forms) check(form);
        }
        ++checks;
        if (missing != 0) {
            ++failures;
            std::cerr << "FAIL: language " << language.tag << " has " << missing
                      << " character(s) no UI font covers, first in \"" << firstMissing << "\"\n";
        }
    }
}

// The Language row offers "System default", English and every installed
// language under its own name, saves the chosen tag, and the menu then
// reads in that language.
void testOptionsLanguageRow()
{
    auto portuguese = sokoban::parseLanguageCatalog(
        R"json({"format":1,"language":"pt-BR","name":"Português (Brasil)",
            "strings":{"Shell":{"OptionsGraphics":"Gráficos","OptionsLanguage":"Idioma"},
            "Controls":{"undo":"Desfazer"}}})json");
    CHECK(portuguese.ok());
    std::vector<sokoban::LanguageCatalog> languages;
    languages.push_back(std::move(portuguese.catalog));
    sokoban::localization::installLanguages(std::move(languages));

    sokoban::UserSettings settings;
    sokoban::OptionsMenuState state;
    auto reduction = sokoban::reduceOptionsMenu(
        state, settings, sokoban::options::intent::Open {});
    state = reduction.state;
    const auto languageRow = [&] {
        const auto rows = sokoban::optionsMenuRows(state, settings);
        const auto row = std::ranges::find(
            rows, sokoban::OptionsMenuRowId::Language, &sokoban::OptionsMenuRow::id);
        CHECK(row != rows.end());
        return *row;
    };
    auto row = languageRow();
    CHECK(row.kind == sokoban::OptionsMenuRowKind::StepperChoice);
    CHECK(row.label == "Language");
    CHECK(row.choices.size() == 3);
    CHECK(row.choiceValue == 0);
    CHECK(row.choices[0].label == "System default");
    CHECK(row.choices[1].label == "English");
    CHECK(row.choices[2].label == "Português (Brasil)");

    reduction = sokoban::reduceOptionsMenu(
        state,
        settings,
        sokoban::options::intent::SelectChoice { sokoban::OptionsMenuRowId::Language, 2 });
    const auto* changed =
        std::get_if<sokoban::options::SettingsChanged>(&*reduction.action);
    CHECK(changed != nullptr && changed->settings.locale.language == "pt-BR");
    settings = changed->settings;
    CHECK(languageRow().choiceValue == 2);

    {
        // What Application does with the saved choice.
        const sokoban::localization::ScopedLanguage active(settings.locale.language);
        row = languageRow();
        CHECK(row.label == "Idioma");
        CHECK(row.choices[0].label == "System default"); // untranslated here
        const auto rows = sokoban::optionsMenuRows(state, settings);
        CHECK(rows.front().label == "Gráficos");
        CHECK(sokoban::inputActionLabel(sokoban::InputAction::Undo) == "Desfazer");
        // Markup and saved text keep resolving against the English registry.
        CHECK(sokoban::inputActionDefinition(sokoban::InputAction::Undo).label == "Undo");
        CHECK(sokoban::findInputAction("Undo") == sokoban::InputAction::Undo);
    }
    CHECK(sokoban::optionsMenuRows(state, settings).front().label == "Graphics");

    // "System default" clears the saved tag, and a tag this build does not
    // offer reads as the system default too.
    reduction = sokoban::reduceOptionsMenu(
        state,
        settings,
        sokoban::options::intent::SelectChoice { sokoban::OptionsMenuRowId::Language, 0 });
    changed = std::get_if<sokoban::options::SettingsChanged>(&*reduction.action);
    CHECK(changed != nullptr && changed->settings.locale.language.empty());
    settings.locale.language = "ja";
    CHECK(languageRow().choiceValue == 0);
    sokoban::localization::installLanguages({});
}

void testGraphicsQualityRows()
{
    TEST("graphicsQualityRows");
    using namespace sokoban;
    UserSettings settings;
    OptionsMenuState state { .open = true, .page = OptionsMenuPage::Graphics };
    const auto row = [&](OptionsMenuRowId id) {
        const auto rows = optionsMenuRows(state, settings);
        const auto found = std::ranges::find(rows, id, &OptionsMenuRow::id);
        CHECK(found != rows.end());
        return found == rows.end() ? OptionsMenuRow {} : *found;
    };
    const auto choose = [&](OptionsMenuRowId id, int value) {
        const auto reduction = reduceOptionsMenu(state, settings, options::intent::SelectChoice { id, value });
        const auto* changed = reduction.action
            ? std::get_if<options::SettingsChanged>(&*reduction.action) : nullptr;
        if (changed) settings = changed->settings;
        return changed != nullptr;
    };
    constexpr int custom = 4;
    CHECK(row(OptionsMenuRowId::GraphicsPreset).choiceValue == static_cast<int>(GraphicsPreset::High));
    // Weather can be turned off on its own, and the preset says so.
    CHECK(choose(OptionsMenuRowId::WeatherQuality, static_cast<int>(GraphicsQuality::Off)));
    CHECK(settings.video.weatherQuality == GraphicsQuality::Off);
    CHECK(settings.video.shadowQuality == GraphicsQuality::High);
    CHECK(row(OptionsMenuRowId::GraphicsPreset).choiceValue == custom);
    CHECK(!choose(OptionsMenuRowId::GraphicsPreset, custom));
    CHECK(choose(OptionsMenuRowId::GraphicsPreset, static_cast<int>(GraphicsPreset::Low)));
    CHECK(graphicsPresetOf(settings.video) == GraphicsPreset::Low);
    CHECK(row(OptionsMenuRowId::ShadowQuality).choiceValue == static_cast<int>(GraphicsQuality::Low));
    CHECK(!row(OptionsMenuRowId::WaterReflections).toggleValue);
    for (const auto id : { OptionsMenuRowId::PowerSaving, OptionsMenuRowId::WaterReflections, OptionsMenuRowId::Bloom,
             OptionsMenuRowId::BackgroundIslands }) {
        const bool before = row(id).toggleValue;
        const auto toggled = reduceOptionsMenu(state, settings, options::intent::ActivateRow { id });
        CHECK(toggled.action && toggled.sound == UiSound::Adjust);
        settings = std::get<options::SettingsChanged>(*toggled.action).settings;
        CHECK(row(id).toggleValue != before);
    }
}

void testOptionsReducerDraftAndBindingSemantics()
{
    sokoban::UserSettings settings;
    settings.video.customRenderScale = true;
    sokoban::OptionsMenuState graphics {
        .open = true,
        .page = sokoban::OptionsMenuPage::Graphics,
    };

    auto reduction = sokoban::reduceOptionsMenu(
        graphics,
        settings,
        sokoban::options::intent::SetSlider {
            sokoban::OptionsMenuRowId::CustomRenderScale,
            0.42f,
            false,
        });
    CHECK(!reduction.action.has_value());
    CHECK(reduction.state.customRenderScalePreview == 42);
    CHECK(settings.video.customRenderScalePercent == 100);

    reduction = sokoban::reduceOptionsMenu(
        reduction.state,
        settings,
        sokoban::options::intent::SetSlider {
            sokoban::OptionsMenuRowId::CustomRenderScale,
            0.42f,
            true,
        });
    CHECK(!reduction.state.customRenderScalePreview.has_value());
    const auto* changed =
        std::get_if<sokoban::options::SettingsChanged>(
            &*reduction.action);
    CHECK(changed != nullptr);
    CHECK(changed->settings.video.customRenderScalePercent == 42);

    const auto noOp = sokoban::reduceOptionsMenu(
        graphics,
        settings,
        sokoban::options::intent::SetSlider {
            sokoban::OptionsMenuRowId::CustomRenderScale,
            1.0f,
            true,
        });
    CHECK(!noOp.action.has_value());

    reduction = sokoban::reduceOptionsMenu(
        graphics,
        settings,
        sokoban::options::intent::SetSlider {
            sokoban::OptionsMenuRowId::AmbientOcclusionStrength,
            0.8f,
            true,
        });
    changed = std::get_if<sokoban::options::SettingsChanged>(
        &*reduction.action);
    CHECK(changed != nullptr);
    CHECK(changed->settings.video.ambientOcclusionStrength == 0.8f);

    reduction = sokoban::reduceOptionsMenu(
        graphics,
        settings,
        sokoban::options::intent::SetSlider {
            sokoban::OptionsMenuRowId::Exposure,
            -1.5f,
            true,
        });
    changed = std::get_if<sokoban::options::SettingsChanged>(
        &*reduction.action);
    CHECK(changed != nullptr);
    CHECK(changed->settings.video.exposureEv == -1.5f);

    graphics.selectedRow = 13;
    reduction = sokoban::reduceOptionsMenu(
        graphics,
        settings,
        sokoban::options::intent::AdjustSelected { -1 });
    changed = std::get_if<sokoban::options::SettingsChanged>(
        &*reduction.action);
    CHECK(changed != nullptr);
    CHECK(std::abs(
        changed->settings.video.ambientOcclusionStrength - 0.5f) < 0.0001f);

    settings.video.ambientOcclusion = false;
    const auto disabledRows =
        sokoban::optionsMenuRows(graphics, settings);
    CHECK(!disabledRows[13].enabled);
    const auto disabledStrength = sokoban::reduceOptionsMenu(
        graphics,
        settings,
        sokoban::options::intent::SetSlider {
            sokoban::OptionsMenuRowId::AmbientOcclusionStrength,
            0.2f,
            true,
        });
    CHECK(!disabledStrength.action.has_value());

    sokoban::OptionsMenuState controls {
        .open = true,
        .page = sokoban::OptionsMenuPage::Controls,
    };
    const auto keyboardRows =
        sokoban::optionsMenuRows(controls, settings);
    CHECK(keyboardRows.front().id ==
        sokoban::OptionsMenuRowId::BindingDevice);
    CHECK(keyboardRows.front().kind ==
        sokoban::OptionsMenuRowKind::Tabs);
    CHECK(keyboardRows.front().choiceValue == 0);
    CHECK(sokoban::actionBindingsDisplay(
        settings.input,
        sokoban::InputAction::MoveUp,
        sokoban::BindingDeviceClass::Keyboard) == "W");
    CHECK(sokoban::actionBindingsDisplay(
        settings.input,
        sokoban::InputAction::MoveUp,
        sokoban::BindingDeviceClass::Gamepad) ==
        "Pad dpup / Pad lefty-");
    const auto adjustedTab = sokoban::reduceOptionsMenu(
        controls,
        settings,
        sokoban::options::intent::AdjustSelected { 1 });
    CHECK(adjustedTab.state.controlsBindingDevice ==
        sokoban::BindingDeviceClass::Gamepad);

    reduction = sokoban::reduceOptionsMenu(
        controls,
        settings,
        sokoban::options::intent::ActivateRow {
            sokoban::OptionsMenuRowId::MoveUp });
    CHECK(reduction.state.capturingAction ==
        sokoban::InputAction::MoveUp);

    reduction = sokoban::reduceOptionsMenu(
        reduction.state,
        settings,
        sokoban::options::intent::ProvideBinding {
            sokoban::KeyboardBinding { "P" },
        });
    CHECK(!reduction.state.capturingAction.has_value());
    changed = std::get_if<sokoban::options::SettingsChanged>(
        &*reduction.action);
    CHECK(changed != nullptr);
    CHECK(std::ranges::count(
        changed->settings.input.forAction(
            sokoban::InputAction::MoveUp),
        sokoban::InputBinding {
            sokoban::KeyboardBinding { "P" } }) == 1);

    reduction = sokoban::reduceOptionsMenu(
        controls,
        settings,
        sokoban::options::intent::SelectChoice {
            sokoban::OptionsMenuRowId::BindingDevice,
            1,
        });
    CHECK(reduction.state.controlsBindingDevice ==
        sokoban::BindingDeviceClass::Gamepad);
    CHECK(!reduction.action.has_value());
    const auto controllerRows =
        sokoban::optionsMenuRows(reduction.state, settings);
    CHECK(controllerRows.front().choiceValue == 1);

    reduction = sokoban::reduceOptionsMenu(
        reduction.state,
        settings,
        sokoban::options::intent::ActivateRow {
            sokoban::OptionsMenuRowId::MoveUp });
    reduction = sokoban::reduceOptionsMenu(
        reduction.state,
        settings,
        sokoban::options::intent::ProvideBinding {
            sokoban::KeyboardBinding { "P" },
        });
    CHECK(reduction.state.capturingAction ==
        sokoban::InputAction::MoveUp);
    CHECK(!reduction.action.has_value());

    reduction = sokoban::reduceOptionsMenu(
        reduction.state,
        settings,
        sokoban::options::intent::ProvideBinding {
            sokoban::GamepadButtonBinding { "rightshoulder" },
        });
    CHECK(!reduction.state.capturingAction.has_value());
    changed = std::get_if<sokoban::options::SettingsChanged>(
        &*reduction.action);
    CHECK(changed != nullptr);
    CHECK(sokoban::actionBindingsDisplay(
        changed->settings.input,
        sokoban::InputAction::MoveUp,
        sokoban::BindingDeviceClass::Gamepad) ==
        "Pad lefty- / Pad rightshoulder");
    CHECK(sokoban::actionBindingsDisplay(
        changed->settings.input,
        sokoban::InputAction::MoveUp,
        sokoban::BindingDeviceClass::Keyboard) == "W");
}

void testUnicodeMandatoryLines()
{
    TEST("unicodeMandatoryLines");
    const auto font = sokoban::FontAtlas::load(fontPath);
    sokoban::UiContext ui(font);
    sokoban::LecternDialog dialog;
    const auto glyphPositions = [&](std::string_view text) {
        constexpr sokoban::Vec2 viewport { 1280, 720 };
        ui.beginFrame(viewport, {}, false, false);
        dialog.draw(ui, viewport, text);
        ui.endFrame();
        std::vector<sokoban::Vec2> positions;
        for (const auto& command : ui.drawData().commands) {
            if (command.kind == sokoban::UiDrawKind::FontGlyph) {
                positions.push_back(command.rect.position);
            }
        }
        return positions;
    };
    const auto twoLines = glyphPositions("A\nB");
    const auto invalidBinding = glyphPositions("<!Move\nUp!>");
    const auto measure = [](std::string_view text) { return static_cast<float>(text.size()); };
    for (const std::string_view separator : {
             "\n", "\r", "\r\n", "\v", "\f", "\x1c", "\x1d", "\x1e",
             "\xc2\x85", "\xe2\x80\xa8", "\xe2\x80\xa9",
         }) {
        std::string text = "A";
        text += separator;
        text += 'B';
        const auto& layout = font.layoutText(text, 32);
        CHECK(layout.glyphs.size() == 2);
        if (layout.glyphs.size() == 2) {
            CHECK(layout.glyphs[0].cluster == 0);
            CHECK(layout.glyphs[1].cluster == 1 + separator.size());
            CHECK(sokoban::approximately(layout.glyphs[1].position.y, layout.lineHeight));
        }
        CHECK(glyphPositions(text) == twoLines);

        text += separator;
        CHECK(sokoban::LecternDialog::wrapText(text, 40.0f, measure) ==
            std::vector<std::string>({ "A", "B", "" }));

        std::string tag = "<!Move";
        tag += separator;
        tag += "Up!>";
        CHECK(glyphPositions(tag) == invalidBinding);
    }
}

void testLecternBindingPlaceholders()
{
    TEST("lecternBindingPlaceholdersTrackRebindingAndActiveDevice");
    const sokoban::InputPromptCatalog prompts;
    const auto font = sokoban::FontAtlas::load(fontPath);
    sokoban::UiContext ui(font);
    sokoban::LecternDialog dialog;
    auto bindings = sokoban::defaultInputBindings();
    sokoban::LecternDialog::PromptContext context {
        .bindings = &bindings, .prompts = &prompts,
    };
    const auto draw = [&](std::string_view text, sokoban::Vec2 size = { 1280, 720 }) {
        ui.beginFrame(size, {}, false, false);
        dialog.draw(ui, size, text, context);
        ui.endFrame();
        CHECK(ui.droppedCommands() == 0);
        for (const auto& command : ui.drawData().commands) {
            CHECK(command.rect.position.x >= 0.0f);
            CHECK(command.rect.position.y >= 0.0f);
            CHECK(command.rect.position.x + command.rect.size.x <= size.x);
            CHECK(command.rect.position.y + command.rect.size.y <= size.y);
        }
    };
    const auto images = [&] {
        std::vector<sokoban::UiDrawCommand> result;
        for (const auto& command : ui.drawData().commands) {
            if (command.outlineGlyph && command.color == sokoban::uiTheme::accent) result.push_back(command);
        }
        return result;
    };
    const auto checkIcon = [&](std::size_t index, const sokoban::InputBinding& binding) {
        const auto expected = prompts.glyphForBinding(binding, context.gamepad);
        const auto actual = images();
        CHECK(expected != nullptr);
        CHECK(index < actual.size());
        if (!expected || index >= actual.size()) return;
        const auto glyph = font.svgGlyph(expected->layers.front(), actual[index].fontSize);
        CHECK(actual[index].glyphCurveOffset == glyph.curveOffset);
    };
    const auto errorText = [&] {
        std::string result;
        for (const auto& command : ui.drawData().commands) {
            if (command.kind != sokoban::UiDrawKind::FontGlyph ||
                command.color != sokoban::uiTheme::danger) continue;
            for (char c = '!'; c <= '~'; ++c) {
                const auto& layout = font.layoutText(std::string_view(&c, 1), command.fontSize);
                bool matches = false;
                for (int phase = 0; phase < 4; ++phase) {
                    const auto glyph = font.glyph(layout.glyphs.front(), command.fontSize,
                        sokoban::GlyphRendering::Automatic, float(phase) * 0.25f);
                    matches |= command.outlineGlyph == glyph.outline && command.glyphCurveOffset == glyph.curveOffset &&
                        command.uvRect.position == glyph.uv.position && command.uvRect.size == glyph.uv.size;
                }
                if (matches) {
                    result += c;
                    break;
                }
            }
        }
        return result;
    };

    constexpr std::string_view text = "Walk <!Move Up!> to go up.";
    draw(text);
    CHECK(images().size() == 1);
    checkIcon(0, sokoban::KeyboardBinding { "W" });
    CHECK(errorText().empty());
    sokoban::assignBinding(bindings, sokoban::InputAction::MoveUp, sokoban::KeyboardBinding { "Up" });
    draw(text);
    CHECK(images().size() == 1);
    checkIcon(0, sokoban::KeyboardBinding { "Up" });

    sokoban::assignBinding(bindings, sokoban::InputAction::MoveUp,
        sokoban::KeyboardBinding { "S", sokoban::keyModifierAll });
    draw(text);
    CHECK(images().size() == 4);
    checkIcon(0, sokoban::KeyboardBinding { "Left Ctrl" });
    checkIcon(1, sokoban::KeyboardBinding { "Left Shift" });
    checkIcon(2, sokoban::KeyboardBinding { "Left Alt" });
    checkIcon(3, sokoban::KeyboardBinding { "S" });
    draw("<! mOvE_uP !>");
    CHECK(images().size() == 4);

    context.deviceClass = sokoban::BindingDeviceClass::Gamepad;
    context.gamepad.type = SDL_GAMEPAD_TYPE_XBOXONE;
    draw(text);
    CHECK(images().size() == 1);
    checkIcon(0, sokoban::GamepadButtonBinding { "dpup" });
    draw("Press <!Activate!>.");
    checkIcon(0, sokoban::GamepadButtonBinding { "south" });
    context.gamepad.faceButtonLabels[0] = SDL_GAMEPAD_BUTTON_LABEL_B;
    draw("Press <!Activate!>.");
    checkIcon(0, sokoban::GamepadButtonBinding { "south" });
    context.gamepad.type = SDL_GAMEPAD_TYPE_PS5;
    context.gamepad.faceButtonLabels[0] = SDL_GAMEPAD_BUTTON_LABEL_CROSS;
    draw("Press <!Activate!>.");
    checkIcon(0, sokoban::GamepadButtonBinding { "south" });

    context.deviceClass = sokoban::BindingDeviceClass::Keyboard;
    draw("Press <!Confirm / Activate!>.");
    checkIcon(0, sokoban::KeyboardBinding { "Space" });
    draw("Bad <!Fly!> then <!Undo!>.");
    CHECK(errorText() == "[Unknownaction:Fly]");
    CHECK(images().size() == 1);
    checkIcon(0, sokoban::KeyboardBinding { "Z" });
    draw("Broken <!Move Up\nNext <!Undo!>");
    CHECK(errorText() == "[Invalidkeybindtag]");
    CHECK(images().size() == 1);

    bindings.forAction(sokoban::InputAction::MoveUp).clear();
    draw(text);
    CHECK(images().empty());
    CHECK(errorText() == "[Unboundaction:MoveUp]");
    bindings.forAction(sokoban::InputAction::MoveUp) = { sokoban::KeyboardBinding { "Unsupported Key" } };
    draw(text);
    CHECK(images().empty());
    CHECK(errorText().empty());

    TEST("lecternIconsWrapAndPaginateWithoutSplittingChords");
    const std::string paged = std::string(2000, 'W') + "\n<!Undo!>";
    dialog.reset();
    draw(paged, { 640, 360 });
    CHECK(images().empty());
    for (int page = 0; page < 50 && images().empty(); ++page) {
        dialog.turnPage(false, true);
        draw(paged, { 640, 360 });
    }
    CHECK(images().size() == 1);
    checkIcon(0, sokoban::KeyboardBinding { "Z" });
#if SOKOBAN_ENABLE_DEBUG_UI
    const float savedMinimum = sokoban::config::lecternMinimumFontSize;
    const float savedMaximum = sokoban::config::lecternMaximumFontSize;
    sokoban::config::lecternMinimumFontSize = 128.0f;
    sokoban::config::lecternMaximumFontSize = 128.0f;
    bindings.forAction(sokoban::InputAction::MoveUp) = {
        sokoban::KeyboardBinding { "S", sokoban::keyModifierAll },
    };
    dialog.reset();
    draw("<!Move Up!>", { 640, 360 });
    const auto chord = images();
    CHECK(chord.size() == 4);
    // Shift, Ctrl and the letter key have different ink bounds. The chord
    // must share one baseline even when the whole run shrinks to fit.
    constexpr std::array names { "keyboard_ctrl", "keyboard_shift", "keyboard_alt", "keyboard_s" };
    float baseline = 0;
    for (std::size_t i = 0; i < std::min(chord.size(), names.size()); ++i) {
        const auto* icon = sokoban::findSvgIcon(names[i]);
        CHECK(icon != nullptr);
        if (!icon) continue;
        const auto expected = font.svgGlyph(icon->layers.front(), chord[i].fontSize);
        CHECK(chord[i].glyphCurveOffset == expected.curveOffset);
        const float y = chord[i].rect.position.y - expected.offset.y;
        if (i == 0) baseline = y;
        CHECK(std::abs(y - baseline) < 0.001f);
    }
    sokoban::config::lecternMinimumFontSize = savedMinimum;
    sokoban::config::lecternMaximumFontSize = savedMaximum;
#endif
}

void testActionRegistryConsumers()
{
    TEST("everyControlsRowRebindsTheActionUsedByInputAndLecterns");
    const sokoban::InputPromptCatalog prompts;
    const auto font = sokoban::FontAtlas::load(fontPath);
    sokoban::UiContext ui(font);
    sokoban::LecternDialog dialog;
    const sokoban::KeyboardBinding candidate { "F12" };
    const auto glyph = prompts.glyphForBinding(candidate, {});
    CHECK(glyph != nullptr);
    for (const auto& definition : sokoban::inputActionDefinitions) {
        sokoban::OptionsMenuState state { .open = true, .page = sokoban::OptionsMenuPage::Controls };
        switch (definition.group) {
        case sokoban::InputActionGroup::Hidden: continue;
        case sokoban::InputActionGroup::Controls: break;
        case sokoban::InputActionGroup::EditorEditing:
            state.page = sokoban::OptionsMenuPage::EditorControls;
            state.editorControlsSection = sokoban::EditorControlsSection::Editing;
            break;
        case sokoban::InputActionGroup::EditorPlaytest:
            state.page = sokoban::OptionsMenuPage::EditorControls;
            state.editorControlsSection = sokoban::EditorControlsSection::Playtest;
            break;
        case sokoban::InputActionGroup::EditorRecentTiles:
            state.page = sokoban::OptionsMenuPage::EditorControls;
            state.editorControlsSection = sokoban::EditorControlsSection::RecentTiles;
            break;
        }
        const sokoban::UserSettings settings;
        const auto rows = sokoban::optionsMenuRows(state, settings);
        const auto row = std::ranges::find(rows, definition.label, &sokoban::OptionsMenuRow::label);
        CHECK(row != rows.end());
        if (row == rows.end()) continue;
        CHECK(row->kind == sokoban::OptionsMenuRowKind::Binding);
        auto capture = sokoban::reduceOptionsMenu(state, settings,
            sokoban::options::intent::ActivateRow { row->id });
        CHECK(capture.state.capturingAction == definition.action);
        const auto rebound = sokoban::reduceOptionsMenu(capture.state, settings,
            sokoban::options::intent::ProvideBinding { candidate });
        CHECK(rebound.action.has_value());
        if (!rebound.action) continue;
        const auto* changed = std::get_if<sokoban::options::SettingsChanged>(&*rebound.action);
        CHECK(changed != nullptr);
        if (!changed) continue;
        sokoban::InputState input(false);
        input.setBindings(changed->settings.input);
        SDL_Event event {};
        event.type = SDL_EVENT_KEY_DOWN;
        event.key.scancode = SDL_SCANCODE_F12;
        input.handleEvent(event);
        CHECK(input.actionPressed(definition.action));

        ui.beginFrame({ 1280, 720 }, {}, false, false);
        dialog.draw(ui, { 1280, 720 }, "Press <!" + std::string(definition.label) + "!>",
            { .bindings = &input.bindings(), .prompts = &prompts });
        ui.endFrame();
        std::size_t icons = 0;
        for (const auto& command : ui.drawData().commands) {
            if (!command.outlineGlyph || command.color != sokoban::uiTheme::accent) continue;
            ++icons;
            if (!glyph) continue;
            CHECK(command.glyphCurveOffset == font.svgGlyph(glyph->layers.front(), command.fontSize).curveOffset);
        }
        CHECK(icons == 1);
    }
}

void testControlFocusAndPointerCapture()
{
    TEST("controlFocusAndPointerCapture");
    using namespace sokoban;
    const auto font = FontAtlas::load(fontPath);
    UiContext ui(font);
    constexpr Vec2 viewport { 200.0f, 120.0f };
    constexpr Vec2 overlap { 45.0f, 25.0f };
    constexpr Vec2 outside { 180.0f, 110.0f };
    constexpr std::array regions {
        UiControlRegion { 1, { { 10.0f, 10.0f }, { 60.0f, 40.0f } } },
        UiControlRegion { 2, { { 30.0f, 15.0f }, { 60.0f, 40.0f } } },
        UiControlRegion { 3, { { 100.0f, 15.0f }, { 60.0f, 40.0f } }, false },
    };
    UiControlId focus = 0;
    const auto frame = [&](UiPointerInput pointer, UiNavigation navigation = {},
                           std::string_view scope = "editor",
                           std::optional<UiRect> clip = {}) {
        ui.beginFrame(viewport, pointer);
        if (clip) ui.pushClip(*clip);
        const auto result = ui.resolveControls(scope, regions, focus, navigation);
        CHECK(!ui.clicked(regions[0].bounds));
        if (clip) ui.popClip();
        focus = result.focused;
        ui.endFrame();
        return result;
    };

    CHECK(frame({}, { .next = true }).focused == 2);
    const auto wrapped = frame({}, { .next = true, .activate = true });
    CHECK(wrapped.focused == 1);
    CHECK(wrapped.activated == 1);

    const auto press = frame({ .position = overlap, .down = true, .pressedAt = overlap });
    CHECK(press.pressed == 2);
    CHECK(press.focused == 2);
    CHECK(press.held == 2);
    CHECK(press.activated == 0);
    const auto drag = frame({ .position = outside, .down = true });
    CHECK(drag.held == 2);
    CHECK(drag.ownsPointer);
    const auto release = frame({ .position = overlap, .releasedAt = outside });
    CHECK(release.released == 2);
    CHECK(release.activated == 0);

    const auto tap = frame({
        .position = outside, .pressedAt = overlap, .releasedAt = overlap,
    });
    CHECK(tap.pressed == 2);
    CHECK(tap.activated == 2);
    CHECK(tap.held == 0);

    (void)frame({ .position = overlap, .down = true, .pressedAt = overlap });
    ui.cancelPointerInteraction();
    CHECK(frame({ .position = overlap, .releasedAt = overlap }).activated == 0);
    (void)frame({ .position = overlap, .down = true, .pressedAt = overlap });
    CHECK(frame({ .position = overlap, .releasedAt = overlap }, {}, "modal").activated == 0);

    constexpr UiRect clip { {}, { 25.0f, 60.0f } };
    CHECK(frame({ .position = overlap, .pressedAt = overlap }, {}, "editor", clip).pressed == 0);
    CHECK(focus == 1);
}

void testPropertyInspectorReflowsAndRevealsActions()
{
    TEST("propertyInspectorReflowsAndRevealsActions");
    using namespace sokoban;
    constexpr Vec2 viewport { 320.0f, 180.0f };
    constexpr UiRect wide { { 20.0f, 20.0f }, { 180.0f, 45.0f } };
    constexpr UiRect narrow { wide.position, { 110.0f, 45.0f } };
    const auto font = FontAtlas::load(fontPath);
    UiContext ui(font);
    UiScroll scroll;
    UiControlId focus = 1;
    constexpr std::array actions {
        UiPropertyInspector::Action { 10, "Open" },
        UiPropertyInspector::Action { .id = 20, .label = "Close", .enabled = false },
    };
    constexpr std::array leading { UiControlRegion { 1, { { 220.0f, 20.0f }, { 70.0f, 29.0f } } } };
    const auto frame = [&](UiRect body, UiPointerInput pointer = {}, UiPropertyInspector::Input input = {}) {
        ui.beginFrame(viewport, pointer);
        UiPropertyInspector inspector(ui, body, 1.0f, scroll);
        inspector.actionRow(actions);
        inspector.action({ 30, "Reset" });
        const auto interaction = inspector.resolve("test inspector", "test inspector scrollbar", leading, focus, input);
        const auto activated = inspector.draw(interaction);
        ui.endFrame();
        return activated;
    };
    const auto click = [&](UiRect body, Vec2 position, bool interactive = true) {
        return frame(body, { .position = position, .pressedAt = position, .releasedAt = position },
            { .interactive = interactive });
    };
    CHECK(click(wide, { 50.0f, 30.0f }) == 10);
    CHECK(click(wide, { 145.0f, 30.0f }) == 0);
    CHECK(click(narrow, { 55.0f, 42.0f }, false) == 0);
    CHECK(click(narrow, { 55.0f, 78.0f }) == 0);
    CHECK(focus == 10);
    CHECK(scroll.offset() == 0.0f);
    CHECK(frame(narrow, {}, { .navigation = { .next = true } }) == 0);
    CHECK(focus == 30);
    CHECK(scroll.offset() == 54.0f);
    CHECK(frame(narrow, {}, { .navigation = { .activate = true } }) == 30);
    CHECK(frame(narrow, {}, { .navigation = { .next = true } }) == 0);
    CHECK(focus == 1);
}

} // namespace

// wrapTextLines as it was first written: measure the prefix ending at every
// grapheme boundary until one overflows. The shipped version measures only
// at break opportunities and bisects oversized words; for a measure that
// grows with the prefix the two must agree line for line.
std::vector<std::string> wrapByMeasuringEveryPrefix(
    std::string_view text, float width,
    const std::function<float(std::string_view)>& measure)
{
    std::vector<std::string> lines;
    std::size_t paragraph = 0;
    do {
        const auto separator = sokoban::findTextLineBreak(text.substr(paragraph));
        std::string_view remaining = text.substr(paragraph,
            separator ? separator->offset : std::string_view::npos);
        if (remaining.empty()) lines.emplace_back();
        while (!remaining.empty()) {
            const auto boundaries = sokoban::textBoundaries(remaining);
            std::size_t fit = 0, opportunity = 0;
            for (const sokoban::TextBoundary boundary : boundaries) {
                if (measure(remaining.substr(0, boundary.end)) > width) break;
                fit = boundary.end;
                if (boundary.lineBreak) opportunity = fit;
            }
            if (!fit) fit = boundaries.front().end;
            const std::size_t count = fit < remaining.size() && opportunity ? opportunity : fit;
            auto line = remaining.substr(0, count);
            while (!line.empty() && (line.back() == ' ' || line.back() == '\t')) line.remove_suffix(1);
            lines.emplace_back(line);
            remaining.remove_prefix(count);
            while (!remaining.empty() && (remaining.front() == ' ' || remaining.front() == '\t')) {
                remaining.remove_prefix(1);
            }
        }
        if (!separator) break;
        paragraph += separator->offset + separator->length;
    } while (paragraph <= text.size());
    return lines;
}

void testWrappingMeasuresOnlyBreakOpportunities()
{
    TEST("wrappingMatchesPerGraphemeMeasurementWithFarFewerMeasurements");
    const std::vector<std::string> samples {
        "The quick brown fox jumps over the lazy dog and keeps running past the edge of the line.",
        "Short",
        "",
        "   leading and trailing spaces   ",
        "Supercalifragilisticexpialidocious is one word, then a pneumonoultramicroscopicsilicovolcanoconiosis follows.",
        "Tabs\tsplit\twords and hyphen-ated com-pounds break too; e\xcc\x81" "e\xcc\x81 stays whole.",
        "First paragraph wraps.\n\nThird paragraph after an empty one.\r\nWindows line.\n",
        "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e\xe3\x81\xae\xe3\x83\x86\xe3\x82\xad\xe3\x82\xb9\xe3\x83\x88 mixed with Latin words",
        "exactly ten  double  spaces  between  some  of  the  words here",
    };
    // One unit per byte grows with every prefix, so the results must be identical.
    std::size_t exhaustive = 0, sparse = 0;
    for (const std::string& sample : samples) {
        for (float width = 1.0f; width <= 40.0f; width += 1.0f) {
            const auto before = wrapByMeasuringEveryPrefix(sample, width, [&](std::string_view prefix) {
                ++exhaustive;
                return static_cast<float>(prefix.size());
            });
            const auto after = sokoban::wrapTextLines(sample, width, [&](std::string_view prefix) {
                ++sparse;
                return static_cast<float>(prefix.size());
            });
            CHECK(before == after);
        }
    }
    CHECK(sparse * 2 < exhaustive);

    // With real shaping, kerning can move a width by a fraction of a pixel,
    // so compare at widths well clear of any line's measured width.
    const sokoban::FontAtlas font = sokoban::FontAtlas::load(fontPath);
    const auto measure = [&](std::string_view prefix) { return font.measureText(prefix, 20.0f).x; };
    for (const std::string& sample : samples) {
        for (const float width : { 60.5f, 140.5f, 220.5f, 333.5f, 480.5f }) {
            CHECK(wrapByMeasuringEveryPrefix(sample, width, measure) ==
                sokoban::wrapTextLines(sample, width, measure));
        }
    }
}

void testWrappedTextIsCachedAndLayoutsEvictGradually()
{
    TEST("wrappedTextIsCachedAndStaleLayoutsLeaveWithoutFlushingLiveOnes");
    const sokoban::FontAtlas font = sokoban::FontAtlas::load(fontPath);
    sokoban::UiContext ui(font);
    const std::string paragraph =
        "The quick brown fox jumps over the lazy dog and keeps running past the edge of the line.";
    const auto beginFrame = [&] { ui.beginFrame({ 1280, 720 }, {}, false, false); };

    beginFrame();
    const auto& wrapped = ui.wrapText(paragraph, 220.0f, 20.0f);
    CHECK(wrapped.size() > 1);
    CHECK(wrapped == sokoban::wrapTextLines(paragraph, 220.0f,
        [&](std::string_view line) { return ui.measureText(line, 20.0f).x; }));
    CHECK(ui.cachedWrapCount() == 1);
    // A hit returns the stored lines and measures nothing.
    const auto layoutsAfterWrap = font.cachedLayoutCount();
    CHECK(&ui.wrapText(paragraph, 220.0f, 20.0f) == &wrapped);
    CHECK(font.cachedLayoutCount() == layoutsAfterWrap);
    CHECK(ui.cachedWrapCount() == 1);
    // Width and size are part of the key.
    (void)ui.wrapText(paragraph, 240.0f, 20.0f);
    (void)ui.wrapText(paragraph, 220.0f, 22.0f);
    CHECK(ui.cachedWrapCount() == 3);
    ui.endFrame();

    // Push the layout cache past its retained size with strings that only
    // this frame uses, beside one that every frame uses.
    beginFrame();
    (void)ui.measureText("kept", 20.0f);
    for (int index = 0; index < 2100; ++index) {
        (void)ui.measureText("stale " + std::to_string(index), 20.0f);
    }
    CHECK(font.cachedLayoutCount() > 2048);
    ui.endFrame();

    // Everything above was used by the previous frame, so nothing it shaped
    // is dropped yet: a frame that needs many layouts keeps them.
    beginFrame();
    const auto live = font.cachedLayoutCount();
    CHECK(live > 2048);
    (void)ui.measureText("kept", 20.0f);
    CHECK(font.cachedLayoutCount() == live);
    ui.endFrame();

    // One frame later the unused strings are gone and the live one remains.
    beginFrame();
    CHECK(font.cachedLayoutCount() == 1);
    (void)ui.measureText("kept", 20.0f);
    CHECK(font.cachedLayoutCount() == 1);
    ui.endFrame();
}

int main()
{
    TEST("lecternWrappingPreservesParagraphsAndSplitsLongWords");
    const auto measure = [](std::string_view value) { return static_cast<float>(value.size()); };
    CHECK(sokoban::LecternDialog::wrapText("One two three\n\nabcdefghi\n", 5.0f, measure) ==
        std::vector<std::string>({ "One", "two", "three", "", "abcde", "fghi", "" }));
    CHECK(sokoban::LecternDialog::wrapText("A\r\nB", 5.0f, measure) ==
        std::vector<std::string>({ "A", "B" }));
    {
        const auto font = sokoban::FontAtlas::load(fontPath);
        sokoban::UiContext ui(font);
        sokoban::LecternDialog dialog;
        for (const sokoban::Vec2 size : { sokoban::Vec2 { 640, 360 }, sokoban::Vec2 { 1920, 1080 } }) {
            ui.beginFrame(size, {}, false, false);
            dialog.draw(ui, size, std::string(4000, 'W'), {}, 1.75f);
            for (const auto& command : ui.drawData().commands) {
                CHECK(command.rect.position.x >= 0.0f);
                CHECK(command.rect.position.y >= 0.0f);
                CHECK(command.rect.position.x + command.rect.size.x <= size.x);
                CHECK(command.rect.position.y + command.rect.size.y <= size.y);
            }
            CHECK(ui.droppedCommands() == 0);
            ui.endFrame();
        }
#if SOKOBAN_ENABLE_DEBUG_UI
        TEST("lecternFontLimitsApplyGloballyAndUpdateLive");
        const float savedMinimum = sokoban::config::lecternMinimumFontSize;
        const float savedMaximum = sokoban::config::lecternMaximumFontSize;
        const auto renderedFontSize = [&](sokoban::Vec2 size) {
            ui.beginFrame(size, {}, false, false);
            dialog.draw(ui, size, std::string(4000, 'W'));
            float result = 0.0f;
            for (const auto& command : ui.drawData().commands) {
                CHECK(command.rect.position.x >= 0.0f);
                CHECK(command.rect.position.y >= 0.0f);
                CHECK(command.rect.position.x + command.rect.size.x <= size.x);
                CHECK(command.rect.position.y + command.rect.size.y <= size.y);
                if (command.kind == sokoban::UiDrawKind::FontGlyph && command.clip &&
                    command.color == sokoban::uiTheme::ink &&
                    command.clip->size.x > size.x * 0.3f) {
                    result = command.fontSize;
                }
            }
            CHECK(result > 0.0f);
            CHECK(ui.droppedCommands() == 0);
            ui.endFrame();
            return result;
        };
        sokoban::config::lecternMinimumFontSize = 0.0f;
        sokoban::config::lecternMaximumFontSize = 0.0f;
        const float automaticSmall = renderedFontSize({ 640, 360 });
        const float automaticLarge = renderedFontSize({ 1920, 1080 });
        CHECK(automaticLarge > automaticSmall);

        sokoban::config::lecternMinimumFontSize = 48.0f;
        CHECK(sokoban::approximately(renderedFontSize({ 640, 360 }), 48.0f));
        CHECK(sokoban::approximately(renderedFontSize({ 1920, 1080 }), automaticLarge));

        sokoban::config::lecternMinimumFontSize = 0.0f;
        sokoban::config::lecternMaximumFontSize = 32.0f;
        CHECK(sokoban::approximately(renderedFontSize({ 1920, 1080 }), 32.0f));
        CHECK(sokoban::approximately(renderedFontSize({ 640, 360 }), automaticSmall));

        sokoban::config::lecternMinimumFontSize = 48.0f;
        sokoban::config::lecternMaximumFontSize = 48.0f;
        CHECK(sokoban::approximately(renderedFontSize({ 640, 360 }), 48.0f));
        CHECK(sokoban::approximately(renderedFontSize({ 1920, 1080 }), 48.0f));
        sokoban::config::lecternMaximumFontSize = 32.0f;
        CHECK(sokoban::approximately(renderedFontSize({ 1920, 1080 }), 48.0f));
        sokoban::config::lecternMinimumFontSize = 128.0f;
        CHECK(sokoban::approximately(renderedFontSize({ 640, 360 }), 128.0f));

        sokoban::config::lecternMinimumFontSize = 0.0f;
        sokoban::config::lecternMaximumFontSize = 0.0f;
        CHECK(sokoban::approximately(renderedFontSize({ 1920, 1080 }), automaticLarge));
        sokoban::config::lecternMinimumFontSize = savedMinimum;
        sokoban::config::lecternMaximumFontSize = savedMaximum;
#endif
    }
    testFontAtlasAndText();
    testHeadingTypography();
    testShapedTextAndScalableIcons();
    testNestedClips();
    testLineQuads();
    testControlFocusAndPointerCapture();
    testUiFrameArenaCommandBudget();
    testPaperSurfaces();
    testButtonFeedback();
    testPaperMotion();
    testReusableControls();
    testPropertyInspectorReflowsAndRevealsActions();
    testWrappingMeasuresOnlyBreakOpportunities();
    testWrappedTextIsCachedAndLayoutsEvictGradually();
    testSelectorPromptShowsInteractAndPreviewBindings();
    testHeroPromptsShowOneKeyEach();
    testInputPromptCatalogUsesKeyboardAndControllerSpecificGlyphs();
    testCompiledSvgIcons();
    testUnicodeMandatoryLines();
    testLecternBindingPlaceholders();
    testActionRegistryConsumers();
    testScreenPreviewOverlayUsesCenteredSeventyFivePercentInset();
    testLayoutTree();
    testOptionsRemainReachableAtSupportedWindowSizes();
    testOptionsOverflowScrolling();
    testControlsSearchFiltersRemappableActions();
    testOptionsNavigationAndSettings();
    testAudioOptionsExposeAndAdjustSoundEffects();
    testUiScaleDragAndNavigation();
    testOptionsSemanticSoundsAndBindingAcceptance();
    testSliderFeedbackIsOncePerActualPointerAdjustment();
    testBookPageSoundsOnlyActualTurns();
    testFrameRateStepperPreservesSemanticValues();
    testControlsRemapping();
    testOptionsReducerAndDeclarativeRows();
    testShippedLanguagesHaveGlyphs();
    testOptionsLanguageRow();
    testGraphicsQualityRows();
    testOptionsReducerDraftAndBindingSemantics();
#if SOKOBAN_ENABLE_DEBUG_UI
    testDebugEditorControlBindings();
#endif

    if (failures == 0) {
        std::cout << "UiTests: " << checks << " checks passed\n";
        return 0;
    }
    std::cerr << "UiTests: " << failures << " of " << checks
              << " checks failed\n";
    return 1;
}
