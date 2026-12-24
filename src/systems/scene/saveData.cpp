// Saved data implementation: nlohmann::json in memory, a JSON file in the preferences folder on disk.

#include "systems/scene/saveData.h"

#include "foundation/engineName.h"
#include "foundation/logger.h"
#include <SDL3/SDL.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <thread>

struct SaveData::Impl {
  std::string gameName = "Game";
  bool inMemory = false;
  bool loaded = false;
  bool dirty = false;
  std::string path; // empty until the preferences folder was asked for
  nlohmann::json values = nlohmann::json::object();

  const std::string &filePath() {
    if (path.empty()) {
      const std::string folder = EngineName::preferencesFolder(gameName);
      if (!folder.empty()) {
        path = (std::filesystem::path(folder) / "save.json").generic_string(); // "/" on every platform
      } else {
        LOG_W("[Save] No preferences folder for %s: %s", gameName.c_str(), SDL_GetError());
      }
    }
    return path;
  }

  void load() {
    if (loaded)
      return;
    loaded = true;
    values = nlohmann::json::object();
    if (inMemory)
      return;
    const std::string &file = filePath();
    std::ifstream stream(file);
    if (file.empty() || !stream)
      return; // no save yet
    try {
      nlohmann::json parsed = nlohmann::json::parse(stream);
      if (!parsed.is_object())
        throw std::runtime_error("the top level is not an object");
      values = std::move(parsed);
    } catch (const std::exception &error) {
      // Keep the unreadable file for a look instead of overwriting it with the next write
      stream.close();
      std::error_code ignored;
      std::filesystem::rename(file, file + ".corrupt", ignored);
      LOG_W("[Save] %s could not be read (%s); starting empty, the old file is kept as save.json.corrupt", file.c_str(),
            error.what());
    }
  }

  template <typename T> void store(std::string_view key, T &&value) {
    load();
    values[std::string(key)] = std::forward<T>(value);
    dirty = true;
  }

  const nlohmann::json *find(std::string_view key) {
    load();
    auto it = values.find(std::string(key));
    return it == values.end() ? nullptr : &*it;
  }
};

SaveData::SaveData() : m_impl(std::make_unique<Impl>()) {}
SaveData::~SaveData() = default;

void SaveData::setGameName(std::string_view name) {
  Impl &impl = *m_impl;
  if (impl.gameName == name)
    return;
  impl.gameName = std::string(name);
  impl.path.clear();
  impl.loaded = false;
  impl.dirty = false;
}

void SaveData::setInMemory(bool inMemory) {
  Impl &impl = *m_impl;
  impl.inMemory = inMemory;
  impl.loaded = false;
  impl.dirty = false;
}

void SaveData::setFolder(const std::string &folder) {
  Impl &impl = *m_impl;
  std::error_code ignored;
  std::filesystem::create_directories(folder, ignored);
  impl.path = (std::filesystem::path(folder) / "save.json").generic_string();
  impl.inMemory = false;
  impl.loaded = false;
  impl.dirty = false;
}

std::string SaveData::getPath() { return m_impl->inMemory ? std::string() : m_impl->filePath(); }

void SaveData::set(std::string_view key, double value) { m_impl->store(key, value); }
void SaveData::set(std::string_view key, int value) { m_impl->store(key, value); }
void SaveData::set(std::string_view key, bool value) { m_impl->store(key, value); }
void SaveData::set(std::string_view key, std::string_view value) { m_impl->store(key, std::string(value)); }
void SaveData::set(std::string_view key, const char *value) { m_impl->store(key, std::string(value)); }
void SaveData::setJson(std::string_view key, const nlohmann::json &value) { m_impl->store(key, value); }

double SaveData::getNumber(std::string_view key, double fallback) {
  const nlohmann::json *value = m_impl->find(key);
  return value && value->is_number() ? value->get<double>() : fallback;
}

bool SaveData::getBool(std::string_view key, bool fallback) {
  const nlohmann::json *value = m_impl->find(key);
  return value && value->is_boolean() ? value->get<bool>() : fallback;
}

std::string SaveData::getString(std::string_view key, const std::string &fallback) {
  const nlohmann::json *value = m_impl->find(key);
  return value && value->is_string() ? value->get<std::string>() : fallback;
}

nlohmann::json SaveData::getJson(std::string_view key) {
  const nlohmann::json *value = m_impl->find(key);
  return value ? *value : nlohmann::json();
}

bool SaveData::has(std::string_view key) { return m_impl->find(key) != nullptr; }

void SaveData::remove(std::string_view key) {
  Impl &impl = *m_impl;
  impl.load();
  if (impl.values.erase(std::string(key)) > 0)
    impl.dirty = true;
}

void SaveData::clear() {
  Impl &impl = *m_impl;
  impl.load();
  if (!impl.values.empty())
    impl.dirty = true;
  impl.values = nlohmann::json::object();
}

bool SaveData::write() {
  Impl &impl = *m_impl;
  if (impl.inMemory)
    return true;
  impl.load(); // so a write before any read does not replace the file with an empty one
  const std::string &file = impl.filePath();
  if (file.empty())
    return false;
  const std::string temporary = file + ".tmp";
  {
    std::ofstream stream(temporary, std::ios::trunc);
    stream << impl.values.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) << '\n';
    stream.flush();
    if (!stream) {
      LOG_W("[Save] Could not write %s", temporary.c_str());
      return false;
    }
  }
  // Replaces the old file in one step. On Windows the rename can be refused for a moment while a virus scanner or the
  // indexer holds the file just written, so it is tried a few times.
  std::error_code error;
  for (int attempt = 0; attempt < 10; ++attempt) {
    std::filesystem::rename(temporary, file, error);
    if (!error)
      break;
    std::this_thread::sleep_for(std::chrono::milliseconds(5 * (attempt + 1)));
  }
  if (error) {
    LOG_W("[Save] Could not replace %s: %s", file.c_str(), error.message().c_str());
    return false;
  }
  impl.dirty = false;
  return true;
}

void SaveData::writeIfChanged() {
  if (m_impl->dirty)
    write();
}
