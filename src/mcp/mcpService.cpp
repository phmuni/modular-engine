// The editor's MCP tools (see mcpService.h).

#include "mcp/mcpService.h"

#include "components/name.h"
#include "components/parent.h"
#include "components/tags.h"
#include "editor/editorUISystem.h"
#include "engine/engine.h"
#include "engine/gameEntity.h"
#include "foundation/config.h"
#include "foundation/logger.h"
#include "scripting/scriptSystem.h"
#include "systems/app/timeSystem.h"
#include "systems/render/renderSystem.h"
#include "systems/scene/sceneSerializer.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sol/sol.hpp>
#include <stb_image/stb_image_write.h>

using json = nlohmann::json;

namespace {
const char *kInstructions =
    "This server is the Keep editor that is open on this machine, with the user's project loaded. Use it to "
    "see and change the live engine: get_state first; list_entities / get_entity to read the scene; set_components, "
    "create_entity, delete_entity to edit it (each edit is one undo step in the editor, and marks the scene unsaved "
    "until scene{action:'save'}); run_lua to call any of the game's Lua API (types/engine.lua in a Lua project) and "
    "read values back; play_control to Play/Stop/Pause; screenshot to see the result; get_log for errors. Edits made "
    "while playing a test are thrown away by Stop. Scene and prefab files can also be edited on disk, but the editor "
    "only rereads a scene when it is opened again (scene{action:'open'}).";

json schema(json properties, std::vector<std::string> required = {}) {
  json result = {{"type", "object"}, {"properties", std::move(properties)}};
  if (!required.empty())
    result["required"] = required;
  return result;
}

std::vector<McpProtocol::Tool> tools() {
  const json id = {{"type", "integer"}, {"description", "entity id (from list_entities)"}};
  return {
      {"get_state",
       "The editor's state: play mode (Editing, Testing, Paused, Running), open scenes (path, active, unsaved), the "
       "selection, the entity count, frame time and the MCP port.",
       schema(json::object())},
      {"list_entities",
       "Entities of the open scenes and the running game: id, name, tags, parent, scene. Filters combine; results are "
       "sorted by id.",
       schema({{"name", {{"type", "string"}, {"description", "part of the name, case ignored"}}},
               {"tag", {{"type", "string"}}},
               {"component", {{"type", "string"}, {"description", "a component key, e.g. Model, Light, Script"}}},
               {"scene", {{"type", "string"}, {"description", "a scene path as get_state lists it"}}},
               {"roots_only", {{"type", "boolean"}}},
               {"limit", {{"type", "integer"}, {"description", "default 200"}}}})},
      {"get_entity",
       "One entity's components as the scene file writes them (by component key), plus its name, children and scene.",
       schema({{"id", id}}, {"id"})},
      {"set_components",
       "Changes components of an entity in place. `components` maps a key (Transform, Model, Light, Script...) to "
       "an object merged over the current value (fields left out keep theirs; a component the entity lacks is added) "
       "or to null to remove it. Field names are those get_entity shows. One undo step.",
       schema({{"id", id}, {"components", {{"type", "object"}}}}, {"id", "components"})},
      {"create_entity",
       "Creates an entity in the active scene: from a prefab file (path relative to assets/) or from a name and "
       "components (as set_components takes them). Optional parent id. Returns the new id. One undo step.",
       schema({{"name", {{"type", "string"}}},
               {"prefab", {{"type", "string"}, {"description", "e.g. prefabs/coin.json"}}},
               {"position", {{"type", "array"}, {"items", {{"type", "number"}}}, {"description", "[x, y, z]"}}},
               {"components", {{"type", "object"}}},
               {"parent", {{"type", "integer"}}}})},
      {"delete_entity", "Deletes an entity and its children. One undo step.", schema({{"id", id}}, {"id"})},
      {"select", "Selects entities in the editor (the first is the primary; empty to clear).",
       schema({{"ids", {{"type", "array"}, {"items", {{"type", "integer"}}}}}}, {"ids"})},
      {"run_lua",
       "Runs Lua in the game's Lua state, with the whole game API (engine, entity handles, ui, input, camera...). An "
       "expression is returned as is (`engine.find('Player').position`); a chunk returns what its `return` gives. "
       "Returns the values as JSON plus what it printed and logged. Runs once, on the next frame; use engine.run for "
       "something that waits.",
       schema({{"code", {{"type", "string"}}}}, {"code"})},
      {"play_control",
       "play: start a test from the editor (the scene is restored on stop); stop; pause; resume. Takes effect on the "
       "next frame.",
       schema({{"action", {{"type", "string"}, {"enum", {"play", "stop", "pause", "resume"}}}}}, {"action"})},
      {"scene",
       "open: replace the open scenes with a file (path relative to assets/); open_additive: open one more; save: "
       "save every open scene that has a file; undo / redo: the editor's history.",
       schema({{"action", {{"type", "string"}, {"enum", {"open", "open_additive", "save", "undo", "redo"}}}},
               {"path", {{"type", "string"}}}},
              {"action"})},
      {"get_log",
       "The engine's recent log lines (the last 1000 are kept): errors from scripts and files show here. `after`: only "
       "lines after that sequence number (the reply gives the last one).",
       schema({{"after", {{"type", "integer"}}},
               {"level", {{"type", "string"}, {"enum", {"debug", "info", "warn", "error"}}}},
               {"limit", {{"type", "integer"}, {"description", "default 100"}}}})},
      {"screenshot",
       "A PNG of what is on screen after the next frame: the game view (default; the Game panel when the editor is "
       "docked) or the whole window with the editor.",
       schema({{"target", {{"type", "string"}, {"enum", {"game", "window"}}}},
               {"max_size", {{"type", "integer"}, {"description", "longest side in pixels, default 1280"}}}})},
  };
}

const char *playModeName(EngineEditing::PlayMode mode) {
  switch (mode) {
  case EngineEditing::PlayMode::Editing:
    return "Editing";
  case EngineEditing::PlayMode::Testing:
    return "Testing";
  case EngineEditing::PlayMode::Paused:
    return "Paused";
  case EngineEditing::PlayMode::Running:
    return "Running";
  }
  return "?";
}

// Floats as a person writes them: 1.1, not the 1.100000023841858 a float widened to double prints
void tidy(json &value) {
  if (value.is_number_float())
    value = std::round(value.get<double>() * 1e5) / 1e5;
  else if (value.is_structured())
    for (auto &item : value)
      tidy(item);
}

json ok(json value) {
  tidy(value);
  return McpProtocol::textResult(value.dump(2, ' ', false, json::error_handler_t::replace));
}
json fail(const std::string &message) { return McpProtocol::textResult(message, true); }

Entity entityArgument(const json &arguments, const char *key = "id") {
  if (!arguments.contains(key) || !arguments[key].is_number_integer())
    throw std::runtime_error(std::string("`") + key + "` must be an entity id");
  return arguments[key].get<Entity>();
}

// A Lua value as JSON: tables as arrays or objects, a few levels deep and a few thousand values in all; userdata
// (vectors, entities) by tostring. Nothing in it may throw: a value's own __tostring can fail.
std::string luaText(const sol::object &value, sol::state_view lua) {
  sol::protected_function tostring = lua["tostring"];
  sol::protected_function_result text = tostring(value);
  if (text.valid() && text.get_type() == sol::type::string)
    return text.get<std::string>();
  return "<unprintable>";
}

json luaToJson(const sol::object &value, sol::state_view lua, int depth, int &budget) {
  if (--budget < 0)
    return "<more>";
  switch (value.get_type()) {
  case sol::type::lua_nil:
  case sol::type::none:
    return nullptr;
  case sol::type::boolean:
    return value.as<bool>();
  case sol::type::number: {
    const double number = value.as<double>();
    if (!std::isfinite(number))
      return std::isnan(number) ? "nan" : (number > 0 ? "inf" : "-inf");
    if (number == std::floor(number) && std::abs(number) < 9.0e15)
      return static_cast<long long>(number);
    return number;
  }
  case sol::type::string:
    return value.as<std::string>();
  case sol::type::table: {
    if (depth >= 4)
      return "<table>";
    sol::table table = value.as<sol::table>();
    const size_t length = table.size();
    size_t count = 0;
    table.for_each([&](const sol::object &, const sol::object &) { ++count; });
    if (length > 0 && length == count) {
      json array = json::array();
      for (size_t i = 1; i <= std::min<size_t>(length, 200) && budget > 0; ++i)
        array.push_back(luaToJson(table[i], lua, depth + 1, budget));
      return array;
    }
    json object = json::object();
    table.for_each([&](const sol::object &key, const sol::object &item) {
      if (object.size() < 200 && budget > 0)
        object[luaText(key, lua)] = luaToJson(item, lua, depth + 1, budget);
    });
    return object;
  }
  default:
    return luaText(value, lua);
  }
}

json logLines(const std::vector<Logger::Line> &lines) {
  json out = json::array();
  static const char *kLevels[] = {"debug", "info", "warn", "error", "fatal"};
  for (const Logger::Line &line : lines)
    out.push_back({{"seq", line.sequence}, {"level", kLevels[static_cast<int>(line.level)]}, {"text", line.text}});
  return out;
}

// One editor edit: an undo step while the editor edits (not during a test, whose changes Stop throws away), closed
// however the tool ends
struct EditStep {
  Engine &engine;
  bool recording;
  explicit EditStep(Engine &engine)
      : engine(engine), recording(engine.editing().isFrozen() && !engine.editing().isTesting() &&
                                  !engine.editing().hasOpenCheckpoint()) {
    if (recording)
      engine.editing().beginCheckpoint();
  }
  ~EditStep() {
    if (recording)
      engine.editing().endCheckpoint();
  }
  EditStep(const EditStep &) = delete;
  EditStep &operator=(const EditStep &) = delete;
};

// Whether the entities made meanwhile are the game's or the scene's, put back however the tool ends
struct CreatingRuntime {
  EntityManager &entities;
  bool before;
  CreatingRuntime(EntityManager &entities, bool runtime) : entities(entities), before(entities.creatingRuntime()) {
    entities.setCreatingRuntime(runtime);
  }
  ~CreatingRuntime() { entities.setCreatingRuntime(before); }
  CreatingRuntime(const CreatingRuntime &) = delete;
  CreatingRuntime &operator=(const CreatingRuntime &) = delete;
};

bool isString(const json &arguments, const char *key) { return !arguments.contains(key) || arguments[key].is_string(); }

void nameEntity(Engine &engine, Entity entity, const std::string &name) {
  if (Name *existing = engine.getComponentManager().tryGet<Name>(entity))
    existing->name = name;
  else
    engine.getComponentManager().addInPlace<Name>(entity, Name(name));
}

void appendBytes(void *context, void *data, int size) {
  static_cast<std::string *>(context)->append(static_cast<const char *>(data), static_cast<size_t>(size));
}
} // namespace

