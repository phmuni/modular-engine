// Save games in slots: JSON in memory, slot_<n>.json next to save.json on disk.

#include "engine/gameProgress.h"

#include "foundation/engineName.h"
#include "foundation/logger.h"
#include "systems/scene/saveData.h"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <regex>
#include <thread>

namespace {
constexpr const char *kFormat = "keep-save";
constexpr int kVersion = 1;

nlohmann::json emptySlot() {
  return {{"format", kFormat},
          {"version", kVersion},
          {"values", nlohmann::json::object()},
          {"scenes", nlohmann::json::object()},
          {"playTime", 0.0}};
}

bool contains(const nlohmann::json &list, const std::string &id) {
  return list.is_array() && std::find(list.begin(), list.end(), id) != list.end();
}

void addOnce(nlohmann::json &list, const std::string &id) {
  if (!list.is_array())
    list = nlohmann::json::array();
  if (!contains(list, id))
    list.push_back(id);
}

void eraseFrom(nlohmann::json &list, const std::string &id) {
  if (!list.is_array())
    return;
  list.erase(std::remove(list.begin(), list.end(), id), list.end());
}

// A slot file that holds what this engine writes; anything else is treated as missing parts
void normalize(nlohmann::json &slot) {
  if (!slot.is_object())
    slot = emptySlot();
  if (!slot.contains("values") || !slot["values"].is_object())
    slot["values"] = nlohmann::json::object();
  if (!slot.contains("scenes") || !slot["scenes"].is_object())
    slot["scenes"] = nlohmann::json::object();
  if (!slot.contains("playTime") || !slot["playTime"].is_number())
    slot["playTime"] = 0.0;
}

double now() {
  using namespace std::chrono;
  return duration_cast<duration<double>>(system_clock::now().time_since_epoch()).count();
}
} // namespace

struct GameProgress::Impl {
  SaveData &saveData;
  int slot = 0;
  nlohmann::json data = emptySlot();
  bool dirty = false;
  std::map<int, nlohmann::json> memory; // the slots written while there is no folder (deterministic runs)

  explicit Impl(SaveData &saveData) : saveData(saveData) {}

  // The folder save.json is in, empty while saved data stays in memory
  std::filesystem::path folder() const {
    const std::string path = saveData.getPath();
    return path.empty() ? std::filesystem::path() : std::filesystem::path(path).parent_path();
  }

  std::filesystem::path fileOf(int number) const {
    const std::filesystem::path dir = folder();
    return dir.empty() ? dir : dir / ("slot_" + std::to_string(number) + ".json");
  }

  nlohmann::json read(int number) {
    if (number < 1)
      return emptySlot();
    const std::filesystem::path file = fileOf(number);
    if (file.empty()) {
      auto found = memory.find(number);
      return found == memory.end() ? emptySlot() : found->second;
    }
    std::ifstream stream(file);
    if (!stream)
      return emptySlot(); // a new slot
    try {
      nlohmann::json parsed = nlohmann::json::parse(stream);
      if (!parsed.is_object() || !parsed.contains("format") || !parsed["format"].is_string() ||
          !EngineName::isFormat(parsed["format"].get<std::string>(), "save"))
        throw std::runtime_error("not a save slot");
      normalize(parsed);
      return parsed;
    } catch (const std::exception &error) {
      stream.close();
      std::error_code ignored;
      std::filesystem::rename(file, file.string() + ".corrupt", ignored);
      LOG_W("[Save] %s could not be read (%s); the slot starts empty, the old file is kept as .corrupt",
            file.generic_string().c_str(), error.what());
      return emptySlot();
    }
  }

  nlohmann::json &sceneEntry(const std::string &scene) {
    nlohmann::json &entry = data["scenes"][scene];
    if (!entry.is_object())
      entry = nlohmann::json::object();
    return entry;
  }

  const nlohmann::json *findScene(const std::string &scene) const {
    const nlohmann::json &scenes = data["scenes"];
    auto found = scenes.find(scene);
    return found == scenes.end() || !found->is_object() ? nullptr : &*found;
  }
};

GameProgress::GameProgress(SaveData &saveData) : m_impl(std::make_unique<Impl>(saveData)) {}
GameProgress::~GameProgress() = default;

bool GameProgress::useSlot(int slot) {
  Impl &impl = *m_impl;
  if (slot < 1) {
    LOG_W("[Save] useSlot(%d): slots are numbered from 1", slot);
    return false;
  }
  if (slot == impl.slot)
    return true;
  impl.slot = slot;
  impl.data = impl.read(slot);
  impl.dirty = false;
  return true;
}

