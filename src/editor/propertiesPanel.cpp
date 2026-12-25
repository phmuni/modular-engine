// The Properties panel: the components of the selected entity, to edit, add and remove. The fields of each are in
// componentSections.h.

#include "editor/componentSections.h"
#include "editor/editorUISystem.h"

#include "components/animationStateMachine.h"
#include "components/animator.h"
#include "components/audioSource.h"
#include "components/camera.h"
#include "components/cameraRig.h"
#include "components/characterController.h"
#include "components/collision.h"
#include "components/cubemap.h"
#include "components/decal.h"
#include "components/farModel.h"
#include "components/hitbox.h"
#include "components/hurtboxes.h"
#include "components/joint.h"
#include "components/light.h"
#include "components/lightProbeVolume.h"
#include "components/lightmap.h"
#include "components/model.h"
#include "components/name.h"
#include "components/navAgent.h"
#include "components/navLink.h"
#include "components/particleEmitter.h"
#include "components/reverbZone.h"
#include "components/rigidBody.h"
#include "components/saveId.h"
#include "components/script.h"
#include "components/skybox.h"
#include "components/springBones.h"
#include "components/tags.h"
#include "components/terrain.h"
#include "components/trail.h"
#include "components/transform.h"
#include "engine/engine.h"
#include "foundation/ecs/componentManager.h"
#include "systems/app/stateSystem.h"
#include "systems/app/windowSystem.h"
#include "systems/render/lightSystem.h"
#include "systems/render/resourceSystem.h"

#include <cstring>
#include <functional>
#include <glm/glm.hpp>
#include <imgui/imgui.h>
#include <string>
#include <utility>

namespace {
// A component's part of the panel, when the entity has it: its header, Remove and what `fields` draws of it. True once
// it was removed: the panel then draws nothing more of the entity until the next frame. `beforeRemove`: what else goes
// with it.
template <typename T, typename Fields>
bool section(ComponentManager &components, Entity entity, const char *title, const char *id, const Fields &fields,
             bool separator = true, const std::function<void()> &beforeRemove = nullptr) {
  if (!components.has<T>(entity) || !ImGui::CollapsingHeader(title, ImGuiTreeNodeFlags_DefaultOpen))
    return false;
  if (ImGui::SmallButton((std::string("Remove##") + id).c_str())) {
    if (beforeRemove)
      beforeRemove();
    if (components.has<T>(entity))
      components.removeComponent<T>(entity);
    return true;
  }
  if (separator)
    ImGui::Separator();
  fields(components.get<T>(entity));
  return false;
}
} // namespace

// The name, the save options and the parent
void EditorUISystem::renderEntityHeader(Engine &engine, SystemManager &systemManager,
                                        ComponentManager &componentManager) {
  auto *nc = componentManager.tryGet<Name>(selectedEntity);
  if (nc) {
    char buf[64];
    std::strncpy(buf, nc->name.c_str(), sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    if (ImGui::InputText("Name", buf, sizeof(buf))) {
      nc->name = buf;
    }
  }
  ImGui::Text("Entity ID: %d", selectedEntity);
  // Save games (components/saveId.h): the id the scene file gives it, and whether a bonfire rest brings it back
  if (!engine.entity(selectedEntity).isRuntime()) {
    const SaveId *saveId = componentManager.tryGet<SaveId>(selectedEntity);
    bool respawns = saveId && saveId->respawns;
    if (ImGui::Checkbox("Respawns", &respawns)) {
      if (SaveId *existing = componentManager.tryGet<SaveId>(selectedEntity))
        existing->respawns = respawns;
      else
        componentManager.addInPlace<SaveId>(selectedEntity, SaveId{std::string(), respawns});
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Save games: once the game destroys it, it stays gone in that save slot.\n"
                        "With Respawns it comes back when the game calls save.respawn()\n"
                        "(resting at a bonfire), and its saved state is forgotten.");
    ImGui::SameLine();
    ImGui::TextDisabled("save id: %s", saveId && !saveId->id.empty() ? saveId->id.c_str() : "(given on save)");
  }
  if (m_selection.size() > 1) {
    ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "%zu selected; showing the last one clicked",
                       m_selection.size());
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip(
          "Position, rotation and scale edits here apply to all of them (as changes);\n"
          "the gizmo moves, turns and scales them together.\nA light's Mode applies to all the lights selected");
  }
  renderParentAndPrefab(engine, systemManager, componentManager);
  m_prefabs.drawInstance(systemManager, componentManager, selectedEntity);
  ImGui::Separator();
}

