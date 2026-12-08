// The World window (View > World): the streaming world the game runs, its areas and distances, edited in place and
// saved to its file (assets/worlds). The running world takes each valid edit at once (Engine::setStreamingWorld); what
// is saved is the same world. The window's edits are asset-history steps (Ctrl+Z); the areas that follow their scene
// (autoBounds) are derived, so they are not journaled.

#include "systems/editorUISystem.h"

#include "components/camera.h"
#include "components/transform.h"
#include "foundation/core/config.h"
#include "foundation/core/engine.h"
#include "systems/cameraSystem.h"
#include "systems/editor/assetBrowser.h"
#include "systems/sceneSerializer.h"
#include "systems/streamingSystem.h"
#include <ImGuizmo.h>
#include <imgui/imgui_internal.h>
#include <algorithm>
#include <unordered_set>
#include <filesystem>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

namespace {
constexpr const char *kGamePanel = "Game"; // the docked view ImGuizmo may take the mouse from (see renderGizmoOn)
constexpr float kBoundsEpsilon = 1e-4f;   // auto bounds this close to the scene's are left alone (no edit each frame)
constexpr float kNewLoadDistance = 40.0f, kNewUnloadDistance = 60.0f; // the distances of a New world

// Scene and world files of a folder under assets/, as "<folder>/<path>" (the spelling the world file uses)
std::vector<std::string> filesUnder(const std::string &folder, const std::string &extension, bool recursive) {
  std::vector<std::string> files;
  const std::filesystem::path root = EngineConfig::resolveAsset(folder);
  std::error_code error;
  if (!std::filesystem::is_directory(root, error))
    return files;
  auto add = [&](const std::filesystem::directory_entry &entry) {
    if (entry.is_regular_file(error) && entry.path().extension() == extension)
      files.push_back(folder + "/" + std::filesystem::relative(entry.path(), root, error).generic_string());
  };
  if (recursive) {
    for (const auto &entry : std::filesystem::recursive_directory_iterator(root, error))
      add(entry);
  } else {
    for (const auto &entry : std::filesystem::directory_iterator(root, error))
      add(entry);
  }
  std::sort(files.begin(), files.end());
  return files;
}

// The World window's state before an edit, for the asset history (the window's edits are one step per drag)
AssetHistory::Step worldStep(const StreamingWorld &world, bool dirty) {
  AssetHistory::Step step;
  step.kind = "world";
  step.before = world;
  step.dirtyBefore = dirty;
  return step;
}

std::string baseName(const std::string &path) { return std::filesystem::path(path).filename().string(); }

// A scene as the world file spells it, relative to assets/ ("scenes/x.json"): the editor's "../assets/" prefix goes. A
// scene outside assets/ (absolute, or with ..) cannot be an area: the reason is returned, "" when it can.
std::string worldSceneOf(const std::string &path, std::string &scene) {
  const std::string prefix(EngineConfig::ASSETS_PREFIX);
  scene = path.compare(0, prefix.size(), prefix) == 0 ? path.substr(prefix.size()) : path;
  if (scene.empty())
    return "a scene with no file cannot be an area: save it first";
  if (scene[0] == '/' || scene[0] == '\\' || scene.find("..") != std::string::npos || scene.find(':') != std::string::npos)
    return path + " is outside assets/: a scene there cannot be an area";
  return {};
}

// Whether a scene (by key) is an area of the world or always loaded by it
bool inWorld(const StreamingWorld &world, const std::string &key) {
  for (const StreamingArea &area : world.areas)
    if (SceneSerializer::sceneKey(area.scene) == key)
      return true;
  for (const std::string &scene : world.always)
    if (SceneSerializer::sceneKey(scene) == key)
      return true;
  return false;
}
} // namespace

// The file of a world named by the user: assets/worlds/<name>.json (the name may leave out .json; no folders, no characters
// Windows does not allow in a name)
std::string EditorUISystem::worldFileOf(const std::string &typed, std::string &error) {
  std::string name = typed;
  if (name.size() < 5 || name.compare(name.size() - 5, 5, ".json") != 0)
    name += ".json";
  if (typed.empty() || name == ".json" || name.find_first_of("/\\:*?\"<>|") != std::string::npos ||
      name.find("..") != std::string::npos) {
    error = "a world name without / \\ : * ? \" < > | or ..";
    return {};
  }
  return "worlds/" + name;
}

