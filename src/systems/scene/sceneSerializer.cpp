// Scene files: one JSON object per entity with its name and components.

#include "systems/scene/sceneSerializer.h"

#include "components/componentJson.h"
#include "components/hidden.h"
#include "components/model.h"
#include "components/name.h"
#include "components/parent.h"
#include "components/prefabInstance.h"
#include "components/saveId.h"
#include "foundation/config.h"
#include "foundation/ecs/componentRegistry.h"
#include "foundation/engineName.h"
#include "foundation/logger.h"
#include "rendering/resources/material.h"
#include "systems/animation/animationGraph.h"
#include "systems/animation/animationSystem.h"
#include "systems/app/cameraSystem.h"
#include "systems/physics/physicsSystem.h"
#include "systems/render/lightSystem.h"
#include "systems/render/materialFile.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/sceneSystem.h"
#include "systems/scene/transformSystem.h"
#include "systems/scene/worldFile.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>

namespace {
constexpr const char *kFormat = "keep-scene";
// 2: a Light's position and direction are local to its entity, it has a `range` (not constant, linear and quadratic)
// and no `ambient` (a directional light's ambient went into the Skybox's ambient) 3: scenes embed their streaming areas
// (`areas`, `focus`, `loadDistance`, `unloadDistance`) and optional `kind` ("area") 4: a directional light's
// `castShadows` counts (before, the first directional light cast the sun shadow whatever it said, and files wrote
// false): the first one of an older file gets it on
constexpr int kVersion = 4;

constexpr std::pair<TextureSlot, const char *> kTextureSlots[] = {
    {TextureSlot::Diffuse, "diffuse"},     {TextureSlot::Normal, "normal"},
    {TextureSlot::Emission, "emission"},   {TextureSlot::MetallicRoughness, "metallicRoughness"},
    {TextureSlot::Occlusion, "occlusion"}, {TextureSlot::Height, "height"}};

// Vectors on one line: "position": [0.0, 1.5, -2.0] instead of five. A scan rather than std::regex, whose libstdc++
// version recurses once per element and overflowed the stack on a long array; text inside JSON strings is left alone.
std::string compactNumberArrays(const std::string &text) {
  const auto isSpace = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };
  const auto isDigit = [](char c) { return c >= '0' && c <= '9'; };
  // The end of a number (-?[0-9][-+0-9.eE]*) starting at `pos`, or npos
  const auto numberEnd = [&](size_t pos) -> size_t {
    if (pos < text.size() && text[pos] == '-')
      ++pos;
    if (pos >= text.size() || !isDigit(text[pos]))
      return std::string::npos;
    while (pos < text.size() && (isDigit(text[pos]) || (text[pos] != '\0' && std::strchr("-+.eE", text[pos]))))
      ++pos;
    return pos;
  };
  const auto skipSpaces = [&](size_t pos) {
    while (pos < text.size() && isSpace(text[pos]))
      ++pos;
    return pos;
  };

  std::string result;
  result.reserve(text.size());
  for (size_t i = 0; i < text.size();) {
    const char c = text[i];
    if (c == '"') { // a string, copied as is (with its escapes)
      size_t end = i + 1;
      while (end < text.size() && text[end] != '"')
        end += text[end] == '\\' ? 2 : 1;
      end = std::min(end + 1, text.size());
      result.append(text, i, end - i);
      i = end;
      continue;
    }
    if (c != '[') {
      result += c;
      ++i;
      continue;
    }
    // [ number (, number)* ]
    std::string compact = "[";
    size_t pos = skipSpaces(i + 1);
    bool ok = false;
    for (;;) {
      const size_t end = numberEnd(pos);
      if (end == std::string::npos)
        break;
      compact.append(text, pos, end - pos);
      pos = end;
      if (pos < text.size() && text[pos] == ',') {
        const size_t next = skipSpaces(pos + 1);
        compact += next > pos + 1 ? ", " : ",";
        pos = next;
        continue;
      }
      pos = skipSpaces(pos);
      ok = pos < text.size() && text[pos] == ']';
      break;
    }
    if (ok) {
      result += compact + "]";
      i = pos + 1;
    } else {
      result += c;
      ++i;
    }
  }
  return result;
}

using MaterialFile::shaderValueFromJson;
using MaterialFile::shaderValueToJson;

// Whether two materials give their custom shader the same values
bool sameShaderParams(const Material &a, const Material &b) {
  const auto &pa = a.getShaderParams();
  const auto &pb = b.getShaderParams();
  if (pa.size() != pb.size())
    return false;
  for (const auto &[name, param] : pa) {
    auto it = pb.find(name);
    if (it == pb.end() || !(it->second.value == param.value))
      return false;
  }
  return true;
}

gpu::Texture textureIn(const Material &material, TextureSlot slot) {
  switch (slot) {
  case TextureSlot::Diffuse:
    return material.getDiffuse();
  case TextureSlot::Normal:
    return material.getNormal();
  case TextureSlot::Emission:
    return material.getEmission();
  case TextureSlot::MetallicRoughness:
    return material.getMetallicRoughness();
  case TextureSlot::Occlusion:
    return material.getOcclusion();
  case TextureSlot::Height:
    return material.getHeight();
  }
  return {};
}

// Whether `scene` is a scene file of this engine (its format, its entities), without throwing on wrong types
static bool isSceneFile(const nlohmann::json &scene) {
  if (!scene.is_object())
    return false;
  const auto found = scene.find("format");
  const auto entities = scene.find("entities");
  return found != scene.end() && found->is_string() && EngineName::isFormat(found->get<std::string>(), "scene") &&
         entities != scene.end() && entities->is_array();
}

// A scene file's version: 0 when missing or not a number
static int sceneVersion(const nlohmann::json &scene) {
  const auto found = scene.find("version");
  return found != scene.end() && found->is_number() ? found->get<int>() : 0;
}

// Scene format 1 -> 2, for the lights of a file. Exact where the old values allow it:
//  - direction and position were world values (the entity's rotation was ignored); they become local: inverse(R) * old
//  - range: what lightRange() made of the old constants, brightness (with the old ambient) and color
//  - a directional light's ambient, color(linear) * ambient, is summed into the scene's ambient (the first Skybox's
//    ambientColor and ambientIntensity, as the lit shader adds them); with no Skybox one is added as a new entity
//    (not to a prefab, recognized by its single root)
//  - a point or spot light's ambient was attenuated like the light itself and cannot be kept: it is dropped
void migrateLights(nlohmann::json &scene, const std::string &path) {
  using json = nlohmann::json;
  json &entities = scene["entities"];
  const auto vec3Of = [](const json &object, const char *key, const glm::vec3 &fallback) {
    try {
      if (object.is_object() && object.contains(key))
        return object[key].get<glm::vec3>();
    } catch (const json::exception &) {
    }
    return fallback;
  };
  const auto numberOf = [](const json &object, const char *key, float fallback) {
    return object.contains(key) && object[key].is_number() ? object[key].get<float>() : fallback;
  };
  constexpr float kGamma = 2.2f; // the lit shader's gamma-corrected lighting (the default): ambient adds in linear
  glm::vec3 directionalAmbient(0.0f);
  int lights = 0;
  std::string droppedNames;
  int dropped = 0;
  for (json &entry : entities) {
    if (!entry.is_object() || !entry.contains("components") || !entry["components"].is_object() ||
        !entry["components"].contains("Light") || !entry["components"]["Light"].is_object())
      continue;
    json &components = entry["components"];
    json &light = components["Light"];
    ++lights;
    const std::string type = light.value("type", "point");
    const glm::vec3 color = vec3Of(light, "color", glm::vec3(1.0f));
    const float intensity = numberOf(light, "intensity", 1.0f);
    const float ambient = numberOf(light, "ambient", 0.2f);

    Transform turned;
    turned.rotation =
        vec3Of(components.contains("Transform") ? components["Transform"] : json(), "rotation", glm::vec3(0.0f));
    if (turned.rotation != glm::vec3(0.0f)) {
      const glm::mat3 inverse = glm::transpose(glm::mat3(TransformSystem::calculateModelMatrix(turned)));
      light["direction"] = inverse * vec3Of(light, "direction", glm::vec3(0.0f, -1.0f, 0.0f));
      if (light.contains("position"))
        light["position"] = inverse * vec3Of(light, "position", glm::vec3(0.0f));
    }

    if (type == "directional") {
      directionalAmbient += glm::pow(color, glm::vec3(kGamma)) * ambient;
    } else {
      const float brightness = std::max(color.x, std::max(color.y, color.z)) * (intensity + ambient);
      light["range"] = lightRange(numberOf(light, "constant", 1.0f), numberOf(light, "linear", 0.09f),
                                  numberOf(light, "quadratic", 0.032f), brightness);
      if (ambient > 0.0f) {
        ++dropped;
        if (dropped <= 3)
          droppedNames += (droppedNames.empty() ? "" : ", ") + entry.value("name", std::string("?"));
      }
    }
    for (const char *key : {"ambient", "constant", "linear", "quadratic"})
      light.erase(key);
  }
  if (lights == 0)
    return;

  std::string ambientNote = "no directional ambient";
  if (glm::max(directionalAmbient.x, glm::max(directionalAmbient.y, directionalAmbient.z)) > 0.0f) {
    json *sky = nullptr;
    int roots = 0;
    for (json &entry : entities) {
      if (!entry.is_object() || !entry.contains("components") || !entry["components"].is_object())
        continue;
      if (!entry["components"].contains("Parent"))
        ++roots;
      if (!sky && entry["components"].contains("Skybox") && entry["components"]["Skybox"].is_object() &&
          !entry["components"].contains("Hidden"))
        sky = &entry["components"]["Skybox"];
    }
    json created;
    if (!sky && !(roots == 1 && entities.size() > 1)) {
      created = {{"name", "Sky"}, {"components", {{"Skybox", json::object()}}}};
      sky = &created["components"]["Skybox"];
    }
    if (sky) {
      const glm::vec3 total = glm::pow(vec3Of(*sky, "ambientColor", glm::vec3(1.0f)), glm::vec3(kGamma)) *
                                  std::max(numberOf(*sky, "ambientIntensity", 0.0f), 0.0f) +
                              directionalAmbient;
      const float strength = std::max(total.x, std::max(total.y, total.z));
      (*sky)["ambientColor"] = glm::pow(total / strength, glm::vec3(1.0f / kGamma));
      (*sky)["ambientIntensity"] = strength;
      ambientNote = created.is_null() ? "directional ambient added to the Skybox's"
                                      : "directional ambient moved to a new Sky entity";
      if (!created.is_null())
        entities.push_back(std::move(created));
    } else {
      ambientNote = "directional ambient dropped (a prefab has no sky to take it)";
    }
  }
  std::string droppedNote;
  if (dropped)
    droppedNote = ", ambient of " + std::to_string(dropped) + " point/spot light(s) dropped: " + droppedNames;
  LOG_I("[Scene] %s: converted %d light(s) from scene format 1 (%s%s)", path.c_str(), lights, ambientNote.c_str(),
        droppedNote.c_str());
}

