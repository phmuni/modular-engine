// The game API for UI over RmlUi: see gameUI.h.

#include "engine/gameUI.h"

#include "engine/engine.h"
#include "foundation/logger.h"
#include "systems/ui/gameUISystem.h"
#include <RmlUi/Core.h>
#include <cstdio>
#include <map>
#include <unordered_map>
#include <vector>

namespace {
class ClickListener final : public Rml::EventListener {
public:
  ClickListener(std::function<void()> handler, int owner, int &dispatching)
      : m_handler(std::move(handler)), m_owner(owner), m_dispatching(dispatching) {}
  void ProcessEvent(Rml::Event &) override {
    ++m_dispatching;
    m_handler();
    --m_dispatching;
  }
  // The element went away (its document closed) or the listener was removed from it
  void OnDetach(Rml::Element *) override { m_element = nullptr; }

  int owner() const { return m_owner; }
  Rml::Element *element() const { return m_element; }
  void attach(Rml::Element *element) {
    m_element = element;
    element->AddEventListener(Rml::EventId::Click, this);
  }
  void detach() {
    if (m_element)
      m_element->RemoveEventListener(Rml::EventId::Click, this);
    m_element = nullptr;
  }

private:
  std::function<void()> m_handler;
  int m_owner;
  int &m_dispatching;
  Rml::Element *m_element = nullptr;
};
} // namespace

struct GameUI::Impl {
  Engine &engine;
  std::unordered_map<std::string, Rml::ElementDocument *> documents; // by path as written
  std::map<std::string, std::shared_ptr<UiModel>> models;
  std::vector<std::unique_ptr<ClickListener>> listeners;
  // Listeners taken off their element, kept until no click handler is running (a handler may drop itself)
  std::vector<std::unique_ptr<ClickListener>> retired;
  int dispatching = 0;
  // Models removed while one of their event handlers ran: RmlUi's model goes once no handler runs (see flush)
  std::vector<std::pair<std::string, std::shared_ptr<UiModel>>> removedModels;

  template <typename T> T &system() const { return engine.getSystemManager().getSystem<T>(); }

  void flushRemovedModels() {
    if (UiModel::dispatching() || removedModels.empty())
      return;
    if (Rml::Context *context = engine.uiContext())
      for (const auto &[name, model] : removedModels)
        context->RemoveDataModel(name);
    removedModels.clear();
  }

  // Click handlers of elements that are gone are not kept forever
  void sweepListeners() {
    for (auto it = listeners.begin(); it != listeners.end();)
      if (!(*it)->element()) {
        retired.push_back(std::move(*it));
        it = listeners.erase(it);
      } else {
        ++it;
      }
    if (dispatching == 0)
      retired.clear();
  }

  explicit Impl(Engine &e) : engine(e) {}

  // The first element of a shown document that matches the selector
  Rml::Element *findShown(const std::string &selector) {
    Rml::Context *context = engine.uiContext();
    if (!context)
      return nullptr;
    for (int i = 0; i < context->GetNumDocuments(); ++i) {
      Rml::ElementList matches;
      context->GetDocument(i)->QuerySelectorAll(matches, selector);
      for (Rml::Element *element : matches)
        if (element->IsVisible(true))
          return element;
    }
    return nullptr;
  }

  Rml::Element *find(const std::string &id) {
    Rml::Context *context = engine.uiContext();
    if (!context)
      return nullptr;
    for (int i = 0; i < context->GetNumDocuments(); ++i)
      if (Rml::Element *element = context->GetDocument(i)->GetElementById(id))
        return element;
    return nullptr;
  }
};

GameUI::GameUI(Engine &engine) : m_impl(std::make_unique<Impl>(engine)) {}
GameUI::~GameUI() = default;

bool GameUI::load(const std::string &path) {
  auto it = m_impl->documents.find(path);
  if (it != m_impl->documents.end()) {
    it->second->Show();
    return true;
  }
  Rml::Context *context = m_impl->engine.uiContext();
  Rml::ElementDocument *document = m_impl->system<GameUISystem>().loadDocument(path);
  if (document)
    m_impl->documents[path] = document;
  if (document && context) {
    // RmlUi binds a document to its model while it loads, so a model made afterwards is of no use to it
    Rml::ElementList users;
    document->QuerySelectorAll(users, "[data-model]");
    if (document->HasAttribute("data-model"))
      users.push_back(document);
    for (Rml::Element *user : users) {
      const std::string name = user->GetAttribute<Rml::String>("data-model", "");
      if (!name.empty() && !context->GetDataModels().count(name))
        LOG_W("[GameUI] %s uses the data model \"%s\", which does not exist: make it with ui.model(\"%s\", {...}) "
              "before loading the document (then unload and load it again)",
              path.c_str(), name.c_str(), name.c_str());
    }
  }
  return document != nullptr;
}

std::shared_ptr<UiModel> GameUI::model(const std::string &name, const ModelValue &initial, UiModel::Events events) {
  Rml::Context *context = m_impl->engine.uiContext();
  if (!context) {
    LOG_W("[GameUI] model %s: there is no UI to bind to", name.c_str());
    return nullptr;
  }
  if (initial.kind != ModelValue::Kind::Record) {
    LOG_W("[GameUI] model %s: the initial values are a record of named values", name.c_str());
    return nullptr;
  }
  auto found = m_impl->models.find(name);
  if (found != m_impl->models.end()) {
    found->second->build(initial, std::move(events));
    return found->second;
  }
  m_impl->flushRemovedModels(); // a model of that name removed just before (outside a handler) is gone
  for (const auto &removed : m_impl->removedModels)
    if (removed.first == name) {
      LOG_W("[GameUI] model %s: removed inside one of its own event handlers, it is still in use until the handler "
            "returns; make it again on a later frame (or change it with ui.model instead of removing it)",
            name.c_str());
      return nullptr;
    }
  if (context->GetDataModels().count(name)) { // not GetDataModel: that logs an error for a name that is free
    LOG_W("[GameUI] model %s: a menu or the engine already has a data model of that name", name.c_str());
    return nullptr;
  }
  std::shared_ptr<UiModel> model(new UiModel(*context, name));
  if (!model->build(initial, std::move(events))) {
    LOG_W("[GameUI] model %s: RmlUi could not make it (is the name valid?)", name.c_str());
    return nullptr;
  }
  m_impl->models[name] = model;
  return model;
}