McpService::McpService(Engine &engine) : m_engine(engine) {
  m_protocol = std::make_unique<McpProtocol>(
      "keep", "1.0", kInstructions, tools(),
      [this](const std::string &tool, const json &arguments) { return call(tool, arguments); });
}

McpService::~McpService() { stop(); }

int McpService::projectPort(const std::string &mcpJsonPath) {
  std::ifstream file(std::filesystem::u8path(mcpJsonPath));
  if (!file)
    return 0;
  const json config = json::parse(file, nullptr, false);
  if (!config.is_object() || !config.contains("mcpServers") || !config["mcpServers"].is_object())
    return 0;
  const json &servers = config["mcpServers"];
  if (!servers.contains("keep") || !servers["keep"].is_object())
    return 0;
  const json &server = servers["keep"];
  if (!server.contains("url") || !server["url"].is_string())
    return 0;
  // http://127.0.0.1:<port>/mcp
  const std::string url = server["url"];
  const size_t host = url.find("://");
  const size_t colon = url.find(':', host == std::string::npos ? 0 : host + 3);
  if (host == std::string::npos || colon == std::string::npos)
    return 0;
  const int port = std::atoi(url.c_str() + colon + 1);
  return port > 0 && port <= 65535 ? port : 0;
}

bool McpService::start(int port, bool tryNext) {
  {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_stopping = false;
  }
  auto handler = [this](const LocalHttpServer::Request &request) { return m_protocol->handleHttp(request); };
  const int tries = port == 0 || !tryNext ? 1 : kPortsTried;
  for (int i = 0; i < tries && port + i <= 65535; ++i)
    if (m_server.start(port == 0 ? 0 : port + i, handler)) {
      LOG_I("[MCP] Listening on http://127.0.0.1:%d%s", m_server.port(), McpProtocol::kPath);
      return true;
    }
  if (tries == 1)
    LOG_W("[MCP] Could not listen on port %d (taken: is this project open twice?); AI assistants cannot reach this "
          "editor",
          port);
  else
    LOG_W("[MCP] Could not listen on ports %d-%d (taken); AI assistants cannot reach this editor", port,
          port + tries - 1);
  return false;
}