// Scene format 3 -> 4: the first directional light of the file that shines casts the sun shadow, as it did, and the
// others do not. Per file: a sun inside a prefab instance is its prefab file's, so a scene with suns in both can find
// the shadow on another sun than before (then tick Cast shadows on the one meant).
void migrateSunShadows(nlohmann::json &scene) {
  nlohmann::json &entities = scene["entities"];
  bool first = true;
  for (nlohmann::json &entity : entities) {
    if (!entity.is_object() || !entity.contains("components") || !entity["components"].is_object())
      continue;
    nlohmann::json &components = entity["components"];
    const auto light = components.find("Light");
    if (light == components.end() || !light->is_object())
      continue;
    const auto type = light->find("type");
    if (type == light->end() || !type->is_string() || type->get<std::string>() != "directional")
      continue;
    // One put out did not cast it: the shadow went to the next that shone
    const auto number = [&](const char *key) {
      const auto found = light->find(key);
      return found != light->end() && found->is_number() ? found->get<double>() : 1.0;
    };
    const bool shining = number("intensity") > 0.0 && number("dimmer") > 0.0;
    (*light)["castShadows"] = first && shining;
    if (shining)
      first = false;
  }
}

// Files from before the Cubemap component had its name call it ReflectionProbe: in an entity's components, and in the
// paths and values of a prefab instance's overrides (a JSON patch)
void renameCubemaps(nlohmann::json &node) {
  if (node.is_array()) {
    for (nlohmann::json &item : node)
      if (item.is_structured())
        renameCubemaps(item);
    return;
  }
  if (!node.is_object())
    return;
  if (const auto old = node.find("ReflectionProbe"); old != node.end()) {
    nlohmann::json value = std::move(*old);
    node.erase(old);
    if (!node.contains("Cubemap"))
      node["Cubemap"] = std::move(value);
  }
  for (auto &[key, value] : node.items()) {
    if (value.is_structured()) {
      renameCubemaps(value);
    } else if ((key == "path" || key == "from") && value.is_string()) {
      std::string path = value.get<std::string>();
      const std::string from = "/components/ReflectionProbe";
      const size_t at = path.find(from);
      if (at != std::string::npos && (at + from.size() == path.size() || path[at + from.size()] == '/'))
        value = path.replace(at, from.size(), "/components/Cubemap");
    }
  }
}

// Files from before the Hurtboxes component had its name keep it as a switch of the Ragdoll one. In an entity's
// components: takes the switch out, and adds the component when it was on.
void separateHurtboxes(nlohmann::json &components, bool &wasOn) {
  wasOn = false;
  if (!components.is_object())
    return;
  const auto ragdoll = components.find("Ragdoll");
  if (ragdoll == components.end() || !ragdoll->is_object() || !ragdoll->contains("hurtboxes"))
    return;
  const nlohmann::json &on = (*ragdoll)["hurtboxes"];
  wasOn = on.is_boolean() && on.get<bool>();
  ragdoll->erase("hurtboxes");
  if (wasOn && !components.contains("Hurtboxes"))
    components["Hurtboxes"] = Hurtboxes();
}

bool endsWith(const std::string &text, const std::string &end) {
  return text.size() >= end.size() && text.compare(text.size() - end.size(), end.size(), end) == 0;
}

// The same for every entity of a file, and for the overrides of its prefab instances (a JSON patch: the switch alone,
// the whole Ragdoll, an entity's components or a part)
void separateHurtboxes(nlohmann::json &entities) {
  using json = nlohmann::json;
  bool on = false;
  for (json &entity : entities) {
    if (!entity.is_object() || !entity.contains("components") || !entity["components"].is_object())
      continue;
    json &components = entity["components"];
    separateHurtboxes(components, on);
    const auto instance = components.find("PrefabInstance");
    if (instance == components.end() || !instance->is_object() || !instance->contains("overrides") ||
        !(*instance)["overrides"].is_array())
      continue;
    json &overrides = (*instance)["overrides"];
    json changed = json::array();
    for (json &operation : overrides) {
      const std::string path = operation.is_object() && operation.contains("path") && operation["path"].is_string()
                                   ? operation["path"].get<std::string>()
                                   : std::string();
      const std::string ragdoll = "/components/Ragdoll", key = ragdoll + "/hurtboxes";
      const auto value = operation.is_object() ? operation.find("value") : operation.end();
      if (endsWith(path, key)) {
        const std::string target = path.substr(0, path.size() - key.size()) + "/components/Hurtboxes";
        if (value != operation.end() && value->is_boolean() && value->get<bool>())
          changed.push_back({{"op", "add"}, {"path", target}, {"value", Hurtboxes()}});
        else
          changed.push_back({{"op", "remove"}, {"path", target}});
        continue;
      }
      on = false;
      if (value != operation.end() && value->is_object()) {
        if (endsWith(path, ragdoll)) {
          json holder = {{"Ragdoll", *value}};
          separateHurtboxes(holder, on);
          *value = holder["Ragdoll"];
        } else if (endsWith(path, "/components")) {
          bool added = false; // in the value itself
          separateHurtboxes(*value, added);
        } else if (value->contains("components")) {
          bool added = false;
          separateHurtboxes((*value)["components"], added);
        }
      }
      changed.push_back(operation);
      if (on)
        changed.push_back({{"op", "add"},
                           {"path", path.substr(0, path.size() - ragdoll.size()) + "/components/Hurtboxes"},
                           {"value", Hurtboxes()}});
    }
    overrides = std::move(changed);
  }
}
} // namespace

SceneSerializer::SceneSerializer(EntityManager &em, ComponentManager &cm, SystemManager &sm)
    : m_entityManager(em), m_componentManager(cm), m_systemManager(sm) {
  registerBuiltIns();
}

void SceneSerializer::registerComponent(const std::string &key, SaveFn save, LoadFn load, RemoveFn remove) {
  auto existing = std::find_if(m_serializers.begin(), m_serializers.end(),
                               [&](const Serializer &serializer) { return serializer.key == key; });
  if (existing != m_serializers.end())
    *existing = Serializer{key, std::move(save), std::move(load), std::move(remove)};
  else
    m_serializers.push_back(Serializer{key, std::move(save), std::move(load), std::move(remove)});
}

std::vector<std::string> SceneSerializer::componentKeys() const {
  std::vector<std::string> keys;
  for (const Serializer &serializer : m_serializers)
    keys.push_back(serializer.key);
  return keys;
}

SceneSerializer::json SceneSerializer::entityComponents(Entity entity, const std::string &only) const {
  json components = json::object();
  if (!m_entityManager.isAlive(entity))
    return components;
  for (const Serializer &serializer : m_serializers) {
    if ((!only.empty() && serializer.key != only) || !serializer.save)
      continue;
    try {
      if (std::optional<json> value = serializer.save(entity))
        components[serializer.key] = std::move(*value);
    } catch (const std::exception &error) {
      components[serializer.key] = {{"error", error.what()}};
    }
  }
  if (only.empty() || only == "Parent")
    if (const Parent *parent = m_componentManager.tryGet<Parent>(entity))
      components["Parent"] = {{"entity", parent->entity}, {"bone", parent->bone}};
  return components;
}

bool SceneSerializer::patchComponents(Entity entity, const json &patch, std::string &error) {
  if (!m_entityManager.isAlive(entity)) {
    error = "no entity " + std::to_string(entity);
    return false;
  }
  if (!patch.is_object()) {
    error = "components must be an object of component keys";
    return false;
  }
  for (const auto &item : patch.items()) {
    auto serializer = std::find_if(m_serializers.begin(), m_serializers.end(),
                                   [&](const Serializer &candidate) { return candidate.key == item.key(); });
    if (serializer == m_serializers.end()) {
      error = "unknown component \"" + item.key() + "\"" +
              (item.key() == "Parent" ? " (reparent with entity:setParent in run_lua)" : "");
      return false;
    }
    if (item.value().is_null()) {
      if (!serializer->remove) {
        error = item.key() + " cannot be removed";
        return false;
      }
      serializer->remove(entity);
      continue;
    }
    if (!item.value().is_object()) {
      error = item.key() + " must be an object (or null to remove it)";
      return false;
    }
    json value = serializer->save ? serializer->save(entity).value_or(json::object()) : json::object();
    if (!value.is_object())
      value = json::object();
    value.merge_patch(item.value());
    try {
      serializer->load(entity, value);
    } catch (const std::exception &failure) {
      error = item.key() + ": " + failure.what();
      return false;
    }
  }
  return true;
}

namespace {
nlohmann::json fieldToJson(FieldKind kind, void *field) {
  switch (kind) {
  case FieldKind::Float:
    return *static_cast<float *>(field);
  case FieldKind::Int:
    return *static_cast<int *>(field);
  case FieldKind::Bool:
    return *static_cast<bool *>(field);
  case FieldKind::String:
    return *static_cast<std::string *>(field);
  case FieldKind::Vec2:
    return *static_cast<glm::vec2 *>(field);
  case FieldKind::Vec3:
    return *static_cast<glm::vec3 *>(field);
  case FieldKind::Vec4:
    return *static_cast<glm::vec4 *>(field);
  }
  return nullptr;
}

void fieldFromJson(FieldKind kind, void *field, const nlohmann::json &value) {
  switch (kind) {
  case FieldKind::Float:
    *static_cast<float *>(field) = value.get<float>();
    break;
  case FieldKind::Int:
    *static_cast<int *>(field) = value.get<int>();
    break;
  case FieldKind::Bool:
    *static_cast<bool *>(field) = value.get<bool>();
    break;
  case FieldKind::String:
    *static_cast<std::string *>(field) = value.get<std::string>();
    break;
  case FieldKind::Vec2:
    *static_cast<glm::vec2 *>(field) = value.get<glm::vec2>();
    break;
  case FieldKind::Vec3:
    *static_cast<glm::vec3 *>(field) = value.get<glm::vec3>();
    break;
  case FieldKind::Vec4:
    *static_cast<glm::vec4 *>(field) = value.get<glm::vec4>();
    break;
  }
}
} // namespace

void SceneSerializer::registerReflected(const ReflectedComponent &component) {
  registerComponent(
      component.name,
      [this, &component](Entity entity) -> std::optional<json> {
        void *data = component.get(m_componentManager, entity);
        if (!data)
          return std::nullopt;
        json fields = json::object();
        for (const ReflectedField &field : component.fields)
          fields[field.name] = fieldToJson(field.kind, field.access(data));
        return fields;
      },
      [this, &component](Entity entity, const json &fields) {
        if (!component.add) {
          LOG_W("[SceneSerializer] %s has no default constructor, so it cannot be loaded", component.name.c_str());
          return;
        }
        void *data = component.add(m_componentManager, entity);
        for (const ReflectedField &field : component.fields) {
          auto it = fields.find(field.name);
          if (it == fields.end())
            continue;
          try {
            fieldFromJson(field.kind, field.access(data), *it);
          } catch (const json::exception &) {
            LOG_W("[SceneSerializer] %s.%s has a value of the wrong type, keeping the default", component.name.c_str(),
                  field.name.c_str());
          }
        }
      });
}

