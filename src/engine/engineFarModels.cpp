// Far models (components/farModel.h): making them, and which are drawn. The mesh and its texture are made by
// rendering/farModelBaker.h on a worker thread.

#include "components/camera.h"
#include "components/farModel.h"
#include "components/hidden.h"
#include "components/model.h"
#include "components/parent.h"
#include "components/transform.h"
#include "engine/engine.h"
#include "rendering/farModelBaker.h"
#include "rendering/resources/material.h"
#include "rendering/resources/mesh.h"
#include "systems/render/renderSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/sceneSerializer.h"
#include "systems/scene/transformSystem.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <future>
#include <map>
#include <tuple>

// A bake going on
struct Engine::FarModelBake {
  Entity entity = -1;
  uint64_t hash = 0;
  std::string path;
  std::chrono::steady_clock::time_point start;
  int models = 0;
  size_t trianglesBefore = 0;
  struct Done {
    bool ok = false;
    size_t triangles = 0;
  };
  std::future<Done> done;
};

namespace {
void mix(uint64_t &hash, const void *data, size_t size) {
  for (size_t i = 0; i < size; ++i)
    hash = (hash ^ static_cast<const uint8_t *>(data)[i]) * 1099511628211ull;
}

// A texture as it is stored, at a size that a far model has use for
FarModelSource::Image readTexture(GLuint texture) {
  FarModelSource::Image image;
  GLint previous = 0, first = 0, last = 0;
  glGetIntegerv(GL_TEXTURE_BINDING_2D, &previous);
  glBindTexture(GL_TEXTURE_2D, texture);
  glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, &first);
  glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, &last);
  int level = -1;
  for (int i = first; i <= std::min(last, 16); ++i) {
    GLint width = 0, height = 0;
    glGetTexLevelParameteriv(GL_TEXTURE_2D, i, GL_TEXTURE_WIDTH, &width);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, i, GL_TEXTURE_HEIGHT, &height);
    if (width <= 0 || height <= 0)
      break;
    level = i;
    image.width = width;
    image.height = height;
    if (std::max(width, height) <= 512)
      break;
  }
  if (level >= 0) {
    image.pixels.resize(static_cast<size_t>(image.width) * image.height);
    glGetTexImage(GL_TEXTURE_2D, level, GL_RGBA, GL_UNSIGNED_BYTE, image.pixels.data());
  }
  glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(previous));
  return image;
}
} // namespace

// What a far model stands for now: what is under an entity, or in a scene (-1 is one: what is in no scene file)
Engine::FarModelGroup Engine::farModelOf(Entity entity) {
  const FarModel &far = m_componentManager.get<FarModel>(entity);
  if (!far.area.empty()) {
    const int scene = m_entityManager.findSceneByKey(SceneSerializer::sceneKey(far.area));
    return {-1, scene, scene != -1};
  }
  if (const Parent *parent = m_componentManager.tryGet<Parent>(entity))
    return {parent->entity, -1, true};
  return {-1, m_entityManager.sceneOf(entity), true};
}

std::vector<Entity> Engine::farModelParts(Entity entity) {
  std::vector<Entity> parts;
  const FarModelGroup of = farModelOf(entity);
  if (!of.loaded)
    return parts;
  const Entity group = of.group;
  const int scene = of.scene;
  const auto &resources = m_systemManager.getSystem<ResourceSystem>();
  m_componentManager.forEachComponent<Model>([&](Entity each, Model &model) {
    if (has<FarModel>(each) || has<Hidden>(each) || !has<Transform>(each) || model.opacity < 0.99f ||
        (group == -1 && m_entityManager.sceneOf(each) != scene) || !m_editing.isStaticModel(each) ||
        const_cast<ResourceSystem &>(resources).getMesh(model.meshHandle).isSkinned())
      return;
    if (group != -1) {
      Entity up = each;
      for (int depth = 0; up != -1 && up != group && depth < 1000; ++depth) {
        const Parent *parent = m_componentManager.tryGet<Parent>(up);
        up = parent ? parent->entity : Entity(-1);
      }
      if (up != group)
        return;
    }
    parts.push_back(each);
  });
  std::sort(parts.begin(), parts.end());
  return parts;
}

