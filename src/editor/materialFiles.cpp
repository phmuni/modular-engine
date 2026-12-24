#include "editor/materialFiles.h"

#include "editor/assetBrowser.h"
#include "editor/editorUISystem.h"

#include "components/model.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "rendering/resources/material.h"
#include "systems/render/materialFile.h"
#include "systems/render/modelExtract.h"
#include "systems/render/resourceSystem.h"

#include <cstdio>
#include <filesystem>
#include <imgui/imgui.h>
#include <string>
#include <utility>

namespace {
// The material as a file can hold it: itself, or a copy whose textures inside the model are files now (a file names
// its textures by their paths). Nothing when one could not be written.
std::optional<uint32_t> withTextureFiles(ResourceSystem &resources, uint32_t mesh, uint32_t material) {
  std::vector<gpu::Texture> textures;
  resources.getMaterial(material).forEachTexture([&](gpu::Texture texture) { textures.push_back(texture); });
  const auto files = extractTextures(resources, mesh, textures);
  if (files.empty())
    return material;
  const uint32_t copy = resources.createMaterial(); // used by nothing: it goes with the unused ones
  resources.getMaterial(copy) = resources.getMaterial(material);
  for (const auto &[texture, extracted] : files) {
    const gpu::Texture loaded =
        extracted.file.empty() ? gpu::Texture() : resources.loadTexture(extracted.file, extracted.kind);
    if (!loaded)
      return std::nullopt;
    resources.getMaterial(copy).replaceTexture(texture, loaded);
  }
  return copy;
}
} // namespace

bool MaterialFiles::assign(Engine &engine, Entity entity, int part, const std::string &asset) {
  if (entity == -1 || !engine.has<Model>(entity))
    return false;
  std::string file = asset;
  if (const auto source = AssetBrowser::modelMaterialOf(asset)) {
    file = extractMaterial(engine.getSystemManager().getSystem<ResourceSystem>(), source->model, source->index);
    if (file.empty()) {
      m_editor.setStatus("Could not take the material out of " + source->model + " (see the log)", true);
      return false;
    }
    m_assets.refresh();
    m_editor.setStatus("Uses " + file);
  }
  engine.editing().beginCheckpoint();
  if (GameEntity(engine, entity).setMaterial(file, part))
    return true;
  m_editor.setStatus("Could not use " + file + " (see the log)", true);
  return false;
}

std::string MaterialFiles::savePart(Engine &engine, Entity entity, int part, const std::string &name,
                                    const std::string &folder) {
  const Model *model = engine.tryGet<Model>(entity);
  if (!model || part < 0 || static_cast<size_t>(part) >= model->materialHandles.size())
    return {};
  auto &resourceSystem = engine.getSystemManager().getSystem<ResourceSystem>();
  const std::optional<uint32_t> handle =
      withTextureFiles(resourceSystem, model->meshHandle, model->materialHandles[static_cast<size_t>(part)]);
  if (!handle)
    return {};
  const bool isAbs = !folder.empty() && std::filesystem::path(folder).is_absolute();
  const std::string folderDisk = isAbs ? folder : EngineConfig::resolveAsset(folder);
  const std::string diskPath = MaterialFile::uniquePath(folderDisk, name, ".mat.json");
  std::string savePath;
  if (isAbs) {
    savePath = diskPath;
  } else {
    std::string relFolder = PathUtils::normalizeSeparators(folder);
    while (!relFolder.empty() && relFolder.back() == '/')
      relFolder.pop_back();
    const std::string filename = std::filesystem::path(diskPath).filename().generic_string();
    savePath = relFolder.empty() ? filename : (relFolder + "/" + filename);
  }
  if (!resourceSystem.saveMaterialFile(*handle, savePath))
    return {};
  engine.editing().beginCheckpoint();
  if (!GameEntity(engine, entity).setMaterial(savePath, part))
    return {};
  return savePath;
}

void MaterialFiles::drawSaveDialog(Engine &engine) {
  constexpr const char *kTitle = "Save as material file";
  if (m_save.request) {
    m_save.request = false;
    if (!engine.editing().isTesting())
      ImGui::OpenPopup(kTitle);
  }
  if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    return;

  ImGui::TextDisabled("Saved in assets/materials/");
  if (ImGui::IsWindowAppearing())
    ImGui::SetKeyboardFocusHere();
  const bool entered = ImGui::InputText("Name", m_save.name, sizeof(m_save.name), ImGuiInputTextFlags_EnterReturnsTrue);
  if (!m_save.error.empty())
    ImGui::TextColored(ImVec4(0.9f, 0.4f, 0.3f, 1.0f), "%s", m_save.error.c_str());

  const bool empty = m_save.name[0] == '\0';
  ImGui::BeginDisabled(empty);
  const bool save = ImGui::Button("Save");
  ImGui::EndDisabled();
  if ((save || entered) && !empty) {
    const std::string written = savePart(engine, m_save.entity, m_save.part, m_save.name, "materials");
    if (!written.empty()) {
      m_assets.refresh();
      m_assets.reveal(written);
      m_editor.setStatus("Saved " + written);
      ImGui::CloseCurrentPopup();
    } else {
      m_save.error = "Could not write the material file (see the log)";
    }
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape))
    ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
}

