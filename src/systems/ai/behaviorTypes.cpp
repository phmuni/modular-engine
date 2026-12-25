// The nodes of behavior trees, their fields, and what is wrong with a file (see behaviorTree.h)

#include "systems/ai/behaviorTree.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

using json = nlohmann::json;
using Kind = BehaviorField::Kind;
using Type = BehaviorNodeType;
using Category = BehaviorCategory;

namespace {

BehaviorField target(const char *tip) { return {"target", "Target", Kind::Target, "player", tip, true, {}}; }

const char *const kTargetTip = "A tag (the nearest entity that has it), an entity's name, or $name for one in memory";

const BehaviorField kFinish = {"finish",
                               "Finish once begun",
                               Kind::Flag,
                               false,
                               "Nothing more important interrupts it: a strike already swung",
                               false,
                               {}};

std::vector<BehaviorType> makeTypes() {
  const BehaviorField recheckSelector = {
      "recheck",
      "Keep checking the ones before",
      Kind::Flag,
      true,
      "While a child runs, the ones before it that begin with a check take over as soon as they can begin",
      false,
      {}};
  const BehaviorField recheckSequence = {
      "recheck",
      "Keep checking",
      Kind::Flag,
      true,
      "The checks before the child that runs must go on passing, or it is interrupted and the sequence fails",
      false,
      {}};
  return {
      {Type::Selector,
       "selector",
       "Selector",
       Category::Flow,
       1,
       -1,
       "Tries its children in order until one works: the most important first.",
       {recheckSelector}},
      {Type::Sequence,
       "sequence",
       "Sequence",
       Category::Flow,
       1,
       -1,
       "Does its children in order, as long as each one works.",
       {recheckSequence}},
      {Type::Parallel,
       "parallel",
       "Parallel",
       Category::Flow,
       1,
       -1,
       "Does its children at the same time. Checks among them must go on passing; it fails as soon as one child fails.",
       {{"until",
         "Until",
         Kind::Choice,
         "all",
         "It ends when all of the children did, or any of them",
         false,
         {"all", "any"}}}},
      {Type::Random,
       "random",
       "Random",
       Category::Flow,
       1,
       -1,
       "Does one of its children, by chance (each has a weight), and another if that one fails.",
       {}},

      {Type::Invert,
       "invert",
       "Not",
       Category::Modifier,
       1,
       1,
       "Works when its child fails, and fails when it works.",
       {}},
      {Type::Succeed,
       "succeed",
       "Always Works",
       Category::Modifier,
       1,
       1,
       "Works whatever its child does: for what is optional in a sequence.",
       {}},
      {Type::Repeat,
       "repeat",
       "Repeat",
       Category::Modifier,
       1,
       1,
       "Does its child again and again, until it fails.",
       {{"times", "Times", Kind::Number, 0, "0: for ever", false, {}}}},
      {Type::Cooldown,
       "cooldown",
       "Cooldown",
       Category::Modifier,
       1,
       1,
       "After its child ends, it cannot begin again for a while.",
       {{"seconds", "Seconds", Kind::Number, 2, "Counted from when the child ended", false, {}}}},
      {Type::Limit,
       "limit",
       "Time Limit",
       Category::Modifier,
       1,
       1,
       "Interrupts its child, and fails, when it takes too long.",
       {{"seconds", "Seconds", Kind::Number, 5, "The longest the child may take", false, {}}}},
      {Type::Chance,
       "chance",
       "Chance",
       Category::Modifier,
       1,
       1,
       "Does its child only some of the times.",
       {{"percent", "Percent", Kind::Number, 50, "How often: 100 is every time", false, {}}}},

      {Type::See,
       "see",
       "Sees",
       Category::Check,
       0,
       0,
       "Whether the target is in range, in its field of view and not behind a wall.",
       {target(kTargetTip),
        {"range", "Range", Kind::Number, 12, "How far it sees", false, {}},
        {"angle", "Angle", Kind::Number, 110, "The width of its field of view, in degrees", false, {}},
        {"eye", "Eye height", Kind::Number, 0.6, "Above the entity's position", false, {}},
        {"remember", "Remember (s)", Kind::Number, 0, "It goes on passing this long after losing sight", false, {}},
        {"store", "Store place in", Kind::Text, "", "A memory that gets where the target was last seen", false, {}}}},
      {Type::Near,
       "near",
       "Is Near",
       Category::Check,
       0,
       0,
       "How far the target is.",
       {target(kTargetTip),
        {"when", "When", Kind::Choice, "closer", "", false, {"closer", "farther"}},
        {"distance", "Than", Kind::Number, 2, "The distance between the two positions", false, {}}}},
      {Type::Check,
       "check",
       "Memory Is",
       Category::Check,
       0,
       0,
       "Compares something in the entity's memory.",
       {{"key", "Memory", Kind::Text, "", "Its name, without the $", true, {}},
        {"is",
         "Is",
         Kind::Choice,
         "set",
         "`set`: it has a value, other than false",
         false,
         {"set", "unset", "equal", "different", "less", "greater"}},
        {"value", "Value", Kind::Value, nullptr, "What it is compared with", false, {}}}},
      {Type::Condition,
       "condition",
       "Condition",
       Category::Check,
       0,
       0,
       "Asks the game: a function of the entity's script that returns true or false.",
       {{"name", "Function", Kind::Text, "", "In the script: function behavior.name(self, with)", true, {}},
        {"with", "With", Kind::Text, "", "A text the function is given", false, {}}}},

      {Type::Action,
       "action",
       "Action",
       Category::Action,
       0,
       0,
       "Runs a function of the entity's script, which may wait(). It fails if the function returns false.",
       {{"name", "Function", Kind::Text, "", "In the script: function behavior.name(self, with)", true, {}},
        {"with", "With", Kind::Text, "", "A text the function is given", false, {}},
        kFinish}},
      {Type::Wait,
       "wait",
       "Wait",
       Category::Action,
       0,
       0,
       "Does nothing for a while.",
       {{"seconds", "Seconds", Kind::Number, 1, "", false, {}},
        {"upTo", "Up to", Kind::Number, 0, "More than Seconds: a time between the two, by chance", false, {}}}},
      {Type::Move,
       "move",
       "Move To",
       Category::Action,
       0,
       0,
       "Walks to the target over the navigation map, following it if it moves. Fails when there is no way there.",
       {target("A tag (the nearest entity that has it), an entity's name, or $name for an entity or a place in memory"),
        {"speed", "Speed", Kind::Number, 0, "0: the NavAgent's own", false, {}},
        {"within", "Within", Kind::Number, 1.5, "It is there at this distance", false, {}},
        {"nearest",
         "As near as it can",
         Kind::Flag,
         false,
         "When there is no way there it goes as near as it can and waits for one, instead of failing",
         false,
         {}}}},
      {Type::Patrol,
       "patrol",
       "Patrol",
       Category::Action,
       0,
       0,
       "Walks to the next of its points, and ends there: each time it runs goes to another.",
       {{"points", "Points", Kind::Text, "", "Names of entities, with commas between them", true, {}},
        {"speed", "Speed", Kind::Number, 0, "0: the NavAgent's own", false, {}},
        {"random", "In any order", Kind::Flag, false, "", false, {}}}},
      {Type::Face,
       "face",
       "Face",
       Category::Action,
       0,
       0,
       "Turns to the target.",
       {target(kTargetTip),
        {"speed", "Speed", Kind::Number, 360, "Degrees per second", false, {}},
        {"angle", "Within", Kind::Number, 10, "It faces the target when these degrees are left", false, {}}}},
      {Type::Trigger,
       "trigger",
       "Animation Trigger",
       Category::Action,
       0,
       0,
       "Fires a trigger of the state machine of the entity, or of its model.",
       {{"name", "Trigger", Kind::Text, "", "A parameter of the Animator file", true, {}},
        {"wait", "Wait until it ends", Kind::Flag, true, "Until the state it goes to is left", false, {}},
        {"layer", "Layer", Kind::Text, "base", "The layer whose state it waits for", false, {}},
        kFinish}},
      {Type::Set,
       "set",
       "Set Memory",
       Category::Action,
       0,
       0,
       "Gives something in the entity's memory a value.",
       {{"key", "Memory", Kind::Text, "", "Its name, without the $", true, {}},
        {"value", "Value", Kind::Value, nullptr, "Nothing: forgets it", false, {}}}},
      {Type::Tree,
       "tree",
       "Run Tree",
       Category::Action,
       0,
       0,
       "Runs another behavior tree as part of this one.",
       {{"file", "File", Kind::File, "", "Relative to the assets folder", true, {}}}},
  };
}

bool isReference(const json &value) {
  return value.is_string() && value.get_ref<const std::string &>().size() > 1 &&
         value.get_ref<const std::string &>()[0] == '$';
}

std::string shortNumber(const json &value) {
  if (!value.is_number())
    return value.is_string() ? value.get<std::string>() : "?";
  char text[32];
  std::snprintf(text, sizeof(text), "%g", value.get<double>());
  return text;
}

std::string shortValue(const json &value) {
  if (value.is_string())
    return value.get<std::string>();
  return value.is_number() ? shortNumber(value) : value.is_null() ? "nothing" : value.dump();
}

void checkField(const BehaviorField &field, const json &value, int number, std::vector<BehaviorProblem> &problems) {
  const std::string label = std::string("\"") + field.name + "\"";
  auto problem = [&](const std::string &text) { problems.push_back({number, text}); };
  const bool empty = value.is_string() && value.get_ref<const std::string &>().empty();
  if (field.required && empty) {
    problem(label + " is empty");
    return;
  }
  switch (field.kind) {
  case Kind::Number:
    if (value.is_number() ? !std::isfinite(value.get<float>()) || value.get<float>() < 0.0f : !isReference(value))
      problem(label + " must be a number, 0 or more, or a $name");
    break;
  case Kind::Text:
  case Kind::Target:
  case Kind::File:
    if (!value.is_string())
      problem(label + " must be a text");
    break;
  case Kind::Flag:
    if (!value.is_boolean())
      problem(label + " must be true or false");
    break;
  case Kind::Choice:
    if (!value.is_string() || std::none_of(field.choices.begin(), field.choices.end(),
                                           [&](const char *choice) { return value == json(choice); }))
      problem(label + " has a value it does not know");
    break;
  case Kind::Value:
    if (!value.is_null() && std::holds_alternative<std::monostate>(behaviorValue(value)))
      problem(label + " must be true, false, a number, a text or three numbers");
    break;
  }
}

void checkNode(const json &node, int depth, int &next, std::vector<BehaviorProblem> &problems) {
  const int number = next++;
  auto problem = [&](const std::string &text) { problems.push_back({number, text}); };
  if (depth > BehaviorTree::kMaxDepth || next > BehaviorTree::kMaxNodes) {
    if (problems.empty() || problems.back().text != "the tree is too big")
      problem("the tree is too big");
    return;
  }
  if (!node.is_object()) {
    problem("a node must be an object");
    return;
  }
  const auto id = node.find("type");
  const BehaviorType *type = id != node.end() && id->is_string() ? findBehaviorType(id->get<std::string>()) : nullptr;
  const auto children = node.find("children");
  const bool hasList = children != node.end() && children->is_array();
  const int count = hasList ? static_cast<int>(children->size()) : 0;
  if (!type) {
    problem(id != node.end() && id->is_string() ? "there is no node of type \"" + id->get<std::string>() + "\""
                                                : "it has no type");
  } else {
    for (const BehaviorField &field : type->fields) {
      const auto value = node.find(field.name);
      checkField(field, value != node.end() ? *value : field.initial, number, problems);
    }
    if (count < type->minChildren)
      problem("it needs a child");
    if (type->maxChildren >= 0 && count > type->maxChildren)
      problem(type->maxChildren == 0 ? "it cannot have children" : "it can only have one child");
  }
  if (children != node.end() && !children->is_array())
    problem("\"children\" must be a list");
  const auto weight = node.find("weight");
  if (weight != node.end() &&
      (!weight->is_number() || !std::isfinite(weight->get<float>()) || weight->get<float>() < 0.0f))
    problem("\"weight\" must be a number, 0 or more");
  if (hasList)
    for (const json &child : *children)
      checkNode(child, depth + 1, next, problems);
}

struct Builder {
  BehaviorTree &tree;
  const BehaviorTree::Loader &load;
  std::string &error;
  std::vector<std::string> open; // the files being read, to notice one that runs itself

