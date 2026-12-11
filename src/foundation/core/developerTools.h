#pragma once
// The developer's tools: the editor (F2), the debug keys (F1 to F4, F6 to F10, Right Alt), the script error banner and
// the engine's command line options (--script, --benchmark, --edit...). On while a game is made; off in a game exported
// for players (the launcher's Export), where only F5 (stats) and F12 (a screenshot) are left.
//
// Off from the start in a build with MODULAR_ENGINE_DEVELOPER_TOOLS=OFF (CMake), as an exported C++ game is; the Lua
// runner turns them off when project.json says "developerTools": false. Set before the command line is read
// (Engine::parseCommandLine).

namespace DeveloperTools {
bool enabled();
void setEnabled(bool enabled);
} // namespace DeveloperTools
