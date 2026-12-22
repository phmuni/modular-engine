#include "foundation/core/engineName.h"
#include "foundation/core/logger.h"
#include <SDL3/SDL.h>
#include <filesystem>
#include <fstream>
#include <system_error>

namespace fs = std::filesystem;

bool EngineName::isFormat(std::string_view format, std::string_view kind) {
  for (const std::string_view name : {std::string_view("keep-"), std::string_view("modular-engine-")})
    if (format.size() == name.size() + kind.size() && format.substr(0, name.size()) == name &&
        format.substr(name.size()) == kind)
      return true;
  return false;
}

std::string EngineName::preferencesFolder(const std::string &app) {
  char *found = SDL_GetPrefPath("Keep", app.c_str()); // creates the folder; the pointer is ours to free
  if (!found)
    return {};
  const std::string folder = found;
  SDL_free(found);
  adoptOldPreferences(folder);
  return folder;
}

void EngineName::adoptOldPreferences(const std::string &folder) {
  std::error_code error;
  fs::path current = fs::u8path(folder);
  if (!current.has_filename()) // "Keep/Game/" -> "Keep/Game"
    current = current.parent_path();
  const fs::path marker = current / ".adopted";
  const fs::path old = current.parent_path().parent_path() / "modular-engine" / current.filename();
  if (fs::exists(marker, error) || !fs::is_directory(old, error))
    return;

  // Each file under another name first: a copy cut short is not taken for the file, and is made again next time
  bool complete = true;
  const auto check = [&complete](const std::error_code &failed, const fs::path &file) {
    if (failed) {
      complete = false;
      LOG_W("[Save] %s could not be copied from the old folder: %s", file.u8string().c_str(), failed.message().c_str());
    }
    return !failed;
  };
  fs::recursive_directory_iterator entry(old, error), end;
  for (; !error && entry != end; entry.increment(error)) {
    const fs::path target = current / entry->path().lexically_relative(old);
    std::error_code failed;
    if (entry->is_directory(failed)) {
      if (entry.depth() == 0 && entry->path().filename() == "cache")
        entry.disable_recursion_pending();
      else
        fs::create_directories(target, failed);
      check(failed, entry->path());
      continue;
    }
    if (fs::exists(target, failed)) // what is there already is newer
      continue;
    fs::path partial = target;
    partial += ".copying";
    fs::copy_file(entry->path(), partial, fs::copy_options::overwrite_existing, failed);
    if (check(failed, entry->path())) {
      fs::rename(partial, target, failed);
      check(failed, entry->path());
    }
  }
  check(error, old);
  if (complete)
    std::ofstream(marker) << "copied from modular-engine\n";
}
