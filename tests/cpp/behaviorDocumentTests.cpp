// The document of the editor's Behavior Tree window (editor/behaviorDocument.h)

#include "editor/behaviorDocument.h"
#include "foundation/jsonFile.h"
#include "host.h"
#include "testing.h"
#include <fstream>
#include <sstream>

namespace {
using Json = BehaviorDocument::Json;

// A tree in a few letters, "S(a b(c))": S is a sequence, the rest waits with that note; and back
Json fromText(const char *&text) {
  const std::string name(1, *text++);
  Json node = {{"type", *text == '(' ? "sequence" : "wait"}, {"note", name}};
  if (*text != '(')
    return node;
  ++text;
  node["children"] = Json::array();
  while (*text != ')') {
    if (*text == ' ')
      ++text;
    node["children"].push_back(fromText(text));
  }
  ++text;
  return node;
}
std::string toText(const Json &node) {
  std::string text = node.value("note", node.value("type", "?"));
  if (!node.contains("children"))
    return text;
  text += "(";
  for (size_t i = 0; i < node["children"].size(); ++i)
    text += (i ? " " : "") + toText(node["children"][i]);
  return text + ")";
}

BehaviorDocument opened(const char *tree) {
  const std::string path = testing::tempDir("behavior_document") + "/a.behavior.json";
  Json data = {{"format", "keep-behavior"}, {"root", fromText(tree)}};
  CHECK(JsonFile::writeText(path, data.dump()));
  BehaviorDocument document;
  std::string error;
  CHECK(document.open(path, error));
  return document;
}
std::string text(const BehaviorDocument &document) { return toText(document.json(0)); }
std::string selected(const BehaviorDocument &document) {
  return document.selected() < 0 ? "" : document.json(document.selected()).value("note", "?");
}
} // namespace

TEST_CASE(behavior_document_edits_the_tree) {
  BehaviorDocument document = opened("S(a T(b c) d)");
  CHECK_EQ(document.nodes().size(), size_t(6));
  CHECK_EQ(document.nodes()[3].parent, 2);
  CHECK(!document.dirty());

  CHECK(document.add(2, 1, "face"));
  CHECK_EQ(text(document), std::string("S(a T(b face c) d)"));
  CHECK_EQ(document.selected(), 4);
  CHECK(document.setField(4, "note", "f"));
  CHECK_EQ(document.selected(), 4);
  CHECK(document.duplicate(2));
  CHECK_EQ(text(document), std::string("S(a T(b f c) T(b f c) d)"));
  CHECK_EQ(document.selected(), 6);
  CHECK(document.remove(6));
  CHECK_EQ(selected(document), std::string("d")); // its neighbour
  CHECK(!document.remove(0));
  CHECK(!document.duplicate(0));
  CHECK(!document.add(1, -1, "wait")); // a wait holds nothing

  CHECK(document.wrap(1, "cooldown"));
  CHECK_EQ(text(document), std::string("S(cooldown(a) T(b f c) d)"));
  CHECK_EQ(document.selected(), 1);
  CHECK(!document.canHold(1)); // one child
  CHECK(document.unwrap(1));
  CHECK_EQ(text(document), std::string("S(a T(b f c) d)"));
  CHECK(document.unwrap(2));
  CHECK_EQ(text(document), std::string("S(a b f c d)"));
  CHECK(!document.canUnwrap(0)); // the root has room for one in its place
  CHECK(document.dirty());
}

