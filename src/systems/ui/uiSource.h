#pragma once
// The text of the UI's documents as something to edit: a .rml as elements and a .rcss (or a <style>) as rules, each
// knowing where it is in the text. An edit is a new text that differs only there, so comments, indentation and
// everything a person wrote stay as they are. RmlUi reads the same text; nothing here draws or lays out.

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace uiSource {

struct Range { // of the text, in bytes
  size_t begin = 0, end = 0;
  size_t size() const { return end - begin; }
  std::string in(const std::string &text) const { return text.substr(begin, end - begin); }
};

struct Attribute {
  std::string name;
  std::string value; // as RmlUi reads it, with &lt; and the others decoded
  Range whole;       // name="value"
};

struct Element {
  std::string tag; // lower case
  int parent = -1;
  std::vector<int> children;
  Range whole, open; // from its "<" to the end of its closing tag; its opening tag alone
  Range inner;       // what is between the two
  bool selfClosed = false;
  std::vector<Attribute> attributes;

  const Attribute *find(std::string_view name) const;
  std::string attribute(std::string_view name) const; // empty without it
  bool linksSheet() const {
    return tag == "link" && (attribute("type") == "text/rcss" || attribute("type") == "text/css");
  }
};

// A document, or a fragment of one. Its elements are in the order they open, so one's descendants follow it.
class Document {
public:
  Document() = default;
  explicit Document(std::string text);

  const std::string &text() const { return m_text; }
  // Why it cannot be read ("line 12: </div> closes <span>"); empty when it can. Edits are for one that can.
  const std::string &error() const { return m_error; }
  const std::vector<Element> &elements() const { return m_elements; }
  int count() const { return static_cast<int>(m_elements.size()); }
  bool has(int element) const { return element >= 0 && element < count(); }
  const Element &operator[](int element) const { return m_elements[static_cast<size_t>(element)]; }

  int first(std::string_view tag) const; // -1 for none
  int openingAt(size_t offset) const;    // the element whose "<" is there; -1 for none
  int descendants(int element) const;    // how many it has, at any depth
  bool isInside(int element, int ancestor) const;
  // The text of an element without elements inside, decoded and without the spaces around it
  std::string content(int element) const;
  bool isText(int element) const; // nothing but text in it (or nothing at all): no elements, comments nor CDATA

  // The text after an edit
  std::string withAttribute(int element, const std::string &name, const std::string &value) const;
  std::string withoutAttribute(int element, const std::string &name) const;
  std::string withInner(int element, const std::string &rml) const;
  // The text of one that isText(), with the spaces around it as they are
  std::string withContent(int element, const std::string &text) const;
  std::string without(int element) const;
  // `rml` as the child number `index` of `parent` (after the last with any number past it), on a line of its own if its
  // siblings are. `at`: where it starts in the new text.
  std::string with(int parent, int index, const std::string &rml, size_t *at = nullptr) const;
  // An element to another place; the text as it is if that is inside the element itself
  std::string withMoved(int element, int parent, int index, size_t *at = nullptr) const;
  // An element's own text, with the lines after its first indented as if it started at the line's beginning
  std::string fragment(int element) const;

private:
  std::string m_text, m_error;
  std::vector<Element> m_elements;

  void parse();
  bool findMarkup(size_t &at);
  bool parseTag(size_t &at, std::vector<int> &open);
  void fail(size_t at, const std::string &what);
  std::string replaced(const Range &range, const std::string &by) const;
  std::string indentOf(size_t offset) const; // the spaces its line starts with
  bool startsLine(size_t offset) const;      // nothing but spaces before it on its line
};

struct Declaration {
  std::string name; // lower case
  std::string value;
  Range whole; // with its ";"
  Range valueRange;
};

struct Rule {
  std::string selector; // as written: "button:hover, .key"
  std::string media;    // of the @media it is in; empty for none
  Range whole, body;    // the body is what is between the braces
  std::vector<Declaration> declarations;

  const Declaration *find(std::string_view name) const; // the last one, which is the one that counts
};

// The rules of the part of a text that is a style sheet. Other blocks (@keyframes, @spritesheet...) are left out.
std::vector<Rule> parseRules(const std::string &text, Range sheet);
std::vector<Declaration> parseDeclarations(const std::string &text, Range body);

// Whether a property can have it: nothing in it ends the declaration, or never ends ("rgba(0, 0", a quote alone)
bool isValue(const std::string &value);
// The text with a property of a block of declarations set, in place or after the others; removed for an empty value
std::string withProperty(const std::string &text, Range body, const std::string &name, const std::string &value);
// With a new rule at the end of the sheet
std::string withRule(const std::string &text, Range sheet, const std::string &selector);

// "a, b:not(.c, .d)": the two
std::vector<std::string> splitSelectors(const std::string &selector);
// Without the pseudo-classes that come and go as a game is played (:hover, :focus-visible...), which go to `states`
std::string withoutStates(const std::string &selector, std::vector<std::string> *states = nullptr);
// How much a single selector counts against others, in order
int specificity(const std::string &selector);

std::string trimmed(std::string_view text);
std::string encoded(const std::string &text); // for a text or an attribute of a document

} // namespace uiSource