void SceneSerializer::registerBuiltIns() {
  registerComponent<Transform>("Transform");

  registerComponent(
      "Model", [this](Entity entity) { return saveModel(entity); },
      [this](Entity entity, const json &data) { loadModel(entity, data); },
      [this](Entity entity) { m_componentManager.removeComponent<Model>(entity); });

  registerComponent(
      "Light",
      [this](Entity entity) -> std::optional<json> {
        if (const Light *light = m_componentManager.tryGet<Light>(entity))
          return json(*light);
        return std::nullopt;
      },
      [this](Entity entity, const json &data) {
        m_componentManager.addInPlace<Light>(entity) = data.get<Light>();
        m_systemManager.getSystem<LightSystem>().createLight(entity);
      },
      [this](Entity entity) {
        m_systemManager.getSystem<LightSystem>().destroyLight(entity);
        m_componentManager.removeComponent<Light>(entity);
      });

  registerComponent(
      "Camera",
      [this](Entity entity) -> std::optional<json> {
        const Camera *camera = m_componentManager.tryGet<Camera>(entity);
        if (!camera)
          return std::nullopt;
        json data = *camera;
        data["active"] = m_systemManager.getSystem<CameraSystem>().getActiveCamera() == entity;
        return data;
      },
      [this](Entity entity, const json &data) {
        auto &cameraSystem = m_systemManager.getSystem<CameraSystem>();
        Camera &camera = m_componentManager.addInPlace<Camera>(entity) = data.get<Camera>();
        cameraSystem.updateFrontVector(camera);
        if (data.value("active", false))
          cameraSystem.setActiveCamera(entity);
      },
      [this](Entity entity) {
        auto &cameraSystem = m_systemManager.getSystem<CameraSystem>();
        if (cameraSystem.getActiveCamera() == entity)
          cameraSystem.removeActiveCamera();
        m_componentManager.removeComponent<Camera>(entity);
      });

  registerComponent<CameraRig>("CameraRig");
  registerComponent<Collision>("Collision");
  registerComponent<Hitbox>("Hitbox");
  registerComponent<RagdollSettings>("Ragdoll");
  registerComponent<Hurtboxes>("Hurtboxes");
  registerComponent<ParticleEmitter>("ParticleEmitter");
  registerComponent<Trail>("Trail");
  registerComponent<GravityLens>("GravityLens");
  registerComponent<AudioSource>("AudioSource");
  registerComponent<ReverbZone>("ReverbZone");
  registerComponent<Skybox>("Skybox");
  registerComponent<Cubemap>("Cubemap");
  registerComponent<LightProbeVolume>("LightProbeVolume");
  registerComponent<Lightmap>("Lightmap");
  registerComponent<FarModel>("FarModel");
  registerComponent<Decal>("Decal");
  registerComponent(
      "Terrain",
      [this](Entity entity) -> std::optional<json> {
        Terrain *terrain = m_componentManager.tryGet<Terrain>(entity);
        if (!terrain)
          return std::nullopt;
        json data = *terrain;
        if (!terrain->data)
          return data;
        // A scene's file goes with the ground's; any other copy (to tell whether something changed) with its number
        if (!m_writeOverrides) {
          data["edit"] = terrain->data->edit;
          for (auto it = m_terrainCopies.begin(); it != m_terrainCopies.end();)
            it = it->second.expired() ? m_terrainCopies.erase(it) : std::next(it);
          m_terrainCopies[terrain->data->edit] = terrain->data;
        } else if (!terrain->path.empty()) {
          const std::string file = EngineConfig::resolveAsset(terrain->path);
          std::error_code error;
          const auto known = m_terrainFiles.find(file);
          if ((known == m_terrainFiles.end() || known->second != terrain->data->edit ||
               !std::filesystem::exists(file, error)) &&
              terrain->data->write(file))
            m_terrainFiles[file] = terrain->data->edit;
        }
        return data;
      },
      [this](Entity entity, const json &data) {
        Terrain terrain = data.get<Terrain>();
        terrain.size = std::isfinite(terrain.size) ? std::clamp(terrain.size, 1.0f, 16384.0f) : 256.0f;
        terrain.height = std::isfinite(terrain.height) ? std::clamp(terrain.height, 0.1f, 4096.0f) : 80.0f;
        // A copy of ground that is here (duplicated or pasted) is as that is now, and has a file of its own
        if (data.contains("edit"))
          m_componentManager.forEachComponent<Terrain>([&](Entity other, Terrain &ground) {
            if (other != entity && ground.path == terrain.path && ground.data)
              terrain.data = ground.data;
          });
        if (terrain.data) {
          terrain.path = freeTerrainPath();
        } else if (const auto copy = m_terrainCopies.find(data.value("edit", uint64_t(0)));
                   copy != m_terrainCopies.end())
          terrain.data = copy->second.lock();
        if (!terrain.data && !terrain.path.empty()) {
          const std::string file = EngineConfig::resolveAsset(terrain.path);
          if (auto read = TerrainData::read(file)) {
            terrain.data = std::make_shared<TerrainData>(std::move(*read));
            m_terrainFiles[file] = terrain.data->edit;
          }
        }
        if (!terrain.data)
          terrain.data = std::make_shared<TerrainData>();
        m_componentManager.addInPlace<Terrain>(entity) = std::move(terrain);
      },
      [this](Entity entity) { m_componentManager.removeComponent<Terrain>(entity); });
  registerComponent<RigidBody>("RigidBody");
  registerComponent<Joint>("Joint");
  registerComponent<CharacterController>("CharacterController");
  registerComponent<NavAgent>("NavAgent");
  registerComponent<NavLink>("NavLink");
  registerComponent<Behavior>("Behavior");
  registerComponent<Animator>("Animator");
  registerComponent<AnimationStateMachine>("AnimationStateMachine");
  registerComponent(
      "SpringBones",
      [this](Entity entity) -> std::optional<json> {
        if (const SpringBones *springs = m_componentManager.tryGet<SpringBones>(entity))
          return json(*springs);
        return std::nullopt;
      },
      [this](Entity entity, const json &data) {
        SpringBones springs = data.get<SpringBones>();
        m_componentManager.addInPlace<SpringBones>(entity) = std::move(springs);
        if (!m_componentManager.has<Animator>(entity))
          m_componentManager.addInPlace<Animator>(entity);
      },
      [this](Entity entity) { m_componentManager.removeComponent<SpringBones>(entity); });
  registerComponent<Script>("Script");
  registerComponent<Tags>("Tags");

  registerComponent(
      "Hidden",
      [this](Entity entity) -> std::optional<json> {
        if (m_componentManager.has<Hidden>(entity))
          return json::object();
        return std::nullopt;
      },
      [this](Entity entity, const json &) { m_componentManager.addInPlace<Hidden>(entity); },
      [this](Entity entity) { m_componentManager.removeComponent<Hidden>(entity); });

  // The link to a prefab file (see the SceneSerializer header). Scene files also get the overrides, found now.
  registerComponent(
      "PrefabInstance",
      [this](Entity entity) -> std::optional<json> {
        const PrefabInstance *instance = m_componentManager.tryGet<PrefabInstance>(entity);
        if (!instance)
          return std::nullopt;
        json data = {{"path", instance->path}};
        // A nested instance's changes belong to the instance that holds it (found through that one), unless that
        // one's file is not there: then it stands alone
        if (m_writeOverrides && enclosingInstance(entity) == -1) {
          json overrides = instanceOverridesPatch(entity);
          if (overrides.is_array()) // null: the file was not there to compare with, so the entities stay as they are
            data["overrides"] = std::move(overrides);
        }
        return data;
      },
      [this](Entity entity, const json &data) {
        m_componentManager.addInPlace<PrefabInstance>(entity).path = data.at("path").get<std::string>();
        if (data.contains("overrides") && data["overrides"].is_array())
          m_loadedOverrides.emplace_back(entity, data["overrides"]);
      },
      [this](Entity entity) { m_componentManager.removeComponent<PrefabInstance>(entity); });
  registerComponent(
      "PrefabPart",
      [this](Entity entity) -> std::optional<json> {
        if (const PrefabPart *part = m_componentManager.tryGet<PrefabPart>(entity)) {
          json data = {{"index", part->index}};
          if (part->outer >= 0)
            data["outer"] = part->outer;
          return data;
        }
        return std::nullopt;
      },
      [this](Entity entity, const json &data) {
        PrefabPart &part = m_componentManager.addInPlace<PrefabPart>(entity);
        part.index = data.value("index", 0);
        part.outer = data.value("outer", -1);
      },
      [this](Entity entity) { m_componentManager.removeComponent<PrefabPart>(entity); });
}

