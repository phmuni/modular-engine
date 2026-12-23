// The Properties panel's section for a model: its parts, their materials, shaders and textures.

#include "systems/editorUISystem.h"

#include "components/lightmap.h"
#include "components/model.h"
#include "components/name.h"
#include "foundation/core/config.h"
#include "foundation/core/engine.h"
#include "foundation/core/logger.h"
#include "foundation/ecs/componentManager.h"
#include "rendering/resources/material.h"
#include "rendering/resources/mesh.h"
#include "systems/editor/editorShared.h"
#include "systems/editor/sceneFilter.h"
#include "systems/materialFile.h"
#include "systems/renderSystem.h"
#include "systems/resourceSystem.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <glm/glm.hpp>
#include <imgui/imgui.h>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

using namespace EditorShared;

namespace {
// A text field that shows `current` until you type in it; true (with the text) when Enter was pressed. The ID stack
// tells fields apart, so call it inside the PushID of whatever it belongs to.
bool pathField(const char *label, const std::string &current, std::string &typed) {
  struct State {
    std::array<char, 256> text{};
    std::string seen;
  };
  static std::unordered_map<ImGuiID, State> states;
  State &state = states[ImGui::GetID(label)];
  if (state.seen != current) {
    state.seen = current;
    std::snprintf(state.text.data(), state.text.size(), "%s", current.c_str());
  }
  const bool entered = ImGui::InputText(label, state.text.data(), state.text.size(), ImGuiInputTextFlags_EnterReturnsTrue);
  typed = state.text.data();
  return entered;
}

// The last item takes a file from the asset browser of this kind: its path (relative to assets/) when dropped
std::optional<std::string> acceptAssetDrop(AssetBrowser::Kind kind) {
  std::optional<std::string> dropped;
  if (ImGui::BeginDragDropTarget()) {
    const ImGuiPayload *asset = ImGui::GetDragDropPayload();
    if (asset && asset->IsDataType(AssetBrowser::kPayload) && asset->Data &&
        AssetBrowser::classify(static_cast<const char *>(asset->Data)) == kind &&
        ImGui::AcceptDragDropPayload(AssetBrowser::kPayload))
      dropped = static_cast<const char *>(asset->Data);
    ImGui::EndDragDropTarget();
  }
  return dropped;
}

bool nameHasColor(const std::string &name) {
  std::string lower = name;
  std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return std::tolower(c); });
  return lower.find("color") != std::string::npos || lower.find("colour") != std::string::npos;
}
} // namespace

