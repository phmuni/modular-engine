#pragma once
// What RmlUi reads its files and says its warnings through. Both have something more while the editor's preview loads
// a document: texts that are not on the disk yet, and somewhere else for the warnings to go.

#include <RmlUi/Core/FileInterface.h>
#include <RmlUi_Platform_SDL.h>
#include <map>
#include <string>
#include <vector>

class UiFiles final : public Rml::FileInterface {
public:
  // By path; read in place of the files until the next call
  void setTexts(const std::map<std::string, std::string> &texts);

  Rml::FileHandle Open(const Rml::String &path) override;
  void Close(Rml::FileHandle file) override;
  size_t Read(void *buffer, size_t size, Rml::FileHandle file) override;
  bool Seek(Rml::FileHandle file, long offset, int origin) override;
  size_t Tell(Rml::FileHandle file) override;
  size_t Length(Rml::FileHandle file) override;

private:
  std::map<std::string, std::string> m_texts;
};

class UiLog final : public SystemInterface_SDL {
public:
  using SystemInterface_SDL::SystemInterface_SDL;

  // The engine's time rather than the wall clock, so animations follow fixed-step runs too
  double GetElapsedTime() override { return clock; }
  double clock = 0.0;

  // Into the engine's log, or into `taken` while it is set
  bool LogMessage(Rml::Log::Type type, const Rml::String &message) override;
  std::vector<std::string> *taken = nullptr;
};