// A model is its file plus, per part, what the entity changed from the file's materials
std::optional<SceneSerializer::json> SceneSerializer::saveModel(Entity entity) const {
  const Model *model = m_componentManager.tryGet<Model>(entity);
  if (!model)
    return std::nullopt;

  auto &resources = m_systemManager.getSystem<ResourceSystem>();
  std::string path = resources.getMeshPath(model->meshHandle);
  if (path.empty()) {
    LOG_W("[Scene] Entity %d has a model with no file; it is not saved", entity);
    return std::nullopt;
  }

  json data;
  data["path"] = EngineConfig::relativePath(path);
  if (model->opacity != 1.0f)
    data["opacity"] = model->opacity;
  if (!model->lod)
    data["lod"] = false;
  if (model->occluder == OccluderMode::Always)
    data["occluder"] = "always";
  else if (model->occluder == OccluderMode::Never)
    data["occluder"] = "never";
  if (!model->occludable)
    data["occludable"] = false;
  if (model->staticMode != StaticMode::Auto)
    data["static"] = model->staticMode == StaticMode::Yes;
  if (model->impostor != ImpostorMode::Auto)
    data["impostor"] = model->impostor == ImpostorMode::Yes;
  if (model->lightmapScale != 1.0f)
    data["lightmapScale"] = model->lightmapScale;

  const std::vector<uint32_t> *original = resources.getModelMaterials(model->meshHandle);
  json parts = json::array();
  for (size_t i = 0; i < model->materialHandles.size(); ++i) {
    const uint32_t originalHandle = original && i < original->size() ? (*original)[i] : 0;
    // A part on a material file is written as the file, plus what this entity changed on its copy of it
    const std::string &file = resources.getMaterial(model->materialHandles[i]).getSourceFile();
    const bool fileChanged = file != resources.getMaterial(originalHandle).getSourceFile();
    uint32_t baseHandle = originalHandle;
    if (fileChanged && !file.empty())
      if (std::optional<uint32_t> shared = resources.loadMaterialFile(file))
        baseHandle = *shared;
    const bool materialChanged = model->materialHandles[i] != baseHandle;
    const bool visible = model->isPartVisible(i);
    if (!materialChanged && !fileChanged && visible)
      continue;

    json part;
    if (!visible)
      part["visible"] = false;
    if (fileChanged)
      part["material"] = file;
    if (materialChanged) {
      const Material &now = resources.getMaterial(model->materialHandles[i]);
      const Material &before = resources.getMaterial(baseHandle);

      for (const auto &[slot, name] : kTextureSlots) {
        const gpu::Texture texture = textureIn(now, slot);
        if (!texture || texture == textureIn(before, slot))
          continue;
        std::string texturePath = resources.getTexturePath(texture);
        if (slot == TextureSlot::Diffuse && texturePath.rfind("solid_", 0) == 0)
          part["color"] = now.getDiffuseColor();
        else if (!texturePath.empty())
          part["textures"][name] = EngineConfig::relativePath(texturePath);
      }
      // The tint of a diffuse texture (a solid color has none: its "color" is the whole color)
      const std::string diffusePath =
          now.hasDiffuseTexture() ? resources.getTexturePath(now.getDiffuse()) : std::string();
      if (diffusePath.rfind("solid_", 0) != 0 && now.getBaseColorFactor() != before.getBaseColorFactor()) {
        const glm::vec4 tint = now.getBaseColorFactor();
        part["tint"] = json::array({tint.r, tint.g, tint.b, tint.a});
      }
      if (now.getEmissionColor() != before.getEmissionColor() ||
          now.getEmissionStrength() != before.getEmissionStrength())
        part["emission"] = {{"color", now.getEmissionColor()}, {"strength", now.getEmissionStrength()}};
      if (now.getMetallic() != before.getMetallic())
        part["metallic"] = now.getMetallic();
      if (now.getRoughness() != before.getRoughness())
        part["roughness"] = now.getRoughness();
      // Unlit parts are written as unlit, whether the file's material or the override made them so; turning it off is
      // kept too
      if (now.isUnlit() || before.isUnlit())
        part["unlit"] = now.isUnlit();
      if (!now.screenReflections() || !before.screenReflections())
        part["screenReflections"] = now.screenReflections();
      if (now.getRefraction() > 0.0f || before.getRefraction() > 0.0f)
        part["refraction"] = now.getRefraction();
      if (now.getHeightScale() != before.getHeightScale())
        part["heightScale"] = now.getHeightScale();
      if (now.getShaderPath() != before.getShaderPath() || !sameShaderParams(now, before)) {
        part["shader"] = now.getShaderPath();
        json params = json::object();
        for (const auto &[paramName, param] : now.getShaderParams())
          params[paramName] = shaderValueToJson(param.value);
        if (!params.empty())
          part["shaderParams"] = std::move(params);
      }
    }

    if (!part.empty()) {
      part["part"] = i;
      parts.push_back(std::move(part));
    }
  }
  if (!parts.empty())
    data["parts"] = std::move(parts);
  return data;
}

void SceneSerializer::loadModel(Entity entity, const json &data) {
  auto &resources = m_systemManager.getSystem<ResourceSystem>();
  // Finding a file asks the disk: once per model file of a scene, not once per entity
  const std::string path = data.at("path").get<std::string>();
  std::string &resolved = m_resolvedModels[path];
  if (resolved.empty())
    resolved = EngineConfig::resolveAsset(path);
  ModelLoadResult loaded = resources.loadModel(resolved);
  if (!m_creatingEntities)
    m_resolvedModels.clear(); // a component set by itself: the file may be another one the next time
  m_componentManager.addInPlace<Model>(entity, loaded.meshHandle, std::move(loaded.materialHandles),
                                       data.value("opacity", 1.0f));
  Model &loadedModel = m_componentManager.get<Model>(entity);
  loadedModel.lod = data.value("lod", true);
  const std::string occluder = data.value("occluder", std::string("auto"));
  loadedModel.occluder = occluder == "always"  ? OccluderMode::Always
                         : occluder == "never" ? OccluderMode::Never
                                               : OccluderMode::Auto;
  loadedModel.occludable = data.value("occludable", true);
  if (data.contains("static"))
    loadedModel.staticMode = data.at("static").get<bool>() ? StaticMode::Yes : StaticMode::No;
  if (data.contains("impostor"))
    loadedModel.impostor = data.at("impostor").get<bool>() ? ImpostorMode::Yes : ImpostorMode::No;
  loadedModel.lightmapScale = data.value("lightmapScale", 1.0f);

  for (const json &part : data.value("parts", json::array())) {
    const int index = part.at("part").get<int>();
    // A part the model does not have: a huge number would make the hidden-parts list gigabytes long
    if (index < 0 || index >= static_cast<int>(loadedModel.materialHandles.size())) {
      LOG_W("[SceneSerializer] %s has no part %d; its settings are skipped", data.at("path").get<std::string>().c_str(),
            index);
      continue;
    }
    if (part.contains("visible") && part["visible"].is_boolean())
      loadedModel.setPartVisible(static_cast<size_t>(index), part["visible"].get<bool>());
    // The material file first: the settings below change this entity's copy of it
    if (part.contains("material")) {
      if (part["material"].is_string())
        resources.setMaterial(entity, index, part["material"].get<std::string>());
      else
        LOG_W("[SceneSerializer] %s part %d: \"material\" should be a material file's path",
              data.at("path").get<std::string>().c_str(), index);
    }
    if (part.contains("color"))
      resources.setSolidColor(entity, index, part["color"].get<glm::vec3>());
    if (part.contains("textures"))
      for (const auto &[slot, name] : kTextureSlots)
        if (part["textures"].contains(name))
          resources.setTexture(entity, index, slot, part["textures"][name].get<std::string>());
    if (part.contains("tint") && part["tint"].is_array() && part["tint"].size() == 4) {
      glm::vec4 tint(1.0f);
      bool numbers = true;
      for (int c = 0; c < 4; ++c) {
        numbers = numbers && part["tint"][c].is_number();
        if (numbers)
          tint[c] = part["tint"][c].get<float>();
      }
      if (numbers)
        resources.setTint(entity, index, tint);
    }
    if (part.contains("emission"))
      resources.setEmission(entity, index, part["emission"].value("color", glm::vec3(0.0f)),
                            part["emission"].value("strength", 0.0f));
    if (part.contains("metallic"))
      resources.setMetallic(entity, index, part["metallic"].get<float>());
    if (part.contains("roughness"))
      resources.setRoughness(entity, index, part["roughness"].get<float>());
    if (part.contains("unlit"))
      resources.setUnlit(entity, index, part["unlit"].get<bool>());
    if (part.contains("screenReflections") && part["screenReflections"].is_boolean())
      resources.setScreenReflections(entity, index, part["screenReflections"].get<bool>());
    if (part.contains("heightScale") && part["heightScale"].is_number())
      resources.setHeightScale(entity, index, part["heightScale"].get<float>());
    if (part.contains("refraction") && part["refraction"].is_number())
      resources.setRefraction(entity, index, part["refraction"].get<float>());
    // Scenes saved before PBR have the Blinn-Phong exponent; "roughness" wins when both are there
    else if (part.contains("shininess"))
      resources.setRoughness(entity, index, std::sqrt(2.0f / (std::max(part["shininess"].get<float>(), 0.0f) + 2.0f)));
    // The shader before its values; a shader that does not compile still keeps its path and values (see
    // ResourceSystem::setMaterialShader), so the scene saves again as it was
    if (part.contains("shader") && part["shader"].is_string()) {
      resources.setShader(entity, index, part["shader"].get<std::string>());
      if (part.contains("shaderParams") && part["shaderParams"].is_object())
        for (const auto &[paramName, saved] : part["shaderParams"].items())
          if (std::optional<ShaderValue> value = shaderValueFromJson(saved))
            resources.setShaderParam(entity, index, paramName, *value);
    }
  }
}

SceneSerializer::json SceneSerializer::entitiesToJson(const std::vector<Entity> &entities, Entity root,
                                                      std::vector<Entity> *written) const {
  // Parents are written as their place in this list, since entity numbers change from run to run
  std::vector<Entity> saved;
  std::vector<json> entries;
  for (Entity entity : entities) {
    json components = json::object();
    // A prefab holds a nested instance as one entry: its place and the link, not the entities of the other prefab
    std::optional<json> link;
    if (root != -1 && entity != root && canReference(entity))
      link = nestedLink(entity);
    for (const Serializer &serializer : m_serializers) {
      if (link && serializer.key != "Transform")
        continue;
      try {
        if (std::optional<json> data = serializer.save(entity))
          components[serializer.key] = std::move(*data);
      } catch (const std::exception &error) {
        LOG_W("[Scene] Could not save %s of entity %d: %s", serializer.key.c_str(), entity, error.what());
      }
    }
    if (link)
      components["PrefabInstance"] = *link;
    if (components.empty())
      continue; // nothing that can be saved, e.g. only game components without a serializer
    if (entity == root && components.contains("Transform"))
      components["Transform"]["position"] = {0.0f, 0.0f, 0.0f}; // a prefab's root sits where it is instantiated
    if (!link && root != -1) {                                  // the entities of a prefab file are not linked to it
      components.erase("PrefabInstance");
      components.erase("PrefabPart");
    }

    json entry;
    if (const Name *name = m_componentManager.tryGet<Name>(entity); name && !link)
      entry["name"] = name->name;
    // The entity's name in save games (scenes only: a prefab's copies each get their own) and whether it respawns
    if (const SaveId *saveId = m_componentManager.tryGet<SaveId>(entity); saveId && !link) {
      if (root == -1 && !saveId->id.empty())
        entry["id"] = saveId->id;
      if (saveId->respawns)
        entry["respawn"] = true;
    }
    entry["components"] = std::move(components);
    saved.push_back(entity);
    entries.push_back(std::move(entry));
  }
  for (size_t i = 0; i < saved.size(); ++i) {
    const Parent *parent = saved[i] == root ? nullptr : m_componentManager.tryGet<Parent>(saved[i]);
    if (!parent)
      continue;
    auto it = std::find(saved.begin(), saved.end(), parent->entity);
    if (it != saved.end()) {
      json linkData = {{"parent", it - saved.begin()}, {"local", parent->local}};
      if (!parent->bone.empty())
        linkData["bone"] = parent->bone;
      entries[i]["components"]["Parent"] = std::move(linkData);
    }
  }
  json list = json::array();
  for (json &entry : entries)
    list.push_back(std::move(entry));
  if (written)
    *written = std::move(saved);
  return list;
}

