#pragma once
// Lua modules (`require`): where they are found, and what happens when the file of one that is loaded changes.
//
// A module that returns a table is brought up to date in place. The table everyone already holds (`local Moves =
// require("...")`) gets the new functions and values, so scripts, other modules and objects made with it see the change
// at once, with no restart:
//  - functions and plain values are replaced; tables inside are brought up to date the same way, and a list ends up as
//    long as the new one. Another module's table that this one holds is never changed, only pointed at;
//  - a field the new file does not have stays: it may be state the module keeps in its table while the game runs. What
//  the
//    file does set (`M.count = 0`) and the module's own `local` variables start over: state that must survive an edit
//    belongs in a field made while the game runs;
//  - objects whose metatable is the module (or a table in it) go on with the new methods.
// A module that returns something else is loaded again for whoever asks next. A file with an error changes nothing: the
// error is reported and the old module goes on until the file changes again.

#include <filesystem>
#include <functional>
#include <map>
#include <sol/sol.hpp>
#include <string>

namespace LuaFiles {
std::string displayName(const std::string &path); // "scripts/coin.lua" for ".../assets/scripts/coin.lua"
std::filesystem::file_time_type modifiedTime(const std::string &path); // the epoch when there is no such file
} // namespace LuaFiles

class LuaModules {
public:
  // `report(path, message)` hears of a module that failed to load again, `fixed(path)` of one that did
  LuaModules(sol::state &lua, std::function<void(const std::string &, const std::string &)> report,
             std::function<void(const std::string &)> fixed);

  // Makes `require` find modules: assets/scripts/<name>.lua, assets/scripts/<name>/init.lua, or <name>.lua by its path
  // in assets/ (resolveAsset: the game's, the examples', a shipped game's). "a.b" is "a/b", as in Lua.
  void addSearcher();
  // Loads the modules whose file changed since they were loaded again
  void reloadChanged();

private:
  struct Module {
    std::string path;
    std::filesystem::file_time_type time{};
  };
  sol::state &m_lua;
  std::function<void(const std::string &, const std::string &)> m_report;
  std::function<void(const std::string &)> m_fixed;
  std::map<std::string, Module> m_modules; // by the name they were required by
  sol::protected_function m_update;        // (name, old table, new table): brings the old one up to date
  sol::protected_function m_loader;        // (name, chunk): the chunk, that remembers which tables the module made

  void reload(const std::string &name, Module &module);
};
