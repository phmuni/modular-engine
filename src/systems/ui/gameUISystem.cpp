// Game UI system implementation, on RmlUi's own SDL platform and the engine's renderer for it (uiRenderer.h).

#include "systems/ui/gameUISystem.h"

#include "foundation/config.h"
#include "foundation/developerTools.h"
#include "foundation/logger.h"
#include "rendering/renderer.h"
#include "systems/ui/uiFiles.h"
#include "systems/ui/uiPreview.h"
#include "systems/ui/uiRenderer.h"
#include "systems/ui/uiSource.h"
#include <RmlUi/Core.h>
#include <RmlUi/Debugger.h>
#include <RmlUi_Platform_SDL.h>
#include <algorithm>
#include <filesystem>
#include <optional>
#include <vector>

namespace {
constexpr Uint64 kLookEvery = 500; // milliseconds between two looks at the files of the documents

bool isMouseEvent(Uint32 type) {
  return type == SDL_EVENT_MOUSE_MOTION || type == SDL_EVENT_MOUSE_BUTTON_DOWN || type == SDL_EVENT_MOUSE_BUTTON_UP ||
         type == SDL_EVENT_MOUSE_WHEEL;
}

bool isKeyEvent(Uint32 type) {
  return type == SDL_EVENT_KEY_DOWN || type == SDL_EVENT_KEY_UP || type == SDL_EVENT_TEXT_INPUT;
}

// When a file was written; 0 if it is not there
long long writtenAt(const std::string &path) {
  std::error_code error;
  const auto time = std::filesystem::last_write_time(std::filesystem::u8path(path), error);
  return error ? 0 : static_cast<long long>(time.time_since_epoch().count());
}

// A document of the game and the files it is made of, to read again when one of them is saved
struct Watched {
  Rml::ObserverPtr<Rml::Element> document;
  std::string path;
  long long time = 0;
  uiSource::Document source;
  std::vector<std::pair<std::string, long long>> sheets;

  void findSheets() {
    sheets.clear();
    const std::filesystem::path folder = std::filesystem::u8path(path).parent_path();
    for (const uiSource::Element &element : source.elements())
      if (element.tag == "link" && !element.attribute("href").empty()) {
        const std::string sheet = (folder / std::filesystem::u8path(element.attribute("href"))).u8string();
        sheets.emplace_back(sheet, writtenAt(sheet));
      }
  }
};
} // namespace

struct GameUISystem::Impl {
  SDL_Window *window = nullptr;
  UiFiles files;
  std::unique_ptr<UiLog> system;
  std::unique_ptr<UiRenderer> renderer;
  std::unique_ptr<UiPreview> preview;
  std::vector<Watched> watched;
  Uint64 lookedAt = 0;
  std::function<void(Rml::ElementDocument &)> reloaded;
  Rml::Context *context = nullptr;
  bool debuggerVisible = false;
  ViewRect view;

  void watch(Rml::ElementDocument &document, const std::string &path) {
    Watched one;
    one.document = document.GetObserverPtr();
    one.path = path;
    one.time = writtenAt(path);
    Rml::String text;
    files.LoadFile(path, text);
    one.source = uiSource::Document(std::move(text));
    one.findSheets();
    watched.push_back(std::move(one));
  }

  // The documents whose files were saved since they were read, as they are now. A document stays the one it was, so
  // who has it (a menu, open or not) goes on with it: what is in it is read again, or its style alone.
  void reloadSaved() {
    watched.erase(std::remove_if(watched.begin(), watched.end(), [](const Watched &one) { return !one.document; }),
                  watched.end());
    for (Watched &one : watched) {
      bool style = false;
      for (auto &[sheet, time] : one.sheets)
        if (const long long now = writtenAt(sheet); now != 0 && now != time) {
          time = now;
          style = true;
        }
      const long long now = writtenAt(one.path);
      const bool saved = now != 0 && now != one.time;
      if (!saved && !style)
        continue;
      auto &document = static_cast<Rml::ElementDocument &>(*one.document.get());
      if (saved) {
        one.time = now;
        Rml::String text;
        files.LoadFile(one.path, text);
        uiSource::Document source(std::move(text));
        if (!source.error().empty() || source.first("body") < 0) {
          LOG_W("[GameUI] %s was saved, but cannot be read (%s): it stays as it was", one.path.c_str(),
                source.error().empty() ? "it has no <body>" : source.error().c_str());
          continue;
        }
        replaceBody(document, one.source, source);
        one.source = std::move(source);
        one.findSheets();
      }
      document.ReloadStyleSheet();
      LOG_I("[GameUI] %s was saved: read again", one.path.c_str());
      if (saved && reloaded)
        reloaded(document);
    }
  }

