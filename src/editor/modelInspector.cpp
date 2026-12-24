// The Properties panel's section for a model: its parts, their materials, shaders and textures.

#include "editor/editorUISystem.h"

#include "components/model.h"
#include "components/name.h"
#include "editor/editorShared.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "foundation/ecs/componentManager.h"
#include "rendering/resources/customShader.h"
#include "rendering/resources/material.h"
#include "rendering/resources/mesh.h"
#include "systems/render/resourceSystem.h"
#include "systems/render/textureSets.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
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
  const bool entered =
      ImGui::InputText(label, state.text.data(), state.text.size(), ImGuiInputTextFlags_EnterReturnsTrue);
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

// Shows a parameter of a custom shader with the widget its type asks for; its new value when it was edited
std::optional<ShaderValue> editShaderValue(const ShaderParamDecl &decl, const ShaderValue &now, float pathWidth) {
  const char *label = decl.name.c_str();
  switch (decl.type) {
  case ShaderParamType::Float: {
    float v = shaderValueAsVec4(now).x;
    if (ImGui::DragFloat(label, &v, 0.01f))
      return v;
    break;
  }
  case ShaderParamType::Vec2: {
    glm::vec2 v(shaderValueAsVec4(now));
    if (ImGui::DragFloat2(label, &v.x, 0.01f))
      return v;
    break;
  }
  case ShaderParamType::Vec3: {
    glm::vec3 v(shaderValueAsVec4(now));
    if (nameHasColor(decl.name) ? ImGui::ColorEdit3(label, &v.x, ImGuiColorEditFlags_Float)
                                : ImGui::DragFloat3(label, &v.x, 0.01f))
      return v;
    break;
  }
  case ShaderParamType::Vec4: {
    glm::vec4 v = shaderValueAsVec4(now);
    if (nameHasColor(decl.name) ? ImGui::ColorEdit4(label, &v.x, ImGuiColorEditFlags_Float)
                                : ImGui::DragFloat4(label, &v.x, 0.01f))
      return v;
    break;
  }
  case ShaderParamType::Texture: {
    std::string typed;
    const std::string *shown = std::get_if<std::string>(&now);
    ImGui::SetNextItemWidth(pathWidth);
    const bool entered = pathField("##texture", shown ? *shown : std::string(), typed);
    const std::optional<std::string> dropped = acceptAssetDrop(AssetBrowser::Kind::Texture);
    ImGui::SameLine();
    const bool clear = ImGui::Button("X");
    ImGui::SameLine();
    ImGui::TextUnformatted(label);
    if (clear)
      return std::string();
    if (dropped)
      return *dropped;
    if (entered)
      return typed;
    break;
  }
  }
  return std::nullopt;
}

// The folder picked in the dialog opened as `id`, once; "" while there is none
std::string takePickedFolder(const std::string &id) {
  PickedFile &picked = pickedFile();
  std::lock_guard<std::mutex> lock(picked.mutex);
  if (picked.age < 0 || picked.id != id)
    return "";
  picked.age = -1;
  return picked.path;
}

// A normal map with its green channel inverted: "<name>_flipped" goes back to "<name>" when that file is beside it;
// otherwise "<name>_flipped" is written (or reused while newer than its source, so a texture already loaded from it is
// not stale). "" when it could not be written.
std::string flippedNormalMap(const std::filesystem::path &normalMap) {
  const std::string suffix = "_flipped";
  const std::string stem = normalMap.stem().string();
  if (stem.size() > suffix.size() && stem.compare(stem.size() - suffix.size(), suffix.size(), suffix) == 0) {
    const std::string baseStem = stem.substr(0, stem.size() - suffix.size());
    std::error_code ec;
    for (const char *ext : {".png", ".jpg", ".jpeg", ".tga", ".bmp"}) {
      const std::filesystem::path original = normalMap.parent_path() / (baseStem + ext);
      if (std::filesystem::exists(original, ec))
        return PathUtils::normalizeSeparators(original.string());
    }
  }
  return flipNormalGreen(PathUtils::normalizeSeparators(normalMap.string()), suffix, true);
}

