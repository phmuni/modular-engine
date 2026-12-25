#pragma once
// The document the editor's UI window works on: a .rml and the style sheets it links, as text (systems/ui/uiSource.h).
// Every edit goes through here and leaves a text that can be read, in memory until save(). No ImGui and no RmlUi
// context, so tests can reach it.

#include "systems/ui/uiSource.h"
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

class UiDocument {
public:
  // The files as they are in memory, and what is selected in the document
  struct State {
    std::map<std::string, std::string> texts; // by asset path
    std::set<int> hidden;                     // elements left out of the canvas, which no file says
    int selected = -1;
    bool operator==(const State &other) const { return texts == other.texts; } // what an undo step is about
  };
  // A style sheet: a file the document links, or one of its <style>, in the order they count
  struct Sheet {
    std::string file; // the asset path; the document's own for a <style>
    uiSource::Range range;
    std::vector<uiSource::Rule> rules;
  };
  // Where a property is written: a rule of a sheet, or the element's own style="" (the default)
  struct Place {
    int sheet = -1, rule = -1;
    bool own() const { return sheet < 0; }
    bool operator==(const Place &other) const { return sheet == other.sheet && rule == other.rule; }
  };
  // Whether an element of the preview matches a selector
  using Matcher = std::function<bool(const std::string &selector)>;

  // Reads the document and its sheets. False, with the document open before left as it is, if it cannot be read;
  // `error` says why.
  bool open(const std::string &asset, std::string &error);
  void close() { *this = UiDocument(); }
  bool isOpen() const { return !m_asset.empty(); }
  const std::string &asset() const { return m_asset; }
  // Writes the files that changed. False if one could not be; `error` says which.
  bool save(std::string &error);
  bool dirty() const { return !dirtyFiles().empty(); }
  std::vector<std::string> dirtyFiles() const;
  // Whether another program wrote one of the files since it was read or saved here
  bool changedOnDisk() const;
  // Sheets it links that could not be read
  const std::vector<std::string> &missing() const { return m_missing; }

  const uiSource::Document &rml() const { return m_rml; }
  const std::vector<Sheet> &sheets() const { return m_sheets; }
  const std::map<std::string, std::string> &texts() const { return m_state.texts; }
  int body() const { return m_rml.first("body"); }

  const State &state() const { return m_state; }
  void restore(const State &state);

  int selected() const { return m_state.selected; }
  void select(int element) { m_state.selected = m_rml.has(element) ? element : -1; }
  // Changes with every edit: what is made of the document is out of date
  unsigned revision() const { return m_revision; }

  // --- The canvas's own: the screens of a menu (data-if="screen == 'options'"), and elements hidden by hand
  std::vector<std::string> screens() const;
  std::string screenOf(int element) const; // empty if no condition on it names one
  bool hidden(int element) const { return m_state.hidden.count(element) > 0; }
  void setHidden(int element, bool hide);

  // --- The elements. False if the element does not allow it, or if the text would not be readable
  bool setAttribute(int element, const std::string &name, const std::string &value);
  bool removeAttribute(int element, const std::string &name);
  // The text of an element with no others inside, as it is read ("Tom & Jerry")
  bool setContent(int element, const std::string &text);
  bool setInner(int element, const std::string &rml);
  // `rml` into `parent`, before its child `index` (past the last: at the end); it is then the one selected
  bool insert(int parent, int index, const std::string &rml);
  bool remove(int element);
  bool duplicate(int element);
  bool move(int element, int parent, int index);
  // Into a new element in its place: "<div class="row">" and "</div>"
  bool wrap(int element, const std::string &opening, const std::string &closing);
  bool canHold(int parent) const; // others inside: not an <input>, nor what is in the head
  bool canMove(int element) const;

  // --- The style
  // The rules that apply to an element while it is in a state ("hover"; empty for none), the one that counts most
  // last. The element's own style counts over them all.
  std::vector<Place> rulesFor(const Matcher &matches, const std::string &state) const;
  // Where a property of the element comes from; nothing if no rule sets it
  std::optional<Place> winner(int element, const std::vector<Place> &rules, const std::string &property) const;
  // Where new properties go: the last rule that is about elements like this one (it names an id or a class of it) and
  // not only in a @media or a state, else its own style
  Place usualPlace(const std::vector<Place> &rules) const;
  const uiSource::Rule *rule(const Place &place) const;
  std::string property(int element, const Place &place, const std::string &name) const; // empty if it is not there
  std::vector<uiSource::Declaration> properties(int element, const Place &place) const;
  bool setProperty(int element, const Place &place, const std::string &name, const std::string &value); // empty: none
  // A new rule at the end of a sheet (the last one, or a new <style> in the document if it has none)
  std::optional<Place> addRule(const std::string &selector);

private:
  struct File {
    std::string saved;  // as the disk has it
    long long time = 0; // when it was written, as last seen here
  };
  std::string m_asset;
  State m_state;
  std::map<std::string, File> m_files;
  std::vector<std::string> m_missing;
  uiSource::Document m_rml;
  std::vector<Sheet> m_sheets;
  unsigned m_revision = 0;

  bool readLinked();
  void parseSheets();
  bool setText(const std::string &text); // the document's; false, with nothing changed, if it cannot be read
  void shiftHidden(int from, int removed, int added);
  std::string &own() { return m_state.texts[m_asset]; }
};