  static void replaceBody(Rml::ElementDocument &document, const uiSource::Document &before,
                          const uiSource::Document &now) {
    const uiSource::Element &body = now[now.first("body")];
    if (body.find("template")) { // what is around the body is made from another file, only as the document is loaded
      LOG_W("[GameUI] %s uses a template: load it again to see what changed in its body",
            document.GetSourceURL().c_str());
      return;
    }
    if (const int old = before.first("body"); old >= 0) {
      const uiSource::Element &was = before[old];
      if (body.inner.in(now.text()) == was.inner.in(before.text()) &&
          body.open.in(now.text()) == was.open.in(before.text()))
        return; // the head alone changed: the elements stay, with all the game did to them
      for (const uiSource::Attribute &attribute : was.attributes)
        if (!body.find(attribute.name) && attribute.name != "data-model")
          document.RemoveAttribute(attribute.name);
    }
    for (const uiSource::Attribute &attribute : body.attributes)
      if (attribute.name != "data-model") // it is bound to the one it had
        document.SetAttribute(attribute.name, attribute.value);
    document.SetInnerRML(body.inner.in(now.text()));
  }
};

GameUISystem::GameUISystem(SDL_Window *window) : m_impl(std::make_unique<Impl>()) {
  auto &impl = *m_impl;
  impl.window = window;
  impl.renderer = std::make_unique<UiRenderer>();
  if (!impl.renderer->isValid()) {
    LOG_E("[GameUI] Could not create the RmlUi renderer; game UI disabled");
    impl.renderer.reset();
    return;
  }
  impl.system = std::make_unique<UiLog>(window);

  Rml::SetSystemInterface(impl.system.get());
  Rml::SetRenderInterface(impl.renderer.get());
  Rml::SetFileInterface(&impl.files);
  Rml::Initialise();

  int width = 0, height = 0;
  SDL_GetWindowSizeInPixels(window, &width, &height);
  impl.context = Rml::CreateContext("game", Rml::Vector2i(width, height));
  if (!impl.context) {
    LOG_E("[GameUI] Could not create the RmlUi context; game UI disabled");
    shutdown();
    return;
  }
  // dp units follow the display's scale: the pixel density on a Retina screen, the content scale where window
  // units are pixels (Windows at 150 %). 1 for the same pictures anywhere (deterministic runs).
  const float displayScale = SDL_GetWindowDisplayScale(window);
  impl.context->SetDensityIndependentPixelRatio(displayScale > 0.0f ? displayScale : SDL_GetWindowPixelDensity(window));
  Rml::Debugger::Initialise(impl.context);
  // The debugger leaves a document of no size, always shown, at the context's corner: with the pointer exactly there
  // it would be what is hovered, and every click would count as the UI's
  if (Rml::ElementDocument *hook = impl.context->GetDocument("rmlui-debug-hook"))
    hook->SetProperty("pointer-events", "none");

  for (const char *font : EngineConfig::UI_FONTS)
    loadFont(font, font == EngineConfig::UI_FONTS[0]);
}

GameUISystem::~GameUISystem() { shutdown(); }

void GameUISystem::shutdown() {
  auto &impl = *m_impl;
  if (!impl.renderer)
    return;
  Rml::Shutdown(); // releases documents, fonts and textures through the renderer
  impl.context = nullptr;
  impl.watched.clear();
  impl.preview.reset();
  impl.renderer.reset();
  impl.system.reset();
}

bool GameUISystem::isAvailable() const { return m_impl->context != nullptr; }