// The texture set of its folder that a texture file belongs to
std::optional<TextureSet> textureSetOf(const std::string &file) {
  const TextureFileMatch match = classifyTextureFile(file);
  const std::string folder = PathUtils::normalizeSeparators(std::filesystem::path(file).parent_path().string());
  for (const TextureSet &set : scanTextureSetsInFolder(folder))
    if (set.diffuse == file || set.normal == file || set.roughness == file || set.metallic == file ||
        set.occlusion == file || set.orm == file || set.emission == file || set.height == file ||
        (match.slot != TextureSetSlot::None && set.name == match.setName))
      return set;
  return std::nullopt;
}

constexpr TextureSlot kSlots[] = {TextureSlot::Diffuse,           TextureSlot::Normal,    TextureSlot::Emission,
                                  TextureSlot::MetallicRoughness, TextureSlot::Occlusion, TextureSlot::Height};

const char *nameOf(TextureSlot slot) {
  switch (slot) {
  case TextureSlot::Diffuse:
    return "Diffuse";
  case TextureSlot::Normal:
    return "Normal";
  case TextureSlot::Emission:
    return "Emission";
  case TextureSlot::MetallicRoughness:
    return "Metal/Rough";
  case TextureSlot::Occlusion:
    return "Occlusion";
  case TextureSlot::Height:
    return "Height";
  }
  return "";
}

gpu::Texture textureIn(const Material &material, TextureSlot slot) {
  switch (slot) {
  case TextureSlot::Diffuse:
    return material.hasDiffuseTexture() ? material.getDiffuse()
                                        : gpu::Texture(); // a solid color is no texture: it is the Color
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
} // namespace

// One frame's drawing of the section
struct EditorUISystem::ModelInspector {
  EditorUISystem &editor;
  Engine &engine;
  const Entity entity;
  ComponentManager &components;
  ResourceSystem &resources;
  SDL_Window *window;
  Model &model;
  const Mesh &mesh;

  void draw();

private:
  // The whole model
  void drawLevelsOfDetail();
  void drawCulling();
  void drawStatic();
  template <typename Mode>
  void modeCombo(const char *label, const char *autoShown, Mode Model::*mode, const char *tooltip);
  void drawSharedMaterial();

  // A part and its material
  void drawPart(int part);
  void drawMaterial(int part);
  void drawMaterialFile(int part, const std::string &file);
  void revertMaterialFile(const std::string &file);
  void materialField(const char *id, const std::string &current, int part);
  void saveAsFileButton(int part, const std::string &suggestedName);
  void drawShader(int part, const Material &values);
  void drawShaderParams(int part, const std::string &shader);
  void drawTextures(int part, const Material &values);
  void fillFromFolder(int part, const Material &values);
  void drawTexture(int part, const Material &values, TextureSlot slot);
  void flipGreenButton(int part, gpu::Texture normalMap);
  void drawSurface(int part, const Material &values);

  void editPart(int part, const std::function<void()> &change);
  void closeOtherStep(const std::string &file);

  const Material &materialOf(int part) const { return resources.getMaterial(model.materialHandles[part]); }
  std::string partName(int part) const;
  gpu::Texture textureOf(const Material &material, TextureSlot slot) const;
  std::string assetPathOf(gpu::Texture texture) const;
};

void EditorUISystem::ModelInspector::draw() {
  ImGui::Text("%zu parts", mesh.getSubmeshes().size());
  drawLevelsOfDetail();
  drawCulling();
  drawStatic();
  ImGui::DragFloat("Opacity", &model.opacity, 0.01f, 0.0f, 1.0f, "%.2f");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("The whole model's opacity, for this entity only");
  if (model.materialHandles.size() > 1)
    drawSharedMaterial();
  for (size_t part = 0; part < model.materialHandles.size(); ++part) {
    ImGui::PushID(static_cast<int>(part));
    drawPart(static_cast<int>(part));
    ImGui::PopID();
  }
}

// Simplified versions made when the model loads, chosen by distance (Settings > LOD bias)
void EditorUISystem::ModelInspector::drawLevelsOfDetail() {
  if (mesh.lodCount() <= 1) {
    ImGui::TextDisabled("No levels of detail (%u triangles)", mesh.lodTriangles(0));
    return;
  }
  ImGui::Checkbox("Level of detail", &model.lod);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Drawn with fewer triangles when far enough that the difference is under a pixel");
  std::string triangles;
  for (int level = 0; level < mesh.lodCount(); ++level)
    triangles += (level ? " / " : "") + std::to_string(mesh.lodTriangles(level));
  ImGui::Text("%d levels: %s triangles", mesh.lodCount(), triangles.c_str());
  ImGui::Text("Drawn at level %d", model.lod ? std::min(model.lodLevel, mesh.lodCount() - 1) : 0);
}

// Occlusion culling (Settings > Occlusion culling): what this model hides, and whether it can be hidden. And the
// picture drawn in its place far away.
void EditorUISystem::ModelInspector::drawCulling() {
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
  modeCombo("Impostor", model.drawnAsImpostor ? "Auto (a picture now)" : "Auto", &Model::impostor,
            "Whether it is drawn as a flat picture of itself when far away, which costs almost nothing.\n"
            "The pictures are made by the engine. Auto: when the models like it have triangles enough\n"
            "to be worth it. Yes: always. No: never. Animated and see-through models never are.\n"
            "With several models selected, it changes them all.");
}

void EditorUISystem::ModelInspector::drawStatic() {
  const bool isStatic = engine.editing().isStaticModel(entity);
  modeCombo("Static", isStatic ? "Auto (static)" : "Auto (moves)", &Model::staticMode,
            "Whether baked lighting sees it: light bounces off it, and it blocks light.\n"
            "Auto: yes, unless it has a script, an animation, a moving body... or hangs from something\n"
            "that does. Yes: always. No: never, for what something else moves (a door a lever opens).\n"
            "With several models selected, it changes them all.");
  if (!isStatic)
    return;
  ImGui::DragFloat("Lightmap scale", &model.lightmapScale, 0.05f, 0.0f, 16.0f, "%.2f");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Resolution of its lightmap, times the scene's. 0: no lightmap, lit by the light probes\n"
                      "(enough for something small).");
}

