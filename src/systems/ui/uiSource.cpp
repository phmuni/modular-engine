// The text of the UI's documents, read with where everything is and edited in place: see uiSource.h.

#include "systems/ui/uiSource.h"

#include <RmlUi/Core/StringUtilities.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <utility>

namespace uiSource {
namespace {
bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

std::string lower(std::string text) {
  std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return std::tolower(c); });
  return text;
}

size_t skipSpaces(const std::string &text, size_t at) {
  while (at < text.size() && isSpace(text[at]))
    ++at;
  return at;
}

size_t lineStart(const std::string &text, size_t at) {
  const size_t newline = at == 0 ? std::string::npos : text.rfind('\n', at - 1);
  return newline == std::string::npos ? 0 : newline + 1;
}

// The end of a line in this text, for the lines added to it
std::string newlineOf(const std::string &text) { return text.find("\r\n") == std::string::npos ? "\n" : "\r\n"; }

std::string withNewlines(const std::string &text, const std::string &newline) {
  std::string out;
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n')
      continue;
    out += text[i] == '\n' ? newline : std::string(1, text[i]);
  }
  return out;
}

// What a level of indentation is in this text
std::string indentUnit(const std::string &text) { return text.find("\n\t") != std::string::npos ? "\t" : "  "; }

// The range without the spaces at its ends
Range tightened(const std::string &text, Range range) {
  while (range.begin < range.end && isSpace(text[range.begin]))
    ++range.begin;
  while (range.end > range.begin && isSpace(text[range.end - 1]))
    --range.end;
  return range;
}

// With what is alone on its lines, the lines too
Range withItsLines(const std::string &text, Range range) {
  const size_t start = lineStart(text, range.begin);
  size_t after = range.end;
  while (after < text.size() && (text[after] == ' ' || text[after] == '\t' || text[after] == '\r'))
    ++after;
  const bool alone = tightened(text, {start, range.begin}).size() == 0 && (after == text.size() || text[after] == '\n');
  return alone ? Range{start, std::min(after + 1, text.size())} : range;
}

// Each line after the first, with `from` in front replaced by `to`
std::string reindented(const std::string &text, const std::string &from, const std::string &to) {
  std::string out;
  for (size_t at = 0; at < text.size();) {
    const size_t newline = text.find('\n', at);
    const size_t end = newline == std::string::npos ? text.size() : newline + 1;
    out.append(text, at, end - at);
    at = end;
    if (newline != std::string::npos && at < text.size()) {
      if (text.compare(at, from.size(), from) == 0)
        at += from.size();
      if (text[at] != '\n' && text[at] != '\r')
        out += to;
    }
  }
  return out;
}

// Past a string or a comment of a style sheet that starts at `at`; `at` itself if neither does
size_t skipOpaque(const std::string &text, size_t at, size_t end) {
  if (text[at] == '"' || text[at] == '\'') {
    size_t close = at + 1;
    while (close < end && text[close] != text[at])
      close += text[close] == '\\' ? 2 : 1;
    return std::min(close + 1, end);
  }
  if (text.compare(at, 2, "/*") == 0) {
    const size_t close = text.find("*/", at + 2);
    return close == std::string::npos ? end : std::min(close + 2, end);
  }
  return at;
}

// The first of `wanted` outside strings, comments and parentheses; `end` for none
size_t findToken(const std::string &text, size_t at, size_t end, std::string_view wanted) {
  int depth = 0;
  while (at < end) {
    if (const size_t past = skipOpaque(text, at, end); past != at) {
      at = past;
      continue;
    }
    if (depth == 0 && wanted.find(text[at]) != std::string_view::npos)
      return at;
    if (text[at] == '(')
      ++depth;
    else if (text[at] == ')' && depth > 0)
      --depth;
    ++at;
  }
  return end;
}

// The "}" of the block whose "{" is at `at`
size_t blockEnd(const std::string &text, size_t at, size_t end) {
  int depth = 0;
  while (at < end) {
    if (const size_t past = skipOpaque(text, at, end); past != at) {
      at = past;
      continue;
    }
    if (text[at] == '{')
      ++depth;
    else if (text[at] == '}' && --depth == 0)
      return at;
    ++at;
  }
  return end;
}

