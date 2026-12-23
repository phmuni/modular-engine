// GameEntity: how it looks (colors, textures, material files, shaders, what is drawn). See gameEntity.h.

#include "engine/gameEntity.h"

#include "components/hidden.h"
#include "components/model.h"
#include "engine/engine.h"
#include "foundation/logger.h"
#include "rendering/resources/material.h"
#include "systems/render/renderSystem.h"
#include "systems/render/resourceSystem.h"
#include <algorithm>
#include <cmath>
#include <limits>

bool GameEntity::hasModel() const { return m_engine && m_engine->has<Model>(m_id); }

int GameEntity::partNamed(const std::string &part) const {
  return hasModel() ? system<ResourceSystem>().findSubmesh(m_id, part) : -1;
}

glm::vec3 GameEntity::color() const {
  const Model *model = m_engine ? m_engine->tryGet<Model>(m_id) : nullptr;
  if (!model || model->materialHandles.empty())
    return glm::vec3(1.0f);
  return system<ResourceSystem>().getMaterial(model->materialHandles[0]).getDiffuseColor();
}

void GameEntity::setColor(const glm::vec3 &color, int submesh) {
  if (hasModel())
    system<ResourceSystem>().setSolidColor(m_id, submesh, color);
}

void GameEntity::setColor(const glm::vec3 &color, const std::string &part) {
  if (const int submesh = partNamed(part); submesh >= 0)
    setColor(color, submesh);
}

void GameEntity::setEmission(const glm::vec3 &color, float strength, int submesh) {
  if (hasModel())
    system<ResourceSystem>().setEmission(m_id, submesh, color, strength);
}

void GameEntity::setEmission(const glm::vec3 &color, float strength, const std::string &part) {
  if (const int submesh = partNamed(part); submesh >= 0)
    setEmission(color, strength, submesh);
}

void GameEntity::setVisible(bool visible, int submesh) {
  if (!valid())
    return;
  if (submesh < 0) {
    if (visible == !m_engine->has<Hidden>(m_id))
      return;
    if (visible)
      m_engine->removeComponent<Hidden>(m_id);
    else
      m_engine->addComponent<Hidden>(m_id);
    system<RenderSystem>().markBatchesDirty();
    return;
  }
  Model *model = m_engine->tryGet<Model>(m_id);
  if (!model || submesh >= static_cast<int>(model->materialHandles.size()))
    return;
  if (model->isPartVisible(static_cast<size_t>(submesh)) == visible)
    return;
  model->setPartVisible(static_cast<size_t>(submesh), visible);
  system<RenderSystem>().markBatchesDirty();
}

void GameEntity::setVisible(bool visible, const std::string &part) {
  if (const int submesh = partNamed(part); submesh >= 0)
    setVisible(visible, submesh);
}

bool GameEntity::isVisible() const { return !(m_engine && m_engine->has<Hidden>(m_id)); }

bool GameEntity::isVisible(int submesh) const {
  if (!valid() || m_engine->has<Hidden>(m_id))
    return false;
  if (submesh < 0)
    return true;
  const Model *model = m_engine->tryGet<Model>(m_id);
  if (!model || submesh >= static_cast<int>(model->materialHandles.size()))
    return false;
  return model->isPartVisible(static_cast<size_t>(submesh));
}

bool GameEntity::isVisible(const std::string &part) const {
  const int submesh = partNamed(part);
  return submesh >= 0 && isVisible(submesh);
}

void GameEntity::setTexture(TextureSlot slot, const std::string &path, int submesh) {
  if (hasModel())
    system<ResourceSystem>().setTexture(m_id, submesh, slot, path);
}

void GameEntity::setTexture(TextureSlot slot, const std::string &path, const std::string &part) {
  if (const int submesh = partNamed(part); submesh >= 0)
    setTexture(slot, path, submesh);
}

static TextureSlot textureSlotNamed(const std::string &slot) {
  return slot == "normal"              ? TextureSlot::Normal
         : slot == "emission"          ? TextureSlot::Emission
         : slot == "metallicRoughness" ? TextureSlot::MetallicRoughness
         : slot == "occlusion"         ? TextureSlot::Occlusion
         : slot == "height"            ? TextureSlot::Height
                                       : TextureSlot::Diffuse;
}

void GameEntity::setTexture(const std::string &slot, const std::string &path, int submesh) {
  setTexture(textureSlotNamed(slot), path, submesh);
}

void GameEntity::setTexture(const std::string &slot, const std::string &path, const std::string &part) {
  setTexture(textureSlotNamed(slot), path, part);
}