uint64_t Engine::farModelHash(Entity entity, const std::vector<Entity> &parts) {
  auto &resources = m_systemManager.getSystem<ResourceSystem>();
  const FarModel &far = m_componentManager.get<FarModel>(entity);
  uint64_t hash = 1469598103934665603ull;
  mix(hash, &far.detail, sizeof(far.detail));
  mix(hash, &far.textureSize, sizeof(far.textureSize));
  // Where they are from it, rounded: a group that was moved whole is the same
  const glm::mat4 toLocal = glm::inverse(TransformSystem::calculateModelMatrix(get<Transform>(entity)));
  uint64_t sum = 0; // in any order: loading a scene again may number its entities otherwise
  for (Entity part : parts) {
    const Model &model = get<Model>(part);
    uint64_t one = 1469598103934665603ull;
    const glm::mat4 place = toLocal * TransformSystem::calculateModelMatrix(get<Transform>(part));
    for (int column = 0; column < 4; ++column)
      for (int row = 0; row < 3; ++row) {
        const int64_t value = std::llround(static_cast<double>(place[column][row]) * 100.0);
        mix(one, &value, sizeof(value));
      }
    const std::string path = resources.getMeshPath(model.meshHandle);
    const std::string name = EngineConfig::relativePath(path);
    mix(one, name.data(), name.size());
    for (uint32_t handle : model.materialHandles) {
      const Material &material = resources.getMaterial(handle);
      const glm::vec3 color =
          material.hasDiffuseTexture() ? glm::vec3(material.getBaseColorFactor()) : material.getDiffuseColor();
      const glm::vec3 glow = material.getEmissionColor() * material.getEmissionStrength();
      mix(one, &color, sizeof(color));
      mix(one, &glow, sizeof(glow));
    }
    for (size_t i = 0; i < model.hiddenParts.size(); ++i)
      if (model.hiddenParts[i])
        mix(one, &i, sizeof(i));
    sum += one;
  }
  mix(hash, &sum, sizeof(sum));
  // Kept in JSON, whose readers may hold numbers as doubles
  return hash & ((1ull << 52) - 1);
}

std::vector<Entity> EngineEditing::farModelStandsFor(Entity entity) {
  if (!m_engine.m_entityManager.isAlive(entity) || !m_engine.has<FarModel>(entity))
    return {};
  return m_engine.farModelParts(entity);
}

bool EngineEditing::isFarModelStale(Entity entity) {
  if (!m_engine.m_entityManager.isAlive(entity) || !m_engine.has<FarModel>(entity) || !m_engine.has<Transform>(entity))
    return false;
  if (!m_engine.farModelOf(entity).loaded)
    return false; // not loaded: no telling
  return m_engine.get<FarModel>(entity).bakedHash != m_engine.farModelHash(entity, m_engine.farModelParts(entity));
}