  bool addFile(const std::string &path, const json &data, int depth, int &root) {
    if (std::find(open.begin(), open.end(), path) != open.end()) {
      error = path + ": it runs itself, through its \"tree\" nodes";
      return false;
    }
    auto known = std::find(tree.files.begin(), tree.files.end(), path);
    const int file = static_cast<int>(known - tree.files.begin());
    if (known == tree.files.end())
      tree.files.push_back(path);
    const std::vector<BehaviorProblem> problems = BehaviorTree::check(data);
    if (!problems.empty()) {
      const BehaviorProblem &first = problems.front();
      error = path + ": " + (first.node < 0 ? "" : "node " + std::to_string(first.node + 1) + ": ") + first.text;
      return false;
    }
    if (data.contains("values"))
      for (const auto &[name, value] : data["values"].items())
        tree.values.emplace(name, behaviorValue(value)); // the outer file's stay
    open.push_back(path);
    int number = 0;
    const bool added = addNode(data["root"], file, depth, number, root);
    open.pop_back();
    return added;
  }

  bool addNode(const json &data, int file, int depth, int &number, int &index) {
    index = static_cast<int>(tree.nodes.size());
    if (depth > BehaviorTree::kMaxDepth || index >= BehaviorTree::kMaxNodes) {
      error = tree.files[file] + ": the tree is too big";
      return false;
    }
    BehaviorNode node;
    node.type = findBehaviorType(data["type"].get<std::string>());
    for (const BehaviorField &field : node.type->fields)
      node.values.push_back(data.contains(field.name) ? data[field.name] : field.initial);
    node.weight = data.value("weight", 1.0f);
    node.file = file;
    node.number = number++;
    tree.nodes.push_back(node);
    if (node.type->type == Type::Tree) {
      const std::string path = node.value("file").get<std::string>();
      std::string reason;
      const json *other = load ? load(path, reason) : nullptr;
      if (!other) {
        error = path + ": " + (reason.empty() ? "it could not be read" : reason);
        if (std::find(tree.files.begin(), tree.files.end(), path) == tree.files.end())
          tree.files.push_back(path); // so the tree is read again when the file is there
        return false;
      }
      int child = 0;
      if (!addFile(path, *other, depth + 1, child))
        return false;
      tree.nodes[index].children.push_back(child);
    } else if (data.contains("children")) {
      for (const json &entry : data["children"]) {
        int child = 0;
        if (!addNode(entry, file, depth + 1, number, child))
          return false;
        tree.nodes[index].children.push_back(child);
      }
    }
    describe(tree.nodes[index]);
    return true;
  }

