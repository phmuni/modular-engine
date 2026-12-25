// What is selected and what is done to it: clicks and the marquee in the Game view, clicks in the lists, copy, paste,
// duplicate, delete and rename.

#include "editor/editorUISystem.h"
#include "editor/hierarchyBounds.h"

#include "components/camera.h"
#include "components/decal.h"
#include "components/hidden.h"
#include "components/light.h"
#include "components/model.h"
#include "components/name.h"
#include "components/parent.h"
#include "components/transform.h"
#include "engine/engine.h"
#include "foundation/ecs/componentManager.h"
#include "foundation/logger.h"
#include "rendering/resources/mesh.h"
#include "systems/app/cameraSystem.h"
#include "systems/app/stateSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/sceneSerializer.h"
#include "systems/scene/sceneSystem.h"
#include "systems/scene/transformSystem.h"

#include <ImGuizmo.h> // after imgui.h, which it does not include itself
#include <RmlUi/Core/Context.h>
#include <SDL3/SDL_clipboard.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <glm/glm.hpp>
#include <imgui/imgui.h>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

void EditorUISystem::handleEditShortcuts(Engine &engine, SystemManager &systemManager,
                                         ComponentManager &componentManager) {
  const ImGuiIO &io = ImGui::GetIO();
  if (m_deleteRequested) {
    m_deleteRequested = false;
    deleteSelected(engine, systemManager, componentManager);
  }
  if (io.WantTextInput || io.KeyAlt || systemManager.getSystem<CameraSystem>().isNavigating())
    return;
  if (m_animator.ownsKeys() || m_shaderGraph.ownsKeys() || m_ui.ownsKeys() || m_behavior.ownsKeys())
    return; // the canvases of these windows take Delete (and Ctrl+C/V/D) for their own selection
  // Escape leaves "Edit in viewport" as its button does; a menu, a popup, a drag or the game being played has it first
  if (viewportEditOn() && ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !engine.editing().isTesting() &&
      !ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsAnyItemActive() &&
      !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
    stopViewportEdit();
  if (io.KeyCtrl && !io.KeyShift) {
    if (ImGui::IsKeyPressed(ImGuiKey_D, false))
      duplicateSelected(engine, systemManager, componentManager);
    else if (ImGui::IsKeyPressed(ImGuiKey_C, false))
      copySelected(systemManager, componentManager);
    else if (ImGui::IsKeyPressed(ImGuiKey_V, false))
      pasteClipboard(engine, systemManager, componentManager);
  } else if (!io.KeyCtrl && !io.KeyShift) {
    // A scene or an area, selected in the Scene Explorer
    const EntityManager &entities = engine.getEntityManager();
    const EntityManager::Scene *active = entities.findScene(entities.activeScene());
    const bool areaSelected =
        active && m_selectedSceneArea >= 0 && m_selectedSceneArea < static_cast<int>(active->world.areas.size());
    const EntityManager::Scene *scene = m_selectedSceneId != -1 ? entities.findScene(m_selectedSceneId) : nullptr;
    const std::string selectedFile = areaSelected ? active->world.areas[m_selectedSceneArea].scene
                                     : scene      ? scene->path
                                                  : std::string();
    const bool popup = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
    if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false)) {
      if (areaSelected && m_selection.empty()) {
        if (m_explorerFocused && !popup)
          m_scenes.deleteAreaLater(selectedFile);
      } else {
        deleteSelected(engine, systemManager, componentManager);
      }
    } else if ((ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) &&
               m_explorerFocused && m_selection.empty() && !selectedFile.empty() && !engine.editing().isTesting() &&
               !popup)
      openRenameScene(selectedFile);
    else if ((ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) &&
             m_explorerFocused && m_renamingEntity == -1 && selectedEntity != -1 && !engine.editing().isTesting() &&
             !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
      beginRename(componentManager, selectedEntity);
    else if (ImGui::IsKeyPressed(ImGuiKey_F, false) && selectedEntity != -1)
      focusEntity(engine, systemManager, componentManager, selectedEntity);
  }
}