Rml::Context *GameUISystem::getContext() const { return m_impl->context; }

bool GameUISystem::loadFont(const std::string &path, bool fallback) {
  if (!isAvailable())
    return false;
  std::string resolved = EngineConfig::resolveAsset(path);
  if (!Rml::LoadFontFace(resolved, fallback)) {
    LOG_W("[GameUI] Could not load font %s", resolved.c_str());
    return false;
  }
  return true;
}

Rml::ElementDocument *GameUISystem::loadDocument(const std::string &path, bool show) {
  if (!isAvailable())
    return nullptr;
  std::string resolved = EngineConfig::resolveAsset(path);
  Rml::ElementDocument *document = m_impl->context->LoadDocument(resolved);
  if (!document) {
    LOG_W("[GameUI] Could not load document %s", resolved.c_str());
    return nullptr;
  }
  if (show)
    document->Show();
  if (DeveloperTools::enabled()) // the files of a game for players do not change
    m_impl->watch(*document, resolved);
  return document;
}

void GameUISystem::onReloaded(std::function<void(Rml::ElementDocument &)> callback) {
  m_impl->reloaded = std::move(callback);
}

UiPreview *GameUISystem::preview() {
  if (!isAvailable())
    return nullptr;
  if (!m_impl->preview)
    m_impl->preview = std::make_unique<UiPreview>(m_impl->files, *m_impl->system);
  return m_impl->preview.get();
}

bool GameUISystem::processEvent(SDL_Event &event, bool mouseAllowed, bool keysAllowed) {
  auto &impl = *m_impl;
  if (!impl.context)
    return false;
  if (isMouseEvent(event.type) && !mouseAllowed) {
    // Clear the hover state once, so nothing stays highlighted under a locked or captured cursor
    if (event.type == SDL_EVENT_MOUSE_MOTION)
      impl.context->ProcessMouseLeave();
    return false;
  }
  if (isKeyEvent(event.type) && !keysAllowed)
    return false;
  // Resizes are applied by the handler (SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED); returns false when the UI used the event
  if (impl.view.active && event.type == SDL_EVENT_MOUSE_MOTION) {
    // The panel's corner is the UI's origin (the event is in window units, the view in pixels)
    SDL_Event moved = event;
    const float density = std::max(SDL_GetWindowPixelDensity(impl.window), 1.0f);
    moved.motion.x -= static_cast<float>(impl.view.x) / density;
    moved.motion.y -= static_cast<float>(impl.view.y) / density;
    return !RmlSDL::InputEventHandler(impl.context, impl.window, moved);
  }
  return !RmlSDL::InputEventHandler(impl.context, impl.window, event);
}

void GameUISystem::update(bool showDebugger, float seconds) {
  auto &impl = *m_impl;
  if (!impl.context)
    return;
  impl.system->clock += seconds;
  if (showDebugger != impl.debuggerVisible) {
    impl.debuggerVisible = showDebugger;
    Rml::Debugger::SetVisible(showDebugger);
  }
  if (const Uint64 now = SDL_GetTicks(); !impl.watched.empty() && now - impl.lookedAt >= kLookEvery) {
    impl.lookedAt = now;
    impl.reloadSaved();
  }
  impl.context->Update();
}

void GameUISystem::setView(const ViewRect &view) {
  auto &impl = *m_impl;
  impl.view = view;
  if (!impl.context)
    return;
  int width = view.width, height = view.height;
  if (!view.active)
    SDL_GetWindowSizeInPixels(impl.window, &width, &height);
  if (impl.context->GetDimensions() != Rml::Vector2i(width, height))
    impl.context->SetDimensions(Rml::Vector2i(width, height));
}

void GameUISystem::render(Renderer &renderer) {
  auto &impl = *m_impl;
  if (!impl.context)
    return;
  const ViewRect view = renderer.viewRect();
  if (impl.context->GetDimensions() != Rml::Vector2i(view.width, view.height))
    impl.context->SetDimensions(Rml::Vector2i(view.width, view.height));
  impl.renderer->begin(renderer);
  impl.context->Render();
  impl.renderer->end();
}