namespace {
// What a scene file says of an area's environment; also part of the fingerprint, so editing it is a change
nlohmann::json environmentJson(const AreaEnvironment &env) {
  using nlohmann::json;
  json e = {{"blendDistance", env.blendDistance}, {"priority", env.priority}};
  if (env.overrideSkyColor)
    e["skyColor"] = json::array({env.skyColor.x, env.skyColor.y, env.skyColor.z});
  if (env.overrideSky && !env.skyPath.empty()) {
    e["sky"] = {{"path", env.skyPath}, {"intensity", env.skyIntensity}, {"rotation", env.skyRotation}};
  }
  if (env.overrideAmbient) {
    e["ambient"] = {{"color", json::array({env.ambientColor.x, env.ambientColor.y, env.ambientColor.z})},
                    {"intensity", env.ambientIntensity},
                    {"environmentIntensity", env.environmentIntensity}};
  }
  if (env.overrideFog) {
    e["fog"] = {{"enabled", env.fogEnabled},
                {"mode", env.fogMode == 1 ? "exponential" : "linear"},
                {"color", json::array({env.fogColor.x, env.fogColor.y, env.fogColor.z})},
                {"start", env.fogStart},
                {"finish", env.fogFinish},
                {"density", env.fogDensity}};
  }
  if (env.overrideSun) {
    json s = {{"color", json::array({env.sunColor.x, env.sunColor.y, env.sunColor.z})},
              {"intensity", env.sunIntensity},
              {"direction", json::array({env.sunDirection.x, env.sunDirection.y, env.sunDirection.z})}};
    if (!env.sunShadows)
      s["shadows"] = false;
    e["sun"] = std::move(s);
  }
  if (env.overrideMusic && !env.music.empty()) {
    e["music"] = {{"path", env.music}, {"volume", env.musicVolume}, {"fade", env.musicFade}};
  }
  return e;
}

} // namespace

bool SceneSerializer::writeFile(const std::string &path, json entities, const std::optional<json> &layersToWrite,
                                const SceneWorld &world, const std::string &kind, bool isGameLayer) const {
  json scene;
  const std::string resolved = EngineConfig::resolveAsset(path);
  // Preserve unknown top-level keys of the file being rewritten (and for game.json, keys loadGameLayer ignores)
  if (PathUtils::exists(resolved)) {
    std::ifstream existingFile(resolved);
    if (existingFile) {
      try {
        json existing = json::parse(existingFile);
        if (existing.is_object()) {
          static const std::unordered_set<std::string> kSceneKeys = {
              "format", "version", "kind",       "focus",  "loadDistance", "unloadDistance",
              "areas",  "world",   "worldFocus", "layers", "entities"};
          static const std::unordered_set<std::string> kGameKeys = {"format", "version", "layers", "entities"};
          const auto &managed = isGameLayer ? kGameKeys : kSceneKeys;
          for (auto it = existing.begin(); it != existing.end(); ++it)
            if (!managed.count(it.key()))
              scene[it.key()] = it.value();
        }
      } catch (const std::exception &) {
      }
    }
  }
  scene["format"] = kFormat;
  scene["version"] = kVersion;
  if (!isGameLayer) {
    if (!kind.empty())
      scene["kind"] = kind;
    if (!world.areas.empty()) {
      if (!world.focus.empty())
        scene["focus"] = world.focus;
      if (world.loadDistance >= 0.0f)
        scene["loadDistance"] = world.loadDistance;
      if (world.unloadDistance >= 0.0f)
        scene["unloadDistance"] = world.unloadDistance;
      json areas = json::array();
      for (const SceneArea &area : world.areas) {
        json entry = {{"scene", area.scene}, {"load", areaLoadModeName(area.load)}};
        if (area.hasBounds || area.load == AreaLoadMode::Distance) {
          entry["bounds"] = {{"min", json::array({area.min.x, area.min.y, area.min.z})},
                             {"max", json::array({area.max.x, area.max.y, area.max.z})}};
        }
        if (area.autoBounds) {
          entry["autoBounds"] = true;
          entry["margin"] = area.margin;
        }
        const bool writeLoad =
            (area.ownLoadDistance || (area.ownDistances && !area.ownUnloadDistance)) && area.loadDistance >= 0.0f;
        const bool writeUnload =
            (area.ownUnloadDistance || (area.ownDistances && !area.ownLoadDistance)) && area.unloadDistance >= 0.0f;
        if (writeLoad)
          entry["loadDistance"] = area.loadDistance;
        if (writeUnload)
          entry["unloadDistance"] = area.unloadDistance;
        if (area.environment.enabled) {
          entry["environment"] = environmentJson(area.environment);
        }
        areas.push_back(std::move(entry));
      }
      scene["areas"] = std::move(areas);
    } else if (!world.world.empty()) {
      // Migration of a v2 world file failed on load: preserve original "world"/"worldFocus" so nothing is lost on save
      scene["world"] = world.world;
      if (!world.focus.empty())
        scene["worldFocus"] = world.focus;
      LOG_W("[Scene] %s: keeping original \"world\" (%s) because the world file could not be read", path.c_str(),
            world.world.c_str());
    } else if (!world.focus.empty()) {
      scene["focus"] = world.focus;
    }
  }
  if (layersToWrite && !layersToWrite->empty())
    scene["layers"] = *layersToWrite;
  scene["entities"] = std::move(entities);
  roundFloats(scene);

  std::error_code error;
  std::filesystem::create_directories(std::filesystem::path(resolved).parent_path(), error);
  std::ofstream file(resolved);
  if (!file) {
    LOG_E("[Scene] Could not write %s", resolved.c_str());
    return false;
  }
  file << compactNumberArrays(scene.dump(2, ' ', false, json::error_handler_t::replace)) << '\n';
  LOG_I("[Scene] Saved %zu entities to %s", scene["entities"].size(), resolved.c_str());
  return static_cast<bool>(file);
}

std::string SceneSerializer::freeTerrainPath() const {
  for (int number = 1;; ++number) {
    std::string path = "terrains/terrain_" + std::to_string(number) + ".terrain";
    bool taken = false;
    m_componentManager.forEachComponent<Terrain>(
        [&](Entity, Terrain &terrain) { taken = taken || terrain.path == path; });
    std::error_code error;
    if (!taken && !std::filesystem::exists(EngineConfig::resolveAsset(path), error))
      return path;
  }
}

bool SceneSerializer::save(const std::string &path, bool includeRuntime, int scene) const {
  std::vector<Entity> entities;
  for (Entity entity : m_entityManager.entities()) {
    const bool wanted =
        scene != -1 ? m_entityManager.sceneOf(entity) == scene
                    : !m_entityManager.isInGame(entity) && (includeRuntime || !m_entityManager.isRuntime(entity));
    if (wanted)
      entities.push_back(entity);
  }
  std::sort(entities.begin(), entities.end()); // creation order, so saving twice gives the same file
  m_writeOverrides = true;                     // linked prefab instances record what they changed from their file
  json list = entitiesToJson(entities, -1);
  m_writeOverrides = false;
  // The areas/focus/kind of the scene saved (of the active one when every scene goes into the file)
  const int targetId = scene != -1 ? scene : m_entityManager.activeScene();
  const EntityManager::Scene *owner = m_entityManager.findScene(targetId);
  const bool isGameLayer = owner && owner->id == m_entityManager.gameSceneId();
  std::optional<json> layersToWrite;
  if (m_layers) {
    if (m_gameLayers || !m_sceneLayers.empty()) {
      const std::string targetKey = owner && !owner->key.empty() ? owner->key : sceneKey(path);
      if (isGameLayer) {
        if (m_gameLayers)
          layersToWrite = m_gameLayers->second;
      } else {
        for (const auto &entry : m_sceneLayers)
          if (entry.first == targetKey) {
            layersToWrite = entry.second;
            break;
          }
      }
    } else if (!m_layers->isDefault()) {
      layersToWrite = m_layers->toJson();
    }
  }
  return writeFile(path, std::move(list), layersToWrite, owner ? owner->world : SceneWorld{},
                   owner ? owner->kind : std::string{}, isGameLayer);
}

// What the engine fills in by itself, out of entries as entitiesToJson writes them: a state machine plays its own
// Animator and gives its parameters their initial values when it starts (when the model has loaded, a few frames after
// the scene), the character sets the parameters read from it, and what follows a bone takes the bone's pose
void SceneSerializer::withoutDerivedState(json &list) const {
  if (!list.is_array())
    return;
  for (json &entry : list) {
    if (!entry.is_object() || !entry.contains("components") || !entry["components"].is_object())
      continue;
    json &components = entry["components"];
    if (components.contains("Parent") && components["Parent"].is_object()) {
      const json &parent = components["Parent"];
      if (parent.contains("bone") && parent["bone"].is_string() && !parent["bone"].get<std::string>().empty())
        components.erase("Transform");
    }
    if (!components.contains("AnimationStateMachine") || !components["AnimationStateMachine"].is_object())
      continue;
    json &machine = components["AnimationStateMachine"];
    // Only a machine that runs drives the Animator: without a usable file, the Animator is the scene's own
    const std::shared_ptr<const AnimationGraph> graph =
        m_systemManager.getSystem<AnimationSystem>().graph(machine.value("path", std::string()));
    if (!graph)
      continue;
    components.erase("Animator");
    if (!machine.contains("params") || !machine["params"].is_object())
      continue;
    json &params = machine["params"]; // floats both here and in the graph: an exact comparison holds
    for (auto it = params.begin(); it != params.end();) {
      const auto declared = graph->params.find(it.key());
      const bool derived = declared != graph->params.end() &&
                           (declared->second.source != AnimationGraph::Source::None ||
                            (it.value().is_number() && it.value().get<float>() == declared->second.initial));
      it = derived ? params.erase(it) : std::next(it);
    }
  }
}

std::string SceneSerializer::fingerprint(int scene) const {
  std::vector<Entity> entities;
  for (Entity entity : m_entityManager.entities())
    if (scene == -1 || m_entityManager.sceneOf(entity) == scene)
      entities.push_back(entity);
  std::sort(entities.begin(), entities.end());
  json list = entitiesToJson(entities, -1);
  withoutDerivedState(list);
  std::string text = list.dump(-1, ' ', false, json::error_handler_t::replace);
  if (scene == -1) { // moving an entity to another scene is a change, though what each holds may not differ
    for (Entity entity : entities)
      text += ',' + std::to_string(m_entityManager.sceneOf(entity));
  }
  // The areas, focus and kind a scene carries are part of it too (an edit of them is a change)
  for (const EntityManager::Scene &open : m_entityManager.scenes()) {
    if (scene != -1 && open.id != scene)
      continue;
    if (!open.kind.empty())
      text += "|kind:" + open.kind;
    if (!open.world.world.empty() || !open.world.focus.empty() || !open.world.areas.empty()) {
      text += "|world:" + open.world.world + "|" + open.world.focus + "|" + std::to_string(open.world.loadDistance) +
              "|" + std::to_string(open.world.unloadDistance);
      for (const SceneArea &area : open.world.areas) {
        text += "|area:" + area.scene + ":" + areaLoadModeName(area.load) + ":" + (area.hasBounds ? "1" : "0") + ":" +
                std::to_string(area.min.x) + "," + std::to_string(area.min.y) + "," + std::to_string(area.min.z) + ":" +
                std::to_string(area.max.x) + "," + std::to_string(area.max.y) + "," + std::to_string(area.max.z) + ":" +
                (area.ownDistances ? "1" : "0") + ":" + std::to_string(area.loadDistance) + ":" +
                std::to_string(area.unloadDistance) + ":" + (area.autoBounds ? "1" : "0") + ":" +
                std::to_string(area.margin);
        if (area.environment.enabled)
          text += ":" + environmentJson(area.environment).dump(-1, ' ', false, json::error_handler_t::replace);
      }
    }
  }
  return text;
}