void EditorUISystem::beginRename(ComponentManager &componentManager, Entity entity) {
  m_renamingEntity = entity;
  m_renameFocus = true;
  const Name *name = componentManager.tryGet<Name>(entity);
  const std::string current = name ? name->name : "";
  std::snprintf(m_renameBuf, sizeof(m_renameBuf), "%s", current.c_str());
}

void EditorUISystem::focusEntity(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager,
                                 Entity entity) {
  if (!engine.editing().isFrozen()) // while the game runs, the camera is the game's
    return;
  Camera *cam = systemManager.getSystem<CameraSystem>().movableView();
  if (!cam || entity == -1 || !engine.getEntityManager().isAlive(entity))
    return;
  glm::vec3 target(0.0f);
  float radius = 1.5f;
  if (const Transform *t = componentManager.tryGet<Transform>(entity)) {
    glm::vec3 bmin(0.0f), bmax(0.0f);
    if (hierarchyBounds(systemManager, componentManager, entity, bmin, bmax, true)) {
      const glm::mat4 m = systemManager.getSystem<TransformSystem>().calculateModelMatrix(*t);
      target = glm::vec3(m * glm::vec4((bmin + bmax) * 0.5f, 1.0f));
      const glm::vec3 halfExtents = (bmax - bmin) * 0.5f * glm::abs(t->scale);
      radius = std::max(glm::length(halfExtents), 0.5f);
    } else {
      target = t->position;
    }
  } else if (const Camera *otherCam = componentManager.tryGet<Camera>(entity)) {
    target = otherCam->position;
  } else {
    return;
  }
  const float dist = std::clamp(radius * 2.8f, 3.0f, 60.0f);
  glm::vec3 dir =
      glm::length(cam->front) > 1e-4f ? glm::normalize(cam->front) : glm::normalize(glm::vec3(0.4f, -0.35f, -0.85f));
  systemManager.getSystem<CameraSystem>().editorTookCamera(); // or a CameraRig would put it back
  cam->lookAt(target - dir * dist, target);
}

bool EditorUISystem::isSelected(Entity entity) const {
  return std::find(m_selection.begin(), m_selection.end(), entity) != m_selection.end();
}

void EditorUISystem::setSelection(std::vector<Entity> entities) {
  m_selectedSceneArea = -1;
  m_environmentSelected = false;
  m_selectedSceneId = -1; // an entity (or none) takes the selection from the scene; a click on an entity takes the
                          // gizmo back from the selected streaming area
  m_selection.clear();
  for (Entity entity : entities)
    if (entity != -1 && !isSelected(entity))
      m_selection.push_back(entity);
  const Entity previous = selectedEntity;
  selectedEntity = m_selection.empty() ? -1 : m_selection.back();
  if (selectedEntity != previous) {
    stopViewportEdit(); // the handles are for the entity they were turned on for, not the next one with a Joint
    // A face being resized belongs to the entity that was selected: let go, or the edit's undo step never closes
    m_gizmo.letGo();
  }
}

void EditorUISystem::selectOnly(Entity entity) {
  setSelection(entity == -1 ? std::vector<Entity>{} : std::vector<Entity>{entity});
  m_selectionAnchor = entity;
}

void EditorUISystem::selectAndReveal(Entity entity) {
  selectOnly(entity);
  m_scrollToSelection = true;
}

void EditorUISystem::toggleSelected(Entity entity) {
  std::vector<Entity> entities = m_selection;
  auto it = std::find(entities.begin(), entities.end(), entity);
  if (it != entities.end())
    entities.erase(it);
  else
    entities.push_back(entity); // the one just added is the primary
  setSelection(std::move(entities));
  m_selectionAnchor = entity;
}

// Pasted and duplicated entities are scene entities (saved), even when the editor opened over a running game
std::vector<Entity> EditorUISystem::pasteIntoScene(Engine &engine, SceneSerializer &serializer,
                                                   const std::string &text) {
  EntityManager &entities = engine.getEntityManager();
  const bool wasRuntime = entities.creatingRuntime();
  entities.setCreatingRuntime(false);
  std::vector<Entity> created = serializer.pasteFromJson(text);
  entities.setCreatingRuntime(wasRuntime);
  return created;
}

