// The Terrain window (View > Terrain): the tabs Sculpt and Paint, whose brush changes the ground, and Scatter
// (scatterTool.cpp). Also the Terrain section of Properties. A stroke (from press to release) is one undo step. What
// the brush does to the heights and the paint is in terrainBrush.h.
#include "components/camera.h"
#include "components/hidden.h"
#include "components/terrain.h"
#include "components/transform.h"
#include "foundation/core/config.h"
#include "foundation/core/engine.h"
#include "systems/cameraSystem.h"
#include "systems/editor/assetBrowser.h"
#include "systems/editorUISystem.h"
#include "systems/stateSystem.h"
#include <ImGuizmo.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <glm/gtc/constants.hpp>
#include <imgui/imgui_internal.h>
#include <limits>

using terrainBrush::Tool;

namespace {
void tip(const char *text) {
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("%s", text);
}
} // namespace

void EditorUISystem::showTerrainWindow(TerrainTab tab) {
  m_showTerrain = m_terrainFocus = true;
  if (tab != m_terrainTab) { // another tab, another brush: the one left is put down
    m_terrainTool.tool = Tool::None;
    m_scatter.painting = false;
  }
  m_terrainTab = tab;
  m_terrainTabWanted = tab;
}

// The ground the brush changes: the selected one, or else the first there is
Entity EditorUISystem::terrainTarget(ComponentManager &componentManager) const {
  if (selectedEntity != -1 && componentManager.has<Terrain>(selectedEntity))
    return selectedEntity;
  Entity first = -1;
  componentManager.forEachComponent<Terrain>([&](Entity entity, Terrain &) {
    if (!componentManager.has<Hidden>(entity) && (first == -1 || entity < first))
      first = entity;
  });
  return first;
}

