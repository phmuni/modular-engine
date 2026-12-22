#pragma once
#include <string>
#include <string_view>

// The engine's name where it reaches the disk: the "format" of its files and the folder of the user's preferences.
// It was called modular-engine first, and what that wrote is still read; only the new name is written.
namespace EngineName {

// Whether `format` names a `kind` file ("scene", "material", "save", "model-import"), under either name
bool isFormat(std::string_view format, std::string_view kind);

// The user's folder for `app` (a game, or "launcher"), created if needed and ending in a separator; empty on failure.
// The first time, what the folder of the old name holds is copied to it.
std::string preferencesFolder(const std::string &app);

// Copies the files <parent>/modular-engine/<app> has into `folder` (<parent>/Keep/<app>), never over one there already.
// The cache is left behind (it is made again), and the old folder stays, for games built before. Done once: a
// ".adopted" file, written when every file was copied, keeps saves the player deletes from coming back.
void adoptOldPreferences(const std::string &folder);

} // namespace EngineName
