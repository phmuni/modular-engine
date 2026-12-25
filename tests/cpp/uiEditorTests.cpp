// The editor's UI window (editor/uiWindow.h) and what it stands on: a document drawn on its own (systems/ui/
// uiPreview.h), boxes dragged on the canvas and what that writes, undo in the editor's history, and a document of the
// running game read again when its files are saved.

#include "editor/editorUISystem.h"
#include "editorMouse.h"
#include "editorWidgets.h"
#include "engine/engine.h"
#include "engine/gameUI.h"
#include "foundation/config.h"
#include "foundation/developerTools.h"
#include "systems/app/stateSystem.h"
#include "systems/ui/gameUISystem.h"
#include "systems/ui/uiPreview.h"
#include "testing.h"
#include "texels.h"
#include "uiHelpers.h"
#include <RmlUi/Core.h>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <thread>

namespace fs = std::filesystem;
using testing::mouse::mouseEvent;
using testing::ui::element;

namespace {
const std::string kPage = R"rml(<rml>
<head>
	<link type="text/rcss" href="page.rcss"/>
</head>
<body>
	<div id="box" class="block"><span id="word">Word</span></div>
	<div id="row">
		<button id="one">One</button>
		<button id="two" style="width: 50%;">Two</button>
	</div>
	<div data-if="screen == 'main'" id="main">Main</div>
	<div data-if="screen == 'other'" id="other">Other</div>
</body>
</rml>
)rml";

