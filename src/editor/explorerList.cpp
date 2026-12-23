// The Scene Explorer's list: the Game layer, the active scene (its Environment, entities and areas) and what the game
// created, as a tree; or, while something is searched, the matches as a flat list.

#include "editor/editorUISystem.h"

#include "components/camera.h"
#include "components/light.h"
#include "components/model.h"
#include "components/name.h"
#include "components/particleEmitter.h"
#include "components/prefabInstance.h"
#include "components/skybox.h"
#include "components/tags.h"
#include "editor/editorShared.h"
#include "editor/sceneFilter.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "foundation/ecs/componentManager.h"
#include "systems/render/lightSystem.h"
#include "systems/render/sceneSky.h"
#include "systems/scene/sceneSerializer.h"
#include "systems/scene/transformSystem.h"

#include <algorithm>
#include <filesystem>
#include <imgui/imgui.h>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using namespace EditorShared;

namespace {
const ImVec4 kPrefabLinkColor(0.45f, 0.7f, 1.0f, 1.0f); // linked prefab instances in the lists
constexpr ImGuiTreeNodeFlags kRow = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
constexpr ImGuiTreeNodeFlags kOpenRow = kRow | ImGuiTreeNodeFlags_DefaultOpen;

std::string stemOf(const std::string &scenePath) {
  return scenePath.empty() ? std::string("untitled") : std::filesystem::path(scenePath).stem().string();
}

// A click on a row itself, not on the arrow that opens it
bool rowClicked() { return ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen(); }
} // namespace

// One frame's drawing of the list
// A row's id is what follows "###" in its label: the rest changes (a "*" when it has unsaved edits, "[loaded]", a new
// name), and a row with another id forgets whether it was open, with every row inside it.
struct EditorUISystem::ExplorerList {
  using Scene = EntityManager::Scene;

  ExplorerList(EditorUISystem &owner, Engine &ownerEngine, SystemManager &systemManager,
               ComponentManager &componentManager)
      : editor(owner), engine(ownerEngine), systems(systemManager), components(componentManager),
        transforms(systemManager.getSystem<TransformSystem>()), serializer(systemManager.getSystem<SceneSerializer>()),
        entities(ownerEngine.getEntityManager()), testing(ownerEngine.editing().isTesting()),
        scroll(owner.m_scrollToSelection), all(entities.entities().begin(), entities.entities().end()),
        shadowSun(systemManager.getSystem<LightSystem>().shadowSun(componentManager, &entities)),
        usedSky(findSceneSkyEntity(componentManager, &entities, true)) {
    std::sort(all.begin(), all.end());
  }

  void drawTree();
  void drawMatches(const sceneFilter::Query &query);

private:
  EditorUISystem &editor;
  Engine &engine;
  SystemManager &systems;
  ComponentManager &components;
  TransformSystem &transforms;
  SceneSerializer &serializer;
  const EntityManager &entities;
  const bool testing;
  const bool scroll; // a click elsewhere selected an entity: its row is brought into view

  // Every entity of the scene, in creation order. Nothing is left out: Hidden only turns the entity's drawing off, and
  // the editor keeps no entities of its own.
  std::vector<Entity> all;
  const Entity shadowSun; // the one that casts the sun shadow
  const Entity usedSky;   // the active scene's; another in it does nothing

  // The rows as drawn, for Shift+click ranges; the range is made once they all are
  std::vector<Entity> visible;
  Entity rangeTarget = -1;

  // The tree: children by parent, built once for the frame (asking the TransformSystem per row would be quadratic)
  std::unordered_map<Entity, std::vector<Entity>> children;
  std::vector<Entity> roots;
  std::unordered_set<Entity> openPath; // the way to the selected entity, to open

  // Any row
  const char *iconOf(Entity entity) const;
  std::string prefabMark(Entity entity) const;
  const char *markOf(Entity entity) const;
  void click(Entity entity);
  void selectRange();
  void dragAndMenu(Entity entity, const std::string &label);

