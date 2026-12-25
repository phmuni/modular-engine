#include "systems/ui/uiFiles.h"

#include "foundation/logger.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace fs = std::filesystem;

namespace {
struct OpenFile {
  std::string text;
  size_t at = 0;
};
OpenFile &fileOf(Rml::FileHandle handle) { return *reinterpret_cast<OpenFile *>(handle); }

std::string keyOf(const std::string &path) { return fs::u8path(path).lexically_normal().generic_u8string(); }
} // namespace

void UiFiles::setTexts(const std::map<std::string, std::string> &texts) {
  m_texts.clear();
  for (const auto &[path, text] : texts)
    m_texts[keyOf(path)] = text;
}

Rml::FileHandle UiFiles::Open(const Rml::String &path) {
  if (const auto text = m_texts.find(keyOf(path)); text != m_texts.end())
    return reinterpret_cast<Rml::FileHandle>(new OpenFile{text->second});
  std::ifstream in(fs::u8path(path), std::ios::binary);
  if (!in)
    return 0;
  std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  return reinterpret_cast<Rml::FileHandle>(new OpenFile{std::move(text)});
}

void UiFiles::Close(Rml::FileHandle file) { delete &fileOf(file); }

size_t UiFiles::Read(void *buffer, size_t size, Rml::FileHandle handle) {
  OpenFile &file = fileOf(handle);
  const size_t count = std::min(size, file.text.size() - file.at);
  std::memcpy(buffer, file.text.data() + file.at, count);
  file.at += count;
  return count;
}

bool UiFiles::Seek(Rml::FileHandle handle, long offset, int origin) {
  OpenFile &file = fileOf(handle);
  const long base = origin == SEEK_SET   ? 0
                    : origin == SEEK_CUR ? static_cast<long>(file.at)
                                         : static_cast<long>(file.text.size());
  if (base + offset < 0 || base + offset > static_cast<long>(file.text.size()))
    return false;
  file.at = static_cast<size_t>(base + offset);
  return true;
}

size_t UiFiles::Tell(Rml::FileHandle file) { return fileOf(file).at; }
size_t UiFiles::Length(Rml::FileHandle file) { return fileOf(file).text.size(); }

bool UiLog::LogMessage(Rml::Log::Type type, const Rml::String &message) {
  const bool error = type == Rml::Log::LT_ERROR || type == Rml::Log::LT_ASSERT;
  const bool warning = type == Rml::Log::LT_WARNING;
  if (taken && (error || warning))
    taken->push_back(message);
  else if (error)
    LOG_E("[GameUI] %s", message.c_str());
  else if (warning)
    LOG_W("[GameUI] %s", message.c_str());
  else
    LOG_D("[GameUI] %s", message.c_str());
  return true;
}
