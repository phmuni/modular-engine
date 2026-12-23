#pragma once
#include <string>
#include <string_view>

// The engine's name where it reaches the disk: the "format" of its files and the folder of the user's preferences.
namespace EngineName {

// Whether `format` names a `kind` file ("scene", "material", "save", "model-import")
bool isFormat(std::string_view format, std::string_view kind);

// The user's folder for `app` (a game, or "launcher"), created if needed and ending in a separator; empty on failure.
std::string preferencesFolder(const std::string &app);

} // namespace EngineName
