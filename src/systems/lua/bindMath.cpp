// Lua bindings: vec3 and the small value types (Transform, Light).
// A binding only converts types and calls the C++ game API: see the rule at the top of luaBindings.h.

#include <sol/sol.hpp> // SOL_ALL_SAFETIES_ON comes from the build, the same for every file that includes sol2

#include "systems/lua/luaBindings.h"

#include "components/animator.h"
#include "components/camera.h"
#include "components/characterController.h"
#include "components/hidden.h"
#include "components/light.h"
#include "components/particleEmitter.h"
#include "components/model.h"
#include "components/name.h"
#include "components/rigidBody.h"
#include "components/script.h"
#include "components/transform.h"
#include "foundation/core/config.h"
#include "foundation/core/engine.h"
#include "foundation/core/gameEntity.h"
#include "foundation/core/logger.h"
#include "systems/inputSystem.h"
#include "systems/navigationSystem.h"
#include "systems/physicsSystem.h"
#include "systems/playerSettings.h"
#include "systems/renderSystem.h"
#include "systems/saveData.h"
#include <RmlUi/Core.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <stdexcept>
#include <optional>
#include <tuple>
#include <nlohmann/json.hpp>
#include <unordered_map>
#include <variant>
#include <vector>

void LuaBindings::bindMath() {
  lua.new_usertype<glm::vec3>(
      "vec3",
      sol::call_constructor,
      sol::factories([] { return glm::vec3(0.0f); }, [](float v) { return glm::vec3(v); },
                     [](float x, float y, float z) { return glm::vec3(x, y, z); }),
      "x", &glm::vec3::x, "y", &glm::vec3::y, "z", &glm::vec3::z,
      sol::meta_function::addition, [](const glm::vec3 &a, const glm::vec3 &b) { return a + b; },
      sol::meta_function::subtraction, [](const glm::vec3 &a, const glm::vec3 &b) { return a - b; },
      sol::meta_function::multiplication,
      sol::overload([](const glm::vec3 &a, float s) { return a * s; },
                    [](float s, const glm::vec3 &a) { return a * s; },
                    [](const glm::vec3 &a, const glm::vec3 &b) { return a * b; }),
      sol::meta_function::division, [](const glm::vec3 &a, float s) { return a / s; },
      sol::meta_function::unary_minus, [](const glm::vec3 &a) { return -a; },
      sol::meta_function::equal_to, [](const glm::vec3 &a, const glm::vec3 &b) { return a == b; },
      sol::meta_function::to_string,
      [](const glm::vec3 &v) {
        char text[96];
        std::snprintf(text, sizeof(text), "vec3(%.3f, %.3f, %.3f)", v.x, v.y, v.z);
        return std::string(text);
      },
      "length", [](const glm::vec3 &v) { return glm::length(v); },
      "normalized",
      [](const glm::vec3 &v) {
        const float length = glm::length(v);
        return length > 0.0f ? v / length : v;
      },
      "dot", [](const glm::vec3 &a, const glm::vec3 &b) { return glm::dot(a, b); },
      "cross", [](const glm::vec3 &a, const glm::vec3 &b) { return glm::cross(a, b); },
      "distance", [](const glm::vec3 &a, const glm::vec3 &b) { return glm::distance(a, b); },
      "lerp", [](const glm::vec3 &a, const glm::vec3 &b, float t) { return glm::mix(a, b, t); });

  lua.new_usertype<Transform>("Transform", sol::no_constructor, "position", &Transform::position, "rotation",
                              &Transform::rotation, "scale", &Transform::scale);
  lua.new_usertype<Light>("Light", sol::no_constructor, "color", &Light::color, "intensity", &Light::intensity,
                         "range", &Light::range);

  // The ParticleEmitter of an entity (entity.particles). Colors are a vec3 and an alpha apart, like the other colors
  // in Lua, so setting `startColor` keeps the alpha the file gave it.
  const auto rgb = [](glm::vec4 ParticleEmitter::*field) {
    return sol::property([field](const ParticleEmitter &e) { return glm::vec3(e.*field); },
                         [field](ParticleEmitter &e, const glm::vec3 &color) {
                           e.*field = glm::vec4(color, (e.*field).a);
                         });
  };
  const auto alpha = [](glm::vec4 ParticleEmitter::*field) {
    return sol::property([field](const ParticleEmitter &e) { return (e.*field).a; },
                         [field](ParticleEmitter &e, float a) { (e.*field).a = a; });
  };
  lua.new_usertype<ParticleEmitter>(
      "ParticleEmitter", sol::no_constructor, "active", &ParticleEmitter::active, "emitRate",
      &ParticleEmitter::emitRate, "lifetime", &ParticleEmitter::particleLifetime, "speed", &ParticleEmitter::speed, "speedVariance",
      &ParticleEmitter::speedVariance, "size", &ParticleEmitter::size, "sizeDecay", &ParticleEmitter::sizeDecay,
      "gravity", &ParticleEmitter::gravity, "startColor", rgb(&ParticleEmitter::startColor), "startAlpha",
      alpha(&ParticleEmitter::startColor), "endColor", rgb(&ParticleEmitter::endColor), "endAlpha",
      alpha(&ParticleEmitter::endColor), "direction", &ParticleEmitter::emitDirection, "offset",
      &ParticleEmitter::offset,
      "spread", &ParticleEmitter::spread, "maxParticles", &ParticleEmitter::maxParticles, "additive",
      &ParticleEmitter::additiveBlending, "friction", &ParticleEmitter::friction, "radius",
      &ParticleEmitter::sphereRadius, "surfaceOnly", &ParticleEmitter::sphereSurfaceOnly, "innerRadius",
      &ParticleEmitter::ringInnerRadius, "outerRadius", &ParticleEmitter::ringOuterRadius, "thickness",
      &ParticleEmitter::ringThickness, "halfExtents", &ParticleEmitter::boxHalfExtents, "shape",
      sol::property(
          [](const ParticleEmitter &e) {
            static const char *names[] = {"cone", "sphere", "box", "ring"};
            return std::string(names[static_cast<int>(e.emissionShape)]);
          },
          [](ParticleEmitter &e, const std::string &name) {
            if (name == "cone")
              e.emissionShape = EmissionShape::Cone;
            else if (name == "sphere")
              e.emissionShape = EmissionShape::Sphere;
            else if (name == "box")
              e.emissionShape = EmissionShape::Box;
            else if (name == "ring")
              e.emissionShape = EmissionShape::Ring;
            else
              throw sol::error("particles.shape is \"cone\", \"sphere\", \"box\" or \"ring\", not \"" + name + "\"");
          }),
      "count", sol::readonly_property([](const ParticleEmitter &e) { return static_cast<int>(e.particles.size()); }));
}
