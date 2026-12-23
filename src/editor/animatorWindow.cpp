// The editor's Animator window (View > Animator): a state machine file drawn as a node graph, one canvas per layer,
// with the parameters on the left and the selection's fields on the right. Every change goes to the document in place
// (editor/animatorDocument.h). A frame that changed the document is one undo step of kind "animator" (a drag or a text
// field is one step, closed when it is released). A change to what the machine runs reaches the running machines at
// once (AnimationSystem::replaceGraph) when the file is valid; node moves never do. The panels are in
// animatorCanvas.cpp, animatorSidebars.cpp and animatorTimeline.cpp.

#include "editor/editorUISystem.h"

#include "editor/animatorPanels.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "systems/animation/animationGraph.h"
#include "systems/animation/animationSystem.h"
#include <algorithm>
#include <utility>

namespace {
constexpr const char *kTitle = "Animator";
constexpr float kTimelineHeight = 120.0f; // the strip under the canvas, at zoom 1 (its scale too)
} // namespace

// Opens a file in the window (asking first about unsaved edits of the one shown)
void EditorUISystem::openAnimator(const std::string &asset, Entity preview) {
  if (m_animator.isOpen() && m_animator.dirty() && m_animator.asset() != asset) {
    m_animatorAsk = AnimatorAsk::Open;
    m_animatorNext = asset;
    m_animatorNextPreview = preview;
    m_showAnimator = true;
    m_animatorFocus = 4; // the question is asked in front of the window
    return;
  }
  if (m_animator.isOpen() && m_animator.asset() != asset)
    m_assetHistory.removeKind("animator"); // the steps are of the file that was open
  std::string error;
  if (!m_animator.open(EngineConfig::resolveAsset(asset), asset, error)) {
    m_animatorError = error;
    return;
  }
  m_animatorError.clear();
  m_animatorView = AnimatorView();
  if (preview >= 0)
    m_animatorView.preview = preview;
  m_showAnimator = true;
  m_animatorFocus = 4;
  m_animatorLiveRevision = static_cast<int>(m_animator.graphRevision());
  m_animatorInvalidRevision = -1;
  m_animatorSnapRevision = -1;
}

void EditorUISystem::toggleAnimator() {
  if (m_showAnimator)
    requestAnimatorClose();
  else
    m_showAnimator = true;
}

void EditorUISystem::requestAnimatorClose() {
  if (m_animator.isOpen() && m_animator.dirty()) {
    m_animatorAsk = AnimatorAsk::Close;
    return;
  }
  m_showAnimator = false;
  m_animator.close();
  m_assetHistory.removeKind("animator");
}

// The running machines take each edit that changes what they run (a node move never does), once the file is valid
void EditorUISystem::syncAnimatorGraph(Engine &engine) {
  if (!m_animator.isOpen() || static_cast<int>(m_animator.graphRevision()) == m_animatorLiveRevision)
    return;
  m_animatorLiveRevision = static_cast<int>(m_animator.graphRevision());
  if (m_animator.validate().empty())
    engine.getSystemManager().getSystem<AnimationSystem>().replaceGraph(
        m_animator.asset(), nlohmann::json::parse(m_animator.document().dump()));
}