// Auto, Yes or No, for every selected model. `autoShown`: what the closed list says for Auto.
template <typename Mode>
void EditorUISystem::ModelInspector::modeCombo(const char *label, const char *autoShown, Mode Model::*mode,
                                               const char *tooltip) {
  const char *choices[] = {"Auto", "Yes", "No"};
  const int current = static_cast<int>(model.*mode);
  const bool open = ImGui::BeginCombo(label, current == 0 ? autoShown : choices[current]);
  const bool hovered = ImGui::IsItemHovered();
  if (open) {
    for (int i = 0; i < IM_ARRAYSIZE(choices); ++i)
      if (ImGui::Selectable(choices[i], static_cast<int>(model.*mode) == i))
        for (Entity each : editor.m_selection)
          if (Model *other = components.tryGet<Model>(each))
            other->*mode = static_cast<Mode>(i);
    ImGui::EndCombo();
  }
  if (hovered)
    ImGui::SetTooltip("%s", tooltip);
}

// The material file of every part, "" when they do not all use the same
void EditorUISystem::ModelInspector::drawSharedMaterial() {
  std::string shared = resources.getMaterialFile(entity, 0);
  for (size_t part = 1; part < model.materialHandles.size() && !shared.empty(); ++part)
    if (resources.getMaterialFile(entity, static_cast<int>(part)) != shared)
      shared.clear();
  ImGui::TextUnformatted("Material of every part");
  materialField("all", shared, -1);
}