AssetHistory::Step MaterialFiles::step(ResourceSystem &resourceSystem, const std::string &file) const {
  AssetHistory::Step step;
  step.kind = "material";
  step.asset = file;
  step.before = resourceSystem.materialFileJson(file);
  step.dirtyBefore = dirty(file);
  return step;
}

void MaterialFiles::applyTextureSet(Engine &engine, Entity entity, int part, const TextureSet &set) {
  auto *model = engine.tryGet<Model>(entity);
  if (!model || part < 0 || static_cast<size_t>(part) >= model->materialHandles.size())
    return;
  auto &resourceSystem = engine.getSystemManager().getSystem<ResourceSystem>();
  // Files from outside the project are copied in first, so the scene and the material file keep project paths
  const PreparedTextureSet prep = prepareTextureSet(copyTextureSetIntoAssets(set));
  const std::string file = resourceSystem.materialFilePath(model->materialHandles[static_cast<size_t>(part)]);

  if (file.empty()) {
    engine.editing().beginCheckpoint();
    applyPreparedTextureSet(resourceSystem, entity, part, prep);
  } else {
    // One undo step in AssetHistory for the whole fill
    AssetHistory::Step edit = step(resourceSystem, file);
    applyPreparedTextureSet(resourceSystem, entity, part, prep);
    resourceSystem.setMaterialFileValues(file, model->materialHandles[static_cast<size_t>(part)]);
    resourceSystem.setMaterial(entity, part, file);
    m_dirty.insert(file);
    edit.after = resourceSystem.materialFileJson(file);
    edit.dirtyAfter = true;
    m_history.push(std::move(edit), engine.editing().undoSequence());
    engine.editing().clearRedo();
  }

  std::string status =
      "Filled textures from set \"" + (prep.setName.empty() ? std::string("default") : prep.setName) + "\"";
  if (prep.flippedDirectXNormal)
    status += " (flipped DirectX normal)";
  if (prep.packedMetallicRoughness)
    status += " (packed _mr.png)";
  if (!prep.warnings.empty()) {
    status += ": " + prep.warnings.front();
    if (prep.warnings.size() > 1)
      status += " (+" + std::to_string(prep.warnings.size() - 1) + " more in the log)";
  }
  m_editor.setStatus(status);
}

void MaterialFiles::drawTextureSetPicker(Engine &engine) {
  constexpr const char *kTitle = "Choose texture set";
  if (m_picker.request) {
    m_picker.request = false;
    if (!engine.editing().isTesting())
      ImGui::OpenPopup(kTitle);
  }
  if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    return;

  ImGui::TextDisabled("Several texture sets were found in that folder:");
  for (const TextureSet &s : m_picker.sets) {
    const std::string label = s.name.empty() ? std::string("(unnamed)") : s.name;
    if (ImGui::Selectable(label.c_str())) {
      applyTextureSet(engine, m_picker.entity, m_picker.part, s);
      ImGui::CloseCurrentPopup();
    }
  }
  if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape))
    ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
}

void MaterialFiles::setDirty(const std::string &file, bool dirty) {
  if (dirty)
    m_dirty.insert(file);
  else
    m_dirty.erase(file);
}

void MaterialFiles::askSave(Entity entity, int part, const std::string &suggestedName) {
  m_save.request = true;
  m_save.entity = entity;
  m_save.part = part;
  m_save.error.clear();
  std::snprintf(m_save.name, sizeof(m_save.name), "%s", suggestedName.c_str());
}

void MaterialFiles::askTextureSet(Entity entity, int part, std::vector<TextureSet> sets) {
  m_picker = {true, entity, part, std::move(sets)};
}

void MaterialFiles::draw(Engine &engine) {
  drawSaveDialog(engine);
  drawTextureSetPicker(engine);
}

bool MaterialFiles::saveDirty(Engine &engine) {
  auto &resources = engine.getSystemManager().getSystem<ResourceSystem>();
  bool saved = true;
  for (const std::string &file : std::vector<std::string>(m_dirty.begin(), m_dirty.end())) {
    const std::optional<uint32_t> handle = resources.loadMaterialFile(file);
    if (handle && resources.saveMaterialFile(*handle, file))
      m_dirty.erase(file);
    else
      saved = false;
  }
  return saved;
}