// Runs the world edit just made on the running streaming system; a refused one stays in the window, with the reason
void EditorUISystem::applyWorldEdit(Engine &engine) {
  std::string error;
  m_worldError = engine.setStreamingWorld(m_worldEdit, &error) ? std::string() : error;
}

// A world edit: one asset-history step (unless one is open already), then applied to the running world
void EditorUISystem::journalWorldEdit(Engine &engine, const StreamingWorld &before, bool dirtyBefore) {
  if (!m_assetHistory.editing())
    m_assetHistory.beginEdit(worldStep(before, dirtyBefore));
  m_worldDirty = true;
  applyWorldEdit(engine);
}

// The window's copy follows the running world while it has no unsaved edits, and the edits are dropped when they belong
// to a world that is no longer the one streaming
void EditorUISystem::syncWorldEdit(Engine &engine) {
  const bool streaming = engine.isStreaming();
  const std::string current = streaming ? engine.streamingWorldPath() : std::string("none");
  // Edits belong to the world file they were made on: when streaming stops (Stop, a script) or another world starts
  // underneath the window, they are dropped, so Save can never write one world's edits into another's file
  if (m_worldDirty && (!streaming || current != m_worldEditPath)) {
    m_worldDirty = false;
    m_worldError.clear();
  }
  // So are their undo steps: undone in another world they would put the old world's areas into it (and its file)
  if (current != m_worldEditPath)
    m_assetHistory.removeKind("world");
  if (!streaming) { // no world, no area selected (whatever the edits were)
    m_worldArea = -1;
    m_worldEditPath = current;
    return;
  }
  // The running world, unless edited here and not saved yet (then the window keeps its edits)
  if (!m_worldDirty) {
    m_worldEdit = engine.streamingWorld();
    m_worldEditPath = current;
  }
  if (m_worldArea >= static_cast<int>(m_worldEdit.areas.size()))
    m_worldArea = -1;
}

// Once a frame: an area with autoBounds gets its scene's content bounds plus the margin while the scene is loaded. The
// world becomes dirty (Save writes the box) but nothing is journaled: undoing the scene's move moves the box back.
// Only for a scene with unsaved edits made in the editor: a scene loaded as it is, whose stored box differs, changes nothing,
// and while testing (Play) a script moving things does not change the world (Fit to scene is the explicit way).
void EditorUISystem::updateAutoBounds(Engine &engine) {
  if (!engine.isStreaming() || engine.isTesting())
    return;
  syncWorldEdit(engine);
  bool changed = false;
  // A scene edited in the editor, and one that just stopped being dirty (undone back to how it was saved, or saved):
  // its box follows it either way, so undoing a scene move brings the box back too
  std::unordered_set<std::string> dirtyNow;
  for (StreamingArea &area : m_worldEdit.areas) {
    const bool dirty = engine.isSceneDirty(area.scene);
    if (dirty)
      dirtyNow.insert(area.scene);
    if (!area.autoBounds || !(dirty || m_autoBoundsDirty.count(area.scene)))
      continue;
    const auto bounds = engine.sceneBounds(area.scene);
    if (!bounds) // not loaded, or no models: the box stays where it is
      continue;
    const glm::vec3 low = bounds->first - glm::vec3(area.margin), high = bounds->second + glm::vec3(area.margin);
    if (glm::distance(low, area.min) > kBoundsEpsilon || glm::distance(high, area.max) > kBoundsEpsilon) {
      area.min = low;
      area.max = high;
      changed = true;
    }
  }
  m_autoBoundsDirty = std::move(dirtyNow);
  if (!changed)
    return;
  m_worldDirty = true;
  applyWorldEdit(engine);
}