std::shared_ptr<UiModel> GameUI::findModel(const std::string &name) const {
  auto found = m_impl->models.find(name);
  return found == m_impl->models.end() ? nullptr : found->second;
}

bool GameUI::removeModel(const std::string &name) {
  auto found = m_impl->models.find(name);
  if (found == m_impl->models.end())
    return false;
  found->second->retire();
  // Inside one of its own event handlers (a "close" button that removes the model): RmlUi is still dispatching that
  // model's event, so its model goes once the handler is done (kept alive until then)
  m_impl->removedModels.emplace_back(name, found->second);
  m_impl->models.erase(found);
  m_impl->flushRemovedModels();
  return true;
}

void GameUI::update() { m_impl->flushRemovedModels(); }

bool GameUI::isLoaded(const std::string &path) const { return m_impl->documents.count(path) > 0; }

bool GameUI::unload(const std::string &path) {
  auto it = m_impl->documents.find(path);
  if (it == m_impl->documents.end())
    return false;
  it->second->Close(); // RmlUi releases it at its next update
  m_impl->documents.erase(it);
  return true;
}

void GameUI::text(const std::string &id, const std::string &value) {
  if (Rml::Element *element = m_impl->find(id))
    element->SetInnerRML(value);
}

void GameUI::text(const std::string &id, int value) { text(id, std::to_string(value)); }

void GameUI::text(const std::string &id, double value) {
  char buffer[32];
  std::snprintf(buffer, sizeof(buffer), "%.14g", value);
  text(id, std::string(buffer));
}

void GameUI::show(const std::string &id, bool visible) {
  if (Rml::Element *element = m_impl->find(id)) {
    if (visible)
      element->RemoveProperty("display");
    else
      element->SetProperty("display", "none");
  }
}

void GameUI::setClass(const std::string &id, const std::string &name, bool on) {
  if (Rml::Element *element = m_impl->find(id))
    element->SetClass(name, on);
}

void GameUI::style(const std::string &id, const std::string &property, const std::string &value) {
  if (Rml::Element *element = m_impl->find(id)) {
    if (value.empty())
      element->RemoveProperty(property);
    else
      element->SetProperty(property, value);
  }
}

void GameUI::attribute(const std::string &id, const std::string &name, const std::string &value) {
  if (Rml::Element *element = m_impl->find(id))
    element->SetAttribute(name, value);
}

bool GameUI::onClick(const std::string &id, std::function<void()> handler, int owner) {
  Rml::Element *element = m_impl->find(id);
  if (!element)
    return false;
  m_impl->sweepListeners();
  m_impl->listeners.push_back(std::make_unique<ClickListener>(std::move(handler), owner, m_impl->dispatching));
  m_impl->listeners.back()->attach(element);
  return true;
}

void GameUI::dropClicks(int owner) {
  if (owner == -1)
    return;
  for (auto it = m_impl->listeners.begin(); it != m_impl->listeners.end();) {
    if ((*it)->owner() == owner) {
      (*it)->detach();
      m_impl->retired.push_back(std::move(*it));
      it = m_impl->listeners.erase(it);
    } else {
      ++it;
    }
  }
  m_impl->sweepListeners();
}

bool GameUI::click(const std::string &selector) {
  Rml::Element *element = m_impl->findShown(selector);
  if (!element)
    return false;
  element->Click();
  return true;
}

bool GameUI::isVisible(const std::string &selector) { return m_impl->findShown(selector) != nullptr; }

bool GameUI::loadFont(const std::string &path, bool fallback) {
  return m_impl->system<GameUISystem>().loadFont(path, fallback);
}

Menu &GameUI::pauseMenu() { return m_impl->system<MenuSystem>().pause(); }
Menu &GameUI::pauseMenu(bool enabled) {
  m_impl->system<MenuSystem>().pauseMenu().setEnabled(enabled);
  return pauseMenu();
}
Menu &GameUI::pauseMenu(const PauseMenuOptions &options) {
  m_impl->system<MenuSystem>().pauseMenu().configure(options);
  return pauseMenu();
}

Menu &GameUI::menu(const std::string &path, const MenuOptions &options) {
  Menu &menu = m_impl->system<MenuSystem>().menu(path, options);
  menu.open();
  return menu;
}
void GameUI::onMenuOpened(std::function<void(const std::string &)> callback) {
  m_impl->system<MenuSystem>().onOpened(std::move(callback));
}
void GameUI::onMenuClosed(std::function<void(const std::string &)> callback) {
  m_impl->system<MenuSystem>().onClosed(std::move(callback));
}
void GameUI::onMenuAction(std::function<void(const std::string &, const std::string &)> callback) {
  m_impl->system<MenuSystem>().onAction(std::move(callback));
}

void GameUI::loadingScreen(const LoadingScreenOptions &options) { m_impl->system<LoadingScreen>().configure(options); }
void GameUI::loadingScreen(bool enabled) {
  if (enabled)
    m_impl->system<LoadingScreen>().configure({});
  else
    m_impl->system<LoadingScreen>().disable();
}
