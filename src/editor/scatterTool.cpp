// The scatter brush (View > Terrain, the Scatter tab): spreads models and prefabs over the surfaces under a circle that
// follows the mouse in the view. A drag adds instances up to the density, keeping the spacing; Shift+drag removes the
// ones in the circle. Instances are children of an entity named "Scatter" with the tag "scatter" in the active scene,
// so they are saved with it, and only those children are ever removed. The math is in scatterBrush.h.
#include "editor/scatterTool.h"
#include "components/model.h"
#include "components/tags.h"
#include "components/transform.h"
#include "editor/assetBrowser.h"
#include "editor/brushCircle.h"
#include "editor/editorView.h"
#include "engine/engine.h"
#include "rendering/resources/material.h"
#include "rendering/resources/mesh.h"
#include "systems/app/stateSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/transformSystem.h"
#include <algorithm>
#include <filesystem>
#include <imgui/imgui.h>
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
  for (Entity up = engine.entity(entity).parent().id(); up != -1 && depth < 256;
       up = engine.entity(up).parent().id(), ++depth)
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
} // namespace

void ScatterTool::drawTab(Engine &engine) {
  scatterBrush::Settings &settings = m_options.settings;
  ImGui::Checkbox("Paint", &m_options.painting);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip(
        "While on, a drag in the view adds instances and Shift+drag removes them (clicks do not select).\n"
        "Each stroke is one undo step.");
  if (engine.editing().isTesting())
    ImGui::TextDisabled("Stop the game to paint");

  ImGui::SeparatorText("Assets");
  int removed = -1;
  for (size_t i = 0; i < m_options.assets.size(); ++i) {
    ImGui::PushID(static_cast<int>(i));
    if (ImGui::SmallButton("x"))
      removed = static_cast<int>(i);
    ImGui::SameLine();
    ImGui::TextUnformatted(m_options.assets[i].c_str());
    ImGui::PopID();
  }
  if (removed >= 0)
    m_options.assets.erase(m_options.assets.begin() + removed);
  ImGui::Button(m_options.assets.empty() ? "Drop models or prefabs here" : "Drop more here", ImVec2(-FLT_MIN, 0.0f));
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Drag models or prefabs from the Assets panel; each instance picks one of them at random");
  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload(AssetBrowser::kPayload)) {
      const std::string asset(static_cast<const char *>(payload->Data));
      const AssetBrowser::Kind kind = AssetBrowser::classify(asset);
      if ((kind == AssetBrowser::Kind::Model || kind == AssetBrowser::Kind::Prefab) &&
          std::find(m_options.assets.begin(), m_options.assets.end(), asset) == m_options.assets.end())
        m_options.assets.push_back(asset);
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
      count += group.children().size();
  ImGui::TextDisabled("%zu instance(s) in the active scene", count);

  ImGui::SeparatorText("Placing");
  ImGui::Checkbox("Lean with the surface", &m_options.leanPlaced);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Models and prefabs dropped in the view or made from the Create menu tilt with the surface they\n"
                      "land on, as Align to surface's Tilt does. Off: they stand upright on it. Characters always do.");
}

Entity ScatterTool::group(Engine &engine, ComponentManager &componentManager) {
  EntityManager &entities = engine.getEntityManager();
  const int scene = entities.activeScene();
  for (const GameEntity &group : engine.findTagged(kScatterTag))
    if (group.parent().id() == -1 && entities.sceneOf(group.id()) == scene)
      return group.id();
  const Entity group = engine.entities().create("Scatter").withTransform(glm::vec3(0.0f)).build();
  if (group != -1)
    componentManager.addInPlace<Tags>(group).tags.push_back(kScatterTag);
  return group;
}

