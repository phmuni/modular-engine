// The Terrain window and the Terrain section of Properties. What the brush does to the heights and the paint is in
// terrainBrush.h.
#include "editor/terrainWindow.h"
#include "components/hidden.h"
#include "components/terrain.h"
#include "components/transform.h"
#include "editor/assetBrowser.h"
#include "editor/brushCircle.h"
#include "editor/editorUISystem.h"
#include "editor/editorView.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "systems/app/stateSystem.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <imgui/imgui_internal.h>
#include <limits>

using Brush = terrainBrush::Tool;

namespace {
void tip(const char *text) {
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("%s", text);
}

// The ground the brush changes: the selected one, or else the first there is
Entity terrainTarget(ComponentManager &componentManager, Entity selected) {
  if (selected != -1 && componentManager.has<Terrain>(selected))
    return selected;
  Entity first = -1;
  componentManager.forEachComponent<Terrain>([&](Entity entity, Terrain &) {
    if (!componentManager.has<Hidden>(entity) && (first == -1 || entity < first))
      first = entity;
  });
  return first;
}
} // namespace

void TerrainWindow::toggle() {
  if (m_shown)
    m_shown = false;
  else
    show(m_tab);
}

void TerrainWindow::putBrushesDown() {
  m_tool.tool = Brush::None;
  m_scatter.options().painting = false;
}

void TerrainWindow::show(Tab tab) {
  m_shown = m_focus = true;
  if (tab != m_tab) { // another tab, another brush: the one left is put down
    putBrushesDown();
  }
  m_tab = tab;
  m_tabWanted = tab;
}