bool EngineEditing::startFarModelBake(Entity entity) {
  if (m_engine.m_farModelBake)
    return false;
  if (isTesting()) {
    LOG_W("[FarModel] Not while the game is testing in the editor: stop it first");
    return false;
  }
  if (!m_engine.m_entityManager.isAlive(entity) || !m_engine.has<FarModel>(entity) || !m_engine.has<Transform>(entity))
    return false;
  const std::vector<Entity> parts = m_engine.farModelParts(entity);
  if (parts.empty()) {
    LOG_W("[FarModel] Entity %d has no static model to stand for%s", entity,
          m_engine.get<FarModel>(entity).area.empty() ? "" : ": load its area first");
    return false;
  }
  auto &resources = m_engine.m_systemManager.getSystem<ResourceSystem>();
  const FarModel &far = m_engine.get<FarModel>(entity);
  FarModelSource source;
  source.detail = far.detail;
  source.textureSize = far.textureSize;

  std::map<GLuint, int> images;
  const auto imageOf = [&](GLuint texture) {
    const auto [found, added] = images.try_emplace(texture, -1);
    if (added) {
      FarModelSource::Image image = readTexture(texture);
      if (!image.pixels.empty()) {
        found->second = static_cast<int>(source.images.size());
        source.images.push_back(std::move(image));
      }
    }
    return found->second;
  };
  std::map<uint32_t, uint32_t> materials;
  const auto materialOf = [&](uint32_t handle) {
    const auto [found, added] = materials.try_emplace(handle, static_cast<uint32_t>(source.materials.size()));
    if (!added)
      return found->second;
    const Material &material = resources.getMaterial(handle);
    FarModelSource::Material out;
    if (material.hasDiffuseTexture()) {
      out.color = material.getBaseColorFactor();
      out.image = imageOf(material.getDiffuse());
    } else {
      out.color = glm::vec4(material.getDiffuseColor(), material.getBaseColorFactor().a);
    }
    out.emission = material.getEmissionColor();
    out.emissionStrength = material.getEmissionStrength();
    if (out.emissionStrength > 0.0f && out.emission != glm::vec3(0.0f) && material.getEmission())
      out.emissionImage = imageOf(material.getEmission());
    out.roughness = material.getRoughness();
    out.metallic = material.getMetallic();
    out.cutOut = material.getAlphaMode() == AlphaMode::Mask;
    out.cutoff = material.getAlphaCutoff();
    out.doubleSided = material.isDoubleSided();
    source.materials.push_back(out);
    return found->second;
  };

  auto bake = std::make_shared<Engine::FarModelBake>();
  const glm::mat4 toLocal = glm::inverse(TransformSystem::calculateModelMatrix(m_engine.get<Transform>(entity)));
  std::map<std::tuple<uint32_t, std::vector<uint32_t>, std::vector<uint8_t>>, size_t> kinds;
  for (Entity part : parts) {
    const Model &model = m_engine.get<Model>(part);
    const Mesh &mesh = resources.getMesh(model.meshHandle);
    if (!mesh.isLoaded() || model.materialHandles.empty())
      continue;
    const auto [found, added] = kinds.try_emplace(
        std::make_tuple(model.meshHandle, model.materialHandles, model.hiddenParts), source.kinds.size());
    if (added) {
      FarModelSource::Kind kind;
      const MeshGeometry geometry = mesh.readGeometry();
      const auto &submeshes = mesh.getSubmeshes();
      for (size_t i = 0; i < submeshes.size(); ++i) {
        const uint32_t handle = model.materialHandles[std::min(i, model.materialHandles.size() - 1)];
        if (!model.isPartVisible(i) || resources.getMaterial(handle).getAlphaMode() == AlphaMode::Blend)
          continue; // see-through: not seen that far
        const uint32_t material = materialOf(handle);
        std::map<uint32_t, uint32_t> vertices;
        for (uint32_t at = submeshes[i].indexStart; at < submeshes[i].indexStart + submeshes[i].indexCount; ++at) {
          const uint32_t index = geometry.indices[at];
          const auto [vertex, fresh] = vertices.try_emplace(index, static_cast<uint32_t>(kind.vertices.size()));
          if (fresh) {
            const Vertex &from = geometry.vertices[index];
            kind.vertices.push_back({from.position, from.normal, from.texCoord, material});
          }
          kind.indices.push_back(vertex->second);
        }
      }
      source.kinds.push_back(std::move(kind));
    }
    bake->trianglesBefore += source.kinds[found->second].indices.size() / 3;
    source.instances.push_back(
        {found->second, toLocal * TransformSystem::calculateModelMatrix(m_engine.get<Transform>(part))});
  }

  bake->entity = entity;
  bake->hash = m_engine.farModelHash(entity, parts);
  bake->models = static_cast<int>(parts.size());
  bake->start = std::chrono::steady_clock::now();
  // A name of its own for each, since the one before may still be drawn, or come back with an undo
  std::string stem;
  if (!far.bakedPath.empty())
    stem = far.bakedPath.substr(0, far.bakedPath.find_last_of('_'));
  for (int number = 1; stem.empty(); ++number) {
    const std::string candidate = "models/far/far_" + std::to_string(number);
    bool taken = false;
    m_engine.m_componentManager.forEachComponent<FarModel>(
        [&](Entity, FarModel &other) { taken = taken || other.bakedPath.rfind(candidate + "_", 0) == 0; });
    std::error_code error;
    for (const auto &file : std::filesystem::directory_iterator(EngineConfig::resolveAsset("models/far"), error))
      taken = taken || file.path().filename().string().rfind("far_" + std::to_string(number) + "_", 0) == 0;
    if (!taken)
      stem = candidate;
  }
  char suffix[24];
  for (int number = 0;; ++number) {
    std::snprintf(suffix, sizeof(suffix), "_%04x.glb",
                  static_cast<unsigned>((bake->hash + static_cast<uint64_t>(number)) & 0xffff));
    std::error_code error;
    if (!std::filesystem::exists(EngineConfig::resolveAsset(stem + suffix), error))
      break;
  }
  bake->path = stem + suffix;
  bake->done =
      std::async(std::launch::async, [source = std::move(source), file = EngineConfig::resolveAsset(bake->path)] {
        const FarModelResult result = makeFarModel(source);
        return Engine::FarModelBake::Done{writeFarModel(file, result), result.indices.size() / 3};
      });
  m_engine.m_farModelBake = std::move(bake);
  return true;
}

