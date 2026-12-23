// The Scene Explorer: the entities of the open scenes as a tree, and moving them to another parent or scene.

#include "systems/editorUISystem.h"

#include "components/animator.h"
#include "components/camera.h"
#include "components/light.h"
#include "components/model.h"
#include "components/name.h"
#include "components/parent.h"
#include "components/particleEmitter.h"
#include "components/prefabInstance.h"
#include "components/script.h"
#include "components/skybox.h"
#include "components/tags.h"
#include "components/transform.h"
#include "foundation/core/config.h"
#include "foundation/core/engine.h"
#include "foundation/ecs/componentManager.h"
#include "systems/editor/editorShared.h"
#include "systems/editor/sceneFilter.h"
#include "systems/lightSystem.h"
#include "systems/sceneSerializer.h"
#include "systems/sceneSky.h"
#include "systems/transformSystem.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <imgui/imgui.h>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using namespace EditorShared;

namespace {
const ImVec4 kPrefabLinkColor(0.45f, 0.7f, 1.0f, 1.0f); // linked prefab instances in the lists
} // namespace

// Whether the Explorer may give `child` the parent `parent` (-1: none), with the reason in the status bar if not
bool EditorUISystem::reparentAllowed(Engine &engine, Entity child, Entity parent) {
  if (engine.isTesting()) {
    setStatus("The scene is not edited while playing: Stop first", true);
    return false;
  }
  if (const PrefabPart *part = engine.tryGet<PrefabPart>(child)) {
    if (!engine.has<PrefabInstance>(child) || part->outer != -1) {
      setStatus("A part of a prefab instance cannot be moved alone: move the instance root", true);
      return false;
    }
  }
  if (parent != -1) {
    const EntityManager &entities = engine.getEntityManager();
    if ((entities.sceneOf(child) == -1) != (entities.sceneOf(parent) == -1)) {
      setStatus("Running entities and scene entities cannot be parented to each other", true);
      return false;
    }
  }
  return true;
}

void EditorUISystem::dragToParent(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager,
                                  Entity entity, const std::string &label) {
  // Drag an entity onto another to make it a child of it
  if (ImGui::BeginDragDropSource()) {
    ImGui::SetDragDropPayload("ENTITY", &entity, sizeof(Entity));
    ImGui::Text("Attach %s to...", displayName(componentManager, entity).c_str());
    ImGui::EndDragDropSource();
  }
  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload("ENTITY")) {
      const Entity dragged = *static_cast<const Entity *>(payload->Data);
      if (dragged != entity && reparentAllowed(engine, dragged, entity))
        systemManager.getSystem<TransformSystem>().setParent(componentManager, dragged, entity);
    }
    // A script, sound, model or animator from the asset browser goes onto the entity
    const ImGuiPayload *asset = ImGui::GetDragDropPayload();
    if (asset && asset->IsDataType(AssetBrowser::kPayload) && asset->Data) {
      const std::string path = static_cast<const char *>(asset->Data);
      const AssetBrowser::Kind kind = AssetBrowser::classify(path);
      if ((kind == AssetBrowser::Kind::Script || kind == AssetBrowser::Kind::Sound ||
           kind == AssetBrowser::Kind::Model || kind == AssetBrowser::Kind::Animator) &&
          ImGui::AcceptDragDropPayload(AssetBrowser::kPayload)) {
        engine.beginCheckpoint();
        assignAssetToEntity(engine, componentManager, entity, path);
        engine.endCheckpoint();
        selectOnly(entity);
      }
    }
    ImGui::EndDragDropTarget();
  }
  (void)label;
}

std::vector<Entity> EditorUISystem::environmentGroup(Engine &engine, const std::function<bool(Entity)> &hasChildren) {
  ComponentManager &components = engine.getComponentManager();
  const EntityManager &entities = engine.getEntityManager();
  auto &transforms = engine.getSystemManager().getSystem<TransformSystem>();
  std::vector<Entity> group;
  auto consider = [&](Entity entity) {
    if (std::find(group.begin(), group.end(), entity) != group.end() || !entities.isAlive(entity) ||
        entities.sceneOf(entity) != entities.activeScene() || components.has<Model>(entity))
      return;
    const Entity parent = transforms.getParent(components, entity);
    if ((parent != -1 && entities.isAlive(parent)) ||
        (hasChildren ? hasChildren(entity) : !transforms.getChildren(components, entity).empty()))
      return;
    group.push_back(entity);
  };
  components.forEachComponent<Skybox>([&](Entity entity, Skybox &) { consider(entity); });
  components.forEachComponent<Light>([&](Entity entity, Light &light) {
    if (light.type == LightType::Directional)
      consider(entity);
  });
  std::sort(group.begin(), group.end());
  return group;
}

void EditorUISystem::setSceneFilter(const std::string &text) {
  std::snprintf(m_sceneFilter, sizeof(m_sceneFilter), "%s", text.c_str());
}

