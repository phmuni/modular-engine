#pragma once
// The developer's tools: the editor (F2), the engine's keys (F1 to F10, F12, Right Alt), the script error banner, the
// engine's command line options (--script, --benchmark, --edit...), scripts and animation graphs loaded again when
// their files change, and what the log says besides warnings and errors. On while a game is made; off in a game
// exported for players (the launcher's Export), which has only the keys it binds.
//
// Off from the start in a build with KEEP_DEVELOPER_TOOLS=OFF (CMake), as an exported C++ game is, and in the runner an
// exported Lua game gets; project.json's "developerTools": false turns them off too. Set before the command line is
// read (Engine::parseCommandLine).

namespace DeveloperTools {
bool enabled();
void setEnabled(bool enabled);
} // namespace DeveloperTools
