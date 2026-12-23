#pragma once
// Values a script may leave out: a binding's optional arguments and the fields of its option tables. Left out (or nil)
// is fine; one of the wrong type is an error, where sol::optional and table.get_or would take it as left out and go on
// with the default, without a word.

#include <glm/glm.hpp>
#include <limits>
#include <sol/sol.hpp>
#include <string>
#include <type_traits>
#include <vector>

class GameEntity;

// Whole numbers, for sol2 only those written as such: 4 / 2 is 2.0 in Lua, and is taken here
template <typename T> constexpr bool isWhole = std::is_integral_v<T> && !std::is_same_v<T, bool>;

template <typename T> bool wholeNumber(lua_State *L, int index, T &out) {
  int whole = 0;
  const lua_Integer value = lua_type(L, index) == LUA_TNUMBER ? lua_tointegerx(L, index, &whole) : 0;
  if (!whole || (std::is_unsigned_v<T> && value < 0))
    return false;
  if constexpr (sizeof(T) < sizeof(lua_Integer))
    if (value < static_cast<lua_Integer>(std::numeric_limits<T>::min()) ||
        value > static_cast<lua_Integer>(std::numeric_limits<T>::max()))
      return false;
  out = static_cast<T>(value);
  return true;
}

template <typename T> bool wholeNumber(const sol::object &object, T &out) {
  object.push();
  const bool whole = wholeNumber(object.lua_state(), -1, out);
  lua_pop(object.lua_state(), 1);
  return whole;
}

// An optional argument of a binding. Only for arguments: what a binding returns stays a sol::optional.
template <typename T> struct Optional : sol::optional<T> {
  using sol::optional<T>::optional;
};

template <typename T, typename Handler>
bool sol_lua_check(sol::types<Optional<T>>, lua_State *L, int index, Handler &&handler, sol::stack::record &tracking) {
  if (lua_isnoneornil(L, index)) {
    tracking.use(lua_isnone(L, index) ? 0 : 1);
    return true;
  }
  if constexpr (isWhole<T>) {
    tracking.use(1);
    T value;
    if (wholeNumber(L, index, value))
      return true;
    handler(L, index, sol::type::number, sol::type_of(L, index), "not a whole number, or out of range");
    return false;
  } else {
    return sol::stack::check<T>(L, index, std::forward<Handler>(handler), tracking);
  }
}

template <typename T>
Optional<T> sol_lua_get(sol::types<Optional<T>>, lua_State *L, int index, sol::stack::record &tracking) {
  if (lua_isnoneornil(L, index)) {
    tracking.use(lua_isnone(L, index) ? 0 : 1);
    return {};
  }
  if constexpr (isWhole<T>) {
    tracking.use(1);
    T value{};
    wholeNumber(L, index, value);
    return Optional<T>(value);
  } else {
    return Optional<T>(sol::stack::get<T>(L, index, tracking));
  }
}

// What a field has to be, for the error
template <typename T> const char *luaTypeText() {
  if constexpr (std::is_same_v<T, bool>)
    return "true or false";
  else if constexpr (isWhole<T>)
    return "a whole number";
  else if constexpr (std::is_floating_point_v<T>)
    return "a number";
  else if constexpr (std::is_same_v<T, std::string>)
    return "a string";
  else if constexpr (std::is_same_v<T, glm::vec3>)
    return "a vec3";
  else if constexpr (std::is_same_v<T, GameEntity>)
    return "an entity";
  else {
    static_assert(std::is_same_v<T, sol::table>, "say what this type is called");
    return "a table";
  }
}

// A field of an options table, nothing when it is not there
template <typename T> sol::optional<T> optionalField(const sol::table &table, const char *key) {
  const sol::object value = table[key];
  if (!value.valid()) // nil too
    return sol::nullopt;
  if constexpr (isWhole<T>) {
    T whole{};
    if (wholeNumber(value, whole))
      return whole;
    if (value.get_type() == sol::type::number)
      throw sol::error(std::string(key) + " must be a whole number in range");
  } else if (value.is<T>()) {
    return value.as<T>();
  }
  throw sol::error(std::string(key) + " must be " + luaTypeText<T>() + ", not a " +
                   lua_typename(table.lua_state(), static_cast<int>(value.get_type())));
}

template <typename T> T fieldOr(const sol::table &table, const char *key, T fallback) {
  const sol::optional<T> value = optionalField<T>(table, key);
  return value ? *value : fallback;
}

// The strings of a list; anything else in it is an error that calls the list `what`
inline std::vector<std::string> stringList(const sol::table &list, const char *what) {
  std::vector<std::string> strings;
  for (const auto &entry : list) {
    if (entry.second.get_type() != sol::type::string)
      throw sol::error(std::string(what) + " must be a list of strings");
    strings.push_back(entry.second.as<std::string>());
  }
  return strings;
}