std::string SceneSerializer::sceneKey(const std::string &path) {
  if (path.empty())
    return {};
  return std::filesystem::path(EngineConfig::resolveAsset(path)).lexically_normal().generic_string();
}

bool SceneSerializer::savePrefab(Entity root, const std::string &path) const {
  if (!m_entityManager.isAlive(root)) {
    LOG_E("[Scene] savePrefab: entity %d does not exist", root);
    return false;
  }
  const std::vector<Entity> entities = prefabEntities(root);
  const std::string cycle = nestingCycle(
      std::filesystem::path(EngineConfig::resolveAsset(path)).lexically_normal().generic_string(), root, entities);
  if (!cycle.empty()) {
    LOG_E("[Scene] Not writing %s: it would contain itself (through %s)", EngineConfig::resolveAsset(path).c_str(),
          cycle.c_str());
    return false;
  }
  noteFileBefore(EngineConfig::resolveAsset(path));
  return writeFile(path, entitiesToJson(entities, root));
}

std::string SceneSerializer::copyToJson(Entity root) const { return copyToJson(std::vector<Entity>{root}); }

std::string SceneSerializer::copyToJson(const std::vector<Entity> &roots) const {
  std::vector<Entity> entities;
  auto &transformSystem = m_systemManager.getSystem<TransformSystem>();
  for (Entity root : roots) {
    if (!m_entityManager.isAlive(root) || std::find(entities.begin(), entities.end(), root) != entities.end())
      continue;
    entities.push_back(root);
    for (Entity descendant : transformSystem.getDescendants(m_componentManager, root))
      if (std::find(entities.begin(), entities.end(), descendant) == entities.end())
        entities.push_back(descendant);
  }
  if (entities.empty())
    return {};
  // No root given: the roots keep their positions; their parents are not in the list, so they are not written either
  std::vector<Entity> written;
  json list = entitiesToJson(entities, -1, &written);
  // A part of a prefab copied without its instance's root would link to nothing (or to the wrong instance, pasted
  // under another): it becomes a plain entity
  for (size_t i = 0; i < written.size(); ++i)
    if (list[i]["components"].contains("PrefabPart") &&
        std::find(entities.begin(), entities.end(), instanceRoot(written[i])) == entities.end())
      list[i]["components"].erase("PrefabPart");
  json scene = {{"format", kFormat}, {"version", kVersion}, {"entities", std::move(list)}};
  roundFloats(scene);
  return scene.dump(-1, ' ', false, json::error_handler_t::replace);
}

std::vector<Entity> SceneSerializer::pasteFromJson(const std::string &text) {
  json scene = json::parse(text, nullptr, false);
  if (scene.is_discarded() || !isSceneFile(scene))
    return {};
  if (sceneVersion(scene) < 4) // copied by an older build
    migrateSunShadows(scene);
  separateHurtboxes(scene["entities"]);
  std::vector<Entity> created = createEntities(scene["entities"], false); // copies are other entities: new ids
  m_loadedOverrides.clear(); // a pasted instance is as it was copied, not brought up to date with its file
  return created;
}

std::optional<SceneSerializer::json> SceneSerializer::readFile(const std::string &path, bool log) const {
  std::string resolved = EngineConfig::resolveAsset(path);
  std::ifstream file(resolved);
  if (!file) {
    if (log)
      LOG_E("[Scene] Could not open %s", resolved.c_str());
    return std::nullopt;
  }
  json scene;
  try {
    scene = json::parse(file);
  } catch (const json::parse_error &error) {
    if (log)
      LOG_E("[Scene] %s is not valid JSON: %s", resolved.c_str(), error.what());
    return std::nullopt;
  }
  if (!isSceneFile(scene)) {
    if (log)
      LOG_E("[Scene] %s is not a scene file", resolved.c_str());
    return std::nullopt;
  }
  const int version = sceneVersion(scene);
  if (version > kVersion)
    LOG_W("[Scene] %s is from a newer engine (version %d); loading what this one knows", resolved.c_str(), version);
  if (version < 2) {
    try { // a value of the wrong type in an old file: the file is refused, not the engine stopped
      migrateLights(scene, resolved);
    } catch (const json::exception &error) {
      if (log)
        LOG_E("[Scene] %s could not be brought up to date: %s", resolved.c_str(), error.what());
      return std::nullopt;
    }
  }
  if (version < 4)
    migrateSunShadows(scene);
  if (version < kVersion)
    scene["version"] = kVersion;
  renameCubemaps(scene["entities"]);
  separateHurtboxes(scene["entities"]);
  return scene;
}

// A deterministic id for an entry of a scene file that has none: the same file gives the same ids at every load
static std::string fallbackSaveId(const std::string &name, int occurrence) {
  uint32_t hash = 2166136261u; // FNV-1a
  for (char c : name + "#" + std::to_string(occurrence)) {
    hash ^= static_cast<unsigned char>(c);
    hash *= 16777619u;
  }
  char text[9];
  std::snprintf(text, sizeof(text), "%08x", hash);
  return text;
}

std::string SceneSerializer::newSaveId() {
  static std::mt19937 generator{std::random_device{}()};
  char text[9];
  std::snprintf(text, sizeof(text), "%08x", static_cast<uint32_t>(generator()));
  return text;
}

size_t SceneSerializer::assignSaveIds(int scene) {
  std::vector<Entity> entities = m_entityManager.entitiesOf(scene);
  std::unordered_set<std::string> taken;
  std::vector<Entity> missing;
  for (Entity entity : entities) {
    SaveId *saveId = m_componentManager.tryGet<SaveId>(entity);
    if (saveId && !saveId->id.empty() && taken.insert(saveId->id).second)
      continue;
    if (saveId && !saveId->id.empty())
      LOG_W("[Scene] Two entities share the save id %s; entity %d gets a new one", saveId->id.c_str(), entity);
    missing.push_back(entity);
  }
  for (Entity entity : missing) {
    std::string id;
    do
      id = newSaveId();
    while (!taken.insert(id).second);
    if (SaveId *saveId = m_componentManager.tryGet<SaveId>(entity))
      saveId->id = std::move(id); // keeping whether it respawns
    else
      m_componentManager.addInPlace<SaveId>(entity, SaveId{std::move(id), false});
  }
  return missing.size();
}

std::vector<Entity> SceneSerializer::createEntities(const json &entries, bool keepIds) {
  std::vector<Entity> created;
  m_loadedOverrides.clear();
  // Where model files are is remembered for as long as this runs (it can run inside itself)
  struct Creating {
    SceneSerializer &serializer;
    explicit Creating(SceneSerializer &s) : serializer(s) { ++serializer.m_creatingEntities; }
    ~Creating() {
      if (--serializer.m_creatingEntities == 0)
        serializer.m_resolvedModels.clear();
    }
  } creating(*this);
  std::unordered_set<std::string> takenIds; // of this file: ids are unique within a scene
  std::unordered_map<std::string, int> nameCount;
  if (keepIds)
    for (const json &entry : entries)
      if (entry.is_object() && entry.contains("id") && entry["id"].is_string())
        takenIds.insert(entry["id"].get<std::string>());
  std::unordered_set<std::string> usedIds;
  struct Link {
    Entity child;
    size_t parentIndex;
    std::string bone;
    Transform local;
  };
  std::vector<Link> links;
  std::unordered_map<std::string_view, size_t> places; // of the serializers, by key
  for (size_t i = 0; i < m_serializers.size(); ++i)
    places.emplace(m_serializers[i].key, i);
  std::vector<std::pair<size_t, const json *>> present;

  for (const json &entry : entries) {
    Entity entity = m_entityManager.createEntity();
    created.push_back(entity); // even for an entry that is not an object: parents are named by their place in the file
    if (!entry.is_object()) {
      LOG_W("[Scene] Entry %zu of the file is not an object; it is an empty entity", created.size() - 1);
      continue;
    }
    const auto nameField = entry.find("name");
    const std::string entryName =
        nameField != entry.end() && nameField->is_string() ? nameField->get<std::string>() : "";
    if (nameField != entry.end())
      m_componentManager.addInPlace<Name>(entity, entryName);
    const auto respawnField = entry.find("respawn");
    const bool respawns = respawnField != entry.end() && respawnField->is_boolean() && respawnField->get<bool>();
    if (keepIds) {
      std::string id = entry.contains("id") && entry["id"].is_string() ? entry["id"].get<std::string>() : std::string();
      if (!id.empty() && !usedIds.insert(id).second) {
        LOG_W("[Scene] Two entities of the file share the save id %s; the later one gets another", id.c_str());
        id.clear();
      }
      if (id.empty()) {
        int &occurrence = nameCount[entryName];
        do
          id = fallbackSaveId(entryName, occurrence++);
        while (takenIds.count(id) || !usedIds.insert(id).second);
      }
      m_componentManager.addInPlace<SaveId>(entity, SaveId{std::move(id), respawns});
    } else if (respawns) {
      m_componentManager.addInPlace<SaveId>(entity, SaveId{std::string(), true});
    }

    static const json kNoComponents = json::object();
    const json &components =
        entry.contains("components") && entry["components"].is_object() ? entry["components"] : kNoComponents;
    // What this entity has, in the serializers' order (looking for each of them in every entity is slower)
    present.clear();
    for (const auto &item : components.items()) {
      const std::string &key = item.key();
      if (const auto known = places.find(key); known != places.end())
        present.emplace_back(known->second, &item.value());
      else if (key != "Parent" && m_warnedKeys.insert(key).second)
        LOG_W("[Scene] No serializer for component \"%s\"; it is skipped", key.c_str());
    }
    std::sort(present.begin(), present.end());
    for (const auto &[place, data] : present) {
      const Serializer &serializer = m_serializers[place];
      try {
        serializer.load(entity, *data);
      } catch (const std::exception &error) {
        LOG_W("[Scene] Could not load %s of entity %d: %s", serializer.key.c_str(), entity, error.what());
      }
    }
    // Parents can come later in the file: linked once every entity exists
    if (components.contains("Parent")) {
      try {
        const json &parent = components["Parent"];
        links.push_back({entity, parent.at("parent").get<size_t>(), parent.value("bone", std::string()),
                         parent.value("local", Transform())});
      } catch (const std::exception &error) {
        LOG_W("[Scene] Could not load Parent of entity %d: %s", entity, error.what());
      }
    }
  }

  for (const Link &link : links) {
    if (link.parentIndex >= created.size()) {
      LOG_W("[Scene] Entity %d names parent %zu, past the end of the file", link.child, link.parentIndex);
      continue;
    }
    // The file holds both the child's place in the world and relative to its parent; the parent's says where the
    // parent was, so nothing moves until one of them does
    Parent &parent = m_componentManager.addInPlace<Parent>(link.child);
    parent.entity = created[link.parentIndex];
    parent.bone = link.bone;
    parent.local = link.local;
    parent.lastLocal = link.local;
    if (const Transform *world = m_componentManager.tryGet<Transform>(link.child))
      parent.lastWorld = *world;
    if (parent.bone.empty()) {
      if (const Transform *parentWorld = m_componentManager.tryGet<Transform>(parent.entity))
        parent.lastParent = *parentWorld;
    }
  }
  return created;
}