std::string withoutComments(const std::string &text) {
  std::string out;
  for (size_t at = 0; at < text.size();) {
    const size_t past = skipOpaque(text, at, text.size());
    if (past == at)
      out += text[at++];
    else {
      if (text[at] != '/')
        out.append(text, at, past - at);
      at = past;
    }
  }
  return out;
}

// Past the spaces and comments before a selector or a declaration
size_t skipToWord(const std::string &text, size_t at, size_t end) {
  while (at < end) {
    if (isSpace(text[at]))
      ++at;
    else if (text.compare(at, 2, "/*") == 0)
      at = skipOpaque(text, at, end);
    else
      break;
  }
  return std::min(at, end);
}

void parseRulesInto(std::vector<Rule> &rules, const std::string &text, Range sheet, const std::string &media) {
  size_t at = skipToWord(text, sheet.begin, sheet.end);
  while (at < sheet.end) {
    const size_t brace = findToken(text, at, sheet.end, "{");
    if (brace == sheet.end)
      return;
    const size_t close = blockEnd(text, brace, sheet.end);
    const std::string head = trimmed(withoutComments(text.substr(at, brace - at)));
    if (head.compare(0, 6, "@media") == 0) {
      parseRulesInto(rules, text, {brace + 1, close}, trimmed(head.substr(6)));
    } else if (!head.empty() && head[0] != '@') {
      Rule rule;
      rule.selector = head;
      rule.media = media;
      rule.whole = {at, std::min(close + 1, sheet.end)};
      rule.body = {brace + 1, close};
      rule.declarations = parseDeclarations(text, rule.body);
      rules.push_back(std::move(rule));
    }
    at = skipToWord(text, std::min(close + 1, sheet.end), sheet.end);
  }
}

constexpr std::array<std::string_view, 7> kStates = {"hover",   "active",   "focus", "focus-visible",
                                                     "checked", "disabled", "open"};
} // namespace

std::string trimmed(std::string_view text) {
  while (!text.empty() && isSpace(text.front()))
    text.remove_prefix(1);
  while (!text.empty() && isSpace(text.back()))
    text.remove_suffix(1);
  return std::string(text);
}

std::string encoded(const std::string &text) { return ::Rml::StringUtilities::EncodeRml(text); }

// --- Documents ------------------------------------------------------------------------------------------------------

const Attribute *Element::find(std::string_view name) const {
  for (const Attribute &attribute : attributes)
    if (attribute.name == name)
      return &attribute;
  return nullptr;
}

std::string Element::attribute(std::string_view name) const {
  const Attribute *found = find(name);
  return found ? found->value : std::string();
}

Document::Document(std::string text) : m_text(std::move(text)) { parse(); }

void Document::fail(size_t at, const std::string &what) {
  const auto line = std::count(m_text.begin(), m_text.begin() + static_cast<long>(std::min(at, m_text.size())), '\n');
  m_error = "line " + std::to_string(line + 1) + ": " + what;
}

void Document::parse() {
  std::vector<int> open;
  size_t at = 0;
  if (const size_t start = skipSpaces(m_text, 0); m_text.compare(start, 2, "<?") == 0) // <?xml version="1.0"?>
    at = std::min(m_text.find('>', start), m_text.size());
  while (findMarkup(at)) {
    const auto skipTo = [&](const char *end, size_t length) {
      const size_t close = m_text.find(end, at);
      if (close == std::string::npos)
        fail(at, std::string("nothing closes this with ") + end);
      at = close == std::string::npos ? m_text.size() : close + length;
    };
    if (m_text.compare(at, 4, "<!--") == 0) {
      skipTo("-->", 3);
    } else if (m_text.compare(at, 9, "<![CDATA[") == 0) {
      skipTo("]]>", 3);
    } else if (m_text.compare(at, 2, "</") == 0) {
      const size_t close = m_text.find('>', at);
      if (close == std::string::npos)
        return fail(at, "a closing tag without its >");
      const std::string tag = lower(trimmed(std::string_view(m_text).substr(at + 2, close - at - 2)));
      if (open.empty())
        return fail(at, "</" + tag + "> closes nothing");
      Element &element = m_elements[static_cast<size_t>(open.back())];
      if (element.tag != tag)
        return fail(at, "</" + tag + "> closes <" + element.tag + ">");
      element.inner.end = at;
      element.whole.end = close + 1;
      open.pop_back();
      at = close + 1;
    } else if (!parseTag(at, open)) {
      return;
    }
    if (!m_error.empty())
      return;
  }
  if (m_error.empty() && !open.empty()) {
    const Element &element = m_elements[static_cast<size_t>(open.back())];
    fail(element.whole.begin, "<" + element.tag + "> is never closed");
  }
}