void McpService::stop() {
  std::deque<std::shared_ptr<Job>> abandoned;
  {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_stopping = true;
    abandoned.swap(m_jobs);
    for (auto &job : m_screenshots)
      abandoned.push_back(job);
    m_screenshots.clear();
  }
  for (auto &job : abandoned)
    job->result.set_value(fail("the engine is closing"));
  m_server.stop();
}

json McpService::call(const std::string &tool, const json &arguments) {
  auto job = std::make_shared<Job>();
  job->tool = tool;
  job->arguments = arguments;
  std::future<json> result = job->result.get_future();
  {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_stopping)
      return fail("the engine is closing");
    m_jobs.push_back(job);
  }
  if (result.wait_for(std::chrono::seconds(kWaitSeconds)) != std::future_status::ready) {
    job->abandoned = true;
    return fail("the engine did not run the tool within " + std::to_string(kWaitSeconds) +
                " s (a dialog open, a long load, or the game stuck); it will not run later");
  }
  return result.get();
}

void McpService::pump() {
  std::deque<std::shared_ptr<Job>> jobs;
  {
    std::lock_guard<std::mutex> lock(m_mutex);
    jobs.swap(m_jobs);
  }
  for (auto &job : jobs) {
    if (job->abandoned)
      continue;
    json result;
    try {
      result = run(job->tool, job->arguments, job);
    } catch (const std::exception &error) {
      result = fail(error.what());
    }
    if (!result.is_null()) // null: finished later (a screenshot)
      job->result.set_value(std::move(result));
  }
}