void EditorUISystem::pruneSelection(const EntityManager &entityManager) {
  m_selection.erase(std::remove_if(m_selection.begin(), m_selection.end(),
                                   [&](Entity entity) { return !entityManager.isAlive(entity); }),
                    m_selection.end());
  selectedEntity = m_selection.empty() ? -1 : m_selection.back();
  if (m_selectionAnchor != -1 && !entityManager.isAlive(m_selectionAnchor))
    m_selectionAnchor = -1;
  // Other remembered entities: a rename left open on a row that is gone would block the Explorer's shortcuts
  if (m_renamingEntity != -1 && !entityManager.isAlive(m_renamingEntity))
    m_renamingEntity = -1;
  m_prefabs.forgetDead(entityManager);
}

std::vector<Entity> EditorUISystem::selectionRoots(ComponentManager &componentManager) const {
  std::vector<Entity> roots;
  for (Entity entity : m_selection) {
    bool covered = false;
    Entity at = entity;
    for (int guard = 0; guard < 256 && !covered; ++guard) {
      const Parent *parent = componentManager.tryGet<Parent>(at);
      if (!parent)
        break;
      at = parent->entity;
      covered = isSelected(at);
    }
    if (!covered)
      roots.push_back(entity);
  }
  return roots;
}

void EditorUISystem::clickInList(Entity entity, const std::vector<Entity> &order, bool toggleOff) {
  const ImGuiIO &io = ImGui::GetIO();
  if (io.KeyCtrl) {
    toggleSelected(entity);
    return;
  }
  if (io.KeyShift && m_selectionAnchor != -1) {
    const auto from = std::find(order.begin(), order.end(), m_selectionAnchor);
    const auto to = std::find(order.begin(), order.end(), entity);
    if (from != order.end() && to != order.end()) {
      std::vector<Entity> range =
          from <= to ? std::vector<Entity>(from, to + 1)
                     : std::vector<Entity>(std::make_reverse_iterator(from + 1), std::make_reverse_iterator(to));
      // the one clicked is the primary, the last
      range.erase(std::remove(range.begin(), range.end(), entity), range.end());
      range.push_back(entity);
      setSelection(std::move(range)); // the anchor stays, so the range can be changed
      return;
    }
  }
  if (toggleOff && m_selection.size() == 1 && m_selection.front() == entity)
    selectOnly(-1);
  else
    selectOnly(entity);
}

// The scene is not edited while testing: the snapshot taken at Play brings it back on Stop, and no undo step is kept
void EditorUISystem::duplicateSelected(Engine &engine, SystemManager &systemManager,
                                       ComponentManager &componentManager) {
  if (engine.editing().isTesting())
    return;
  const std::vector<Entity> roots = selectionRoots(componentManager);
  if (roots.empty())
    return;
  auto &serializer = systemManager.getSystem<SceneSerializer>();
  auto &transformSystem = systemManager.getSystem<TransformSystem>();
  const std::string text = serializer.copyToJson(roots);
  if (text.empty())
    return;
  std::vector<Entity> parents;
  for (Entity root : roots)
    parents.push_back(transformSystem.getParent(componentManager, root));
  std::vector<int> scenes;
  for (Entity root : roots)
    scenes.push_back(engine.getEntityManager().sceneOf(root));
  engine.editing().beginCheckpoint();
  const std::vector<Entity> created = pasteIntoScene(engine, serializer, text);
  // The copies of the roots are the created entities with no parent, in the order of the roots
  std::vector<Entity> copies;
  for (Entity entity : created)
    if (!componentManager.has<Parent>(entity))
      copies.push_back(entity);
  EntityManager &entities = engine.getEntityManager();
  for (size_t i = 0; i < copies.size() && i < roots.size(); ++i) {
    // A copy lives where its original does: a Game prop stays in the Game, an area's in the area (a copy of a running
    // entity, which has no scene, goes to the active one)
    entities.setSceneOf(copies[i], scenes[i]);
    for (Entity descendant : transformSystem.getDescendants(componentManager, copies[i]))
      entities.setSceneOf(descendant, scenes[i]);
    if (parents[i] != -1)
      transformSystem.setParent(componentManager, copies[i], parents[i]);
    if (Name *name = componentManager.tryGet<Name>(copies[i]))
      name->name += " (1)";
  }
  if (!copies.empty()) {
    setSelection(copies);
    m_scrollToSelection = true;
  }
  engine.editing().endCheckpoint();
}