void ScatterTool::update(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager,
                         const EditorView &view, bool shown) {
  m_active = shown && m_options.painting && view.toolsHaveClicks && !engine.editing().isTesting() &&
             !systemManager.getSystem<StateSystem>().isToggled(Toggle::CursorLock);
  if (!m_active) {
    m_stroke = false;
    return;
  }
  const ImGuiIO &io = ImGui::GetIO();
  if (m_stroke && !ImGui::IsMouseDown(ImGuiMouseButton_Left))
    m_stroke = false;
  if (!view.mouseInside())
    return; // the panels have the mouse: they take its clicks (a stroke that leaves the view pauses there)
  const auto ray = engine.screenRay(view.mouse());
  if (!ray)
    return;
  const auto notInstance = [&](Entity entity) { return !underScatterGroup(engine, componentManager, entity); };
  const auto hit =
      engine.physics().raycastModels(ray->origin, ray->direction, std::numeric_limits<float>::max(), notInstance);
  if (!hit)
    return;

  // The brush: a circle on the level of the point under the cursor, red when it removes
  const bool erase = io.KeyShift;
  const ImU32 color = erase ? IM_COL32(255, 90, 80, 230) : IM_COL32(110, 230, 120, 230);
  const float radius = m_options.settings.radius;
  const std::optional<glm::mat4> toClip = viewToClip(systemManager, componentManager);
  drawBrushCircle(
      view, toClip,
      [&](float angle) { return hit->point + radius * glm::vec3(std::cos(angle), 0.0f, std::sin(angle)); }, color);
  if (toClip) {
    const glm::vec4 center = *toClip * glm::vec4(hit->point, 1.0f);
    if (center.w > 0.01f)
      ImGui::GetBackgroundDrawList()->AddCircleFilled(view.fromClip(center), 3.0f, color);
  }

  if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !m_stroke && !view.mouseOnGizmo) {
    m_stroke = true;
    engine.editing().endCheckpoint(); // the scene before the stroke is the undo step's start; endEditTracking closes it
    engine.editing().beginCheckpoint();
    dab(engine, systemManager, componentManager, hit->point, erase);
    m_lastDab = hit->point;
  } else if (m_stroke && glm::distance(hit->point, m_lastDab) > std::max(m_options.settings.radius * 0.35f, 0.1f)) {
    dab(engine, systemManager, componentManager, hit->point, erase);
    m_lastDab = hit->point;
  }
}

void ScatterTool::dab(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager,
                      const glm::vec3 &center, bool erase) {
  const scatterBrush::Settings &settings = m_options.settings;
  const glm::vec2 middle(center.x, center.z);
  // The instances near the brush, across the ground, of the active scene's groups; within the brush's radius in
  // height too, so a floor above or below is not touched
  const EntityManager &entities = engine.getEntityManager();
  std::vector<glm::vec2> nearby;
  std::vector<Entity> inside;
  for (const GameEntity &group : engine.findTagged(kScatterTag)) {
    if (entities.sceneOf(group.id()) != entities.activeScene())
      continue;
    for (const GameEntity &child : group.children()) {
      const Transform *transform = child.transform();
      if (!transform || std::abs(transform->position.y - center.y) > settings.radius + 1.0f)
        continue;
      const glm::vec2 at(transform->position.x, transform->position.z);
      const float distance = glm::distance(at, middle);
      if (distance <= settings.radius)
        inside.push_back(child.id());
      if (distance <= settings.radius + settings.spacing)
        nearby.push_back(at);
    }
  }
  if (erase) {
    for (Entity entity : inside)
      if (engine.entity(entity).valid())
        engine.entity(entity).destroy();
    return;
  }
  if (m_options.assets.empty())
    return;
  constexpr int kMostPerDab = 256; // a dense, wide brush fills its circle over several dabs, not in one frame
  const int wanted = std::min(kMostPerDab, scatterBrush::targetCount(settings.radius, settings.density) -
                                               static_cast<int>(inside.size()));
  if (wanted <= 0)
    return;
  const std::vector<glm::vec2> points =
      scatterBrush::samplePoints(middle, settings.radius, wanted, settings.spacing, nearby, m_rng);
  if (points.empty())
    return;
  const Entity parent = group(engine, componentManager);
  if (parent == -1)
    return;

  auto &resourceSystem = systemManager.getSystem<ResourceSystem>();
  const uint32_t shader = resourceSystem.getMaterial(0).getShaderHandle();
  const auto notInstance = [&](Entity entity) { return !underScatterGroup(engine, componentManager, entity); };
  std::uniform_int_distribution<size_t> pickAsset(0, m_options.assets.size() - 1);
  std::uniform_real_distribution<float> turn(0.0f, 360.0f);
  // The ground under each point is looked for from a little above the brush, not from the sky: under a roof or a
  // bridge the instances go on the floor the brush is on
  const float above = settings.radius + 1.0f;
  for (const glm::vec2 &point : points) {
    const auto ground = engine.physics().raycastModels(glm::vec3(point.x, center.y + above, point.y),
                                                       glm::vec3(0, -1, 0), above * 3.0f, notInstance);
    if (!ground || !scatterBrush::slopeAllowed(ground->normal, settings.maxSlope))
      continue;
    const std::string asset = m_options.assets[pickAsset(m_rng)];
    const float scale = scatterBrush::randomScale(settings.scaleMin, settings.scaleMax, m_rng);
    const float yaw = settings.randomYaw ? turn(m_rng) : 0.0f;
    const glm::quat rotation = scatterBrush::instanceRotation(ground->normal, settings.alignToNormal, yaw);

    Entity placed = -1;
    if (AssetBrowser::classify(asset) == AssetBrowser::Kind::Prefab)
      placed = engine.spawn(asset, ground->point).id();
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
    engine.entity(placed).setParent(engine.entity(parent));
  }
}