void EditorUISystem::renderHierarchy(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager) {
  auto &transformSystem = systemManager.getSystem<TransformSystem>();
  auto &serializer = systemManager.getSystem<SceneSerializer>();

  ImGui::SetNextItemWidth(-1);
  ImGui::InputTextWithHint("##sceneSearch", "Search (name, t:Light, tag:enemy)", m_sceneFilter, sizeof(m_sceneFilter));
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Words match the name; t:Model, t:Light, t:Script... match a component; tag:enemy a tag.\n"
                      "Every term must match. A search shows a flat list.");
  const sceneFilter::Query query = sceneFilter::parse(m_sceneFilter);

  // The list fills the panel (it is all there is); the empty space at its bottom is where a drop detaches
  ImGui::BeginChild("Hierarchy", ImVec2(0, std::max(ImGui::GetContentRegionAvail().y, ui(120.0f))),
                    ImGuiChildFlags_Borders);

  // Every entity of the scene, in creation order. Nothing is left out: Hidden only turns the entity's drawing off, and
  // the editor keeps no entities of its own.
  std::vector<Entity> all(engine.getEntityManager().entities().begin(), engine.getEntityManager().entities().end());
  std::sort(all.begin(), all.end());

  // The rows as drawn, for Shift+click ranges; the range is made once they all are
  std::vector<Entity> visible;
  Entity rangeTarget = -1;

  // The tag in front of the name: what the entity is, as the old per-type lists said
  auto isSun = [&](Entity entity) {
    const Light *light = componentManager.tryGet<Light>(entity);
    return light && light->type == LightType::Directional;
  };
  auto iconOf = [&](Entity entity) -> const char * {
    if (isSun(entity))
      return "[Sun] "; // before [M]: a sun with a model is still found as the sun
    if (componentManager.has<Skybox>(entity))
      return "[Sky] ";
    if (componentManager.has<Model>(entity))
      return "[M] ";
    if (componentManager.has<Light>(entity))
      return "[L] ";
    if (componentManager.has<Camera>(entity))
      return "[C] ";
    if (componentManager.has<ParticleEmitter>(entity))
      return "[FX] "; // [P] is a prefab's
    return "";
  };
  // "[P] " on a prefab instance's root, "[P door] " on a nested one (it names its own prefab)
  auto prefabMark = [&](Entity entity) -> std::string {
    const PrefabInstance *instance = componentManager.tryGet<PrefabInstance>(entity);
    if (!instance)
      return "";
    return serializer.enclosingInstance(entity) != -1
               ? "[P " + std::filesystem::path(instance->path).stem().string() + "] "
               : "[P] ";
  };

  // After the name: which sun casts the sun shadow, and a second sky of the active scene, which does nothing
  const EntityManager &entityList = engine.getEntityManager();
  const Entity shadowSun = systemManager.getSystem<LightSystem>().shadowSun(componentManager, &entityList);
  const Entity usedSky = findSceneSkyEntity(componentManager, &entityList, true);
  auto markOf = [&](Entity entity) -> const char * {
    if (entity == shadowSun)
      return "  (shadows)";
    if (const Light *light = componentManager.tryGet<Light>(entity); light && light->type == LightType::Directional &&
                                                                        light->castShadows && shadowSun != -1 &&
                                                                        !entityList.isAreaEntity(entity))
      return "  (shadow unused)"; // one sun casts the shadow at a time
    if (componentManager.has<Skybox>(entity) && entity != usedSky && entityList.sceneOf(entity) == entityList.activeScene())
      return "  (ignored)";
    return "";
  };

  const bool scroll = m_scrollToSelection;
  if (query.empty()) {
    // Children by parent, built once for the frame (asking the TransformSystem per row would be quadratic)
    std::unordered_map<Entity, std::vector<Entity>> children;
    std::vector<Entity> roots;
    for (Entity entity : all) {
      const Entity parent = transformSystem.getParent(componentManager, entity);
      if (parent == -1 || !engine.getEntityManager().isAlive(parent))
        roots.push_back(entity);
      else
        children[parent].push_back(entity);
    }
    // The way to the selected entity opens when a click elsewhere selected it
    std::unordered_set<Entity> openPath;
    if (scroll && selectedEntity != -1)
      for (Entity up = transformSystem.getParent(componentManager, selectedEntity); up != -1 && openPath.size() < 256;
           up = transformSystem.getParent(componentManager, up))
        openPath.insert(up);
    // In a big scene the roots start closed, or the list would open with thousands of rows
    const bool bigScene = all.size() > 200;

    std::function<void(Entity, int)> node = [&](Entity entity, int depth) {
      static const std::vector<Entity> none;
      const auto found = children.find(entity);
      const std::vector<Entity> &kids = found == children.end() ? none : found->second;
      ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
      if (!(bigScene && depth == 0))
        flags |= ImGuiTreeNodeFlags_DefaultOpen;
      if (kids.empty())
        flags |= ImGuiTreeNodeFlags_Leaf;
      if (isSelected(entity))
        flags |= ImGuiTreeNodeFlags_Selected;
      // Linked prefab instances: blue, the root marked
      const bool linked = serializer.instanceRoot(entity) != -1;
      const std::string label = std::string(iconOf(entity)) + prefabMark(entity) + displayName(componentManager, entity) +
                                markOf(entity) + "##tree" + std::to_string(entity);
      visible.push_back(entity);
      if (openPath.count(entity))
        ImGui::SetNextItemOpen(true);
      // What the game created is dimmed (and wins over the prefab blue): it is not saved and Stop discards it
      const bool runtime = engine.isRuntime(entity);
      if (runtime)
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
      else if (linked)
        ImGui::PushStyleColor(ImGuiCol_Text, kPrefabLinkColor);
      if (m_renamingEntity == entity) {
        if (runtime || linked)
          ImGui::PopStyleColor();
        ImGui::SetNextItemWidth(-1.0f);
        if (m_renameFocus) {
          ImGui::SetKeyboardFocusHere();
          m_renameFocus = false;
        }
        const bool submitted =
            ImGui::InputText("##inlineRename", m_renameBuf, sizeof(m_renameBuf),
                             ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        const bool cancelled = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
        if (submitted || (!cancelled && ImGui::IsItemDeactivatedAfterEdit())) {
          const std::string newName(m_renameBuf);
          if (!newName.empty()) {
            engine.beginCheckpoint();
            if (Name *n = componentManager.tryGet<Name>(entity))
              n->name = newName;
            else
              componentManager.addInPlace<Name>(entity, newName);
            engine.endCheckpoint();
          }
          m_renamingEntity = -1;
        } else if (cancelled || ImGui::IsItemDeactivated()) {
          m_renamingEntity = -1;
        }
        if (openPath.count(entity) && !kids.empty()) {
          for (Entity child : kids)
            node(child, depth + 1);
        }
        return;
      }
      const bool open = ImGui::TreeNodeEx(label.c_str(), flags);
      if (runtime || linked)
        ImGui::PopStyleColor();
      if (runtime && ImGui::IsItemHovered())
        ImGui::SetTooltip("Created by the game: not saved, gone on Stop");
      if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) {
        if (ImGui::GetIO().KeyShift && !ImGui::GetIO().KeyCtrl)
          rangeTarget = entity;
        else
          clickInList(entity, visible, false);
      }
      if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen())
        focusEntity(engine, systemManager, componentManager, entity);
      if (scroll && selectedEntity == entity)
        ImGui::SetScrollHereY();
      dragToParent(engine, systemManager, componentManager, entity, label);
      entityContextMenu(engine, systemManager, componentManager, entity);
      if (open) {
        if (depth < 64)
          for (Entity child : kids)
            node(child, depth + 1);
        ImGui::TreePop();
      }
    };
    // Explorer layout: Game -> Scene (Environment + embedded entities + Areas) -> Running (N)
    const EntityManager &entities = engine.getEntityManager();
    const bool testing = engine.isTesting();
    const auto &scenes = entities.scenes();

    // 1. Game layer (only when the project has one)
    if (const EntityManager::Scene *game = entities.gameScene()) {
      const bool gameDirty = engine.isSceneDirty(game->path);
      const std::string gameName =
          game->path.empty() ? std::string("game.json") : std::filesystem::path(game->path).filename().string();
      const std::string gameLabel =
          "Game  (" + gameName + ")" + (gameDirty ? "  *" : "") + "##gameLayer";
      ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.65f, 0.88f, 1.0f, 1.0f));
      const bool gameOpen =
          ImGui::TreeNodeEx(gameLabel.c_str(), ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_OpenOnArrow |
                                                   ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_Framed);
      ImGui::PopStyleColor();
      if (ImGui::BeginPopupContextItem("##gameLayerMenu")) {
        if (ImGui::BeginMenu("Add Entity", !testing && !game->path.empty())) {
          renderCreateEntityMenuItems(engine, systemManager, componentManager, -1, game->path);
          ImGui::EndMenu();
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Save", nullptr, false, !testing && !game->path.empty()))
          engine.saveOpenScene(game->path);
        const std::string prefix(EngineConfig::ASSETS_PREFIX);
        const bool inAssets = game->path.compare(0, prefix.size(), prefix) == 0;
        if (ImGui::MenuItem("Show in Assets", nullptr, false, inAssets)) {
          m_assets.reveal(game->path.substr(prefix.size()));
          m_assetsOpenRequest = true;
        }
        ImGui::EndPopup();
      }
      if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload("ENTITY"))
          if (!testing)
            moveEntityToScene(engine, *static_cast<const Entity *>(payload->Data), game->path);
        ImGui::EndDragDropTarget();
      }
      if (gameOpen) {
        bool any = false;
        for (Entity root : roots)
          if (entities.sceneOf(root) == game->id) {
            any = true;
            node(root, 0);
          }
        if (!any)
          ImGui::TextDisabled("  (empty)");
        ImGui::TreePop();
      }
    }

    // 2. Active Scene (Environment + embedded entities + Areas)
    const EntityManager::Scene *activeScene = entities.findScene(entities.activeScene());
    if (activeScene) {
      const bool sceneDirty = engine.isSceneDirty(activeScene->path);
      const std::string sceneStem = activeScene->path.empty()
                                        ? std::string("untitled")
                                        : std::filesystem::path(activeScene->path).stem().string();
      const std::string sceneLabel =
          "Scene: " + sceneStem + (sceneDirty ? "  *" : "") + "##scene" + std::to_string(activeScene->id);
      ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.82f, 0.4f, 1.0f));
      const bool sceneOpen = ImGui::TreeNodeEx(
          sceneLabel.c_str(), ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_OpenOnArrow |
                                  ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_Framed |
                                  (m_selectedSceneId == activeScene->id ? ImGuiTreeNodeFlags_Selected : 0));
      ImGui::PopStyleColor();
      if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen())
        selectScene(activeScene->id);
      if (ImGui::BeginPopupContextItem("##activeSceneMenu")) {
        if (ImGui::BeginMenu("Add Entity", !testing)) {
          renderCreateEntityMenuItems(engine, systemManager, componentManager, -1, activeScene->path);
          ImGui::EndMenu();
        }
        ImGui::Separator();
        if (ImGui::MenuItem("New Area", nullptr, false, !testing))
          createNewArea(engine, systemManager, componentManager);
        if (ImGui::BeginMenu("Add Scene as Area", !testing)) {
          bool any = false;
          for (const std::string &candidate : engine.getSceneSerializer().listScenes(EngineConfig::SCENES_DIR)) {
            if (SceneSerializer::sceneKey(candidate) == activeScene->key)
              continue;
            const std::string ckey = SceneSerializer::sceneKey(candidate);
            const bool already = std::any_of(activeScene->world.areas.begin(), activeScene->world.areas.end(),
                                             [&](const SceneArea &a) { return SceneSerializer::sceneKey(a.scene) == ckey; });
            if (already)
              continue;
            any = true;
            if (ImGui::MenuItem(std::filesystem::path(candidate).filename().string().c_str()))
              addSceneArea(engine, systemManager, componentManager, candidate);
          }
          if (!any)
            ImGui::TextDisabled("No scene available");
          ImGui::EndMenu();
        }
        ImGui::Separator();
        if (activeScene->path.empty()) {
          if (ImGui::MenuItem("Save As...", nullptr, false, !testing))
            openSaveAs();
        } else if (ImGui::MenuItem("Save", nullptr, false, !testing)) {
          if (engine.saveOpenScene(activeScene->path))
            rememberScene(activeScene->path);
        }
        if (ImGui::MenuItem("Rename", "Enter", false, !testing && !activeScene->path.empty()))
          openRenameScene(activeScene->path);
        if (ImGui::MenuItem("Duplicate...", nullptr, false, !testing && !activeScene->path.empty()))
          openDuplicateScene(activeScene->path);
        const std::string prefix(EngineConfig::ASSETS_PREFIX);
        const bool inAssets = activeScene->path.compare(0, prefix.size(), prefix) == 0;
        if (ImGui::MenuItem("Show in Assets", nullptr, false, inAssets)) {
          m_assets.reveal(activeScene->path.substr(prefix.size()));
          m_assetsOpenRequest = true;
        }
        ImGui::EndPopup();
      }
      if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload("ENTITY"))
          if (!testing)
            moveEntityToScene(engine, *static_cast<const Entity *>(payload->Data), activeScene->path);
        const ImGuiPayload *asset = ImGui::GetDragDropPayload();
        if (asset && asset->IsDataType(AssetBrowser::kPayload) && asset->Data &&
            AssetBrowser::classify(static_cast<const char *>(asset->Data)) == AssetBrowser::Kind::Scene)
          if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload(AssetBrowser::kPayload))
            addSceneArea(engine, systemManager, componentManager,
                         std::string(EngineConfig::ASSETS_PREFIX) + static_cast<const char *>(payload->Data));
        ImGui::EndDragDropTarget();
      }

      if (sceneOpen) {
        // Environment: a group the list makes, not an entity. It holds the active scene's roots that are only a sky or
        // a sun (no Model, no children); a sun with a model, or one under another entity, stays where it is, marked
        // [Sun]. Clicking the row opens the Environment panel, which edits the sky and every sun either way.
        const std::vector<Entity> environment =
            environmentGroup(engine, [&](Entity entity) { return children.count(entity) > 0; });
        ImGuiTreeNodeFlags envFlags =
            ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
        if (environment.empty())
          envFlags |= ImGuiTreeNodeFlags_Leaf;
        if (m_environmentSelected)
          envFlags |= ImGuiTreeNodeFlags_Selected;
        if (scroll && selectedEntity != -1 &&
            std::find(environment.begin(), environment.end(), selectedEntity) != environment.end())
          ImGui::SetNextItemOpen(true);
        const bool envOpen = ImGui::TreeNodeEx("Environment##sceneEnv", envFlags);
        if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
          selectEnvironment();
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("The scene's sky and suns. Click to edit them together.");
        if (envOpen) {
          for (Entity member : environment)
            node(member, 1);
          ImGui::TreePop();
        }

        // Embedded entities of the active scene
        for (Entity root : roots)
          if (entities.sceneOf(root) == activeScene->id &&
              std::find(environment.begin(), environment.end(), root) == environment.end())
            node(root, 0);

        // Listed Areas of the active scene
        std::unordered_set<std::string> listedKeys;
        const std::vector<SceneArea> &sceneAreas = activeScene->world.areas;
        for (size_t i = 0; i < sceneAreas.size(); ++i) {
          const SceneArea &area = sceneAreas[i];
          const std::string akey = SceneSerializer::sceneKey(area.scene);
          listedKeys.insert(akey);
          const int openId = entities.findSceneByKey(akey);
          const bool loaded = openId != -1;
          const bool pinned = engine.isStreamingAreaPinned(area.scene);
          const bool dirty = loaded && engine.isSceneDirty(area.scene);
          const std::string stem = std::filesystem::path(area.scene).stem().string();
          std::string label = "Area: " + stem + "   " + areaLoadModeName(area.load) +
                              (loaded ? "   [loaded]" : "   [unloaded]") + (pinned ? " [pin]" : "") +
                              (dirty ? " *" : "") + "##area" + std::to_string(i);
          const bool selected = m_selectedSceneArea == static_cast<int>(i);

          auto areaContextMenu = [&]() {
            if (ImGui::BeginPopupContextItem(("##areaCtx" + std::to_string(i)).c_str())) {
              if (loaded) {
                const EntityManager::Scene *areaScene = entities.findScene(openId);
                if (ImGui::BeginMenu("Add Entity", !testing && areaScene && !areaScene->path.empty())) {
                  renderCreateEntityMenuItems(engine, systemManager, componentManager, -1, areaScene->path);
                  ImGui::EndMenu();
                }
                ImGui::Separator();
              }
              if (!loaded && ImGui::MenuItem("Load", nullptr, false, !testing))
                loadAndPinArea(engine, area.scene);
              if (loaded && ImGui::MenuItem("Unload", nullptr, false, !testing)) {
                setAreaPinned(engine, area.scene, false);
                requestScene(engine, SceneAction::Kind::Unload, area.scene);
              }
              if (ImGui::MenuItem(pinned ? "Unpin" : "Pin", nullptr, false, !testing))
                setAreaPinned(engine, area.scene, !pinned);
              if (ImGui::MenuItem("Edit Alone", nullptr, false, !testing)) {
                m_editingAreaParent = sceneStem;
                requestScene(engine, SceneAction::Kind::Open, area.scene);
              }
              ImGui::Separator();
              if (ImGui::MenuItem("Rename", "Enter", false, !testing))
                openRenameScene(area.scene);
              if (ImGui::MenuItem("Delete", "Del", false, !testing))
                m_areaToDelete = area.scene;
              if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("Takes the area out of the scene; its file stays");
              ImGui::EndPopup();
            }
          };

          if (loaded) {
            const bool areaOpen =
                ImGui::TreeNodeEx(label.c_str(), ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth |
                                                     (selected ? ImGuiTreeNodeFlags_Selected : 0));
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen())
              selectSceneArea(static_cast<int>(i));
            areaContextMenu();
            if (ImGui::BeginDragDropTarget()) {
              if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload("ENTITY"))
                if (!testing)
                  moveEntityToScene(engine, *static_cast<const Entity *>(payload->Data),
                                    entities.findScene(openId)->path);
              ImGui::EndDragDropTarget();
            }
            if (areaOpen) {
              bool any = false;
              for (Entity root : roots)
                if (entities.sceneOf(root) == openId) {
                  any = true;
                  node(root, 0);
                }
              if (!any)
                ImGui::TextDisabled("  (empty area)");
              ImGui::TreePop();
            }
          } else {
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            if (ImGui::Selectable(("   " + label).c_str(), selected))
              selectSceneArea(static_cast<int>(i));
            ImGui::PopStyleColor();
            if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !testing)
              loadAndPinArea(engine, area.scene);
            areaContextMenu();
          }
        }

        // Dynamic script areas (loaded via loadSceneAdditive, not listed in scene file)
        for (const EntityManager::Scene &other : scenes) {
          if (other.id == activeScene->id || listedKeys.count(other.key))
            continue;
          const std::string stem =
              other.path.empty() ? std::string("untitled") : std::filesystem::path(other.path).stem().string();
          const bool dirty = engine.isSceneDirty(other.path);
          const std::string label =
              "Area: " + stem + "   script   [loaded]" + (dirty ? " *" : "") + "##dynArea" + std::to_string(other.id);
          const bool areaOpen =
              ImGui::TreeNodeEx(label.c_str(), ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth |
                                                   (m_selectedSceneId == other.id ? ImGuiTreeNodeFlags_Selected : 0));
          if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen())
            selectScene(other.id);
          if (ImGui::BeginPopupContextItem(("##dynAreaCtx" + std::to_string(other.id)).c_str())) {
            if (ImGui::BeginMenu("Add Entity", !testing && !other.path.empty())) {
              renderCreateEntityMenuItems(engine, systemManager, componentManager, -1, other.path);
              ImGui::EndMenu();
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Unload", nullptr, false, !testing))
              requestScene(engine, SceneAction::Kind::Unload, other.path);
            if (ImGui::MenuItem("Rename", nullptr, false, !testing && !other.path.empty()))
              openRenameScene(other.path);
            if (ImGui::MenuItem("Edit Alone", nullptr, false, !testing && !other.path.empty())) {
              m_editingAreaParent = sceneStem;
              requestScene(engine, SceneAction::Kind::Open, other.path);
            }
            ImGui::EndPopup();
          }
          if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload("ENTITY"))
              if (!testing)
                engine.moveToScene(*static_cast<const Entity *>(payload->Data), other.path);
            ImGui::EndDragDropTarget();
          }
          if (areaOpen) {
            for (Entity root : roots)
              if (entities.sceneOf(root) == other.id)
                node(root, 0);
            ImGui::TreePop();
          }
        }
        ImGui::TreePop();
      }
    }

    // 3. Running (runtime entities created by game code while playing; dimmed, read-only)
    std::vector<Entity> loose;
    for (Entity root : roots)
      if (entities.sceneOf(root) == -1)
        loose.push_back(root);
    if (scenes.empty() && !entities.gameScene()) {
      for (Entity root : loose)
        node(root, 0);
      if (roots.empty())
        ImGui::TextDisabled("  (empty scene)");
    } else if (!loose.empty()) {
      ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
      const std::string runLabel = "Running (" + std::to_string(loose.size()) + ")##runningEntities";
      const bool open = ImGui::TreeNodeEx(runLabel.c_str(),
                                          ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth);
      ImGui::PopStyleColor();
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Runtime entities created while playing: not saved, gone on Stop or scene switch");
      if (open) {
        for (Entity root : loose)
          node(root, 0);
        ImGui::TreePop();
      }
    }
    if (rangeTarget != -1)
      clickInList(rangeTarget, visible, false);
  } else {
    // A search: the matches as a flat list, each with the names of its parents in front, dimmed
    std::unordered_map<std::string, std::string> componentNames; // lowercase -> the name Engine::hasComponent knows
    for (const std::string &name : sceneFilter::builtInComponentNames())
      componentNames[sceneFilter::lower(name)] = name;
    for (const auto &reflected : engine.getReflectedComponents())
      componentNames[sceneFilter::lower(reflected.name)] = reflected.name;
    for (Entity entity : all) {
      const bool fits = sceneFilter::matches(
          query, displayName(componentManager, entity),
          [&](const std::string &term) {
            const auto name = componentNames.find(term);
            return name != componentNames.end() && engine.hasComponent(entity, name->second);
          },
          [&](const std::string &term) {
            const Tags *tags = componentManager.tryGet<Tags>(entity);
            if (tags)
              for (const std::string &tag : tags->tags)
                if (sceneFilter::lower(tag) == term)
                  return true;
            return false;
          });
      if (fits)
        visible.push_back(entity);
    }

    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(visible.size()));
    if (scroll) {
      const auto at = std::find(visible.begin(), visible.end(), selectedEntity);
      if (at != visible.end())
        clipper.IncludeItemByIndex(static_cast<int>(at - visible.begin())); // drawn even if off screen, to scroll to it
    }
    while (clipper.Step()) {
      for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
        const Entity entity = visible[row];
        std::string path;
        if (engine.getEntityManager().scenes().size() > 1)
          if (const EntityManager::Scene *scene =
                  engine.getEntityManager().findScene(engine.getEntityManager().sceneOf(entity)))
            path = (scene->path.empty() ? std::string("untitled") : std::filesystem::path(scene->path).stem().string()) +
                   " / ";
        Entity up = transformSystem.getParent(componentManager, entity);
        for (int guard = 0; up != -1 && guard < 64; ++guard, up = transformSystem.getParent(componentManager, up))
          path = displayName(componentManager, up) + " / " + path;
        const std::string head = std::string(iconOf(entity)) + prefabMark(entity);
        const std::string name = displayName(componentManager, entity);
        const bool linked = serializer.instanceRoot(entity) != -1;
        const std::string label = head + path + name + "##flat" + std::to_string(entity);

        // The row is one selectable; its text is drawn over it in two colors, the path dimmed
        const ImVec2 textPos = ImGui::GetCursorScreenPos();
        if (ImGui::Selectable(("##flat" + std::to_string(entity)).c_str(), isSelected(entity))) {
          if (ImGui::GetIO().KeyShift && !ImGui::GetIO().KeyCtrl)
            rangeTarget = entity;
          else
            clickInList(entity, visible, false);
        }
        ImDrawList *draw = ImGui::GetWindowDrawList();
        const ImU32 color = linked ? ImGui::GetColorU32(kPrefabLinkColor) : ImGui::GetColorU32(ImGuiCol_Text);
        const ImU32 dim = ImGui::GetColorU32(ImGuiCol_TextDisabled);
        float x = textPos.x;
        draw->AddText(ImVec2(x, textPos.y), color, head.c_str());
        x += ImGui::CalcTextSize(head.c_str()).x;
        draw->AddText(ImVec2(x, textPos.y), dim, path.c_str());
        x += ImGui::CalcTextSize(path.c_str()).x;
        draw->AddText(ImVec2(x, textPos.y), color, name.c_str());
        if (scroll && selectedEntity == entity)
          ImGui::SetScrollHereY();
        dragToParent(engine, systemManager, componentManager, entity, label);
        entityContextMenu(engine, systemManager, componentManager, entity);
      }
    }
    if (rangeTarget != -1)
      clickInList(rangeTarget, visible, false);
    if (visible.empty())
      ImGui::TextDisabled("  Nothing matches");
  }
  m_scrollToSelection = false;

  // Dropped on the empty space below: no parent any more
  ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x, std::max(ImGui::GetContentRegionAvail().y, 20.0f)));
  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload("ENTITY")) {
      const Entity dragged = *static_cast<const Entity *>(payload->Data);
      if (reparentAllowed(engine, dragged, -1))
        transformSystem.setParent(componentManager, dragged, -1);
    }
    ImGui::EndDragDropTarget();
  }
  if (ImGui::IsItemHovered() && ImGui::GetDragDropPayload())
    ImGui::SetTooltip("Drop here to detach it");
  ImGui::EndChild();
}