  // `instant` and `gated`, from the children, which are there already
  void describe(BehaviorNode &node) {
    auto all = [&](auto &&test) {
      return std::all_of(node.children.begin(), node.children.end(),
                         [&](int child) { return test(tree.nodes[child]); });
    };
    const auto instant = [](const BehaviorNode &child) { return child.instant; };
    const auto gated = [](const BehaviorNode &child) { return child.gated; };
    switch (node.type->type) {
    case Type::Selector:
      node.instant = all(instant);
      node.gated = all(gated);
      break;
    case Type::Sequence:
      node.instant = all(instant);
      node.gated = tree.nodes[node.children.front()].gated;
      break;
    case Type::Parallel:
      node.instant = all(instant);
      node.gated =
          std::any_of(node.children.begin(), node.children.end(), [&](int child) { return tree.nodes[child].instant; });
      break;
    case Type::Random:
      node.gated = all(gated);
      break;
    case Type::Invert:
    case Type::Succeed:
    case Type::Tree:
      node.instant = all(instant);
      node.gated = all(gated);
      break;
    case Type::Repeat:
    case Type::Limit:
      node.gated = all(gated);
      break;
    case Type::Cooldown: // whether its time is over is a check too
      node.gated = true;
      break;
    default:
      node.instant = node.gated = node.type->category == Category::Check;
      break;
    }
  }
};

} // namespace