  // The tree
  void findRoots();
  void drawEntity(Entity entity, int depth);
  void drawChildren(Entity entity, int depth);
  void drawRename(Entity entity);
  bool drawRootsOf(int sceneId);
  void drawGameLayer(const Scene &game);
  void drawScene(const Scene &scene);
  void sceneMenu(const Scene &scene);
  void addAreaMenu(const Scene &scene);
  void sceneDrop(const Scene &scene);
  std::vector<Entity> drawEnvironment();
  void drawArea(const Scene &scene, int index);
  void areaMenu(const Scene &scene, int index, bool pinned, int openId);
  void drawScriptScene(const Scene &active, const Scene &other);
  void drawRunning();

  // What the menus of the scenes and areas share
  void addEntityMenu(bool enabled, const std::string &scenePath);
  void showInAssetsItem(const std::string &scenePath);
  void editAlone(const Scene &parent, const std::string &scenePath);
  std::optional<Entity> droppedEntity() const;

  // The search
  std::vector<Entity> matches(const sceneFilter::Query &query) const;
  std::string pathTo(Entity entity) const;
  void drawMatch(Entity entity);
};

// The tag in front of the name: what the entity is
const char *EditorUISystem::ExplorerList::iconOf(Entity entity) const {
  const Light *light = components.tryGet<Light>(entity);
  if (light && light->type == LightType::Directional)
    return "[Sun] "; // before [M]: a sun with a model is still found as the sun
  if (components.has<Skybox>(entity))
    return "[Sky] ";
  if (components.has<Model>(entity))
    return "[M] ";
  if (light)
    return "[L] ";
  if (components.has<Camera>(entity))
    return "[C] ";
  if (components.has<ParticleEmitter>(entity))
    return "[FX] "; // [P] is a prefab's
  return "";
}

// "[P] " on a prefab instance's root, "[P door] " on a nested one (it names its own prefab)
std::string EditorUISystem::ExplorerList::prefabMark(Entity entity) const {
  const PrefabInstance *instance = components.tryGet<PrefabInstance>(entity);
  if (!instance)
    return "";
  return serializer.enclosingInstance(entity) != -1
             ? "[P " + std::filesystem::path(instance->path).stem().string() + "] "
             : "[P] ";
}

// After the name: which sun casts the sun shadow, and a second sky of the active scene, which does nothing
const char *EditorUISystem::ExplorerList::markOf(Entity entity) const {
  if (entity == shadowSun)
    return "  (shadows)";
  const Light *light = components.tryGet<Light>(entity);
  if (light && light->type == LightType::Directional && light->castShadows && shadowSun != -1 &&
      !entities.isAreaEntity(entity))
    return "  (shadow unused)"; // one sun casts the shadow at a time
  if (components.has<Skybox>(entity) && entity != usedSky && entities.sceneOf(entity) == entities.activeScene())
    return "  (ignored)";
  return "";
}

void EditorUISystem::ExplorerList::click(Entity entity) {
  if (ImGui::GetIO().KeyShift && !ImGui::GetIO().KeyCtrl)
    rangeTarget = entity;
  else
    editor.clickInList(entity, visible, false);
}

void EditorUISystem::ExplorerList::selectRange() {
  if (rangeTarget != -1)
    editor.clickInList(rangeTarget, visible, false);
}

void EditorUISystem::ExplorerList::dragAndMenu(Entity entity, const std::string &label) {
  editor.dragToParent(engine, systems, components, entity, label);
  editor.entityContextMenu(engine, systems, components, entity);
}

// --- The tree: Game -> Scene (Environment, its entities, Areas) -> Running (N) ---

void EditorUISystem::ExplorerList::drawTree() {
  findRoots();
  if (const Scene *game = entities.gameScene()) // only when the project has one
    drawGameLayer(*game);
  if (const Scene *active = entities.findScene(entities.activeScene()))
    drawScene(*active);
  drawRunning();
  selectRange();
}

