// The demo's menu and the field for a written opinion.

#include "ScopedTestDirectory.hpp"
#include "TestHarness.hpp"

#include "engine/ui/DemoScreen.hpp"
#include "engine/ui/FontAtlas.hpp"
#include "engine/ui/Ui.hpp"

#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace {

using namespace sokoban;

const std::filesystem::path fontPath = std::filesystem::path(SOKOBAN_TEST_ASSET_DIR) / config::uiFontPath;

template <typename Alternative>
[[nodiscard]] bool isAction(const std::optional<DemoAction>& action)
{
    return action && std::holds_alternative<Alternative>(*action);
}

[[nodiscard]] int playedLevel(const std::optional<DemoAction>& action)
{
    const auto* play = action ? std::get_if<demo::Play>(&*action) : nullptr;
    return play != nullptr ? play->level : 0;
}

struct Fixture {
    explicit Fixture(int levels)
    {
        list.groups = { { .name = "First group", .levels = {} }, { .name = "Second group", .levels = {} } };
        for (int level = 0; level < levels; ++level) {
            list.add(level < levels / 2 ? 0 : 1, "puzzle" + std::to_string(level), "Level " + std::to_string(level));
        }
    }

    std::optional<DemoAction> draw(TitleScreenInput input = {}, UiPointerInput pointer = {}, float wheel = 0.0f)
    {
        ui.beginFrame(viewport, pointer);
        const auto action = screen.draw(ui, viewport, { .menu = input, .wheel = wheel, .bindings = &bindings });
        ui.endFrame();
        CHECK(!ui.frameArena().exhausted());
        if (const auto changed = screen.takeChangedOpinion()) opinions.keep(*changed);
        return action;
    }

    std::optional<DemoAction> click(Vec2 position)
    {
        (void)draw({}, { .position = position, .down = true, .pressedAt = position });
        return draw({}, { .position = position, .releasedAt = position });
    }

    ScopedTestDirectory directory { "demo_screen" };
    InputBindings bindings = defaultInputBindings();
    Vec2 viewport { 1280.0f, 720.0f };
    FontAtlas font = FontAtlas::load(fontPath);
    UiContext ui { font };
    DemoList list;
    DemoOpinions opinions { directory.path() / "opinions.json" };
    std::vector<DemoResult> solved;
    DemoScreen screen { list, opinions, solved };
};

void testLevelsPage()
{
    TEST("the levels page");
    Fixture demo(4);
    CHECK(!demo.draw());
    demo.screen.openLevels(1001);
    (void)demo.draw();
    CHECK(playedLevel(demo.draw({ .confirm = true })) == 1001);
    // Down through both groups.
    for (const int level : { 1002, 1003, 1004 }) {
        (void)demo.draw({ .down = true });
        CHECK(playedLevel(demo.draw({ .confirm = true })) == level);
    }
    // There is nothing to share yet, so that button is passed over.
    (void)demo.draw({ .down = true });
    CHECK(isAction<demo::OpenOptions>(demo.draw({ .confirm = true })));
    (void)demo.draw({ .right = true });
    CHECK(isAction<demo::Quit>(demo.draw({ .confirm = true })));
    (void)demo.draw({ .down = true });
    CHECK(playedLevel(demo.draw({ .confirm = true })) == 1001);
    (void)demo.draw({ .up = true });
    (void)demo.draw({ .up = true });
    CHECK(playedLevel(demo.draw({ .confirm = true })) == 1004);

    demo.opinions.keep({ .level = 1001, .good = 3 });
    (void)demo.draw({ .down = true });
    CHECK(isAction<demo::Share>(demo.draw({ .confirm = true })));

    // The button beside a level is for its opinion.
    demo.screen.openLevels(1002);
    (void)demo.draw({ .right = true });
    CHECK(!demo.draw({ .confirm = true }));
    CHECK(demo.screen.page() == DemoScreen::Page::Opinion);
    demo.screen.back();
    CHECK(demo.screen.page() == DemoScreen::Page::Levels);
    CHECK(playedLevel(demo.draw({ .confirm = true })) == 1002);
}