// To the next "<" that is not in a {{ }}, where it is less than. RmlUi stops reading at the errors, so they are ones
// here
bool Document::findMarkup(size_t &at) {
  bool inside = false, quoted = false;
  size_t opened = at;
  for (const size_t from = at; at < m_text.size(); ++at) {
    const char c = m_text[at], previous = at > from ? m_text[at - 1] : '\0';
    if (inside) {
      if (c == '\'')
        quoted = !quoted;
      if (quoted)
        continue;
      if (c == '}' && previous == '}')
        inside = false;
      else if ((c == '{' && previous == '{') || (previous == '}' && c != '\'') || (c == '>' && previous == '/') ||
               (c == '/' && previous == '<'))
        break;
    } else if (c == '{' && previous == '{') {
      inside = true;
      opened = at;
    } else if (c == '}' && previous == '}') {
      fail(at, "a }} that closes nothing");
      return false;
    } else if (c == '<') {
      return true;
    }
  }
  if (inside)
    fail(opened, "a {{ without its }}");
  return false;
}

bool Document::parseTag(size_t &at, std::vector<int> &open) {
  const auto ends = [this](size_t i, std::string_view marks) {
    return i >= m_text.size() || isSpace(m_text[i]) || marks.find(m_text[i]) != std::string_view::npos;
  };
  Element element;
  element.whole.begin = element.open.begin = at;
  element.parent = open.empty() ? -1 : open.back();
  size_t i = at + 1;
  while (!ends(i, "/>"))
    ++i;
  element.tag = lower(m_text.substr(at + 1, i - at - 1));
  if (element.tag.empty()) {
    fail(at, "a < that starts no tag (a text has &lt;)");
    return false;
  }
  for (;;) {
    i = skipSpaces(m_text, i);
    if (i >= m_text.size()) {
      fail(at, "<" + element.tag + "> without its >");
      return false;
    }
    if (m_text[i] == '>') {
      ++i;
      break;
    }
    if (m_text[i] == '/') {
      element.selfClosed = i + 1 < m_text.size() && m_text[i + 1] == '>';
      i += element.selfClosed ? 2 : 1;
      if (element.selfClosed)
        break;
      continue;
    }
    Attribute attribute;
    attribute.whole.begin = i;
    while (!ends(i, "=/>"))
      ++i;
    if (i == attribute.whole.begin) { // a "=" with no name
      fail(i, "an attribute without a name");
      return false;
    }
    attribute.name = m_text.substr(attribute.whole.begin, i - attribute.whole.begin);
    attribute.whole.end = i;
    if (const size_t equals = skipSpaces(m_text, i); equals < m_text.size() && m_text[equals] == '=') {
      i = skipSpaces(m_text, equals + 1);
      size_t from = i, to = i;
      if (i < m_text.size() && (m_text[i] == '"' || m_text[i] == '\'')) {
        from = i + 1;
        to = m_text.find(m_text[i], from);
        if (to == std::string::npos) {
          fail(i, "the value of " + attribute.name + " has no closing quote");
          return false;
        }
        i = to + 1;
      } else {
        while (!ends(i, "/>"))
          ++i;
        to = i;
      }
      attribute.value = ::Rml::StringUtilities::DecodeRml(m_text.substr(from, to - from));
      attribute.whole.end = i;
    }
    element.attributes.push_back(std::move(attribute));
  }
  element.open.end = i;
  element.inner = {i, i};
  element.whole.end = i;
  const int index = count();
  if (element.parent >= 0)
    m_elements[static_cast<size_t>(element.parent)].children.push_back(index);
  const std::string tag = element.tag;
  const bool closed = element.selfClosed;
  m_elements.push_back(std::move(element));
  at = i;
  if (closed)
    return true;
  open.push_back(index);
  if (tag == "style" || tag == "script") { // its content is not a document's
    size_t close = m_text.find("</", i);
    while (close != std::string::npos && lower(m_text.substr(close + 2, tag.size())) != tag)
      close = m_text.find("</", close + 2);
    if (close == std::string::npos) {
      fail(m_elements.back().whole.begin, "<" + tag + "> is never closed");
      return false;
    }
    at = close;
  }
  return true;
}