void EditorUISystem::ExplorerList::findRoots() {
  for (Entity entity : all) {
    const Entity parent = transforms.getParent(components, entity);
    if (parent == -1 || !entities.isAlive(parent))
      roots.push_back(entity);
    else
      children[parent].push_back(entity);
  }
  if (scroll && editor.selectedEntity != -1)
    for (Entity up = transforms.getParent(components, editor.selectedEntity); up != -1 && openPath.size() < 256;
         up = transforms.getParent(components, up))
      openPath.insert(up);
}

void EditorUISystem::ExplorerList::drawEntity(Entity entity, int depth) {
  const bool hasChildren = children.count(entity) > 0;
  const bool linked = serializer.instanceRoot(entity) != -1;
  const bool runtime = engine.entity(entity).isRuntime();
  const std::string label = std::string(iconOf(entity)) + prefabMark(entity) + displayName(components, entity) +
                            markOf(entity) + "###tree" + std::to_string(entity);
  visible.push_back(entity);
  if (openPath.count(entity))
    ImGui::SetNextItemOpen(true);
  if (editor.m_renamingEntity == entity) {
    drawRename(entity);
    if (openPath.count(entity))
      drawChildren(entity, depth);
    return;
  }

  ImGuiTreeNodeFlags flags = kRow;
  if (depth > 0 || all.size() <= 200) // in a big scene the roots start closed, or thousands of rows would open
    flags |= ImGuiTreeNodeFlags_DefaultOpen;
  if (!hasChildren)
    flags |= ImGuiTreeNodeFlags_Leaf;
  if (editor.isSelected(entity))
    flags |= ImGuiTreeNodeFlags_Selected;
  // What the game created is dimmed: it is not saved and Stop discards it. A linked prefab instance is blue.
  if (runtime)
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  else if (linked)
    ImGui::PushStyleColor(ImGuiCol_Text, kPrefabLinkColor);
  const bool open = ImGui::TreeNodeEx(label.c_str(), flags);
  if (runtime || linked)
    ImGui::PopStyleColor();
  if (runtime && ImGui::IsItemHovered())
    ImGui::SetTooltip("Created by the game: not saved, gone on Stop");
  if (rowClicked())
    click(entity);
  if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen())
    editor.focusEntity(engine, systems, components, entity);
  if (scroll && editor.selectedEntity == entity)
    ImGui::SetScrollHereY();
  dragAndMenu(entity, label);
  if (open) {
    if (depth < 64)
      drawChildren(entity, depth);
    ImGui::TreePop();
  }
}

void EditorUISystem::ExplorerList::drawChildren(Entity entity, int depth) {
  const auto found = children.find(entity);
  if (found != children.end())
    for (Entity child : found->second)
      drawEntity(child, depth + 1);
}

