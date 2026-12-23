#pragma once
// What the editor's File menu decides about scene files, apart from the window so it can be tested: the name Save As
// accepts, the list of recent scenes and how their paths are shown.

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace sceneFiles {

constexpr size_t kMaxRecent = 8;

// Scene paths come in several spellings; this is the one the lists and the recent scenes use
std::string normalized(const std::string &path);
bool exists(const std::string &path);
std::string displayName(const std::string &path); // "level.json"
std::string stem(const std::string &path);        // "level"

// The file name Save As writes for what was typed ("level" and "level.json" give "level.json"). Empty, with the
// reason in `error`, when it is not a plain name: path separators, "..", a drive colon, characters files cannot
// have, or nothing but an extension. Scenes are only saved in assets/scenes, so a name never reaches elsewhere.
std::string fileName(std::string_view input, std::string *error = nullptr);

// Puts `path` first in the list: an earlier entry for the same file goes, and only the newest `max` stay
void pushRecent(std::vector<std::string> &recent, const std::string &path, size_t max = kMaxRecent);

// A JSON text with the file `from` ("level.json") called `to` in the paths that name it, the rest as it was written:
// the string literals that are `from`, or end in "/" and it, and that `names` says are that file (two folders may each
// have a level.json)
std::string withRenamedFile(const std::string &json, const std::string &from, const std::string &to,
                            const std::function<bool(const std::string &path)> &names);

} // namespace sceneFiles