BehaviorValue behaviorValue(const json &value) {
  if (value.is_boolean())
    return value.get<bool>();
  if (value.is_number())
    return value.get<float>();
  if (value.is_string())
    return value.get<std::string>();
  if (value.is_array() && value.size() == 3 &&
      std::all_of(value.begin(), value.end(), [](const json &part) { return part.is_number(); }))
    return glm::vec3(value[0].get<float>(), value[1].get<float>(), value[2].get<float>());
  return {};
}

std::string describeBehaviorValue(const BehaviorValue &value) {
  char text[96];
  if (const bool *flag = std::get_if<bool>(&value))
    return *flag ? "true" : "false";
  if (const float *number = std::get_if<float>(&value)) {
    std::snprintf(text, sizeof(text), "%g", *number);
    return text;
  }
  if (const std::string *words = std::get_if<std::string>(&value))
    return *words;
  if (const glm::vec3 *point = std::get_if<glm::vec3>(&value)) {
    std::snprintf(text, sizeof(text), "%.2f, %.2f, %.2f", point->x, point->y, point->z);
    return text;
  }
  if (const BehaviorEntity *entity = std::get_if<BehaviorEntity>(&value))
    return "entity " + std::to_string(entity->id);
  return "nothing";
}

const std::vector<BehaviorType> &behaviorTypes() {
  static const std::vector<BehaviorType> types = makeTypes();
  return types;
}