json McpService::run(const std::string &tool, const json &arguments, std::shared_ptr<Job> job) {
  if (tool == "get_state")
    return getState();
  if (tool == "list_entities")
    return listEntities(arguments);
  if (tool == "get_entity")
    return getEntity(arguments);
  if (tool == "set_components")
    return setComponents(arguments);
  if (tool == "create_entity")
    return createEntity(arguments);
  if (tool == "delete_entity")
    return deleteEntity(arguments);
  if (tool == "select")
    return select(arguments);
  if (tool == "run_lua")
    return runLua(arguments);
  if (tool == "play_control")
    return playControl(arguments);
  if (tool == "scene")
    return scene(arguments);
  if (tool == "get_log")
    return getLog(arguments);
  if (tool == "screenshot") {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_screenshots.push_back(std::move(job));
    return nullptr;
  }
  return fail("unknown tool " + tool);
}

json McpService::getState() {
  EntityManager &entities = m_engine.getEntityManager();
  auto &editor = m_engine.getSystemManager().getSystem<EditorUISystem>();
  const std::vector<std::string> dirty = m_engine.editing().dirtyScenes();
  json scenes = json::array();
  for (const auto &scene : entities.scenes())
    scenes.push_back({{"path", scene.path},
                      {"active", scene.id == entities.activeScene()},
                      {"unsaved", std::find(dirty.begin(), dirty.end(), scene.path) != dirty.end()},
                      {"entities", entities.entitiesOf(scene.id).size()}});
  json state = {{"playMode", playModeName(m_engine.editing().playMode())},
                {"scenes", scenes},
                {"selection", editor.selection()},
                {"entities", entities.count()},
                {"editorOpen", m_engine.isToggled(Toggle::ShowUI)},
                {"frameMs", m_engine.getSystemManager().getSystem<TimeSystem>().getUnscaledDeltaTime() * 1000.0f},
                {"canUndo", m_engine.editing().canUndo()},
                {"mcpPort", port()},
                {"project", std::filesystem::u8path(EngineConfig::resolvePath("..")).lexically_normal().u8string()}};
  if (const auto *game = entities.gameScene())
    state["gameLayer"] = game->path;
  return ok(state);
}