int GameProgress::slot() const { return m_impl->slot; }

std::vector<SaveSlotInfo> GameProgress::slots() const {
  const Impl &impl = *m_impl;
  std::vector<SaveSlotInfo> result;
  // What the slot says of itself; a field of the wrong type (an edited file) reads as missing
  auto describe = [](int number, const nlohmann::json &slot) {
    const auto numberOf = [&slot](const char *key) {
      const auto found = slot.find(key);
      return found != slot.end() && found->is_number() ? found->get<double>() : 0.0;
    };
    SaveSlotInfo info;
    info.slot = number;
    const auto scene = slot.find("scene");
    info.scene = scene != slot.end() && scene->is_string() ? scene->get<std::string>() : std::string();
    info.savedAt = numberOf("savedAt");
    info.playTime = numberOf("playTime");
    return info;
  };
  const std::filesystem::path dir = impl.folder();
  if (dir.empty()) {
    for (const auto &[number, slot] : impl.memory)
      result.push_back(describe(number, slot));
    return result;
  }
  static const std::regex name(R"(slot_([0-9]+)\.json)");
  std::error_code error;
  std::filesystem::directory_iterator it(dir, error), end;
  for (; !error && it != end; it.increment(error)) { // the non-throwing increment: a folder that changes underneath
    const std::filesystem::directory_entry &entry = *it;
    std::smatch match;
    const std::string file = entry.path().filename().string();
    std::error_code kind;
    if (!entry.is_regular_file(kind) || !std::regex_match(file, match, name))
      continue;
    int number = 0;
    try {
      number = std::stoi(match[1].str());
    } catch (const std::exception &) {
      continue; // too long a number to be one of ours
    }
    if (number < 1)
      continue;
    std::ifstream stream(entry.path());
    const nlohmann::json slot = nlohmann::json::parse(stream, nullptr, false);
    const auto format = slot.is_object() ? slot.find("format") : slot.end();
    if (slot.is_discarded() || !slot.is_object() || format == slot.end() || !format->is_string() ||
        !EngineName::isFormat(format->get<std::string>(), "save"))
      continue;
    result.push_back(describe(number, slot));
  }
  std::sort(result.begin(), result.end(), [](const SaveSlotInfo &a, const SaveSlotInfo &b) { return a.slot < b.slot; });
  return result;
}

bool GameProgress::deleteSlot(int slot) {
  Impl &impl = *m_impl;
  if (slot < 1)
    return false;
  bool existed = false;
  const std::filesystem::path file = impl.fileOf(slot);
  if (file.empty()) {
    existed = impl.memory.erase(slot) > 0;
  } else {
    std::error_code error;
    existed = std::filesystem::remove(file, error);
    if (error) {
      LOG_W("[Save] Could not delete %s: %s", file.generic_string().c_str(), error.message().c_str());
      return false;
    }
  }
  if (slot == impl.slot) {
    impl.data = emptySlot();
    impl.dirty = false;
  }
  return existed;
}

void GameProgress::reopen(int slot) {
  m_impl->slot = slot < 1 ? 0 : slot;
  reload();
}

void GameProgress::reload() {
  Impl &impl = *m_impl;
  impl.data = impl.read(impl.slot);
  impl.dirty = false;
}

void GameProgress::set(const std::string &key, const nlohmann::json &value) {
  if (value.is_null()) {
    remove(key);
    return;
  }
  m_impl->data["values"][key] = value;
  m_impl->dirty = true;
}

nlohmann::json GameProgress::get(const std::string &key) const {
  const nlohmann::json &values = m_impl->data["values"];
  auto found = values.find(key);
  return found == values.end() ? nlohmann::json() : *found;
}

bool GameProgress::has(const std::string &key) const { return m_impl->data["values"].contains(key); }

void GameProgress::remove(const std::string &key) {
  if (m_impl->data["values"].erase(key) > 0)
    m_impl->dirty = true;
}

void GameProgress::markDestroyed(const std::string &scene, const std::string &id, bool respawns) {
  if (scene.empty() || id.empty())
    return;
  nlohmann::json &entry = m_impl->sceneEntry(scene);
  addOnce(entry["destroyed"], id);
  if (respawns)
    addOnce(entry["respawn"], id);
  m_impl->dirty = true;
}

bool GameProgress::isDestroyed(const std::string &scene, const std::string &id) const {
  const nlohmann::json *entry = m_impl->findScene(scene);
  return entry && entry->contains("destroyed") && contains((*entry)["destroyed"], id);
}