// The question the window asks: unsaved edits when another file opens or the window closes, and an invalid save. Drawn
// also when the window is collapsed or its tab hidden: the question is about the file, not the window.
void EditorUISystem::renderAnimatorDialogs(Engine &engine) {
  if (m_animatorAsk == AnimatorAsk::None)
    return;
  AnimatorDocument &doc = m_animator;
  const AnimatorAsk ask = m_animatorAsk;
  const bool invalidAsk = ask == AnimatorAsk::Invalid;
  const char *title = invalidAsk ? "Animator: invalid file" : "Animator: unsaved changes";
  const std::string next = m_animatorNext;
  const Entity nextPreview = m_animatorNextPreview;
  if (!ImGui::IsPopupOpen(title))
    ImGui::OpenPopup(title);
  if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    return;
  bool close = false, leave = false, discard = false;
  if (invalidAsk) {
    ImGui::TextWrapped("The file does not load: %s", m_animatorInvalid.c_str());
    ImGui::TextWrapped(
        "Saved as it is, the running game keeps the last version that loaded (the error goes to the log).");
    if (ImGui::Button("Save anyway")) {
      std::string error;
      if (doc.save(error))
        close = true;
      else
        m_animatorError = error;
    }
  } else {
    ImGui::Text("%s has changes that are not saved.", doc.asset().c_str());
    if (ImGui::Button("Save")) {
      std::string error;
      if (doc.save(error))
        leave = true;
      else
        m_animatorError = error;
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
      m_assetHistory.removeKind("animator");
    }
    m_animatorAsk = AnimatorAsk::None;
    ImGui::CloseCurrentPopup();
    if (ask == AnimatorAsk::Open) {
      openAnimator(next, nextPreview);
    } else {
      m_showAnimator = false;
      doc.close();
      m_assetHistory.removeKind("animator");
    }
  } else if (close) {
    m_animatorAsk = AnimatorAsk::None;
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

// The undo step of a frame starts from the document as it was when the last change was seen. The copy is taken only
// when the document changed since the last copy (not every frame), and never while an edit is still held.
void EditorUISystem::keepAnimatorBefore() {
  AnimatorDocument &doc = m_animator;
  if (!m_assetHistory.editing() && m_animatorSnapRevision != static_cast<int>(doc.revision())) {
    m_animatorBefore = doc.document();
    m_animatorBeforeDirty = doc.dirty();
    m_animatorSnapRevision = static_cast<int>(doc.revision());
  }
}

// One undo step for what this frame changed: opened when the first change is seen (no step while an edit is held),
// closed by commitAssetEdit once no widget is held, so a drag or a typed name is one step. A pan changes nothing.
void EditorUISystem::beginAnimatorStep() {
  AnimatorDocument &doc = m_animator;
  if (!m_assetHistory.editing() && m_animatorSnapRevision >= 0 &&
      static_cast<int>(doc.revision()) != m_animatorSnapRevision && doc.document() != m_animatorBefore) {
    AssetHistory::Step step;
    step.kind = "animator";
    step.asset = doc.asset();
    step.before = m_animatorBefore;
    step.dirtyBefore = m_animatorBeforeDirty;
    m_assetHistory.beginEdit(step);
  }
}

// The file, Save and Revert, the layers, and what is wrong with the file
void EditorUISystem::renderAnimatorToolbar(AnimatorFrame &f) {
  AnimatorDocument &doc = f.doc;
  AnimatorView &view = f.view;
  ImGui::Text("%s%s", doc.asset().c_str(), doc.dirty() ? " *" : "");
  ImGui::SameLine();
  if (ImGui::SmallButton("Save")) {
    if (m_animatorInvalid.empty()) {
      std::string error;
      if (!doc.save(error))
        m_animatorError = error;
      else
        m_animatorError.clear();
    } else {
      m_animatorAsk = AnimatorAsk::Invalid;
    }
  }
  ImGui::SameLine();
  if (ImGui::SmallButton("Revert") && doc.dirty()) {
    std::string error;
    if (doc.revert(error)) {
      f.animation.forgetGraph(doc.asset());
      m_assetHistory.removeKind("animator");
      m_animatorError.clear();
    } else {
      m_animatorError = error;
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
  if (!m_animatorError.empty())
    ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "%s", m_animatorError.c_str());
  else if (!m_animatorInvalid.empty())
    ImGui::TextWrapped("The file does not load: %s", m_animatorInvalid.c_str());
}

void EditorUISystem::renderAnimatorWindow(Engine &engine, SystemManager &systemManager,
                                          ComponentManager &componentManager) {
  AnimatorView &view = m_animatorView;
  // Opened from a menu, a button or a double click: it comes to the front of the tab it sits in
  if (!m_animatorWasOpen)
    m_animatorFocus = 4;
  const bool justOpened = m_animatorFocus > 0;
  if (justOpened)
    --m_animatorFocus;
  m_animatorWasOpen = true;
  bool open = true;
  if (!ImGui::Begin(kTitle, &open)) {
    ImGui::End();
    if (justOpened)
      ImGui::SetWindowFocus(kTitle);
    if (!open)
      requestAnimatorClose();
    m_animatorKeys = false;
    renderAnimatorDialogs(engine); // drawn even when the tab is hidden, so an Open in Animator is never dead
    return;
  }
  if (!open)
    requestAnimatorClose();
  if (!m_animator.isOpen()) {
    ImGui::TextWrapped(
        "No file open. Open one from Properties (Animation State Machine > Open in Animator) or double-click "
        "it in Assets.");
    renderAnimatorDialogs(engine);
    ImGui::End();
    return;
  }

  AnimatorDocument &doc = m_animator;
  keepAnimatorBefore();
  // What is wrong with the file is looked for again only when the graph changed (positions never change it)
  if (m_animatorInvalidRevision != static_cast<int>(doc.graphRevision())) {
    m_animatorInvalid = doc.validate();
    m_animatorInvalidRevision = static_cast<int>(doc.graphRevision());
  }

  AnimatorFrame f{engine, systemManager.getSystem<AnimationSystem>(), doc, view, m_animatorError};
  f.scale = ImGui::GetFontSize() / 13.0f;
  // The machine the canvas follows: the preview entity while it has one (Open in Animator keeps it)
  f.machine = view.preview >= 0 ? componentManager.tryGet<AnimationStateMachine>(view.preview) : nullptr;
  if (!f.machine)
    view.preview = -1;
  if (view.preview >= 0) {
    f.clips = engine.getAnimationClips(view.preview);
    f.bones = engine.getAnimationBones(view.preview);
  }

  renderAnimatorToolbar(f);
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
  m_animatorKeys = f.ownsKeys; // the editor's own shortcuts (Delete, Ctrl+C...) leave these keys alone
  splitterHandle("##animator-split-right", view.rightWidth, rightWidth, -1.0f);
  drawAnimatorInspector(f, ImVec2(rightWidth, -timelineSpace));
  drawAnimatorTimeline(f, timelineHeight);

  beginAnimatorStep();
  renderAnimatorDialogs(engine);
  ImGui::End();
}