// The row as a text field: Enter or a click elsewhere keeps the name, Escape does not
void EditorUISystem::ExplorerList::drawRename(Entity entity) {
  ImGui::SetNextItemWidth(-1.0f);
  if (editor.m_renameFocus) {
    ImGui::SetKeyboardFocusHere();
    editor.m_renameFocus = false;
  }
  const bool submitted = ImGui::InputText("##inlineRename", editor.m_renameBuf, sizeof(editor.m_renameBuf),
                                          ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
  const bool cancelled = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
  if (submitted || (!cancelled && ImGui::IsItemDeactivatedAfterEdit())) {
    const std::string newName(editor.m_renameBuf);
    if (!newName.empty()) {
      engine.editing().beginCheckpoint();
      if (Name *name = components.tryGet<Name>(entity))
        name->name = newName;
      else
        components.addInPlace<Name>(entity, newName);
      engine.editing().endCheckpoint();
    }
    editor.m_renamingEntity = -1;
  } else if (cancelled || ImGui::IsItemDeactivated()) {
    editor.m_renamingEntity = -1;
  }
}

// The entities of a scene that have no parent, with what is under them; false when it has none
bool EditorUISystem::ExplorerList::drawRootsOf(int sceneId) {
  bool any = false;
  for (Entity root : roots)
    if (entities.sceneOf(root) == sceneId) {
      any = true;
      drawEntity(root, 0);
    }
  return any;
}

void EditorUISystem::ExplorerList::drawGameLayer(const Scene &game) {
  const std::string file =
      game.path.empty() ? std::string("game.json") : std::filesystem::path(game.path).filename().string();
  const std::string label =
      "Game  (" + file + ")" + (engine.editing().isSceneDirty(game.path) ? "  *" : "") + "###gameLayer";
  ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.65f, 0.88f, 1.0f, 1.0f));
  const bool open = ImGui::TreeNodeEx(label.c_str(), kOpenRow | ImGuiTreeNodeFlags_Framed);
  ImGui::PopStyleColor();
  if (ImGui::BeginPopupContextItem("##gameLayerMenu")) {
    const bool editable = !testing && !game.path.empty();
    addEntityMenu(editable, game.path);
    ImGui::Separator();
    if (ImGui::MenuItem("Save", nullptr, false, editable))
      engine.editing().saveOpenScene(game.path);
    showInAssetsItem(game.path);
    ImGui::EndPopup();
  }
  if (ImGui::BeginDragDropTarget()) {
    if (const std::optional<Entity> dropped = droppedEntity())
      editor.moveEntityToScene(engine, *dropped, game.path);
    ImGui::EndDragDropTarget();
  }
  if (open) {
    if (!drawRootsOf(game.id))
      ImGui::TextDisabled("  (empty)");
    ImGui::TreePop();
  }
}

void EditorUISystem::ExplorerList::drawScene(const Scene &scene) {
  const std::string label = "Scene: " + stemOf(scene.path) + (engine.editing().isSceneDirty(scene.path) ? "  *" : "") +
                            "###scene" + std::to_string(scene.id);
  ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.82f, 0.4f, 1.0f));
  const bool open =
      ImGui::TreeNodeEx(label.c_str(), kOpenRow | ImGuiTreeNodeFlags_Framed |
                                           (editor.m_selectedSceneId == scene.id ? ImGuiTreeNodeFlags_Selected : 0));
  ImGui::PopStyleColor();
  if (rowClicked())
    editor.selectScene(scene.id);
  sceneMenu(scene);
  sceneDrop(scene);
  if (!open)
    return;

  const std::vector<Entity> environment = drawEnvironment();
  for (Entity root : roots)
    if (entities.sceneOf(root) == scene.id &&
        std::find(environment.begin(), environment.end(), root) == environment.end())
      drawEntity(root, 0);

  // The areas the scene lists, then the scenes a script loaded (loadSceneAdditive), which no file lists
  std::unordered_set<std::string> listed;
  for (size_t i = 0; i < scene.world.areas.size(); ++i) {
    listed.insert(SceneSerializer::sceneKey(scene.world.areas[i].scene));
    drawArea(scene, static_cast<int>(i));
  }
  for (const Scene &other : entities.scenes())
    if (other.id != scene.id && !listed.count(other.key))
      drawScriptScene(scene, other);
  ImGui::TreePop();
}

void EditorUISystem::ExplorerList::sceneMenu(const Scene &scene) {
  if (!ImGui::BeginPopupContextItem("##activeSceneMenu"))
    return;
  const bool inFile = !testing && !scene.path.empty();
  addEntityMenu(!testing, scene.path);
  ImGui::Separator();
  if (ImGui::MenuItem("New Area", nullptr, false, !testing))
    editor.createNewArea(engine, systems, components);
  if (ImGui::BeginMenu("Add Scene as Area", !testing)) {
    addAreaMenu(scene);
    ImGui::EndMenu();
  }
  ImGui::Separator();
  if (scene.path.empty()) {
    if (ImGui::MenuItem("Save As...", nullptr, false, !testing))
      editor.m_scenes.askSaveAs();
  } else if (ImGui::MenuItem("Save", nullptr, false, !testing)) {
    if (engine.editing().saveOpenScene(scene.path))
      editor.m_scenes.remember(scene.path);
  }
  if (ImGui::MenuItem("Rename", "Enter", false, inFile))
    editor.openRenameScene(scene.path);
  if (ImGui::MenuItem("Duplicate...", nullptr, false, inFile))
    editor.openDuplicateScene(scene.path);
  showInAssetsItem(scene.path);
  ImGui::EndPopup();
}

