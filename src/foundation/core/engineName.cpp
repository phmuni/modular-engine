#include "foundation/core/engineName.h"
#include <SDL3/SDL.h>

bool EngineName::isFormat(std::string_view format, std::string_view kind) {
  constexpr std::string_view kPrefix = "keep-";
  return format.substr(0, kPrefix.size()) == kPrefix && format.substr(kPrefix.size()) == kind;
}

std::string EngineName::preferencesFolder(const std::string &app) {
  char *found = SDL_GetPrefPath("Keep", app.c_str()); // creates the folder; the pointer is ours to free
  if (!found)
    return {};
  const std::string folder = found;
  SDL_free(found);
  return folder;
}
