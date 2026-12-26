// The Nav Link section of the inspector, its handles over the scene (Edit in viewport: they replace the entity's gizmo,
// each drag one undo step like the gizmo's), and the drawing of links.

#include "editor/editorUISystem.h"

#include "components/camera.h"
#include "components/navLink.h"
#include "components/transform.h"
#include "editor/jointHandles.h"
#include "engine/engine.h"
#include "systems/app/cameraSystem.h"
#include "systems/scene/navigationSystem.h"
#include "systems/scene/transformSystem.h"
#include <glm/gtc/matrix_transform.hpp>
#include <imgui/imgui_internal.h>

bool EditorUISystem::navLinkEditActive(Engine &engine, ComponentManager &componentManager) {
  return m_navLinkEdit && selectedEntity != -1 && !engine.editing().isTesting() &&
         componentManager.has<NavLink>(selectedEntity) && componentManager.has<Transform>(selectedEntity);
}

void EditorUISystem::renderNavLinkGizmo(SystemManager &systemManager, ComponentManager &componentManager) {
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Camera *camera = cameraSystem.viewCamera();
  if (!camera)
    return;
  Transform &transform = componentManager.get<Transform>(selectedEntity);
  NavLink &link = componentManager.get<NavLink>(selectedEntity);
  const glm::vec3 far = glm::vec3(TransformSystem::calculateModelMatrix(transform) * glm::vec4(link.to, 1.0f));
  m_handles.begin(toolView(), cameraSystem.getViewMatrix(*camera), cameraSystem.getProjectionMatrix(*camera));
  m_navLinkFarEnd = m_handles.points({{transform.position, "Start"}, {far, "End"}}, m_navLinkFarEnd ? 1 : 0) == 1;
  glm::mat4 place(jointRotation(TransformSystem::calculateModelMatrix(transform)));
  place[3] = glm::vec4(m_navLinkFarEnd ? far : transform.position, 1.0f);
  const std::optional<glm::vec3> moved = m_handles.move(place);
  if (!moved)
    return;
  // The end that is not dragged stays where it is in the world
  if (!m_navLinkFarEnd)
    transform.position = *moved;
  link.to = jointLocalPoint(TransformSystem::calculateModelMatrix(transform), m_navLinkFarEnd ? *moved : far);
}

void EditorUISystem::drawNavLinks(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager,
                                  Entity only) {
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Camera *camera = cameraSystem.viewCamera();
  if (!camera)
    return;
  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  const auto line = [&](const glm::vec3 &a, const glm::vec3 &b, unsigned color, float thickness) {
    const glm::vec4 from = toClip * glm::vec4(a, 1.0f), to = toClip * glm::vec4(b, 1.0f);
    if (from.w > 0.01f && to.w > 0.01f)
      drawList->AddLine(fromClip(from), fromClip(to), color, thickness);
  };
  const NavigationSystem &navigation = engine.getSystemManager().getSystem<NavigationSystem>();
  componentManager.forEachComponent<NavLink>([&](Entity entity, NavLink &link) {
    const Transform *transform = componentManager.tryGet<Transform>(entity);
    if (!transform || (only != -1 && entity != only))
      return;
    // Grey: off. Red: the map does not have it, an end is not over walkable ground
    const unsigned color = !link.enabled                                                 ? IM_COL32(150, 160, 180, 200)
                           : navigation.isBuilt() && !navigation.isLinkConnected(entity) ? IM_COL32(255, 90, 70, 255)
                                                                                         : IM_COL32(90, 190, 255, 255);
    const glm::vec3 lift(0.0f, 0.05f, 0.0f);
    const glm::vec3 from = transform->position + lift;
    const glm::vec3 to = glm::vec3(TransformSystem::calculateModelMatrix(*transform) * glm::vec4(link.to, 1.0f)) + lift;
    constexpr int kSteps = 16;
    for (const glm::vec3 &end : {from, to}) // the circle the ground is looked for in
      for (int i = 0; i < kSteps; ++i) {
        const auto rim = [&](int at) {
          const float angle = glm::two_pi<float>() * static_cast<float>(at) / kSteps;
          return end + glm::vec3(std::cos(angle), 0.0f, std::sin(angle)) * link.radius;
        };
        line(rim(i), rim(i + 1), color, 1.5f);
      }
    glm::vec3 last = from;
    for (int i = 1; i <= kSteps; ++i) {
      const glm::vec3 next = navLinkPoint(link, from, to, static_cast<float>(i) / kSteps);
      line(last, next, color, 2.5f);
      last = next;
    }
    // Arrow heads where it may be left from the other end
    const auto arrow = [&](const glm::vec3 &tip, const glm::vec3 &back) {
      const glm::vec3 along = tip - back;
      if (glm::length(along) < 1e-4f)
        return;
      const glm::vec3 direction = glm::normalize(along);
      glm::vec3 side = glm::cross(direction, glm::vec3(0.0f, 1.0f, 0.0f));
      side = glm::length(side) > 1e-3f ? glm::normalize(side) : glm::vec3(1.0f, 0.0f, 0.0f);
      line(tip, tip - direction * 0.25f + side * 0.12f, color, 2.5f);
      line(tip, tip - direction * 0.25f - side * 0.12f, color, 2.5f);
    };
    arrow(to, navLinkPoint(link, from, to, 0.95f));
    if (link.bidirectional)
      arrow(from, navLinkPoint(link, from, to, 0.05f));
  });
}