// The project's scenes that are not this one nor already an area of it
void EditorUISystem::ExplorerList::addAreaMenu(const Scene &scene) {
  bool any = false;
  for (const std::string &candidate : serializer.listScenes(EngineConfig::SCENES_DIR)) {
    const std::string key = SceneSerializer::sceneKey(candidate);
    const std::vector<SceneArea> &areas = scene.world.areas;
    if (key == scene.key || std::any_of(areas.begin(), areas.end(), [&](const SceneArea &area) {
          return SceneSerializer::sceneKey(area.scene) == key;
        }))
      continue;
    any = true;
    if (ImGui::MenuItem(std::filesystem::path(candidate).filename().string().c_str()))
      editor.addSceneArea(engine, systems, components, candidate);
  }
  if (!any)
    ImGui::TextDisabled("No scene available");
}

// On the scene's row: an entity moves to the scene, a scene file from the Assets panel becomes an area of it
void EditorUISystem::ExplorerList::sceneDrop(const Scene &scene) {
  if (!ImGui::BeginDragDropTarget())
    return;
  if (const std::optional<Entity> dropped = droppedEntity())
    editor.moveEntityToScene(engine, *dropped, scene.path);
  const ImGuiPayload *asset = ImGui::GetDragDropPayload();
  if (asset && asset->IsDataType(AssetBrowser::kPayload) && asset->Data &&
      AssetBrowser::classify(static_cast<const char *>(asset->Data)) == AssetBrowser::Kind::Scene)
    if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload(AssetBrowser::kPayload))
      editor.addSceneArea(engine, systems, components,
                          std::string(EngineConfig::ASSETS_PREFIX) + static_cast<const char *>(payload->Data));
  ImGui::EndDragDropTarget();
}

// A group the list makes, not an entity. It holds the active scene's roots that are only a sky or a sun (no Model, no
// children), which it returns; a sun with a model, or one under another entity, stays where it is, marked [Sun].
// Clicking the row opens the Environment panel, which edits the sky and every sun either way.
std::vector<Entity> EditorUISystem::ExplorerList::drawEnvironment() {
  const std::vector<Entity> members =
      environmentGroup(engine, [&](Entity entity) { return children.count(entity) > 0; });
  ImGuiTreeNodeFlags flags = kOpenRow;
  if (members.empty())
    flags |= ImGuiTreeNodeFlags_Leaf;
  if (editor.m_environmentSelected)
    flags |= ImGuiTreeNodeFlags_Selected;
  if (scroll && editor.selectedEntity != -1 &&
      std::find(members.begin(), members.end(), editor.selectedEntity) != members.end())
    ImGui::SetNextItemOpen(true);
  const bool open = ImGui::TreeNodeEx("Environment##sceneEnv", flags);
  if (rowClicked())
    editor.selectEnvironment();
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("The scene's sky and suns. Click to edit them together.");
  if (open) {
    for (Entity member : members)
      drawEntity(member, 1);
    ImGui::TreePop();
  }
  return members;
}

