#include "editor/prefabTools.h"

#include "components/name.h"
#include "components/prefabInstance.h"
#include "editor/editorUISystem.h"
#include "editor/sceneFiles.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "systems/scene/sceneSerializer.h"
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <imgui/imgui.h>

namespace {
const ImVec4 kLinkColor(0.45f, 0.7f, 1.0f, 1.0f);

// "../assets/prefabs/car.json" as the browser knows it, "prefabs/car.json"; empty for a file outside assets/
std::string assetRelative(const std::string &path) {
  const std::string prefix(EngineConfig::ASSETS_PREFIX);
  return path.compare(0, prefix.size(), prefix) == 0 ? path.substr(prefix.size()) : std::string();
}
} // namespace

void PrefabTools::drawInstance(SystemManager &systemManager, ComponentManager &componentManager, Entity entity) {
  auto &serializer = systemManager.getSystem<SceneSerializer>();
  const Entity root = serializer.instanceRoot(entity);
  if (root == -1)
    return;
  const PrefabInstance *instance = componentManager.tryGet<PrefabInstance>(root);
  if (!instance)
    return;
  const std::string assetPath = assetRelative(instance->path);

  ImGui::Separator();
  ImGui::TextColored(kLinkColor, "Prefab instance");
  ImGui::SameLine();
  ImGui::TextDisabled("%s", assetPath.empty() ? instance->path.c_str() : assetPath.c_str());
  if (root != entity) {
    const Name *name = componentManager.tryGet<Name>(root);
    ImGui::TextDisabled("Part of %s", name && !name->name.empty() ? name->name.c_str() : "its instance");
    ImGui::SameLine();
    if (ImGui::SmallButton("Select root"))
      m_editor.selectOnly(root);
  }
  // A nested instance (a door inside a house): its own file, and the prefab that holds it
  const Entity outer = serializer.enclosingInstance(root);
  const PrefabInstance *outerInstance = outer != -1 ? componentManager.tryGet<PrefabInstance>(outer) : nullptr;
  const auto stemOf = [](const std::string &path) { return std::filesystem::path(path).filename().string(); };
  if (outerInstance) {
    const Name *outerName = componentManager.tryGet<Name>(outer);
    ImGui::TextDisabled("Nested in %s (%s)",
                        outerName && !outerName->name.empty() ? outerName->name.c_str() : "an instance",
                        stemOf(outerInstance->path).c_str());
    ImGui::SameLine();
    if (ImGui::SmallButton("Select outer"))
      m_editor.selectOnly(outer);
  }
  if (!serializer.prefabFileExists(root))
    ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1.0f), "The prefab file is missing; the entities keep what was saved");

  // What the instance changed from the file; found twice a second, not every frame
  const double now = ImGui::GetTime();
  if (m_overrideRoot != root || now - m_overrideTime > 0.5) {
    m_overrides = serializer.instanceOverrides(root);
    m_overrideRoot = root;
    m_overrideTime = now;
  }
  if (m_overrides.empty()) {
    ImGui::TextDisabled("Matches the prefab");
  } else {
    ImGui::Text("%zu override(s)", m_overrides.size());
    if (ImGui::IsItemHovered()) {
      ImGui::BeginTooltip();
      for (size_t i = 0; i < m_overrides.size() && i < 20; ++i)
        ImGui::TextUnformatted(m_overrides[i].c_str());
      if (m_overrides.size() > 20)
        ImGui::TextDisabled("... and %zu more", m_overrides.size() - 20);
      ImGui::EndTooltip();
    }
  }

  // Each is one edit (a click on the panel opened the undo step); Apply's step also holds the prefab file (see
  // EngineEditing::beginCheckpoint)
  const std::string applyLabel = outerInstance ? "Apply to " + stemOf(instance->path) : std::string("Apply");
  if (ImGui::SmallButton(applyLabel.c_str())) {
    serializer.applyInstance(root);
    m_overrideTime = kNever;
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip(outerInstance ? "Writes this nested instance into its own prefab file (the outer prefab is not\n"
                                      "touched); every instance of that prefab follows"
                                    : "Writes this instance into the prefab file; every instance of it follows");
  if (outerInstance) {
    ImGui::SameLine();
    const std::string outerLabel = "Apply to " + stemOf(outerInstance->path);
    if (ImGui::SmallButton(outerLabel.c_str())) {
      serializer.applyInstance(outer);
      m_overrideTime = kNever;
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Writes the outer instance into its prefab file; what differs here from %s becomes the outer\n"
                        "prefab's own override of it, and %s itself is not touched",
                        stemOf(instance->path).c_str(), stemOf(instance->path).c_str());
  }
  ImGui::SameLine();
  ImGui::BeginDisabled(m_overrides.empty());
  if (ImGui::SmallButton("Revert")) {
    serializer.revertInstance(root);
    m_overrideTime = kNever;
  }
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip(outerInstance ? "Drops what this nested instance changed from what the outer prefab makes of it\n"
                                      "(its place stays)"
                                    : "Drops what this instance changed from the prefab (its place stays)");
  ImGui::SameLine();
  if (ImGui::SmallButton("Unpack")) {
    serializer.unpackInstance(root);
    m_overrideTime = kNever;
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip(outerInstance
                          ? "Breaks this link: plain entities from now on; the outer instance counts them as removed"
                          : "Breaks the link: plain entities from now on (instances nested inside stay linked)");
  ImGui::SameLine();
  ImGui::BeginDisabled(assetPath.empty());
  if (ImGui::SmallButton("Select prefab file")) {
    m_editor.revealAsset(assetPath);
  }
  ImGui::EndDisabled();
}

bool PrefabTools::save(Engine &engine, Entity entity, const std::string &file) {
  auto &serializer = engine.getSceneSerializer();
  const std::string path = EngineConfig::resolvePath(std::string(kFolder) + file);
  std::error_code error;
  std::filesystem::create_directories(std::filesystem::path(path).parent_path(), error);
  const Entity owner = serializer.instanceRoot(entity);
  bool saved;
  if (owner != -1 && (owner != entity || serializer.enclosingInstance(entity) != -1))
    saved = serializer.savePrefab(entity, path); // a part of another instance: written, not linked
  else
    saved = serializer.applyInstance(entity, path); // written, and this entity becomes an instance of it
  return saved;
}

void PrefabTools::askSave(Engine &engine, Entity entity) {
  SaveDialog &dialog = m_save;
  dialog = SaveDialog();
  dialog.request = true;
  dialog.entity = entity;
  dialog.testing = engine.editing().isTesting();
  const Name *name = engine.getComponentManager().tryGet<Name>(entity);
  std::string suggested = name && !name->name.empty() ? name->name : "Prefab";
  std::replace(suggested.begin(), suggested.end(), ' ', '_');
  std::snprintf(dialog.name, sizeof(dialog.name), "%s", suggested.c_str());
}

void PrefabTools::forgetDead(const EntityManager &entityManager) {
  if (m_overrideRoot != -1 && !entityManager.isAlive(m_overrideRoot))
    m_overrideRoot = -1;
}

void PrefabTools::drawSaveDialog(Engine &engine) {
  constexpr const char *kTitle = "Save as Prefab";
  SaveDialog &dialog = m_save;
  if (dialog.request) {
    dialog.request = false;
    ImGui::OpenPopup(kTitle);
  }
  if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    return;
  // Gone meanwhile (undone), or the game started or stopped, which changes what the id names
  if (!engine.getEntityManager().isAlive(dialog.entity) || engine.editing().isTesting() != dialog.testing) {
    dialog = SaveDialog();
    ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    return;
  }

  auto save = [&](const std::string &file) {
    if (!m_editor.savePrefabAs(engine, dialog.entity, file)) {
      dialog.error = "Could not write " + file;
      return;
    }
    m_editor.setStatus("Saved prefabs/" + file, false);
    dialog = SaveDialog();
    ImGui::CloseCurrentPopup();
  };

  if (!dialog.overwrite.empty()) {
    ImGui::Text("prefabs/%s already exists. Replace it?", dialog.overwrite.c_str());
    ImGui::TextDisabled("Its instances in every scene will follow the new content");
    if (ImGui::Button("Replace")) {
      const std::string file = dialog.overwrite;
      dialog.overwrite.clear();
      save(file);
    }
    ImGui::SameLine();
    if (ImGui::Button("Back") || ImGui::IsKeyPressed(ImGuiKey_Escape))
      dialog.overwrite.clear();
    ImGui::EndPopup();
    return;
  }

  auto &serializer = engine.getSceneSerializer();
  const Entity owner = serializer.instanceRoot(dialog.entity);
  if (owner != -1 && (owner != dialog.entity || serializer.enclosingInstance(dialog.entity) != -1))
    ImGui::TextDisabled("This entity and its children, saved in assets/prefabs (a part of another prefab: not linked)");
  else
    ImGui::TextDisabled("This entity and its children, saved in assets/prefabs and linked to the file");
  if (ImGui::IsWindowAppearing())
    ImGui::SetKeyboardFocusHere();
  const bool entered = ImGui::InputText("Name", dialog.name, sizeof(dialog.name), ImGuiInputTextFlags_EnterReturnsTrue);
  std::string reason;
  const std::string file = sceneFiles::fileName(dialog.name, &reason);
  const ImVec4 red(0.9f, 0.4f, 0.3f, 1.0f);
  if (file.empty() && dialog.name[0] != '\0')
    ImGui::TextColored(red, "%s", reason.c_str());
  if (!dialog.error.empty())
    ImGui::TextColored(red, "%s", dialog.error.c_str());

  ImGui::BeginDisabled(file.empty());
  const bool pressed = ImGui::Button("Save");
  ImGui::EndDisabled();
  if ((pressed || entered) && !file.empty()) {
    dialog.error.clear();
    std::error_code error;
    if (std::filesystem::exists(EngineConfig::resolvePath(std::string(kFolder) + file), error))
      dialog.overwrite = file; // asked about first
    else
      save(file);
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
    dialog = SaveDialog();
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}
