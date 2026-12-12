// The scatter brush (View > Terrain, the Scatter tab): spreads models and prefabs over the surfaces under a circle that follows the
// mouse in the view. A drag adds instances up to the density, keeping the spacing; Shift+drag removes the ones in the
// circle. Instances are children of an entity named "Scatter" with the tag "scatter" in the active scene, so they are
// saved with it, and only those children are ever removed. The math is in scatterBrush.h.
#include "systems/editorUISystem.h"
#include "components/camera.h"
#include "components/model.h"
#include "components/tags.h"
#include "components/transform.h"
#include "foundation/core/engine.h"
#include "rendering/resources/material.h"
#include "rendering/resources/mesh.h"
#include "systems/cameraSystem.h"
#include "systems/editor/assetBrowser.h"
#include "systems/resourceSystem.h"
#include "systems/stateSystem.h"
#include "systems/transformSystem.h"
#include <ImGuizmo.h>
#include <algorithm>
#include <filesystem>
#include <glm/gtc/constants.hpp>
#include <limits>

namespace {
constexpr const char *kScatterTag = "scatter";

bool hasScatterTag(ComponentManager &componentManager, Entity entity) {
  const Tags *tags = componentManager.tryGet<Tags>(entity);
  return tags && std::find(tags->tags.begin(), tags->tags.end(), kScatterTag) != tags->tags.end();
}

// Whether the entity is (a part of) an instance the brush placed: below an entity tagged "scatter"
bool underScatterGroup(Engine &engine, ComponentManager &componentManager, Entity entity) {
  int depth = 0;
  for (Entity up = engine.getParent(entity); up != -1 && depth < 256; up = engine.getParent(up), ++depth)
    if (hasScatterTag(componentManager, up))
      return true;
  return false;
}

// The rotation calculateModelMatrix makes of a Transform's angles (Y, then X, then Z)
glm::quat rotationOf(const glm::vec3 &degrees) {
  return glm::angleAxis(glm::radians(degrees.y), glm::vec3(0, 1, 0)) *
         glm::angleAxis(glm::radians(degrees.x), glm::vec3(1, 0, 0)) *
         glm::angleAxis(glm::radians(degrees.z), glm::vec3(0, 0, 1));
}

bool insideView(const glm::vec4 &rect, const ImVec2 &mouse) {
  return mouse.x >= rect.x && mouse.y >= rect.y && mouse.x < rect.x + rect.z && mouse.y < rect.y + rect.w;
}
} // namespace

void EditorUISystem::renderScatterTab(Engine &engine) {
  scatterBrush::Settings &settings = m_scatter.settings;
  ImGui::Checkbox("Paint", &m_scatter.painting);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("While on, a drag in the view adds instances and Shift+drag removes them (clicks do not select).\n"
                      "Each stroke is one undo step.");
  if (engine.isTesting())
    ImGui::TextDisabled("Stop the game to paint");

  ImGui::SeparatorText("Assets");
  int removed = -1;
  for (size_t i = 0; i < m_scatter.assets.size(); ++i) {
    ImGui::PushID(static_cast<int>(i));
    if (ImGui::SmallButton("x"))
      removed = static_cast<int>(i);
    ImGui::SameLine();
    ImGui::TextUnformatted(m_scatter.assets[i].c_str());
    ImGui::PopID();
  }
  if (removed >= 0)
    m_scatter.assets.erase(m_scatter.assets.begin() + removed);
  ImGui::Button(m_scatter.assets.empty() ? "Drop models or prefabs here" : "Drop more here",
                ImVec2(-FLT_MIN, 0.0f));
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Drag models or prefabs from the Assets panel; each instance picks one of them at random");
  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload(AssetBrowser::kPayload)) {
      const std::string asset(static_cast<const char *>(payload->Data));
      const AssetBrowser::Kind kind = AssetBrowser::classify(asset);
      if ((kind == AssetBrowser::Kind::Model || kind == AssetBrowser::Kind::Prefab) &&
          std::find(m_scatter.assets.begin(), m_scatter.assets.end(), asset) == m_scatter.assets.end())
        m_scatter.assets.push_back(asset);
    }
    ImGui::EndDragDropTarget();
  }

  ImGui::SeparatorText("Brush");
  ImGui::SliderFloat("Radius", &settings.radius, 0.5f, 30.0f, "%.1f m");
  ImGui::SliderFloat("Density", &settings.density, 0.1f, 100.0f, "%.1f / 100 m2", ImGuiSliderFlags_Logarithmic);
  ImGui::SliderFloat("Spacing", &settings.spacing, 0.0f, 10.0f, "%.2f m");
  ImGui::DragFloatRange2("Scale", &settings.scaleMin, &settings.scaleMax, 0.01f, 0.05f, 10.0f, "%.2f", "%.2f",
                         ImGuiSliderFlags_AlwaysClamp);
  ImGui::Checkbox("Random turn", &settings.randomYaw);
  ImGui::SliderFloat("Follow slope", &settings.alignToNormal, 0.0f, 1.0f, "%.2f");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("0 stands upright (trees), 1 leans with the ground (rocks)");
  ImGui::SliderFloat("Max slope", &settings.maxSlope, 0.0f, 90.0f, "%.0f deg");
  ImGui::SliderFloat("Sink", &settings.sink, 0.0f, 2.0f, "%.2f m");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("How far each instance goes into the ground (hides its base on a slope)");
  settings.radius = std::max(settings.radius, 0.1f);
  settings.density = std::max(settings.density, 0.0f);
  settings.spacing = std::max(settings.spacing, 0.0f);

  size_t count = 0;
  const EntityManager &entities = engine.getEntityManager();
  for (const GameEntity &group : engine.findTagged(kScatterTag))
    if (entities.sceneOf(group.id()) == entities.activeScene())
      count += engine.getChildren(group.id()).size();
  ImGui::TextDisabled("%zu instance(s) in the active scene", count);

  ImGui::SeparatorText("Placing");
  ImGui::Checkbox("Lean with the surface", &m_scatter.leanPlaced);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Models and prefabs dropped in the view or made from the Create menu tilt with the surface they\n"
                      "land on, as Align to surface's Tilt does. Off: they stand upright on it. Characters always do.");
}