void EditorUISystem::copySelected(SystemManager &systemManager, ComponentManager &componentManager) {
  const std::vector<Entity> roots = selectionRoots(componentManager);
  if (roots.empty())
    return;
  const std::string text = systemManager.getSystem<SceneSerializer>().copyToJson(roots);
  if (!text.empty() && !SDL_SetClipboardText(text.c_str()))
    LOG_W("[Editor] Could not copy to the clipboard: %s", SDL_GetError());
}

void EditorUISystem::pasteClipboard(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager) {
  if (engine.editing().isTesting() || !SDL_HasClipboardText())
    return;
  char *clipboard = SDL_GetClipboardText();
  if (!clipboard)
    return;
  const std::string text = clipboard;
  SDL_free(clipboard);
  // Anything else on the clipboard is not for the editor
  if (text.find("keep-scene") == std::string::npos)
    return;
  engine.editing().beginCheckpoint();
  const std::vector<Entity> created = pasteIntoScene(engine, systemManager.getSystem<SceneSerializer>(), text);
  if (created.empty()) {
    LOG_W("[Editor] The clipboard does not hold entities to paste");
  } else {
    std::vector<Entity> pasted;
    for (Entity entity : created)
      if (!componentManager.has<Parent>(entity))
        pasted.push_back(entity);
    setSelection(pasted);
    m_scrollToSelection = true;
  }
  engine.editing().endCheckpoint();
}

void EditorUISystem::deleteSelected(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager) {
  if (m_selection.empty() || engine.editing().isTesting())
    return;
  const std::vector<Entity> roots = selectionRoots(componentManager); // their descendants go with them
  engine.editing().beginCheckpoint();
  for (Entity root : roots)
    systemManager.getSystem<SceneSystem>().destroyEntity(root);
  selectOnly(-1);
  engine.editing().endCheckpoint();
}

void EditorUISystem::entityContextMenu(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager,
                                       Entity entity) {
  if (!ImGui::BeginPopupContextItem())
    return;
  if (!isSelected(entity)) // right-clicking one of several keeps them all
    selectOnly(entity);
  const bool testing = engine.editing().isTesting();
  if (ImGui::BeginMenu("Add Child", !testing)) {
    renderCreateEntityMenuItems(engine, systemManager, componentManager, entity);
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem("Create Far Model for This Group", nullptr, false,
                      !testing && farModelGroupAllowed(engine, entity) &&
                          !systemManager.getSystem<TransformSystem>().getChildren(componentManager, entity).empty()))
    createFarModel(engine, systemManager, entity, std::string());
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("A Far Model inside this entity, standing for the models under it\n"
                      "(needs children; not in a Far Model or an entity the running game made)");
  if (ImGui::MenuItem("Focus", "F", false, engine.editing().isFrozen()))
    focusEntity(engine, systemManager, componentManager, entity);
  if (ImGui::MenuItem("Rename", "Enter", false, !testing))
    beginRename(componentManager, entity);
  if (ImGui::MenuItem("Save as Prefab...", nullptr, false, !testing))
    openSavePrefab(engine, entity);
  ImGui::Separator();
  if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, !testing))
    duplicateSelected(engine, systemManager, componentManager);
  if (ImGui::MenuItem("Copy", "Ctrl+C"))
    copySelected(systemManager, componentManager);
  if (ImGui::MenuItem("Paste", "Ctrl+V", false, !testing))
    pasteClipboard(engine, systemManager, componentManager);
  ImGui::Separator();
  if (ImGui::MenuItem("Delete", "Del", false, !testing))
    m_deleteRequested = true;
  ImGui::EndPopup();
}