bool EngineEditing::isBakingFarModel() const { return m_engine.m_farModelBake != nullptr; }

bool Engine::finishFarModelBake() {
  const std::shared_ptr<FarModelBake> bake = std::move(m_farModelBake);
  m_farModelBake.reset();
  const FarModelBake::Done done = bake->done.get();
  const Entity entity = bake->entity;
  if (m_editing.isTesting() || !m_entityManager.isAlive(entity) || !has<FarModel>(entity) || !has<Transform>(entity)) {
    LOG_W("[FarModel] The bake was stopped: %s",
          m_editing.isTesting() ? "the game started" : "what it was for is gone");
    std::error_code error;
    std::filesystem::remove(EngineConfig::resolveAsset(bake->path), error);
    return false;
  }
  if (!done.ok) {
    LOG_E("[FarModel] Nothing came of the bake of entity %d", entity);
    return false;
  }
  auto &resources = m_systemManager.getSystem<ResourceSystem>();
  const bool undoable = m_editing.m_playMode == EngineEditing::PlayMode::Editing && !m_editing.hasOpenCheckpoint();
  if (undoable)
    m_editing.beginCheckpoint();
  FarModel &far = get<FarModel>(entity);
  const std::string before = far.bakedPath;
  far.bakedPath = bake->path;
  far.bakedHash = bake->hash;
  const ModelLoadResult loaded = resources.loadModel(EngineConfig::resolveAsset(bake->path), m_baseShaderHandle);
  Model model(loaded.meshHandle, loaded.materialHandles);
  model.staticMode = StaticMode::No; // a bake of the lighting has what it stands for
  model.occluder = OccluderMode::Never;
  model.impostor = ImpostorMode::No;
  if (has<Model>(entity))
    m_componentManager.removeComponent<Model>(entity);
  m_componentManager.addInPlace<Model>(entity) = std::move(model);
  m_systemManager.getSystem<RenderSystem>().markBatchesDirty();
  m_editing.contentsChanged();
  if (undoable)
    m_editing.endCheckpoint();

  // The files of other times; those of now may come back with an undo
  const std::filesystem::path made(EngineConfig::resolveAsset(bake->path));
  m_farModelFiles.insert(made.filename().string());
  m_farModelFiles.insert(std::filesystem::path(before).filename().string());
  const std::string stem = made.filename().string().substr(0, made.filename().string().find_last_of('_') + 1);
  std::error_code error;
  for (const auto &file : std::filesystem::directory_iterator(made.parent_path(), error)) {
    const std::string name = file.path().filename().string();
    bool used = m_farModelFiles.count(name) > 0;
    m_componentManager.forEachComponent<FarModel>([&](Entity, FarModel &other) {
      used = used || std::filesystem::path(other.bakedPath).filename().string() == name;
    });
    std::error_code ignored;
    if (!used && name.rfind(stem, 0) == 0)
      std::filesystem::remove(file.path(), ignored);
  }
  LOG_I("[FarModel] %s: %d models, %zu triangles into %zu, in %.1f s", bake->path.c_str(), bake->models,
        bake->trianglesBefore, done.triangles,
        std::chrono::duration<double>(std::chrono::steady_clock::now() - bake->start).count());
  return true;
}

