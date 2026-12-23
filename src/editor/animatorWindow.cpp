// The editor's Animator window (View > Animator): a state machine file drawn as a node graph, one canvas per layer,
// with the parameters on the left and the selection's fields on the right. Every change goes to the document in place
// (editor/animatorDocument.h). A frame that changed the document is one undo step of kind "animator" (a drag or a text
// field is one step, closed when it is released). A change to what the machine runs reaches the running machines at
// once (AnimationSystem::replaceGraph) when the file is valid; node moves never do. The panels are in
// animatorCanvas.cpp, animatorSidebars.cpp and animatorTimeline.cpp.

#include "editor/animatorWindow.h"
#include "editor/animatorPanels.h"
#include "editor/assetHistory.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "foundation/logger.h"
#include "systems/animation/animationGraph.h"
#include "systems/animation/animationSystem.h"
#include <algorithm>
#include <exception>
#include <imgui/imgui_internal.h>
#include <utility>

namespace {
constexpr const char *kTitle = "Animator";
constexpr float kTimelineHeight = 120.0f; // the strip under the canvas, at zoom 1 (its scale too)
} // namespace

// Opens a file in the window (asking first about unsaved edits of the one shown)
void AnimatorWindow::open(const std::string &asset, Entity preview) {
  if (m_document.isOpen() && m_document.dirty() && m_document.asset() != asset) {
    m_ask = Ask::Open;
    m_next = asset;
    m_nextPreview = preview;
    m_shown = true;
    m_focus = 4; // the question is asked in front of the window
    return;
  }
  if (m_document.isOpen() && m_document.asset() != asset)
    m_history.removeKind("animator"); // the steps are of the file that was open
  std::string error;
  if (!m_document.open(EngineConfig::resolveAsset(asset), asset, error)) {
    m_error = error;
    return;
  }
  m_error.clear();
  m_view = AnimatorView();
  if (preview >= 0)
    m_view.preview = preview;
  m_shown = true;
  m_focus = 4;
  m_liveRevision = static_cast<int>(m_document.graphRevision());
  m_invalidRevision = -1;
  m_snapRevision = -1;
}

// The document as an undo step, or a redo, leaves it (the running machines follow in syncGraph)
void AnimatorWindow::restore(const nlohmann::ordered_json &document) {
  m_document.restore(document);
  m_view.event = -1; // its index may name another event in the restored list
  m_view.eventDrag = AnimatorView::EventDrag::None;
}

void AnimatorWindow::toggle() {
  if (m_shown)
    requestClose();
  else
    m_shown = true;
}

void AnimatorWindow::requestClose() {
  if (m_document.isOpen() && m_document.dirty()) {
    m_ask = Ask::Close;
    return;
  }
  m_shown = false;
  m_document.close();
  m_history.removeKind("animator");
}

// The running machines take each edit that changes what they run (a node move never does), once the file is valid
void AnimatorWindow::syncGraph(Engine &engine) {
  if (!m_document.isOpen() || static_cast<int>(m_document.graphRevision()) == m_liveRevision)
    return;
  m_liveRevision = static_cast<int>(m_document.graphRevision());
  if (m_document.validate().empty())
    engine.getSystemManager().getSystem<AnimationSystem>().replaceGraph(
        m_document.asset(), nlohmann::json::parse(m_document.document().dump()));
}