int Document::first(std::string_view tag) const {
  for (int i = 0; i < count(); ++i)
    if ((*this)[i].tag == tag)
      return i;
  return -1;
}

int Document::openingAt(size_t offset) const {
  for (int i = 0; i < count(); ++i)
    if ((*this)[i].whole.begin == offset)
      return i;
  return -1;
}

int Document::descendants(int element) const {
  int last = element + 1;
  while (last < count() && (*this)[last].whole.begin < (*this)[element].whole.end)
    ++last;
  return last - element - 1;
}

bool Document::isInside(int element, int ancestor) const {
  while (has(element) && element != ancestor)
    element = (*this)[element].parent;
  return has(element);
}

std::string Document::content(int element) const {
  return ::Rml::StringUtilities::DecodeRml(trimmed((*this)[element].inner.in(m_text)));
}

bool Document::isText(int element) const {
  const std::string inner = (*this)[element].inner.in(m_text);
  return (*this)[element].children.empty() && inner.find("<!--") == std::string::npos &&
         inner.find("<![CDATA[") == std::string::npos;
}

std::string Document::withContent(int element, const std::string &text) const {
  const std::string written = withNewlines(encoded(text), newlineOf(m_text));
  const Range inner = (*this)[element].inner, inside = tightened(m_text, inner);
  return (*this)[element].selfClosed ? withInner(element, written)
                                     : replaced(inside.size() == 0 ? inner : inside, written);
}

std::string Document::replaced(const Range &range, const std::string &by) const {
  return m_text.substr(0, range.begin) + by + m_text.substr(range.end);
}

std::string Document::indentOf(size_t offset) const {
  const size_t start = lineStart(m_text, offset);
  size_t end = start;
  while (end < m_text.size() && (m_text[end] == ' ' || m_text[end] == '\t'))
    ++end;
  return m_text.substr(start, end - start);
}

bool Document::startsLine(size_t offset) const {
  return tightened(m_text, {lineStart(m_text, offset), offset}).size() == 0;
}

std::string Document::withAttribute(int index, const std::string &name, const std::string &value) const {
  const Element &element = (*this)[index];
  const std::string written = name + "=\"" + encoded(value) + "\"";
  if (const Attribute *attribute = element.find(name))
    return replaced(attribute->whole, written);
  // After the last one, else after the tag
  const size_t at =
      element.attributes.empty() ? element.open.begin + 1 + element.tag.size() : element.attributes.back().whole.end;
  return replaced({at, at}, " " + written);
}

std::string Document::withoutAttribute(int index, const std::string &name) const {
  const Attribute *attribute = (*this)[index].find(name);
  if (!attribute)
    return m_text;
  Range range = attribute->whole;
  while (range.begin > 0 && isSpace(m_text[range.begin - 1]))
    --range.begin;
  // Unquoted ones can be told apart by that space alone
  const bool apart = isSpace(m_text[range.end]) || m_text[range.end] == '>' || m_text[range.end] == '/';
  return replaced(range, apart ? "" : " ");
}

std::string Document::withInner(int index, const std::string &rml) const {
  const Element &element = (*this)[index];
  if (!element.selfClosed)
    return replaced(element.inner, rml);
  Range tail{m_text.rfind('/', element.open.end - 1), element.open.end};
  while (isSpace(m_text[tail.begin - 1]))
    --tail.begin;
  return replaced(tail, ">" + rml + "</" + element.tag + ">");
}

std::string Document::without(int element) const { return replaced(withItsLines(m_text, (*this)[element].whole), ""); }

std::string Document::fragment(int element) const {
  const Element &from = (*this)[element];
  return reindented(from.whole.in(m_text), indentOf(from.whole.begin), "");
}