void testLongListScrolls()
{
    TEST("a list longer than the window");
    Fixture demo(40);
    for (const Vec2 viewport : { Vec2 { 1280.0f, 720.0f }, Vec2 { 640.0f, 360.0f }, Vec2 { 3840.0f, 2160.0f } }) {
        demo.viewport = viewport;
        demo.screen.openLevels(1030);
        (void)demo.draw();
        CHECK(playedLevel(demo.draw({ .confirm = true })) == 1030);
        // Out of sight, a level is shown again before it can be played.
        for (int step = 0; step < 60; ++step) {
            (void)demo.draw({}, { .position = viewport * 0.5f }, 3.0f);
        }
        CHECK(!demo.draw({ .confirm = true }));
        CHECK(playedLevel(demo.draw({ .confirm = true })) == 1030);
        for (int level = 1031; level <= 1040; ++level) (void)demo.draw({ .down = true });
        CHECK(playedLevel(demo.draw({ .confirm = true })) == 1040);
    }
}

void testOpinionPage()
{
    TEST("the opinion page");
    Fixture demo(3);
    demo.screen.openSolved(1001, 12, 75.0);
    CHECK(demo.screen.isOpen() && demo.screen.page() == DemoScreen::Page::Opinion);
    (void)demo.draw();
    // From the middle rating to the best one.
    (void)demo.draw({ .right = true });
    (void)demo.draw({ .right = true });
    (void)demo.draw({ .right = true });
    (void)demo.draw({ .confirm = true });
    CHECK(demo.opinions.find(1001) != nullptr && demo.opinions.find(1001)->good == 5);
    (void)demo.draw({ .down = true });
    (void)demo.draw({ .left = true });
    (void)demo.draw({ .confirm = true });
    CHECK(demo.opinions.find(1001)->difficult == 4);
    // The same again takes it back.
    (void)demo.draw({ .confirm = true });
    CHECK(!demo.opinions.find(1001)->difficult);

    (void)demo.draw({ .down = true });
    CHECK(!demo.screen.textFocused());
    (void)demo.draw({ .confirm = true });
    CHECK(demo.screen.textFocused());
    CHECK(demo.screen.activeTextEdit()->insert("Good\nlevel"));
    (void)demo.draw();
    // Not at every key.
    CHECK(demo.opinions.find(1001)->text.empty());
    SDL_Event tab {};
    tab.key.key = SDLK_TAB;
    demo.screen.handleTextResult(tab);
    (void)demo.draw();
    CHECK(demo.opinions.find(1001)->text == "Good\nlevel");
    CHECK(playedLevel(demo.draw({ .confirm = true })) == 1002);

    // Leaving keeps what was written.
    demo.screen.openSolved(1003, 1, 1.0);
    (void)demo.draw();
    (void)demo.draw({ .up = true });
    // The last level has none after it.
    (void)demo.draw({ .confirm = true });
    CHECK(demo.screen.page() == DemoScreen::Page::Levels);
    demo.screen.openSolved(1003, 1, 1.0);
    (void)demo.draw({ .down = true });
    (void)demo.draw({ .down = true });
    (void)demo.draw({ .confirm = true });
    CHECK(demo.screen.textFocused() && demo.screen.activeTextEdit()->insert("Unfinished"));
    demo.screen.close();
    if (const auto changed = demo.screen.takeChangedOpinion()) demo.opinions.keep(*changed);
    CHECK(demo.opinions.find(1003) != nullptr && demo.opinions.find(1003)->text == "Unfinished");
}

void testOpinionPageWithAPointer()
{
    TEST("the opinion page with a pointer");
    Fixture demo(3);
    demo.screen.openSolved(1001, 12, 75.0);
    (void)demo.draw();
    // Five ratings from left to right, one row above the other. Finds them by
    // pressing down the middle of the first column.
    const float column = 1280.0f * 0.5f - 230.0f;
    for (float y = 60.0f; y < 640.0f; y += 10.0f) {
        if (demo.screen.page() == DemoScreen::Page::Opinion && !demo.opinions.find(1001)) {
            (void)demo.click({ column, y });
        }
    }
    CHECK(demo.opinions.find(1001) != nullptr && demo.opinions.find(1001)->good == 1);
    CHECK(demo.screen.page() == DemoScreen::Page::Opinion);
    // The field is in the lower middle.
    (void)demo.click({ 640.0f, 540.0f });
    CHECK(demo.screen.textFocused());
    CHECK(demo.screen.handleTextPress(demo.ui, { 5.0f, 5.0f }, false));
    CHECK(!demo.screen.textFocused());
}

