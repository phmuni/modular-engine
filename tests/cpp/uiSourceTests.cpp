// The text of the UI's documents as something to edit (systems/ui/uiSource.h, editor/uiDocument.h): where the elements
// and the rules are, and that an edit changes its own part of the text and nothing else.

#include "editor/uiDocument.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "systems/ui/uiPreview.h"
#include "systems/ui/uiSource.h"
#include "testing.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace {
using uiSource::Document;

const std::string kPage = R"rml(<rml>
<head>
	<link type="text/rcss" href="page.rcss"/>
	<style>
		div { display: block; } /* a <b> in a comment */
	</style>
</head>
<!-- <div> in a comment -->
<body data-model="menu">
	<div id="card" class="card wide">
		<span>Tom &amp; Jerry</span>
		<button data-event-click="show('options')" disabled>Go</button>
	</div>
	<img src='a.png' />
</body>
</rml>
)rml";

const std::string kSheet = R"css(/* The page */
body { font-size: 16dp; }

.card {
	width: 340dp;
	padding: 28dp 32dp;   /* room; for "all" */
}
button { color: #fff; }
button:hover, .key:hover { color: #f00 }
@media (max-width: 800px) {
	.card { width: 90%; }
}
@keyframes blink { from { opacity: 0; } to { opacity: 1; } }
#card { left: 4dp; }
)css";

std::string read(const std::string &asset) {
  std::ifstream in(std::filesystem::u8path(EngineConfig::resolveAsset(asset)), std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

void write(const std::string &asset, const std::string &text) {
  std::ofstream(std::filesystem::u8path(EngineConfig::resolveAsset(asset)), std::ios::binary) << text;
}

// `to` in place of `from`, which is in the text once
std::string with(std::string text, const std::string &from, const std::string &to) {
  const size_t at = text.find(from);
  CHECK(at != std::string::npos);
  return at == std::string::npos ? text : text.replace(at, from.size(), to);
}

// A page and its sheet in a folder of their own; the asset path of the page
std::string page(const char *name) {
  const std::string folder = testing::tempDir(name);
  write(folder + "/page.rml", kPage);
  write(folder + "/page.rcss", kSheet);
  return folder + "/page.rml";
}

int tagged(const UiDocument &document, const char *tag) { return document.rml().first(tag); }
} // namespace

TEST_CASE(ui_source_reads_where_the_elements_are) {
  (void)engine;
  const Document page(kPage);
  CHECK_EQ(page.error(), std::string());
  std::string tags;
  for (const uiSource::Element &element : page.elements())
    tags += element.tag + " ";
  CHECK_EQ(tags, std::string("rml head link style body div span button img "));
  const uiSource::Element &card = page[page.first("div")];
  CHECK_EQ(card.attribute("class"), std::string("card wide"));
  CHECK_EQ(card.children.size(), size_t(2));
  CHECK_EQ(page.content(page.first("span")), std::string("Tom & Jerry"));
  CHECK(page[page.first("button")].find("disabled") != nullptr);
  CHECK_EQ(page[page.first("img")].attribute("src"), std::string("a.png"));
  CHECK(page[page.first("img")].selfClosed);
  CHECK_EQ(page.descendants(page.first("body")), 4);

  CHECK_EQ(Document("<a>\n<b></a>").error(), std::string("line 2: </a> closes <b>"));
  CHECK_EQ(Document("<a>\n<b>").error(), std::string("line 2: <b> is never closed"));
  CHECK_EQ(Document("<a x=\"1></a>").error(), std::string("line 1: the value of x has no closing quote"));
  for (const char *broken : {"</a>", "<", "<a", "<a =\"1\"></a>", "<!-- ", "<style>a", "a < b", "<a/", "<a x="})
    CHECK(!Document(broken).error().empty());
}

TEST_CASE(ui_source_edits_only_what_they_are_about) {
  (void)engine;
  const Document page(kPage);
  const int card = page.first("div"), span = page.first("span"), button = page.first("button"), img = page.first("img");
  CHECK_EQ(page.withAttribute(card, "class", "card"), with(kPage, "card wide", "card"));
  CHECK_EQ(page.withAttribute(span, "title", "a \"b\" <c>"),
           with(kPage, "<span>", "<span title=\"a &quot;b&quot; &lt;c&gt;\">"));
  CHECK_EQ(page.withAttribute(img, "id", "x"), with(kPage, "'a.png' />", "'a.png' id=\"x\" />"));
  CHECK_EQ(page.withoutAttribute(button, "disabled"), with(kPage, " disabled", ""));
  CHECK_EQ(page.withoutAttribute(card, "id"), with(kPage, " id=\"card\"", ""));
  CHECK_EQ(page.withInner(img, "x"), with(kPage, "'a.png' />", "'a.png'>x</img>"));
  CHECK_EQ(page.without(span), with(kPage, "\t\t<span>Tom &amp; Jerry</span>\n", ""));

  size_t at = 0;
  const std::string row = "<div>\n\t<b/>\n</div>";
  const std::string added = page.with(card, 1, row, &at);
  CHECK_EQ(added, with(kPage, "\t\t<button", "\t\t<div>\n\t\t\t<b/>\n\t\t</div>\n\t\t<button"));
  CHECK_EQ(Document(added)[Document(added).openingAt(at)].tag, std::string("div"));
  CHECK_EQ(page.with(card, -1, "<b/>"), with(kPage, "Go</button>", "Go</button>\n\t\t<b/>"));
  CHECK_EQ(page.with(img, 0, "<b/>"), with(kPage, "'a.png' />", "'a.png'>\n\t\t<b/>\n\t</img>"));
  CHECK_EQ(Document("<a><b/><c/></a>").with(0, 1, "<d/>"), std::string("<a><b/><d/><c/></a>")); // all in a line

  // Moved: with its indentation made that of its new place
  CHECK_EQ(page.withMoved(button, page.first("body"), 0),
           with(with(kPage, "\t\t<button data-event-click=\"show('options')\" disabled>Go</button>\n", ""), "\t<div id",
                "\t<button data-event-click=\"show('options')\" disabled>Go</button>\n\t<div id"));
  CHECK_EQ(page.withMoved(card, span, 0), kPage); // into itself
  const Document list("<a>\n  <b/>\n  <c/>\n  <d/>\n</a>");
  CHECK_EQ(list.withMoved(1, 0, 2), std::string("<a>\n  <c/>\n  <b/>\n  <d/>\n</a>"));
  CHECK_EQ(list.withMoved(1, 0, 3), std::string("<a>\n  <c/>\n  <d/>\n  <b/>\n</a>"));
  CHECK_EQ(list.withMoved(3, 0, 0), std::string("<a>\n  <d/>\n  <b/>\n  <c/>\n</a>"));
  CHECK_EQ(list.withMoved(1, 0, 1), list.text()); // where it is
}

TEST_CASE(ui_source_reads_and_edits_rules) {
  (void)engine;
  const uiSource::Range all{0, kSheet.size()};
  const auto rules = uiSource::parseRules(kSheet, all);
  CHECK_EQ(rules.size(), size_t(6));
  if (rules.size() != 6)
    return;
  CHECK_EQ(rules[1].selector, std::string(".card"));
  CHECK_EQ(rules[1].find("padding")->value, std::string("28dp 32dp"));
  CHECK_EQ(rules[3].selector, std::string("button:hover, .key:hover"));
  CHECK_EQ(rules[4].media, std::string("(max-width: 800px)"));
  CHECK_EQ(rules[5].selector, std::string("#card")); // past the @keyframes

  using uiSource::withProperty;
  CHECK_EQ(withProperty(kSheet, rules[1].body, "width", "50%"), with(kSheet, "340dp", "50%"));
  CHECK_EQ(withProperty(kSheet, rules[1].body, "color", "red"),
           with(kSheet, "28dp 32dp;", "28dp 32dp;\n\tcolor: red;"));
  CHECK_EQ(withProperty(kSheet, rules[1].body, "width", ""), with(kSheet, "\twidth: 340dp;\n", ""));
  CHECK_EQ(withProperty(kSheet, rules[3].body, "opacity", "1"), with(kSheet, "#f00 }", "#f00; opacity: 1; }"));
  CHECK_EQ(withProperty(kSheet, rules[2].body, "color", ""), with(kSheet, "{ color: #fff; }", "{ }"));
  CHECK_EQ(withProperty(kSheet, rules[2].body, "left", ""), kSheet);

  // A style="" on its own
  const auto style = [](const std::string &text, const char *name, const char *value) {
    return withProperty(text, {0, text.size()}, name, value);
  };
  CHECK_EQ(style("", "left", "4dp"), std::string("left: 4dp;"));
  CHECK_EQ(style("left: 4dp", "top", "2dp"), std::string("left: 4dp; top: 2dp;"));
  CHECK_EQ(style("left: 4dp; top: 2dp;", "left", ""), std::string(" top: 2dp;"));
  CHECK_EQ(style("left: 4dp; left: 6dp;", "left", "8dp"), std::string("left: 4dp; left: 8dp;")); // the one that counts
  CHECK_EQ(style("left: 4dp; left: 6dp;", "left", ""), std::string());
  CHECK_EQ(style("decorator: image(\"a;b.png\"); top: 1dp", "top", "2dp"),
           std::string("decorator: image(\"a;b.png\"); top: 2dp"));

  const std::string added = uiSource::withRule(kSheet, all, ".new");
  CHECK_EQ(added, with(kSheet, "#card { left: 4dp; }", "#card { left: 4dp; }\n.new { }"));
  CHECK_EQ(uiSource::parseRules(added, {0, added.size()}).size(), size_t(7));

  std::vector<std::string> states;
  CHECK_EQ(uiSource::withoutStates(".a:hover > b:first-child:focus-visible", &states),
           std::string(".a > b:first-child"));
  CHECK_EQ(states.size(), size_t(2));
  CHECK_EQ(uiSource::withoutStates(":hover"), std::string("*"));
  CHECK_EQ(uiSource::splitSelectors("a, b:not(.c, .d) ,e").size(), size_t(3));
  CHECK(uiSource::specificity("#a") > uiSource::specificity(".a .b div"));
  CHECK(uiSource::specificity("div.a") > uiSource::specificity(".a"));

  // Texts cut anywhere are read without going past their end
  for (size_t size = 0; size < kSheet.size(); ++size) {
    const std::string cut = kSheet.substr(0, size);
    for (const uiSource::Rule &rule : uiSource::parseRules(cut, {0, cut.size()}))
      CHECK(rule.whole.end <= cut.size() && rule.body.end <= cut.size());
  }
  for (size_t size = 0; size + 8 < kPage.size(); ++size)
    CHECK(!Document(kPage.substr(0, size)).error().empty() || size < 5);
}

// What RmlUi reads, however unusual, and what makes it stop
TEST_CASE(ui_source_reads_what_the_game_reads) {
  (void)engine;
  const Document low("<?xml version=\"1.0\"?>\n<rml><body><p>{{ a < 3 ? '}}<b>' : 'ok' }} 1 &lt; 2</p></body></rml>");
  CHECK_EQ(low.error(), std::string());
  CHECK_EQ(low.count(), 3);
  CHECK_EQ(low.content(2), std::string("{{ a < 3 ? '}}<b>' : 'ok' }} 1 < 2"));
  CHECK(!Document("<p>{{ a </p>").error().empty());
  CHECK(!Document("<p>a }}</p>").error().empty());
  CHECK(!Document("<p>{{ a").error().empty());
  CHECK_EQ(Document("<p>{ a }</p>").error(), std::string());
  CHECK(Document("<link type=\"text/css\" href=\"a.rcss\"/>")[0].linksSheet());
  CHECK(!Document("<link type=\"text/template\" href=\"a.rml\"/>")[0].linksSheet());

  // A text is replaced within the spaces around it; with a comment inside it is not one
  const Document spaced("<p>\n\tOne\n</p><b><!-- x -->0</b><i/>");
  CHECK_EQ(spaced.withContent(0, "A & B"), std::string("<p>\n\tA &amp; B\n</p><b><!-- x -->0</b><i/>"));
  CHECK_EQ(spaced.withContent(2, "C"), std::string("<p>\n\tOne\n</p><b><!-- x -->0</b><i>C</i>"));
  CHECK(spaced.isText(0) && spaced.isText(2) && !spaced.isText(1));
}

TEST_CASE(ui_source_adds_lines_as_the_file_has_them) {
  (void)engine;
  const std::string page = "<body>\r\n\t<p/>\r\n</body>\r\n";
  CHECK_EQ(Document(page).with(0, -1, "<div>\n</div>"),
           std::string("<body>\r\n\t<p/>\r\n\t<div>\r\n\t</div>\r\n</body>\r\n"));
  const std::string sheet = "p {\r\n\tleft: 1dp; /* a */\r\n}\r\n";
  const std::string wider =
      uiSource::withProperty(sheet, uiSource::parseRules(sheet, {0, sheet.size()})[0].body, "top", "2dp");
  CHECK_EQ(wider, std::string("p {\r\n\tleft: 1dp;\r\n\ttop: 2dp; /* a */\r\n}\r\n"));
  CHECK_EQ(uiSource::withRule(sheet, {0, sheet.size()}, "b"), sheet.substr(0, sheet.size() - 2) + "\r\nb { }\r\n");
}

TEST_CASE(ui_source_values_stay_within_their_property) {
  (void)engine;
  const std::string body = "left: /* from */ 1dp /* why */; top: 2dp /* last */";
  CHECK_EQ(uiSource::withProperty(body, {0, body.size()}, "left", "5dp"),
           std::string("left: /* from */ 5dp /* why */; top: 2dp /* last */"));
  CHECK_EQ(uiSource::withProperty(body, {0, body.size()}, "top", "5dp"),
           std::string("left: /* from */ 1dp /* why */; top: 5dp /* last */"));
  for (const char *good : {"1dp", "image(\"a;b.png\" cover)", "'Open Sans'", ""})
    CHECK(uiSource::isValue(good));
  for (const char *bad : {"1dp; left: 0", "a /* b", "\"Open", "rgba(0, 0", "1dp }", "a { b"})
    CHECK(!uiSource::isValue(bad));
}

TEST_CASE(ui_document_edits_and_saves_its_files) {
  (void)engine;
  const std::string asset = page("ui_document");
  const std::string sheet = asset.substr(0, asset.size() - 3) + "rcss";
  UiDocument document;
  std::string error;
  CHECK(!document.open(asset + ".none", error));
  CHECK(document.open(asset, error));
  CHECK_EQ(document.sheets().size(), size_t(2));
  CHECK(document.missing().empty());
  CHECK(!document.dirty());

  document.select(tagged(document, "span"));
  const UiDocument::State before = document.state();
  CHECK(document.setContent(document.selected(), "1 < 2"));
  CHECK_EQ(document.texts().at(asset), with(kPage, "Tom &amp; Jerry", "1 &lt; 2"));
  CHECK(!document.setInner(document.selected(), "</span><span>")); // it would end there
  CHECK(!document.setInner(document.selected(), "<b>"));
  CHECK(!document.setAttribute(document.selected(), "a b", ""));
  CHECK(document.remove(document.selected()));
  CHECK_EQ(document.rml()[document.selected()].tag, std::string("div")); // its parent
  CHECK(!document.remove(document.body()));
  CHECK(!document.insert(tagged(document, "img"), 0, "<b/>")); // it holds none
  CHECK(!document.insert(tagged(document, "style"), 0, "<b/>"));
  document.restore(before);
  CHECK(!document.dirty());
  CHECK_EQ(document.rml()[document.selected()].tag, std::string("span"));

  // A copy has no id, which is of one element
  CHECK(document.duplicate(tagged(document, "div")));
  CHECK_EQ(document.rml()[document.selected()].attribute("class"), std::string("card wide"));
  CHECK(document.rml()[document.selected()].find("id") == nullptr);
  CHECK(document.wrap(tagged(document, "img"), "<div class=\"row\">", "</div>"));
  CHECK_EQ(document.rml()[document.selected()].attribute("class"), std::string("row"));
  CHECK_EQ(document.rml()[document.selected() + 1].tag, std::string("img"));
  document.restore(before);

  // What is hidden on the canvas follows its element
  document.setHidden(tagged(document, "img"), true);
  document.setHidden(tagged(document, "button"), true);
  CHECK(document.insert(document.body(), 0, "<p><b/></p>"));
  CHECK(document.hidden(tagged(document, "img")) && document.hidden(tagged(document, "button")));
  CHECK(document.move(tagged(document, "div"), document.body(), -1));
  CHECK(document.hidden(tagged(document, "img")) && document.hidden(tagged(document, "button")));
  CHECK(!document.move(tagged(document, "div"), tagged(document, "span"), 0));
  CHECK(document.remove(tagged(document, "div")));
  CHECK_EQ(document.state().hidden.size(), size_t(1));
  document.restore(before);

  // The sheet's own rule, and the file it is in
  const std::vector<UiDocument::Place> rules =
      document.rulesFor([](const std::string &selector) { return selector == ".card" || selector == "div"; }, "");
  CHECK_EQ(rules.size(), size_t(3)); // the one of the @media too
  const UiDocument::Place usual = document.usualPlace(rules);
  CHECK_EQ(document.rule(usual)->selector, std::string(".card"));
  CHECK(document.setProperty(tagged(document, "div"), usual, "width", "400dp"));
  CHECK(!document.setProperty(tagged(document, "div"), usual, "width", "1dp; } x {"));
  CHECK_EQ(document.dirtyFiles().size(), size_t(1));
  CHECK_EQ(document.dirtyFiles().front(), sheet);
  CHECK(document.setProperty(tagged(document, "div"), UiDocument::Place(), "top", "4dp"));
  CHECK_EQ(document.rml()[tagged(document, "div")].attribute("style"), std::string("top: 4dp;"));
  CHECK(document.winner(tagged(document, "div"), rules, "top")->own());
  CHECK(*document.winner(tagged(document, "div"), rules, "width") == usual);
  CHECK(!document.winner(tagged(document, "div"), rules, "bottom"));
  CHECK(document.save(error));
  CHECK(!document.dirty() && !document.changedOnDisk());
  CHECK_EQ(read(sheet), with(kSheet, "340dp", "400dp"));
  CHECK_EQ(read(asset), with(kPage, "class=\"card wide\"", "class=\"card wide\" style=\"top: 4dp;\""));
  CHECK(document.setProperty(tagged(document, "div"), UiDocument::Place(), "top", ""));
  CHECK_EQ(document.texts().at(asset), kPage); // no empty style="" left

  write(sheet, kSheet + "\n");
  std::filesystem::last_write_time(std::filesystem::u8path(EngineConfig::resolveAsset(sheet)),
                                   std::filesystem::file_time_type::clock::now() + std::chrono::seconds(5));
  CHECK(document.changedOnDisk());

  // A rule in a document with no sheet at all: the element selected is still the same
  write(asset, "<rml>\n<body>\n  <p/>\n</body>\n</rml>\n");
  CHECK(document.open(asset, error));
  document.select(tagged(document, "p"));
  CHECK(!document.addRule("p { }"));
  const auto place = document.addRule("p");
  CHECK(place.has_value());
  CHECK_EQ(document.rml()[document.selected()].tag, std::string("p"));
  CHECK(place && document.setProperty(document.selected(), *place, "color", "red"));
  CHECK_EQ(document.sheets().at(0).rules.at(0).find("color")->value, std::string("red"));

  // With neither a head nor a <rml> around it
  write(asset, "<body><p/></body>\n");
  CHECK(document.open(asset, error));
  document.select(tagged(document, "p"));
  CHECK(document.addRule("p").has_value());
  CHECK_EQ(document.rml()[document.selected()].tag, std::string("p"));
  CHECK_EQ(document.rml()[0].tag, std::string("rml"));

  write(asset, "<rml><head></head></rml>");
  CHECK(!document.open(asset, error));
  CHECK_EQ(document.rml()[document.selected()].tag, std::string("p")); // the one open stays
}

TEST_CASE(ui_preview_text_has_something_for_the_data) {
  (void)engine;
  const Document page(
      "<rml><head><title>{{ x }}</title></head><body data-model=\"m\">"
      "<p data-for=\"c : list\">{{ c.name }} {{a ? 'On' : 'Off'}}</p><b>{{ labels.msaa }}</b></body></rml>");
  const std::string text = UiPreview::prepared(
      page, [](const std::string &expression) { return expression == "labels.msaa" ? "MSAA <4x>" : ""; });
  const std::string line = "<p editor-element=\"4\" >name On</p>";
  CHECK_EQ(text, "<rml editor-element=\"0\"><head><title>{{ x }}</title></head><body editor-element=\"3\" >" + line +
                     line + line + "<b editor-element=\"5\">MSAA &lt;4x&gt;</b></body></rml>");
}