const std::string kSheet = R"css(body { width: 100%; height: 100%; font-family: Inter; font-size: 16dp; }
div, button { display: block; }
.block { position: absolute; left: 100dp; top: 50dp; width: 200dp; height: 100dp; background-color: #ff0000; }
#row { position: absolute; right: 40dp; bottom: 20dp; width: 400dp; height: 80dp; }
button { height: 30dp; background-color: #00ff00; }
button:hover { background-color: #0000ff; }
)css";

std::string read(const std::string &asset) {
  std::ifstream in(fs::u8path(EngineConfig::resolveAsset(asset)), std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

// Written later than whatever is there: two writes can be within the clock of a file system
void write(const std::string &asset, const std::string &text) {
  static int later = 0;
  const fs::path path = fs::u8path(EngineConfig::resolveAsset(asset));
  std::ofstream(path, std::ios::binary) << text;
  fs::last_write_time(path, fs::file_time_type::clock::now() + std::chrono::seconds(++later));
}

std::string replaced(std::string text, const std::string &from, const std::string &to) {
  const size_t at = text.find(from);
  CHECK(at != std::string::npos);
  return at == std::string::npos ? text : text.replace(at, from.size(), to);
}

std::string page(const char *name) {
  const std::string folder = testing::tempDir(name);
  write(folder + "/page.rml", kPage);
  write(folder + "/page.rcss", kSheet);
  return folder + "/page.rml";
}
std::string sheetOf(const std::string &asset) { return asset.substr(0, asset.size() - 3) + "rcss"; }

int withId(const UiDocument &document, const std::string &id) {
  for (int i = 0; i < document.rml().count(); ++i)
    if (document.rml()[i].attribute("id") == id)
      return i;
  testing::context().fail("no element " + id);
  return -1;
}

EditorUISystem &editorOf(Engine &engine) { return engine.getSystemManager().getSystem<EditorUISystem>(); }

// The files are looked at every half a second of real time: in frames that long, as a test has a number of them
void waitForLook(testing::Steps &steps) {
  for (int frame = 0; frame < 12; ++frame)
    steps.step(1, [] { std::this_thread::sleep_for(std::chrono::milliseconds(100)); });
}

void openPage(Engine &engine, testing::Steps &steps, const std::string &asset) {
  engine.setWindowSize(1500, 1000);
  engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
  steps.step(2, [&engine, asset] { editorOf(engine).openUi(asset); });
  steps.step(4, [&engine, asset] {
    CHECK(editorOf(engine).uiWindow().shown());
    CHECK_EQ(editorOf(engine).uiWindow().document().asset(), asset);
  });
}

// Presses at a point of the page, goes to another in a few moves, and lets go
void drag(Engine &engine, testing::Steps &steps, glm::vec2 from, glm::vec2 to) {
  const auto at = [&engine](glm::vec2 point) { return editorOf(engine).uiWindow().onScreen(point); };
  steps.step(4, [=] { mouseEvent(at(from), SDL_EVENT_MOUSE_MOTION); });
  steps.step(3, [=] { mouseEvent(at(from), SDL_EVENT_MOUSE_BUTTON_DOWN); });
  if (from != to)
    for (int part = 1; part <= 3; ++part)
      steps.step(2,
                 [=] { mouseEvent(at(glm::mix(from, to, static_cast<float>(part) / 3.0f)), SDL_EVENT_MOUSE_MOTION); });
  steps.step(3, [=] { mouseEvent(at(to), SDL_EVENT_MOUSE_BUTTON_UP); });
  steps.step(3, [] {});
}

// The same text, with numbers up to 2 apart: ImGui's mouse is on whole pixels, and one is more than a unit of a page
// drawn smaller than it is
bool closeTo(const std::string &text, const std::string &expected) {
  const auto digits = [](const std::string &in, size_t &at) {
    int value = 0;
    while (at < in.size() && std::isdigit(static_cast<unsigned char>(in[at])))
      value = value * 10 + (in[at++] - '0');
    return value;
  };
  size_t a = 0, b = 0;
  while (a < text.size() && b < expected.size()) {
    const bool number = std::isdigit(static_cast<unsigned char>(text[a]));
    if (number != (std::isdigit(static_cast<unsigned char>(expected[b])) != 0))
      return false;
    if (number ? std::abs(digits(text, a) - digits(expected, b)) > 2 : text[a++] != expected[b++])
      return false;
  }
  return a == text.size() && b == expected.size();
}

glm::ivec3 texel(gpu::Texture texture, int width, int height, int x, int y) {
  const auto pixels = testing::texelsOf<uint8_t>(texture);
  const size_t at = (static_cast<size_t>(height - 1 - y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4;
  return at + 2 < pixels.size() ? glm::ivec3(pixels[at], pixels[at + 1], pixels[at + 2]) : glm::ivec3(-1);
}
} // namespace

// With the sheet as it is in memory, over a color, and the elements by their number in the text
TEST_CASE(ui_preview_draws_what_is_not_saved) {
  const std::string asset = page("ui_preview");
  Engine *game = &engine;
  auto red = std::make_shared<glm::ivec3>(), behind = std::make_shared<glm::ivec3>();
  steps.step(1, [game, asset] {
    UiPreview *preview = game->getSystemManager().getSystem<GameUISystem>().preview();
    CHECK(preview != nullptr);
    if (!preview)
      return;
    const uiSource::Document document(kPage);
    UiPreview::Files files;
    files.url = EngineConfig::resolveAsset(asset);
    files.texts[EngineConfig::resolveAsset(sheetOf(asset))] = replaced(kSheet, "left: 100dp", "left: 300dp");
    preview->setView({640, 360}, 1.0f, {0.0f, 1.0f, 1.0f});
    CHECK(preview->load(document, files));
    CHECK_EQ(preview->problems().size(), size_t(0));
    glm::vec2 low, high;
    const int box = document.first("div");
    CHECK(preview->element(box) && UiPreview::box(*preview->element(box), low, high));
    CHECK_NEAR(low, glm::vec2(300.0f, 50.0f), 0.1f);
    CHECK_NEAR(high, glm::vec2(500.0f, 150.0f), 0.1f);
    CHECK_EQ(preview->at({490.0f, 140.0f}), box);
    CHECK_EQ(preview->at({305.0f, 60.0f}), document.first("span"));
    CHECK_EQ(preview->at({5.0f, 200.0f}), document.first("body"));
    const gpu::Texture texture = preview->draw();
    CHECK(texel(texture, 640, 360, 490, 140) == glm::ivec3(255, 0, 0));
    CHECK(texel(texture, 640, 360, 5, 5) == glm::ivec3(0, 255, 255));
    // Twice the size, the same page
    preview->setView({1280, 720}, 2.0f, {0.0f, 0.0f, 0.0f});
    CHECK(UiPreview::box(*preview->element(box), low, high));
    CHECK_NEAR(low, glm::vec2(600.0f, 100.0f), 0.1f);
    // The game's own documents have neither the text that is not saved nor the preview's
    Rml::ElementDocument *own = game->getSystemManager().getSystem<GameUISystem>().loadDocument(asset);
    CHECK(own != nullptr);
    game->uiContext()->Update();
    CHECK(own && std::abs(own->GetElementById("box")->GetAbsoluteLeft() -
                          100.0f * game->uiContext()->GetDensityIndependentPixelRatio()) < 0.5f);
    // What RmlUi has to say goes to who asked
    files.texts[EngineConfig::resolveAsset(sheetOf(asset))] = kSheet + "p { colour: red; }";
    CHECK(preview->load(document, files));
    CHECK(!preview->problems().empty());
    // The lines of a list, with what is in each
    const uiSource::Document list("<rml><head/><body><p data-for=\"a : all\"><b>{{ a.name }}</b></p></body></rml>");
    CHECK(preview->load(list, files));
    CHECK_EQ(preview->elements(list.first("p")).size(), size_t(3));
    CHECK_EQ(preview->elements(list.first("b")).size(), size_t(3));
    preview->clear();
    CHECK(preview->element(box) == nullptr);
  });
}

TEST_CASE(ui_editor_lengths_keep_their_unit) {
  (void)engine;
  CHECK_EQ(UiWindow::lengthened("12dp", 10.0f, 2.0f, 100.0f), std::string("17dp"));
  CHECK_EQ(UiWindow::lengthened("12px", 10.0f, 2.0f, 100.0f), std::string("22px"));
  CHECK_EQ(UiWindow::lengthened("50%", 10.0f, 2.0f, 400.0f), std::string("52.5%"));
  CHECK_EQ(UiWindow::lengthened("auto", 10.0f, 2.0f, 100.0f), std::string("5dp"));
  CHECK_EQ(UiWindow::lengthened("2em", 10.0f, 2.0f, 100.0f), std::string("2em"));
  CHECK_EQ(UiWindow::lengthened("0", -10.0f, 1.0f, 100.0f), std::string("-10dp"));
}

// A box is moved where it is placed from, in the rule that places it, as one undo step; a click in it selects what is
// in it, and a handle resizes it
TEST_CASE(ui_editor_drags_a_box_input) {
  Engine *game = &engine;
  const std::string asset = page("ui_editor_drag");
  openPage(engine, steps, asset);
  const auto document = [game]() -> UiDocument & { return editorOf(*game).uiWindow().document(); };
  const auto sheet = [document, asset] { return document().texts().at(sheetOf(asset)); };

  drag(engine, steps, {250.0f, 130.0f}, {250.0f, 130.0f}); // a click
  steps.step(1, [document, asset] {
    CHECK_EQ(document().selected(), withId(document(), "box"));
    CHECK(!document().dirty());
  });
  drag(engine, steps, {250.0f, 130.0f}, {290.0f, 110.0f});
  steps.step(1, [game, document, sheet, asset] {
    CHECK(closeTo(sheet(), replaced(kSheet, "left: 100dp; top: 50dp", "left: 140dp; top: 30dp")));
    CHECK_EQ(document().texts().at(asset), kPage);
    CHECK_EQ(document().selected(), withId(document(), "box"));
    editorOf(*game).undoOrRedo(*game, false);
    CHECK_EQ(sheet(), kSheet); // all of it is one step
    CHECK(!document().dirty());
    editorOf(*game).undoOrRedo(*game, true);
  });
  // The corner at its bottom right
  drag(engine, steps, {340.0f, 130.0f}, {360.0f, 140.0f});
  steps.step(1, [sheet] {
    CHECK(closeTo(sheet(), replaced(replaced(kSheet, "left: 100dp; top: 50dp", "left: 140dp; top: 30dp"),
                                    "width: 200dp; height: 100dp", "width: 220dp; height: 110dp")));
  });
  // Placed from the right and the bottom: those change
  steps.step(1, [document] { document().select(withId(document(), "row")); });
  drag(engine, steps, {1000.0f, 690.0f}, {990.0f, 660.0f});
  steps.step(1, [document, sheet] {
    CHECK_EQ(document().selected(), withId(document(), "row"));
    const std::string rule = document().rml()[document().selected()].attribute("id");
    const std::string text = sheet().substr(sheet().find("#" + rule));
    CHECK(closeTo(text.substr(0, text.find(';', text.find("height"))),
                  "#row { position: absolute; right: 50dp; bottom: 50dp; width: 400dp; height: 80dp"));
  });
  // A click in what is selected goes on to what is in it, which its place in the row does not let move
  drag(engine, steps, {900.0f, 610.0f}, {900.0f, 610.0f});
  steps.step(1, [document] { CHECK_EQ(document().selected(), withId(document(), "one")); });
  auto before = std::make_shared<unsigned>();
  steps.step(1, [document, before] { *before = document().revision(); });
  drag(engine, steps, {900.0f, 610.0f}, {600.0f, 400.0f});
  steps.step(1, [game, document, before] {
    CHECK_EQ(document().revision(), *before);
    editorOf(*game).closeUi(*game);
    CHECK(!editorOf(*game).uiWindow().shown());
  });
}

TEST_CASE(ui_editor_saves_and_follows_the_files) {
  Engine *game = &engine;
  const std::string asset = page("ui_editor_save");
  openPage(engine, steps, asset);
  const auto document = [game]() -> UiDocument & { return editorOf(*game).uiWindow().document(); };
  steps.step(1, [game, document, asset] {
    CHECK(document().setContent(withId(document(), "word"), "Other"));
    CHECK_EQ(editorOf(*game).unsavedChanges(*game).size(), size_t(1));
    CHECK_EQ(editorOf(*game).unsavedChanges(*game).front(), "UI " + asset);
    CHECK_EQ(read(asset), kPage);
    CHECK(editorOf(*game).uiWindow().save());
    CHECK_EQ(read(asset), replaced(kPage, "Word", "Other"));
    CHECK(editorOf(*game).unsavedChanges(*game).empty());
    document().select(withId(document(), "row"));
    write(sheetOf(asset), kSheet + ".more { left: 0; }\n"); // by another program
  });
  waitForLook(steps);
  steps.until([document] { return document().sheets().at(0).rules.size() == 7; }, "the sheet read again", 120);
  steps.step(1, [document] {
    CHECK(!document().dirty());
    CHECK_EQ(document().selected(), withId(document(), "row"));
    CHECK(document().setContent(withId(document(), "word"), "Mine"));
  });
  steps.step(3, [asset] { write(asset, kPage); });
  waitForLook(steps);
  steps.step(5, [document] { // with an edit here to lose, it is not read by itself
    CHECK_EQ(document().rml().content(withId(document(), "word")), std::string("Mine"));
  });
}

// The rows of the tree, by the mouse: one dropped into another, one taken off the canvas, and an undo of the first
TEST_CASE(ui_editor_tree_moves_and_hides_input) {
  Engine *game = &engine;
  const std::string asset = page("ui_editor_tree");
  openPage(engine, steps, asset);
  const auto document = [game]() -> UiDocument & { return editorOf(*game).uiWindow().document(); };
  // body, box, word, row, one, two, main and other, from the top
  const auto row = [](int number, bool atEnd) {
    const ImGuiWindow *tree = testing::widgets::window("##uiElements");
    if (!tree)
      return glm::vec2(0.0f);
    const float gap = ImGui::GetStyle().ItemSpacing.y, pitch = (tree->ContentSize.y + gap) / 8.0f;
    const float x = atEnd ? tree->WorkRect.Max.x - 8.0f : tree->WorkRect.Min.x + 90.0f;
    return glm::vec2(x, tree->WorkRect.Min.y + pitch * static_cast<float>(number) + (pitch - gap) * 0.5f);
  };
  const auto move = [&steps, row](int number, bool atEnd) {
    steps.step(4, [=] { mouseEvent(row(number, atEnd), SDL_EVENT_MOUSE_MOTION); });
  };
  const auto button = [&steps, row](int number, bool atEnd, Uint32 type) {
    steps.step(3, [=] { mouseEvent(row(number, atEnd), type); });
  };
  move(6, false);
  button(6, false, SDL_EVENT_MOUSE_BUTTON_DOWN);
  move(5, false);
  move(3, false);
  button(3, false, SDL_EVENT_MOUSE_BUTTON_UP);
  steps.step(3, [game, document] {
    const int main = withId(document(), "main");
    CHECK_EQ(document().rml()[main].parent, withId(document(), "row"));
    CHECK_EQ(document().selected(), main);
    editorOf(*game).undoOrRedo(*game, false);
    CHECK_EQ(document().rml()[withId(document(), "main")].parent, document().body());
  });
  move(1, true);
  button(1, true, SDL_EVENT_MOUSE_BUTTON_DOWN);
  button(1, true, SDL_EVENT_MOUSE_BUTTON_UP);
  steps.step(3, [document] {
    CHECK(document().hidden(withId(document(), "box")));
    CHECK(!document().dirty());
  });
}

// Another document over edits not saved: it asks, in Play too, and quitting saves them
TEST_CASE(ui_editor_does_not_lose_edits) {
  Engine *game = &engine;
  const std::string asset = page("ui_editor_keep"), other = page("ui_editor_keep_other");
  openPage(engine, steps, asset);
  const auto document = [game]() -> UiDocument & { return editorOf(*game).uiWindow().document(); };
  steps.step(1, [game, document, other] {
    game->editing().play();
    CHECK(document().setContent(withId(document(), "word"), "Mine"));
    editorOf(*game).openUi(other);
  });
  steps.step(5, [game, document, asset] {
    CHECK_EQ(document().asset(), asset);
    CHECK(document().dirty());
    game->editing().stop();
  });
  steps.step(3, [game, asset] {
    CHECK(editorOf(*game).saveChanges(*game));
    CHECK_EQ(read(asset), replaced(kPage, "Word", "Mine"));
    CHECK(editorOf(*game).unsavedChanges(*game).empty());
  });
}

// A new file, and its widgets: the Add menu's button into it, and a property of the selected element
TEST_CASE(ui_editor_makes_a_new_document) {
  Engine *game = &engine;
  const std::string folder = testing::tempDir("ui_editor_new");
  const std::string asset = UiWindow::createFile(folder);
  CHECK_EQ(asset, folder + "/New UI.rml");
  CHECK_EQ(UiWindow::createFile(folder), folder + "/New UI 2.rml");
  openPage(engine, steps, asset);
  const auto document = [game]() -> UiDocument & { return editorOf(*game).uiWindow().document(); };
  steps.step(1, [game] {
    CHECK(game->getSystemManager().getSystem<GameUISystem>().preview()->problems().empty());
    testing::widgets::press("##uiTree", {"Add"});
  });
  steps.step(3, [] { testing::widgets::press("##Popup_", {"Button"}); });
  steps.step(3, [document] { CHECK_EQ(document().rml()[document().selected()].tag, std::string("button")); });
  steps.step(3, [game, document] {
    UiPreview *preview = game->getSystemManager().getSystem<GameUISystem>().preview();
    Rml::Element *button = preview->element(document().selected());
    CHECK(button != nullptr);
    glm::vec2 low, high;
    CHECK(button && UiPreview::box(*button, low, high) && high.x - low.x > 60.0f && high.y - low.y > 30.0f);
    editorOf(*game).undoOrRedo(*game, false);
    CHECK(!document().dirty());
  });
}

// The page of the running game, saved: its elements are new ones with all the game did to them, and it is still the
// document it was
TEST_CASE(ui_documents_are_read_again_when_saved) {
  Engine *game = &engine;
  const std::string asset = page("ui_reload");
  auto clicks = std::make_shared<int>(0);
  auto *system = &engine.getSystemManager().getSystem<GameUISystem>();
  CHECK(engine.ui().load(asset));
  Rml::ElementDocument *document = element(engine, "box")->GetOwnerDocument();
  engine.ui().text("word", "Said");
  engine.ui().setClass("one", "lit", true);
  engine.ui().style("two", "opacity", "0.5");
  engine.ui().show("other", false);
  engine.ui().attribute("one", "title", "T");
  CHECK(engine.ui().onClick("one", [clicks] { ++*clicks; }));

  // The style alone: the elements stay
  Rml::Element *box = element(engine, "box");
  steps.step(2, [asset] { write(sheetOf(asset), replaced(kSheet, "left: 100dp", "left: 10dp")); });
  const auto left = [game](const char *id) {
    return element(*game, id)->GetAbsoluteLeft() / game->uiContext()->GetDensityIndependentPixelRatio();
  };
  waitForLook(steps);
  steps.until([left] { return std::abs(left("box") - 10.0f) < 0.5f; }, "the new style", 200,
              [game, box, asset] {
                CHECK(element(*game, "box") == box);
                CHECK_EQ(element(*game, "word")->GetInnerRML(), std::string("Said"));
                write(asset, replaced(replaced(kPage, "<button id=\"one\">One</button>",
                                               "<p id=\"new\"/><button id=\"one\">1</button>"),
                                      "<body>", "<body class=\"night\">"));
              });
  waitForLook(steps);
  steps.until([game] { return element(*game, "new") != nullptr; }, "the new element", 200,
              [game, document, clicks] {
                CHECK(element(*game, "box")->GetOwnerDocument() == document);
                CHECK(document->IsClassSet("night"));
                CHECK_EQ(element(*game, "word")->GetInnerRML(), std::string("Said"));
                CHECK_EQ(element(*game, "one")->GetInnerRML(), std::string("1"));
                CHECK(element(*game, "one")->IsClassSet("lit"));
                CHECK_EQ(element(*game, "one")->GetAttribute<Rml::String>("title", ""), std::string("T"));
                CHECK_NEAR(element(*game, "two")->GetProperty("opacity")->Get<float>(), 0.5f, 1e-4f);
                CHECK(!element(*game, "other")->IsVisible());
                game->ui().click("#one");
                CHECK_EQ(*clicks, 1);
              });
  // Saved in the middle of being written: as it was
  steps.step(1, [asset] { write(asset, "<rml><body><div>"); });
  waitForLook(steps);
  steps.step(5, [game, asset] {
    CHECK(element(*game, "new") != nullptr);
    write(asset, kPage);
  });
  waitForLook(steps);
  steps.until([game] { return element(*game, "new") == nullptr; }, "the page again", 200,
              [game, asset, system] {
                CHECK_EQ(element(*game, "word")->GetInnerRML(), std::string("Said"));
                CHECK(game->ui().unload(asset)); // and no longer looked at
                write(asset, replaced(kPage, "Word", "Gone"));
                (void)system;
              });
  waitForLook(steps);
  steps.step(5, [game] { CHECK(element(*game, "box") == nullptr); });
}

// For a player, the files are read once
TEST_CASE(ui_documents_are_not_looked_at_for_players) {
  Engine *game = &engine;
  const std::string asset = page("ui_no_reload");
  Engine::setDeveloperTools(false);
  CHECK(engine.ui().load(asset));
  steps.step(2, [asset] { write(asset, replaced(kPage, "Word", "Other")); });
  waitForLook(steps);
  steps.step(5, [game] {
    Engine::setDeveloperTools(true);
    CHECK_EQ(element(*game, "word")->GetInnerRML(), std::string("Word"));
  });
}

// One sheet of two documents, and a document made with a template, whose frame a new body would take away
TEST_CASE(ui_documents_share_sheets_and_keep_their_template) {
  Engine *game = &engine;
  const std::string asset = page("ui_shared"), folder = asset.substr(0, asset.rfind('/'));
  const std::string second = "<rml><head><link type=\"text/rcss\" href=\"page.rcss\"/>"
                             "<link type=\"text/template\" href=\"frame.rml\"/></head>"
                             "<body template=\"frame\"><p id=\"inside\" class=\"block\">In</p></body></rml>";
  write(folder + "/frame.rml", "<template name=\"frame\" content=\"content\"><head></head><body>"
                               "<div id=\"frame\"/><div id=\"content\"/></body></template>");
  write(folder + "/second.rml", second);
  CHECK(engine.ui().load(asset));
  CHECK(engine.ui().load(folder + "/second.rml"));
  CHECK(element(engine, "frame") != nullptr);
  const auto left = [game](const char *id) {
    return element(*game, id)->GetAbsoluteLeft() / game->uiContext()->GetDensityIndependentPixelRatio();
  };
  steps.step(2, [asset] { write(sheetOf(asset), replaced(kSheet, "left: 100dp", "left: 10dp")); });
  waitForLook(steps);
  steps.until([left] { return std::abs(left("box") - 10.0f) < 0.5f && std::abs(left("inside") - 10.0f) < 0.5f; },
              "the new style in both", 200,
              [folder, second] { write(folder + "/second.rml", replaced(second, ">In<", ">New<")); });
  waitForLook(steps);
  steps.step(5, [game] {
    CHECK(element(*game, "frame") != nullptr);
    CHECK_EQ(element(*game, "inside")->GetInnerRML(), std::string("In"));
  });
}

// An open menu stays open, on the screen it was, and its new elements are of its data model
TEST_CASE(ui_menus_are_read_again_when_saved) {
  Engine *game = &engine;
  const std::string folder = testing::tempDir("ui_reload_menu");
  const std::string asset = folder + "/menu.rml";
  const auto text = [](const std::string &extra) {
    return "<rml><head><style>body { font-family: Inter; } div, button { display: block; }</style></head><body data-model=\"menu\">"
           "<div data-if=\"screen == 'main'\"><button id=\"go\" data-event-click=\"show('more')\">Go</button></div>"
           "<div data-if=\"screen == 'more'\"><p id=\"more\">{{ screen }}</p>" +
           extra + "</div></body></rml>";
  };
  write(asset, text(""));
  Menu *menu = &engine.ui().menu(asset);
  steps.step(2, [game] { game->ui().click("#go"); });
  steps.step(2, [game, asset, text] {
    CHECK(game->ui().isVisible("#more"));
    write(asset, text("<button id=\"home\" data-event-click=\"show('main')\">{{ labels.msaa }}</button>"));
  });
  waitForLook(steps);
  steps.until([game] { return element(*game, "home") != nullptr; }, "the new button", 200);
  steps.step(2, [game, menu] {
    CHECK(menu->isOpen());
    CHECK(game->ui().isVisible("#more") && !game->ui().isVisible("#go"));
    CHECK_EQ(element(*game, "more")->GetInnerRML(), std::string("more"));
    CHECK(!element(*game, "home")->GetInnerRML().empty());
    game->ui().click("#home");
  });
  steps.step(2, [game] { CHECK(game->ui().isVisible("#go")); });
}
