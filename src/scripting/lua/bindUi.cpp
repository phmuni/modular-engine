// Lua bindings: the ui table (documents, pause menu, menus, loading screen).
// A binding only converts types and calls the C++ game API: see the rule at the top of luaBindings.h.

#include <sol/sol.hpp> // SOL_ALL_SAFETIES_ON comes from the build, the same for every file that includes sol2

#include "scripting/lua/luaBindings.h"

#include "components/animator.h"
#include "components/camera.h"
#include "components/characterController.h"
#include "components/hidden.h"
#include "components/light.h"
#include "components/model.h"
#include "components/name.h"
#include "components/rigidBody.h"
#include "components/script.h"
#include "components/transform.h"
#include "engine/engine.h"
#include "engine/gameEntity.h"
#include "engine/playerSettings.h"
#include "foundation/config.h"
#include "foundation/logger.h"
#include "systems/app/inputSystem.h"
#include "systems/physics/physicsSystem.h"
#include "systems/render/renderSystem.h"
#include "systems/scene/navigationSystem.h"
#include "systems/scene/saveData.h"
#include <RmlUi/Core.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <stdexcept>
#include <tuple>
#include <unordered_map>
#include <variant>
#include <vector>

namespace {
// What a script holds of a data model (ui.model): the model, which may go (the entity that made it was destroyed), and
// where in it. Reading a number gives the number, reading a table gives another reference, so `hud.items[2].name`
// walks the tree and `hud.items[2].name = "x"` writes into it.
struct ModelRef {
  std::weak_ptr<UiModel> model;
  std::string modelName;
  ModelPath path;
};

constexpr int kMaxModelDepth = 16;

std::shared_ptr<UiModel> liveModel(const ModelRef &ref) {
  std::shared_ptr<UiModel> model = ref.model.lock();
  if (!model)
    throw sol::error("the data model \"" + ref.modelName +
                     "\" is gone (the script that made it ended, or ui.removeModel)");
  return model;
}

ModelValue modelValueFromLua(const sol::object &value, int depth = 0) {
  if (depth > kMaxModelDepth)
    throw sol::error("a data model value is nested too deep (a table that contains itself?)");
  switch (value.get_type()) {
  case sol::type::lua_nil:
    return {};
  case sol::type::boolean:
    return ModelValue::ofBool(value.as<bool>());
  case sol::type::number:
    return ModelValue::ofNumber(value.as<double>());
  case sol::type::string:
    return ModelValue::ofString(value.as<std::string>());
  case sol::type::userdata: {
    if (value.is<glm::vec3>()) {
      const glm::vec3 v = value.as<glm::vec3>();
      ModelValue record = ModelValue::record();
      record.keys = {"x", "y", "z"};
      record.items = {ModelValue::ofNumber(v.x), ModelValue::ofNumber(v.y), ModelValue::ofNumber(v.z)};
      return record;
    }
    if (value.is<ModelRef>()) {
      const ModelRef &ref = value.as<ModelRef>();
      if (const ModelValue *found = liveModel(ref)->find(ref.path))
        return *found;
      return {};
    }
    break;
  }
  case sol::type::table: {
    const sol::table table = value.as<sol::table>();
    size_t count = 0;
    bool onlyNumbers = true, onlyNames = true;
    for (const auto &entry : table) {
      ++count;
      const sol::type key = entry.first.get_type();
      onlyNumbers = onlyNumbers && key == sol::type::number;
      onlyNames = onlyNames && key == sol::type::string;
    }
    if (count == 0 || (onlyNumbers && count == table.size())) { // an empty table is an array: the common case
      ModelValue array = ModelValue::array();
      for (size_t i = 1; i <= count; ++i)
        array.items.push_back(modelValueFromLua(table[i], depth + 1));
      return array;
    }
    if (!onlyNames)
      throw sol::error("a table in a data model is an array (1, 2, 3...) or a record (named fields), not a mix");
    std::map<std::string, ModelValue> sorted; // the same order every time, whatever Lua's
    for (const auto &entry : table) {
      if (entry.second.get_type() == sol::type::function)
        throw sol::error("a function is an event, which goes at the top level of ui.model's table");
      sorted[entry.first.as<std::string>()] = modelValueFromLua(entry.second, depth + 1);
    }
    ModelValue record = ModelValue::record();
    for (auto &[key, item] : sorted) {
      record.keys.push_back(key);
      record.items.push_back(std::move(item));
    }
    return record;
  }
  default:
    break;
  }
  throw sol::error("a data model holds numbers, booleans, strings and tables of them");
}

// A copy as plain Lua values (no link to the model)
sol::object modelValueToPlain(sol::state_view lua, const ModelValue &value) {
  switch (value.kind) {
  case ModelValue::Kind::Bool:
    return sol::make_object(lua, value.boolean);
  case ModelValue::Kind::Number:
    // A whole number is an integer in Lua, so "pear" .. 7 reads pear7, as it did in the document
    if (std::floor(value.number) == value.number && std::abs(value.number) < 9e15)
      return sol::make_object(lua, static_cast<long long>(value.number));
    return sol::make_object(lua, value.number);
  case ModelValue::Kind::String:
    return sol::make_object(lua, value.text);
  case ModelValue::Kind::Array: {
    sol::table table = lua.create_table();
    for (const ModelValue &item : value.items)
      table.add(modelValueToPlain(lua, item));
    return table;
  }
  case ModelValue::Kind::Record: {
    sol::table table = lua.create_table();
    for (size_t i = 0; i < value.keys.size(); ++i)
      table[value.keys[i]] = modelValueToPlain(lua, value.items[i]);
    return table;
  }
  case ModelValue::Kind::Nil:
    break;
  }
  return sol::lua_nil;
}

sol::object modelEntry(sol::state_view lua, const ModelRef &ref, const sol::object &key) {
  ModelRef child = ref;
  if (key.get_type() == sol::type::number)
    child.path.push_back(ModelKey::at(key.as<int>()));
  else if (key.get_type() == sol::type::string)
    child.path.push_back(ModelKey::field(key.as<std::string>()));
  else
    return sol::lua_nil;
  const ModelValue *value = liveModel(child)->find(child.path);
  if (!value)
    return sol::lua_nil;
  return value->isContainer() ? sol::make_object(lua, std::move(child)) : modelValueToPlain(lua, *value);
}
} // namespace