std::string Document::with(int parentIndex, int index, const std::string &rml, size_t *at) const {
  const Element &parent = (*this)[parentIndex];
  const int siblings = static_cast<int>(parent.children.size());
  const std::string newline = newlineOf(m_text);
  const auto place = [&](const Range &range, const std::string &before, const std::string &indent,
                         const std::string &after) {
    if (at)
      *at = range.begin + before.size();
    return replaced(range, before + reindented(withNewlines(rml, newline), "", indent) + after);
  };
  if (siblings > 0) {
    const bool last = index < 0 || index >= siblings;
    const Element &sibling = (*this)[parent.children[static_cast<size_t>(last ? siblings - 1 : index)]];
    const bool ownLine = startsLine(sibling.whole.begin);
    const std::string indent = indentOf(sibling.whole.begin);
    if (last)
      return place({sibling.whole.end, sibling.whole.end}, ownLine ? newline + indent : "", indent, "");
    return place({sibling.whole.begin, sibling.whole.begin}, "", indent, ownLine ? newline + indent : "");
  }
  const std::string outer = indentOf(parent.whole.begin), indent = outer + indentUnit(m_text);
  if (parent.selfClosed) {
    const std::string opened = withInner(parentIndex, "");
    return Document(opened).with(parentIndex, 0, rml, at);
  }
  const Range text = tightened(m_text, parent.inner); // what it has stays before the new one
  return place({text.size() == 0 ? parent.inner.begin : text.end, parent.inner.end}, newline + indent, indent,
               newline + outer);
}

std::string Document::withMoved(int element, int parent, int index, size_t *at) const {
  if (at)
    *at = (*this)[element].whole.begin;
  if (isInside(parent, element))
    return m_text;
  const int size = descendants(element) + 1;
  const std::vector<int> &siblings = (*this)[parent].children;
  if (index < 0 || index > static_cast<int>(siblings.size()))
    index = static_cast<int>(siblings.size());
  const auto own = std::find(siblings.begin(), siblings.end(), element);
  if (own != siblings.end() && index > static_cast<int>(own - siblings.begin()))
    --index; // it leaves its place before it takes the other
  const Document rest(without(element));
  return rest.with(parent > element ? parent - size : parent, index, fragment(element), at);
}

// --- Style sheets ---------------------------------------------------------------------------------------------------

const Declaration *Rule::find(std::string_view name) const {
  for (size_t i = declarations.size(); i > 0; --i)
    if (declarations[i - 1].name == name)
      return &declarations[i - 1];
  return nullptr;
}

std::vector<Rule> parseRules(const std::string &text, Range sheet) {
  std::vector<Rule> rules;
  parseRulesInto(rules, text, sheet, "");
  return rules;
}

std::vector<Declaration> parseDeclarations(const std::string &text, Range body) {
  std::vector<Declaration> declarations;
  size_t at = skipToWord(text, body.begin, body.end);
  while (at < body.end) {
    const size_t end = findToken(text, at, body.end, ";");
    const size_t colon = findToken(text, at, end, ":");
    if (colon < end) {
      Declaration declaration;
      declaration.name = lower(trimmed(std::string_view(text).substr(at, colon - at)));
      // Without the comments at its ends
      declaration.valueRange.begin = declaration.valueRange.end = skipToWord(text, colon + 1, end);
      for (size_t i = declaration.valueRange.begin; i < end;) {
        const size_t past = skipOpaque(text, i, end);
        const bool comment = past != i && text[i] == '/';
        if (!comment && !isSpace(text[i]))
          declaration.valueRange.end = std::max(past, i + 1);
        i = std::max(past, i + 1);
      }
      declaration.value = trimmed(withoutComments(declaration.valueRange.in(text)));
      declaration.whole = {at, end < body.end ? end + 1 : declaration.valueRange.end};
      declarations.push_back(std::move(declaration));
    }
    at = skipToWord(text, std::min(end + 1, body.end), body.end);
  }
  return declarations;
}

bool isValue(const std::string &value) {
  const std::string alone = value + ";";
  return value.find_first_of("{}") == std::string::npos && value.find("/*") == std::string::npos &&
         findToken(alone, 0, alone.size(), ";") == value.size();
}