void EditorUISystem::renderParentAndPrefab(Engine &engine, SystemManager &systemManager,
                                           ComponentManager &componentManager) {
  auto &transformSystem = systemManager.getSystem<TransformSystem>();
  if (!componentManager.has<Transform>(selectedEntity))
    return;

  // Parent: any entity with a Transform but this one and its descendants (which would make a loop)
  const Entity current = transformSystem.getParent(componentManager, selectedEntity);
  const std::string preview = current == -1 ? "(none)" : displayName(componentManager, current);
  if (ImGui::BeginCombo("Parent", preview.c_str())) {
    if (ImGui::Selectable("(none)", current == -1))
      transformSystem.setParent(componentManager, selectedEntity, -1);
    const std::vector<Entity> descendants = transformSystem.getDescendants(componentManager, selectedEntity);
    std::vector<Entity> candidates;
    componentManager.forEachComponent<Transform>([&](Entity entity, Transform &) {
      if (entity != selectedEntity && std::find(descendants.begin(), descendants.end(), entity) == descendants.end())
        candidates.push_back(entity);
    });
    std::sort(candidates.begin(), candidates.end());
    for (Entity candidate : candidates) {
      const std::string label = displayName(componentManager, candidate) + "##parent" + std::to_string(candidate);
      if (ImGui::Selectable(label.c_str(), candidate == current) && candidate != current) // (the same one: keeps its bone)
        transformSystem.setParent(componentManager, selectedEntity, candidate);
    }
    ImGui::EndCombo();
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Follows the parent; keeps its place in the world when attached or detached.\n"
                      "Dragging one entity onto another in the Scene Explorer does the same.");

  // Bone: a child of an animated model can follow one of the bones of its skeleton instead of the model's origin (a
  // sword in a hand). It keeps its place in the world when it is attached; its offset and rotation are then relative
  // to the bone.
  if (current != -1) {
    const std::vector<std::string> bones = engine.getAnimationBones(current);
    if (!bones.empty()) {
      const std::string attached = engine.getAttachedBone(selectedEntity);
      if (ImGui::BeginCombo("Bone", attached.empty() ? "(none)" : attached.c_str())) {
        if (ImGui::Selectable("(none)", attached.empty()) && !attached.empty())
          engine.setParent(selectedEntity, current); // a plain child again, where it is
        for (const std::string &bone : bones) {
          const std::string label = bone + "##bone";
          if (ImGui::Selectable(label.c_str(), bone == attached) && bone != attached) {
            AttachOptions options;
            options.keepWorld = true;
            engine.attachToBone(selectedEntity, current, bone, options);
          }
        }
        ImGui::EndCombo();
      }
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Follows a bone of the parent's skeleton (a hand, the head) as it animates, keeping its place\n"
                          "in the world when picked. (none): follows the parent itself.");
    }
    const Parent *link = componentManager.tryGet<Parent>(selectedEntity);
    if (link && !link->bone.empty()) {
      Transform local = link->local;
      bool edited = ImGui::DragFloat3("Bone offset", &local.position.x, 0.005f);
      edited |= ImGui::DragFloat3("Bone rotation", &local.rotation.x, 0.5f);
      edited |= ImGui::DragFloat3("Bone scale", &local.scale.x, 0.01f);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Its place relative to the bone, in the bone's own axes");
      if (edited)
        engine.setLocalTransform(selectedEntity, local);
    }
  }

  // Prefab: this entity and its children, to instantiate as often as needed
  ImGui::BeginDisabled(engine.isTesting()); // a link made while playing would go with Stop, the file would stay
  if (ImGui::Button("Save as Prefab..."))
    openSavePrefab(engine, selectedEntity);
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && engine.isTesting())
    ImGui::SetTooltip("Works while editing: stop the game first");
  else if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Saves this entity and its children in assets/prefabs and links it to the file: editing the\n"
                      "prefab updates every instance. Add Entity > Prefab and the Assets panel place linked copies of it");
}