void EditorUISystem::ExplorerList::drawArea(const Scene &scene, int index) {
  const SceneArea &area = scene.world.areas[index];
  const int openId = entities.findSceneByKey(SceneSerializer::sceneKey(area.scene));
  const bool loaded = openId != -1;
  const bool pinned = engine.editing().isStreamingAreaPinned(area.scene);
  const bool dirty = loaded && engine.editing().isSceneDirty(area.scene);
  const bool selected = editor.m_selectedSceneArea == index;
  const std::string label = "Area: " + std::filesystem::path(area.scene).stem().string() + "   " +
                            areaLoadModeName(area.load) + (loaded ? "   [loaded]" : "   [unloaded]") +
                            (pinned ? " [pin]" : "") + (dirty ? " *" : "") + "###area" + std::to_string(index);
  if (!loaded) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    if (ImGui::Selectable(("   " + label).c_str(), selected))
      editor.selectSceneArea(index);
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !testing)
      editor.loadAndPinArea(engine, area.scene);
    areaMenu(scene, index, pinned, openId);
    return;
  }

  const bool open = ImGui::TreeNodeEx(label.c_str(), kRow | (selected ? ImGuiTreeNodeFlags_Selected : 0));
  if (rowClicked())
    editor.selectSceneArea(index);
  areaMenu(scene, index, pinned, openId);
  if (ImGui::BeginDragDropTarget()) {
    if (const std::optional<Entity> dropped = droppedEntity())
      editor.moveEntityToScene(engine, *dropped, entities.findScene(openId)->path);
    ImGui::EndDragDropTarget();
  }
  if (open) {
    if (!drawRootsOf(openId))
      ImGui::TextDisabled("  (empty area)");
    ImGui::TreePop();
  }
}

void EditorUISystem::ExplorerList::areaMenu(const Scene &scene, int index, bool pinned, int openId) {
  if (!ImGui::BeginPopupContextItem(("##areaCtx" + std::to_string(index)).c_str()))
    return;
  const SceneArea &area = scene.world.areas[index];
  if (openId != -1) {
    const Scene *open = entities.findScene(openId);
    addEntityMenu(!testing && open && !open->path.empty(), open ? open->path : std::string());
    ImGui::Separator();
    if (ImGui::MenuItem("Unload", nullptr, false, !testing)) {
      editor.setAreaPinned(engine, area.scene, false);
      editor.requestScene(engine, SceneAction::Kind::Unload, area.scene);
    }
  } else if (ImGui::MenuItem("Load", nullptr, false, !testing)) {
    editor.loadAndPinArea(engine, area.scene);
  }
  if (ImGui::MenuItem(pinned ? "Unpin" : "Pin", nullptr, false, !testing))
    editor.setAreaPinned(engine, area.scene, !pinned);
  if (ImGui::MenuItem("Edit Alone", nullptr, false, !testing))
    editAlone(scene, area.scene);
  ImGui::Separator();
  if (ImGui::MenuItem("Rename", "Enter", false, !testing))
    editor.openRenameScene(area.scene);
  if (ImGui::MenuItem("Delete", "Del", false, !testing))
    editor.m_scenes.deleteAreaLater(area.scene);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("Takes the area out of the scene; its file stays");
  ImGui::EndPopup();
}

void EditorUISystem::ExplorerList::drawScriptScene(const Scene &active, const Scene &other) {
  const std::string id = std::to_string(other.id);
  const std::string label = "Area: " + stemOf(other.path) + "   script   [loaded]" +
                            (engine.editing().isSceneDirty(other.path) ? " *" : "") + "###dynArea" + id;
  const bool open =
      ImGui::TreeNodeEx(label.c_str(), kRow | (editor.m_selectedSceneId == other.id ? ImGuiTreeNodeFlags_Selected : 0));
  if (rowClicked())
    editor.selectScene(other.id);
  if (ImGui::BeginPopupContextItem(("##dynAreaCtx" + id).c_str())) {
    const bool inFile = !testing && !other.path.empty();
    addEntityMenu(inFile, other.path);
    ImGui::Separator();
    if (ImGui::MenuItem("Unload", nullptr, false, !testing))
      editor.requestScene(engine, SceneAction::Kind::Unload, other.path);
    if (ImGui::MenuItem("Rename", nullptr, false, inFile))
      editor.openRenameScene(other.path);
    if (ImGui::MenuItem("Edit Alone", nullptr, false, inFile))
      editAlone(active, other.path);
    ImGui::EndPopup();
  }
  if (ImGui::BeginDragDropTarget()) {
    if (const std::optional<Entity> dropped = droppedEntity())
      engine.editing().moveToScene(*dropped, other.path);
    ImGui::EndDragDropTarget();
  }
  if (open) {
    drawRootsOf(other.id);
    ImGui::TreePop();
  }
}