json McpService::listEntities(const json &arguments) {
  EntityManager &entities = m_engine.getEntityManager();
  ComponentManager &components = m_engine.getComponentManager();
  auto &serializer = m_engine.getSystemManager().getSystem<SceneSerializer>();
  std::string name = arguments.value("name", std::string());
  std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return std::tolower(c); });
  const std::string tag = arguments.value("tag", std::string());
  const std::string component = arguments.value("component", std::string());
  const std::string scenePath = arguments.value("scene", std::string());
  const bool rootsOnly = arguments.value("roots_only", false);
  const size_t limit = static_cast<size_t>(std::max(1, arguments.value("limit", 200)));

  std::vector<Entity> sorted(entities.entities().begin(), entities.entities().end());
  std::sort(sorted.begin(), sorted.end());
  json list = json::array();
  size_t matched = 0;
  for (Entity entity : sorted) {
    const Name *entityName = components.tryGet<Name>(entity);
    const Tags *tags = components.tryGet<Tags>(entity);
    const Parent *parent = components.tryGet<Parent>(entity);
    if (rootsOnly && parent && parent->entity != -1)
      continue;
    if (!name.empty()) {
      std::string lower = entityName ? entityName->name : std::string();
      std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return std::tolower(c); });
      if (lower.find(name) == std::string::npos)
        continue;
    }
    if (!tag.empty() && (!tags || std::find(tags->tags.begin(), tags->tags.end(), tag) == tags->tags.end()))
      continue;
    const EntityManager::Scene *scene = entities.findScene(entities.sceneOf(entity));
    if (!scenePath.empty() && (!scene || scene->path != scenePath))
      continue;
    if (!component.empty() && serializer.entityComponents(entity, component).empty())
      continue;
    if (++matched > limit)
      continue;
    json item = {{"id", entity}, {"name", entityName ? entityName->name : std::string()}};
    if (tags && !tags->tags.empty())
      item["tags"] = tags->tags;
    if (parent && parent->entity != -1)
      item["parent"] = parent->entity;
    item["scene"] = scene ? json(scene->path) : json(entities.isRuntime(entity) ? "(running game)" : "");
    list.push_back(std::move(item));
  }
  json result = {{"entities", std::move(list)}, {"matched", matched}};
  if (matched > limit)
    result["note"] = "only the first " + std::to_string(limit) + " are listed: narrow the filters or raise limit";
  return ok(result);
}

json McpService::getEntity(const json &arguments) {
  const Entity entity = entityArgument(arguments);
  if (!m_engine.entity(entity).valid())
    return fail("no entity " + std::to_string(entity));
  EntityManager &entities = m_engine.getEntityManager();
  ComponentManager &components = m_engine.getComponentManager();
  json children = json::array();
  for (Entity other : entities.entities())
    if (const Parent *parent = components.tryGet<Parent>(other); parent && parent->entity == entity)
      children.push_back(other);
  std::sort(children.begin(), children.end());
  const EntityManager::Scene *scene = entities.findScene(entities.sceneOf(entity));
  const Name *name = components.tryGet<Name>(entity);
  return ok({{"id", entity},
             {"name", name ? name->name : std::string()},
             {"scene", scene ? scene->path : std::string()},
             {"runtime", entities.isRuntime(entity)},
             {"children", children},
             {"components", m_engine.getSystemManager().getSystem<SceneSerializer>().entityComponents(entity)}});
}