void EditorUISystem::renderSceneExplorer(Engine &engine, SystemManager &systemManager,
                                         ComponentManager &componentManager) {
  pollPendingFileCreate(engine, systemManager, componentManager);

  // Docked at the left, the top part of the column (Settings is below it)
  ImGui::Begin("Scene Explorer");
  m_explorerFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);

  ImVec2 avail = ImGui::GetContentRegionAvail();
  float buttonHeight = ImGui::GetFrameHeightWithSpacing();
  const ImVec2 treeMin = ImGui::GetCursorScreenPos();
  ImGui::BeginChild("SceneTree", ImVec2(avail.x, avail.y - buttonHeight), true);

  renderHierarchy(engine, systemManager, componentManager);

  // Right-click on empty space in the hierarchy opens the quick creation menu
  if (!engine.isTesting() &&
      ImGui::BeginPopupContextWindow("ExplorerEmptyContext",
                                     ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) {
    renderCreateEntityMenuItems(engine, systemManager, componentManager);
    ImGui::EndPopup();
  }

  ImGui::EndChild();
  // A scene dragged from the Assets panel onto the list is added next to the open ones
  acceptSceneDrop(engine, treeMin, ImVec2(treeMin.x + avail.x, treeMin.y + avail.y - buttonHeight));

  ImGui::BeginDisabled(engine.isTesting());
  if (ImGui::Button("+ Add Entity", ImVec2(-1, 0))) {
    ImGui::OpenPopup("AddEntityPopup");
  }
  ImGui::EndDisabled();
  renderAddEntityPopup(engine, systemManager, componentManager);

  ImGui::End();
}

