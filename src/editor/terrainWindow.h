#pragma once
// The editor's Terrain window (View > Terrain): the tabs Sculpt and Paint, whose brush changes the ground, and Scatter
// (editor/scatterTool.h). A stroke (from press to release) is one undo step.

#include "editor/scatterTool.h"
#include "editor/terrainBrush.h"
#include "foundation/ecs/entityManager.h"
#include <SDL3/SDL.h>
#include <memory>
#include <optional>

class ComponentManager;
class Engine;
class SystemManager;
struct EditorView;
struct Terrain;
struct TerrainData;

class TerrainWindow {
public:
  enum class Tab { Sculpt, Paint, Scatter };
  struct Tool {
    terrainBrush::Tool tool = terrainBrush::Tool::None;
    float radius = 10.0f; // world units
    float strength = 0.5f;
    int layer = 1;
  };

  void show(Tab tab);
  void toggle(); // closes it, or shows it at the tab it had
  bool shown() const { return m_shown; }
  Tab tab() const { return m_tab; }
  Tool &tool() { return m_tool; }
  ScatterTool &scatter() { return m_scatter; }
  const ScatterTool &scatter() const { return m_scatter; }

  // `selected` is the primary selection (-1 none): the ground the brush changes, when it is one
  void draw(Engine &engine, ComponentManager &componentManager, Entity selected, SDL_Window *window);
  // The Terrain section of Properties
  void drawSection(Engine &engine, Terrain &terrain, SDL_Window *window);
  // The brushes in the view, once the gizmos of the frame are drawn
  void updateBrushes(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager, Entity selected,
                     const EditorView &view);
  void endStroke();
  bool sculpting() const { return m_active; } // the ground's brush has the view's clicks
  bool brushOut() const { return m_active || m_scatter.active(); }

private:
  void putBrushesDown();
  void drawGroundTab(Engine &engine, Terrain &terrain, Tab tab, SDL_Window *window);
  void updateGroundBrush(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager,
                         Entity selected, const EditorView &view);

  bool m_shown = false;
  bool m_visible = false; // not behind another tab: no brush is out while it is
  bool m_focus = false;   // to the front, the next time it is drawn
  Tab m_tab = Tab::Sculpt;
  std::optional<Tab> m_tabWanted; // to switch to, until it is the one drawn
  ScatterTool m_scatter;

  Tool m_tool;
  bool m_active = false;             // it has the view's clicks this frame
  bool m_stroke = false;             // its button is held
  Entity m_strokeOn = -1;            // the ground of the stroke
  std::weak_ptr<TerrainData> m_data; // what the stroke is changing
  float m_flattenTo = 0.0f;          // Flatten: the height where the stroke began
};
