#pragma once
// The Scatter tab of the Terrain window: a brush that spreads models and prefabs (trees, rocks) over the surfaces under
// it. With `painting` on, a drag in the view adds instances and Shift+drag removes them; each stroke is one undo step.
// Instances go under an entity named "Scatter" (tag "scatter") of the active scene.

#include "editor/scatterBrush.h"
#include "foundation/ecs/entityManager.h"
#include <glm/glm.hpp>
#include <random>
#include <string>
#include <vector>

class ComponentManager;
class Engine;
class SystemManager;
struct EditorView;

class ScatterTool {
public:
  struct Options {
    bool painting = false;
    std::vector<std::string> assets; // relative to assets/ ("models/rock.glb", "prefabs/tree.json"), picked at random
    scatterBrush::Settings settings;
    // Models and prefabs dropped in the view or made from the Create menu lean with the surface they land on (off:
    // they stand upright on it)
    bool leanPlaced = true;
  };
  Options &options() { return m_options; }
  const Options &options() const { return m_options; }

  void drawTab(Engine &engine);
  // `shown`: its window is up, not behind another tab
  void update(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager, const EditorView &view,
              bool shown);
  bool active() const { return m_active; }

private:
  Entity group(Engine &engine, ComponentManager &componentManager); // the active scene's, made when missing
  void dab(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager, const glm::vec3 &center,
           bool erase);

  Options m_options;
  bool m_active = false;     // the view's clicks paint this frame (Paint on, editing, the editor has the view)
  bool m_stroke = false;     // a stroke (the left button held after a press in the view) is going on
  glm::vec3 m_lastDab{0.0f}; // where the stroke last added or removed
  std::mt19937 m_rng{20261207u};
};
