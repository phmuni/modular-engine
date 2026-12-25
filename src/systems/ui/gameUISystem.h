#pragma once
// Game UI (menus, HUD) with RmlUi: RML/RCSS documents drawn over the scene and under the ImGui debug panels.
//
// Documents live in one Rml::Context the size of the window; build data models on it (getContext()->CreateDataModel)
// before loading the documents that use them. Clicks and key presses the UI handles do not reach the game.

#include "foundation/ecs/systemManager.h"
#include "rendering/viewRect.h"
#include <SDL3/SDL.h>
#include <functional>
#include <memory>
#include <string>

namespace Rml {
class Context;
class ElementDocument;
} // namespace Rml

class Renderer;
class UiPreview;

class GameUISystem : public BaseSystem {
public:
  explicit GameUISystem(SDL_Window *window);
  ~GameUISystem() override;

  bool isAvailable() const;
  Rml::Context *getContext() const;

  // Fonts are found by the family name inside the file; a fallback font fills in glyphs the others lack
  bool loadFont(const std::string &path, bool fallback = false);
  // Relative paths resolve from the executable's folder; links inside the document resolve from the document
  Rml::ElementDocument *loadDocument(const std::string &path, bool show = true);
  // While a game is made (DeveloperTools), a document whose file or style sheet is saved is read again by itself, and
  // stays the same Rml::ElementDocument. This is told when its elements are new ones.
  void onReloaded(std::function<void(Rml::ElementDocument &)> callback);

  // A document on its own, in a texture, for the editor: made when first asked for. Null if there is no UI.
  UiPreview *preview();

  // Feeds an SDL event to the UI. Returns true when the UI handled it, so the game should ignore it.
  // `mouseAllowed`/`keysAllowed` are false while something else owns that input (cursor lock, ImGui).
  bool processEvent(SDL_Event &event, bool mouseAllowed, bool keysAllowed);
  // `seconds` advances the clock RmlUi animates with: the engine's frame time, so fixed-step runs repeat exactly
  void update(bool showDebugger, float seconds);
  // Where the UI is drawn: the whole window, or the editor's Game panel. The context takes that size and the mouse
  // positions are measured from its corner. Set every frame before update/render, so it applies to both.
  void setView(const ViewRect &view);
  // Over what the frame has drawn, in the renderer's view
  void render(Renderer &renderer);
  // Frees RmlUi and what it has on the GPU
  void shutdown();

private:
  struct Impl;
  std::unique_ptr<Impl> m_impl;
};