void EditorUISystem::ModelInspector::drawPart(int part) {
  const std::string name = partName(part);
  const std::string file = resources.materialFilePath(model.materialHandles[part]);
  const std::string source = materialOf(part).getSourceFile();
  std::string title = std::to_string(part) + ": " + (name.empty() ? "part" : name);
  if (!source.empty())
    title += "  [" + std::filesystem::path(source).filename().string() + (file.empty() ? ", own copy" : "") +
             (editor.m_materials.dirty(file) ? "*" : "") + "]";
  if (!model.isPartVisible(part))
    title += " (hidden)";
  // A lone part, or one with a custom shader, starts open
  const bool startsOpen = model.materialHandles.size() == 1 || !materialOf(part).getShaderPath().empty();
  if (!ImGui::TreeNodeEx((title + "###part").c_str(),
                         startsOpen ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None))
    return;

  bool visible = model.isPartVisible(part);
  if (ImGui::Checkbox("Visible", &visible)) {
    engine.editing().beginCheckpoint();
    engine.entity(entity).setVisible(visible, part);
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Draws this part (and its shadow) or not; saved with the scene");
  drawMaterial(part);

  // The values below are read once: an edit may give the part another material
  const Material values = materialOf(part);
  drawShader(part, values);
  drawTextures(part, values);
  drawSurface(part, values);
  ImGui::TreePop();
}

// Which material it is: a file's shared one, this entity's copy of one, or the model file's own
void EditorUISystem::ModelInspector::drawMaterial(int part) {
  const std::string file = resources.materialFilePath(model.materialHandles[part]);
  const std::string source = materialOf(part).getSourceFile();
  ImGui::SeparatorText("Material");
  editor.materialPreviewImage(model.materialHandles[part], editor.ui(64.0f));
  ImGui::SameLine();
  ImGui::BeginGroup();
  materialField("part", source, part);
  ImGui::EndGroup();
  if (!file.empty()) {
    drawMaterialFile(part, file);
  } else if (!source.empty()) {
    ImGui::TextDisabled("This entity's own copy of the file (its changes are saved in the scene)");
    if (ImGui::Button("Use the file again")) {
      engine.editing().beginCheckpoint();
      GameEntity(engine, entity).setMaterial(source, part);
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Shares the file's material again, dropping this entity's changes");
    ImGui::SameLine();
    std::string suggested = std::filesystem::path(source).stem().string();
    if (suggested.size() > 4 && suggested.compare(suggested.size() - 4, 4, ".mat") == 0)
      suggested.erase(suggested.size() - 4);
    saveAsFileButton(part, suggested);
  } else {
    ImGui::TextDisabled("The model file's own material (changes are this entity's, saved in the scene)");
    std::string suggested = partName(part);
    if (suggested.empty() || suggested == "Material") {
      const Name *name = components.tryGet<Name>(entity);
      suggested = name && !name->name.empty() ? name->name : "Material";
    }
    saveAsFileButton(part, suggested);
  }
}

// A part on a file's material: saving or dropping the changes to it, or a copy for this entity alone
void EditorUISystem::ModelInspector::drawMaterialFile(int part, const std::string &file) {
  const bool dirty = editor.m_materials.dirty(file);
  ImGui::TextDisabled("Shared by %d part(s): changes here change them all%s", resources.materialFileUsers(file),
                      dirty ? " (not saved)" : "");
  if (ImGui::Button("Save##material") && resources.saveMaterialFile(model.materialHandles[part], file))
    editor.m_materials.setDirty(file, false);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Writes %s", file.c_str());
  if (dirty) {
    ImGui::SameLine();
    if (ImGui::Button("Revert##material"))
      revertMaterialFile(file);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Reads the file again, dropping the changes not saved");
  }
  ImGui::SameLine();
  if (ImGui::Button("Make unique")) {
    engine.editing().beginCheckpoint();
    resources.ensureOwnMaterial(model.materialHandles[part]);
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Gives this entity a copy of the material, to change it here alone (saved in the scene)");
}

// One undo step: Ctrl+Z brings the changes back
void EditorUISystem::ModelInspector::revertMaterialFile(const std::string &file) {
  AssetHistory::Step step = editor.m_materials.step(resources, file);
  step.dirtyBefore = true;
  if (!resources.reloadMaterialFile(file))
    return;
  step.after = resources.materialFileJson(file);
  step.dirtyAfter = false;
  editor.m_assetHistory.push(std::move(step), engine.editing().undoSequence());
  engine.editing().clearRedo();
  editor.m_materials.setDirty(file, false);
}

// A material dropped on a Material field (or a file typed in it) gives the part, or every part (-1), its file's shared
// material; X, or no text, gives back the model file's own. A scene edit.
void EditorUISystem::ModelInspector::materialField(const char *id, const std::string &current, int part) {
  ImGui::PushID(id);
  std::string typed;
  ImGui::SetNextItemWidth(editor.ui(200.0f));
  const bool entered = pathField("##material", current, typed);
  const std::optional<std::string> dropped = acceptAssetDrop(AssetBrowser::Kind::Material);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("A material file (.mat.json): drop one from the asset browser, or a material inside a model\n"
                      "(open the model there with its arrow), or type a file's path.\n"
                      "Every part using a file shares its material: changing it changes them all.");
  if (!current.empty())
    ImGui::SameLine();
  const bool clear = !current.empty() && ImGui::Button("X");
  if (clear && ImGui::IsItemHovered())
    ImGui::SetTooltip("Back to the model file's own material");
  if (dropped || (entered && typed != current && !typed.empty())) {
    editor.m_materials.assign(engine, entity, part, dropped ? *dropped : typed);
  } else if (clear || (entered && typed != current)) {
    engine.editing().beginCheckpoint();
    GameEntity(engine, entity).setMaterial("", part);
  }
  ImGui::PopID();
}

void EditorUISystem::ModelInspector::saveAsFileButton(int part, const std::string &suggestedName) {
  if (ImGui::Button("Save as material file..."))
    editor.m_materials.askSave(entity, part, suggestedName);
}

// The standard shader, or a custom surface shader file (listed when the list opens) with its own values
void EditorUISystem::ModelInspector::drawShader(int part, const Material &values) {
  ImGui::SeparatorText("Shader");
  const std::string current = values.getShaderPath();
  std::optional<std::string> chosen;
  ImGui::SetNextItemWidth(editor.ui(220.0f));
  if (ImGui::BeginCombo("##shader", current.empty() ? "Standard" : current.c_str())) {
    if (ImGui::IsWindowAppearing())
      editor.m_shaderChoices = AssetBrowser::listFiles(AssetBrowser::Kind::Shader);
    if (ImGui::Selectable("Standard", current.empty()))
      chosen = std::string();
    for (const std::string &path : editor.m_shaderChoices)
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
      editor.openShaderGraph(engine, current);
  }
  if (chosen && *chosen != current)
    editPart(part, [&]() { resources.setShader(entity, part, *chosen); });
  if (!current.empty())
    drawShaderParams(part, current);
}

// The shader's own parameters, found by reading its file
void EditorUISystem::ModelInspector::drawShaderParams(int part, const std::string &shader) {
  const CustomShader *custom = resources.findCustomShader(shader);
  if (!custom || !custom->ok) {
    ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f),
                       "Does not compile (see the log): drawn with the standard shader");
    return;
  }
  for (const ShaderParamDecl &decl : custom->code.params) {
    ImGui::PushID(decl.name.c_str());
    const ShaderValue now = resources.getShaderParam(entity, part, decl.name).value_or(shaderParamDefault(decl));
    if (const std::optional<ShaderValue> edited = editShaderValue(decl, now, editor.ui(180.0f)))
      editPart(part, [&]() { resources.setShaderParam(entity, part, decl.name, *edited); });
    ImGui::PopID();
  }
}

void EditorUISystem::ModelInspector::drawTextures(int part, const Material &values) {
  ImGui::SeparatorText("Textures");
  fillFromFolder(part, values);
  for (TextureSlot slot : kSlots) {
    ImGui::PushID(static_cast<int>(slot));
    drawTexture(part, values, slot);
    ImGui::PopID();
  }
}

// Every slot at once, from a folder's files: the one of a texture the part has, or one picked in a dialog
void EditorUISystem::ModelInspector::fillFromFolder(int part, const Material &values) {
  const std::string dialogId = "fill_folder_" + std::to_string(part);
  if (const std::string folder = takePickedFolder(dialogId); !folder.empty()) {
    const std::vector<TextureSet> sets = scanTextureSetsInFolder(folder);
    if (sets.empty())
      editor.setStatus("No texture set found in that folder", true);
    else if (sets.size() == 1)
      editor.m_materials.applyTextureSet(engine, entity, part, sets[0]);
    else
      editor.m_materials.askTextureSet(entity, part, sets);
  }
  if (ImGui::SmallButton("Fill from folder")) {
    std::string existing;
    for (TextureSlot slot : kSlots)
      if (const gpu::Texture texture = existing.empty() ? textureOf(values, slot) : gpu::Texture()) {
        const std::string path(resources.getTexturePath(texture));
        if (!path.empty())
          existing = PathUtils::normalizeSeparators(EngineConfig::resolveAsset(path));
      }
    const std::optional<TextureSet> set = existing.empty() ? std::nullopt : textureSetOf(existing);
    if (set)
      editor.m_materials.applyTextureSet(engine, entity, part, *set);
    else
      SDL_ShowOpenFolderDialog(fileDialogCallback, new std::string(dialogId), window, nullptr, false);
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip(
        "Fills every texture slot from matching file names in the texture's folder (or a folder you "
        "pick);\na slot the set has no file for is cleared, and files from outside the project are copied in");
}

// A picture of the texture: one dropped from the asset browser (or picked) on it sets it, X clears it
void EditorUISystem::ModelInspector::drawTexture(int part, const Material &values, TextureSlot slot) {
  const gpu::Texture texture = textureOf(values, slot);
  const float side = editor.ui(36.0f);
  if (texture)
    ImGui::Image(texture.id, ImVec2(side, side));
  else
    ImGui::Button("##none", ImVec2(side, side));
  std::optional<std::string> chosen = acceptAssetDrop(AssetBrowser::Kind::Texture);
  if (texture && ImGui::IsItemHovered()) {
    ImGui::BeginTooltip();
    ImGui::Image(texture.id, ImVec2(editor.ui(192.0f), editor.ui(192.0f)));
    ImGui::EndTooltip();
  }
  ImGui::SameLine();
  ImGui::BeginGroup();
  ImGui::TextUnformatted(nameOf(slot));
  const std::string path = assetPathOf(texture);
  ImGui::TextDisabled("%s", !texture       ? "none: drop a texture here"
                            : path.empty() ? "(inside the model file)"
                                           : path.c_str());
  ImGui::EndGroup();
  if (const std::optional<std::string> dropped = acceptAssetDrop(AssetBrowser::Kind::Texture))
    chosen = dropped;
  char picked[512] = "";
  const std::string pickId = "pick_" + std::to_string(part) + "_" + nameOf(slot);
  pickFileButton(pickId.c_str(), picked, sizeof(picked), window);
  if (picked[0])
    chosen = copyTextureIntoAssets(std::string(picked));
  if (texture) {
    ImGui::SameLine();
    if (ImGui::Button("X"))
      editPart(part, [&]() { resources.removeTexture(entity, part, slot); });
    if (slot == TextureSlot::Normal && !resources.getTexturePath(texture).empty())
      flipGreenButton(part, texture);
  }
  if (chosen)
    editPart(part, [&]() { resources.setTexture(entity, part, slot, *chosen); });
}

void EditorUISystem::ModelInspector::flipGreenButton(int part, gpu::Texture normalMap) {
  ImGui::SameLine();
  if (ImGui::Button("Flip green")) {
    const std::string flipped = flippedNormalMap(EngineConfig::resolveAsset(resources.getTexturePath(normalMap)));
    if (!flipped.empty()) {
      editPart(part, [&]() { resources.setTexture(entity, part, TextureSlot::Normal, flipped); });
      editor.setStatus("Flipped normal green channel");
    } else {
      editor.setStatus("Could not flip normal map", true);
    }
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Inverts the green channel (DirectX <-> OpenGL) into <name>_flipped.png");
}

void EditorUISystem::ModelInspector::drawSurface(int part, const Material &values) {
  ImGui::SeparatorText("Surface");
  // A texture's tint, or the color itself without one
  if (textureOf(values, TextureSlot::Diffuse)) {
    glm::vec4 tint = values.getBaseColorFactor();
    if (ImGui::ColorEdit4("Tint", &tint.x))
      editPart(part, [&]() { resources.setTint(entity, part, tint); });
  } else {
    glm::vec3 color = values.getDiffuseColor();
    if (ImGui::ColorEdit3("Color", &color.x))
      editPart(part, [&]() { resources.setSolidColor(entity, part, color); });
  }
  float metallic = values.getMetallic();
  if (ImGui::SliderFloat("Metallic", &metallic, 0.0f, 1.0f))
    editPart(part, [&]() { resources.setMetallic(entity, part, metallic); });
  float roughness = values.getRoughness();
  if (ImGui::SliderFloat("Roughness", &roughness, 0.0f, 1.0f))
    editPart(part, [&]() { resources.setRoughness(entity, part, roughness); });
  glm::vec3 emissionColor = values.getEmissionColor();
  float emissionStrength = values.getEmissionStrength();
  if (ImGui::ColorEdit3("Emission", &emissionColor.x))
    editPart(part, [&]() { resources.setEmission(entity, part, emissionColor, emissionStrength); });
  if (ImGui::DragFloat("Emission strength", &emissionStrength, 0.1f, 0.0f, 50.0f))
    editPart(part, [&]() { resources.setEmission(entity, part, emissionColor, emissionStrength); });
  bool unlit = values.isUnlit();
  if (ImGui::Checkbox("Unlit", &unlit))
    editPart(part, [&]() { resources.setUnlit(entity, part, unlit); });
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Its own color, with no lights, shadows or sky light");
  bool screenReflections = values.screenReflections();
  if (ImGui::Checkbox("Screen reflections", &screenReflections))
    editPart(part, [&]() { resources.setScreenReflections(entity, part, screenReflections); });
  float refraction = values.getRefraction();
  if (ImGui::SliderFloat("Refraction", &refraction, 0.0f, 1.0f))
    editPart(part, [&]() { resources.setRefraction(entity, part, refraction); });
  if (textureOf(values, TextureSlot::Height)) {
    float heightScale = values.getHeightScale();
    if (ImGui::SliderFloat("Height scale", &heightScale, 0.0f, Material::kMaxHeightScale, "%.3f"))
      editPart(part, [&]() { resources.setHeightScale(entity, part, heightScale); });
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("How deep the height map makes the surface look, in texture coordinates (0 turns it off).\n"
                        "Standard shader only: not with a custom shader or an alpha cutout");
  }
}

// One change to a part. On a material file's shared material it goes to the file's material, which every part using the
// file shows: an asset edit (one undo step per drag, "*" until Save). Otherwise it goes to this entity's part, a scene
// edit (a part sharing the model's material gets a copy of its own first).
void EditorUISystem::ModelInspector::editPart(int part, const std::function<void()> &change) {
  const std::string file = resources.materialFilePath(model.materialHandles[part]);
  if (file.empty()) {
    change();
    return;
  }
  closeOtherStep(file);
  if (!editor.m_assetHistory.editing())
    editor.m_assetHistory.beginEdit(editor.m_materials.step(resources, file));
  change();                                                           // onto a copy for this entity...
  resources.setMaterialFileValues(file, model.materialHandles[part]); // ...which the file's material takes
  resources.setMaterial(entity, part, file);                          // and the part shares it again
  editor.m_materials.setDirty(file, true);
}

// A step still open for something else (another file, another kind of asset) is closed, so an edit to `file` does not
// land in it
void EditorUISystem::ModelInspector::closeOtherStep(const std::string &file) {
  AssetHistory &history = editor.m_assetHistory;
  if (!history.editing() || (history.pending().kind == "material" && history.pending().asset == file))
    return;
  if (history.pending().kind != "material") {
    history.cancelEdit();
    return;
  }
  const std::string other = history.pending().asset;
  if (history.commitEdit(resources.materialFileJson(other), editor.m_materials.dirty(other), true,
                         engine.editing().undoSequence()))
    engine.editing().clearRedo();
}

std::string EditorUISystem::ModelInspector::partName(int part) const {
  const auto &submeshes = mesh.getSubmeshes();
  return static_cast<size_t>(part) < submeshes.size() ? submeshes[part].name : std::string();
}

// The texture a material has in a slot, if any
gpu::Texture EditorUISystem::ModelInspector::textureOf(const Material &material, TextureSlot slot) const {
  const gpu::Texture texture = textureIn(material, slot);
  if (!texture || Material::isDefaultTexture(texture))
    return {};
  return resources.getTexturePath(texture).rfind("solid_", 0) == 0 ? gpu::Texture() : texture;
}

// A texture as an asset path ("" when it has no file: embedded in the model)
std::string EditorUISystem::ModelInspector::assetPathOf(gpu::Texture texture) const {
  std::string path = texture ? EngineConfig::relativePath(resources.getTexturePath(texture)) : std::string();
  if (path.rfind(EngineConfig::ASSETS_PREFIX, 0) == 0)
    path.erase(0, EngineConfig::ASSETS_PREFIX.size());
  return path;
}

// The model's file by name, and a button that shows it in the Assets panel, open on its materials
void EditorUISystem::drawModelFile(const std::string &file) {
  if (file.empty())
    return; // made by the engine: a terrain
  std::string asset = EngineConfig::relativePath(file);
  const bool inAssets = asset.rfind(EngineConfig::ASSETS_PREFIX, 0) == 0;
  if (inAssets)
    asset.erase(0, EngineConfig::ASSETS_PREFIX.size());
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(std::filesystem::path(asset).filename().string().c_str());
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("%s", asset.c_str());
  // The buttons go below a name that leaves them no room
  const ImGuiStyle &style = ImGui::GetStyle();
  auto widthOf = [&style](const char *label) {
    return ImGui::CalcTextSize(label).x + 2.0f * style.FramePadding.x + style.ItemSpacing.x;
  };
  const float buttons = widthOf("Remove") + (inAssets ? widthOf("Show in Assets") : 0.0f);
  if (ImGui::GetItemRectSize().x + buttons <= ImGui::GetContentRegionAvail().x)
    ImGui::SameLine();
  if (!inAssets)
    return;
  if (ImGui::SmallButton("Show in Assets##model")) {
    m_assets.setOpen(asset, true);
    revealAsset(asset);
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Finds the file in the Assets panel, open on its materials");
  ImGui::SameLine();
}

// Returns true if the component was removed
bool EditorUISystem::renderModelInspector(Engine &engine, Entity entity, ComponentManager &componentManager,
                                          ResourceSystem &resourceSystem, SDL_Window *window) {
  if (!ImGui::CollapsingHeader("Model", ImGuiTreeNodeFlags_DefaultOpen))
    return false;
  drawModelFile(resourceSystem.getMeshPath(componentManager.get<Model>(entity).meshHandle));
  if (ImGui::SmallButton("Remove##model")) {
    componentManager.removeComponent<Model>(entity);
    return true;
  }
  ImGui::Separator();
  Model &model = componentManager.get<Model>(entity);
  ModelInspector{*this,          engine, entity, componentManager,
                 resourceSystem, window, model,  resourceSystem.getMesh(model.meshHandle)}
      .draw();
  return false;
}
