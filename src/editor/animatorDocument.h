#pragma once
// The document the Animator window edits: a state machine file (assets/animators/*.json, the format read by
// systems/animation/animationGraph.h) held as JSON and changed in place, so the keys this editor does not know survive
// a save. The node positions live under a top-level "editor" object, which the runtime reader ignores. Nothing here
// knows ImGui or the engine: the window calls these operations, and the tests drive them alone.

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

// What the Animator window shows and selects. Plain data, kept by the editor between frames.
struct AnimatorView {
  enum class Selection { None, State, Transition, Layer, Param };
  std::string layer = "base"; // the layer on the canvas: "base" or a layer's name
  Selection selection = Selection::None;
  std::string name;                 // the state, layer or parameter selected ("" none)
  int transition = -1;              // the selected transition's index in the layer's list (-1 none)
  float panX = 0.0f, panY = 0.0f;   // the canvas offset, in pixels
  float zoom = 1.0f;                // 0.3 to 2
  bool framed = false;              // the canvas has been framed on the file's nodes
  std::string dragging;             // the node being dragged ("" none)
  std::string linkFrom;             // a transition is being made from this state ("" none)
  bool linkDragging = false;        // it was started with Shift+drag: released over a node, it goes to that node
  std::string menuState;            // the node a context menu was opened on ("" the canvas)
  float menuX = 0.0f, menuY = 0.0f; // where the canvas menu was opened, in world units (New state goes there)
  bool panning = false;             // a right-drag that pans the canvas (it was not a click for the menu)
  bool moved = false;               // the mouse went past the click threshold while a button was held
  std::string nameFor;              // the name field's buffer belongs to this item ("kind:name"); see nameField
  char nameBuffer[128] = "";
  int preview = -1; // the entity whose machine the canvas and inspector follow (-1 none)
  // The timeline under the canvas: shown or not; the selected event (its index in the selected state's "events", -1
  // none) and the state it belongs to ("layer", a newline, the state); the drag in progress; the edit-mode playhead
  bool timelineOpen = true;
  int event = -1;
  std::string eventOwner;
  enum class EventDrag { None, Scrub, Point, Whole, From, To };
  EventDrag eventDrag = EventDrag::None;
  float dragFrom = 0.0f, dragTo = 0.0f; // the window when a whole window's drag started
  float dragStart = 0.0f;               // the normalized time under the mouse when that drag started
  float scrub = 0.0f;                   // the playhead when the state is not running (normalized)
  // The preview character shows the selected state's clip at the playhead (the ruler was scrubbed while the game is
  // frozen); off when another state is selected or the game runs
  bool posing = false;
  // The sidebars' widths, dragged by the splitters beside the canvas (0: a fifth of the window, the default)
  float leftWidth = 0.0f, rightWidth = 0.0f;
  std::string posingOwner;
  bool eventAsWindow = false; // the add popup's choice: a window or a point
  int eventRename = 0;        // what the rename popup renames: 1 this event, 2 every event of its name
  char eventText[128] = "";   // the name the add and rename popups type
};

// The timeline's arithmetic, without ImGui: the clip's frames, the snapping and the pixel mapping of a track
namespace animatorTimeline {
constexpr float kFrameRate = 30.0f;    // the file has no rate: a clip's frames are counted at 30 a second
constexpr float kDefaultWindow = 0.1f; // a window made from a point, or added: a tenth of the clip
// The step a drag snaps to: one frame of a clip of that length, or 0.01 when the length is not known (0 or less)
float snapStep(float duration);
// A normalized time snapped to snapStep and kept in 0..1; `free` (Alt held) keeps it where it is, only clamped
float snapTime(float time, float duration, bool free);
// The normalized time under a pixel of a track that starts at `left` and is `width` pixels wide (clamped), and back
float timeAt(float x, float left, float width);
float xAt(float time, float left, float width);
} // namespace animatorTimeline

class AnimatorDocument {
public:
  // Opens a file: `file` is its path on disk, `asset` its name relative to assets/ (what the engine caches it by).
  // Missing node positions are laid out. False with the reason when the file cannot be read or is not JSON.
  bool open(const std::string &file, const std::string &asset, std::string &error);
  // Writes the file back (a temporary file, then a rename), in the compact layout of save files; the saved state is
  // then the one on disk. False, with the reason, when the file cannot be written (no temporary file is left behind).
  bool save(std::string &error);
  // Reads the file again and forgets the edits
  bool revert(std::string &error);
  void close();

  bool isOpen() const { return !m_file.empty(); }
  const std::string &file() const { return m_file; }
  const std::string &asset() const { return m_asset; }
  // Whether the document differs from the file as last opened or saved (an undo back to it clears this again)
  bool dirty() const { return m_dirty; }
  // Puts the document back as an undo step (or redo) left it
  void restore(const nlohmann::ordered_json &json);
  const nlohmann::ordered_json &document() const { return m_doc; }
  // Counts every change, node positions included: the window looks at it to know a frame changed something
  unsigned revision() const { return m_revision; }
  // Counts the changes that alter what the machine runs (everything but node positions): only these are validated and
  // handed to the running machines
  unsigned graphRevision() const { return m_graphRevision; }
  // The document as the runtime reads it; "" when it is a machine, otherwise the parser's reason
  std::string validate() const;
  // The format of the file as text (what save writes); exposed so the tests can check the layout
  static std::string format(const nlohmann::ordered_json &value);
  // Marks an edit made directly on document() (the window does that for the fields it edits in place)
  void touch();

