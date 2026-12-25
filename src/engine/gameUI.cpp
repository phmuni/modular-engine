// The game API for UI over RmlUi: see gameUI.h.

#include "engine/gameUI.h"

#include "engine/engine.h"
#include "foundation/developerTools.h"
#include "foundation/logger.h"
#include "systems/ui/gameUISystem.h"
#include <RmlUi/Core.h>
#include <algorithm>
#include <cstdio>
#include <map>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace {
class ClickListener final : public Rml::EventListener {
public:
  ClickListener(std::string id, std::function<void()> handler, int owner, int &dispatching)
      : m_id(std::move(id)), m_handler(std::move(handler)), m_owner(owner), m_dispatching(dispatching) {}
  void ProcessEvent(Rml::Event &) override {
    ++m_dispatching;
    m_handler();
    --m_dispatching;
  }
  // The element went away (its document closed) or the listener was removed from it
  void OnDetach(Rml::Element *) override { m_element = nullptr; }

  int owner() const { return m_owner; }
  Rml::Element *element() const { return m_element; }
  const std::string &id() const { return m_id; }
  // Whether it was on an element of this document
  bool isOf(const Rml::ElementDocument &document) const { return m_document.get() == &document; }
  void attach(Rml::Element *element) {
    m_element = element;
    m_document = element->GetOwnerDocument()->GetObserverPtr();
    element->AddEventListener(Rml::EventId::Click, this);
  }
  void detach() {
    if (m_element)
      m_element->RemoveEventListener(Rml::EventId::Click, this);
    m_element = nullptr;
  }

private:
  std::string m_id;
  std::function<void()> m_handler;
  int m_owner;
  int &m_dispatching;
  Rml::Element *m_element = nullptr;
  Rml::ObserverPtr<Rml::Element> m_document;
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

  // What the game did to the elements of a document, to do again on new ones when its file is saved while it runs
  enum class Did { Text, Shown, Class, Style, Attribute };
  struct Doings {
    Rml::ObserverPtr<Rml::Element> document;
    std::map<std::tuple<Did, std::string, std::string>, std::string> last; // by id and name
  };
  std::vector<Doings> doings;

  // An element by its id, for something that is kept
  Rml::Element *change(Did did, const std::string &id, const std::string &name, const std::string &value) {
    Rml::Element *element = find(id);
    if (!element || !DeveloperTools::enabled())
      return element;
    const Rml::ElementDocument *document = element->GetOwnerDocument();
    auto of = std::find_if(doings.begin(), doings.end(),
                           [document](const Doings &one) { return one.document.get() == document; });
    if (of == doings.end()) {
      doings.erase(std::remove_if(doings.begin(), doings.end(), [](const Doings &one) { return !one.document; }),
                   doings.end());
      doings.push_back({element->GetOwnerDocument()->GetObserverPtr(), {}});
      of = doings.end() - 1;
    }
    of->last[{did, id, name}] = value;
    return element;
  }

  static void apply(Rml::Element &element, Did did, const std::string &name, const std::string &value) {
    switch (did) {
    case Did::Text:
      element.SetInnerRML(value);
      break;
    case Did::Shown:
      if (value.empty())
        element.SetProperty("display", "none");
      else
        element.RemoveProperty("display");
      break;
    case Did::Class:
      element.SetClass(name, !value.empty());
      break;
    case Did::Style:
      if (value.empty())
        element.RemoveProperty(name);
      else
        element.SetProperty(name, value);
      break;
    case Did::Attribute:
      element.SetAttribute(name, value);
      break;
    }
  }

  void act(Did did, const std::string &id, const std::string &name, const std::string &value) {
    if (Rml::Element *element = change(did, id, name, value))
      apply(*element, did, name, value);
  }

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

void GameUI::text(const std::string &id, const std::string &value) { m_impl->act(Impl::Did::Text, id, "", value); }

void GameUI::text(const std::string &id, int value) { text(id, std::to_string(value)); }

void GameUI::text(const std::string &id, double value) {
  char buffer[32];
  std::snprintf(buffer, sizeof(buffer), "%.14g", value);
  text(id, std::string(buffer));
}

void GameUI::show(const std::string &id, bool visible) { m_impl->act(Impl::Did::Shown, id, "", visible ? "yes" : ""); }

void GameUI::setClass(const std::string &id, const std::string &name, bool on) {
  m_impl->act(Impl::Did::Class, id, name, on ? "yes" : "");
}

void GameUI::style(const std::string &id, const std::string &property, const std::string &value) {
  m_impl->act(Impl::Did::Style, id, property, value);
}

void GameUI::attribute(const std::string &id, const std::string &name, const std::string &value) {
  m_impl->act(Impl::Did::Attribute, id, name, value);
}

void GameUI::reapply(Rml::ElementDocument &document) {
  for (const Impl::Doings &one : m_impl->doings)
    if (one.document.get() == &document)
      for (const auto &[what, value] : one.last)
        if (Rml::Element *element = document.GetElementById(std::get<1>(what)))
          Impl::apply(*element, std::get<0>(what), std::get<2>(what), value);
  for (const auto &listener : m_impl->listeners)
    if (!listener->element() && listener->isOf(document))
      if (Rml::Element *element = document.GetElementById(listener->id()))
        listener->attach(element);
}

bool GameUI::onClick(const std::string &id, std::function<void()> handler, int owner) {
  Rml::Element *element = m_impl->find(id);
  if (!element)
    return false;
  m_impl->sweepListeners();
  m_impl->listeners.push_back(std::make_unique<ClickListener>(id, std::move(handler), owner, m_impl->dispatching));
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