std::vector<std::string> GameProgress::destroyedIn(const std::string &scene) const {
  std::vector<std::string> ids;
  const nlohmann::json *entry = m_impl->findScene(scene);
  if (entry && entry->contains("destroyed") && (*entry)["destroyed"].is_array())
    for (const nlohmann::json &id : (*entry)["destroyed"])
      if (id.is_string())
        ids.push_back(id.get<std::string>());
  return ids;
}

void GameProgress::setState(const std::string &scene, const std::string &id, bool respawns, const std::string &key,
                            const nlohmann::json &value) {
  if (scene.empty() || id.empty())
    return;
  nlohmann::json &entry = m_impl->sceneEntry(scene);
  nlohmann::json &states = entry["state"];
  if (!states.is_object())
    states = nlohmann::json::object();
  if (value.is_null()) {
    auto found = states.find(id);
    if (found == states.end() || !found->is_object() || found->erase(key) == 0)
      return;
    if (found->empty())
      states.erase(found);
  } else {
    nlohmann::json &state = states[id];
    if (!state.is_object())
      state = nlohmann::json::object();
    state[key] = value;
    if (respawns)
      addOnce(entry["respawn"], id);
  }
  m_impl->dirty = true;
}

nlohmann::json GameProgress::state(const std::string &scene, const std::string &id, const std::string &key) const {
  const nlohmann::json *entry = m_impl->findScene(scene);
  if (!entry || !entry->contains("state"))
    return nullptr;
  const nlohmann::json &states = (*entry)["state"];
  auto found = states.find(id);
  if (found == states.end() || !found->is_object())
    return nullptr;
  auto value = found->find(key);
  return value == found->end() ? nlohmann::json() : *value;
}

void GameProgress::respawn() {
  for (auto &[scene, entry] : m_impl->data["scenes"].items()) {
    (void)scene;
    if (!entry.is_object() || !entry.contains("respawn"))
      continue;
    const nlohmann::json ids = entry["respawn"];
    for (const nlohmann::json &id : ids) {
      if (!id.is_string())
        continue;
      if (entry.contains("destroyed"))
        eraseFrom(entry["destroyed"], id.get<std::string>());
      if (entry.contains("state") && entry["state"].is_object())
        entry["state"].erase(id.get<std::string>());
    }
    entry.erase("respawn");
    m_impl->dirty = true;
  }
}

void GameProgress::addPlayTime(double seconds) {
  if (seconds <= 0.0)
    return;
  nlohmann::json &time = m_impl->data["playTime"];
  time = (time.is_number() ? time.get<double>() : 0.0) + seconds;
  // Not a change of its own: time passes in every frame, and a slot is not rewritten for that alone
}

double GameProgress::playTime() const { return m_impl->data.value("playTime", 0.0); }

bool GameProgress::write(const std::string &scene) {
  Impl &impl = *m_impl;
  if (impl.slot < 1)
    return false;
  impl.data["format"] = kFormat;
  impl.data["version"] = kVersion;
  impl.data["scene"] = scene;
  impl.data["savedAt"] = now();
  const std::filesystem::path file = impl.fileOf(impl.slot);
  if (file.empty()) {
    impl.memory[impl.slot] = impl.data;
    impl.dirty = false;
    return true;
  }
  std::error_code error;
  std::filesystem::create_directories(file.parent_path(), error);
  const std::filesystem::path temporary = file.string() + ".tmp";
  {
    std::ofstream stream(temporary, std::ios::trunc);
    stream << impl.data.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) << '\n';
    stream.flush();
    if (!stream) {
      LOG_W("[Save] Could not write %s", temporary.generic_string().c_str());
      stream.close();
      std::filesystem::remove(temporary, error);
      return false;
    }
  }
  for (int attempt = 0; attempt < 10; ++attempt) { // see SaveData::write: Windows may hold the file a moment
    std::filesystem::rename(temporary, file, error);
    if (!error)
      break;
    std::this_thread::sleep_for(std::chrono::milliseconds(5 * (attempt + 1)));
  }
  if (error) {
    LOG_W("[Save] Could not replace %s: %s", file.generic_string().c_str(), error.message().c_str());
    std::error_code ignored;
    std::filesystem::remove(temporary, ignored);
    return false;
  }
  impl.dirty = false;
  return true;
}

void GameProgress::writeIfChanged(const std::string &scene) {
  if (m_impl->dirty)
    write(scene);
}

bool GameProgress::isDirty() const { return m_impl->dirty; }

const nlohmann::json &GameProgress::data() const { return m_impl->data; }