// New world: a file of its own with default distances and no areas, started with the open scenes kept
bool EditorUISystem::createWorld(Engine &engine, const std::string &path, std::string *error) {
  StreamingWorld world;
  world.loadDistance = kNewLoadDistance;
  world.unloadDistance = kNewUnloadDistance;
  std::string why;
  const EntityManager &entities = engine.getEntityManager();
  const EntityManager::Scene *active = entities.findScene(entities.activeScene());
  if (m_worldDirty)
    why = "save the world before starting another one";
  else if (std::filesystem::exists(EngineConfig::resolveAsset(path)))
    why = "a world named " + baseName(path) + " already exists";
  else if (!writeWorldFile(path, world, why)) {
    // why says what went wrong
  } else if (!active) {
    // No scene is open to take it: the world just starts, as it did before scenes owned worlds
    if (!engine.startStreaming(path))
      why = engine.streamingError();
  } else {
    // The active scene takes the new world (an undoable scene edit, which starts it); its focus is kept
    const std::string scenePath = active->path;
    const SceneWorld chosen{path, active->world.focus};
    if (!engine.setSceneWorld(scenePath, chosen))
      why = "the scene cannot take a world now";
    else if (!engine.isStreaming())
      why = engine.streamingError();
  }
  if (!why.empty()) {
    m_worldError = why;
    if (error)
      *error = why;
    return false;
  }
  m_worldArea = -1;
  m_worldError.clear();
  return true;
}

// Save As: the world as it is (its unsaved edits too) written under a new name, which then streams
bool EditorUISystem::saveWorldAs(Engine &engine, const std::string &path, std::string *error) {
  syncWorldEdit(engine);
  const std::string previous = engine.streamingWorldPath();
  // Starting the copy forgets the pins (a new world), so the pinned areas are pinned again once it streams
  std::vector<std::string> pinned;
  for (const StreamingArea &area : m_worldEdit.areas)
    if (engine.isStreamingAreaPinned(area.scene))
      pinned.push_back(area.scene);
  std::string why;
  if (!engine.isStreaming())
    why = "no world is streaming";
  else if (std::filesystem::exists(EngineConfig::resolveAsset(path)))
    why = "a world named " + baseName(path) + " already exists";
  else if (writeWorldFile(path, m_worldDirty ? m_worldEdit : engine.streamingWorld(), why) && !engine.startStreaming(path))
    why = engine.streamingError();
  if (!why.empty()) {
    m_worldError = why;
    if (error)
      *error = why;
    return false;
  }
  // An active scene that names the world it copied takes the copy (an undoable scene edit; the same world, so it keeps streaming)
  const EntityManager &entities = engine.getEntityManager();
  const EntityManager::Scene *active = entities.findScene(entities.activeScene());
  if (active && active->world.world == previous)
    engine.setSceneWorld(std::string(active->path), SceneWorld{path, active->world.focus});
  for (const std::string &scene : pinned)
    engine.pinStreamingArea(scene, true);
  m_worldDirty = false;
  m_worldArea = -1;
  m_worldError.clear();
  return true;
}

// Adds a scene as an area: its box is the scene's bounds plus the margin, and follows the scene (autoBounds) while the
// scene is loaded; a scene not loaded gets a 10 unit box in front of the camera, set by hand
bool EditorUISystem::addWorldArea(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager,
                                  const std::string &scene, std::string *error) {
  syncWorldEdit(engine);
  std::string name;
  std::string why = engine.isStreaming() ? worldSceneOf(scene, name) : "no world is streaming: start one first";
  if (why.empty() && inWorld(m_worldEdit, SceneSerializer::sceneKey(name)))
    why = name + " is already in the world";
  if (!why.empty()) {
    m_worldError = why;
    if (error)
      *error = why;
    return false;
  }
  const StreamingWorld before = m_worldEdit;
  const bool dirtyBefore = m_worldDirty;
  StreamingArea area;
  area.scene = name;
  area.loadDistance = m_worldEdit.loadDistance;
  area.unloadDistance = m_worldEdit.unloadDistance;
  if (const auto bounds = engine.sceneBounds(name)) {
    area.autoBounds = true;
    area.min = bounds->first - glm::vec3(area.margin);
    area.max = bounds->second + glm::vec3(area.margin);
  } else {
    glm::vec3 centre(0.0f);
    auto &cameraSystem = systemManager.getSystem<CameraSystem>();
    if (const Camera *camera = componentManager.tryGet<Camera>(cameraSystem.getActiveCamera()))
      centre = camera->position + glm::normalize(camera->front) * 10.0f;
    area.min = centre - glm::vec3(5.0f);
    area.max = centre + glm::vec3(5.0f);
  }
  m_worldEdit.areas.push_back(area);
  m_worldArea = static_cast<int>(m_worldEdit.areas.size()) - 1;
  journalWorldEdit(engine, before, dirtyBefore);
  m_worldError.clear();
  return true;
}