const BehaviorType *findBehaviorType(const std::string &id) {
  for (const BehaviorType &type : behaviorTypes())
    if (id == type.id)
      return &type;
  return nullptr;
}

std::string describeBehaviorNode(const json &node) {
  const BehaviorType *type =
      node.is_object() && node.contains("type") && node["type"].is_string() ? findBehaviorType(node["type"]) : nullptr;
  if (!type)
    return "";
  auto field = [&](const char *name) -> json {
    if (node.contains(name))
      return node[name];
    for (const BehaviorField &entry : type->fields)
      if (std::string(entry.name) == name)
        return entry.initial;
    return nullptr;
  };
  auto words = [&](const char *name) { return shortValue(field(name)); };
  auto speed = [&]() { return field("speed") == json(0) ? std::string() : ", speed " + shortNumber(field("speed")); };
  switch (type->type) {
  case Type::Parallel:
    return "until " + words("until") + (field("until") == json("any") ? " ends" : " end");
  case Type::Repeat:
    return field("times") == json(0) ? "for ever" : words("times") + " times";
  case Type::Cooldown:
  case Type::Limit:
    return words("seconds") + " s";
  case Type::Chance:
    return words("percent") + "%";
  case Type::See:
    return words("target") + ", within " + words("range");
  case Type::Near:
    return words("target") + (field("when") == json("farther") ? ", farther than " : ", closer than ") +
           words("distance");
  case Type::Check: {
    const std::string is = words("is");
    if (is == "set" || is == "unset")
      return words("key") + (is == "set" ? " is set" : " is not set");
    return words("key") +
           (is == "equal"       ? " = "
            : is == "different" ? " is not "
            : is == "less"      ? " < "
                                : " > ") +
           words("value");
  }
  case Type::Condition:
  case Type::Action:
    return words("name") + (words("with").empty() ? "" : " (" + words("with") + ")");
  case Type::Wait: {
    const json least = field("seconds"), most = field("upTo");
    const bool range = most.is_string() || (most.is_number() && least.is_number() && most > least);
    return words("seconds") + (range ? " to " + words("upTo") : "") + " s";
  }
  case Type::Move:
    return words("target") + ", within " + words("within") + speed();
  case Type::Patrol:
    return words("points") + speed();
  case Type::Face:
    return words("target");
  case Type::Trigger:
    return words("name");
  case Type::Set:
    return field("value").is_null() ? "forget " + words("key") : words("key") + " = " + words("value");
  case Type::Tree:
    return words("file");
  default:
    return "";
  }
}