void TerrainWindow::draw(Engine &engine, ComponentManager &componentManager, Entity selected, SDL_Window *window) {
  // Beside Settings the first time, in a layout kept from before this window too
  if (const ImGuiWindow *settings = ImGui::FindWindowByName("Settings"); settings && settings->DockId)
    ImGui::SetNextWindowDockID(settings->DockId, ImGuiCond_FirstUseEver);
  if (m_focus)
    ImGui::SetNextWindowFocus();
  m_visible = ImGui::Begin("Terrain", &m_shown);
  // Until its tab is the one in front: the other panels, shown the first time, come to the front too
  m_focus = m_focus && !(m_visible && !ImGui::IsWindowAppearing());
  if (!m_visible) {
    ImGui::End();
    return;
  }
  static constexpr struct {
    const char *name;
    Tab tab;
    const char *tip;
  } kTabs[] = {{"Sculpt", Tab::Sculpt, "The shape of the ground"},
               {"Paint", Tab::Paint, "What covers the ground: grass, rock, sand"},
               {"Scatter", Tab::Scatter, "Trees, rocks and other things, over any surface"}};
  Tab shown = m_tab;
  if (ImGui::BeginTabBar("##terrainTabs")) {
    for (const auto &tab : kTabs) {
      const bool open = ImGui::BeginTabItem(
          tab.name, nullptr, m_tabWanted == tab.tab ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None);
      tip(tab.tip);
      if (!open)
        continue;
      shown = tab.tab;
      if (tab.tab == Tab::Scatter) {
        m_scatter.drawTab(engine);
      } else if (const Entity ground = terrainTarget(componentManager, selected); ground == -1) {
        ImGui::TextWrapped("The scene has no terrain. Add Entity > 3D Object > Terrain makes one.");
      } else {
        if (ground != selected)
          ImGui::TextDisabled("%s", engine.entity(ground).name().c_str());
        drawGroundTab(engine, componentManager.get<Terrain>(ground), tab.tab, window);
      }
      ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
  }
  if (m_tabWanted == shown)
    m_tabWanted.reset();
  else if (!m_tabWanted && shown != m_tab) { // likewise, when it is clicked
    putBrushesDown();
    m_tab = shown;
  }
  ImGui::End();
}

void TerrainWindow::drawGroundTab(Engine &engine, Terrain &terrain, Tab tab, SDL_Window *window) {
  if (!terrain.data)
    terrain.edit();
  const bool paint = tab == Tab::Paint;
  ImGui::SeparatorText("Brush");
  if (ImGui::RadioButton("Off", m_tool.tool == Brush::None))
    m_tool.tool = Brush::None;
  tip("Clicks in the view select, as usual");
  static constexpr struct {
    const char *name;
    Brush tool;
    const char *tip;
  } kTools[] = {{"Raise", Brush::Raise, "Drag in the view to raise the ground; Shift lowers it"},
                {"Lower", Brush::Lower, "Drag in the view to lower the ground; Shift raises it"},
                {"Smooth", Brush::Smooth, "Drag in the view to even out the ground"},
                {"Flatten", Brush::Flatten, "Drag in the view to bring the ground to the height where the drag began"}};
  if (!paint)
    for (size_t i = 0; i < std::size(kTools); ++i) {
      if (i != 2)
        ImGui::SameLine();
      if (ImGui::RadioButton(kTools[i].name, m_tool.tool == kTools[i].tool))
        m_tool.tool = kTools[i].tool;
      tip(kTools[i].tip);
    }
  ImGui::SliderFloat("Radius##terrain", &m_tool.radius, 0.5f, std::max(terrain.size * 0.25f, 1.0f), "%.1f",
                     ImGuiSliderFlags_Logarithmic);
  ImGui::SliderFloat("Strength##terrain", &m_tool.strength, 0.02f, 1.0f, "%.2f");
  if (engine.editing().isTesting())
    ImGui::TextDisabled("Stop the game to use the brush");
  if (!paint)
    return;

  ImGui::SeparatorText("Layers");
  for (int i = 0; i < Terrain::kLayers; ++i) {
    TerrainLayer &layer = terrain.layers[static_cast<size_t>(i)];
    ImGui::PushID(i);
    if (ImGui::RadioButton("##paint", m_tool.tool == Brush::Paint && m_tool.layer == i)) {
      m_tool.layer = i;
      m_tool.tool = Brush::Paint;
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
        EditorUISystem::pickFileButton((std::string("terrain_") + label + std::to_string(i)).c_str(), picked,
                                       sizeof(picked), window);
        if (picked[0]) {
          engine.editing().endCheckpoint();
          engine.editing().beginCheckpoint();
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

void TerrainWindow::drawSection(Engine &engine, Terrain &terrain, SDL_Window *window) {
  if (!terrain.data)
    terrain.edit();
  if (ImGui::Button("Sculpt"))
    show(Tab::Sculpt);
  ImGui::SameLine();
  if (ImGui::Button("Paint"))
    show(Tab::Paint);
  ImGui::SameLine();
  if (ImGui::Button("Scatter"))
    show(Tab::Scatter);

  ImGui::SeparatorText("Ground");
  ImGui::DragFloat("Size##terrain", &terrain.size, 1.0f, 8.0f, 16384.0f, "%.0f", ImGuiSliderFlags_AlwaysClamp);
  tip("World units along each side");
  ImGui::DragFloat("Height##terrain", &terrain.height, 0.5f, 1.0f, 4096.0f, "%.0f", ImGuiSliderFlags_AlwaysClamp);
  tip("From the lowest the ground can go to the highest. Changing it stretches the hills there are.");
  if (ImGui::BeginCombo("Detail##terrain", std::to_string(terrain.data->samples - 1).c_str())) {
    for (int quads : {64, 128, 256, 512, 1024})
      if (ImGui::Selectable(std::to_string(quads).c_str(), terrain.data->samples == quads + 1) &&
          terrain.data->samples != quads + 1) {
        engine.editing().beginCheckpoint();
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
  EditorUISystem::pickFileButton("terrain_heightmap", picked, sizeof(picked), window, filters, 1);
  if (picked[0]) {
    engine.editing().endCheckpoint();
    engine.editing().beginCheckpoint();
    terrain.edit().importHeightmap(picked);
  }
}

void TerrainWindow::endStroke() {
  if (const auto data = m_data.lock())
    data->busy = false; // the physics takes it from here
  m_stroke = m_active = false;
  m_data.reset();
}

void TerrainWindow::updateBrushes(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager,
                                  Entity selected, const EditorView &view) {
  if (!m_shown) // a closed window has no brush out
    putBrushesDown();
  updateGroundBrush(engine, systemManager, componentManager, selected, view);
  m_scatter.update(engine, systemManager, componentManager, view, m_shown && m_visible);
}

void TerrainWindow::updateGroundBrush(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager,
                                      Entity selected, const EditorView &view) {
  const ImGuiIO &io = ImGui::GetIO();
  const Entity target =
      m_tool.tool != Brush::None ? (m_stroke ? m_strokeOn : terrainTarget(componentManager, selected)) : -1;
  Terrain *ground = target != -1 ? componentManager.tryGet<Terrain>(target) : nullptr;
  const Transform *transform = ground ? componentManager.tryGet<Transform>(target) : nullptr;
  if (!ground)
    m_tool.tool = Brush::None; // so one made later is not changed by a click meant for something else
  m_active = ground && transform && !componentManager.has<Hidden>(target) && m_tool.tool != Brush::None && m_visible &&
             view.toolsHaveClicks && !engine.editing().isTesting() && !m_scatter.options().painting &&
             !systemManager.getSystem<StateSystem>().isToggled(Toggle::CursorLock);
  if (!m_active) {
    endStroke();
    return;
  }
  if (m_stroke && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
    endStroke();
    m_active = true;
  }
  if (!view.mouseInside() || !ground->data || !(ground->size > 0.0f))
    return;
  const auto ray = engine.screenRay(view.mouse());
  const auto hit = ray ? terrain::raycast(*ground, transform->position, ray->origin, ray->direction,
                                          std::numeric_limits<float>::max())
                       : std::nullopt;
  if (!hit)
    return;

  Brush tool = m_tool.tool;
  if (io.KeyShift && (tool == Brush::Raise || tool == Brush::Lower))
    tool = tool == Brush::Raise ? Brush::Lower : Brush::Raise;
  const ImU32 color = tool == Brush::Paint   ? ImGui::ColorConvertFloat4ToU32(ImVec4(1.0f, 0.85f, 0.3f, 0.9f))
                      : tool == Brush::Lower ? IM_COL32(255, 90, 80, 230)
                                             : IM_COL32(110, 230, 120, 230);
  const float radius = m_tool.radius;
  drawBrushCircle(
      view, viewToClip(systemManager, componentManager),
      [&](float angle) {
        glm::vec3 point = hit->point + radius * glm::vec3(std::cos(angle), 0.0f, std::sin(angle));
        point.y = terrain::heightAt(*ground, transform->position, point.x, point.z).value_or(hit->point.y);
        return point;
      },
      color);

  const float unitsPerHeight = 65535.0f / std::max(ground->height, 0.01f);
  if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !view.mouseOnGizmo) {
    engine.editing()
        .endCheckpoint(); // the ground before the stroke is the undo step's start; endEditTracking closes it
    engine.editing().beginCheckpoint();
    m_stroke = true;
    m_strokeOn = target;
    m_flattenTo = (hit->point.y - transform->position.y) * unitsPerHeight + TerrainData::kFlat;
  }
  if (!m_stroke || !ImGui::IsMouseDown(ImGuiMouseButton_Left))
    return;

  const float seconds = std::min(io.DeltaTime, 0.1f);
  terrainBrush::Dab dab;
  dab.tool = tool;
  dab.radius = radius / ground->spacing();
  dab.center =
      (glm::vec2(hit->point.x - transform->position.x, hit->point.z - transform->position.z) / ground->size + 0.5f) *
      static_cast<float>(ground->data->samples - 1);
  // A wide brush makes hills as steep as a small one does
  dab.amount = tool == Brush::Raise || tool == Brush::Lower
                   ? m_tool.strength * std::clamp(radius, 2.0f, 60.0f) * seconds * unitsPerHeight
                   : 1.0f - std::exp(-m_tool.strength * 12.0f * seconds);
  dab.target = m_flattenTo;
  dab.layer = m_tool.layer;
  terrainBrush::apply(ground->edit(), dab);
  ground->data->busy = true;
  m_data = ground->data;
}