Entity EditorUISystem::scatterGroup(Engine &engine, ComponentManager &componentManager) {
  EntityManager &entities = engine.getEntityManager();
  const int scene = entities.activeScene();
  for (const GameEntity &group : engine.findTagged(kScatterTag))
    if (engine.getParent(group.id()) == -1 && entities.sceneOf(group.id()) == scene)
      return group.id();
  const Entity group = engine.entities().create("Scatter").withTransform(glm::vec3(0.0f)).build();
  if (group != -1)
    componentManager.addInPlace<Tags>(group).tags.push_back(kScatterTag);
  return group;
}

void EditorUISystem::updateScatterBrush(Engine &engine, SystemManager &systemManager,
                                        ComponentManager &componentManager) {
  m_scatterActive = m_showTerrain && m_terrainVisible && m_scatter.painting && m_viewForEditor && !m_altPicking && !engine.isTesting() &&
                    !systemManager.getSystem<StateSystem>().isToggled(Toggle::CursorLock);
  if (!m_scatterActive) {
    m_scatterStroke = false;
    return;
  }
  const ImGuiIO &io = ImGui::GetIO();
  if (m_scatterStroke && !ImGui::IsMouseDown(ImGuiMouseButton_Left))
    m_scatterStroke = false;
  if (mouseOnPanels() || !insideView(m_viewRect, io.MousePos))
    return; // the panels have the mouse: they take its clicks (a stroke that leaves the view pauses there)
  const auto ray = engine.screenRay(viewMouse());
  if (!ray)
    return;
  const auto notInstance = [&](Entity entity) { return !underScatterGroup(engine, componentManager, entity); };
  const auto hit = engine.raycastModels(ray->origin, ray->direction, std::numeric_limits<float>::max(), notInstance);
  if (!hit)
    return;

  // The brush: a circle on the level of the point under the cursor, red when it removes
  const bool erase = io.KeyShift;
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  if (const Camera *camera = cameraEntity != -1 ? componentManager.tryGet<Camera>(cameraEntity) : nullptr) {
    const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
    const ImU32 color = erase ? IM_COL32(255, 90, 80, 230) : IM_COL32(110, 230, 120, 230);
    ImDrawList *drawList = ImGui::GetBackgroundDrawList();
    constexpr int kSegments = 48;
    const float radius = m_scatter.settings.radius;
    for (int i = 0; i < kSegments; ++i) {
      const float a = glm::two_pi<float>() * i / kSegments, b = glm::two_pi<float>() * (i + 1) / kSegments;
      const glm::vec4 from = toClip * glm::vec4(hit->point + radius * glm::vec3(std::cos(a), 0.0f, std::sin(a)), 1.0f);
      const glm::vec4 to = toClip * glm::vec4(hit->point + radius * glm::vec3(std::cos(b), 0.0f, std::sin(b)), 1.0f);
      if (from.w > 0.01f && to.w > 0.01f)
        drawList->AddLine(fromClip(from), fromClip(to), color, 2.0f);
    }
    const glm::vec4 center = toClip * glm::vec4(hit->point, 1.0f);
    if (center.w > 0.01f)
      drawList->AddCircleFilled(fromClip(center), 3.0f, color);
  }

  const bool onGizmo = (m_gizmoShown && (ImGuizmo::IsOver() || ImGuizmo::IsUsing())) || m_resizeHovered ||
                       m_resize.axis >= 0; // the press grabs the gizmo or a resize handle, as without the brush
  if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !m_scatterStroke && !onGizmo) {
    m_scatterStroke = true;
    engine.endCheckpoint(); // the scene before the stroke is the undo step's start; endEditTracking closes it
    engine.beginCheckpoint();
    scatterDab(engine, systemManager, componentManager, hit->point, erase);
    m_scatterLastDab = hit->point;
  } else if (m_scatterStroke &&
             glm::distance(hit->point, m_scatterLastDab) > std::max(m_scatter.settings.radius * 0.35f, 0.1f)) {
    scatterDab(engine, systemManager, componentManager, hit->point, erase);
    m_scatterLastDab = hit->point;
  }
}