void SceneSerializer::mergeSceneLayers(const json &scene, const std::string &key, bool additive, bool isGame) {
  if (!m_layers)
    return;
  // Still as the last merge left them: nothing changed them since (code's changes in between become the base)
  const bool untouched = m_sceneLayersMerged && m_layers->version() == m_sceneLayersVersion;
  if (!additive) {
    // Back to the base first, so the previous scene's layers do not stay (but the Game layer's survive)
    if (untouched)
      m_layers->fromJson(m_baseLayers);
    m_baseLayers = m_layers->toJson();
    m_sceneLayersMerged = false;
    m_sceneLayers.clear();
    if (m_gameLayers) {
      m_layers->merge(m_gameLayers->second);
      m_sceneLayersMerged = true;
      m_sceneLayersVersion = m_layers->version();
    }
  } else if (!untouched) {
    m_baseLayers = m_layers->toJson();
    m_sceneLayersMerged = false;
    m_sceneLayers.clear();
    m_gameLayers.reset();
  }
  const auto layers = scene.find("layers");
  if (layers == scene.end() || !layers->is_object())
    return;
  m_layers->merge(*layers);
  if (isGame)
    m_gameLayers = std::make_pair(key, *layers);
  else
    m_sceneLayers.emplace_back(key, *layers);
  m_sceneLayersMerged = true;
  m_sceneLayersVersion = m_layers->version();
}

void SceneSerializer::unmergeSceneLayers(const std::string &key) {
  bool removed = false;
  if (m_gameLayers && m_gameLayers->first == key) {
    m_gameLayers.reset();
    removed = true;
  } else {
    const auto found =
        std::find_if(m_sceneLayers.begin(), m_sceneLayers.end(), [&](const auto &entry) { return entry.first == key; });
    if (found != m_sceneLayers.end()) {
      m_sceneLayers.erase(found);
      removed = true;
    }
  }
  if (!removed)
    return;
  if (!m_layers || !m_sceneLayersMerged || m_layers->version() != m_sceneLayersVersion)
    return; // code changed the layers since: they are its now
  m_layers->fromJson(m_baseLayers);
  if (m_gameLayers)
    m_layers->merge(m_gameLayers->second);
  for (const auto &entry : m_sceneLayers)
    m_layers->merge(entry.second);
  m_sceneLayersMerged = m_gameLayers.has_value() || !m_sceneLayers.empty();
  m_sceneLayersVersion = m_layers->version();
}

static bool readBoundsVec3(const SceneSerializer::json &object, const char *key, glm::vec3 &out) {
  const auto found = object.find(key);
  if (found == object.end() || !found->is_array() || found->size() != 3)
    return false;
  for (const auto &v : *found)
    if (!v.is_number())
      return false;
  out = glm::vec3((*found)[0].get<float>(), (*found)[1].get<float>(), (*found)[2].get<float>());
  return std::isfinite(out.x + out.y + out.z);
}

// The streaming areas and focus a scene file carries (format v3 `areas`/`focus`, or v2 `world`/`worldFocus` migrated on
// load).
static SceneWorld worldOf(const SceneSerializer::json &scene) {
  SceneWorld world;
  if (scene.contains("focus") && scene["focus"].is_string())
    world.focus = scene["focus"].get<std::string>();
  else if (scene.contains("worldFocus") && scene["worldFocus"].is_string())
    world.focus = scene["worldFocus"].get<std::string>();

  if (scene.contains("loadDistance") && scene["loadDistance"].is_number())
    world.loadDistance = scene["loadDistance"].get<float>();
  if (scene.contains("unloadDistance") && scene["unloadDistance"].is_number())
    world.unloadDistance = scene["unloadDistance"].get<float>();

  if (scene.contains("areas") && scene["areas"].is_array()) {
    for (const auto &entry : scene["areas"]) {
      if (!entry.is_object() || !entry.contains("scene") || !entry["scene"].is_string())
        continue;
      SceneArea area;
      area.scene = entry["scene"].get<std::string>();
      if (area.scene.empty())
        continue;
      if (const auto bounds = entry.find("bounds"); bounds != entry.end() && bounds->is_object()) {
        glm::vec3 bmin{0.0f}, bmax{0.0f};
        if (readBoundsVec3(*bounds, "min", bmin) && readBoundsVec3(*bounds, "max", bmax)) {
          area.hasBounds = true;
          area.min = bmin;
          area.max = bmax;
        }
      }
      if (entry.contains("load") && entry["load"].is_string()) {
        if (const auto parsed = areaLoadModeFromName(entry["load"].get<std::string>()))
          area.load = *parsed;
        else
          area.load = area.hasBounds ? AreaLoadMode::Distance : AreaLoadMode::Always;
      } else {
        area.load = area.hasBounds ? AreaLoadMode::Distance : AreaLoadMode::Always;
      }
      // D6: a `distance` area without bounds logs a warning and is treated as `script`
      if (area.load == AreaLoadMode::Distance && !area.hasBounds) {
        LOG_W("[Scene] area %s: load mode \"distance\" has no bounds; treating as \"script\"", area.scene.c_str());
        area.load = AreaLoadMode::Script;
      }
      if (entry.contains("loadDistance") && entry["loadDistance"].is_number()) {
        area.loadDistance = entry["loadDistance"].get<float>();
        area.ownLoadDistance = true;
      }
      if (entry.contains("unloadDistance") && entry["unloadDistance"].is_number()) {
        area.unloadDistance = entry["unloadDistance"].get<float>();
        area.ownUnloadDistance = true;
      }
      area.ownDistances = area.ownLoadDistance || area.ownUnloadDistance;
      area.autoBounds = entry.value("autoBounds", false);
      if (entry.contains("margin") && entry["margin"].is_number())
        area.margin = entry["margin"].get<float>();
      if (const auto envIt = entry.find("environment"); envIt != entry.end() && envIt->is_object()) {
        const auto &e = *envIt;
        AreaEnvironment &env = area.environment;
        env.enabled = true;
        if (e.contains("blendDistance") && e["blendDistance"].is_number())
          env.blendDistance = std::max(0.0f, e["blendDistance"].get<float>());
        if (e.contains("priority") && e["priority"].is_number_integer())
          env.priority = e["priority"].get<int>();
        if (readBoundsVec3(e, "skyColor", env.skyColor))
          env.overrideSkyColor = true;
        if (const auto sky = e.find("sky"); sky != e.end()) {
          if (!sky->is_object()) {
            LOG_W("[Scene] area %s: environment.sky must be an object", area.scene.c_str());
          } else {
            const auto pathIt = sky->find("path");
            if (pathIt == sky->end() || !pathIt->is_string() || pathIt->get<std::string>().empty()) {
              LOG_W("[Scene] area %s: environment.sky has no path", area.scene.c_str());
            } else {
              env.overrideSky = true;
              env.skyPath = pathIt->get<std::string>();
              if (const auto it = sky->find("intensity"); it != sky->end()) {
                if (it->is_number())
                  env.skyIntensity = std::max(0.0f, it->get<float>());
                else
                  LOG_W("[Scene] area %s: environment.sky.intensity must be a number", area.scene.c_str());
              }
              if (const auto it = sky->find("rotation"); it != sky->end()) {
                if (it->is_number())
                  env.skyRotation = it->get<float>();
                else
                  LOG_W("[Scene] area %s: environment.sky.rotation must be a number", area.scene.c_str());
              }
            }
          }
        }
        if (const auto amb = e.find("ambient"); amb != e.end() && amb->is_object()) {
          env.overrideAmbient = true;
          readBoundsVec3(*amb, "color", env.ambientColor);
          if (amb->contains("intensity") && (*amb)["intensity"].is_number())
            env.ambientIntensity = (*amb)["intensity"].get<float>();
          if (amb->contains("environmentIntensity") && (*amb)["environmentIntensity"].is_number())
            env.environmentIntensity = (*amb)["environmentIntensity"].get<float>();
        }
        if (const auto fog = e.find("fog"); fog != e.end() && fog->is_object()) {
          env.overrideFog = true;
          if (fog->contains("enabled") && (*fog)["enabled"].is_boolean())
            env.fogEnabled = (*fog)["enabled"].get<bool>();
          if (fog->contains("mode") && (*fog)["mode"].is_string())
            env.fogMode = (*fog)["mode"].get<std::string>() == "exponential" ? 1 : 0;
          readBoundsVec3(*fog, "color", env.fogColor);
          if (fog->contains("start") && (*fog)["start"].is_number())
            env.fogStart = (*fog)["start"].get<float>();
          if (fog->contains("finish") && (*fog)["finish"].is_number())
            env.fogFinish = (*fog)["finish"].get<float>();
          if (fog->contains("density") && (*fog)["density"].is_number())
            env.fogDensity = (*fog)["density"].get<float>();
        }
        if (const auto sun = e.find("sun"); sun != e.end() && sun->is_object()) {
          env.overrideSun = true;
          readBoundsVec3(*sun, "color", env.sunColor);
          if (sun->contains("intensity") && (*sun)["intensity"].is_number())
            env.sunIntensity = (*sun)["intensity"].get<float>();
          readBoundsVec3(*sun, "direction", env.sunDirection);
          if (const auto it = sun->find("shadows"); it != sun->end()) {
            if (it->is_boolean())
              env.sunShadows = it->get<bool>();
            else
              LOG_W("[Scene] area %s: environment.sun.shadows must be a boolean", area.scene.c_str());
          }
        }
        if (const auto mus = e.find("music"); mus != e.end() && mus->is_object()) {
          if (mus->contains("path") && (*mus)["path"].is_string()) {
            env.music = (*mus)["path"].get<std::string>();
            env.overrideMusic = !env.music.empty();
          }
          if (mus->contains("volume") && (*mus)["volume"].is_number())
            env.musicVolume = (*mus)["volume"].get<float>();
          if (mus->contains("fade") && (*mus)["fade"].is_number())
            env.musicFade = (*mus)["fade"].get<float>();
        }
      }
      world.areas.push_back(std::move(area));
    }
    return world;
  }

  // Migration from v2: fold "world" file into v3 areas
  if (scene.contains("world") && scene["world"].is_string()) {
    const std::string worldPath = scene["world"].get<std::string>();
    if (!worldPath.empty()) {
      StreamingWorld legacy;
      std::string err;
      if (readWorldFile(worldPath, legacy, err)) {
        world.world = worldPath; // kept for legacy streamingWorldPath() inspection; v3 Save does not write it
        world.loadDistance = legacy.loadDistance;
        world.unloadDistance = legacy.unloadDistance;
        for (const std::string &s : legacy.always) {
          SceneArea area;
          area.scene = s;
          area.load = AreaLoadMode::Always;
          area.hasBounds = false;
          world.areas.push_back(std::move(area));
        }
        for (const StreamingArea &sa : legacy.areas) {
          SceneArea area;
          area.scene = sa.scene;
          area.load = AreaLoadMode::Distance;
          area.hasBounds = true;
          area.min = sa.min;
          area.max = sa.max;
          area.ownDistances = sa.ownDistances;
          area.loadDistance = sa.loadDistance;
          area.unloadDistance = sa.unloadDistance;
          area.autoBounds = sa.autoBounds;
          area.margin = sa.margin;
          world.areas.push_back(std::move(area));
        }
      } else {
        LOG_E("[Streaming] %s: %s", worldPath.c_str(), err.c_str());
        world.world = worldPath; // applySceneWorld sees it and stops previous streaming
      }
    }
  }
  return world;
}