// What the game created while playing: in no scene, dimmed
void EditorUISystem::ExplorerList::drawRunning() {
  if (entities.scenes().empty() && !entities.gameScene()) { // no scene to tell them from
    drawRootsOf(-1);
    if (roots.empty())
      ImGui::TextDisabled("  (empty scene)");
    return;
  }
  const auto count =
      std::count_if(roots.begin(), roots.end(), [&](Entity root) { return entities.sceneOf(root) == -1; });
  if (count == 0)
    return;
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  const bool open = ImGui::TreeNodeEx(("Running (" + std::to_string(count) + ")###runningEntities").c_str(),
                                      ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth);
  ImGui::PopStyleColor();
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Runtime entities created while playing: not saved, gone on Stop or scene switch");
  if (open) {
    drawRootsOf(-1);
    ImGui::TreePop();
  }
}

void EditorUISystem::ExplorerList::addEntityMenu(bool enabled, const std::string &scenePath) {
  if (ImGui::BeginMenu("Add Entity", enabled)) {
    editor.renderCreateEntityMenuItems(engine, systems, components, -1, scenePath);
    ImGui::EndMenu();
  }
}

void EditorUISystem::ExplorerList::showInAssetsItem(const std::string &scenePath) {
  const std::string prefix(EngineConfig::ASSETS_PREFIX);
  const bool inAssets = scenePath.compare(0, prefix.size(), prefix) == 0;
  if (ImGui::MenuItem("Show in Assets", nullptr, false, inAssets)) {
    editor.revealAsset(scenePath.substr(prefix.size()));
  }
}

// Opens an area as the scene; the title bar then names the scene it is part of
void EditorUISystem::ExplorerList::editAlone(const Scene &parent, const std::string &scenePath) {
  editor.m_scenes.editingAreaOf(stemOf(parent.path));
  editor.requestScene(engine, SceneAction::Kind::Open, scenePath);
}

// Inside a drop target: the entity let go on it, none while playing
std::optional<Entity> EditorUISystem::ExplorerList::droppedEntity() const {
  const ImGuiPayload *payload = ImGui::AcceptDragDropPayload("ENTITY");
  if (!payload || testing)
    return std::nullopt;
  return *static_cast<const Entity *>(payload->Data);
}

// --- The search ---

// The matches as a flat list, each with the names of its parents in front, dimmed
void EditorUISystem::ExplorerList::drawMatches(const sceneFilter::Query &query) {
  visible = matches(query);
  ImGuiListClipper clipper;
  clipper.Begin(static_cast<int>(visible.size()));
  if (scroll) {
    const auto at = std::find(visible.begin(), visible.end(), editor.selectedEntity);
    if (at != visible.end())
      clipper.IncludeItemByIndex(static_cast<int>(at - visible.begin())); // drawn even if off screen, to scroll to it
  }
  while (clipper.Step())
    for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row)
      drawMatch(visible[row]);
  selectRange();
  if (visible.empty())
    ImGui::TextDisabled("  Nothing matches");
}

std::vector<Entity> EditorUISystem::ExplorerList::matches(const sceneFilter::Query &query) const {
  std::unordered_map<std::string, std::string> componentNames; // lowercase -> the name GameEntity::has knows
  for (const std::string &name : sceneFilter::builtInComponentNames())
    componentNames[sceneFilter::lower(name)] = name;
  for (const auto &reflected : engine.editing().reflectedComponents())
    componentNames[sceneFilter::lower(reflected.name)] = reflected.name;

  std::vector<Entity> found;
  for (Entity entity : all) {
    auto hasComponent = [&](const std::string &term) {
      const auto name = componentNames.find(term);
      return name != componentNames.end() && engine.entity(entity).has(name->second);
    };
    auto hasTag = [&](const std::string &term) {
      const Tags *tags = components.tryGet<Tags>(entity);
      return tags && std::any_of(tags->tags.begin(), tags->tags.end(),
                                 [&](const std::string &tag) { return sceneFilter::lower(tag) == term; });
    };
    if (sceneFilter::matches(query, displayName(components, entity), hasComponent, hasTag))
      found.push_back(entity);
  }
  return found;
}

