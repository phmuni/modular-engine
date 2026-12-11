
// State system implementation for managing global states and toggles that affect various aspects of the engine's
// behavior.

#include "systems/stateSystem.h"
#include "foundation/core/config.h"
#include "foundation/core/developerTools.h"

StateSystem::StateSystem() {
  for (int i = 0; i < EngineConfig::DEFAULT_TOGGLES_COUNT; ++i) {
    m_states[EngineConfig::DEFAULT_TOGGLES[i].first] = EngineConfig::DEFAULT_TOGGLES[i].second;
  }
}

bool StateSystem::isToggled(Toggle toggle) const {
  auto it = m_states.find(toggle);
  return it != m_states.end() && it->second;
}

namespace {
// The developer's own panels: not to be opened in a game for players, from a key, a script or the game's code
bool developersOnly(Toggle toggle) {
  return !DeveloperTools::enabled() &&
         (toggle == Toggle::ShowUI || toggle == Toggle::UIDebugger || toggle == Toggle::ShowProfiler);
}
} // namespace

void StateSystem::setToggle(Toggle toggle, bool value) { m_states[toggle] = value && !developersOnly(toggle); }

void StateSystem::flipToggle(Toggle toggle) { setToggle(toggle, !isToggled(toggle)); }