std::string withProperty(const std::string &text, Range body, const std::string &name, const std::string &value) {
  const std::vector<Declaration> all = parseDeclarations(text, body);
  const auto replace = [&text](const Range &range, const std::string &by) {
    return text.substr(0, range.begin) + by + text.substr(range.end);
  };
  const auto same = std::find_if(all.rbegin(), all.rend(), [&](const Declaration &d) { return d.name == name; });
  if (value.empty()) {
    if (same == all.rend())
      return text;
    Range range = withItsLines(text, same->whole);
    if (range.begin == same->whole.begin && range.end == same->whole.end) // others on its line: with a space of it
      while (range.begin > body.begin && isSpace(text[range.begin - 1]))
        --range.begin;
    if (range.end > body.end) // the last of an attribute, or of a rule closed on the same line
      range.end = body.end;
    std::string out = replace(range, "");
    // An earlier one of that name would count now
    return withProperty(out, {body.begin, body.end - range.size()}, name, "");
  }
  if (same != all.rend())
    return replace(same->valueRange, value);

  const std::string written = name + ": " + value + ";";
  if (all.empty()) {
    const Range inside = tightened(text, body);
    if (inside.size() > 0) // comments
      return replace({inside.end, inside.end}, " " + written);
    const bool attribute = body.begin == 0; // a style="" on its own, not a rule in a sheet
    return replace(body, attribute ? written : " " + written + " ");
  }
  const Declaration &last = all.back();
  const bool closed = text[last.whole.end - 1] == ';';
  const size_t start = lineStart(text, last.whole.begin);
  const bool ownLine = start >= body.begin && tightened(text, {start, last.whole.begin}).size() == 0 && start > 0;
  const std::string gap = ownLine ? newlineOf(text) + text.substr(start, last.whole.begin - start) : " ";
  return replace({last.whole.end, last.whole.end}, (closed ? "" : ";") + gap + written);
}

std::string withRule(const std::string &text, Range sheet, const std::string &selector) {
  const Range inside = tightened(text, sheet);
  const std::string whole = sheet.size() == text.size() ? "" : "\t\t"; // inside a <style>, as the engine's are
  std::string indent = whole;
  if (inside.size() > 0) {
    const std::vector<Rule> rules = parseRules(text, sheet);
    if (!rules.empty()) {
      const size_t start = lineStart(text, rules.back().whole.begin);
      const Range spaces{start, rules.back().whole.begin};
      indent = tightened(text, spaces).size() == 0 && rules.back().media.empty() ? spaces.in(text) : indent;
    }
  }
  const std::string rule = indent + selector + " { }", newline = newlineOf(text);
  if (inside.size() == 0) {
    const std::string after = sheet.size() == text.size() ? newline : newline + "\t";
    return text.substr(0, sheet.begin) + (sheet.begin == 0 ? "" : newline) + rule + after + text.substr(sheet.end);
  }
  return text.substr(0, inside.end) + newline + rule + text.substr(inside.end);
}

std::vector<std::string> splitSelectors(const std::string &selector) {
  std::vector<std::string> all;
  for (size_t at = 0; at < selector.size();) {
    const size_t end = findToken(selector, at, selector.size(), ",");
    if (std::string one = trimmed(std::string_view(selector).substr(at, end - at)); !one.empty())
      all.push_back(std::move(one));
    at = end + 1;
  }
  return all;
}

std::string withoutStates(const std::string &selector, std::vector<std::string> *states) {
  const auto isName = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_'; };
  std::string out;
  for (size_t at = 0; at < selector.size();) {
    if (selector[at] != ':') {
      out += selector[at++];
      continue;
    }
    size_t end = at + 1;
    while (end < selector.size() && isName(selector[end]))
      ++end;
    const std::string name = selector.substr(at + 1, end - at - 1);
    if (std::find(kStates.begin(), kStates.end(), name) == kStates.end()) {
      out.append(selector, at, end - at);
    } else {
      if (states)
        states->push_back(name);
      // ":hover" alone is about any element
      const bool alone = out.empty() || isSpace(out.back()) || out.back() == '>' || out.back() == '(';
      const bool more = end < selector.size() &&
                        (selector[end] == '.' || selector[end] == '#' || selector[end] == ':' || selector[end] == '[');
      if (alone && !more)
        out += '*';
    }
    at = end;
  }
  return out;
}

int specificity(const std::string &selector) {
  int total = 0;
  bool startsWord = true;
  for (size_t at = 0; at < selector.size(); ++at) {
    const char c = selector[at];
    if (c == '#') {
      total += 1000000;
      startsWord = false;
    } else if (c == '.' || c == ':' || c == '[') {
      total += 100000;
      startsWord = false;
      if (c == '[')
        at = std::min(selector.find(']', at), selector.size() - 1);
    } else if (isSpace(c) || c == '>' || c == '+' || c == '~' || c == '(' || c == ')') {
      startsWord = true;
    } else {
      if (startsWord && c != '*')
        total += 10000;
      startsWord = false;
    }
  }
  return total;
}

} // namespace uiSource