struct AreaFixture {
    void draw(UiPointerInput pointer = {}, float wheel = 0.0f)
    {
        ui.beginFrame({ 800.0f, 600.0f }, pointer);
        (void)area.draw(ui, "Area", bounds, { .wheel = wheel });
        ui.endFrame();
    }
    UiTextEdit& edit() { return *area.activeEdit(); }
    void move(UiTextLineMovement movement, bool extend = false)
    {
        edit().requestLineMove(movement, extend);
        draw();
    }

    FontAtlas font = FontAtlas::load(fontPath);
    UiContext ui { font };
    UiTextArea area { 4000 };
    UiRect bounds { { 100.0f, 100.0f }, { 260.0f, 120.0f } };
};

void testTextArea()
{
    TEST("a field of several lines");
    AreaFixture field;
    field.area.focus();
    field.area.setText("one\ntwo three\r\n\nlast");
    CHECK(field.area.text() == "one\ntwo three\n\nlast");
    field.draw();
    CHECK(field.area.lineCount() == 4);
    CHECK(field.area.caret().size.y > 0.0f);

    using enum UiTextLineMovement;
    field.edit().setCaret(6);
    field.move(Up);
    CHECK(field.edit().caret() >= 1 && field.edit().caret() <= 3);
    field.move(Up);
    CHECK(field.edit().caret() == 0);
    field.edit().setCaret(13);
    field.move(Down);
    CHECK(field.edit().caret() == 14);
    // The empty line between does not make it forget where it was going.
    field.move(Down);
    CHECK(field.edit().caret() == 19);
    field.move(Start);
    CHECK(field.edit().caret() == 15);
    field.move(End, true);
    CHECK(field.edit().selectedText() == "last");
    field.edit().setCaret(9);
    field.move(Start);
    CHECK(field.edit().caret() == 4);

    // Wrapped lines have all of the text, whatever the words are.
    field.area.setText("A sentence that does not fit in one line of a field this narrow, and "
                       "averylongwordwithoutanyspaceatallthatmustbesplitsomewhere.");
    field.draw();
    const std::size_t wrapped = field.area.lineCount();
    CHECK(wrapped >= 4);
    field.edit().setCaret(0);
    for (std::size_t line = 1; line < wrapped; ++line) field.move(Down);
    const std::size_t lastLine = field.edit().caret();
    CHECK(lastLine > 60 && lastLine < field.area.text().size());
    field.move(Down);
    CHECK(field.edit().caret() == field.area.text().size());
    field.edit().setCaret(0);
    field.move(End);
    const std::size_t firstEnd = field.edit().caret();
    CHECK(firstEnd > 5 && field.area.text()[firstEnd] == ' ');
    field.move(Start);
    CHECK(field.edit().caret() == 0);

    // The caret stays in view, and a press lands on the line under it.
    std::string many;
    for (int line = 0; line < 30; ++line) many += "line\n";
    field.area.setText(many);
    field.draw();
    field.edit().setCaret(many.size() - 1);
    field.draw();
    CHECK(field.area.caret().size.y > 1.0f);
    CHECK(field.area.caret().position.y > field.bounds.position.y);
    for (int step = 0; step < 30; ++step) field.draw({ .position = { 200.0f, 150.0f } }, 2.0f);
    const Vec2 press { 111.5f, 112.0f };
    field.draw({ .position = press, .down = true, .pressedAt = press });
    CHECK(field.edit().caret() == 0);
    const Vec2 drag { 300.0f, 112.0f };
    field.draw({ .position = drag, .down = true });
    CHECK(field.edit().selectedText() == "line");
    field.draw({ .position = drag, .releasedAt = drag });

    CHECK(field.edit().insert("a\tb\nc"));
    CHECK(field.area.text().starts_with("a b\nc\nline"));
    field.edit().setComposition("xy\nz", 0, 0);
    field.draw();
    CHECK(field.edit().composition().text == "xy z");
    CHECK(field.area.handlePress(field.ui, { 5.0f, 5.0f }, false));
    CHECK(!field.area.focused());
}

} // namespace

int main()
{
    testLevelsPage();
    testLongListScrolls();
    testOpinionPage();
    testOpinionPageWithAPointer();
    testTextArea();
    std::cout << (checks - failures) << '/' << checks << " demo screen checks passed\n";
    return failures == 0 ? 0 : 1;
}
