#include "editor/uiDocument.h"

#include "foundation/config.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <utility>

namespace fs = std::filesystem;

namespace {
fs::path pathOf(const std::string &asset) { return fs::u8path(EngineConfig::resolveAsset(asset)); }

std::optional<std::string> readText(const std::string &asset) {
  std::ifstream in(pathOf(asset), std::ios::binary);
  if (!in)
    return std::nullopt;
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

long long timeOf(const std::string &asset) {
  std::error_code error;
  const auto time = fs::last_write_time(pathOf(asset), error);
  return error ? 0 : static_cast<long long>(time.time_since_epoch().count());
}

bool writeText(const std::string &asset, const std::string &text) {
  const fs::path path = pathOf(asset), temporary = fs::u8path(path.u8string() + ".tmp");
  {
    std::ofstream out(temporary, std::ios::binary);
    out << text;
    out.close(); // what is still in memory may not fit on the disk
    if (!out) {
      std::error_code ignored;
      fs::remove(temporary, ignored);
      return false;
    }
  }
  std::error_code error;
  fs::rename(temporary, path, error);
  if (error)
    fs::remove(temporary, error);
  return !error;
}

// What a data-if says of a menu's screen: "screen == 'options'"
std::string screenNamed(const std::string &condition) {
  const size_t word = condition.find("screen");
  const size_t equals = word == std::string::npos ? word : condition.find("==", word);
  const size_t open = equals == std::string::npos ? equals : condition.find('\'', equals);
  const size_t close = open == std::string::npos ? open : condition.find('\'', open + 1);
  return close == std::string::npos ? std::string() : condition.substr(open + 1, close - open - 1);
}
} // namespace

// --- The files ------------------------------------------------------------------------------------------------------

bool UiDocument::open(const std::string &asset, std::string &error) {
  const std::optional<std::string> text = readText(asset);
  if (!text) {
    error = "Cannot open " + asset;
    return false;
  }
  UiDocument opened;
  opened.m_asset = asset;
  opened.m_rml = uiSource::Document(*text);
  if (opened.m_rml.error().empty() && opened.body() < 0) {
    error = asset + " has no <body>";
    return false;
  }
  if (!opened.m_rml.error().empty()) {
    error = asset + ", " + opened.m_rml.error();
    return false;
  }
  opened.m_state.texts[asset] = *text;
  opened.m_files[asset] = {*text, timeOf(asset)};
  opened.readLinked();
  opened.parseSheets();
  opened.m_revision = m_revision + 1;
  *this = std::move(opened);
  return true;
}

// The sheets of the <link>s not read yet; true if there were any
bool UiDocument::readLinked() {
  bool any = false;
  m_missing.clear();
  for (const uiSource::Element &element : m_rml.elements()) {
    if (!element.linksSheet())
      continue;
    const std::string file = (fs::u8path(m_asset).parent_path() / fs::u8path(element.attribute("href")))
                                 .lexically_normal()
                                 .generic_u8string();
    if (m_state.texts.count(file))
      continue;
    if (const std::optional<std::string> text = readText(file)) {
      m_state.texts[file] = *text;
      m_files[file] = {*text, timeOf(file)};
      any = true;
    } else {
      m_missing.push_back(file);
    }
  }
  return any;
}

void UiDocument::parseSheets() {
  m_sheets.clear();
  for (const uiSource::Element &element : m_rml.elements()) {
    Sheet sheet;
    if (element.tag == "style") {
      sheet.file = m_asset;
      sheet.range = element.inner;
    } else if (element.linksSheet()) {
      sheet.file = (fs::u8path(m_asset).parent_path() / fs::u8path(element.attribute("href")))
                       .lexically_normal()
                       .generic_u8string();
      const auto text = m_state.texts.find(sheet.file);
      if (text == m_state.texts.end())
        continue;
      sheet.range = {0, text->second.size()};
    } else {
      continue;
    }
    sheet.rules = uiSource::parseRules(m_state.texts[sheet.file], sheet.range);
    m_sheets.push_back(std::move(sheet));
  }
}

std::vector<std::string> UiDocument::dirtyFiles() const {
  std::vector<std::string> files;
  for (const auto &[file, text] : m_state.texts)
    if (const auto known = m_files.find(file); known == m_files.end() || known->second.saved != text)
      files.push_back(file);
  return files;
}

bool UiDocument::save(std::string &error) {
  for (const std::string &file : dirtyFiles()) {
    if (!writeText(file, m_state.texts[file])) {
      error = "Could not save " + file;
      return false;
    }
    m_files[file] = {m_state.texts[file], timeOf(file)};
  }
  return true;
}

bool UiDocument::changedOnDisk() const {
  return std::any_of(m_files.begin(), m_files.end(), [](const auto &entry) {
    const long long time = timeOf(entry.first);
    if (time == 0 || time == entry.second.time) // gone, or as it was
      return false;
    return readText(entry.first) != entry.second.saved; // written, but maybe with the same text
  });
}

void UiDocument::restore(const State &state) {
  m_state = state;
  m_rml = uiSource::Document(own());
  parseSheets();
  if (!m_rml.has(m_state.selected))
    m_state.selected = -1;
  ++m_revision;
}

bool UiDocument::setText(const std::string &text) {
  uiSource::Document read(text);
  if (!read.error().empty() || read.first("body") < 0)
    return false;
  own() = text;
  m_rml = std::move(read);
  readLinked();
  parseSheets();
  ++m_revision;
  return true;
}

// --- The canvas's own -----------------------------------------------------------------------------------------------

std::vector<std::string> UiDocument::screens() const {
  std::vector<std::string> names;
  for (int i = 0; i < m_rml.count(); ++i)
    if (const std::string name = screenOf(i);
        !name.empty() && std::find(names.begin(), names.end(), name) == names.end())
      names.push_back(name);
  return names;
}

std::string UiDocument::screenOf(int element) const { return screenNamed(m_rml[element].attribute("data-if")); }

void UiDocument::setHidden(int element, bool hide) {
  if (hide)
    m_state.hidden.insert(element);
  else
    m_state.hidden.erase(element);
}

// The numbers of the elements after an edit: `removed` of them left at `from`, and `added` came in there
void UiDocument::shiftHidden(int from, int removed, int added) {
  std::set<int> shifted;
  for (const int element : m_state.hidden) {
    if (element < from)
      shifted.insert(element);
    else if (element >= from + removed)
      shifted.insert(element - removed + added);
  }
  m_state.hidden = std::move(shifted);
}

// --- The elements ---------------------------------------------------------------------------------------------------

bool UiDocument::setAttribute(int element, const std::string &name, const std::string &value) {
  const bool valid = !name.empty() && name.find_first_of(" \t\r\n=/<>\"'") == std::string::npos;
  return valid && m_rml.has(element) && setText(m_rml.withAttribute(element, name, value));
}

bool UiDocument::removeAttribute(int element, const std::string &name) {
  return m_rml.has(element) && m_rml[element].find(name) && setText(m_rml.withoutAttribute(element, name));
}

bool UiDocument::setContent(int element, const std::string &text) {
  return m_rml.has(element) && m_rml.isText(element) && setText(m_rml.withContent(element, text));
}

bool UiDocument::setInner(int element, const std::string &rml) {
  if (!m_rml.has(element))
    return false;
  const int before = m_rml.descendants(element);
  const int total = m_rml.count();
  // Closed and opened again in there ("</div><div>"), the rest would be of another element
  if (!uiSource::Document("<x>" + rml + "</x>").error().empty() || !setText(m_rml.withInner(element, rml)))
    return false;
  shiftHidden(element + 1, before, m_rml.count() - total + before);
  return true;
}

bool UiDocument::canHold(int parent) const {
  if (!m_rml.has(parent) || !m_rml.isInside(parent, body()))
    return false;
  static const std::set<std::string> kAlone = {"input", "img", "br", "progress", "textarea", "handle"};
  return kAlone.count(m_rml[parent].tag) == 0;
}

bool UiDocument::canMove(int element) const {
  return m_rml.has(element) && element != body() && m_rml.isInside(element, body());
}

bool UiDocument::insert(int parent, int index, const std::string &rml) {
  if (!canHold(parent) || !uiSource::Document("<x>" + rml + "</x>").error().empty())
    return false;
  size_t at = 0;
  const int before = m_rml.count();
  if (!setText(m_rml.with(parent, index, rml, &at)))
    return false;
  const int added = m_rml.openingAt(at);
  shiftHidden(added, 0, m_rml.count() - before);
  m_state.selected = added;
  return true;
}

bool UiDocument::remove(int element) {
  if (!canMove(element))
    return false;
  const int count = m_rml.descendants(element) + 1, parent = m_rml[element].parent;
  if (!setText(m_rml.without(element)))
    return false;
  shiftHidden(element, count, 0);
  if (m_rml.has(m_state.selected))
    m_state.selected = m_state.selected >= element + count ? m_state.selected - count
                       : m_state.selected >= element       ? parent
                                                           : m_state.selected;
  else
    m_state.selected = parent;
  return true;
}

bool UiDocument::duplicate(int element) {
  if (!canMove(element))
    return false;
  const std::vector<int> &siblings = m_rml[m_rml[element].parent].children;
  const auto own = std::find(siblings.begin(), siblings.end(), element);
  const State before = m_state;
  if (!insert(m_rml[element].parent, static_cast<int>(own - siblings.begin()) + 1, m_rml.fragment(element)))
    return false;
  // An id is of one element
  for (int copy = m_state.selected, last = copy + m_rml.descendants(copy); copy <= last; ++copy)
    if (m_rml[copy].find("id") && !removeAttribute(copy, "id")) {
      restore(before);
      return false;
    }
  return true;
}

bool UiDocument::move(int element, int parent, int index) {
  if (!canMove(element) || !canHold(parent) || m_rml.isInside(parent, element))
    return false;
  const int count = m_rml.descendants(element) + 1;
  std::set<int> moved; // hidden ones inside it, from its start
  for (int i = 0; i < count; ++i)
    if (hidden(element + i))
      moved.insert(i);
  size_t at = 0;
  if (!setText(m_rml.withMoved(element, parent, index, &at)))
    return false;
  const int now = m_rml.openingAt(at);
  shiftHidden(element, count, 0);
  shiftHidden(now, 0, count);
  for (const int i : moved)
    m_state.hidden.insert(now + i);
  m_state.selected = now;
  return true;
}

bool UiDocument::wrap(int element, const std::string &opening, const std::string &closing) {
  if (!canMove(element))
    return false;
  const State before = m_state;
  const int parent = m_rml[element].parent;
  const std::vector<int> &siblings = m_rml[parent].children;
  const int index = static_cast<int>(std::find(siblings.begin(), siblings.end(), element) - siblings.begin());
  // The new one goes in front, and the element into it
  if (insert(parent, index, opening + closing)) {
    const int box = m_state.selected;
    if (move(box + 1, box, 0)) {
      m_state.selected = box;
      return true;
    }
  }
  restore(before);
  return false;
}

// --- The style ------------------------------------------------------------------------------------------------------

std::vector<UiDocument::Place> UiDocument::rulesFor(const Matcher &matches, const std::string &state) const {
  struct Found {
    int weight;
    Place place;
  };
  std::vector<Found> found;
  for (size_t s = 0; s < m_sheets.size(); ++s)
    for (size_t r = 0; r < m_sheets[s].rules.size(); ++r) {
      int weight = -1; // of the heaviest of its selectors that is about the element
      for (const std::string &selector : uiSource::splitSelectors(m_sheets[s].rules[r].selector)) {
        std::vector<std::string> states;
        const std::string plain = uiSource::withoutStates(selector, &states);
        const bool inState =
            std::all_of(states.begin(), states.end(), [&state](const std::string &one) { return one == state; });
        if (inState && matches(plain))
          weight = std::max(weight, uiSource::specificity(selector));
      }
      if (weight >= 0)
        found.push_back({weight, {static_cast<int>(s), static_cast<int>(r)}});
    }
  std::stable_sort(found.begin(), found.end(), [](const Found &a, const Found &b) { return a.weight < b.weight; });
  std::vector<Place> places;
  for (const Found &one : found)
    places.push_back(one.place);
  return places;
}

std::optional<UiDocument::Place> UiDocument::winner(int element, const std::vector<Place> &rules,
                                                    const std::string &name) const {
  if (!property(element, Place(), name).empty())
    return Place();
  for (size_t i = rules.size(); i > 0; --i)
    if (rule(rules[i - 1])->media.empty() && !property(element, rules[i - 1], name).empty())
      return rules[i - 1];
  return std::nullopt;
}

UiDocument::Place UiDocument::usualPlace(const std::vector<Place> &rules) const {
  for (size_t i = rules.size(); i > 0; --i) {
    const uiSource::Rule &one = *rule(rules[i - 1]);
    std::vector<std::string> states;
    uiSource::withoutStates(one.selector, &states);
    // What it is about is after the last space: in ".card button" it is any button of a card
    const std::string subject = one.selector.substr(one.selector.find_last_of(" >+~") + 1);
    if (one.media.empty() && states.empty() && subject.find_first_of("#.") != std::string::npos &&
        one.selector.find(',') == std::string::npos)
      return rules[i - 1];
  }
  return Place();
}

const uiSource::Rule *UiDocument::rule(const Place &place) const {
  if (place.own() || place.sheet >= static_cast<int>(m_sheets.size()))
    return nullptr;
  const std::vector<uiSource::Rule> &rules = m_sheets[static_cast<size_t>(place.sheet)].rules;
  return place.rule >= 0 && place.rule < static_cast<int>(rules.size()) ? &rules[static_cast<size_t>(place.rule)]
                                                                        : nullptr;
}

std::vector<uiSource::Declaration> UiDocument::properties(int element, const Place &place) const {
  if (const uiSource::Rule *one = rule(place))
    return one->declarations;
  if (!place.own() || !m_rml.has(element))
    return {};
  const std::string style = m_rml[element].attribute("style");
  return uiSource::parseDeclarations(style, {0, style.size()});
}

std::string UiDocument::property(int element, const Place &place, const std::string &name) const {
  const auto all = properties(element, place);
  const auto found = std::find_if(all.rbegin(), all.rend(), [&name](const auto &one) { return one.name == name; });
  return found == all.rend() ? std::string() : found->value;
}

bool UiDocument::setProperty(int element, const Place &place, const std::string &name, const std::string &value) {
  if (name.empty() || !uiSource::isValue(value) || !m_rml.has(element))
    return false;
  if (place.own()) {
    const std::string style = m_rml[element].attribute("style");
    const std::string changed = uiSource::withProperty(style, {0, style.size()}, name, value);
    if (uiSource::trimmed(changed).empty())
      return !m_rml[element].find("style") || removeAttribute(element, "style");
    return setAttribute(element, "style", changed);
  }
  const uiSource::Rule *one = rule(place);
  if (!one)
    return false;
  const std::string &file = m_sheets[static_cast<size_t>(place.sheet)].file;
  const std::string text = uiSource::withProperty(m_state.texts[file], one->body, name, value);
  if (file == m_asset)
    return setText(text);
  m_state.texts[file] = text;
  parseSheets();
  ++m_revision;
  return true;
}

std::optional<UiDocument::Place> UiDocument::addRule(const std::string &selector) {
  if (uiSource::trimmed(selector).empty() || selector.find_first_of("{};@<\"") != std::string::npos)
    return std::nullopt;
  if (m_sheets.empty()) {
    const int head = m_rml.first("head"), before = m_rml.count();
    const std::string style = "<style>\n</style>";
    bool added = false;
    if (head >= 0) {
      added = setText(m_rml.with(head, -1, style));
    } else if (m_rml[body()].parent >= 0) {
      added = setText(m_rml.with(m_rml[body()].parent, 0, "<head>" + style + "</head>"));
    } else { // a <body> on its own
      const uiSource::Range all = m_rml[body()].whole;
      const std::string &text = m_rml.text();
      added = setText(text.substr(0, all.begin) + "<rml>\n<head>" + style + "</head>\n" + all.in(text) + "\n</rml>" +
                      text.substr(all.end));
    }
    if (!added || m_sheets.empty())
      return std::nullopt;
    const int extra = m_rml.count() - before; // the elements of the body are after them
    shiftHidden(head + 1, 0, extra);
    if (m_state.selected >= 0)
      m_state.selected += extra;
  }
  const int sheet = static_cast<int>(m_sheets.size()) - 1;
  const std::string file = m_sheets.back().file;
  const std::string text = uiSource::withRule(m_state.texts[file], m_sheets.back().range, uiSource::trimmed(selector));
  if (file == m_asset) {
    if (!setText(text))
      return std::nullopt;
  } else {
    m_state.texts[file] = text;
    parseSheets();
    ++m_revision;
  }
  return Place{sheet, static_cast<int>(m_sheets.back().rules.size()) - 1};
}