void EditorUISystem::scatterDab(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager,
                                const glm::vec3 &center, bool erase) {
  const scatterBrush::Settings &settings = m_scatter.settings;
  const glm::vec2 middle(center.x, center.z);
  // The instances near the brush, across the ground, of the active scene's groups; within the brush's radius in
  // height too, so a floor above or below is not touched
  const EntityManager &entities = engine.getEntityManager();
  std::vector<glm::vec2> nearby;
  std::vector<Entity> inside;
  for (const GameEntity &group : engine.findTagged(kScatterTag)) {
    if (entities.sceneOf(group.id()) != entities.activeScene())
      continue;
    for (Entity child : engine.getChildren(group.id())) {
      const Transform *transform = componentManager.tryGet<Transform>(child);
      if (!transform || std::abs(transform->position.y - center.y) > settings.radius + 1.0f)
        continue;
      const glm::vec2 at(transform->position.x, transform->position.z);
      const float distance = glm::distance(at, middle);
      if (distance <= settings.radius)
        inside.push_back(child);
      if (distance <= settings.radius + settings.spacing)
        nearby.push_back(at);
    }
  }
  if (erase) {
    for (Entity entity : inside)
      if (engine.isAlive(entity))
        engine.destroyEntity(entity);
    return;
  }
  if (m_scatter.assets.empty())
    return;
  constexpr int kMostPerDab = 256; // a dense, wide brush fills its circle over several dabs, not in one frame
  const int wanted = std::min(kMostPerDab, scatterBrush::targetCount(settings.radius, settings.density) -
                                               static_cast<int>(inside.size()));
  if (wanted <= 0)
    return;
  const std::vector<glm::vec2> points =
      scatterBrush::samplePoints(middle, settings.radius, wanted, settings.spacing, nearby, m_scatterRng);
  if (points.empty())
    return;
  const Entity group = scatterGroup(engine, componentManager);
  if (group == -1)
    return;

  auto &resourceSystem = systemManager.getSystem<ResourceSystem>();
  const uint32_t shader = resourceSystem.getMaterial(0).getShaderHandle();
  const auto notInstance = [&](Entity entity) { return !underScatterGroup(engine, componentManager, entity); };
  std::uniform_int_distribution<size_t> pickAsset(0, m_scatter.assets.size() - 1);
  std::uniform_real_distribution<float> turn(0.0f, 360.0f);
  // The ground under each point is looked for from a little above the brush, not from the sky: under a roof or a
  // bridge the instances go on the floor the brush is on
  const float above = settings.radius + 1.0f;
  for (const glm::vec2 &point : points) {
    const auto ground = engine.raycastModels(glm::vec3(point.x, center.y + above, point.y), glm::vec3(0, -1, 0),
                                             above * 3.0f, notInstance);
    if (!ground || !scatterBrush::slopeAllowed(ground->normal, settings.maxSlope))
      continue;
    const std::string asset = m_scatter.assets[pickAsset(m_scatterRng)];
    const float scale = scatterBrush::randomScale(settings.scaleMin, settings.scaleMax, m_scatterRng);
    const float yaw = settings.randomYaw ? turn(m_scatterRng) : 0.0f;
    const glm::quat rotation = scatterBrush::instanceRotation(ground->normal, settings.alignToNormal, yaw);

    Entity placed = -1;
    if (AssetBrowser::classify(asset) == AssetBrowser::Kind::Prefab)
      placed = engine.instantiate(asset, ground->point);
    else
      placed = engine.entities()
                   .create(std::filesystem::path(asset).stem().string())
                   .withModel(asset, ground->point, glm::vec3(0.0f), glm::vec3(1.0f), shader)
                   .build();
    Transform *transform = placed != -1 ? componentManager.tryGet<Transform>(placed) : nullptr;
    if (!transform)
      continue;
    // A model rests its lowest point on the ground (a prefab its origin), less the sink, along its own up
    float lift = -settings.sink;
    if (const Model *model = componentManager.tryGet<Model>(placed))
      lift -= resourceSystem.getMesh(model->meshHandle).getBoundsMin().y * transform->scale.y * scale;
    const glm::quat turned = rotation * rotationOf(transform->rotation);
    transform->rotation = TransformSystem::eulerDegrees(turned);
    transform->scale *= scale;
    transform->position = ground->point + (rotation * glm::vec3(0.0f, 1.0f, 0.0f)) * lift;
    engine.setParent(placed, group);
  }
}
