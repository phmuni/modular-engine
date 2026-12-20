// Minimal logging API for the engine
#pragma once

#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace Logger {
enum class Level { Debug = 0, Info, Warn, Error, Fatal };

void setLevel(Level lvl);
Level getLevel();

// Logging printf-like.
void log(Level lvl, const char *file, int line, const char *fmt, ...);
void vlog(Level lvl, const char *file, int line, const char *fmt, va_list args);

// The last lines logged (up to kRecentLines), numbered from 1 in the order they were written: what the editor's MCP
// server gives an assistant (get_log, and what a run_lua printed)
struct Line {
  uint64_t sequence = 0;
  Level level = Level::Info;
  std::string text; // the message, without the date, level and source line
};
constexpr size_t kRecentLines = 1000;
// The lines after `after` (0: all kept), at least `minLevel`, oldest first; past `limit`, the newest `limit` of them
// (after 0) or the first `limit` after `after` (to page through them)
std::vector<Line> recent(uint64_t after = 0, Level minLevel = Level::Debug, size_t limit = kRecentLines);
uint64_t lastSequence(); // the number of the last line written (0: none yet)

} // namespace Logger

// Macros
#define LOG_D(fmt, ...) Logger::log(Logger::Level::Debug, __FILE__, __LINE__, fmt, ##__VA_ARGS__)
#define LOG_I(fmt, ...) Logger::log(Logger::Level::Info, __FILE__, __LINE__, fmt, ##__VA_ARGS__)
#define LOG_W(fmt, ...) Logger::log(Logger::Level::Warn, __FILE__, __LINE__, fmt, ##__VA_ARGS__)
#define LOG_E(fmt, ...) Logger::log(Logger::Level::Error, __FILE__, __LINE__, fmt, ##__VA_ARGS__)
#define LOG_F(fmt, ...) Logger::log(Logger::Level::Fatal, __FILE__, __LINE__, fmt, ##__VA_ARGS__)