// The question the window asks: unsaved edits when another file opens or the window closes, and an invalid save. Drawn
// also when the window is collapsed or its tab hidden: the question is about the file, not the window.
void AnimatorWindow::drawDialogs(Engine &engine) {
  if (m_ask == Ask::None)
    return;
  AnimatorDocument &doc = m_document;
  const Ask ask = m_ask;
  const bool invalidAsk = ask == Ask::Invalid;
  const char *title = invalidAsk ? "Animator: invalid file" : "Animator: unsaved changes";
  const std::string next = m_next;
  const Entity nextPreview = m_nextPreview;
  if (!ImGui::IsPopupOpen(title))
    ImGui::OpenPopup(title);
  if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    return;
  bool close = false, leave = false, discard = false;
  if (invalidAsk) {
    ImGui::TextWrapped("The file does not load: %s", m_invalid.c_str());
    ImGui::TextWrapped(
        "Saved as it is, the running game keeps the last version that loaded (the error goes to the log).");
    if (ImGui::Button("Save anyway")) {
      std::string error;
      if (doc.save(error))
        close = true;
      else
        m_error = error;
    }
  } else {
    ImGui::Text("%s has changes that are not saved.", doc.asset().c_str());
    if (ImGui::Button("Save")) {
      std::string error;
      if (doc.save(error))
        leave = true;
      else
        m_error = error;
    }
    ImGui::SameLine();
    if (ImGui::Button("Discard")) {
      leave = true;
      discard = true;
    }
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel"))
    close = true;
  if (leave) {
    if (discard) {
      std::string error;
      doc.revert(error);
      engine.getSystemManager().getSystem<AnimationSystem>().forgetGraph(doc.asset());
      m_history.removeKind("animator");
    }
    m_ask = Ask::None;
    ImGui::CloseCurrentPopup();
    if (ask == Ask::Open) {
      open(next, nextPreview);
    } else {
      m_shown = false;
      doc.close();
      m_history.removeKind("animator");
    }
  } else if (close) {
    m_ask = Ask::None;
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

// The undo step of a frame starts from the document as it was when the last change was seen. The copy is taken only
// when the document changed since the last copy (not every frame), and never while an edit is still held.
void AnimatorWindow::keepBefore() {
  AnimatorDocument &doc = m_document;
  if (!m_history.editing() && m_snapRevision != static_cast<int>(doc.revision())) {
    m_before = doc.document();
    m_beforeDirty = doc.dirty();
    m_snapRevision = static_cast<int>(doc.revision());
  }
}

// One undo step for what this frame changed: opened when the first change is seen (no step while an edit is held),
// closed by commitAssetEdit once no widget is held, so a drag or a typed name is one step. A pan changes nothing.
void AnimatorWindow::beginStep() {
  AnimatorDocument &doc = m_document;
  if (!m_history.editing() && m_snapRevision >= 0 && static_cast<int>(doc.revision()) != m_snapRevision &&
      doc.document() != m_before) {
    AssetHistory::Step step;
    step.kind = "animator";
    step.asset = doc.asset();
    step.before = m_before;
    step.dirtyBefore = m_beforeDirty;
    m_history.beginEdit(step);
  }
}

// The file, Save and Revert, the layers, and what is wrong with the file
void AnimatorWindow::drawToolbar(AnimatorFrame &f) {
  AnimatorDocument &doc = f.doc;
  AnimatorView &view = f.view;
  ImGui::Text("%s%s", doc.asset().c_str(), doc.dirty() ? " *" : "");
  ImGui::SameLine();
  if (ImGui::SmallButton("Save")) {
    if (m_invalid.empty()) {
      std::string error;
      if (!doc.save(error))
        m_error = error;
      else
        m_error.clear();
    } else {
      m_ask = Ask::Invalid;
    }
  }
  ImGui::SameLine();
  if (ImGui::SmallButton("Revert") && doc.dirty()) {
    std::string error;
    if (doc.revert(error)) {
      f.animation.forgetGraph(doc.asset());
      m_history.removeKind("animator");
      m_error.clear();
    } else {
      m_error = error;
    }
  }
  ImGui::SameLine();
  ImGui::TextDisabled("|");
  for (const std::string &name : doc.layerNames()) {
    ImGui::SameLine();
    if (ImGui::RadioButton(name.c_str(), view.layer == name) && view.layer != name) {
      view.layer = name;
      view.framed = false;
      view.selection = AnimatorView::Selection::None;
      view.linkFrom.clear();
    }
  }
  ImGui::SameLine();
  if (ImGui::SmallButton("+ Layer")) {
    const std::string name = "layer " + std::to_string(doc.layerNames().size());
    std::string error;
    if (f.report(doc.addLayer(name, error), error)) {
      view.layer = name;
      view.framed = false;
    }
  }
  ImGui::SameLine();
  if (ImGui::SmallButton("Frame all"))
    view.framed = false;
  ImGui::SameLine();
  if (ImGui::SmallButton(view.timelineOpen ? "Hide timeline" : "Timeline"))
    view.timelineOpen = !view.timelineOpen;
  if (!m_error.empty())
    ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "%s", m_error.c_str());
  else if (!m_invalid.empty())
    ImGui::TextWrapped("The file does not load: %s", m_invalid.c_str());
}

void AnimatorWindow::draw(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager) {
  if (!m_shown) {
    releaseKeys();
    return;
  }
  // The file may have been edited by hand: a value of a type the window does not expect throws. The window then drops
  // its document and the stack ImGui keeps is rewound, the editor going on
  ImGuiErrorRecoveryState recovery;
  ImGui::ErrorRecoveryStoreState(&recovery);
  try {
    drawWindow(engine, systemManager, componentManager);
  } catch (const std::exception &error) {
    ImGuiIO &io = ImGui::GetIO();
    const bool asserts = io.ConfigErrorRecoveryEnableAssert;
    io.ConfigErrorRecoveryEnableAssert = false;
    ImGui::ErrorRecoveryTryToRecoverState(&recovery);
    io.ConfigErrorRecoveryEnableAssert = asserts;
    LOG_E("[Editor] The Animator could not show %s: %s", m_document.file().c_str(), error.what());
    m_error = "could not show " + m_document.file() + ": " + error.what();
    m_document.close();
    releaseKeys();
  }
}

void AnimatorWindow::drawWindow(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager) {
  AnimatorView &view = m_view;
  // Opened from a menu, a button or a double click: it comes to the front of the tab it sits in
  if (!m_wasOpen)
    m_focus = 4;
  const bool justOpened = m_focus > 0;
  if (justOpened)
    --m_focus;
  m_wasOpen = true;
  bool open = true;
  if (!ImGui::Begin(kTitle, &open)) {
    ImGui::End();
    if (justOpened)
      ImGui::SetWindowFocus(kTitle);
    if (!open)
      requestClose();
    m_keys = false;
    drawDialogs(engine); // drawn even when the tab is hidden, so an Open in Animator is never dead
    return;
  }
  if (!open)
    requestClose();
  if (!m_document.isOpen()) {
    ImGui::TextWrapped(
        "No file open. Open one from Properties (Animation State Machine > Open in Animator) or double-click "
        "it in Assets.");
    drawDialogs(engine);
    ImGui::End();
    return;
  }

  AnimatorDocument &doc = m_document;
  keepBefore();
  // What is wrong with the file is looked for again only when the graph changed (positions never change it)
  if (m_invalidRevision != static_cast<int>(doc.graphRevision())) {
    m_invalid = doc.validate();
    m_invalidRevision = static_cast<int>(doc.graphRevision());
  }

  AnimatorFrame f{engine, systemManager.getSystem<AnimationSystem>(), doc, view, m_error};
  f.scale = ImGui::GetFontSize() / 13.0f;
  // The machine the canvas follows: the preview entity while it has one (Open in Animator keeps it)
  f.machine = view.preview >= 0 ? componentManager.tryGet<AnimationStateMachine>(view.preview) : nullptr;
  if (!f.machine)
    view.preview = -1;
  if (view.preview >= 0) {
    f.clips = engine.getAnimationClips(view.preview);
    f.bones = engine.getAnimationBones(view.preview);
  }

  drawToolbar(f);
  if (!doc.layer(view.layer))
    view.layer = AnimationGraph::kBaseLayer;
  f.layer = view.layer;
  const float scale = f.scale;

  // The three columns: the sidebars take a fifth of the width each (between their minimum and maximum), the canvas the
  // rest
  const float available = ImGui::GetContentRegionAvail().x;
  // Each sidebar can be dragged wider or narrower by the splitter beside it (kept while the editor runs)
  const float splitter = 6.0f * scale;
  const float automatic = std::clamp(available * 0.2f, 170.0f * scale, 280.0f * scale);
  const float most = std::max(120.0f * scale, available * 0.4f);
  const float leftWidth = std::clamp(view.leftWidth > 0.0f ? view.leftWidth : automatic, 120.0f * scale, most);
  const float rightWidth = std::clamp(view.rightWidth > 0.0f ? view.rightWidth : automatic, 120.0f * scale, most);
  const float canvasWidth = std::max(200.0f * scale, available - leftWidth - rightWidth - 2.0f * splitter);
  // The timeline takes the bottom strip of the full width when it is shown (its spacing included); in a short panel it
  // gives up height so the canvas keeps at least about half of it
  const float timelineHeight =
      std::min(kTimelineHeight * scale, std::max(60.0f * scale, ImGui::GetContentRegionAvail().y * 0.45f));
  const float timelineSpace = view.timelineOpen ? timelineHeight + ImGui::GetStyle().ItemSpacing.y : 0.0f;
  // A splitter: a thin handle the height of the columns; dragging it moves `width` (sign: which way widens it)
  auto splitterHandle = [&](const char *id, float &width, float current, float sign) {
    ImGui::SameLine(0.0f, 0.0f);
    const float height = std::max(1.0f, ImGui::GetContentRegionAvail().y - timelineSpace);
    ImGui::InvisibleButton(id, ImVec2(splitter, height));
    if (ImGui::IsItemHovered() || ImGui::IsItemActive())
      ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    if (ImGui::IsItemActive())
      width = std::clamp(current + sign * ImGui::GetIO().MouseDelta.x, 120.0f * scale, most);
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
      width = 0.0f; // back to the default
    const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
    ImGui::GetWindowDrawList()->AddLine(
        ImVec2((min.x + max.x) * 0.5f, min.y + 4.0f * scale), ImVec2((min.x + max.x) * 0.5f, max.y - 4.0f * scale),
        ImGui::IsItemActive() || ImGui::IsItemHovered() ? IM_COL32(120, 160, 220, 255) : IM_COL32(70, 72, 80, 255));
    ImGui::SameLine(0.0f, 0.0f);
  };

  drawAnimatorParams(f, ImVec2(leftWidth, -timelineSpace));
  splitterHandle("##animator-split-left", view.leftWidth, leftWidth, 1.0f);
  drawAnimatorCanvas(f, ImVec2(canvasWidth, -timelineSpace));
  m_keys = f.ownsKeys; // the editor's own shortcuts (Delete, Ctrl+C...) leave these keys alone
  splitterHandle("##animator-split-right", view.rightWidth, rightWidth, -1.0f);
  drawAnimatorInspector(f, ImVec2(rightWidth, -timelineSpace));
  drawAnimatorTimeline(f, timelineHeight);

  beginStep();
  drawDialogs(engine);
  ImGui::End();
}
