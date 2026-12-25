// The Properties panel's "+ Add Component" button and its searchable list.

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
#include "components/script.h"
#include "components/skybox.h"
#include "components/springBones.h"
#include "components/tags.h"
#include "components/terrain.h"
#include "components/trail.h"
#include "components/transform.h"
#include "engine/engine.h"
#include "foundation/ecs/componentManager.h"
#include "systems/physics/ragdollSystem.h"
#include "systems/render/lightSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/sceneSerializer.h"

#include <algorithm>
#include <cctype>
#include <functional>
#include <imgui/imgui.h>
#include <string>

void EditorUISystem::renderAddComponentMenu(Engine &engine, SystemManager &systemManager,
                                            ComponentManager &componentManager, SDL_Window *window) {
  static char compFilter[64] = "";
  static bool focusCompFilter = false;
  ImGui::BeginDisabled(engine.editing().isTesting());
  if (ImGui::Button("+ Add Component", ImVec2(-1, 0))) {
    compFilter[0] = '\0';
    focusCompFilter = true;
    ImGui::OpenPopup("AddComponentPopup");
  }
  ImGui::EndDisabled();
  if (ImGui::BeginPopup("AddComponentPopup")) {
    ImGui::SetNextItemWidth(220.0f);
    if (focusCompFilter) {
      ImGui::SetKeyboardFocusHere();
      focusCompFilter = false;
    }
    const bool enterPressed = ImGui::InputTextWithHint("##compFilter", "Search component...", compFilter,
                                                       sizeof(compFilter), ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::Separator();

    std::string queryLower(compFilter);
    std::transform(queryLower.begin(), queryLower.end(), queryLower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    auto matches = [&](const char *label) {
      if (queryLower.empty())
        return true;
      std::string lower(label);
      std::transform(lower.begin(), lower.end(), lower.begin(),
                     [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
      return lower.find(queryLower) != std::string::npos;
    };

    // For the components that are somewhere
    auto needTransform = [&] {
      if (!componentManager.has<Transform>(selectedEntity))
        componentManager.addInPlace<Transform>(selectedEntity);
    };
    bool picked = false;
    bool anyShown = false;
    auto compItem = [&](const char *label, const std::function<void()> &addFn) {
      if (!matches(label))
        return;
      anyShown = true;
      if (ImGui::MenuItem(label) || (enterPressed && !picked)) {
        engine.editing().beginCheckpoint();
        addFn();
        engine.editing().endCheckpoint();
        picked = true;
        ImGui::CloseCurrentPopup();
      }
    };

    if (!componentManager.has<Model>(selectedEntity)) {
      compItem("Model...", [&] {
        m_pendingFileCreate = {PendingFileCreate::Kind::AttachModel, selectedEntity, {}};
        static const SDL_DialogFileFilter filters[] = {{"3D Models", "glb;gltf;obj;fbx"}};
        SDL_ShowOpenFileDialog(fileDialogCallback, new std::string("create_entity_file"), window, filters, 1, nullptr,
                               false);
      });
    }
    if (!componentManager.has<Light>(selectedEntity)) {
      compItem("Light", [&] {
        componentManager.addInPlace<Light>(selectedEntity);
        systemManager.getSystem<LightSystem>().createLight(selectedEntity);
      });
    }
    if (!componentManager.has<Camera>(selectedEntity)) {
      compItem("Camera", [&] { componentManager.addInPlace<Camera>(selectedEntity); });
    }
    if (componentManager.has<Camera>(selectedEntity) && !componentManager.has<CameraRig>(selectedEntity)) {
      compItem("Camera Rig", [&] { componentManager.addInPlace<CameraRig>(selectedEntity); });
    }
    if (!componentManager.has<ParticleEmitter>(selectedEntity)) {
      compItem("Particle Emitter", [&] { componentManager.addInPlace<ParticleEmitter>(selectedEntity); });
    }
    if (!componentManager.has<Trail>(selectedEntity)) {
      compItem("Trail", [&] { engine.entity(selectedEntity).addTrail(); });
    }
    if (!componentManager.has<Cubemap>(selectedEntity)) {
      compItem("Cubemap", [&] {
        needTransform();
        componentManager.addInPlace<Cubemap>(selectedEntity);
      });
    }
    if (!componentManager.has<Decal>(selectedEntity)) {
      compItem("Decal", [&] {
        needTransform();
        componentManager.addInPlace<Decal>(selectedEntity);
      });
    }
    if (!componentManager.has<Lightmap>(selectedEntity))
      compItem("Lightmap", [&] { componentManager.addInPlace<Lightmap>(selectedEntity); });
    if (!componentManager.has<LightProbeVolume>(selectedEntity)) {
      compItem("Light Probe Volume", [&] {
        needTransform();
        componentManager.addInPlace<LightProbeVolume>(selectedEntity);
      });
    }
    if (!componentManager.has<Terrain>(selectedEntity) && !componentManager.has<Model>(selectedEntity)) {
      compItem("Terrain", [&] {
        needTransform();
        Terrain &terrain = componentManager.addInPlace<Terrain>(selectedEntity);
        terrain.path = systemManager.getSystem<SceneSerializer>().freeTerrainPath();
        terrain.edit();
      });
    }
    if (!componentManager.has<Skybox>(selectedEntity)) {
      compItem("Skybox / Environment", [&] { componentManager.addInPlace<Skybox>(selectedEntity); });
    }
    if (!componentManager.has<RigidBody>(selectedEntity) &&
        !componentManager.has<CharacterController>(selectedEntity)) {
      compItem("Rigid Body", [&] { componentManager.addInPlace<RigidBody>(selectedEntity); });
      compItem("Character Controller", [&] { componentManager.addInPlace<CharacterController>(selectedEntity); });
    }
    if (!componentManager.has<Collision>(selectedEntity)) {
      compItem("Collision (AABB)", [&] { componentManager.addInPlace<Collision>(selectedEntity); });
    }
    if (!componentManager.has<Joint>(selectedEntity) && componentManager.has<RigidBody>(selectedEntity)) {
      compItem("Joint", [&] { componentManager.addInPlace<Joint>(selectedEntity); });
    }
    if (!componentManager.has<Hitbox>(selectedEntity)) {
      compItem("Hitbox", [&] {
        needTransform();
        engine.entity(selectedEntity).setHitbox();
      });
    }
    if (!componentManager.has<Hurtboxes>(selectedEntity) &&
        systemManager.getSystem<RagdollSystem>().animatedModelOf(selectedEntity) >= 0) {
      compItem("Hurtboxes", [&] { engine.entity(selectedEntity).setHurtboxes(); });
    }
    if (!componentManager.has<NavAgent>(selectedEntity)) {
      compItem("Nav Agent", [&] { componentManager.addInPlace<NavAgent>(selectedEntity); });
    }
    if (!componentManager.has<NavLink>(selectedEntity)) {
      compItem("Nav Link", [&] {
        needTransform();
        componentManager.addInPlace<NavLink>(selectedEntity);
      });
    }
    if (!componentManager.has<Behavior>(selectedEntity)) {
      compItem("Behavior Tree", [&] { componentManager.addInPlace<Behavior>(selectedEntity); });
    }
    if (!componentManager.has<Script>(selectedEntity)) {
      compItem("Script", [&] {
        std::string name = "entity";
        if (const Name *entityName = componentManager.tryGet<Name>(selectedEntity))
          name = entityName->name;
        std::transform(name.begin(), name.end(), name.begin(),
                       [](unsigned char c) { return std::isalnum(c) ? static_cast<char>(std::tolower(c)) : '_'; });
        componentManager.addInPlace<Script>(selectedEntity, "scripts/" + name + ".lua");
      });
    }
    if (!componentManager.has<AudioSource>(selectedEntity)) {
      compItem("Audio Source", [&] {
        auto &src = componentManager.addInPlace<AudioSource>(selectedEntity);
        src.playing = false;
      });
    }
    if (!componentManager.has<ReverbZone>(selectedEntity))
      compItem("Reverb Zone", [&] { componentManager.addInPlace<ReverbZone>(selectedEntity); });
    if (!componentManager.has<Animator>(selectedEntity)) {
      const Model *model = componentManager.tryGet<Model>(selectedEntity);
      if (model && systemManager.getSystem<ResourceSystem>().getMesh(model->meshHandle).getAnimation())
        compItem("Animator", [&] { componentManager.addInPlace<Animator>(selectedEntity); });
    }
    if (!componentManager.has<SpringBones>(selectedEntity)) {
      const Model *model = componentManager.tryGet<Model>(selectedEntity);
      if (model && systemManager.getSystem<ResourceSystem>().getMesh(model->meshHandle).getAnimation())
        compItem("Spring Bones", [&] { engine.entity(selectedEntity).setSpringBones(SpringBones()); });
    }
    if (!componentManager.has<AnimationStateMachine>(selectedEntity)) {
      const Model *model = componentManager.tryGet<Model>(selectedEntity);
      if (model && systemManager.getSystem<ResourceSystem>().getMesh(model->meshHandle).getAnimation())
        compItem("Animation State Machine",
                 [&] { componentManager.addInPlace<AnimationStateMachine>(selectedEntity); });
    }
    if (!componentManager.has<Tags>(selectedEntity)) {
      compItem("Tags", [&] { componentManager.addInPlace<Tags>(selectedEntity); });
    }
    if (!componentManager.has<Transform>(selectedEntity)) {
      compItem("Transform", [&] { componentManager.addInPlace<Transform>(selectedEntity); });
    }
    for (const ReflectedComponent &reflected : engine.editing().reflectedComponents()) {
      if (reflected.add && !reflected.get(componentManager, selectedEntity))
        compItem(reflected.name.c_str(), [&] { reflected.add(componentManager, selectedEntity); });
    }
    if (!anyShown)
      ImGui::TextDisabled("No matching component");
    ImGui::EndPopup();
  }
}
