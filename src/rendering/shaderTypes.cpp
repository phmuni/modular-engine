#include "rendering/shaderTypes.h"
#include <sstream>

namespace shaders {

std::string constants() {
  std::ostringstream lines;
  lines.setf(std::ios::showpoint); // a GLSL float has a point
  const auto define = [&lines](const char *name, auto value) { lines << "#define " << name << ' ' << value << '\n'; };
  define("SHADOW_CASCADES", EngineConfig::SHADOW_CASCADES);
  define("SHADOW_CASCADE_SIZE", EngineConfig::SHADOW_CASCADE_SIZE);
  define("MAX_FOG_STEPS", kMaxFogSteps);
  define("SHADOW_CASCADE_BLEND", EngineConfig::SHADOW_CASCADE_BLEND);
  define("POINT_SHADOW_NEAR", kPointShadowNear);
  define("LIGHT_CORES", 1.0f / EngineConfig::LIGHT_CORE_FRACTION);
  define("CLUSTER_GRID_X", EngineConfig::CLUSTER_GRID_X);
  define("CLUSTER_GRID_Y", EngineConfig::CLUSTER_GRID_Y);
  define("CLUSTER_GRID_Z", EngineConfig::CLUSTER_GRID_Z);
  define("LAMP_HAS_CONE", std::to_string(kLampHasCone) + 'u');
  define("LAMP_HAS_SHADOW", std::to_string(kLampHasShadow) + 'u');
  define("LAMP_NUMBER", std::to_string(kLampHasShadow - 1) + 'u'); // the bits below them
  define("MAX_LIGHT_VOLUMES", kMaxLightVolumes);
  define("MAX_LIGHTMAPS", kMaxLightmaps);
  define("MAX_LIGHT_FLICKERS", kMaxLightFlickers);
  define("TERRAIN_GRID", kTerrainGrid);
  define("IMPOSTOR_VIEWS", kImpostorViews);
  define("IMPOSTOR_PADDING", kImpostorPadding);
  define("UI_STOPS", kUiStops);
  return lines.str();
}

} // namespace shaders