void LuaBindings::bindUi() {
  // ui: RmlUi documents, changed by element id
  sol::table ui = lua.create_named_table("ui");
  // What an entity script opens (documents, menus, music, timers, tweens, click handlers) goes when the entity does:
  // see ScriptOwnership
  ui.set_function("load", [this](const std::string &path) { return ownership().loadDocument(path); });
  ui.set_function("unload", [this](const std::string &path) { return ownership().unloadDocument(path); });
  // ui.loadFont("fonts/Pixel.ttf"): documents use it by the family name inside the file; with fallback = true it
  // also supplies glyphs the other fonts lack
  ui.set_function("loadFont", [this](const std::string &path, Optional<bool> fallback) {
    return engine.ui().loadFont(path, fallback.value_or(false));
  });
  // Data binding (see systems/ui/uiModel.h and docs/ui.md): local hud = ui.model("hud", { score = 0, lives = 3,
  // items = {}, buy = function(id) ... end }) makes the model a document names in <body data-model="hud">, so it shows
  // {{ score }}, data-if, data-class-*, data-for="item : items" with {{ item.name }}, and calls the functions of the
  // table from data-event-click="buy(item.id)". The top-level names are the variables (a function is an event). It
  // returns a reference: hud.score = 5 changes the value and the documents update; hud.items[1].name reads into it, and
  // `#`, ipairs and table.insert work on its arrays. Make the model BEFORE ui.load of the documents that use it. A
  // model an entity script makes goes with the entity. ui.snapshot(hud.items) copies it as a plain table.
  lua.new_usertype<ModelRef>(
      "UiModel", sol::no_constructor, sol::meta_function::index,
      [](sol::this_state state, const ModelRef &ref, const sol::object &key) {
        return modelEntry(sol::state_view(state), ref, key);
      },
      sol::meta_function::new_index,
      [](const ModelRef &ref, const sol::object &key, const sol::object &value) {
        ModelPath path = ref.path;
        if (key.get_type() == sol::type::number)
          path.push_back(ModelKey::at(key.as<int>()));
        else if (key.get_type() == sol::type::string)
          path.push_back(ModelKey::field(key.as<std::string>()));
        else
          throw sol::error("a data model is indexed by names and positions");
        liveModel(ref)->set(path, modelValueFromLua(value));
      },
      sol::meta_function::length, [](const ModelRef &ref) { return liveModel(ref)->length(ref.path); },
      sol::meta_function::to_string,
      [](const ModelRef &ref) {
        std::string text = "model " + ref.modelName;
        for (const ModelKey &key : ref.path)
          text += key.index > 0 ? "[" + std::to_string(key.index) + "]" : "." + key.name;
        return text;
      },
      sol::meta_function::pairs,
      [](sol::this_state state, const ModelRef &ref) {
        // Over a copy: what the loop sees does not change under it
        sol::state_view view(state);
        const ModelValue *value = liveModel(ref)->find(ref.path);
        const sol::object copy = value ? modelValueToPlain(view, *value) : sol::object(sol::lua_nil);
        return std::make_tuple(view["next"].get<sol::object>(), copy, sol::object(sol::lua_nil));
      });
  ui.set_function("snapshot", [](sol::this_state state, const ModelRef &ref) {
    const ModelValue *value = liveModel(ref)->find(ref.path);
    return value ? modelValueToPlain(sol::state_view(state), *value) : sol::object(sol::lua_nil);
  });
  ui.set_function("model", [this](sol::this_state state, const std::string &name, const sol::table &table) {
    ModelValue initial = ModelValue::record();
    UiModel::Events events;
    std::map<std::string, ModelValue> sorted;
    for (const auto &entry : table) {
      if (entry.first.get_type() != sol::type::string)
        throw sol::error("ui.model: the table's keys are names");
      const std::string key = entry.first.as<std::string>();
      if (entry.second.get_type() == sol::type::function) {
        sol::main_protected_function handler = sol::protected_function(entry.second.as<sol::function>());
        // Runs as the entity script that made the model, like any callback it hands over, with the arguments the
        // document wrote (numbers, booleans, strings)
        events[key] = [this, owner = ownership().current(), handler = std::move(handler),
                       where = "ui.model event " + key](const std::vector<ModelValue> &arguments) {
          asOwner(owner, [&] {
            sol::state_view view(lua);
            std::vector<sol::object> values;
            for (const ModelValue &argument : arguments)
              values.push_back(modelValueToPlain(view, argument));
            const sol::protected_function_result result = handler(sol::as_args(values));
            if (!result.valid()) {
              const sol::error error = result;
              report(where, error.what());
            }
          });
        };
      } else {
        sorted[key] = modelValueFromLua(entry.second);
      }
    }
    for (auto &[key, item] : sorted) {
      initial.keys.push_back(key);
      initial.items.push_back(std::move(item));
    }
    std::shared_ptr<UiModel> model = ownership().model(name, initial, std::move(events));
    if (!model)
      return sol::object(sol::lua_nil);
    return sol::make_object(sol::state_view(state), ModelRef{model, name, {}});
  });
  ui.set_function("findModel", [this](sol::this_state state, const std::string &name) {
    const std::shared_ptr<UiModel> model = engine.ui().findModel(name);
    return model ? sol::make_object(sol::state_view(state), ModelRef{model, name, {}}) : sol::object(sol::lua_nil);
  });
  ui.set_function("removeModel", [this](const std::string &name) { return ownership().removeModel(name); });

  // The Menu a script holds: what ui.menu and ui.pauseMenu return
  lua.new_usertype<Menu>(
      "Menu", sol::no_constructor, "open",
      [](Menu &menu, Optional<std::string> screen) { menu.open(screen.value_or("")); }, "close", &Menu::close, "isOpen",
      &Menu::isOpen, "show", &Menu::show, "name", [](Menu &menu) { return menu.name(); });
  // The pause menu: ui.pauseMenu() returns its Menu (ui.pauseMenu():open("options")) and changes nothing. Escape opens
  // it once enabled (see engine/pauseMenu.h): ui.pauseMenu(true) or a table of options, which return the Menu as well.
  // The game script's onMenuOpened, onMenuClosed and onMenuAction are called from C++ with the name "pause".
  ui.set_function("pauseMenu", [this](sol::optional<sol::object> arg) -> Menu & {
    if (!arg)
      return engine.ui().pauseMenu();
    if (arg->is<sol::table>()) {
      const sol::table table = arg->as<sol::table>();
      PauseMenuOptions options;
      options.enabled = fieldOr(table, "enabled", options.enabled);
      options.document = fieldOr(table, "document", options.document);
      options.pause = fieldOr(table, "pause", options.pause);
      options.freeCursor = fieldOr(table, "freeCursor", options.freeCursor);
      options.blockInput = fieldOr(table, "blockInput", options.blockInput);
      options.escape = fieldOr(table, "escape", options.escape);
      return engine.ui().pauseMenu(options);
    }
    if (arg->valid() && !arg->is<bool>())
      throw sol::error("ui.pauseMenu: true, false or a table of options");
    return engine.ui().pauseMenu(arg->is<bool>() ? arg->as<bool>() : true);
  });
  // Menus (see engine/menu.h): ui.menu("ui/mainMenu.rml", { pause = true, escape = "none" }) makes the menu for that
  // document, opens it and returns it; the game script's onMenuOpened(menu), onMenuClosed(menu) and
  // onMenuAction(menu, name) are called from C++. `escape` is "none", "back", "close" or "quit" (true is "close",
  // false is "none").
  ui.set_function("menu", [this](const std::string &path, Optional<sol::table> table) -> Menu & {
    MenuOptions options;
    if (table) {
      options.name = fieldOr(*table, "name", options.name);
      options.pause = fieldOr(*table, "pause", options.pause);
      options.freeCursor = fieldOr(*table, "freeCursor", options.freeCursor);
      options.blockInput = fieldOr(*table, "blockInput", options.blockInput);
      const sol::object escape = table->get<sol::object>("escape");
      if (escape.is<bool>())
        options.escape = escape.as<bool>() ? MenuEscape::Close : MenuEscape::None;
      else if (escape.is<std::string>()) {
        const std::string mode = escape.as<std::string>();
        if (mode == "none")
          options.escape = MenuEscape::None;
        else if (mode == "back")
          options.escape = MenuEscape::Back;
        else if (mode == "close")
          options.escape = MenuEscape::Close;
        else if (mode == "quit")
          options.escape = MenuEscape::Quit;
        else
          report("ui.menu", "ui.menu: escape is \"none\", \"back\", \"close\" or \"quit\", not \"" + mode + "\"");
      } else if (escape.valid())
        throw sol::error("ui.menu: escape must be a string, true or false");
    }
    return ownership().openMenu(path, options);
  });
  // The loading screen: ui.loadingScreen{ document = "ui/loading.rml", delay = 0.2, minimumTime = 0.5 } shows that
  // document when a loadScene takes more than a moment (ui.loadingScreen(true) takes the defaults, false turns it
  // off). Its data model "loading" has progress (0 to 1) and percent (0 to 100).
  ui.set_function("loadingScreen", [this](sol::optional<sol::object> arg) {
    if (arg && arg->is<sol::table>()) {
      const sol::table table = arg->as<sol::table>();
      LoadingScreenOptions options;
      options.document = fieldOr(table, "document", options.document);
      options.delay = fieldOr(table, "delay", options.delay);
      options.minimumTime = fieldOr(table, "minimumTime", options.minimumTime);
      engine.ui().loadingScreen(options);
    } else if (arg && arg->valid() && !arg->is<bool>()) {
      throw sol::error("ui.loadingScreen: true, false or a table of options");
    } else {
      engine.ui().loadingScreen(!arg || !arg->is<bool>() || arg->as<bool>());
    }
  });
  // Any value, written as Lua's tostring does (12, 1.5, true)
  ui.set_function("text", [this](const std::string &id, sol::object value) {
    engine.ui().text(id, lua["tostring"](value).get<std::string>());
  });
  ui.set_function("show", &GameUI::show, &engine.ui());
  ui.set_function("class", &GameUI::setClass, &engine.ui());
  // ui.style("panel", "background-color", "#204060"): one RCSS property, "" to go back to the stylesheet's
  ui.set_function("style", &GameUI::style, &engine.ui());
  ui.set_function("attribute", &GameUI::attribute, &engine.ui());
  // ui.click("button.quit"): clicks the first shown element matching an RCSS selector; ui.isVisible(selector)
  ui.set_function("click", &GameUI::click, &engine.ui());
  ui.set_function("isVisible", &GameUI::isVisible, &engine.ui());
  ui.set_function("onClick", [this](const std::string &id, sol::protected_function handler) {
    return ownership().onClick(id, callback(std::move(handler), "ui.onClick"));
  });
}