void EditorUISystem::drawTransform(ComponentManager &componentManager) {
  // No Remove, as in Unity: the render, physics, camera and children all read an entity's Transform
  auto &t = componentManager.get<Transform>(selectedEntity);
  if (!componentManager.has<Camera>(selectedEntity))
    m_gizmo.drawControls();
  const Transform editedFrom = t;
  const bool movedField = ImGui::DragFloat3("Position##t", &t.position.x, 0.1f);
  const bool turnedField = ImGui::DragFloat3("Rotation##t", &t.rotation.x, 0.1f);
  const bool scaledField = ImGui::DragFloat3("Scale##t", &t.scale.x, 0.01f);
  // With several selected, the same change goes to the others (the roots, which carry their children)
  if ((movedField || turnedField || scaledField) && m_selection.size() > 1)
    for (Entity other : selectionRoots(componentManager)) {
      Transform *otherTransform = componentManager.tryGet<Transform>(other);
      if (other == selectedEntity || !otherTransform || componentManager.has<Camera>(other))
        continue;
      if (movedField)
        otherTransform->position += t.position - editedFrom.position;
      if (turnedField)
        otherTransform->rotation += t.rotation - editedFrom.rotation;
      if (scaledField)
        otherTransform->scale = glm::max(otherTransform->scale + (t.scale - editedFrom.scale), glm::vec3(0.001f));
    }
}

bool EditorUISystem::renderComponentSections(Engine &engine, SystemManager &systemManager,
                                             ComponentManager &componentManager, SDL_Window *window) {
  using ComponentSections::draw;
  auto &components = componentManager;
  auto &resourceSystem = systemManager.getSystem<ResourceSystem>();
  const CollisionLayers &layers = engine.physics().layers();
  const Entity entity = selectedEntity;

  if (components.has<Transform>(entity) && ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen))
    drawTransform(components);
  if (components.has<Camera>(entity) &&
      renderCameraInspector(entity, systemManager, components, resourceSystem, window))
    return true;
  if (section<Tags>(components, entity, "Tags", "tags", [](Tags &tags) { draw(tags); }))
    return true;
  // Follows another entity (only while the free camera is off, which the panel says)
  if (section<CameraRig>(components, entity, "Camera Rig", "rig", [&](CameraRig &rig) {
        draw(rig, systemManager.getSystem<StateSystem>().isToggled(Toggle::FreeCamera));
      }))
    return true;
  if (section<Light>(
          components, entity, "Light", "light", [&](Light &light) { drawLight(engine, entity, light); }, true,
          [&] { systemManager.getSystem<LightSystem>().destroyLight(entity); }))
    return true;
  if (m_lightToChild != -1) {
    if (const Entity child = engine.editing().moveLightToChild(std::exchange(m_lightToChild, -1)); child != -1)
      selectAndReveal(child);
    return true;
  }
  if (components.has<Model>(entity) && renderModelInspector(engine, entity, components, resourceSystem, window))
    return true;
  if (components.has<ParticleEmitter>(entity) && renderParticleInspector(engine, entity, components))
    return true;
  if (section<Trail>(components, entity, "Trail", "trail",
                     [&](Trail &trail) { draw(trail, components.tryGet<Hitbox>(entity)); }))
    return true;
  if (section<Collision>(components, entity, "Collision (AABB)", "collision",
                         [&](Collision &collision) { draw(collision, layers); }))
    return true;
  if (section<AudioSource>(components, entity, "Audio Source", "audio",
                           [&](AudioSource &source) { draw(source, engine, entity, window); }))
    return true;
  if (section<ReverbZone>(components, entity, "Reverb Zone", "reverb", [&](ReverbZone &zone) { draw(zone, engine); }))
    return true;
  if (section<RigidBody>(components, entity, "Rigid Body", "body", [&](RigidBody &body) { draw(body, layers); }))
    return true;
  if (section<Joint>(components, entity, "Joint", "joint", [&](Joint &component) {
        // Edited on a copy, like the body: the constraint is built again only when what it is made of changes
        Joint joint = component;
        drawJoint(engine, entity, joint);
        components.get<Joint>(entity) = joint;
      }))
    return true;
  // A skinned humanoid model (the entity's or a child's) with a valid description
  drawRagdollSection(engine, entity);
  if (section<SpringBones>(
          components, entity, "Spring Bones", "springBones",
          [&](SpringBones &springs) { draw(springs, engine, entity); }, true,
          [&] { engine.entity(entity).removeSpringBones(); }))
    return true;
  if (section<Hitbox>(components, entity, "Hitbox", "hitbox", [&](Hitbox &hitbox) {
        draw(hitbox, engine, entity);
        drawOffsetHandlePicker(engine, components, OffsetHandleOwner::Hitbox);
      }))
    return true;
  if (section<Hurtboxes>(components, entity, "Hurtboxes", "hurtboxes",
                         [&](Hurtboxes &hurtboxes) { drawHurtboxes(engine, entity, hurtboxes); }))
    return true;
  if (section<Script>(components, entity, "Script", "script", [&](Script &script) { draw(script, engine, entity); }))
    return true;
  if (section<Behavior>(components, entity, "Behavior Tree", "behavior", [&](Behavior &behavior) {
        if (draw(behavior, engine))
          openBehavior(engine, behavior.path);
      }))
    return true;
  if (section<Animator>(components, entity, "Animator", "anim",
                        [&](Animator &animator) { drawAnimator(engine, entity, animator); }))
    return true;
  if (section<AnimationStateMachine>(components, entity, "Animation State Machine", "statemachine",
                                     [&](AnimationStateMachine &machine) {
                                       if (draw(machine, engine, entity))
                                         openAnimator(machine.path, entity);
                                     }))
    return true;
  if (section<CharacterController>(components, entity, "Character Controller", "character",
                                   [&](CharacterController &character) { draw(character, layers); }))
    return true;
  if (components.has<NavLink>(entity) && renderNavLinkSection(engine, components))
    return true;
  if (section<NavAgent>(components, entity, "Nav Agent", "navagent",
                        [&](NavAgent &agent) { draw(agent, engine, entity); }))
    return true;
  if (section<Skybox>(components, entity, "Skybox / Environment", "sky",
                      [&](Skybox &sky) { draw(sky, engine, entity, window); }))
    return true;
  if (section<Cubemap>(
          components, entity, "Cubemap", "probe", [&](Cubemap &probe) { drawCubemap(engine, entity, probe); }, false))
    return true;
  if (section<Decal>(components, entity, "Decal", "decal", [&](Decal &decal) { drawDecal(engine, decal); }, false))
    return true;
  if (section<Lightmap>(
          components, entity, "Lightmap", "lightmap",
          [&](Lightmap &lightmap) { drawLightmap(engine, entity, lightmap); }, false))
    return true;
  if (section<Terrain>(
          components, entity, "Terrain", "terrain",
          [&](Terrain &terrain) { m_terrain.drawSection(engine, terrain, window); }, false))
    return true;
  if (components.has<FarModel>(entity) && ImGui::CollapsingHeader("Far Model", ImGuiTreeNodeFlags_DefaultOpen))
    drawFarModel(engine, entity, components.get<FarModel>(entity));
  if (section<LightProbeVolume>(
          components, entity, "Light Probe Volume", "lightvolume",
          [&](LightProbeVolume &volume) { drawLightProbeVolume(engine, entity, volume); }, false))
    return true;

  // The game's own components, registered with Engine::registerComponent
  for (const ReflectedComponent &reflected : engine.editing().reflectedComponents()) {
    void *component = reflected.get(components, entity);
    if (!component)
      continue;
    bool removed = false;
    ImGui::PushID(reflected.name.c_str());
    if (ImGui::CollapsingHeader(reflected.name.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
      removed = ImGui::SmallButton("Remove");
      if (removed) {
        reflected.remove(components, entity);
      } else {
        ImGui::Separator();
        for (const ReflectedField &field : reflected.fields)
          draw(field, component);
      }
    }
    ImGui::PopID();
    if (removed)
      return true;
  }
  return false;
}