// Returns true if the component was removed (caller should set earlyOut).
bool EditorUISystem::renderModelInspector(Engine &engine, Entity entity, ComponentManager &componentManager,
                                          ResourceSystem &resourceSystem, RenderSystem &renderSystem,
                                          SDL_Window *window) {
  // The Model component: its parts, how it is drawn and culled, and each part's material
  if (!ImGui::CollapsingHeader("Model", ImGuiTreeNodeFlags_DefaultOpen))
    return false;

  if (ImGui::SmallButton("Remove##model")) {
    componentManager.removeComponent<Model>(entity);
    renderSystem.markBatchesDirty();
    return true;
  }

  ImGui::Separator();
  auto &model = componentManager.get<Model>(entity);
  const Mesh &mesh = resourceSystem.getMesh(model.meshHandle);
  const auto &submeshes = mesh.getSubmeshes();

  constexpr int kSlotCount = 6;
  const char *labels[kSlotCount] = {"Diffuse", "Normal", "Emission", "Metal/Rough", "Occlusion", "Height"};
  const TextureSlot slots[kSlotCount] = {TextureSlot::Diffuse,           TextureSlot::Normal,
                                         TextureSlot::Emission,          TextureSlot::MetallicRoughness,
                                         TextureSlot::Occlusion,         TextureSlot::Height};
  // The texture a material has in a slot (0: none; a solid color is no texture here, it is the Color)
  const auto textureOf = [&](const Material &material, int slot) -> GLuint {
    const GLuint texture = slot == 0   ? (material.hasDiffuseTexture() ? material.getDiffuse() : 0)
                           : slot == 1 ? material.getNormal()
                           : slot == 2 ? material.getEmission()
                           : slot == 3 ? material.getMetallicRoughness()
                           : slot == 4 ? material.getOcclusion()
                                       : material.getHeight();
    if (!texture || Material::isDefaultTexture(texture))
      return GLuint(0);
    return resourceSystem.getTexturePath(texture).rfind("solid_", 0) == 0 ? 0 : texture;
  };
  // A texture as an asset path ("" when it has no file: embedded in the model)
  const auto assetPathOf = [&](GLuint texture) -> std::string {
    std::string path = texture ? EngineConfig::relativePath(resourceSystem.getTexturePath(texture)) : std::string();
    if (path.rfind(EngineConfig::ASSETS_PREFIX, 0) == 0)
      path.erase(0, EngineConfig::ASSETS_PREFIX.size());
    return path;
  };

  ImGui::Text("%zu parts", submeshes.size());

  // Levels of detail: simplified versions made when the model loads, chosen by distance (Settings > LOD bias)
  if (mesh.lodCount() > 1) {
    ImGui::Checkbox("Level of detail", &model.lod);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Drawn with fewer triangles when far enough that the difference is under a pixel");
    std::string triangles;
    for (int level = 0; level < mesh.lodCount(); ++level)
      triangles += (level ? " / " : "") + std::to_string(mesh.lodTriangles(level));
    ImGui::Text("%d levels: %s triangles", mesh.lodCount(), triangles.c_str());
    ImGui::Text("Drawn at level %d", model.lod ? std::min(model.lodLevel, mesh.lodCount() - 1) : 0);
  } else {
    ImGui::TextDisabled("No levels of detail (%u triangles)", mesh.lodTriangles(0));
  }

  // Occlusion culling (Settings > Occlusion culling): what this model hides, and whether it can be hidden
  {
    int occluder = static_cast<int>(model.occluder);
    if (ImGui::Combo("Occluder", &occluder, "Auto\0Always\0Never\0"))
      model.occluder = static_cast<OccluderMode>(occluder);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Whether this model hides what is behind it from the occlusion culling. Auto: large, opaque, "
                        "static ones (no body or a static one). Always: also small or moving ones. Never: not even "
                        "when large. Skinned, see-through and custom-shaded models never do.");
    ImGui::Checkbox("Occludable", &model.occludable);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Not drawn when fully hidden behind occluders. Turn off for what must always be drawn.");
    const char *impostors[] = {model.drawnAsImpostor ? "Auto (a picture now)" : "Auto", "Yes", "No"};
    const bool impostorsOpen = ImGui::BeginCombo("Impostor", impostors[static_cast<int>(model.impostor)]);
    const bool impostorHovered = ImGui::IsItemHovered();
    if (impostorsOpen) {
      for (int i = 0; i < IM_ARRAYSIZE(impostors); ++i)
        if (ImGui::Selectable(i == 0 ? "Auto" : impostors[i], static_cast<int>(model.impostor) == i))
          for (Entity each : m_selection)
            if (Model *other = componentManager.tryGet<Model>(each))
              other->impostor = static_cast<ImpostorMode>(i);
      ImGui::EndCombo();
    }
    if (impostorHovered)
      ImGui::SetTooltip("Whether it is drawn as a flat picture of itself when far away, which costs almost nothing.\n"
                        "The pictures are made by the engine. Auto: when the models like it have triangles enough\n"
                        "to be worth it. Yes: always. No: never. Animated and see-through models never are.\n"
                        "With several models selected, it changes them all.");
    const bool isStatic = engine.isStaticModel(selectedEntity);
    const char *statics[] = {isStatic ? "Auto (static)" : "Auto (moves)", "Yes", "No"};
    const bool staticsOpen = ImGui::BeginCombo("Static", statics[static_cast<int>(model.staticMode)]);
    const bool staticHovered = ImGui::IsItemHovered();
    if (staticsOpen) {
      for (int i = 0; i < IM_ARRAYSIZE(statics); ++i)
        if (ImGui::Selectable(i == 0 ? "Auto" : statics[i], static_cast<int>(model.staticMode) == i))
          for (Entity each : m_selection)
            if (Model *other = componentManager.tryGet<Model>(each))
              other->staticMode = static_cast<StaticMode>(i);
      ImGui::EndCombo();
    }
    if (staticHovered)
      ImGui::SetTooltip("Whether baked lighting sees it: light bounces off it, and it blocks light.\n"
                        "Auto: yes, unless it has a script, an animation, a moving body... or hangs from something\n"
                        "that does. Yes: always. No: never, for what something else moves (a door a lever opens).\n"
                        "With several models selected, it changes them all.");
    if (isStatic) {
      ImGui::DragFloat("Lightmap scale", &model.lightmapScale, 0.05f, 0.0f, 16.0f, "%.2f");
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Resolution of its lightmap, times the scene's. 0: no lightmap, lit by the light probes\n"
                          "(enough for something small).");
    }
  }

  if (ImGui::DragFloat("Opacity", &model.opacity, 0.01f, 0.0f, 1.0f, "%.2f"))
    renderSystem.markBatchesDirty();
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("The whole model's opacity, for this entity only");

  GameEntity gameEntity(engine, entity);
  // A material file dropped on a Material field (or typed in it) gives the part, or every part, the file's shared
  // material; X gives back the model file's own. A scene edit.
  const auto materialField = [&](const char *id, const std::string &current, int part) {
    ImGui::PushID(id);
    std::string typed;
    ImGui::SetNextItemWidth(ui(200.0f));
    const bool entered = pathField("##material", current, typed);
    const std::optional<std::string> dropped = acceptAssetDrop(AssetBrowser::Kind::Material);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("A material file (.mat.json): drop one from the asset browser, or type its path.\n"
                        "Every part using a file shares its material: changing it changes them all.");
    ImGui::SameLine();
    const bool clear = !current.empty() && ImGui::Button("X");
    if (clear && ImGui::IsItemHovered())
      ImGui::SetTooltip("Back to the model file's own material");
    if (dropped || (entered && typed != current) || clear) {
      engine.beginCheckpoint();
      gameEntity.setMaterial(clear ? std::string() : dropped ? *dropped : typed, part);
    }
    ImGui::PopID();
  };
  if (model.materialHandles.size() > 1) {
    std::string shared = resourceSystem.getMaterialFile(entity, 0);
    for (size_t i = 1; i < model.materialHandles.size() && !shared.empty(); ++i)
      if (resourceSystem.getMaterialFile(entity, static_cast<int>(i)) != shared)
        shared.clear();
    ImGui::TextUnformatted("Material of every part");
    materialField("all", shared, -1);
  }

  // One change to part i. On a material file's shared material it goes to the file's material, which every part using
  // the file shows: an asset edit (one undo step per drag, "*" until Save). Otherwise it goes to this entity's part, a
  // scene edit (a part sharing the model's material gets a copy of its own first).
  const auto editPart = [&](size_t i, const std::function<void()> &change) {
    const std::string file = resourceSystem.materialFilePath(model.materialHandles[i]);
    if (file.empty()) {
      change();
      renderSystem.markBatchesDirty();
      return;
    }
    // A step still open for something else (another file, another kind of asset) is closed first, so this edit does
    // not land in it
    if (m_assetHistory.editing() &&
        (m_assetHistory.pending().kind != "material" || m_assetHistory.pending().asset != file)) {
      if (m_assetHistory.pending().kind == "material") {
        const std::string other = m_assetHistory.pending().asset;
        if (m_assetHistory.commitEdit(resourceSystem.materialFileJson(other), m_materialDirty.count(other) > 0, true,
                                      engine.undoSequence()))
          engine.clearRedo();
      } else {
        m_assetHistory.cancelEdit();
      }
    }
    if (!m_assetHistory.editing()) {
      AssetHistory::Step step;
      step.kind = "material";
      step.asset = file;
      step.before = resourceSystem.materialFileJson(file);
      step.dirtyBefore = m_materialDirty.count(file) > 0;
      m_assetHistory.beginEdit(std::move(step));
    }
    change();                                                              // onto a copy for this entity...
    resourceSystem.setMaterialFileValues(file, model.materialHandles[i]); // ...which the file's material takes
    resourceSystem.setMaterial(entity, static_cast<int>(i), file);         // and the part shares it again
    m_materialDirty.insert(file);
    renderSystem.markBatchesDirty();
  };

  for (size_t i = 0; i < model.materialHandles.size(); ++i) {
    ImGui::PushID(static_cast<int>(i));
    const int part = static_cast<int>(i);
    const std::string &partName = i < submeshes.size() ? submeshes[i].name : std::string();
    const std::string file = resourceSystem.materialFilePath(model.materialHandles[i]);
    const std::string source = resourceSystem.getMaterial(model.materialHandles[i]).getSourceFile();
    const bool dirty = !file.empty() && m_materialDirty.count(file) > 0;
    std::string title = std::to_string(i) + ": " + (partName.empty() ? "part" : partName);
    if (!source.empty())
      title += "  [" + std::filesystem::path(source).filename().string() + (file.empty() ? ", own copy" : "") +
               (dirty ? "*" : "") + "]";
    if (!model.isPartVisible(i))
      title += " (hidden)";
    const bool hasShader = !resourceSystem.getMaterial(model.materialHandles[i]).getShaderPath().empty();
    // A lone part, or one with a custom shader, starts open
    const bool open = ImGui::TreeNodeEx((title + "###part").c_str(),
                                        hasShader || model.materialHandles.size() == 1 ? ImGuiTreeNodeFlags_DefaultOpen
                                                                                       : ImGuiTreeNodeFlags_None);
    if (!open) {
      ImGui::PopID();
      continue;
    }
    bool partVisible = model.isPartVisible(i);
    if (ImGui::Checkbox("Visible", &partVisible)) {
      engine.beginCheckpoint();
      engine.setPartVisible(entity, partVisible, part);
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Draws this part (and its shadow) or not; saved with the scene");

    // Which material it is: a file's shared one, this entity's copy of one, or the model file's own
    ImGui::SeparatorText("Material");
    materialPreviewImage(model.materialHandles[i], ui(64.0f));
    ImGui::SameLine();
    ImGui::BeginGroup();
    materialField("part", source, part);
    ImGui::EndGroup();
    if (!file.empty()) {
      ImGui::TextDisabled("Shared by %d part(s): changes here change them all%s", resourceSystem.materialFileUsers(file),
                          dirty ? " (not saved)" : "");
      if (ImGui::Button("Save##material")) {
        if (resourceSystem.saveMaterialFile(model.materialHandles[i], file))
          m_materialDirty.erase(file);
      }
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Writes %s", file.c_str());
      if (dirty) {
        ImGui::SameLine();
        if (ImGui::Button("Revert##material")) {
          // One undo step: Ctrl+Z brings the changes back
          AssetHistory::Step step;
          step.kind = "material";
          step.asset = file;
          step.before = resourceSystem.materialFileJson(file);
          step.dirtyBefore = true;
          if (resourceSystem.reloadMaterialFile(file)) {
            step.after = resourceSystem.materialFileJson(file);
            step.dirtyAfter = false;
            m_assetHistory.push(std::move(step), engine.undoSequence());
            engine.clearRedo();
            m_materialDirty.erase(file);
            renderSystem.markBatchesDirty();
          }
        }
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Reads the file again, dropping the changes not saved");
      }
      ImGui::SameLine();
      if (ImGui::Button("Make unique")) {
        engine.beginCheckpoint();
        resourceSystem.ensureOwnMaterial(model.materialHandles[i]);
        renderSystem.markBatchesDirty();
      }
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Gives this entity a copy of the material, to change it here alone (saved in the scene)");
    } else if (!source.empty()) {
      ImGui::TextDisabled("This entity's own copy of the file (its changes are saved in the scene)");
      if (ImGui::Button("Use the file again")) {
        engine.beginCheckpoint();
        gameEntity.setMaterial(source, part);
      }
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Shares the file's material again, dropping this entity's changes");
      ImGui::SameLine();
      if (ImGui::Button("Save as material file...")) {
        m_saveMaterialDialog.request = true;
        m_saveMaterialDialog.entity = entity;
        m_saveMaterialDialog.part = part;
        m_saveMaterialDialog.error.clear();
        const Material &cur = resourceSystem.getMaterial(model.materialHandles[i]);
        m_saveMaterialDialog.hasEmbeddedTextures = false;
        for (int t = 0; t < kSlotCount; ++t) {
          const GLuint tex = textureOf(cur, t);
          if (tex && assetPathOf(tex).empty())
            m_saveMaterialDialog.hasEmbeddedTextures = true;
        }
        std::string suggested = std::filesystem::path(source).stem().string();
        if (suggested.size() > 4 && suggested.compare(suggested.size() - 4, 4, ".mat") == 0)
          suggested.erase(suggested.size() - 4);
        std::strncpy(m_saveMaterialDialog.name, suggested.c_str(), sizeof(m_saveMaterialDialog.name) - 1);
        m_saveMaterialDialog.name[sizeof(m_saveMaterialDialog.name) - 1] = '\0';
      }
    } else {
      ImGui::TextDisabled("The model file's own material (changes are this entity's, saved in the scene)");
      if (ImGui::Button("Save as material file...")) {
        m_saveMaterialDialog.request = true;
        m_saveMaterialDialog.entity = entity;
        m_saveMaterialDialog.part = part;
        m_saveMaterialDialog.error.clear();
        const Material &cur = resourceSystem.getMaterial(model.materialHandles[i]);
        m_saveMaterialDialog.hasEmbeddedTextures = false;
        for (int t = 0; t < kSlotCount; ++t) {
          const GLuint tex = textureOf(cur, t);
          if (tex && assetPathOf(tex).empty())
            m_saveMaterialDialog.hasEmbeddedTextures = true;
        }
        std::string suggested = !partName.empty() ? partName : std::string("Material");
        if (suggested == "Material")
          if (const Name *n = componentManager.tryGet<Name>(entity); n && !n->name.empty())
            suggested = n->name;
        std::strncpy(m_saveMaterialDialog.name, suggested.c_str(), sizeof(m_saveMaterialDialog.name) - 1);
        m_saveMaterialDialog.name[sizeof(m_saveMaterialDialog.name) - 1] = '\0';
      }
    }

    // The values below are read once: an edit may give the part another material
    const Material values = resourceSystem.getMaterial(model.materialHandles[i]);

    // The shader: the standard one, or a custom surface shader file (listed when the list opens)
    ImGui::SeparatorText("Shader");
    {
      const std::string current = values.getShaderPath();
      std::optional<std::string> chosen;
      ImGui::SetNextItemWidth(ui(220.0f));
      if (ImGui::BeginCombo("##shader", current.empty() ? "Standard" : current.c_str())) {
        if (ImGui::IsWindowAppearing())
          m_shaderChoices = AssetBrowser::listFiles(AssetBrowser::Kind::Shader);
        if (ImGui::Selectable("Standard", current.empty()))
          chosen = std::string();
        for (const std::string &path : m_shaderChoices)
          if (ImGui::Selectable(path.c_str(), path == current))
            chosen = path;
        ImGui::EndCombo();
      }
      if (const std::optional<std::string> dropped = acceptAssetDrop(AssetBrowser::Kind::Shader))
        chosen = dropped;
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Standard: the engine's lit shader. A .glsl file adds its surface() and/or vertex() to it\n"
                          "(see shaders/examples), a .shadergraph.json does it with nodes; drop one from the asset\n"
                          "browser or pick it here.");
      if (isShaderGraphPath(current)) {
        ImGui::SameLine();
        if (ImGui::Button("Edit graph"))
          openShaderGraph(engine, current);
      }
      if (chosen && *chosen != current)
        editPart(i, [&]() { resourceSystem.setShader(entity, part, *chosen); });

      // The shader's own uniforms, found by reading its file
      if (!current.empty()) {
        const CustomShader *custom = resourceSystem.findCustomShader(current);
        if (!custom || !custom->ok) {
          ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "Does not compile (see the log): drawn with the standard shader");
        } else {
          for (const ShaderParamDecl &decl : custom->code.params) {
            ImGui::PushID(decl.name.c_str());
            const ShaderValue now = resourceSystem.getShaderParam(entity, part, decl.name).value_or(shaderParamDefault(decl));
            const char *label = decl.name.c_str();
            bool changed = false;
            ShaderValue edited = now;
            switch (decl.type) {
            case ShaderParamType::Float: {
              float v = shaderValueAsVec4(now).x;
              changed = ImGui::DragFloat(label, &v, 0.01f);
              edited = v;
              break;
            }
            case ShaderParamType::Vec2: {
              glm::vec2 v(shaderValueAsVec4(now));
              changed = ImGui::DragFloat2(label, &v.x, 0.01f);
              edited = v;
              break;
            }
            case ShaderParamType::Vec3: {
              glm::vec3 v(shaderValueAsVec4(now));
              changed = nameHasColor(decl.name) ? ImGui::ColorEdit3(label, &v.x, ImGuiColorEditFlags_Float)
                                                : ImGui::DragFloat3(label, &v.x, 0.01f);
              edited = v;
              break;
            }
            case ShaderParamType::Vec4: {
              glm::vec4 v = shaderValueAsVec4(now);
              changed = nameHasColor(decl.name) ? ImGui::ColorEdit4(label, &v.x, ImGuiColorEditFlags_Float)
                                                : ImGui::DragFloat4(label, &v.x, 0.01f);
              edited = v;
              break;
            }
            case ShaderParamType::Texture: {
              std::string typedTexture;
              const std::string *shown = std::get_if<std::string>(&now);
              ImGui::SetNextItemWidth(ui(180.0f));
              changed = pathField("##texture", shown ? *shown : std::string(), typedTexture);
              const std::optional<std::string> droppedTexture = acceptAssetDrop(AssetBrowser::Kind::Texture);
              ImGui::SameLine();
              const bool clear = ImGui::Button("X");
              ImGui::SameLine();
              ImGui::TextUnformatted(label);
              if (droppedTexture || clear)
                typedTexture = clear ? std::string() : *droppedTexture;
              changed = changed || droppedTexture || clear;
              edited = typedTexture;
              break;
            }
            }
            if (changed)
              editPart(i, [&]() { resourceSystem.setShaderParam(entity, part, decl.name, edited); });
            ImGui::PopID();
          }
        }
      }
    }

    // The textures: a picture of each, a texture dropped from the asset browser (or picked) on it to set it, X to clear
    ImGui::SeparatorText("Textures");
    {
      const std::string fillId = "fill_folder_" + std::to_string(i);
      std::string pickedFolder;
      {
        PickedFile &picked = pickedFile();
        std::lock_guard<std::mutex> lock(picked.mutex);
        if (picked.age >= 0 && picked.id == fillId) {
          pickedFolder = picked.path;
          picked.age = -1;
        }
      }
      if (!pickedFolder.empty()) {
        const std::vector<TextureSet> sets = scanTextureSetsInFolder(pickedFolder);
        if (sets.empty()) {
          setStatus("No texture set found in that folder", true);
        } else if (sets.size() == 1) {
          applyTextureSetToPart(engine, entity, part, sets[0]);
        } else {
          m_textureSetPicker = {true, entity, part, sets};
        }
      }
      if (ImGui::SmallButton("Fill from folder")) {
        // If the part already has a texture with a file path, try its folder and set first
        std::string existingTex;
        for (int s = 0; s < kSlotCount && existingTex.empty(); ++s) {
          if (const GLuint tex = textureOf(values, s)) {
            const std::string p = resourceSystem.getTexturePath(tex);
            if (!p.empty() && p.rfind("solid_", 0) != 0)
              existingTex = PathUtils::normalizeSeparators(EngineConfig::resolveAsset(p));
          }
        }
        bool filled = false;
        if (!existingTex.empty()) {
          const std::string folder =
              PathUtils::normalizeSeparators(std::filesystem::path(existingTex).parent_path().string());
          const std::vector<TextureSet> sets = scanTextureSetsInFolder(folder);
          const TextureFileMatch m = classifyTextureFile(existingTex);
          for (const TextureSet &s : sets) {
            if (s.diffuse == existingTex || s.normal == existingTex || s.roughness == existingTex ||
                s.metallic == existingTex || s.occlusion == existingTex || s.orm == existingTex ||
                s.emission == existingTex || s.height == existingTex || (m.slot != TextureSetSlot::None && s.name == m.setName)) {
              applyTextureSetToPart(engine, entity, part, s);
              filled = true;
              break;
            }
          }
        }
        if (!filled)
          SDL_ShowOpenFolderDialog(fileDialogCallback, new std::string(fillId), window, nullptr, false);
      }
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Fills every texture slot from matching file names in the texture's folder (or a folder you pick);\n"
                          "a slot the set has no file for is cleared, and files from outside the project are copied in");
    }
    for (int t = 0; t < kSlotCount; ++t) {
      ImGui::PushID(t);
      const GLuint texture = textureOf(values, t);
      const float side = ui(36.0f);
      if (texture)
        ImGui::Image(static_cast<ImTextureID>(texture), ImVec2(side, side));
      else
        ImGui::Button("##none", ImVec2(side, side));
      std::optional<std::string> chosen = acceptAssetDrop(AssetBrowser::Kind::Texture);
      if (texture && ImGui::IsItemHovered()) {
        ImGui::BeginTooltip();
        ImGui::Image(static_cast<ImTextureID>(texture), ImVec2(ui(192.0f), ui(192.0f)));
        ImGui::EndTooltip();
      }
      ImGui::SameLine();
      ImGui::BeginGroup();
      ImGui::TextUnformatted(labels[t]);
      const std::string path = assetPathOf(texture);
      ImGui::TextDisabled("%s", !texture ? "none: drop a texture here" : path.empty() ? "(inside the model file)" : path.c_str());
      ImGui::EndGroup();
      if (const std::optional<std::string> dropped = acceptAssetDrop(AssetBrowser::Kind::Texture))
        chosen = dropped;
      char picked[512] = "";
      pickFileButton((std::string("pick_") + std::to_string(i) + "_" + labels[t]).c_str(), picked, sizeof(picked), window);
      if (picked[0])
        chosen = copyTextureIntoAssets(std::string(picked));
      if (texture) {
        ImGui::SameLine();
        if (ImGui::Button("X"))
          editPart(i, [&]() { resourceSystem.removeTexture(entity, part, slots[t]); });
        if (t == 1 && !resourceSystem.getTexturePath(texture).empty()) {
          ImGui::SameLine();
          if (ImGui::Button("Flip green")) {
            // Toggles: a "<name>_flipped" goes back to "<name>" when that file is beside it; otherwise "<name>_flipped"
            // is written (or reused while newer than its source, so a texture already loaded from it is not stale)
            const std::filesystem::path normalMap(EngineConfig::resolveAsset(resourceSystem.getTexturePath(texture)));
            const std::string stem = normalMap.stem().string();
            const std::string kFlippedSuffix = "_flipped";
            std::string flipped;
            std::error_code ec;
            if (stem.size() > kFlippedSuffix.size() &&
                stem.compare(stem.size() - kFlippedSuffix.size(), kFlippedSuffix.size(), kFlippedSuffix) == 0) {
              const std::string baseStem = stem.substr(0, stem.size() - kFlippedSuffix.size());
              for (const char *ext : {".png", ".jpg", ".jpeg", ".tga", ".bmp"}) {
                const std::filesystem::path original = normalMap.parent_path() / (baseStem + ext);
                if (std::filesystem::exists(original, ec)) {
                  flipped = PathUtils::normalizeSeparators(original.string());
                  break;
                }
              }
            }
            if (flipped.empty())
              flipped = flipNormalGreen(PathUtils::normalizeSeparators(normalMap.string()), kFlippedSuffix, true);
            if (!flipped.empty()) {
              editPart(i, [&]() { resourceSystem.setTexture(entity, part, TextureSlot::Normal, flipped); });
              setStatus("Flipped normal green channel");
            } else {
              setStatus("Could not flip normal map", true);
            }
          }
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Inverts the green channel (DirectX <-> OpenGL) into <name>_flipped.png");
        }
      }
      if (chosen)
        editPart(i, [&]() { resourceSystem.setTexture(entity, part, slots[t], *chosen); });
      ImGui::PopID();
    }

    ImGui::SeparatorText("Surface");
    // A texture's tint, or the color itself without one
    if (textureOf(values, 0)) {
      glm::vec4 tint = values.getBaseColorFactor();
      if (ImGui::ColorEdit4("Tint", &tint.x))
        editPart(i, [&]() { resourceSystem.setTint(entity, part, tint); });
    } else {
      glm::vec3 color = values.getDiffuseColor();
      if (ImGui::ColorEdit3("Color", &color.x))
        editPart(i, [&]() { resourceSystem.setSolidColor(entity, part, color); });
    }
    float metallic = values.getMetallic();
    if (ImGui::SliderFloat("Metallic", &metallic, 0.0f, 1.0f))
      editPart(i, [&]() { resourceSystem.setMetallic(entity, part, metallic); });
    float roughness = values.getRoughness();
    if (ImGui::SliderFloat("Roughness", &roughness, 0.0f, 1.0f))
      editPart(i, [&]() { resourceSystem.setRoughness(entity, part, roughness); });
    glm::vec3 emissionColor = values.getEmissionColor();
    float emissionStrength = values.getEmissionStrength();
    if (ImGui::ColorEdit3("Emission", &emissionColor.x))
      editPart(i, [&]() { resourceSystem.setEmission(entity, part, emissionColor, emissionStrength); });
    if (ImGui::DragFloat("Emission strength", &emissionStrength, 0.1f, 0.0f, 50.0f))
      editPart(i, [&]() { resourceSystem.setEmission(entity, part, emissionColor, emissionStrength); });
    bool unlit = values.isUnlit();
    if (ImGui::Checkbox("Unlit", &unlit))
      editPart(i, [&]() { resourceSystem.setUnlit(entity, part, unlit); });
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Its own color, with no lights, shadows or sky light");
    bool screenReflections = values.screenReflections();
    if (ImGui::Checkbox("Screen reflections", &screenReflections))
      editPart(i, [&]() { resourceSystem.setScreenReflections(entity, part, screenReflections); });
    float refraction = values.getRefraction();
    if (ImGui::SliderFloat("Refraction", &refraction, 0.0f, 1.0f))
      editPart(i, [&]() { resourceSystem.setRefraction(entity, part, refraction); });
    if (textureOf(values, 5)) {
      float heightScale = values.getHeightScale();
      if (ImGui::SliderFloat("Height scale", &heightScale, 0.0f, Material::kMaxHeightScale, "%.3f"))
        editPart(i, [&]() { resourceSystem.setHeightScale(entity, part, heightScale); });
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("How deep the height map makes the surface look, in texture coordinates (0 turns it off).\n"
                          "Standard shader only: not with a custom shader or an alpha cutout");
    }

    ImGui::TreePop();
    ImGui::PopID();
  }

  return false;
}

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
    const std::string written =
        savePartAsMaterialFile(engine, m_saveMaterialDialog.entity, m_saveMaterialDialog.part, m_saveMaterialDialog.name);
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
    AssetHistory::Step step;
    step.kind = "material";
    step.asset = file;
    step.before = resourceSystem.materialFileJson(file);
    step.dirtyBefore = m_materialDirty.count(file) > 0;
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

  std::string status = "Filled textures from set \"" + (prep.setName.empty() ? std::string("default") : prep.setName) + "\"";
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