void EditorUISystem::handleClickSelection(Engine &engine, SystemManager &systemManager,
                                          ComponentManager &componentManager) {
  const ImGuiIO &io = ImGui::GetIO();
  if (!m_viewForEditor) { // the game is playing: its clicks are its own
    m_marquee.active = false;
    return;
  }
  if (m_terrain.brushOut()) { // a brush has the view's clicks
    m_marquee.active = false;
    return;
  }
  updateMarquee(engine, systemManager, componentManager);
  if (!ImGui::IsMouseClicked(ImGuiMouseButton_Left) || mouseOnPanels() ||
      systemManager.getSystem<StateSystem>().isToggled(Toggle::CursorLock))
    return;
  // A marker is only under the cursor when the gizmo is not, though it may claim the press itself
  if (m_gizmo.takesPress() && !m_markerHovered)
    return; // the click grabs the gizmo or a resize handle
  if (const Rml::Context *gameUI = engine.uiContext(); gameUI && gameUI->IsMouseInteracting())
    return; // a button of the game's UI (a pause menu over the scene) is not a pick of what is behind it
  if (m_markerHovered) {
    pressMarker(*m_markerHovered);
    return;
  }
  const glm::vec2 mouse(io.MousePos.x, io.MousePos.y);
  auto hit = engine.pickModel(viewMouse());
  if (hit) {
    // A decal is where its picture is: a click on the surface inside its box picks it (the smallest, of several)
    float smallest = std::numeric_limits<float>::max();
    componentManager.forEachComponent<Decal>([&](Entity entity, Decal &decal) {
      const Transform *transform = componentManager.tryGet<Transform>(entity);
      if (!transform || componentManager.has<Hidden>(entity))
        return;
      const glm::mat4 box = TransformSystem::calculateModelMatrix(*transform) *
                            glm::scale(glm::mat4(1.0f), glm::vec3(decal.size.x, decal.depth, decal.size.y));
      const float volume = std::abs(glm::determinant(glm::mat3(box)));
      if (!(volume > 1e-12f) || volume >= smallest)
        return;
      const glm::vec3 inside = glm::vec3(glm::inverse(box) * glm::vec4(hit->point, 1.0f));
      if (glm::all(glm::lessThanEqual(glm::abs(inside), glm::vec3(0.5f)))) {
        smallest = volume;
        hit->entity = entity;
      }
    });
    m_marquee.active = false;
    // As in Unity: the first click picks the whole object (the root of the hierarchy of the model hit, e.g. the
    // character and not its mesh); a click on an object already selected goes one level down, towards the model hit.
    // The step down happens when the button is up without a drag, so a press on a selected object still drags it.
    // With Move, a press on a model may be the start of a drag by its body (see TransformGizmo::pressBody). Pressing
    // one of several selected models keeps the selection until the button is up without a drag, so the drag moves all.
    const ClickPick pick = clickPick(engine, hit->entity);
    const bool grabbing = m_gizmo.operation() == TransformGizmo::Operation::Move;
    Entity collapseTo = -1;
    if (io.KeyCtrl)
      toggleSelected(pick.selected != -1 ? pick.next : pick.root); // Ctrl/Cmd adds or removes
    else if (pick.selected != -1) {
      if (grabbing)
        collapseTo = pick.next;
      else
        selectOnly(pick.next);
    } else
      selectOnly(pick.root);
    const Entity target = isSelected(pick.next) ? pick.next : pick.selected != -1 ? pick.selected : pick.root;
    m_scrollToSelection = isSelected(target);
    if (grabbing && isSelected(target))
      m_gizmo.pressBody(hit->point, collapseTo);
  } else {
    // Empty space: clears (unless adding), and may start a box
    if (!io.KeyCtrl)
      selectOnly(-1);
    m_marquee = {true, false, mouse};
  }
}

