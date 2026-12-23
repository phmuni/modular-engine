// Material files and texture sets, for the Model section of the Properties panel: writing a part's material to a file,
// giving a part a whole set of textures, the undo step of an edit to a material file, and the two dialogs that ask for
// a file's name and which of a folder's sets to use.

#include "editor/editorUISystem.h"

#include "components/model.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "rendering/resources/textureSets.h"
#include "systems/render/materialFile.h"
#include "systems/render/renderSystem.h"
#include "systems/render/resourceSystem.h"

#include <filesystem>
#include <imgui/imgui.h>
#include <string>
#include <utility>

std::string EditorUISystem::savePartAsMaterialFile(Engine &engine, Entity entity, int part, const std::string &name,
                                                   const std::string &folder) {
  const Model *model = engine.tryGet<Model>(entity);
  if (!model || part < 0 || static_cast<size_t>(part) >= model->materialHandles.size())
    return {};
  auto &resourceSystem = engine.getSystemManager().getSystem<ResourceSystem>();
  const uint32_t handle = model->materialHandles[static_cast<size_t>(part)];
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
  if (!resourceSystem.saveMaterialFile(handle, savePath))
    return {};
  engine.beginCheckpoint();
  if (!GameEntity(engine, entity).setMaterial(savePath, part))
    return {};
  return savePath;
}

void EditorUISystem::renderSaveMaterialDialog(Engine &engine) {
  constexpr const char *kTitle = "Save as material file";
  if (m_saveMaterialDialog.request) {
    m_saveMaterialDialog.request = false;
    if (!engine.isTesting())
      ImGui::OpenPopup(kTitle);
  }
  if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    return;

  ImGui::TextDisabled("Saved in assets/materials/");
  if (m_saveMaterialDialog.hasEmbeddedTextures)
    ImGui::TextColored(ImVec4(1.0f, 0.78f, 0.3f, 1.0f),
                       "Some textures are inside the model file: use Extract on the model first");
  if (ImGui::IsWindowAppearing())
    ImGui::SetKeyboardFocusHere();
  const bool entered = ImGui::InputText("Name", m_saveMaterialDialog.name, sizeof(m_saveMaterialDialog.name),
                                        ImGuiInputTextFlags_EnterReturnsTrue);
  if (!m_saveMaterialDialog.error.empty())
    ImGui::TextColored(ImVec4(0.9f, 0.4f, 0.3f, 1.0f), "%s", m_saveMaterialDialog.error.c_str());

  const bool empty = m_saveMaterialDialog.name[0] == '\0';
  ImGui::BeginDisabled(empty);
  const bool save = ImGui::Button("Save");
  ImGui::EndDisabled();
  if ((save || entered) && !empty) {
    const std::string written = savePartAsMaterialFile(engine, m_saveMaterialDialog.entity, m_saveMaterialDialog.part,
                                                       m_saveMaterialDialog.name);
    if (!written.empty()) {
      m_assets.refresh();
      m_assets.reveal(written);
      setStatus("Saved " + written);
      ImGui::CloseCurrentPopup();
    } else {
      m_saveMaterialDialog.error = "Could not write the material file";
    }
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape))
    ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
}

// The start of an undo step for an edit to a material file, with the file's material as it is now
AssetHistory::Step EditorUISystem::materialStep(ResourceSystem &resourceSystem, const std::string &file) const {
  AssetHistory::Step step;
  step.kind = "material";
  step.asset = file;
  step.before = resourceSystem.materialFileJson(file);
  step.dirtyBefore = m_materialDirty.count(file) > 0;
  return step;
}

void EditorUISystem::applyTextureSetToPart(Engine &engine, Entity entity, int part, const TextureSet &set) {
  auto *model = engine.tryGet<Model>(entity);
  if (!model || part < 0 || static_cast<size_t>(part) >= model->materialHandles.size())
    return;
  auto &resourceSystem = engine.getSystemManager().getSystem<ResourceSystem>();
  auto &renderSystem = engine.getSystemManager().getSystem<RenderSystem>();
  // Files from outside the project are copied in first, so the scene and the material file keep project paths
  const PreparedTextureSet prep = prepareTextureSet(copyTextureSetIntoAssets(set));
  const std::string file = resourceSystem.materialFilePath(model->materialHandles[static_cast<size_t>(part)]);

  if (file.empty()) {
    engine.beginCheckpoint();
    applyPreparedTextureSet(resourceSystem, entity, part, prep);
  } else {
    // One undo step in AssetHistory for the whole fill
    AssetHistory::Step step = materialStep(resourceSystem, file);
    applyPreparedTextureSet(resourceSystem, entity, part, prep);
    resourceSystem.setMaterialFileValues(file, model->materialHandles[static_cast<size_t>(part)]);
    resourceSystem.setMaterial(entity, part, file);
    m_materialDirty.insert(file);
    step.after = resourceSystem.materialFileJson(file);
    step.dirtyAfter = true;
    m_assetHistory.push(std::move(step), engine.undoSequence());
    engine.clearRedo();
  }
  renderSystem.markBatchesDirty();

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
  setStatus(status);
}

void EditorUISystem::renderTextureSetPicker(Engine &engine) {
  constexpr const char *kTitle = "Choose texture set";
  if (m_textureSetPicker.request) {
    m_textureSetPicker.request = false;
    if (!engine.isTesting())
      ImGui::OpenPopup(kTitle);
  }
  if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    return;

  ImGui::TextDisabled("Several texture sets were found in that folder:");
  for (const TextureSet &s : m_textureSetPicker.sets) {
    const std::string label = s.name.empty() ? std::string("(unnamed)") : s.name;
    if (ImGui::Selectable(label.c_str())) {
      applyTextureSetToPart(engine, m_textureSetPicker.entity, m_textureSetPicker.part, s);
      ImGui::CloseCurrentPopup();
    }
  }
  if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape))
    ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
}

bool EditorUISystem::saveDirtyMaterials(Engine &engine) {
  auto &resources = engine.getSystemManager().getSystem<ResourceSystem>();
  bool saved = true;
  for (const std::string &file : std::vector<std::string>(m_materialDirty.begin(), m_materialDirty.end())) {
    const std::optional<uint32_t> handle = resources.loadMaterialFile(file);
    if (handle && resources.saveMaterialFile(*handle, file))
      m_materialDirty.erase(file);
    else
      saved = false;
  }
  return saved;
}