void EditorUISystem::renderPropertiesPanel(Engine &engine, SystemManager &systemManager,
                                           ComponentManager &componentManager) {
  // Docked at the right, the whole height
  bool open = true;
  ImGui::Begin("Properties", &open);
  if (selectedEntity == -1) {
    if (m_environmentSelected)
      renderEnvironmentSection(engine, systemManager, componentManager);
    else if (m_selectedSceneArea >= 0)
      renderSceneAreaSection(engine);
    else if (sceneSelected(engine))
      renderSceneSection(engine, systemManager, componentManager);
    else
      ImGui::TextDisabled("Nothing selected");
    ImGui::End();
    return;
  }
  if (!open) {
    selectOnly(-1);
    ImGui::End();
    return;
  }

  SDL_Window *window = systemManager.getSystem<WindowSystem>().getWindow();
  ImGui::BeginChild("PropertiesScroll", ImVec2(0, 0), false, ImGuiWindowFlags_None);
  renderEntityHeader(engine, systemManager, componentManager);
  if (!renderComponentSections(engine, systemManager, componentManager, window)) {
    ImGui::Separator();
    renderAddComponentMenu(engine, systemManager, componentManager, window);

    ImGui::Separator();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.7f, 0.15f, 0.15f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.9f, 0.2f, 0.2f, 1.0f));
    const std::string deleteLabel =
        m_selection.size() > 1 ? "Delete " + std::to_string(m_selection.size()) + " Entities" : "Delete Entity";
    if (ImGui::Button(deleteLabel.c_str(), ImVec2(-1, 0)))
      deleteSelected(engine, systemManager, componentManager);
    ImGui::PopStyleColor(2);
  }
  ImGui::EndChild();
  ImGui::End();
}