// What a click on a model picks: the root of its hierarchy, and, when the model or one of its parents is selected
// already, the deepest selected one and the next level under it towards the model (the model itself at the bottom)
EditorUISystem::ClickPick EditorUISystem::clickPick(Engine &engine, Entity hit) const {
  std::vector<Entity> path{hit}; // the model, then its parents up to the root
  for (Entity up = engine.entity(hit).parent().id(); up != -1 && path.size() < 256;
       up = engine.entity(up).parent().id())
    path.push_back(up);
  ClickPick pick;
  pick.root = path.back();
  pick.next = pick.root;
  for (size_t i = 0; i < path.size(); ++i)
    if (isSelected(path[i])) {
      pick.selected = path[i];
      pick.next = i > 0 ? path[i - 1] : path[i];
      break;
    }
  return pick;
}

// A drag that began on empty space draws a box and, when released, selects the models whose center is inside it, and
// what has a marker there
void EditorUISystem::updateMarquee(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager) {
  if (!m_marquee.active)
    return;
  const ImGuiIO &io = ImGui::GetIO();
  const glm::vec2 mouse(io.MousePos.x, io.MousePos.y);
  const glm::vec2 low = glm::min(m_marquee.start, mouse), high = glm::max(m_marquee.start, mouse);
  if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
    if (!m_marquee.dragging && glm::distance(mouse, m_marquee.start) > 6.0f)
      m_marquee.dragging = true;
    if (m_marquee.dragging) {
      ImDrawList *drawList = ImGui::GetForegroundDrawList();
      drawList->AddRectFilled(ImVec2(low.x, low.y), ImVec2(high.x, high.y), IM_COL32(255, 200, 60, 40));
      drawList->AddRect(ImVec2(low.x, low.y), ImVec2(high.x, high.y), IM_COL32(255, 200, 60, 200));
    }
    return;
  }
  const bool dragged = m_marquee.dragging;
  m_marquee.active = m_marquee.dragging = false;
  if (!dragged)
    return;

  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Camera *camera = cameraSystem.viewCamera();
  if (!camera || m_viewRect.z <= 0.0f || m_viewRect.w <= 0.0f)
    return;
  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
  auto &resourceSystem = systemManager.getSystem<ResourceSystem>();
  auto &transformSystem = systemManager.getSystem<TransformSystem>();
  std::vector<Entity> inside;
  componentManager.forEachComponent<Model>([&](Entity entity, Model &model) {
    const Transform *transform = componentManager.tryGet<Transform>(entity);
    if (!transform || componentManager.has<Hidden>(entity))
      return;
    const Mesh &mesh = resourceSystem.getMesh(model.meshHandle);
    const glm::vec3 center = (mesh.getBoundsMin() + mesh.getBoundsMax()) * 0.5f;
    const glm::vec4 clip = toClip * transformSystem.calculateModelMatrix(*transform) * glm::vec4(center, 1.0f);
    if (clip.w <= 0.01f)
      return; // behind the camera
    const ImVec2 point = fromClip(clip);
    const glm::vec2 screen(point.x, point.y);
    if (screen.x >= low.x && screen.x <= high.x && screen.y >= low.y && screen.y <= high.y)
      inside.push_back(entity);
  });
  for (const PlacedMarker &each : placedMarkers(engine))
    if (each.marker.handle == OffsetHandle::None && each.screen.x >= low.x && each.screen.x <= high.x &&
        each.screen.y >= low.y && each.screen.y <= high.y)
      inside.push_back(each.marker.entity);
  std::sort(inside.begin(), inside.end());
  // The last is the primary, whose gizmo moves them all: not a camera, which has none
  std::stable_partition(inside.begin(), inside.end(),
                        [&](Entity entity) { return componentManager.has<Camera>(entity); });
  if (io.KeyCtrl)
    for (Entity entity : m_selection)
      if (std::find(inside.begin(), inside.end(), entity) == inside.end())
        inside.insert(inside.begin(), entity); // what was selected stays
  setSelection(inside);
  m_selectionAnchor = selectedEntity;
}

void EditorUISystem::setSelectedLightModes(ComponentManager &componentManager, LightMode mode) {
  for (Entity entity : m_selection)
    if (Light *light = componentManager.tryGet<Light>(entity))
      light->mode = mode;
}