bool EngineEditing::bakeFarModel(Entity entity) {
  if (m_engine.m_farModelBake)
    m_engine.finishFarModelBake();
  return startFarModelBake(entity) && m_engine.finishFarModelBake();
}

void Engine::updateFarModels() {
  if (m_farModelBake && m_farModelBake->done.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
    finishFarModelBake();

  std::vector<Entity> all;
  m_componentManager.forEachComponent<FarModel>([&](Entity entity, FarModel &far) {
    if (!far.bakedPath.empty() && has<Model>(entity) && has<Transform>(entity))
      all.push_back(entity);
  });
  if (all.empty() && !m_farModelsDrawn)
    return;
  m_componentManager.forEachComponent<Model>([](Entity, Model &model) { model.farState = FarState::None; });
  m_farModelsDrawn = !all.empty();
  ++m_farModelFrame;
  for (auto it = m_farModelParts.begin(); it != m_farModelParts.end();)
    it = std::find(all.begin(), all.end(), it->first) == all.end() ? m_farModelParts.erase(it) : std::next(it);

  const Camera *camera = activeCamera();
  auto &resources = m_systemManager.getSystem<ResourceSystem>();
  for (Entity entity : all) {
    FarModel &far = get<FarModel>(entity);
    Model &model = get<Model>(entity);
    const bool hidden = has<Hidden>(entity);
    // How far its box is from the camera
    const Mesh &mesh = resources.getMesh(model.meshHandle);
    const glm::mat4 toWorld = TransformSystem::calculateModelMatrix(get<Transform>(entity));
    float distance = 0.0f;
    if (camera) {
      const glm::vec3 eye = glm::vec3(glm::inverse(toWorld) * glm::vec4(camera->position, 1.0f));
      const glm::vec3 nearest = glm::clamp(eye, mesh.getBoundsMin(), mesh.getBoundsMax());
      distance = glm::length(glm::vec3(toWorld * glm::vec4(nearest, 1.0f)) - camera->position);
    }
    // A little nearer before it goes than before it comes, so one standing there does not change every frame
    const bool isFar = std::isfinite(distance) && distance > far.distance * (far.shown ? 0.95f : 1.0f);
    const bool unloaded = !farModelOf(entity).loaded;
    far.shown = !hidden && (isFar || unloaded);
    if (!far.shown) {
      model.farState = FarState::StandInAway;
      m_farModelParts.erase(entity);
      continue;
    }
    if (unloaded) {
      m_farModelParts.erase(entity);
      continue;
    }
    model.farState = FarState::StandIn;
    // Looked up again now and then, for what came since
    auto [parts, added] = m_farModelParts.try_emplace(entity);
    if (added || (m_farModelFrame + entity) % 30 == 0)
      parts->second = farModelParts(entity);
    for (Entity part : parts->second)
      if (m_entityManager.isAlive(part) && has<Model>(part))
        get<Model>(part).farState = FarState::StoodInFor;
  }
}