json McpService::setComponents(const json &arguments) {
  const Entity entity = entityArgument(arguments);
  if (!m_engine.entity(entity).valid())
    return fail("no entity " + std::to_string(entity));
  if (!arguments.contains("components") || !arguments["components"].is_object())
    return fail("components must be an object of component keys");
  std::string error;
  bool done;
  {
    EditStep step(m_engine);
    done = m_engine.getSystemManager().getSystem<SceneSerializer>().patchComponents(entity, arguments["components"],
                                                                                    error);
  }
  if (!done)
    return fail(error);
  json changed = json::object();
  for (const auto &item : arguments["components"].items())
    changed[item.key()] = m_engine.getSystemManager()
                              .getSystem<SceneSerializer>()
                              .entityComponents(entity, item.key())
                              .value(item.key(), json());
  return ok({{"id", entity}, {"components", changed}});
}

json McpService::createEntity(const json &arguments) {
  if (!isString(arguments, "prefab") || !isString(arguments, "name"))
    return fail("prefab and name must be strings");
  if (arguments.contains("components") && !arguments["components"].is_object())
    return fail("components must be an object of component keys");
  const std::string prefab = arguments.value("prefab", std::string());
  glm::vec3 position(0.0f);
  if (arguments.contains("position")) {
    const json &value = arguments["position"];
    if (!value.is_array() || value.size() != 3 || !value[0].is_number() || !value[1].is_number() ||
        !value[2].is_number())
      return fail("position must be [x, y, z]");
    position = {value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
  }
  Entity parent = -1;
  if (arguments.contains("parent")) {
    parent = entityArgument(arguments, "parent");
    if (!m_engine.entity(parent).valid())
      return fail("no parent entity " + std::to_string(parent));
  }
  EditStep step(m_engine);
  // Made while editing, it belongs to the scene (saved with it); while the game runs, to the game, like what scripts
  // create
  CreatingRuntime creating(m_engine.getEntityManager(), !m_engine.editing().isFrozen());
  Entity created = -1;
  std::string error;
  if (!prefab.empty()) {
    created = m_engine.spawn(prefab, position).id();
    if (created == -1)
      error = "could not instantiate " + prefab + " (see get_log)";
  } else {
    created = m_engine.createEntity();
    nameEntity(m_engine, created, arguments.value("name", std::string("Entity")));
    json components = arguments.value("components", json::object());
    if (!components.is_object())
      components = json::object();
    if (!components.contains("Transform"))
      components["Transform"] = json::object();
    auto &serializer = m_engine.getSystemManager().getSystem<SceneSerializer>();
    if (!serializer.patchComponents(created, components, error)) {
      m_engine.entity(created).destroy();
      created = -1;
    } else if (arguments.contains("position")) {
      serializer.patchComponents(created, {{"Transform", {{"position", {position.x, position.y, position.z}}}}}, error);
    }
  }
  if (created != -1 && !prefab.empty() && arguments.contains("name"))
    nameEntity(m_engine, created, arguments.value("name", std::string()));
  if (created != -1 && parent != -1)
    m_engine.entity(created).setParent(m_engine.entity(parent));
  if (created == -1)
    return fail(error);
  return ok({{"id", created}, {"name", m_engine.entity(created).name()}});
}

json McpService::deleteEntity(const json &arguments) {
  const Entity entity = entityArgument(arguments);
  if (!m_engine.entity(entity).valid())
    return fail("no entity " + std::to_string(entity));
  {
    EditStep step(m_engine);
    m_engine.entity(entity).destroy();
  }
  return ok({{"deleted", entity}});
}

json McpService::select(const json &arguments) {
  std::vector<Entity> selection;
  if (!arguments.contains("ids") || !arguments["ids"].is_array())
    return fail("ids must be an array of entity ids");
  for (const json &id : arguments["ids"]) {
    if (!id.is_number_integer() || !m_engine.entity(id.get<Entity>()).valid())
      return fail("no entity " + id.dump());
    selection.push_back(id.get<Entity>());
  }
  m_engine.getSystemManager().getSystem<EditorUISystem>().setSelection(selection);
  return ok({{"selection", selection}});
}

json McpService::runLua(const json &arguments) {
  if (!arguments.contains("code") || !arguments["code"].is_string())
    return fail("code must be a string");
  const std::string code = arguments["code"];
  sol::state &lua = m_engine.scripts().lua();
  const uint64_t before = Logger::lastSequence();
  // As an expression first (what a console does), else as a chunk
  sol::load_result chunk = lua.load("return " + code, "=mcp");
  if (!chunk.valid())
    chunk = lua.load(code, "=mcp");
  json result;
  bool failed = false;
  if (!chunk.valid()) {
    const sol::error error = chunk; // (a cast is ambiguous to MSVC)
    result["error"] = error.what();
    failed = true;
  } else {
    sol::protected_function function = chunk;
    sol::protected_function_result outcome = function();
    if (!outcome.valid()) {
      const sol::error error = outcome;
      result["error"] = error.what();
      failed = true;
    } else {
      json values = json::array();
      for (int i = 0; i < outcome.return_count(); ++i) {
        int budget = 5000;
        values.push_back(luaToJson(outcome.get<sol::object>(i), lua, 0, budget));
      }
      result["returned"] = values.size() == 1 ? values[0] : values;
    }
  }
  const std::vector<Logger::Line> lines = Logger::recent(before);
  if (!lines.empty())
    result["log"] = logLines(lines);
  tidy(result);
  return McpProtocol::textResult(result.dump(2, ' ', false, json::error_handler_t::replace), failed);
}

json McpService::playControl(const json &arguments) {
  const std::string action = arguments.value("action", std::string());
  const EngineEditing::PlayMode mode = m_engine.editing().playMode();
  if (action == "play") {
    if (mode != EngineEditing::PlayMode::Editing)
      return fail(std::string("already playing (") + playModeName(mode) + ")");
    m_engine.editing().play();
  } else if (action == "stop") {
    if (mode == EngineEditing::PlayMode::Editing)
      return fail("not playing");
    m_engine.editing().stop();
  } else if (action == "pause") {
    m_engine.editing().pause();
  } else if (action == "resume") {
    if (!m_engine.editing().isFrozen())
      return fail("not paused");
    m_engine.editing().resume();
  } else {
    return fail("action must be play, stop, pause or resume");
  }
  return ok({{"requested", action}, {"note", "takes effect on the next frame; get_state shows it"}});
}

json McpService::scene(const json &arguments) {
  const std::string action = arguments.value("action", std::string());
  const std::string path = arguments.value("path", std::string());
  if (action == "open" || action == "open_additive") {
    if (path.empty())
      return fail("path is required");
    if (m_engine.editing().isTesting())
      return fail("stop the test first (play_control stop)");
    if (!m_engine.editing().dirtyScenes().empty() && action == "open")
      return fail("the open scenes have unsaved changes: save them first (scene action save) or ask the user");
    if (action == "open")
      m_engine.loadScene(path);
    else
      m_engine.loadSceneAdditive(path);
    return ok({{"requested", action}, {"path", path}, {"note", "loads over the next frames; get_state shows it"}});
  }
  if (action == "save") {
    if (m_engine.editing().isTesting())
      return fail("stop the test first: what a test changes is not saved");
    const bool saved = m_engine.editing().saveAllScenes();
    return saved ? ok({{"saved", m_engine.loadedScenes()}}) : fail("not every scene was saved (see get_log)");
  }
  if (action == "undo" || action == "redo") {
    if (action == "undo" ? !m_engine.editing().canUndo() : !m_engine.editing().canRedo())
      return fail("nothing to " + action);
    action == "undo" ? m_engine.editing().undo() : m_engine.editing().redo();
    return ok({{"requested", action}});
  }
  return fail("action must be open, open_additive, save, undo or redo");
}

json McpService::getLog(const json &arguments) {
  static const std::vector<std::string> kLevels = {"debug", "info", "warn", "error"};
  const std::string level = arguments.value("level", std::string("debug"));
  const auto found = std::find(kLevels.begin(), kLevels.end(), level);
  if (found == kLevels.end())
    return fail("level must be debug, info, warn or error");
  const uint64_t after = arguments.value("after", uint64_t(0));
  const size_t limit = static_cast<size_t>(std::max(1, arguments.value("limit", 100)));
  const uint64_t last = Logger::lastSequence();
  const auto lines = Logger::recent(after, static_cast<Logger::Level>(found - kLevels.begin()), limit);
  // Read from `after` on, more than `limit` lines are read in pages: `last` is where this page ended
  const bool more = after > 0 && lines.size() == limit && lines.back().sequence < last;
  return ok({{"lines", logLines(lines)}, {"last", more ? lines.back().sequence : last}, {"more", more}});
}

void McpService::afterDraw() {
  std::deque<std::shared_ptr<Job>> jobs;
  {
    std::lock_guard<std::mutex> lock(m_mutex);
    jobs.swap(m_screenshots);
  }
  for (auto &job : jobs) {
    if (job->abandoned)
      continue;
    json result;
    try {
      result = screenshot(job->arguments);
    } catch (const std::exception &error) {
      result = fail(error.what());
    }
    job->result.set_value(std::move(result));
  }
}

json McpService::screenshot(const json &arguments) {
  const std::string target = arguments.value("target", std::string("game"));
  if (target != "game" && target != "window")
    return fail("target must be game or window");
  const int maxSize = std::clamp(arguments.value("max_size", 1280), 64, 4096);
  int width = 0, height = 0;
  std::vector<uint8_t> pixels =
      m_engine.getSystemManager().getSystem<RenderSystem>().getRenderer().readScreen(width, height);
  if (pixels.empty())
    return fail("there is no memory to read the picture back");
  // The Game panel, when the editor is docked around it
  int x0 = 0, y0 = 0, w = width, h = height;
  const ViewRect &view = m_engine.getSystemManager().getSystem<EditorUISystem>().gameViewPixels();
  if (target == "game" && view.active) {
    x0 = std::clamp(view.x, 0, width);
    y0 = std::clamp(view.y, 0, height);
    w = std::clamp(view.width, 0, width - x0);
    h = std::clamp(view.height, 0, height - y0);
  }
  if (w <= 0 || h <= 0)
    return fail("nothing to capture (the game view is empty)");
  // Shrunk by a whole factor (box filter), so its longest side fits max_size
  const int factor = std::max(1, (std::max(w, h) + maxSize - 1) / maxSize);
  const int outW = std::max(1, w / factor), outH = std::max(1, h / factor);
  std::vector<uint8_t> out(static_cast<size_t>(outW) * outH * 3);
  for (int y = 0; y < outH; ++y)
    for (int x = 0; x < outW; ++x) {
      int sum[3] = {0, 0, 0};
      for (int dy = 0; dy < factor; ++dy)
        for (int dx = 0; dx < factor; ++dx) {
          const size_t at = (static_cast<size_t>(y0 + y * factor + dy) * width + (x0 + x * factor + dx)) * 4;
          for (int c = 0; c < 3; ++c)
            sum[c] += pixels[at + c];
        }
      for (int c = 0; c < 3; ++c)
        out[(static_cast<size_t>(y) * outW + x) * 3 + c] = static_cast<uint8_t>(sum[c] / (factor * factor));
    }
  std::string png;
  if (!stbi_write_png_to_func(appendBytes, &png, outW, outH, 3, out.data(), outW * 3))
    return fail("could not encode the PNG");
  return McpProtocol::imageResult(png, std::string(target == "game" ? "Game view" : "Window") + ", " +
                                           std::to_string(outW) + "x" + std::to_string(outH) + ", play mode " +
                                           playModeName(m_engine.editing().playMode()));
}