// "scene / parent / ", the scene only with several open
std::string EditorUISystem::ExplorerList::pathTo(Entity entity) const {
  std::string path;
  if (entities.scenes().size() > 1)
    if (const Scene *scene = entities.findScene(entities.sceneOf(entity)))
      path = stemOf(scene->path) + " / ";
  Entity up = transforms.getParent(components, entity);
  for (int guard = 0; up != -1 && guard < 64; ++guard, up = transforms.getParent(components, up))
    path = displayName(components, up) + " / " + path;
  return path;
}

void EditorUISystem::ExplorerList::drawMatch(Entity entity) {
  const std::string head = std::string(iconOf(entity)) + prefabMark(entity);
  const std::string path = pathTo(entity);
  const std::string name = displayName(components, entity);
  const std::string id = "##flat" + std::to_string(entity);
  const bool linked = serializer.instanceRoot(entity) != -1;

  // The row is one selectable; its text is drawn over it in two colors, the path dimmed
  ImVec2 at = ImGui::GetCursorScreenPos();
  if (ImGui::Selectable(id.c_str(), editor.isSelected(entity)))
    click(entity);
  const ImU32 color = linked ? ImGui::GetColorU32(kPrefabLinkColor) : ImGui::GetColorU32(ImGuiCol_Text);
  auto write = [&](const std::string &text, ImU32 textColor) {
    ImGui::GetWindowDrawList()->AddText(at, textColor, text.c_str());
    at.x += ImGui::CalcTextSize(text.c_str()).x;
  };
  write(head, color);
  write(path, ImGui::GetColorU32(ImGuiCol_TextDisabled));
  write(name, color);
  if (scroll && editor.selectedEntity == entity)
    ImGui::SetScrollHereY();
  dragAndMenu(entity, head + path + name + id);
}

void EditorUISystem::renderHierarchy(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager) {
  ImGui::SetNextItemWidth(-1);
  ImGui::InputTextWithHint("##sceneSearch", "Search (name, t:Light, tag:enemy)", m_sceneFilter, sizeof(m_sceneFilter));
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Words match the name; t:Model, t:Light, t:Script... match a component; tag:enemy a tag.\n"
                      "Every term must match. A search shows a flat list.");
  const sceneFilter::Query query = sceneFilter::parse(m_sceneFilter);

  // The list fills the panel (it is all there is); the empty space at its bottom is where a drop detaches
  ImGui::BeginChild("Hierarchy", ImVec2(0, std::max(ImGui::GetContentRegionAvail().y, ui(120.0f))),
                    ImGuiChildFlags_Borders);
  ExplorerList list(*this, engine, systemManager, componentManager);
  if (query.empty())
    list.drawTree();
  else
    list.drawMatches(query);
  m_scrollToSelection = false;

  // Dropped on the empty space below: no parent any more
  ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x, std::max(ImGui::GetContentRegionAvail().y, 20.0f)));
  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload("ENTITY")) {
      const Entity dragged = *static_cast<const Entity *>(payload->Data);
      if (reparentAllowed(engine, dragged, -1))
        systemManager.getSystem<TransformSystem>().setParent(componentManager, dragged, -1);
    }
    ImGui::EndDragDropTarget();
  }
  if (ImGui::IsItemHovered() && ImGui::GetDragDropPayload())
    ImGui::SetTooltip("Drop here to detach it");
  ImGui::EndChild();
}