void GameEntity::setMetallic(float metallic, int submesh) {
  if (hasModel())
    system<ResourceSystem>().setMetallic(m_id, submesh, metallic);
}

void GameEntity::setMetallic(float metallic, const std::string &part) {
  if (const int submesh = partNamed(part); submesh >= 0)
    setMetallic(metallic, submesh);
}

void GameEntity::setRoughness(float roughness, int submesh) {
  if (hasModel())
    system<ResourceSystem>().setRoughness(m_id, submesh, roughness);
}

void GameEntity::setRoughness(float roughness, const std::string &part) {
  if (const int submesh = partNamed(part); submesh >= 0)
    setRoughness(roughness, submesh);
}

void GameEntity::setUnlit(bool unlit, int submesh) {
  if (hasModel())
    system<ResourceSystem>().setUnlit(m_id, submesh, unlit);
}

void GameEntity::setUnlit(bool unlit, const std::string &part) {
  if (const int submesh = partNamed(part); submesh >= 0)
    setUnlit(unlit, submesh);
}

void GameEntity::setScreenReflections(bool enabled, int submesh) {
  if (hasModel())
    system<ResourceSystem>().setScreenReflections(m_id, submesh, enabled);
}

void GameEntity::setScreenReflections(bool enabled, const std::string &part) {
  if (const int submesh = partNamed(part); submesh >= 0)
    setScreenReflections(enabled, submesh);
}

void GameEntity::setHeightScale(float scale, int submesh) {
  if (hasModel())
    system<ResourceSystem>().setHeightScale(m_id, submesh, scale);
}

void GameEntity::setHeightScale(float scale, const std::string &part) {
  if (const int submesh = partNamed(part); submesh >= 0)
    setHeightScale(scale, submesh);
}

void GameEntity::setRefraction(float refraction, int submesh) {
  if (hasModel())
    system<ResourceSystem>().setRefraction(m_id, submesh, refraction);
}

void GameEntity::setRefraction(float refraction, const std::string &part) {
  if (const int submesh = partNamed(part); submesh >= 0)
    setRefraction(refraction, submesh);
}

bool GameEntity::setMaterial(const std::string &path, int submesh) {
  if (!hasModel())
    return false;
  if (!system<ResourceSystem>().setMaterial(m_id, submesh, path))
    return false;
  system<RenderSystem>().markBatchesDirty();
  return true;
}

bool GameEntity::setMaterial(const std::string &path, const std::string &part) {
  if (!hasModel())
    return false;
  const int submesh = partNamed(part);
  return submesh >= 0 && setMaterial(path, submesh);
}

std::string GameEntity::material(int submesh) const {
  return m_engine ? system<ResourceSystem>().getMaterialFile(m_id, submesh) : std::string();
}

std::string GameEntity::material(const std::string &part) const {
  if (!hasModel())
    return std::string();
  const int submesh = partNamed(part);
  return submesh >= 0 ? material(submesh) : std::string();
}

void GameEntity::setShader(const std::string &path, int submesh) {
  if (!hasModel())
    return;
  system<ResourceSystem>().setShader(m_id, submesh, path);
  system<RenderSystem>().markBatchesDirty();
}

void GameEntity::setShader(const std::string &path, const std::string &part) {
  if (!hasModel())
    return;
  if (const int submesh = partNamed(part); submesh >= 0)
    setShader(path, submesh);
}

std::string GameEntity::shader(int submesh) const {
  return m_engine ? system<ResourceSystem>().getShader(m_id, submesh) : std::string();
}

void GameEntity::setShaderParam(const std::string &name, const ShaderValue &value, int submesh) {
  if (hasModel())
    system<ResourceSystem>().setShaderParam(m_id, submesh, name, value);
}

std::string GameEntity::shader(const std::string &part) const {
  if (!hasModel())
    return std::string();
  const int submesh = partNamed(part);
  return submesh >= 0 ? shader(submesh) : std::string();
}

void GameEntity::setShaderParam(const std::string &name, const ShaderValue &value, const std::string &part) {
  if (!hasModel())
    return;
  if (const int submesh = partNamed(part); submesh >= 0)
    setShaderParam(name, value, submesh);
}

std::optional<ShaderValue> GameEntity::shaderParam(const std::string &name, const std::string &part) const {
  if (!hasModel())
    return std::nullopt;
  const int submesh = partNamed(part);
  if (submesh < 0)
    return std::nullopt;
  return shaderParam(name, submesh);
}

std::optional<ShaderValue> GameEntity::shaderParam(const std::string &name, int submesh) const {
  if (!m_engine)
    return std::nullopt;
  return system<ResourceSystem>().getShaderParam(m_id, submesh, name);
}
