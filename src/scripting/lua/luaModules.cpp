// Finding and reloading Lua modules.

#include <sol/sol.hpp>

#include "foundation/core/config.h"
#include "foundation/core/logger.h"
#include "scripting/lua/luaModules.h"
#include <algorithm>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <utility>
#include <vector>

std::string LuaFiles::displayName(const std::string &path) {
  const size_t assets = path.rfind("/assets/");
  return assets == std::string::npos ? path : path.substr(assets + 8);
}

std::filesystem::file_time_type LuaFiles::modifiedTime(const std::string &path) {
  std::error_code error;
  const auto time = std::filesystem::last_write_time(path, error);
  return error ? std::filesystem::file_time_type{} : time;
}

using LuaFiles::displayName;
using LuaFiles::modifiedTime;

namespace {
bool read(const std::string &path, std::string &source) {
  std::ifstream stream(path, std::ios::binary);
  if (!stream)
    return false;
  source.assign(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
  return true;
}

// Lua's own debug library is not open to scripts: this chunk gets it as an argument and keeps it to itself
constexpr const char *kUpdate = R"lua(
local debug, loaded, globals = ...
local getmetatable, setmetatable = debug.getmetatable, debug.setmetatable
local type, next, rawget, rawset, rawlen, remove = type, next, rawget, rawset, rawlen, table.remove

-- The module each table was made by, as it was loaded: a module may hold another's tables, and those are not its to change
local owner = setmetatable({}, { __mode = "k" })

-- The globals, the tables in them, and what every module returned
local function shared()
  local result = { [globals] = true, [loaded] = true }
  for _, value in next, globals do
    if type(value) == "table" then result[value] = true end
  end
  for _, value in next, loaded do
    if type(value) == "table" then result[value] = true end
  end
  return result
end

local function own(name, module)
  if type(module) ~= "table" then return end
  local foreign = shared()
  foreign[module] = nil
  local seen, pending = { [module] = true }, { module }
  while #pending > 0 do
    local value = remove(pending)
    owner[value] = owner[value] or name
    for _, held in next, value do
      if type(held) == "table" and not seen[held] and not foreign[held] and not owner[held] then
        seen[held] = true
        pending[#pending + 1] = held
      end
    end
  end
end

-- The old table that stands for each new one: the one in the same place. A table may be in several places
-- (`current = moves.slash`), and an edit may change only some of them: the tables with one candidate choose first.
local function match(name, old, new, foreign)
  local as, taken = { [new] = old }, { [old] = true }
  local pairsSeen, candidates, order = { [new] = { [old] = true } }, {}, {}
  local queue, at = { { old, new } }, 1
  while queue[at] do
    local before, after = queue[at][1], queue[at][2]
    at = at + 1
    for key, value in next, after do
      local was = rawget(before, key)
      if type(value) == "table" and type(was) == "table" and value ~= new and was ~= old
         and not foreign[value] and not owner[value] and owner[was] == name then
        if not pairsSeen[value] then
          pairsSeen[value], candidates[value] = {}, {}
          order[#order + 1] = value
        end
        if not pairsSeen[value][was] then
          pairsSeen[value][was] = true
          candidates[value][#candidates[value] + 1] = was
          queue[#queue + 1] = { was, value }
        end
      end
    end
  end
  for _, value in next, order do
    local only = candidates[value][1]
    if #candidates[value] == 1 and not taken[only] then as[value], taken[only] = only, true end
  end
  for _, value in next, order do
    for i = #candidates[value], 1, -1 do -- the deepest place first: a shallow one is more likely a shortcut to it
      local was = candidates[value][i]
      if not as[value] and not taken[was] then as[value], taken[was] = was, true end
    end
  end
  return as
end

local function update(name, old, new)
  local foreign = shared()
  foreign[old], foreign[new] = nil, nil
  local as = match(name, old, new, foreign)
  local function current(value)
    if value ~= nil and as[value] then return as[value] end
    return value
  end
  for after, before in next, as do
    for key, value in next, after do rawset(before, current(key), current(value)) end
    for i = rawlen(before), rawlen(after) + 1, -1 do rawset(before, i, nil) end
    setmetatable(before, getmetatable(after))
  end

  -- The new functions know the new tables (`local Module = {}`), and so may what they use: all go by the old ones
  local seen = {}
  local pending = { old }
  local function visit(value)
    local kind = type(value)
    if (kind == "table" or kind == "function") and not seen[value] and not foreign[value] then
      seen[value] = true
      pending[#pending + 1] = value
    end
  end
  seen[old] = true
  while #pending > 0 do
    local value = remove(pending)
    if type(value) == "function" then
      local i = 1
      while true do
        local name, held = debug.getupvalue(value, i)
        if not name then break end
        if held ~= nil and as[held] then
          held = as[held]
          debug.setupvalue(value, i, held)
        end
        visit(held)
        i = i + 1
      end
    else
      local meta = getmetatable(value)
      if meta and as[meta] then
        meta = as[meta]
        setmetatable(value, meta)
      end
      visit(meta)
      local renamed = {}
      for key in next, value do
        if as[key] then renamed[#renamed + 1] = key end
      end
      for _, key in next, renamed do
        local held = rawget(value, key)
        rawset(value, key, nil)
        rawset(value, as[key], held)
      end
      for key, held in next, value do
        if as[held] then
          held = as[held]
          rawset(value, key, held)
        end
        visit(held)
      end
    end
  end
  own(name, old)
end

-- A module's chunk, that tells whose its tables are once it ran
local function loader(name, chunk)
  return function(...)
    local module = chunk(...)
    own(name, module)
    return module
  end
end

return update, loader
)lua";
} // namespace

LuaModules::LuaModules(sol::state &lua, std::function<void(const std::string &, const std::string &)> report,
                       std::function<void(const std::string &)> fixed)
    : m_lua(lua), m_report(std::move(report)), m_fixed(std::move(fixed)) {}

void LuaModules::addSearcher() {
  // The debug library, for kUpdate only: made and taken away again
  luaL_requiref(m_lua.lua_state(), "debug", luaopen_debug, 0);
  const sol::table debug = sol::stack::pop<sol::table>(m_lua.lua_state());
  m_lua["package"]["loaded"]["debug"] = sol::lua_nil;
  sol::load_result chunk =
      m_lua.load(kUpdate, "=modules"); // (named: it is on the stack, under the results, until it goes)
  const sol::protected_function body = chunk.get<sol::protected_function>();
  const sol::protected_function_result functions = body(debug, m_lua["package"]["loaded"], m_lua.globals());
  m_update = functions.get<sol::protected_function>(0);
  m_loader = functions.get<sol::protected_function>(1);

  // Before Lua's own, which would find those in assets/scripts without telling
  auto searcher = [this](const std::string &name) -> std::tuple<sol::object, sol::object> {
    std::string file = name;
    std::replace(file.begin(), file.end(), '.', '/');
    const std::string scripts = EngineConfig::resolvePath("../assets/scripts/");
    std::string looked;
    for (const std::string &path :
         {scripts + file + ".lua", scripts + file + "/init.lua", EngineConfig::resolveAsset(file + ".lua")}) {
      const auto time = modifiedTime(path); // before it is read: a change meanwhile is seen as one
      std::string source;
      if (!std::filesystem::is_regular_file(path) || !read(path, source)) {
        looked += (looked.empty() ? "no file '" : "\n\tno file '") + path + "'";
        continue;
      }
      sol::load_result chunk = m_lua.load(source, "@" + displayName(path));
      if (!chunk.valid()) {
        const sol::error error = chunk;
        throw std::runtime_error(error.what());
      }
      m_modules[name] = {path, time};
      const sol::protected_function_result loader = m_loader(name, chunk.get<sol::protected_function>());
      return {loader.get<sol::object>(), sol::make_object(m_lua, path)};
    }
    return {sol::make_object(m_lua, looked), sol::lua_nil};
  };
  const sol::table searchers = m_lua["package"]["searchers"];
  m_lua["table"]["insert"].get<sol::protected_function>()(searchers, 2,
                                                          sol::as_function(searcher)); // after package.preload
}

void LuaModules::reloadChanged() {
  // Loading one may require others for the first time: the names are taken before
  std::vector<std::string> changed;
  for (const auto &[name, module] : m_modules) {
    const auto time = modifiedTime(module.path);
    if (time != module.time &&
        time != std::filesystem::file_time_type{}) // (gone, or being replaced: the old one goes on)
      changed.push_back(name);
  }
  for (const std::string &name : changed)
    reload(name, m_modules[name]);
}

void LuaModules::reload(const std::string &name, Module &module) {
  const std::string path = module.path;
  module.time = modifiedTime(path);
  sol::table loaded = m_lua["package"]["loaded"];
  const sol::object old = loaded.raw_get<sol::object>(name);
  if (!old.valid() || old.get_type() == sol::type::lua_nil)
    return; // it never loaded: the next require reads the file
  std::string source;
  if (!read(path, source))
    return;
  sol::load_result chunk = m_lua.load(source, "@" + displayName(path));
  if (!chunk.valid()) {
    const sol::error error = chunk;
    m_report(path, error.what());
    return;
  }
  sol::protected_function body = chunk;
  const sol::protected_function_result result = body(name, path);
  if (!result.valid()) {
    const sol::error error = result;
    m_report(path, error.what());
    return;
  }
  const sol::object fresh = result.return_count() > 0 ? result.get<sol::object>(0) : sol::object(sol::lua_nil);
  if (old.get_type() == sol::type::table && fresh.get_type() == sol::type::table) {
    const sol::protected_function_result updated = m_update(name, old, fresh);
    if (!updated.valid()) {
      const sol::error error = updated;
      m_report(path, error.what());
      return;
    }
  } else if (fresh.valid() && fresh.get_type() != sol::type::lua_nil) {
    loaded.raw_set(name, fresh);
  }
  LOG_I("[Script] Reloaded module %s", name.c_str());
  m_fixed(path);
}