void EditorUISystem::renderTerrainWindow(Engine &engine, ComponentManager &componentManager) {
  // Beside Settings the first time, in a layout kept from before this window too
  if (const ImGuiWindow *settings = ImGui::FindWindowByName("Settings"); settings && settings->DockId)
    ImGui::SetNextWindowDockID(settings->DockId, ImGuiCond_FirstUseEver);
  if (m_terrainFocus)
    ImGui::SetNextWindowFocus();
  m_terrainVisible = ImGui::Begin("Terrain", &m_showTerrain);
  // Until its tab is the one in front: the other panels, shown the first time, come to the front too
  m_terrainFocus = m_terrainFocus && !(m_terrainVisible && !ImGui::IsWindowAppearing());
  if (!m_terrainVisible) {
    ImGui::End();
    return;
  }
  static constexpr struct {
    const char *name;
    TerrainTab tab;
    const char *tip;
  } kTabs[] = {{"Sculpt", TerrainTab::Sculpt, "The shape of the ground"},
               {"Paint", TerrainTab::Paint, "What covers the ground: grass, rock, sand"},
               {"Scatter", TerrainTab::Scatter, "Trees, rocks and other things, over any surface"}};
  TerrainTab shown = m_terrainTab;
  if (ImGui::BeginTabBar("##terrainTabs")) {
    for (const auto &tab : kTabs) {
      const bool open = ImGui::BeginTabItem(
          tab.name, nullptr, m_terrainTabWanted == tab.tab ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None);
      tip(tab.tip);
      if (!open)
        continue;
      shown = tab.tab;
      if (tab.tab == TerrainTab::Scatter) {
        renderScatterTab(engine);
      } else if (const Entity ground = terrainTarget(componentManager); ground == -1) {
        ImGui::TextWrapped("The scene has no terrain. Add Entity > 3D Object > Terrain makes one.");
      } else {
        if (ground != selectedEntity)
          ImGui::TextDisabled("%s", engine.entity(ground).name().c_str());
        renderTerrainTab(engine, componentManager.get<Terrain>(ground), tab.tab);
      }
      ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
  }
  if (m_terrainTabWanted == shown)
    m_terrainTabWanted.reset();
  else if (!m_terrainTabWanted && shown != m_terrainTab) { // likewise, when it is clicked
    m_terrainTool.tool = Tool::None;
    m_scatter.painting = false;
    m_terrainTab = shown;
  }
  ImGui::End();
}

void EditorUISystem::renderTerrainTab(Engine &engine, Terrain &terrain, TerrainTab tab) {
  if (!terrain.data)
    terrain.edit();
  const bool paint = tab == TerrainTab::Paint;
  ImGui::SeparatorText("Brush");
  if (ImGui::RadioButton("Off", m_terrainTool.tool == Tool::None))
    m_terrainTool.tool = Tool::None;
  tip("Clicks in the view select, as usual");
  static constexpr struct {
    const char *name;
    Tool tool;
    const char *tip;
  } kTools[] = {{"Raise", Tool::Raise, "Drag in the view to raise the ground; Shift lowers it"},
                {"Lower", Tool::Lower, "Drag in the view to lower the ground; Shift raises it"},
                {"Smooth", Tool::Smooth, "Drag in the view to even out the ground"},
                {"Flatten", Tool::Flatten, "Drag in the view to bring the ground to the height where the drag began"}};
  if (!paint)
    for (size_t i = 0; i < std::size(kTools); ++i) {
      if (i != 2)
        ImGui::SameLine();
      if (ImGui::RadioButton(kTools[i].name, m_terrainTool.tool == kTools[i].tool))
        m_terrainTool.tool = kTools[i].tool;
      tip(kTools[i].tip);
    }
  ImGui::SliderFloat("Radius##terrain", &m_terrainTool.radius, 0.5f, std::max(terrain.size * 0.25f, 1.0f), "%.1f",
                     ImGuiSliderFlags_Logarithmic);
  ImGui::SliderFloat("Strength##terrain", &m_terrainTool.strength, 0.02f, 1.0f, "%.2f");
  if (engine.isTesting())
    ImGui::TextDisabled("Stop the game to use the brush");
  if (!paint)
    return;

  ImGui::SeparatorText("Layers");
  for (int i = 0; i < Terrain::kLayers; ++i) {
    TerrainLayer &layer = terrain.layers[static_cast<size_t>(i)];
    ImGui::PushID(i);
    if (ImGui::RadioButton("##paint", m_terrainTool.tool == Tool::Paint && m_terrainTool.layer == i)) {
      m_terrainTool.layer = i;
      m_terrainTool.tool = Tool::Paint;
    }
    tip("Drag in the view to paint with this layer");
    ImGui::SameLine();
    ImGui::ColorEdit3("##color", &layer.color.x, ImGuiColorEditFlags_NoInputs);
    ImGui::SameLine();
    const std::string name = layer.texture.empty() ? "Layer " + std::to_string(i + 1)
                                                   : layer.texture.substr(layer.texture.find_last_of('/') + 1);
    if (ImGui::TreeNode("layer", "%s", name.c_str())) {
      const auto image = [&](const char *label, std::string &path) {
        char text[512];
        std::strncpy(text, path.c_str(), sizeof(text) - 1);
        text[sizeof(text) - 1] = '\0';
        ImGui::SetNextItemWidth(ImGui::CalcItemWidth() - ImGui::GetFrameHeight() * 1.5f);
        // When it is done with, not at each key: each image is read when it is named
        ImGui::InputText((std::string("##") + label).c_str(), text, sizeof(text));
        if (ImGui::IsItemDeactivatedAfterEdit())
          path = text;
        if (ImGui::BeginDragDropTarget()) {
          if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload(AssetBrowser::kPayload))
            path = static_cast<const char *>(payload->Data);
          ImGui::EndDragDropTarget();
        }
        char picked[512] = "";
        pickFileButton((std::string("terrain_") + label + std::to_string(i)).c_str(), picked, sizeof(picked), m_window);
        if (picked[0]) {
          engine.endCheckpoint();
          engine.beginCheckpoint();
          path = EngineConfig::relativePath(picked);
        }
        ImGui::SameLine();
        ImGui::TextUnformatted(label);
      };
      image("Texture", layer.texture);
      image("Normal map", layer.normalMap);
      ImGui::DragFloat("Tile", &layer.tile, 0.05f, 0.1f, 500.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
      tip("World units the texture covers before it repeats");
      ImGui::SliderFloat("Roughness", &layer.roughness, 0.05f, 1.0f, "%.2f");
      ImGui::TreePop();
    }
    ImGui::PopID();
  }
}

void EditorUISystem::drawTerrain(Engine &engine, Entity, Terrain &terrain, SDL_Window *window) {
  if (!terrain.data)
    terrain.edit();
  if (ImGui::Button("Sculpt"))
    showTerrainWindow(TerrainTab::Sculpt);
  ImGui::SameLine();
  if (ImGui::Button("Paint"))
    showTerrainWindow(TerrainTab::Paint);
  ImGui::SameLine();
  if (ImGui::Button("Scatter"))
    showTerrainWindow(TerrainTab::Scatter);

  ImGui::SeparatorText("Ground");
  ImGui::DragFloat("Size##terrain", &terrain.size, 1.0f, 8.0f, 16384.0f, "%.0f", ImGuiSliderFlags_AlwaysClamp);
  tip("World units along each side");
  ImGui::DragFloat("Height##terrain", &terrain.height, 0.5f, 1.0f, 4096.0f, "%.0f", ImGuiSliderFlags_AlwaysClamp);
  tip("From the lowest the ground can go to the highest. Changing it stretches the hills there are.");
  if (ImGui::BeginCombo("Detail##terrain", std::to_string(terrain.data->samples - 1).c_str())) {
    for (int quads : {64, 128, 256, 512, 1024})
      if (ImGui::Selectable(std::to_string(quads).c_str(), terrain.data->samples == quads + 1) &&
          terrain.data->samples != quads + 1) {
        engine.beginCheckpoint();
        terrain.edit().resample(quads + 1);
      }
    ImGui::EndCombo();
  }
  ImGui::SetItemTooltip("Squares along each side. They are %.2f units wide now. Less detail loses what does not fit.",
                        terrain.spacing());
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted("Import heightmap");
  tip("A black and white picture (PNG, best with 16 bits) or a .r16/.raw file: black is the lowest, white the highest");
  char picked[1024] = "";
  static const SDL_DialogFileFilter filters[] = {{"Heightmaps", "png;r16;raw;jpg;tga"}};
  pickFileButton("terrain_heightmap", picked, sizeof(picked), window, filters, 1);
  if (picked[0]) {
    engine.endCheckpoint();
    engine.beginCheckpoint();
    terrain.edit().importHeightmap(picked);
  }
}

void EditorUISystem::drawBrushCircle(SystemManager &systemManager, ComponentManager &componentManager,
                                     const std::function<glm::vec3(float)> &at, unsigned color) const {
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  const Camera *camera = cameraEntity != -1 ? componentManager.tryGet<Camera>(cameraEntity) : nullptr;
  if (!camera)
    return;
  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
  constexpr int kSegments = 64;
  for (int i = 0; i < kSegments; ++i) {
    const glm::vec4 from = toClip * glm::vec4(at(glm::two_pi<float>() * i / kSegments), 1.0f);
    const glm::vec4 to = toClip * glm::vec4(at(glm::two_pi<float>() * (i + 1) / kSegments), 1.0f);
    if (from.w > 0.01f && to.w > 0.01f)
      ImGui::GetBackgroundDrawList()->AddLine(fromClip(from), fromClip(to), color, 2.0f);
  }
}

void EditorUISystem::endTerrainStroke() {
  if (const auto data = m_terrainData.lock())
    data->busy = false; // the physics takes it from here
  m_terrainStroke = m_terrainActive = false;
  m_terrainData.reset();
}

void EditorUISystem::updateTerrainBrush(Engine &engine, SystemManager &systemManager,
                                        ComponentManager &componentManager) {
  const ImGuiIO &io = ImGui::GetIO();
  if (!m_showTerrain) { // a closed window has no brush out
    m_terrainTool.tool = Tool::None;
    m_scatter.painting = false;
  }
  const Entity target =
      m_terrainTool.tool != Tool::None ? (m_terrainStroke ? m_terrainStrokeOn : terrainTarget(componentManager)) : -1;
  Terrain *ground = target != -1 ? componentManager.tryGet<Terrain>(target) : nullptr;
  const Transform *transform = ground ? componentManager.tryGet<Transform>(target) : nullptr;
  if (!ground)
    m_terrainTool.tool = Tool::None; // so one made later is not changed by a click meant for something else
  m_terrainActive = ground && transform && !componentManager.has<Hidden>(target) && m_terrainTool.tool != Tool::None &&
                    m_terrainVisible && m_viewForEditor && !m_altPicking && !engine.isTesting() &&
                    !m_scatter.painting && !systemManager.getSystem<StateSystem>().isToggled(Toggle::CursorLock);
  if (!m_terrainActive) {
    endTerrainStroke();
    return;
  }
  if (m_terrainStroke && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
    endTerrainStroke();
    m_terrainActive = true;
  }
  if (mouseOnPanels() || !ground->data || !(ground->size > 0.0f) || io.MousePos.x < m_viewRect.x ||
      io.MousePos.y < m_viewRect.y || io.MousePos.x >= m_viewRect.x + m_viewRect.z ||
      io.MousePos.y >= m_viewRect.y + m_viewRect.w)
    return;
  const auto ray = engine.screenRay(viewMouse());
  const auto hit = ray ? terrain::raycast(*ground, transform->position, ray->origin, ray->direction,
                                          std::numeric_limits<float>::max())
                       : std::nullopt;
  if (!hit)
    return;

  Tool tool = m_terrainTool.tool;
  if (io.KeyShift && (tool == Tool::Raise || tool == Tool::Lower))
    tool = tool == Tool::Raise ? Tool::Lower : Tool::Raise;
  const ImU32 color = tool == Tool::Paint   ? ImGui::ColorConvertFloat4ToU32(ImVec4(1.0f, 0.85f, 0.3f, 0.9f))
                      : tool == Tool::Lower ? IM_COL32(255, 90, 80, 230)
                                            : IM_COL32(110, 230, 120, 230);
  const float radius = m_terrainTool.radius;
  drawBrushCircle(
      systemManager, componentManager,
      [&](float angle) {
        glm::vec3 point = hit->point + radius * glm::vec3(std::cos(angle), 0.0f, std::sin(angle));
        point.y = terrain::heightAt(*ground, transform->position, point.x, point.z).value_or(hit->point.y);
        return point;
      },
      color);

  const bool onGizmo =
      (m_gizmoShown && (ImGuizmo::IsOver() || ImGuizmo::IsUsing())) || m_resizeHovered || m_resize.axis >= 0;
  const float unitsPerHeight = 65535.0f / std::max(ground->height, 0.01f);
  if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !onGizmo) {
    engine.endCheckpoint(); // the ground before the stroke is the undo step's start; endEditTracking closes it
    engine.beginCheckpoint();
    m_terrainStroke = true;
    m_terrainStrokeOn = target;
    m_terrainTarget = (hit->point.y - transform->position.y) * unitsPerHeight + TerrainData::kFlat;
  }
  if (!m_terrainStroke || !ImGui::IsMouseDown(ImGuiMouseButton_Left))
    return;

  const float seconds = std::min(io.DeltaTime, 0.1f);
  terrainBrush::Dab dab;
  dab.tool = tool;
  dab.radius = radius / ground->spacing();
  dab.center =
      (glm::vec2(hit->point.x - transform->position.x, hit->point.z - transform->position.z) / ground->size + 0.5f) *
      static_cast<float>(ground->data->samples - 1);
  // A wide brush makes hills as steep as a small one does
  dab.amount = tool == Tool::Raise || tool == Tool::Lower
                   ? m_terrainTool.strength * std::clamp(radius, 2.0f, 60.0f) * seconds * unitsPerHeight
                   : 1.0f - std::exp(-m_terrainTool.strength * 12.0f * seconds);
  dab.target = m_terrainTarget;
  dab.layer = m_terrainTool.layer;
  terrainBrush::apply(ground->edit(), dab);
  ground->data->busy = true;
  m_terrainData = ground->data;
}