  // The layers' names in file order, the base first
  std::vector<std::string> layerNames() const;
  // A layer ("base" or a layer's name) by name (null when there is none)
  nlohmann::ordered_json *layer(const std::string &name);
  const nlohmann::ordered_json *layer(const std::string &name) const;
  // The states of a layer and its transitions (created when missing). The layer must exist.
  nlohmann::ordered_json &transitionsOf(const std::string &name);
  nlohmann::ordered_json &statesOf(const std::string &name);
  // The state object by name (null when there is none)
  nlohmann::ordered_json *state(const std::string &layerName, const std::string &name);
  // The name of a layer's default state ("" when the file names none: the first state is taken)
  std::string defaultOf(const std::string &layerName) const;

  // Each returns false with the reason in `error` when the edit is refused; a refused edit changes nothing
  bool addState(const std::string &layerName, const std::string &name, const std::string &clip, float x, float y,
                std::string &error);
  bool addBlendState(const std::string &layerName, const std::string &name, const std::string &param, float x, float y,
                     std::string &error);
  // The parameters a state's "blend" reads: one, or two for clips placed on a plane
  static std::vector<std::string> blendParams(const nlohmann::ordered_json &blend);
  // Makes it read these (`y` empty: one). The clips keep their places along x, and are at 0 along a y they had not.
  static void setBlendParams(nlohmann::ordered_json &blend, const std::string &x, const std::string &y);
  // Where a clip of a blend is (y: 0 with one parameter)
  static glm::vec2 blendPlace(const nlohmann::ordered_json &point);
  static void setBlendPlace(nlohmann::ordered_json &point, glm::vec2 place, bool plane);
  // A number dragged in the window, as it is written: 2.4, not 2.4000000953674316
  static double tidy(float value);
  bool renameState(const std::string &layerName, const std::string &from, const std::string &to, std::string &error);
  bool deleteState(const std::string &layerName, const std::string &name, std::string &error);
  bool setDefault(const std::string &layerName, const std::string &name, std::string &error);
  bool addTransition(const std::string &layerName, const std::string &from, const std::string &to, std::string &error);
  bool deleteTransition(const std::string &layerName, int index);
  // Moves a transition among those from the same state (the first match wins, so this is the priority); false at
  // the end of the list. `moved` (optional) gets the transition's new index.
  bool moveTransition(const std::string &layerName, int index, int delta, int *moved = nullptr);

  bool addParam(const std::string &name, const std::string &type, std::string &error);
  bool renameParam(const std::string &from, const std::string &to, std::string &error);
  // Refused while a condition, a blend or a layer's weight uses the parameter (the message names the first use)
  bool deleteParam(const std::string &name, std::string &error);
  bool setParamType(const std::string &name, const std::string &type, std::string &error);
  // The parameter's JSON object (created in the long form when it was written in the short one)
  nlohmann::ordered_json *param(const std::string &name);

  // Where a parameter is used: `what` says where ("a condition", "the blend of state \"x\""), `needsFloat` when the use
  // reads a float (a blend or a layer's weight; a condition does not)
  struct ParamUse {
    std::string what;
    bool needsFloat = false;
  };
  std::vector<ParamUse> usesOf(const std::string &param) const;

  bool addLayer(const std::string &name, std::string &error);
  bool renameLayer(const std::string &from, const std::string &to, std::string &error);
  bool deleteLayer(const std::string &name, std::string &error);

  // Node positions (under "editor"): read, written, and laid out where a state has none
  bool position(const std::string &layerName, const std::string &state, float &x, float &y) const;
  // Rounded to a tenth of a pixel: a drag writes a position per frame, the file keeps it short
  void setPosition(const std::string &layerName, const std::string &state, float x, float y);
  void layoutMissing(const std::string &layerName);

  // Animation events: the "events" list of a state, edited by the timeline. Times are fractions of the clip, kept in
  // 0..1 and rounded to a ten-thousandth. A window keeps 0 <= from < to <= 1 with at least `minWidth` between them.
  // Each returns false with the reason when refused; `index` (in, and out where given) follows the event through the
  // sort by start, which every edit ends with.
  bool addEvent(const std::string &layerName, const std::string &state, const std::string &name, bool window, float at,
                std::string &error, int *index = nullptr);
  bool setEventAt(const std::string &layerName, const std::string &state, int index, float at, std::string &error,
                  int *moved = nullptr);
  bool setEventWindow(const std::string &layerName, const std::string &state, int index, float from, float to,
                      float minWidth, std::string &error, int *moved = nullptr);
  // A point becomes a window that starts where it was; a window becomes a point at its start
  bool convertEvent(const std::string &layerName, const std::string &state, int index, bool toWindow,
                    std::string &error, int *moved = nullptr);
  bool renameEvent(const std::string &layerName, const std::string &state, int index, const std::string &name,
                   std::string &error);
  // Every event of the name `from` in the state
  bool renameEvents(const std::string &layerName, const std::string &state, const std::string &from,
                    const std::string &to, std::string &error);
  bool deleteEvent(const std::string &layerName, const std::string &state, int index, std::string &error);
  // Orders the events by their start (a point's moment, a window's from), stably; false when they are in order already
  bool sortEvents(const std::string &layerName, const std::string &state, int *index = nullptr);

private:
  nlohmann::ordered_json m_doc = nlohmann::ordered_json::object();
  nlohmann::ordered_json m_saved = nlohmann::ordered_json::object(); // the file as last opened or saved
  std::string m_file, m_asset;
  bool m_dirty = false;
  unsigned m_revision = 0, m_graphRevision = 0;

  // Records a change: the revisions move on, and the dirty flag is the document against the saved state
  void edited(bool graph);
  nlohmann::ordered_json *positionsOf(const std::string &layerName, bool create);
  void renameKey(nlohmann::ordered_json &object, const std::string &from, const std::string &to);
};
