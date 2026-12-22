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
#include "components/trail.h"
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

namespace {
// A property of a component handle that reads and writes a plain member (see ComponentRef in luaBindings.h)
template <typename Component, typename Value> auto field(Value Component::*member) {
  return sol::property([member](const ComponentRef<Component> &ref) -> Value { return ref.get().*member; },
                       [member](const ComponentRef<Component> &ref, const Value &value) { ref.get().*member = value; });
}
} // namespace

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

  // The components an entity hands out (entity.transform, .light, .particles) are ComponentRef handles that find the
  // component again at every field read or write (see luaBindings.h): `field` is a plain member of the component.
  // Vectors read as copies, as entity.position does: assign the whole vec3 to change one.
  lua.new_usertype<ComponentRef<Transform>>("Transform", sol::no_constructor, "position", field(&Transform::position),
                                            "rotation", field(&Transform::rotation), "scale",
                                            field(&Transform::scale));
  static constexpr const char *kFlickers[] = {"none", "torch", "pulse", "faulty", "script"}; // as LightFlicker
  lua.new_usertype<ComponentRef<Light>>("Light", sol::no_constructor, "color", field(&Light::color), "intensity",
                                        field(&Light::intensity), "range", field(&Light::range), "mode",
                                        sol::property(
                                            [](const ComponentRef<Light> &light) {
                                              const LightMode mode = light.get().mode;
                                              return mode == LightMode::Mixed   ? "mixed"
                                                     : mode == LightMode::Baked ? "baked"
                                                                                : "realtime";
                                            },
                                            [](const ComponentRef<Light> &light, const std::string &mode) {
                                              if (mode != "mixed" && mode != "realtime" && mode != "baked")
                                                throw sol::error("light.mode is \"realtime\", \"mixed\" or \"baked\"");
                                              light.get().mode = mode == "mixed"   ? LightMode::Mixed
                                                                 : mode == "baked" ? LightMode::Baked
                                                                                   : LightMode::Realtime;
                                            }),
                                        "flicker",
                                        sol::property(
                                            [](const ComponentRef<Light> &light) {
                                              return kFlickers[static_cast<size_t>(light.get().flicker)];
                                            },
                                            [](const ComponentRef<Light> &light, const std::string &flicker) {
                                              for (size_t i = 0; i < std::size(kFlickers); ++i)
                                                if (flicker == kFlickers[i]) {
                                                  light.get().flicker = static_cast<LightFlicker>(i);
                                                  return;
                                                }
                                              throw sol::error("light.flicker is \"none\", \"torch\", \"pulse\", "
                                                               "\"faulty\" or \"script\"");
                                            }),
                                        "flickerSpeed", field(&Light::flickerSpeed), "flickerAmount",
                                        field(&Light::flickerAmount), "dimmer", field(&Light::dimmer));

  // The ParticleEmitter of an entity (entity.particles). Colors are a vec3 and an alpha apart, like the other colors
  // in Lua, so setting `startColor` keeps the alpha the file gave it.
  using Emitter = ComponentRef<ParticleEmitter>;
  const auto rgb = [](glm::vec4 ParticleEmitter::*member) {
    return sol::property([member](const Emitter &e) { return glm::vec3(e.get().*member); },
                         [member](const Emitter &e, const glm::vec3 &color) {
                           e.get().*member = glm::vec4(color, (e.get().*member).a);
                         });
  };
  const auto alpha = [](glm::vec4 ParticleEmitter::*member) {
    return sol::property([member](const Emitter &e) { return (e.get().*member).a; },
                         [member](const Emitter &e, float a) { (e.get().*member).a = a; });
  };
  lua.new_usertype<Emitter>(
      "ParticleEmitter", sol::no_constructor, "active", field(&ParticleEmitter::active), "emitRate",
      field(&ParticleEmitter::emitRate), "lifetime", field(&ParticleEmitter::particleLifetime), "speed",
      field(&ParticleEmitter::speed), "speedVariance", field(&ParticleEmitter::speedVariance), "size",
      field(&ParticleEmitter::size), "sizeDecay", field(&ParticleEmitter::sizeDecay), "gravity",
      field(&ParticleEmitter::gravity), "startColor", rgb(&ParticleEmitter::startColor), "startAlpha",
      alpha(&ParticleEmitter::startColor), "endColor", rgb(&ParticleEmitter::endColor), "endAlpha",
      alpha(&ParticleEmitter::endColor), "direction", field(&ParticleEmitter::emitDirection), "offset",
      field(&ParticleEmitter::offset), "spread", field(&ParticleEmitter::spread), "maxParticles",
      field(&ParticleEmitter::maxParticles), "additive", field(&ParticleEmitter::additiveBlending), "friction",
      field(&ParticleEmitter::friction), "radius", field(&ParticleEmitter::sphereRadius), "surfaceOnly",
      field(&ParticleEmitter::sphereSurfaceOnly), "innerRadius", field(&ParticleEmitter::ringInnerRadius),
      "outerRadius", field(&ParticleEmitter::ringOuterRadius), "thickness", field(&ParticleEmitter::ringThickness),
      "halfExtents", field(&ParticleEmitter::boxHalfExtents), "shape",
      sol::property(
          [](const Emitter &e) {
            static const char *names[] = {"cone", "sphere", "box", "ring"};
            return std::string(names[static_cast<int>(e.get().emissionShape)]);
          },
          [](const Emitter &e, const std::string &name) {
            ParticleEmitter &emitter = e.get();
            if (name == "cone")
              emitter.emissionShape = EmissionShape::Cone;
            else if (name == "sphere")
              emitter.emissionShape = EmissionShape::Sphere;
            else if (name == "box")
              emitter.emissionShape = EmissionShape::Box;
            else if (name == "ring")
              emitter.emissionShape = EmissionShape::Ring;
            else
              throw sol::error("particles.shape is \"cone\", \"sphere\", \"box\" or \"ring\", not \"" + name + "\"");
          }),
      "count", sol::readonly_property([](const Emitter &e) { return static_cast<int>(e.get().particles.size()); }));

  // The Trail of an entity (entity.trail), its colors like the emitter's
  using Ribbon = ComponentRef<Trail>;
  const auto trailRgb = [](glm::vec4 Trail::*member) {
    return sol::property([member](const Ribbon &t) { return glm::vec3(t.get().*member); },
                         [member](const Ribbon &t, const glm::vec3 &color) {
                           t.get().*member = glm::vec4(color, (t.get().*member).a);
                         });
  };
  const auto trailAlpha = [](glm::vec4 Trail::*member) {
    return sol::property([member](const Ribbon &t) { return (t.get().*member).a; },
                         [member](const Ribbon &t, float a) { (t.get().*member).a = a; });
  };
  lua.new_usertype<Ribbon>(
      "Trail", sol::no_constructor, "active", field(&Trail::active), "start", field(&Trail::start), "tip",
      field(&Trail::tip), "lifetime", field(&Trail::lifetime), "startColor", trailRgb(&Trail::startColor), "startAlpha",
      trailAlpha(&Trail::startColor), "endColor", trailRgb(&Trail::endColor), "endAlpha", trailAlpha(&Trail::endColor),
      "additive", field(&Trail::additive), "count",
      sol::readonly_property([](const Ribbon &t) { return static_cast<int>(t.get().points.size()); }));
}
