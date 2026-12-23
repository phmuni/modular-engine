// Lua bindings: print, wait and the engine table (entities, scenes, window, graphics, sky).
// A binding only converts types and calls the C++ game API: see the rule at the top of luaBindings.h.

#include <sol/sol.hpp> // SOL_ALL_SAFETIES_ON comes from the build, the same for every file that includes sol2

#include "scripting/lua/luaBindings.h"

#include "components/animator.h"
#include "components/camera.h"
#include "components/characterController.h"
#include "components/hidden.h"
#include "components/light.h"
#include "components/model.h"
#include "components/name.h"
#include "components/rigidBody.h"
#include "components/script.h"
#include "components/transform.h"
#include "engine/engine.h"
#include "engine/gameEntity.h"
#include "engine/playerSettings.h"
#include "foundation/config.h"
#include "foundation/logger.h"
#include "systems/app/inputSystem.h"
#include "systems/physics/physicsSystem.h"
#include "systems/render/renderSystem.h"
#include "systems/scene/navigationSystem.h"
#include "systems/scene/saveData.h"
#include <RmlUi/Core.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <stdexcept>
#include <tuple>
#include <unordered_map>
#include <variant>
#include <vector>

void LuaBindings::bindEngine() {
  // print goes to the engine's log
  lua.set_function("print", [](sol::variadic_args args, sol::this_state state) {
    sol::state_view view(state);
    std::string line;
    for (auto arg : args) {
      if (!line.empty())
        line += "  ";
      line += view["tostring"](arg.get<sol::object>()).get<std::string>();
    }
    LOG_I("[Lua] %s", line.c_str());
  });

  // wait(seconds) suspends the coroutine it is called in (see engine.run) for that much game time; wait() until the
  // next frame
  lua.set_function("wait", sol::yielding([](Optional<float> seconds, sol::this_state state) {
                     if (!lua_isyieldable(state.L))
                       throw std::runtime_error(
                           "wait() only works inside a coroutine: engine.run(function() ... end) or "
                           "self:run(function() ... end)");
                     return seconds.value_or(0.0f);
                   }));

  // engine: entities, scenes, the sky
  sol::table api = lua.create_named_table("engine");
  // engine.run(function() ... wait(1) ... end) runs a function that can wait; returns a handle for engine.stop. It
  // lasts across scene loads; use self:run for one that should end with an entity
  api.set_function("run",
                   [this](sol::protected_function function) { return startRoutine(function, -1, "engine.run"); });
  api.set_function("stop", [this](int handle) { stopRoutine(handle); });
  api.set_function("find", [this](const std::string &name) { return entityObject(engine.find(name)); });
  // The entities named so, or with a component ("Model", "Script", a game component's name), by entity number
  api.set_function("findAll", [this](const std::string &name) { return sol::as_table(engine.findAll(name)); });
  // The entities with a tag (self:addTag("enemy"), or tags = {"enemy"} in engine.create), by entity number
  api.set_function("findTagged", [this](const std::string &tag) { return sol::as_table(engine.findTagged(tag)); });
  api.set_function("findWithComponent",
                   [this](const std::string &component) { return sol::as_table(engine.findWithComponent(component)); });
  api.set_function("spawn", [this](const std::string &prefab, Optional<glm::vec3> position,
                                   Optional<glm::vec3> rotation) {
    return entityObject(engine.spawn(prefab, position.value_or(glm::vec3(0.0f)), rotation.value_or(glm::vec3(0.0f))));
  });
  // engine.create("Coin", { model = "models/coin.glb", position = vec3(0, 1, 0), scale = vec3(0.5),
  //                         color = vec3(1, 0.8, 0.2), body = "dynamic", shape = "sphere", script = "scripts/coin.lua"
  //                         })
  // engine.create(name, { model = "box" | "sphere" | "cylinder" | path, position, rotation, scale, color, emission,
  // glow,
  //                       body = "static" | "dynamic" | "kinematic", shape, mass, collision = true, script,
  //                       tags = {"enemy"}, character = { radius = 0.4, height = 1.8 }, components = {"Player"} })
  api.set_function("create", [this](const std::string &name, Optional<sol::table> options) {
    return entityObject(engine.create(name, entityDesc(options)));
  });
  api.set_function("destroy", [](Optional<GameEntity> e) {
    if (e)
      e->destroy();
  });
  api.set_function("loadScene", [this](const std::string &path) { engine.loadScene(path); });
  api.set_function("loadGameLayer", [this](const std::string &path) { return engine.loadGameLayer(path); });
  api.set_function("unloadGameLayer", [this]() { engine.unloadGameLayer(); });
  api.set_function("gameLayerPath", [this]() { return engine.gameLayerPath(); });
  // Several scenes at once: loadSceneAdditive adds a file as a `script` area of the active scene (owned per
  // ScriptOwnership), unloadScene removes one (false if it is not open or the only one); loadedScenes lists
  // the files in the order they were opened, activeScene is the one new entities go to ("" before one was loaded);
  // isLoadingScene is true while a loadScene waits for its models
  api.set_function("loadSceneAdditive", [this](const std::string &path) { ownership().loadSceneAdditive(path); });
  api.set_function("unloadScene", [this](const std::string &path) { return engine.unloadScene(path); });
  api.set_function("loadedScenes", [this]() { return sol::as_table(engine.loadedScenes()); });
  api.set_function("activeScene", [this]() { return engine.activeScene(); });
  api.set_function("setActiveScene", [this](const std::string &path) { return engine.setActiveScene(path); });
  api.set_function("isLoadingScene", [this]() { return engine.isLoadingScene(); });
  api.set_function("isTeleporting", [this]() { return engine.isTeleporting(); });
  api.set_function("sceneLoadProgress", [this]() { return engine.sceneLoadProgress(); });
  // Reads a model on a worker thread so creating it later does not stall a frame
  api.set_function("preload", [this](const std::string &path) { engine.preloadModel(path); });
  // engine.screenshot("shot.bmp", 0, false) saves a BMP of the next frame (after `delay` seconds; quitAfter closes the
  // game)
  api.set_function("screenshot", [this](const std::string &path, Optional<float> delay, Optional<bool> quitAfter) {
    engine.captureScreenshot(path, delay.value_or(0.0f), quitAfter.value_or(false));
  });
  // engine.addDecal{ position = hit.point, normal = hit.normal, texture = "textures/hole.png", size = 0.2 }: the
  // decal's number, or nil when there is no surface there (see DecalOptions)
  api.set_function("addDecal", [this](const sol::table &o) -> sol::optional<int> {
    const std::optional<glm::vec3> position = vectorField(o, "position");
    if (!position)
      throw std::runtime_error("addDecal: position is a vec3");
    DecalOptions options;
    options.position = *position;
    options.normal = vectorField(o, "normal").value_or(options.normal);
    options.texture = fieldOr<std::string>(o, "texture", "");
    options.normalMap = fieldOr<std::string>(o, "normalMap", "");
    options.color = vectorField(o, "color").value_or(options.color);
    options.opacity = fieldOr(o, "opacity", options.opacity);
    options.size = glm::vec2(fieldOr(o, "size", 1.0f));
    if (const sol::optional<float> width = optionalField<float>(o, "width"))
      options.size.x = *width;
    if (const sol::optional<float> height = optionalField<float>(o, "height"))
      options.size.y = *height;
    if (const sol::optional<float> depth = optionalField<float>(o, "depth"))
      options.reach = *depth;
    if (const sol::optional<float> rotation = optionalField<float>(o, "rotation"))
      options.turn = *rotation;
    options.maxAngle = fieldOr(o, "maxAngle", options.maxAngle);
    options.roughness = fieldOr(o, "roughness", options.roughness);
    options.metallic = fieldOr(o, "metallic", options.metallic);
    options.life = fieldOr(o, "life", options.life);
    options.fade = fieldOr(o, "fade", options.fade);
    const std::string blend = fieldOr<std::string>(o, "blend", "lit");
    if (blend != "lit" && blend != "multiply")
      throw std::runtime_error("addDecal: blend is \"lit\" or \"multiply\"");
    options.blend = blend == "multiply" ? DecalBlend::Multiply : DecalBlend::Lit;
    const sol::object on = o["entity"];
    if (on.is<GameEntity>()) {
      options.entity = on.as<GameEntity>().id();
      if (options.entity == -1)
        return sol::nullopt;
    } else if (on.valid() && on.get_type() != sol::type::lua_nil)
      throw std::runtime_error("addDecal: entity is an entity");
    const int id = engine.addDecal(options);
    return id ? sol::optional<int>(id) : sol::nullopt;
  });
  api.set_function("removeDecal", [this](int id) { return engine.removeDecal(id); });
  api.set_function("clearDecals", [this] { engine.clearDecals(); });
  api.set_function("decalCount", [this] { return engine.decalCount(); });
  api.set_function("setMaxDecals", [this](int count) { engine.graphics().setMaxDecals(count); });
  api.set_function("maxDecals", [this] { return engine.graphics().maxDecals(); });
  api.set_function("developerTools", [] { return Engine::developerTools(); });
  // Picking, with window coordinates such as input.mouse() gives: engine.screenRay(input.mouse()) returns the active
  // camera's ray through that point as origin, direction (nil without a camera); engine.pick(input.mouse()) the
  // nearest model it hits, as { entity, point, normal, distance }, or nil
  api.set_function("screenRay", [this](float x, float y) {
    sol::variadic_results results;
    if (const auto ray = engine.screenRay(glm::vec2(x, y))) {
      results.push_back(sol::make_object(lua, ray->origin));
      results.push_back(sol::make_object(lua, ray->direction));
    } else {
      results.push_back(sol::make_object(lua, sol::lua_nil));
    }
    return results;
  });
  api.set_function("pick", [this](float x, float y) -> sol::object {
    const auto hit = engine.pickModel(glm::vec2(x, y));
    return hit ? sol::object(hitTable(*hit)) : sol::object(sol::lua_nil);
  });
  api.set_function("setTitle", [this](const std::string &title) { engine.setWindowTitle(title); });
  api.set_function("quit", [this]() { engine.quit(); });
  // The window and the resolution the scene renders at (see Engine::setWindowSize, GameGraphics::setRenderScale).
  // engine.windowSize() and engine.renderResolution() return width and height; engine.resolutions() a list of
  // { width = 1280, height = 720 } that fit the display.
  api.set_function("setWindowSize", [this](int width, int height) { engine.setWindowSize(width, height); });
  api.set_function("windowSize", [this]() {
    const glm::ivec2 size = engine.windowSize();
    return std::make_tuple(size.x, size.y);
  });
  api.set_function("resolutions", [this]() {
    sol::table result = lua.create_table();
    for (const glm::ivec2 &size : engine.resolutions()) {
      sol::table entry = lua.create_table();
      entry["width"] = size.x;
      entry["height"] = size.y;
      result.add(entry);
    }
    return result;
  });
  api.set_function("setRenderScale", [this](float scale) { engine.graphics().setRenderScale(scale); });
  api.set_function("renderScale", [this]() { return engine.graphics().renderScale(); });
  api.set_function("renderResolution", [this]() {
    const glm::ivec2 size = engine.graphics().renderResolution();
    return std::make_tuple(size.x, size.y);
  });
  // Dynamic resolution (see GameGraphics::setDynamicResolution): engine.setDynamicResolution(true), or
  // engine.setDynamicResolution{ enabled = true, targetFps = 60, minScale = 0.6 }, which changes only the fields given
  api.set_function("setDynamicResolution", [this](sol::object options) {
    DynamicResolutionSettings settings = engine.graphics().dynamicResolution();
    if (options.is<bool>()) {
      settings.enabled = options.as<bool>();
    } else if (options.is<sol::table>()) {
      const sol::table o = options.as<sol::table>();
      settings.enabled = fieldOr(o, "enabled", settings.enabled);
      settings.targetFps = fieldOr(o, "targetFps", settings.targetFps);
      settings.minScale = fieldOr(o, "minScale", settings.minScale);
    } else {
      throw std::runtime_error("engine.setDynamicResolution takes true, false or a table");
    }
    engine.graphics().setDynamicResolution(settings);
  });
  api.set_function("dynamicResolution", [this]() {
    const DynamicResolutionSettings settings = engine.graphics().dynamicResolution();
    sol::table result = lua.create_table();
    result["enabled"] = settings.enabled;
    result["targetFps"] = settings.targetFps;
    result["minScale"] = settings.minScale;
    return result;
  });
  api.set_function("currentRenderScale", [this]() { return engine.graphics().currentRenderScale(); });
  // Antialiasing and upscaling (see GameGraphics::setMsaa and friends)
  api.set_function("setMsaa", [this](int samples) { engine.graphics().setMsaa(samples); });
  api.set_function("msaa", [this]() { return engine.graphics().msaa(); });
  api.set_function("setFxaa", [this](bool enabled) { engine.graphics().setFxaa(enabled); });
  api.set_function("fxaa", [this]() { return engine.graphics().fxaa(); });
  api.set_function("setTaa", [this](bool enabled) { engine.graphics().setTaa(enabled); });
  api.set_function("taa", [this]() { return engine.graphics().taa(); });
  api.set_function("setTaaSharpness", [this](float amount) { engine.graphics().setTaaSharpness(amount); });
  api.set_function("taaSharpness", [this]() { return engine.graphics().taaSharpness(); });
  api.set_function("setFsr", [this](bool enabled) { engine.graphics().setFsr(enabled); });
  api.set_function("fsr", [this]() { return engine.graphics().fsr(); });
  api.set_function("setFsrSharpness", [this](float stops) { engine.graphics().setFsrSharpness(stops); });
  api.set_function("fsrSharpness", [this]() { return engine.graphics().fsrSharpness(); });
  api.set_function("setFullscreen", [this](bool enabled) { engine.setFullscreen(enabled); });
  api.set_function("isFullscreen", [this]() { return engine.isFullscreen(); });
  // Ambient occlusion (see GameGraphics::setSsao): engine.setSsao(false), engine.ssao(); engine.setSsaoSettings{ radius
  // = 0.5, intensity = 1, quality = "medium", halfResolution = true } changes only the fields given (quality: "low",
  // "medium" or "high"); engine.ssaoSettings() returns them all Levels of detail (see GameGraphics::setLodBias):
  // engine.setLodBias(2), engine.lodBias()
  api.set_function("setLodBias", [this](float bias) { engine.graphics().setLodBias(bias); });
  api.set_function("lodBias", [this]() { return engine.graphics().lodBias(); });
  // The ground at a place: engine.terrainHeight(x, z) is a number or nil, engine.terrainLayer(x, z) 1 to 4 or nil
  api.set_function("terrainHeight", [this](float x, float z) -> sol::optional<float> {
    const auto height = engine.terrainHeight(x, z);
    return height ? sol::optional<float>(*height) : sol::nullopt;
  });
  api.set_function("terrainLayer", [this](float x, float z) -> sol::optional<int> {
    const int layer = engine.terrainLayer(x, z);
    return layer > 0 ? sol::optional<int>(layer) : sol::nullopt;
  });
  // Impostors (see GameGraphics::setImpostors): engine.setImpostors(false), engine.impostors()
  api.set_function("setImpostors", [this](bool enabled) { engine.graphics().setImpostors(enabled); });
  api.set_function("impostors", [this]() { return engine.graphics().impostors(); });
  // Occlusion culling (see GameGraphics::setOcclusionCulling): engine.setOcclusionCulling(false),
  // engine.occlusionCulling()
  api.set_function("setOcclusionCulling", [this](bool enabled) { engine.graphics().setOcclusionCulling(enabled); });
  api.set_function("occlusionCulling", [this]() { return engine.graphics().occlusionCulling(); });
  // The frame profiler (see Engine::setProfiling): engine.setProfiling(true), engine.profiling(), engine.profile()
  api.set_function("setProfiling",
                   [this](bool enabled, Optional<bool> gpu) { engine.setProfiling(enabled, gpu.value_or(true)); });
  api.set_function("profiling", [this]() { return engine.isProfiling(); });
  api.set_function("profile", [this]() {
    sol::table result = lua.create_table();
    for (const ProfileEntry &entry : engine.profile()) {
      sol::table row = lua.create_table();
      row["name"] = entry.name;
      row["path"] = entry.path;
      row["depth"] = entry.depth;
      row["cpuMs"] = entry.cpuMs;
      row["cpuMax"] = entry.cpuMax;
      if (entry.hasGpu()) { // no GPU time leaves the fields nil
        row["gpuMs"] = entry.gpuMs;
        row["gpuMax"] = entry.gpuMax;
      }
      result.add(row);
    }
    return result;
  });
  api.set_function("setSsao", [this](bool enabled) { engine.graphics().setSsao(enabled); });
  api.set_function("ssao", [this]() { return engine.graphics().ssao(); });
  api.set_function("setSsaoSettings", [this](const sol::table &options) {
    SsaoSettings settings = engine.graphics().ssaoSettings();
    settings.radius = fieldOr(options, "radius", settings.radius);
    settings.intensity = fieldOr(options, "intensity", settings.intensity);
    settings.halfResolution = fieldOr(options, "halfResolution", settings.halfResolution);
    if (const sol::optional<std::string> quality = optionalField<std::string>(options, "quality")) {
      if (const auto parsed = ssaoQualityFromName(*quality))
        settings.quality = *parsed;
      else
        LOG_W("[Script] engine.setSsaoSettings: quality is \"low\", \"medium\" or \"high\", not \"%s\"",
              quality->c_str());
    }
    if (const sol::optional<std::string> method = optionalField<std::string>(options, "method")) {
      if (const auto parsed = aoMethodFromName(*method))
        settings.method = *parsed;
      else
        LOG_W("[Script] engine.setSsaoSettings: method is \"ssao\" or \"gtao\", not \"%s\"", method->c_str());
    }
    engine.graphics().setSsaoSettings(settings);
  });
  api.set_function("ssaoSettings", [this]() {
    const SsaoSettings settings = engine.graphics().ssaoSettings();
    sol::table result = lua.create_table();
    result["radius"] = settings.radius;
    result["intensity"] = settings.intensity;
    result["quality"] = ssaoQualityName(settings.quality);
    result["method"] = aoMethodName(settings.method);
    result["halfResolution"] = settings.halfResolution;
    return result;
  });
  api.set_function("setSsr", [this](const sol::object &value) {
    if (value.get_type() != sol::type::boolean)
      throw std::runtime_error("engine.setSsr: enabled must be a boolean");
    engine.graphics().setSsr(value.as<bool>());
  });
  api.set_function("ssr", [this]() { return engine.graphics().ssr(); });
  api.set_function("ssrActive", [this]() { return engine.graphics().ssrActive(); });
  api.set_function("setSsrSettings", [this](const sol::table &options) {
    SsrSettings settings = engine.graphics().ssrSettings();
    auto readNumber = [&](const char *field, float &target) {
      const sol::object value = options[field];
      if (!value.valid() || value == sol::lua_nil)
        return;
      if (value.get_type() != sol::type::number)
        throw std::runtime_error(std::string("engine.setSsrSettings: ") + field + " must be a number");
      target = static_cast<float>(value.as<double>());
    };
    readNumber("maxDistance", settings.maxDistance);
    readNumber("thickness", settings.thickness);
    readNumber("maxRoughness", settings.maxRoughness);
    readNumber("intensity", settings.intensity);
    if (const sol::object value = options["halfResolution"]; value.valid() && value != sol::lua_nil) {
      if (value.get_type() != sol::type::boolean)
        throw std::runtime_error("engine.setSsrSettings: halfResolution must be a boolean");
      settings.halfResolution = value.as<bool>();
    }
    if (const sol::object value = options["quality"]; value.valid() && value != sol::lua_nil) {
      if (value.get_type() != sol::type::string)
        throw std::runtime_error("engine.setSsrSettings: quality must be a string (\"low\", \"medium\" or \"high\")");
      const std::string name = value.as<std::string>();
      const auto parsed = ssrQualityFromName(name);
      if (!parsed)
        throw std::runtime_error("engine.setSsrSettings: quality must be \"low\", \"medium\" or \"high\", not \"" +
                                 name + "\"");
      settings.quality = *parsed;
    }
    engine.graphics().setSsrSettings(settings);
  });
  api.set_function("ssrSettings", [this]() {
    const SsrSettings settings = engine.graphics().ssrSettings();
    sol::table result = lua.create_table();
    result["quality"] = ssrQualityName(settings.quality);
    result["maxDistance"] = settings.maxDistance;
    result["thickness"] = settings.thickness;
    result["maxRoughness"] = settings.maxRoughness;
    result["intensity"] = settings.intensity;
    result["halfResolution"] = settings.halfResolution;
    return result;
  });
  // The engine's switches by name (see TOGGLE_NAMES): engine.setToggle("freeCamera", true)
  const auto toggleNamed = [](const std::string &name) {
    if (const auto toggle = toggleFromName(name))
      return *toggle;
    std::string known;
    for (const auto &entry : TOGGLE_NAMES)
      known += (known.empty() ? "" : ", ") + std::string(entry.first);
    throw std::runtime_error("engine.setToggle: \"" + name + "\" is not a toggle (" + known + ")");
  };
  api.set_function("setToggle",
                   [this, toggleNamed](const std::string &name, bool on) { engine.setToggle(toggleNamed(name), on); });
  api.set_function("isToggled",
                   [this, toggleNamed](const std::string &name) { return engine.isToggled(toggleNamed(name)); });
  // The color the image is cleared to, behind the skybox panorama; kept in the scene (see GameGraphics::setSkyColor)
  api.set_function("setSkyColor", [this](const glm::vec3 &color) { engine.graphics().setSkyColor(color); });
  api.set_function("skyColor", [this]() { return engine.graphics().skyColor(); });
  // Fog: engine.setFog({ color = vec3(0.6, 0.7, 0.8), start = 20, finish = 90 }) turns it on, with only the fields
  // given changed (mode = "linear" or "exponential", density for the exponential one; without `color` it takes the sky
  // color); engine.setFog(false) turns it off. engine.fog() reads it back.
  api.set_function("setFog", [this](sol::object settings) {
    Fog fog = engine.graphics().fog();
    if (settings.is<bool>()) {
      fog.enabled = settings.as<bool>();
    } else if (settings.is<sol::table>()) {
      const sol::table o = settings.as<sol::table>();
      fog.enabled = fieldOr(o, "enabled", true);
      if (const sol::optional<glm::vec3> color = optionalField<glm::vec3>(o, "color")) {
        fog.color = *color;
        fog.matchSky = false;
      }
      fog.matchSky = fieldOr(o, "matchSky", fog.matchSky);
      if (const sol::optional<std::string> mode = optionalField<std::string>(o, "mode")) {
        if (*mode != "linear" && *mode != "exponential")
          throw std::runtime_error("engine.setFog: mode is \"linear\" or \"exponential\"");
        fog.mode = *mode == "exponential" ? FogMode::Exponential : FogMode::Linear;
      }
      fog.start = fieldOr(o, "start", fog.start);
      fog.finish = fieldOr(o, "finish", fog.finish);
      fog.density = fieldOr(o, "density", fog.density);
    } else {
      throw std::runtime_error("engine.setFog: a table of settings, or false");
    }
    engine.graphics().setFog(fog);
  });
  api.set_function("fog", [this]() {
    const Fog fog = engine.graphics().fog();
    sol::table result = lua.create_table();
    result["enabled"] = fog.enabled;
    result["mode"] = fog.mode == FogMode::Exponential ? "exponential" : "linear";
    result["matchSky"] = fog.matchSky;
    result["color"] = fog.matchSky ? engine.graphics().skyColor() : fog.color;
    result["start"] = fog.start;
    result["finish"] = fog.finish;
    result["density"] = fog.density;
    return result;
  });
  // Fog that the lights show in: engine.setVolumetricFog({ density = 0.03 }) turns it on, with only the fields given
  // changed; engine.setVolumetricFog(false) turns it off. engine.volumetricFog() reads it back.
  api.set_function("setVolumetricFog", [this](sol::object settings) {
    VolumetricFog fog = engine.graphics().volumetricFog();
    if (settings.is<bool>()) {
      fog.enabled = settings.as<bool>();
    } else if (settings.is<sol::table>()) {
      const sol::table o = settings.as<sol::table>();
      fog.enabled = fieldOr(o, "enabled", true);
      fog.color = fieldOr(o, "color", fog.color);
      fog.density = fieldOr(o, "density", fog.density);
      fog.height = fieldOr(o, "height", fog.height);
      fog.falloff = fieldOr(o, "falloff", fog.falloff);
      fog.anisotropy = fieldOr(o, "anisotropy", fog.anisotropy);
      fog.distance = fieldOr(o, "distance", fog.distance);
      fog.ambient = fieldOr(o, "ambient", fog.ambient);
    } else {
      throw std::runtime_error("engine.setVolumetricFog: a table of settings, or false");
    }
    engine.graphics().setVolumetricFog(fog);
  });
  api.set_function("volumetricFog", [this]() {
    const VolumetricFog fog = engine.graphics().volumetricFog();
    sol::table result = lua.create_table();
    result["enabled"] = fog.enabled;
    result["color"] = fog.color;
    result["density"] = fog.density;
    result["height"] = fog.height;
    result["falloff"] = fog.falloff;
    result["anisotropy"] = fog.anisotropy;
    result["distance"] = fog.distance;
    result["ambient"] = fog.ambient;
    return result;
  });
  api.set_function("setVolumetricFogQuality", [this](const std::string &name) {
    const auto quality = volumetricFogQualityFromName(name);
    if (!quality)
      throw std::runtime_error("engine.setVolumetricFogQuality: \"off\", \"low\", \"medium\" or \"high\", not \"" +
                               name + "\"");
    engine.graphics().setVolumetricFogQuality(*quality);
  });
  api.set_function("volumetricFogQuality", [this]() {
    return std::string(volumetricFogQualityName(engine.graphics().volumetricFogQuality()));
  });
  // Light added to everything lit (lights have no ambient of their own): engine.setAmbient(vec3(0.5, 0.6, 0.8), 0.3)
  // (intensity 1 without one; engine.setAmbient(vec3(1), 0) is off). engine.ambient() returns the color and intensity.
  api.set_function("setAmbient", [this](const glm::vec3 &color, Optional<float> intensity) {
    engine.graphics().setAmbient(color, intensity.value_or(1.0f));
  });
  api.set_function("ambient", [this]() {
    return std::make_tuple(engine.graphics().ambientColor(), engine.graphics().ambientIntensity());
  });
  // How strongly the sky lights the scene (image-based lighting); 1 by default, 0 is off
  api.set_function("setEnvironmentIntensity",
                   [this](float intensity) { engine.graphics().setEnvironmentIntensity(intensity); });
  api.set_function("environmentIntensity", [this]() { return engine.graphics().environmentIntensity(); });
  // Baked lighting (see Engine::bakeLighting)
  api.set_function("bakeLighting", [this]() { return engine.bakeLighting(); });
  api.set_function("clearLighting", [this]() { return engine.clearLighting(); });
  api.set_function("isLightingStale", [this](const GameEntity &entity) { return engine.isLightingStale(entity.id()); });
  // Cubemaps (see Engine::bakeCubemaps): bake every probe to its file, and how many are in use
  api.set_function("bakeCubemaps", [this]() { return engine.bakeCubemaps(); });
  api.set_function("cubemapCount", [this]() { return engine.cubemapCount(); });
  api.set_function("cubemapCaptures", [this]() { return engine.cubemapCaptures(); });

  // The box that holds an open scene's models, { min = vec3, max = vec3 }, or nil (what a world file's "bounds" holds)
  api.set_function("sceneBounds", [this](const std::string &path) -> sol::object {
    const auto bounds = engine.sceneBounds(path);
    if (!bounds)
      return sol::lua_nil;
    sol::table result = lua.create_table();
    result["min"] = bounds->first;
    result["max"] = bounds->second;
    return sol::make_object(lua, result);
  });

  // Streaming of scenes by distance (see streamingSystem.h). The game script gets onAreaLoaded(scene) and
  // onAreaUnloaded(scene) from C++.
  sol::table streaming = lua.create_named_table("streaming");
  streaming.set_function("start", [this](const std::string &world, Optional<GameEntity> focus) {
    return engine.streaming().start(world, focus && focus->valid() ? focus->id() : -1);
  });
  streaming.set_function("stop",
                         [this](Optional<bool> unloadAreas) { engine.streaming().stop(unloadAreas.value_or(false)); });
  streaming.set_function("isActive", [this]() { return engine.streaming().isActive(); });
  streaming.set_function("setFocus", [this](Optional<GameEntity> focus) {
    engine.streaming().setFocus(focus && focus->valid() ? focus->id() : -1);
  });
  streaming.set_function("load", [this](const std::string &area) { return ownership().loadArea(area); });
  streaming.set_function("unload", [this](const std::string &area) { return ownership().unloadArea(area); });
  streaming.set_function("areas", [this]() {
    sol::table list = lua.create_table();
    for (const StreamingArea &area : engine.streaming().areas()) {
      sol::table entry = lua.create_table();
      entry["scene"] = area.scene;
      entry["load"] = areaLoadModeName(area.load);
      entry["state"] = streamingStateName(area.state);
      entry["distance"] = area.distance;
      entry["min"] = area.min;
      entry["max"] = area.max;
      entry["loadDistance"] = area.loadDistance;
      entry["unloadDistance"] = area.unloadDistance;
      list.add(entry);
    }
    return list;
  });
  streaming.set_function("error", [this]() { return engine.streaming().error(); });
}