const json &BehaviorNode::value(const char *field) const {
  static const json none;
  for (size_t i = 0; i < values.size(); ++i)
    if (std::string_view(type->fields[i].name) == field)
      return values[i];
  return none;
}

std::vector<BehaviorProblem> BehaviorTree::check(const json &data) {
  std::vector<BehaviorProblem> problems;
  if (!data.is_object() || !data.contains("format") || data["format"] != json("keep-behavior"))
    problems.push_back({-1, "it is not a behavior tree (\"format\": \"keep-behavior\")"});
  else if (!data.contains("root"))
    problems.push_back({-1, "it has no root"});
  if (problems.empty() && data.contains("values")) {
    if (!data["values"].is_object())
      problems.push_back({-1, "\"values\" must be an object"});
    else
      for (const auto &[name, value] : data["values"].items())
        if (std::holds_alternative<std::monostate>(behaviorValue(value)))
          problems.push_back({-1, "the value \"" + name + "\" must be true, false, a number, a text or three numbers"});
  }
  if (data.is_object() && data.contains("root") && data.contains("format") && data["format"] == json("keep-behavior")) {
    int next = 0;
    checkNode(data["root"], 0, next, problems);
  }
  return problems;
}

bool BehaviorTree::parse(const std::string &path, const json &data, const Loader &load, BehaviorTree &tree,
                         std::string &error) {
  tree = BehaviorTree();
  Builder builder{tree, load, error, {}};
  int root = 0;
  if (builder.addFile(path, data, 0, root))
    return true;
  tree.nodes.clear();
  return false;
}

std::vector<std::pair<std::string, BehaviorValue>> BehaviorTree::references() const {
  std::vector<std::pair<std::string, BehaviorValue>> found;
  for (const BehaviorNode &node : nodes) {
    for (size_t i = 0; i < node.values.size(); ++i) {
      const BehaviorField &field = node.type->fields[i];
      const bool names = std::string_view(field.name) == "key" || std::string_view(field.name) == "store";
      if (names || !isReference(node.values[i])) // a `set` writes the memory: it is not the entity's to give
        continue;
      const std::string name = node.values[i].get<std::string>().substr(1);
      if (std::none_of(found.begin(), found.end(), [&](const auto &entry) { return entry.first == name; })) {
        const auto own = values.find(name);
        found.emplace_back(name, own != values.end()          ? own->second
                                 : field.kind == Kind::Number ? behaviorValue(field.initial)
                                                              : BehaviorValue(std::string()));
      }
    }
  }
  return found;
}

bool BehaviorTree::sameShape(const BehaviorTree &other) const {
  return files == other.files && std::equal(nodes.begin(), nodes.end(), other.nodes.begin(), other.nodes.end(),
                                            [](const BehaviorNode &a, const BehaviorNode &b) {
                                              return a.type == b.type && a.children == b.children && a.file == b.file;
                                            });
}
