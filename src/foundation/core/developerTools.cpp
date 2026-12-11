#include "foundation/core/developerTools.h"

namespace {
#ifdef MODULAR_ENGINE_NO_DEVELOPER_TOOLS
bool s_enabled = false;
#else
bool s_enabled = true;
#endif
} // namespace

namespace DeveloperTools {
bool enabled() { return s_enabled; }
void setEnabled(bool enabled) { s_enabled = enabled; }
} // namespace DeveloperTools