static std::string kindOf(const SceneSerializer::json &scene) {
  return scene.contains("kind") && scene["kind"].is_string() ? scene["kind"].get<std::string>() : std::string{};
}

std::string SceneSerializer::readKind(const std::string &path) {
  std::ifstream file(EngineConfig::resolveAsset(path));
  if (!file)
    return {};
  json parsed = json::parse(file, nullptr, false);
  if (parsed.is_discarded() || !parsed.is_object())
    return {};
  return kindOf(parsed);
}

bool SceneSerializer::load(const std::string &path, std::optional<json> prepared) {
  const std::optional<json> scene = prepared ? std::move(prepared) : readFile(path);
  if (!scene)
    return false;
  const std::string key = sceneKey(path);
  mergeSceneLayers(*scene, key, false);
  clear(false); // keep Game layer entities
  m_entityManager.closeAllScenes();
  const int id = m_entityManager.openScene(path, key);
  m_entityManager.setSceneWorld(id, worldOf(*scene));
  m_entityManager.setSceneKind(id, kindOf(*scene));
  m_entityManager.setCreatingInto(id);
  createEntities((*scene)["entities"], true);
  m_entityManager.setCreatingInto(-1);
  syncLoadedInstances();
  LOG_I("[Scene] Loaded %zu entities from %s", (*scene)["entities"].size(), EngineConfig::resolveAsset(path).c_str());
  return true;
}

bool SceneSerializer::loadAdditive(const std::string &path, std::optional<json> prepared) {
  const std::string key = sceneKey(path);
  if (m_entityManager.findSceneByKey(key) != -1) {
    LOG_I("[Scene] %s is already open", EngineConfig::resolveAsset(path).c_str());
    return false;
  }
  const std::optional<json> scene = prepared ? std::move(prepared) : readFile(path);
  if (!scene)
    return false;
  auto &cameraSystem = m_systemManager.getSystem<CameraSystem>();
  const Entity activeCamera = cameraSystem.getActiveCamera();
  const bool hadActiveScene = m_entityManager.activeScene() != -1;
  mergeSceneLayers(*scene, key, true);
  const int id = m_entityManager.openScene(path, key);
  m_entityManager.setSceneWorld(id, worldOf(*scene));
  m_entityManager.setSceneKind(id, kindOf(*scene));
  m_entityManager.setCreatingInto(id);
  const std::vector<Entity> created = createEntities((*scene)["entities"], true);
  m_entityManager.setCreatingInto(-1);
  syncLoadedInstances();
  if (hadActiveScene) {
    bool warnedSky = false, warnedDir = false;
    for (Entity entity : created) {
      if (!warnedSky && m_componentManager.has<Skybox>(entity)) {
        warnedSky = true;
        LOG_W("[Scene] %s: Skybox in an area is ignored (only the scene's Environment counts)", path.c_str());
      }
      if (!warnedDir) {
        if (const Light *light = m_componentManager.tryGet<Light>(entity);
            light && light->type == LightType::Directional) {
          warnedDir = true;
          LOG_W("[Scene] %s: directional light in an area is ignored (only the scene's Environment counts)",
                path.c_str());
        }
      }
    }
  }
  if (activeCamera != -1 && m_entityManager.isAlive(activeCamera))
    cameraSystem.setActiveCamera(activeCamera); // a camera the file marks active does not take the view over
  LOG_I("[Scene] Added %zu entities from %s", (*scene)["entities"].size(), EngineConfig::resolveAsset(path).c_str());
  return true;
}

bool SceneSerializer::loadGameLayer(const std::string &path) {
  const std::optional<json> scene = readFile(path);
  if (!scene)
    return false;
  unloadGameLayer();
  const std::string key = sceneKey(path);
  mergeSceneLayers(*scene, key, true, true);
  const int id = m_entityManager.openGameScene(path, key);
  m_entityManager.setCreatingInto(id);
  createEntities((*scene)["entities"], true);
  m_entityManager.setCreatingInto(-1);
  syncLoadedInstances();
  LOG_I("[Scene] Loaded Game layer (%zu entities) from %s", (*scene)["entities"].size(),
        EngineConfig::resolveAsset(path).c_str());
  return true;
}

void SceneSerializer::unloadGameLayer() {
  const EntityManager::Scene *game = m_entityManager.gameScene();
  if (!game)
    return;
  const int id = game->id;
  const std::string key = game->key;
  auto &sceneSystem = m_systemManager.getSystem<SceneSystem>();
  for (Entity entity : m_entityManager.entitiesOf(id))
    if (m_entityManager.isAlive(entity))
      sceneSystem.destroyEntity(entity);
  m_entityManager.closeGameScene();
  unmergeSceneLayers(key);
}

bool SceneSerializer::unloadScene(int id) {
  const EntityManager::Scene *scene = m_entityManager.findScene(id);
  if (!scene)
    return false;
  const std::string key = scene->key;
  auto &sceneSystem = m_systemManager.getSystem<SceneSystem>();
  for (Entity entity : m_entityManager.entitiesOf(id))
    if (m_entityManager.isAlive(entity))
      sceneSystem.destroyEntity(entity); // its children (all in the same scene) go with it
  m_entityManager.closeScene(id);
  unmergeSceneLayers(key);
  return true;
}

std::vector<Entity> SceneSerializer::instantiate(const std::string &path) {
  const PrefabFile *prefab = prefabFile(EngineConfig::resolveAsset(path), true);
  if (!prefab)
    return {};
  if (prefab->cyclic) {
    LOG_E("[Scene] Prefab %s contains itself (directly or through another prefab); it is not placed",
          EngineConfig::resolveAsset(path).c_str());
    return {};
  }
  std::vector<Entity> created = createEntities(prefab->entities, false);
  m_loadedOverrides.clear();
  if (prefab->root >= 0 && static_cast<size_t>(prefab->root) < created.size()) {
    const Entity root = created[prefab->root];
    std::unordered_set<Entity> references;
    for (Entity entity : created)
      if (m_componentManager.has<PrefabInstance>(entity))
        references.insert(entity); // the nested instances the file holds
    linkEntities(root, EngineConfig::relativePath(EngineConfig::resolveAsset(path)), created, references);
    if (!references.empty()) {
      // The entities of the nested prefabs come in with the rest of the file's parts
      const PrefabFile *file = cachedPrefabFile(EngineConfig::resolveAsset(path));
      const std::unordered_set<Entity> own(created.begin(), created.end());
      syncInstance(root, file->parts, file->opaque, false);
      for (const auto &[key, entity] : collectParts(root))
        if (!own.count(entity))
          created.push_back(entity);
    }
  }
  return created;
}

SceneSerializer::Needs SceneSerializer::needsOf(const json &scene) {
  Needs needs;
  if (scene.is_discarded() || !scene.is_object() || !scene.contains("entities") || !scene["entities"].is_array())
    return needs;
  std::unordered_map<std::string, size_t> models;
  std::unordered_set<std::string> textures, materials;
  const auto readPart = [&](const json &part) {
    if (!part.is_object())
      return;
    if (const auto material = part.find("material"); material != part.end() && material->is_string()) {
      const std::string path = material->get<std::string>();
      if (materials.insert(path).second) {
        std::ifstream file(EngineConfig::resolveAsset(ResourceSystem::canonicalMaterialPath(path)));
        if (file)
          needs.materials.emplace_back(path, MaterialFile::texturesOf(json::parse(file, nullptr, false)));
      }
    }
    if (const auto own = part.find("textures"); own != part.end() && own->is_object())
      for (const auto &[slot, name] : kTextureSlots) {
        const auto path = own->find(name);
        if (path == own->end() || !path->is_string() || path->get_ref<const std::string &>().empty())
          continue;
        std::string resolved = EngineConfig::resolveAsset(path->get<std::string>());
        if (textures.insert(resolved).second)
          needs.textures.emplace_back(std::move(resolved), ResourceSystem::textureKindOf(slot));
      }
  };
  for (const json &entry : scene["entities"]) {
    if (!entry.is_object() || !entry.contains("components") || !entry["components"].is_object())
      continue;
    const json &components = entry["components"];
    if (const auto lightmap = components.find("Lightmap"); lightmap != components.end() && lightmap->is_object())
      if (const auto file = lightmap->find("bakedPath"); file != lightmap->end() && file->is_string())
        needs.lightmaps.push_back(file->get<std::string>());
    const auto model = components.find("Model");
    if (model == components.end() || !model->is_object() || !model->contains("path") || !(*model)["path"].is_string())
      continue;
    std::string resolved = EngineConfig::resolveAsset((*model)["path"].get<std::string>());
    const auto [known, fresh] = models.try_emplace(resolved, needs.models.size());
    if (fresh)
      needs.models.push_back(std::move(resolved));
    if (const auto parts = model->find("parts"); parts != model->end() && parts->is_array())
      for (const json &part : *parts)
        readPart(part);
    const auto body = components.find("RigidBody");
    if (body == components.end() || !components.contains("Transform"))
      continue;
    try {
      const RigidBody settings = body->get<RigidBody>();
      const BodyShape shape = PhysicsSystem::shapeFor(settings.shape, settings.type);
      if (shape == BodyShape::ConvexHull || shape == BodyShape::Mesh)
        needs.shapes.push_back({known->second, shape, components["Transform"].get<Transform>().scale});
    } catch (const json::exception &) { // a value of the wrong type: loading the scene says so
    }
  }
  return needs;
}

void SceneSerializer::clear(bool includeGame) {
  auto &sceneSystem = m_systemManager.getSystem<SceneSystem>();
  std::vector<Entity> entities(m_entityManager.entities().begin(), m_entityManager.entities().end());
  for (Entity entity : entities)
    if (m_entityManager.isAlive(entity) && (includeGame || !m_entityManager.isInGame(entity)))
      sceneSystem.destroyEntity(entity);
}

std::vector<std::string> SceneSerializer::listScenes(const std::string &directory) const {
  std::vector<std::string> scenes;
  std::error_code error;
  for (const std::string &folder : EngineConfig::resolveFolders(directory))
    for (const auto &entry : std::filesystem::directory_iterator(folder, error))
      if (entry.is_regular_file(error) && entry.path().extension() == ".json")
        scenes.push_back(EngineConfig::relativePath(entry.path().string()));
  std::sort(scenes.begin(), scenes.end());
  scenes.erase(std::unique(scenes.begin(), scenes.end()), scenes.end());
  return scenes;
}