void EditorUISystem::renderWorldWindow(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager) {
  // The same id with and without the `*`, so the window keeps its place and dock slot when the edit state changes
  const std::string title = m_worldDirty ? "World *###World" : "World###World";
  if (!ImGui::Begin(title.c_str(), &m_showWorld)) {
    ImGui::End();
    return;
  }
  syncWorldEdit(engine);
  const bool streaming = engine.isStreaming();
  const std::string current = streaming ? engine.streamingWorldPath() : std::string("none");
  // Opening a world: the one picked is started (its file is what Save writes back). Not while edits are unsaved.
  ImGui::BeginDisabled(m_worldDirty);
  if (ImGui::BeginCombo("Open world##world", current.c_str())) {
    for (const std::string &path : filesUnder("worlds", ".json", false))
      if (ImGui::Selectable(path.c_str(), path == current) && engine.startStreaming(path)) {
        m_worldArea = -1;
        m_worldError.clear();
      }
    ImGui::EndCombo();
  }
  ImGui::EndDisabled();
  if (m_worldDirty && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("Save the world before opening another one");
  ImGui::BeginDisabled(m_worldDirty);
  if (ImGui::Button("New world...##world")) {
    m_worldName[0] = '\0';
    ImGui::OpenPopup("##newWorld");
  }
  ImGui::EndDisabled();
  ImGui::SameLine();
  ImGui::BeginDisabled(!streaming);
  if (ImGui::Button("Save As...##world")) {
    m_worldName[0] = '\0';
    ImGui::OpenPopup("##saveWorldAs");
  }
  ImGui::EndDisabled();
  if (ImGui::BeginPopup("##newWorld")) {
    ImGui::InputText("Name##newWorld", m_worldName, sizeof(m_worldName));
    if (ImGui::Button("Create##newWorld")) {
      std::string error;
      const std::string path = worldFileOf(m_worldName, error);
      if (!error.empty())
        m_worldError = error;
      else if (createWorld(engine, path, &error))
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
  if (ImGui::BeginPopup("##saveWorldAs")) {
    ImGui::InputText("Name##saveWorldAs", m_worldName, sizeof(m_worldName));
    if (ImGui::Button("Save as##saveWorldAs")) {
      std::string error;
      const std::string path = worldFileOf(m_worldName, error);
      if (!error.empty())
        m_worldError = error;
      else if (saveWorldAs(engine, path, &error))
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
  if (!streaming) {
    ImGui::TextDisabled("Pick a world to stream it: its areas load as the camera (or the focus) nears them");
    ImGui::End();
    return;
  }

  const StreamingWorld worldAtStart = m_worldEdit; // before this frame's edits, for the asset history
  const bool dirtyAtStart = m_worldDirty;
  const std::vector<StreamingArea> running = engine.streamingAreas();
  bool edited = false;
  edited |= ImGui::DragFloat("Load distance##world", &m_worldEdit.loadDistance, 0.1f, 0.0f, 100000.0f, "%.1f");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("An area not loaded is loaded when the focus is this close to its box (the top-level value; areas\n"
                      "without their own distances use it)");
  edited |= ImGui::DragFloat("Unload distance##world", &m_worldEdit.unloadDistance, 0.1f, 0.0f, 100000.0f, "%.1f");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("A loaded area is unloaded when the focus is further than this from its box. Must be greater\n"
                      "than the load distance");

  ImGui::Separator();
  ImGui::Text("Areas (%zu)", m_worldEdit.areas.size());
  ImGui::BeginChild("##worldAreas", ImVec2(0, 150.0f * m_uiScale), ImGuiChildFlags_Borders);
  for (size_t i = 0; i < m_worldEdit.areas.size(); ++i) {
    const StreamingArea &area = m_worldEdit.areas[i];
    const auto state = std::find_if(running.begin(), running.end(),
                                    [&](const StreamingArea &other) { return other.scene == area.scene; });
    const std::string label = baseName(area.scene) + "##wa" + std::to_string(i);
    if (ImGui::Selectable(label.c_str(), m_worldArea == static_cast<int>(i), 0, ImVec2(0, 0)))
      selectWorldArea(static_cast<int>(i));
    ImGui::SameLine(200.0f * m_uiScale);
    ImGui::TextDisabled("%s", state != running.end() ? streamingStateName(state->state) : "not in the world");
    if (state != running.end() && state->distance >= 0.0f) {
      ImGui::SameLine();
      ImGui::TextDisabled("%.1f away", state->distance);
    }
    ImGui::SameLine();
    ImGui::TextDisabled(area.autoBounds ? "[auto box]" : "[manual box]");
  }
  // A scene file dragged from the Assets panel onto the list is added as an area
  if (const ImGuiPayload *peek = ImGui::GetDragDropPayload();
      peek && peek->IsDataType(AssetBrowser::kPayload) && peek->Data &&
      AssetBrowser::classify(static_cast<const char *>(peek->Data)) == AssetBrowser::Kind::Scene &&
      ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload(AssetBrowser::kPayload)) {
      std::string error;
      addWorldArea(engine, systemManager, componentManager,
                   std::string(EngineConfig::ASSETS_PREFIX) + static_cast<const char *>(payload->Data), &error);
    }
    ImGui::EndDragDropTarget();
  }
  ImGui::EndChild();

  // The selected area: its scene, box and distances (an area without its own distances shows the top-level ones)
  if (m_worldArea >= 0) {
    StreamingArea &area = m_worldEdit.areas[m_worldArea];
    ImGui::Text("%s", area.scene.c_str());
    if (ImGui::Checkbox("Own distances##world", &area.ownDistances)) {
      if (area.ownDistances) { // starts from what it had
        area.loadDistance = std::max(area.loadDistance, 0.0f);
        area.unloadDistance = std::max(area.unloadDistance, 0.0f);
      } else {
        area.loadDistance = m_worldEdit.loadDistance;
        area.unloadDistance = m_worldEdit.unloadDistance;
      }
      edited = true;
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Gives this area its own load and unload distances (saved with it); off: the top-level ones");
    if (area.ownDistances) {
      edited |= ImGui::DragFloat("Load##worldArea", &area.loadDistance, 0.1f, 0.0f, 100000.0f, "%.1f");
      edited |= ImGui::DragFloat("Unload##worldArea", &area.unloadDistance, 0.1f, 0.0f, 100000.0f, "%.1f");
    } else {
      ImGui::TextDisabled("Load %.1f, unload %.1f (top-level)", m_worldEdit.loadDistance, m_worldEdit.unloadDistance);
    }
    // The box: the scene's content plus the margin while the scene is loaded (autoBounds), or set by hand
    if (ImGui::Checkbox("Auto bounds (from the scene)##worldArea", &area.autoBounds))
      edited = true;
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("The box is the scene's content plus the margin while the scene is loaded, and is saved with the\n"
                        "world. Off: a box set by hand, which moving the scene does not move");
    const auto fit = engine.sceneBounds(area.scene);
    if (area.autoBounds)
      edited |= ImGui::DragFloat("Margin##worldArea", &area.margin, 0.1f, 0.0f, 1000.0f, "%.1f");
    ImGui::BeginDisabled(!fit.has_value());
    if (ImGui::Button("Fit to scene##worldArea") && fit.has_value()) {
      area.min = fit->first - glm::vec3(area.margin);
      area.max = fit->second + glm::vec3(area.margin);
      edited = true;
    }
    ImGui::EndDisabled();
    if (!fit.has_value() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("The scene is not loaded (or has no models): there are no bounds to fit");
    // Typed bounds are a box by hand from now on
    if (ImGui::DragFloat3("Min##worldArea", &area.min.x, 0.1f) | ImGui::DragFloat3("Max##worldArea", &area.max.x, 0.1f)) {
      area.autoBounds = false;
      edited = true;
    }
    // Min below max on every axis (the viewport gizmo keeps it too)
    for (int axis = 0; axis < 3; ++axis)
      if (area.max[axis] < area.min[axis] + 0.01f)
        area.max[axis] = area.min[axis] + 0.01f;
    ImGui::TextDisabled("The box is a trigger: moving it does not move the scene's content");
    if (ImGui::Button("Remove area##world")) {
      m_worldEdit.areas.erase(m_worldEdit.areas.begin() + m_worldArea);
      m_worldArea = -1;
      edited = true;
    }
  }
  if (ImGui::Button("Add area##world"))
    ImGui::OpenPopup("##addArea");
  if (ImGui::BeginPopup("##addArea")) {
    // A scene open now (not the active one, not always loaded, not an area yet): its box fits it
    if (ImGui::BeginMenu("From open scene")) {
      const int active = engine.getEntityManager().activeScene();
      bool any = false;
      for (const EntityManager::Scene &open : engine.getEntityManager().scenes()) {
        if (open.path.empty() || open.id == active || inWorld(m_worldEdit, open.key))
          continue;
        any = true;
        if (ImGui::MenuItem(baseName(open.path).c_str())) {
          std::string error;
          if (addWorldArea(engine, systemManager, componentManager, open.path, &error))
            ImGui::CloseCurrentPopup();
        }
      }
      if (!any)
        ImGui::TextDisabled("No other open scene");
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Scene file")) {
      for (const std::string &scene : filesUnder("scenes", ".json", true))
        if (ImGui::MenuItem(scene.c_str())) {
          std::string error;
          if (addWorldArea(engine, systemManager, componentManager, scene, &error))
            ImGui::CloseCurrentPopup();
        }
      ImGui::EndMenu();
    }
    ImGui::EndPopup();
  }

  if (edited)
    journalWorldEdit(engine, worldAtStart, dirtyAtStart);
  ImGui::Separator();
  if (ImGui::Button("Save##world")) {
    // Only the world's own validation can refuse a save (the same one the write does); an old refusal does not
    std::string error;
    if (writeWorldFile(engine.streamingWorldPath(), m_worldEdit, error))
      m_worldDirty = false;
    m_worldError = error;
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Writes %s (the running world is the same as what it says)", engine.streamingWorldPath().c_str());
  if (!m_worldError.empty())
    ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "%s", m_worldError.c_str());
  ImGui::End();
}

// The selected area's box, and its handles: a move gizmo on the centre (W) and a resize on the box's faces (R, which
// ImGuizmo's BOUNDS operation gives). The area takes the gizmo's place while it is selected in the window.
void EditorUISystem::renderWorldAreaGizmo(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager) {
  // Support both the new scene-area selection (m_selectedSceneArea) and legacy m_worldArea
  const EntityManager &entities = engine.getEntityManager();
  const EntityManager::Scene *activeScene = entities.findScene(entities.activeScene());
  const bool useSceneArea = m_selectedSceneArea >= 0 && activeScene &&
                            m_selectedSceneArea < static_cast<int>(activeScene->world.areas.size());
  if (!useSceneArea && (m_worldArea < 0 || m_worldArea >= static_cast<int>(m_worldEdit.areas.size())))
    return;
  if (useSceneArea) {
    const SceneArea &sa = activeScene->world.areas[m_selectedSceneArea];
    if (sa.load != AreaLoadMode::Distance && !sa.hasBounds)
      return;
  }
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  const Camera *camera = cameraEntity != -1 ? componentManager.tryGet<Camera>(cameraEntity) : nullptr;
  if (!camera)
    return;
  const glm::mat4 view = cameraSystem.getViewMatrix(*camera);
  const glm::mat4 projection = cameraSystem.getProjectionMatrix(*camera);
  const glm::mat4 toClip = projection * view;

  // The box in the view, behind the editor's windows
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  glm::vec3 low = useSceneArea ? activeScene->world.areas[m_selectedSceneArea].min : m_worldEdit.areas[m_worldArea].min;
  glm::vec3 high = useSceneArea ? activeScene->world.areas[m_selectedSceneArea].max : m_worldEdit.areas[m_worldArea].max;
  glm::vec4 corners[8];
  for (int i = 0; i < 8; ++i)
    corners[i] = toClip * glm::vec4(i & 1 ? high.x : low.x, i & 2 ? high.y : low.y, i & 4 ? high.z : low.z, 1.0f);
  for (int a = 0; a < 8; ++a)
    for (int bit = 1; bit < 8; bit <<= 1) {
      const int b = a | bit;
      if (b == a || corners[a].w <= 0.01f || corners[b].w <= 0.01f)
        continue;
      drawList->AddLine(fromClip(corners[a]), fromClip(corners[b]), IM_COL32(255, 230, 80, 255), 2.0f);
    }
  // Its label: a trigger box, which moving does not move the scene's content
  const glm::vec4 centreClip = toClip * glm::vec4((low + high) * 0.5f, 1.0f);
  if (centreClip.w > 0.01f)
    drawList->AddText(ImVec2(fromClip(centreClip).x + 6.0f, fromClip(centreClip).y - 6.0f), IM_COL32(255, 230, 80, 255),
                      "Area bounds: moving it does not move the area's content");

  ImGuiIO &io = ImGui::GetIO();
  if (!io.WantTextInput && !ImGuizmo::IsUsing()) {
    if (ImGui::IsKeyPressed(ImGuiKey_W, false))
      m_gizmoOperation = GizmoOperation::Move;
    if (ImGui::IsKeyPressed(ImGuiKey_R, false))
      m_gizmoOperation = GizmoOperation::Scale;
  }
  // Only the two operations the box has: the others (rotate, resize handles) do nothing to it
  if (m_gizmoOperation != GizmoOperation::Move && m_gizmoOperation != GizmoOperation::Scale)
    return;
  if (!m_viewForEditor)
    return;

  ImGuizmo::SetOrthographic(false);
  ImGuizmo::SetDrawlist(ImGui::GetBackgroundDrawList());
  ImGuizmo::SetAlternativeWindow(ImGui::FindWindowByName(kGamePanel));
  ImGuizmo::SetRect(m_viewRect.x, m_viewRect.y, m_viewRect.z, m_viewRect.w);
  ImGuizmo::Enable(m_viewForEditor);
  m_gizmoShown = true;
  const bool snapping = m_gizmoSnap || io.KeyCtrl;
  const float snap[3] = {0.5f, 0.5f, 0.5f};
  const glm::vec3 centre = (low + high) * 0.5f;
  const StreamingWorld worldAtStart = m_worldEdit;
  const bool dirtyAtStart = m_worldDirty;
  glm::mat4 matrix = glm::translate(glm::mat4(1.0f), centre);
  const glm::mat4 before = matrix;
  glm::vec3 newLow = low, newHigh = high;
  bool moved = false;
  if (m_gizmoOperation == GizmoOperation::Move) {
    ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(projection), ImGuizmo::TRANSLATE, ImGuizmo::WORLD,
                         glm::value_ptr(matrix), nullptr, snapping ? snap : nullptr);
    if (matrix != before) {
      const glm::vec3 step = glm::vec3(matrix[3]) - centre;
      newLow = low + step;
      newHigh = high + step;
      moved = true;
    }
  } else {
    float bounds[6] = {low.x - centre.x, low.y - centre.y, low.z - centre.z,
                       high.x - centre.x, high.y - centre.y, high.z - centre.z};
    const float boundsSnap[3] = {0.5f, 0.5f, 0.5f};
    ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(projection), ImGuizmo::BOUNDS, ImGuizmo::LOCAL,
                         glm::value_ptr(matrix), nullptr, nullptr, bounds, snapping ? boundsSnap : nullptr);
    const glm::vec3 origin(matrix[3]);
    newLow = origin + glm::vec3(bounds[0], bounds[1], bounds[2]);
    newHigh = origin + glm::vec3(bounds[3], bounds[4], bounds[5]);
    if (newLow != low || newHigh != high) {
      newHigh = glm::max(newHigh, newLow + glm::vec3(0.01f));
      moved = true;
    }
  }
  if (moved) {
    if (useSceneArea) {
      SceneWorld edited = activeScene->world;
      edited.areas[m_selectedSceneArea].min = newLow;
      edited.areas[m_selectedSceneArea].max = newHigh;
      edited.areas[m_selectedSceneArea].autoBounds = false;
      engine.setSceneWorld(activeScene->path, edited);
    } else {
      StreamingArea &area = m_worldEdit.areas[m_worldArea];
      area.min = newLow;
      area.max = newHigh;
      area.autoBounds = false;
      journalWorldEdit(engine, worldAtStart, dirtyAtStart);
    }
  }
}

std::vector<EditorUISystem::WorldRow> EditorUISystem::worldRows(Engine &engine) {
  std::vector<WorldRow> rows;
  syncWorldEdit(engine); // first: with nothing streaming it drops the selected area
  if (!engine.isStreaming())
    return rows;
  const std::vector<StreamingArea> running = engine.streamingAreas();
  for (size_t i = 0; i < m_worldEdit.areas.size(); ++i) {
    WorldRow row;
    row.index = static_cast<int>(i);
    row.scene = m_worldEdit.areas[i].scene;
    const std::string key = SceneSerializer::sceneKey(row.scene);
    for (const StreamingArea &area : running)
      if (SceneSerializer::sceneKey(area.scene) == key) {
        row.state = area.state;
        row.distance = area.distance;
      }
    for (const EntityManager::Scene &scene : engine.getEntityManager().scenes())
      if (scene.key == key)
        row.open = true;
    row.pinned = engine.isStreamingAreaPinned(row.scene);
    rows.push_back(row);
  }
  return rows;
}

// Selecting a world area: the entity and scene selections go, and the area's box and gizmo show (renderWorldAreaGizmo)
void EditorUISystem::selectWorldArea(int index) {
  setSelection({});
  m_worldArea = index;
}

// Load & pin (the Explorer's double click too): the scene loads as an additive scene, and streaming keeps it loaded
void EditorUISystem::loadAndPinArea(Engine &engine, const std::string &scene) {
  engine.loadSceneAdditive(scene); // does nothing for a scene that is open or already asked for
  engine.pinStreamingArea(scene, true);
}

void EditorUISystem::setAreaPinned(Engine &engine, const std::string &scene, bool pinned) {
  engine.pinStreamingArea(scene, pinned);
}

bool EditorUISystem::renderAreaMenu(Engine &engine, const std::string &scene) {
  syncWorldEdit(engine);
  const std::string key = SceneSerializer::sceneKey(scene);
  int index = -1;
  for (size_t i = 0; i < m_worldEdit.areas.size(); ++i)
    if (SceneSerializer::sceneKey(m_worldEdit.areas[i].scene) == key)
      index = static_cast<int>(i);
  if (index < 0)
    return false;
  const bool pinned = engine.isStreamingAreaPinned(scene);
  if (!pinned && ImGui::MenuItem("Load & pin"))
    loadAndPinArea(engine, scene);
  if (pinned && ImGui::MenuItem("Unpin (let streaming manage it)"))
    setAreaPinned(engine, scene, false);
  if (ImGui::MenuItem("Select box"))
    selectWorldArea(index);
  if (ImGui::MenuItem("Remove from world")) {
    const StreamingWorld before = m_worldEdit;
    const bool dirtyBefore = m_worldDirty;
    m_worldEdit.areas.erase(m_worldEdit.areas.begin() + index);
    m_worldArea = -1;
    journalWorldEdit(engine, before, dirtyBefore);
  }
  if (ImGui::MenuItem("Open World window"))
    m_showWorld = true;
  return true;
}

// An area whose scene is not open: greyed, with its state and distance; a click selects it, a double click loads and pins it
void EditorUISystem::renderWorldRow(Engine &engine, const WorldRow &row) {
  std::string label = baseName(row.scene);
  if (row.pinned)
    label += "  [pinned]";
  label += row.state == StreamingState::Unloaded ? std::string("  unloaded") : std::string("  ") + streamingStateName(row.state);
  if (row.distance >= 0.0f)
    label += "  " + std::to_string(static_cast<int>(row.distance)) + " away";
  label += "##worldRow" + std::to_string(row.index);
  const bool selected = m_worldArea == row.index;
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  if (ImGui::Selectable(label.c_str(), selected))
    selectWorldArea(row.index);
  ImGui::PopStyleColor();
  if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
    loadAndPinArea(engine, row.scene);
  if (ImGui::BeginPopupContextItem(("##worldRowMenu" + std::to_string(row.index)).c_str())) {
    renderAreaMenu(engine, row.scene);
    ImGui::EndPopup();
  }
}
