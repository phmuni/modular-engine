// The Scene Explorer's panel, and moving entities to another parent or scene. Its list is in explorerList.cpp.

#include "editor/editorUISystem.h"

#include "components/light.h"
#include "components/model.h"
#include "components/parent.h"
#include "components/prefabInstance.h"
#include "components/skybox.h"
#include "components/transform.h"
#include "editor/editorShared.h"
#include "engine/engine.h"
#include "foundation/ecs/componentManager.h"
#include "systems/scene/sceneSerializer.h"
#include "systems/scene/transformSystem.h"

#include <algorithm>
#include <cstdio>
#include <functional>
#include <imgui/imgui.h>
#include <string>
#include <unordered_set>
#include <vector>

using namespace EditorShared;

// Whether the Explorer may give `child` the parent `parent` (-1: none), with the reason in the status bar if not
bool EditorUISystem::reparentAllowed(Engine &engine, Entity child, Entity parent) {
  if (engine.editing().isTesting()) {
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
    // A script, sound, model, animator or behavior tree from the asset browser goes onto the entity
    const ImGuiPayload *asset = ImGui::GetDragDropPayload();
    if (asset && asset->IsDataType(AssetBrowser::kPayload) && asset->Data) {
      const std::string path = static_cast<const char *>(asset->Data);
      const AssetBrowser::Kind kind = AssetBrowser::classify(path);
      if ((kind == AssetBrowser::Kind::Script || kind == AssetBrowser::Kind::Sound ||
           kind == AssetBrowser::Kind::Model || kind == AssetBrowser::Kind::Animator ||
           kind == AssetBrowser::Kind::Behavior) &&
          ImGui::AcceptDragDropPayload(AssetBrowser::kPayload)) {
        engine.editing().beginCheckpoint();
        assignAssetToEntity(engine, componentManager, entity, path);
        engine.editing().endCheckpoint();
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
      if (ImGui::Selectable(label.c_str(), candidate == current) &&
          candidate != current) // (the same one: keeps its bone)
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
    const std::vector<std::string> bones = engine.entity(current).bones();
    if (!bones.empty()) {
      const std::string attached = engine.entity(selectedEntity).attachedBone();
      if (ImGui::BeginCombo("Bone", attached.empty() ? "(none)" : attached.c_str())) {
        if (ImGui::Selectable("(none)", attached.empty()) && !attached.empty())
          engine.entity(selectedEntity).setParent(engine.entity(current)); // a plain child again, where it is
        for (const std::string &bone : bones) {
          const std::string label = bone + "##bone";
          if (ImGui::Selectable(label.c_str(), bone == attached) && bone != attached) {
            AttachOptions options;
            options.keepWorld = true;
            engine.entity(selectedEntity).attachTo(engine.entity(current), bone, options);
          }
        }
        ImGui::EndCombo();
      }
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip(
            "Follows a bone of the parent's skeleton (a hand, the head) as it animates, keeping its place\n"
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
        engine.editing().setLocalTransform(selectedEntity, local);
    }
  }

  // Prefab: this entity and its children, to instantiate as often as needed
  ImGui::BeginDisabled(
      engine.editing().isTesting()); // a link made while playing would go with Stop, the file would stay
  if (ImGui::Button("Save as Prefab..."))
    openSavePrefab(engine, selectedEntity);
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && engine.editing().isTesting())
    ImGui::SetTooltip("Works while editing: stop the game first");
  else if (ImGui::IsItemHovered())
    ImGui::SetTooltip(
        "Saves this entity and its children in assets/prefabs and links it to the file: editing the\n"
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
  if (!engine.editing().isTesting() &&
      ImGui::BeginPopupContextWindow("ExplorerEmptyContext",
                                     ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) {
    renderCreateEntityMenuItems(engine, systemManager, componentManager);
    ImGui::EndPopup();
  }

  ImGui::EndChild();
  // A scene dragged from the Assets panel onto the list is added next to the open ones
  acceptSceneDrop(engine, treeMin, ImVec2(treeMin.x + avail.x, treeMin.y + avail.y - buttonHeight));

  ImGui::BeginDisabled(engine.editing().isTesting());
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

  if (!engine.editing().moveToScene(entity, targetPath))
    return false;
  if (warnOnlyEnv)
    setStatus("Moved the active scene's only Sun/Skybox into an area; Environment only comes from the active scene",
              false);
  return true;
}