TEST_CASE(behavior_document_moves_any_node_anywhere) {
  const char *tree = "S(a T(b U(c d) e) V(f) g)";
  const BehaviorDocument start = opened(tree);
  const int count = static_cast<int>(start.nodes().size());
  int moves = 0;
  for (int node = 0; node < count; ++node) {
    for (int parent = 0; parent < count; ++parent) {
      const int room = static_cast<int>(start.nodes()[static_cast<size_t>(parent)].children.size());
      for (int index = 0; index <= room; ++index) {
        BehaviorDocument document = start;
        const std::string name = start.json(node).value("note", "");
        const std::string moved = toText(start.json(node));
        const bool allowed = node != 0 && start.canHold(parent) && !start.isUnder(parent, node);
        const bool done = document.move(node, parent, index);
        CHECK(!done || allowed);
        if (!done) {
          CHECK_EQ(text(document), std::string(tree));
          continue;
        }
        ++moves;
        // The same nodes, the one that moved whole and selected, at the place asked for
        CHECK_EQ(selected(document), name);
        CHECK_EQ(toText(document.json(document.selected())), moved);
        const BehaviorDocument::Node &now = document.nodes()[static_cast<size_t>(document.selected())];
        const std::string into = start.json(parent).value("note", "");
        CHECK_EQ(document.json(now.parent).value("note", ""), into);
        const bool before = start.nodes()[static_cast<size_t>(node)].parent == parent &&
                            start.nodes()[static_cast<size_t>(node)].index < index;
        CHECK_EQ(now.index, before ? index - 1 : index);
        std::string all = document.data().dump();
        CHECK(all.find("null") == std::string::npos && all.find("\\n") == std::string::npos);
        CHECK_EQ(document.nodes().size(), start.nodes().size());
      }
    }
  }
  CHECK(moves > 50);
}

TEST_CASE(behavior_document_fields_and_types) {
  BehaviorDocument document = opened("S(a b)");
  CHECK_EQ(document.field(1, "seconds").get<float>(), 1.0f); // what it begins with
  CHECK(document.setField(1, "seconds", 3));
  CHECK_EQ(document.json(1)["seconds"].get<int>(), 3);
  CHECK(document.setField(1, "seconds", 1));
  CHECK(!document.json(1).contains("seconds")); // left out of the file again
  CHECK(!document.setField(1, "seconds", 1));
  CHECK(document.setField(0, "recheck", false));
  CHECK_EQ(document.json(0).back().is_array(), true); // the children stay last

  CHECK(document.changeType(0, "selector")); // `recheck` is a field of both
  CHECK_EQ(document.field(0, "recheck").get<bool>(), false);
  CHECK(!document.changeType(0, "invert")); // two children
  CHECK(document.changeType(1, "move"));
  CHECK(document.problems().empty());
  CHECK(document.setField(1, "target", ""));
  CHECK_EQ(document.problems().size(), size_t(1));
  CHECK_EQ(document.problems()[0].node, 1);

  CHECK(document.setField(1, "target", "player"));
  CHECK(document.setValue("reach", 2));
  CHECK_EQ(document.data()["values"]["reach"].get<int>(), 2);
  CHECK(!document.setValue("reach", 2));
  CHECK_EQ(document.state().data.back().is_object(), true);
  CHECK(document.setValue("reach", nullptr));
  CHECK(!document.data().contains("values"));

  const BehaviorDocument::State state = document.state();
  CHECK(document.remove(2) && document.remove(1));
  CHECK_EQ(document.problems().size(), size_t(1)); // no children left
  document.restore(state);
  CHECK_EQ(document.nodes().size(), size_t(3));
}

TEST_CASE(behavior_document_saves_what_it_opened) {
  BehaviorDocument document = opened("S(a b)");
  const std::string path = document.asset();
  std::string error;
  CHECK(document.setField(1, "seconds", 2.5));
  CHECK(document.save(error));
  CHECK(!document.dirty());
  CHECK(!document.changedOnDisk());
  BehaviorDocument again;
  CHECK(again.open(path, error));
  CHECK(again.data() == document.data());
  std::ifstream in(path);
  std::stringstream written;
  written << in.rdbuf();
  CHECK(written.str().find("\"format\"") < written.str().find("\"root\"")); // in the order of the file

  for (const char *bad : {"", "{", "[]", "{\"format\": \"keep-behavior\"}",
                          "{\"format\": \"keep-behavior\", \"root\": {\"type\": \"selector\", \"children\": [7]}}"}) {
    CHECK(JsonFile::writeText(path, bad));
    CHECK(!again.open(path, error));
    CHECK(!error.empty());
    CHECK(again.data() == document.data()); // the one open stays
  }
}