bool EditorUISystem::moveEntityToScene(Engine &engine, Entity entity, const std::string &targetPath) {
  if (targetPath.empty()) {
    setStatus("Cannot move entity: target layer has no file path", true);
    return false;
  }
  const EntityManager &entities = engine.getEntityManager();
  if (!entities.isAlive(entity))
    return false;
  if (const PrefabPart *part = engine.tryGet<PrefabPart>(entity)) {
    if (!engine.has<PrefabInstance>(entity) || part->outer != -1) {
      setStatus("Cannot move a prefab part alone; move the prefab instance root instead", true);
      return false;
    }
  }
  const int targetId = entities.findAnySceneByKey(SceneSerializer::sceneKey(targetPath));
  if (targetId == -1)
    return false;
  const EntityManager::Scene *targetScene = entities.findScene(targetId);
  const int activeId = entities.activeScene();
  const int sourceId = entities.sceneOf(entity);
  const bool movingIntoArea =
      targetScene && (targetScene->kind == "area" || (targetId != activeId && targetId != entities.gameSceneId()));

  bool warnOnlyEnv = false;
  if (movingIntoArea && sourceId == activeId) {
    auto &transformSystem = engine.getSystemManager().getSystem<TransformSystem>();
    std::unordered_set<Entity> moving;
    moving.insert(entity);
    for (Entity d : transformSystem.getDescendants(engine.getComponentManager(), entity))
      moving.insert(d);

    int totalSkies = 0, movedSkies = 0;
    int totalSuns = 0, movedSuns = 0;
    for (Entity e : entities.entitiesOf(activeId)) {
      if (engine.has<Skybox>(e)) {
        ++totalSkies;
        if (moving.count(e))
          ++movedSkies;
      }
      if (const Light *light = engine.tryGet<Light>(e); light && light->type == LightType::Directional) {
        ++totalSuns;
        if (moving.count(e))
          ++movedSuns;
      }
    }
    if ((totalSkies > 0 && movedSkies == totalSkies) || (totalSuns > 0 && movedSuns == totalSuns))
      warnOnlyEnv = true;
  }

  if (!engine.moveToScene(entity, targetPath))
    return false;
  if (warnOnlyEnv)
    setStatus("Moved the active scene's only Sun/Skybox into an area; Environment only comes from the active scene",
              false);
  return true;
}