bool EditorUISystem::renderNavLinkSection(Engine &engine, ComponentManager &componentManager) {
  if (!ImGui::CollapsingHeader("Nav Link", ImGuiTreeNodeFlags_DefaultOpen))
    return false;
  if (ImGui::SmallButton("Remove##navlink")) {
    componentManager.removeComponent<NavLink>(selectedEntity);
    return true;
  }
  ImGui::Separator();
  NavLink &link = componentManager.get<NavLink>(selectedEntity);
  ImGui::Checkbox("Enabled##navlink", &link.enabled);
  int type = static_cast<int>(link.type);
  if (ImGui::Combo("Type##navlink", &type, "Jump\0Climb\0Walk\0"))
    link.type = static_cast<NavLinkType>(type);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip(
        "How the engine takes an agent across: over an arc (Jump), up a ladder and over its edge at half its\n"
        "speed (Climb), or in a straight line at its speed (Walk). Its script hears onNavLink(self, link, phase).\n"
        "The player's character goes up a Climb link too: self:climb(ladder).");
  ImGui::DragFloat3("To##navlink", &link.to.x, 0.02f, -100.0f, 100.0f, "%.2f");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("The far end, in this entity's own space. The near end is the entity's position.");
  ImGui::PushID("navLinkHandles");
  if (viewportEditButton(m_navLinkEdit, engine.editing().isTesting(),
                         "Replaces the entity's gizmo with a move handle on each end; the other end stays."))
    editNavLink(!m_navLinkEdit, m_navLinkFarEnd);
  ImGui::PopID();
  if (m_navLinkEdit && !engine.editing().isTesting()) {
    int end = m_navLinkFarEnd ? 1 : 0;
    ImGui::RadioButton("Start##navlinkend", &end, 0);
    ImGui::SameLine();
    ImGui::RadioButton("End##navlinkend", &end, 1);
    m_navLinkFarEnd = end == 1;
    ImGui::PushID("navLinkHandles");
    m_handles.drawSteps(false);
    ImGui::PopID();
  }
  ImGui::Checkbox("Both ways##navlink", &link.bidirectional);
  ImGui::DragFloat("Radius##navlink", &link.radius, 0.01f, 0.05f, 5.0f, "%.2f");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("How far from each end the walkable ground may be");
  if (link.type == NavLinkType::Jump)
    ImGui::DragFloat("Jump height##navlink", &link.jumpHeight, 0.01f, 0.05f, 20.0f, "%.2f");
  if (link.type == NavLinkType::Climb) {
    ImGui::DragFloat("Ledge##navlink", &link.ledge, 0.01f, 0.0f, 20.0f, "%.2f");
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("The last of the way, on the level over the edge at the top: the ladder stands that far from\n"
                        "the higher end. It leans when the two ends are farther apart than that.");
  }
  ImGui::DragFloat("Duration##navlink", &link.duration, 0.01f, 0.0f, 60.0f,
                   link.duration > 0.0f ? "%.2f s" : "automatic");
  ImGui::Checkbox("Manual##navlink", &link.manual);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip(
        "The agent's script moves it across, from onNavLink's \"start\" until it calls self:finishNavLink()");
  const NavigationSystem &navigation = engine.getSystemManager().getSystem<NavigationSystem>();
  if (!navigation.isBuilt())
    ImGui::TextDisabled("No navigation map now (nav.build makes it)");
  else if (link.enabled && !navigation.isLinkConnected(selectedEntity))
    ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.35f, 1.0f), "Not joined: an end has no walkable ground near it");
  return false;
}
