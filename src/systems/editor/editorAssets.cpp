// The editor's asset panel and what its assets do (drag into the view, double-click, context menu), and the
// Properties section of linked prefab instances. Part of EditorUISystem, kept apart from editorUISystem.cpp.

#include "systems/editorUISystem.h"
#include "systems/editor/sceneFiles.h"
#include "systems/editor/assetImport.h"
#include "systems/inputSystem.h"

#include "components/audioSource.h"
#include "components/camera.h"
#include "components/hidden.h"
#include "components/model.h"
#include "components/name.h"
#include "components/parent.h"
#include "components/prefabInstance.h"
#include "components/script.h"
#include "components/transform.h"
#include "foundation/core/config.h"
#include "foundation/core/engine.h"
#include "foundation/core/logger.h"
#include "rendering/resources/material.h"
#include "rendering/resources/mesh.h"
#include "rendering/resources/modelExtract.h"
#include "rendering/resources/textureSets.h"
#include "systems/materialFile.h"
#include "systems/modelQueries.h"
#include "systems/renderSystem.h"
#include "systems/resourceSystem.h"
#include "systems/sceneSerializer.h"
#include "systems/transformSystem.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <imgui/imgui.h>
#include <limits>

namespace {
const ImVec4 kLinkColor(0.45f, 0.7f, 1.0f, 1.0f);

// "../assets/prefabs/car.json" as the browser knows it, "prefabs/car.json"; empty for a file outside assets/
std::string assetRelative(const std::string &path) {
  const std::string prefix(EngineConfig::ASSETS_PREFIX);
  return path.compare(0, prefix.size(), prefix) == 0 ? path.substr(prefix.size()) : std::string();
}

std::string nameOfAsset(const std::string &asset) { return std::filesystem::path(asset).stem().string(); }

// Where something put down at `inView` (from the Game view's corner) lands: the surface under it, else the ground
// plane, else a few units into the view. `normal` is the surface's, none when it floats where the ray ends.
glm::vec3 landingPoint(Engine &engine, const glm::vec2 &inView, std::optional<glm::vec3> &normal) {
  normal.reset();
  if (const auto hit = engine.pickModel(inView)) {
    normal = hit->normal;
    return hit->point;
  }
  if (const auto ray = engine.screenRay(inView)) {
    if (ray->direction.y < -1e-3f && -ray->origin.y / ray->direction.y < 200.0f) {
      normal = glm::vec3(0.0f, 1.0f, 0.0f); // the ground plane
      return ray->origin + ray->direction * (-ray->origin.y / ray->direction.y);
    }
    return ray->origin + ray->direction * 8.0f;
  }
  return glm::vec3(0.0f);
}
} // namespace

void EditorUISystem::renderAssetPanel(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager) {
  // Docked along the bottom of the view in the default layout; a request to open it brings its tab forward
  if (m_assetsOpenRequest) {
    ImGui::SetNextWindowFocus();
    m_assetsOpenRequest = false;
  }
  const bool open = ImGui::Begin("Assets");
  if (open) {
    const bool focused = (SDL_GetWindowFlags(m_window) & SDL_WINDOW_INPUT_FOCUS) != 0;
    // Material files in view get a preview; one not loaded yet is read when its row shows, one a frame
    auto &resources = systemManager.getSystem<ResourceSystem>();
    bool loadedOne = false;
    m_assets.materialIcon = [&](const std::string &path, float side) {
      std::optional<uint32_t> handle = resources.loadedMaterialFile(path);
      if (!handle && !loadedOne && !resources.materialFileFailed(path)) {
        loadedOne = true;
        handle = resources.loadMaterialFile(path);
      }
      if (handle)
        materialPreviewImage(*handle, side);
      else
        ImGui::Dummy(ImVec2(side, side));
    };
    const AssetBrowser::Event event = m_assets.draw(focused);
    m_assets.materialIcon = nullptr;
    if (event.type != AssetBrowser::Event::Type::None)
      handleAssetEvent(engine, systemManager, componentManager, event);
  }
  ImGui::End();
}

void EditorUISystem::requestSceneLoad(Engine &engine, const std::string &asset) {
  // The path as scene lists write it, relative to the executable
  requestScene(engine, SceneAction::Kind::Open, std::string(EngineConfig::ASSETS_PREFIX) + asset);
}

void EditorUISystem::handleAssetEvent(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager,
                                      const AssetBrowser::Event &event) {
  using Kind = AssetBrowser::Kind;
  if (event.type == AssetBrowser::Event::Type::SelectInstances) {
    const auto roots =
        systemManager.getSystem<SceneSerializer>().instancesOf(EngineConfig::resolveAsset(event.path));
    setSelection(roots);
    m_selectionAnchor = selectedEntity;
    m_scrollToSelection = true;
    if (roots.empty())
      LOG_I("[Editor] No instance of %s in the scene", event.path.c_str());
    return;
  }
  if (event.type == AssetBrowser::Event::Type::CreateMaterial) {
    const std::string created = MaterialFile::createMaterialFile(event.path, "New Material");
    if (!created.empty()) {
      m_assets.refresh();
      m_assets.reveal(created);
      setStatus("Created " + created);
    } else {
      setStatus("Could not create material file", true);
    }
    return;
  }
  if (event.type == AssetBrowser::Event::Type::CreateShaderGraph) {
    const std::string created = createShaderGraphFile(event.path);
    if (!created.empty()) {
      m_assets.refresh();
      m_assets.reveal(created);
      openShaderGraph(engine, created);
      setStatus("Created " + created);
    } else {
      setStatus("Could not create a shader graph file", true);
    }
    return;
  }
  if (event.type == AssetBrowser::Event::Type::Extract) {
    if (event.path.empty() || std::filesystem::path(event.path).is_absolute()) {
      setStatus("Extract only works on models inside the assets folder", true);
      return;
    }
    auto &resources = systemManager.getSystem<ResourceSystem>();
    const ExtractResult res = extractModel(resources, event.path);
    resources.applyModelImport(event.path);
    systemManager.getSystem<RenderSystem>().markBatchesDirty();
    m_assets.refresh();
    setStatus("Extracted " + std::to_string(res.materialsWritten) + " material(s) (" +
                  std::to_string(res.materialsKept) + " kept), " + std::to_string(res.texturesWritten) +
                  " texture(s) (" + std::to_string(res.texturesKept) + " kept)",
              !res.warnings.empty());
    return;
  }
  if (event.type == AssetBrowser::Event::Type::CreateMaterialFromTextureSet) {
    auto &resources = systemManager.getSystem<ResourceSystem>();
    std::string status;
    const std::string created = createMaterialFromTextureSet(resources, event.path, &status);
    if (!created.empty()) {
      m_assets.refresh();
      m_assets.reveal(created);
      setStatus(status);
    } else {
      setStatus(status.empty() ? "Could not create material from texture set" : status, true);
    }
    return;
  }
  if (event.type != AssetBrowser::Event::Type::Open)
    return;
  switch (event.kind) {
  case Kind::Scene:
    requestSceneLoad(engine, event.path);
    break;
  case Kind::Animator:
    openAnimator(event.path, -1);
    break;
  case Kind::Shader:
    if (isShaderGraphPath(event.path))
      openShaderGraph(engine, event.path);
    else
      openInEditor(EngineConfig::resolveAsset(event.path));
    break;
  case Kind::Model:
  case Kind::Prefab: {
    // On the surface in the middle of the view, else in front of the camera, as Add Entity > Prefab does
    glm::vec3 position(0.0f);
    std::optional<glm::vec3> normal;
    if (const Camera *camera = engine.getActiveCamera()) {
      position = camera->position + glm::normalize(camera->front) * 5.0f;
      if (const auto hit = engine.raycastModels(camera->position, glm::normalize(camera->front), 100.0f)) {
        position = hit->point;
        normal = hit->normal;
      }
    }
    placeAsset(engine, systemManager, componentManager, event.path, position, normal);
    break;
  }
  default:
    openInEditor(EngineConfig::resolveAsset(event.path)); // a script opens in the editor, anything else in its program
    break;
  }
}

bool EditorUISystem::assignAssetToEntity(Engine &engine, ComponentManager &componentManager, Entity entity,
                                         const std::string &asset) {
  if (engine.isTesting())
    return false;
  switch (AssetBrowser::classify(asset)) {
  case AssetBrowser::Kind::Script:
    if (Script *script = componentManager.tryGet<Script>(entity))
      script->path = asset; // replaces the script, keeping the entity's own property values
    else
      componentManager.addInPlace<Script>(entity, asset);
    return true;
  case AssetBrowser::Kind::Sound:
    if (AudioSource *source = componentManager.tryGet<AudioSource>(entity))
      source->path = asset;
    else
      componentManager.addInPlace<AudioSource>(entity).path = asset;
    return true;
  case AssetBrowser::Kind::Animator:
    engine.setAnimator(entity, asset); // an animation state machine dropped on a character
    return true;
  case AssetBrowser::Kind::Model: {
    if (!componentManager.has<Transform>(entity))
      componentManager.addInPlace<Transform>(entity);
    auto &rs = engine.getSystemManager().getSystem<ResourceSystem>();
    const uint32_t shader = rs.getMaterial(0).getShaderHandle();
    auto modelData = rs.loadModel(std::string(EngineConfig::ASSETS_PREFIX) + asset, shader);
    if (Model *existing = componentManager.tryGet<Model>(entity)) {
      existing->meshHandle = modelData.meshHandle;
      existing->materialHandles = std::move(modelData.materialHandles);
    } else {
      componentManager.addInPlace<Model>(entity, modelData.meshHandle, std::move(modelData.materialHandles), 1.0f);
    }
    engine.getSystemManager().getSystem<RenderSystem>().markBatchesDirty();
    return true;
  }
  default:
    return false;
  }
}

Entity EditorUISystem::placeAsset(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager,
                                  const std::string &asset, const glm::vec3 &point,
                                  const std::optional<glm::vec3> &surfaceNormal) {
  if (engine.isTesting())
    return -1;
  auto &resourceSystem = systemManager.getSystem<ResourceSystem>();
  // One undo step: the click that began the drag opened it already, or it opens here
  engine.beginCheckpoint();
  Entity placed = -1;
  if (AssetBrowser::classify(asset) == AssetBrowser::Kind::Prefab) {
    placed = engine.instantiate(asset, point);
  } else {
    const uint32_t shader = resourceSystem.getMaterial(0).getShaderHandle();
    placed = engine.entities().create(nameOfAsset(asset)).withModel(asset, point, glm::vec3(0.0f), glm::vec3(1.0f), shader).build();
  }
  // Resting on the surface as Align to surface leaves what it drags: along its normal, leaning with it if asked
  if (placed != -1 && surfaceNormal)
    restOnSurface(engine, placed, point, *surfaceNormal);
  if (placed != -1) {
    selectOnly(placed);
    m_scrollToSelection = true;
  }
  return placed;
}

bool EditorUISystem::applyMaterialDrop(Engine &engine, Entity entity, int submesh, const std::string &path,
                                       bool allParts) {
  if (entity == -1 || !engine.has<Model>(entity))
    return false;
  const int part = allParts ? -1 : submesh;
  if (!allParts && part < 0)
    return false;
  engine.beginCheckpoint();
  return GameEntity(engine, entity).setMaterial(path, part);
}

void EditorUISystem::handleAssetDrop(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager) {
  using Kind = AssetBrowser::Kind;
  const ImGuiPayload *payload = ImGui::GetDragDropPayload();
  if (!payload || !payload->IsDataType(AssetBrowser::kPayload) || !payload->Data || !ImGui::IsMousePosValid())
    return;
  if (!m_gameHovered && ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow))
    return; // over a panel: its own drop targets take it (the Game panel is the view: the drop lands there)
  const ImGuiIO &io = ImGui::GetIO();
  const std::string asset = static_cast<const char *>(payload->Data);
  const Kind kind = AssetBrowser::classify(asset);
  const bool released = ImGui::IsMouseReleased(ImGuiMouseButton_Left);
  const glm::vec2 mouse(io.MousePos.x, io.MousePos.y); // where to draw
  const glm::vec2 inView = viewMouse();                 // what to pick: from the view's corner
  ImDrawList *drawList = ImGui::GetForegroundDrawList();

  if (kind == Kind::Model || kind == Kind::Prefab) {
    // The surface under the cursor; off any, the ground plane, or a few units into the view
    std::optional<glm::vec3> normal;
    const glm::vec3 point = landingPoint(engine, inView, normal);
    const ImU32 color = normal ? IM_COL32(110, 230, 120, 230) : IM_COL32(255, 200, 60, 230);
    drawList->AddCircle(ImVec2(mouse.x, mouse.y), 9.0f, color, 0, 2.0f);
    drawList->AddCircleFilled(ImVec2(mouse.x, mouse.y), 2.5f, color);
    if (released)
      placeAsset(engine, systemManager, componentManager, asset, point, normal);
  } else if (kind == Kind::Script || kind == Kind::Sound) {
    // The entity under the cursor, outlined
    const auto hit = engine.pickModel(inView);
    if (hit) {
      drawBox(systemManager, componentManager, hit->entity, IM_COL32(90, 200, 255, 240), 2.0f);
      if (released) {
        engine.beginCheckpoint();
        if (assignAssetToEntity(engine, componentManager, hit->entity, asset))
          selectOnly(hit->entity);
      }
    }
  } else if (kind == Kind::Material) {
    const auto hit = engine.pickModel(inView);
    const bool onModel = hit && componentManager.has<Model>(hit->entity);
    if (onModel) {
      drawBox(systemManager, componentManager, hit->entity, IM_COL32(255, 140, 140, 240), 2.0f);
      if (released) {
        if (!engine.isTesting() && applyMaterialDrop(engine, hit->entity, hit->submesh, asset, io.KeyShift))
          selectOnly(hit->entity);
      } else {
        setStatus("Drop on a part to give it this material (Shift: every part)");
      }
    } else if (released) {
      setStatus("Drop it on a model");
    }
  } else if (kind == Kind::Scene && released) {
    requestSceneLoad(engine, asset);
  }
}

void EditorUISystem::renderPrefabLink(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager) {
  auto &serializer = systemManager.getSystem<SceneSerializer>();
  const Entity root = serializer.instanceRoot(selectedEntity);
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
  if (root != selectedEntity) {
    const Name *name = componentManager.tryGet<Name>(root);
    ImGui::TextDisabled("Part of %s", name && !name->name.empty() ? name->name.c_str() : "its instance");
    ImGui::SameLine();
    if (ImGui::SmallButton("Select root"))
      selectOnly(root);
  }
  // A nested instance (a door inside a house): its own file, and the prefab that holds it
  const Entity outer = serializer.enclosingInstance(root);
  const PrefabInstance *outerInstance = outer != -1 ? componentManager.tryGet<PrefabInstance>(outer) : nullptr;
  const auto stemOf = [](const std::string &path) { return std::filesystem::path(path).filename().string(); };
  if (outerInstance) {
    const Name *outerName = componentManager.tryGet<Name>(outer);
    ImGui::TextDisabled("Nested in %s (%s)", outerName && !outerName->name.empty() ? outerName->name.c_str() : "an instance",
                        stemOf(outerInstance->path).c_str());
    ImGui::SameLine();
    if (ImGui::SmallButton("Select outer"))
      selectOnly(outer);
  }
  if (!serializer.prefabFileExists(root))
    ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1.0f), "The prefab file is missing; the entities keep what was saved");

  // What the instance changed from the file; found twice a second, not every frame
  const double now = ImGui::GetTime();
  if (m_overrideRoot != root || now - m_overrideTime > 0.5) {
    m_overrideList = serializer.instanceOverrides(root);
    m_overrideRoot = root;
    m_overrideTime = now;
  }
  if (m_overrideList.empty()) {
    ImGui::TextDisabled("Matches the prefab");
  } else {
    ImGui::Text("%zu override(s)", m_overrideList.size());
    if (ImGui::IsItemHovered()) {
      ImGui::BeginTooltip();
      for (size_t i = 0; i < m_overrideList.size() && i < 20; ++i)
        ImGui::TextUnformatted(m_overrideList[i].c_str());
      if (m_overrideList.size() > 20)
        ImGui::TextDisabled("... and %zu more", m_overrideList.size() - 20);
      ImGui::EndTooltip();
    }
  }

  // Each is one edit (a click on the panel opened the undo step); Apply's step also holds the prefab file (see Engine::beginCheckpoint)
  const std::string applyLabel = outerInstance ? "Apply to " + stemOf(instance->path) : std::string("Apply");
  if (ImGui::SmallButton(applyLabel.c_str())) {
    serializer.applyInstance(root);
    m_overrideTime = -1000.0;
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
      m_overrideTime = -1000.0;
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Writes the outer instance into its prefab file; what differs here from %s becomes the outer\n"
                        "prefab's own override of it, and %s itself is not touched",
                        stemOf(instance->path).c_str(), stemOf(instance->path).c_str());
  }
  ImGui::SameLine();
  ImGui::BeginDisabled(m_overrideList.empty());
  if (ImGui::SmallButton("Revert")) {
    serializer.revertInstance(root);
    m_overrideTime = -1000.0;
  }
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip(outerInstance ? "Drops what this nested instance changed from what the outer prefab makes of it\n"
                                        "(its place stays)"
                                    : "Drops what this instance changed from the prefab (its place stays)");
  ImGui::SameLine();
  if (ImGui::SmallButton("Unpack")) {
    serializer.unpackInstance(root);
    m_overrideTime = -1000.0;
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip(outerInstance ? "Breaks this link: plain entities from now on; the outer instance counts them as removed"
                                    : "Breaks the link: plain entities from now on (instances nested inside stay linked)");
  ImGui::SameLine();
  ImGui::BeginDisabled(assetPath.empty());
  if (ImGui::SmallButton("Select prefab file")) {
    m_assets.reveal(assetPath);
    m_assetsOpenRequest = true;
  }
  ImGui::EndDisabled();
  (void)engine;
}

bool EditorUISystem::savePrefabAs(Engine &engine, Entity entity, const std::string &file) {
  auto &serializer = engine.getSceneSerializer();
  const std::string path = EngineConfig::resolvePath(std::string(kPrefabFolder) + file);
  std::error_code error;
  std::filesystem::create_directories(std::filesystem::path(path).parent_path(), error);
  const Entity owner = serializer.instanceRoot(entity);
  bool saved;
  if (owner != -1 && (owner != entity || serializer.enclosingInstance(entity) != -1))
    saved = serializer.savePrefab(entity, path); // a part of another instance: written, not linked
  else
    saved = serializer.applyInstance(entity, path); // written, and this entity becomes an instance of it
  if (saved)
    m_assets.refresh();
  return saved;
}

void EditorUISystem::openSavePrefab(Engine &engine, Entity entity) {
  SavePrefabDialog &dialog = m_savePrefabDialog;
  dialog = SavePrefabDialog();
  dialog.request = true;
  dialog.entity = entity;
  dialog.testing = engine.isTesting();
  const Name *name = engine.getComponentManager().tryGet<Name>(entity);
  std::string suggested = name && !name->name.empty() ? name->name : "Prefab";
  std::replace(suggested.begin(), suggested.end(), ' ', '_');
  std::snprintf(dialog.name, sizeof(dialog.name), "%s", suggested.c_str());
}

void EditorUISystem::renderSavePrefabDialog(Engine &engine) {
  constexpr const char *kTitle = "Save as Prefab";
  constexpr const char *kFolder = kPrefabFolder;
  SavePrefabDialog &dialog = m_savePrefabDialog;
  if (dialog.request) {
    dialog.request = false;
    ImGui::OpenPopup(kTitle);
  }
  if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    return;
  // Gone meanwhile (undone), or the game started or stopped, which changes what the id names
  if (!engine.getEntityManager().isAlive(dialog.entity) || engine.isTesting() != dialog.testing) {
    dialog = SavePrefabDialog();
    ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    return;
  }

  auto save = [&](const std::string &file) {
    if (!savePrefabAs(engine, dialog.entity, file)) {
      dialog.error = "Could not write " + file;
      return;
    }
    setStatus("Saved prefabs/" + file, false);
    dialog = SavePrefabDialog();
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
    dialog = SavePrefabDialog();
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

void EditorUISystem::handleDroppedFiles(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager) {
  using Kind = AssetBrowser::Kind;
  const std::vector<InputSystem::DroppedFile> dropped = systemManager.getSystem<InputSystem>().takeDroppedFiles();
  if (dropped.empty())
    return;
  std::vector<std::string> paths;
  for (const InputSystem::DroppedFile &file : dropped)
    paths.push_back(file.path);
  const std::string folder = m_assets.currentFolder();
  const AssetImport result = importIntoAssets(paths, AssetBrowser::rootPath(), folder);
  for (const std::string &warning : result.warnings)
    LOG_W("[Editor] %s", warning.c_str());

  // Shown in the Assets panel, which comes to the front
  m_assets.refresh();
  std::string first;
  int brought = 0;
  for (const std::string &path : result.imported)
    if (!path.empty()) {
      ++brought;
      if (first.empty())
        first = path;
    }
  if (!first.empty())
    m_assets.reveal(first);
  m_assetsOpenRequest = true;
  const std::string where = folder.empty() ? std::string("assets/") : "assets/" + folder + "/";
  if (brought == 0)
    setStatus("Nothing could be brought in (see the log)", true);
  else
    setStatus("Brought " + std::to_string(brought) + (brought == 1 ? " item" : " items") + " into " + where + " (" +
                  std::to_string(result.filesCopied) + " files copied)" +
                  (result.warnings.empty() ? "" : "; " + std::to_string(result.warnings.size()) + " warnings in the log"),
              !result.warnings.empty());

  // A model or prefab let go over the Game view goes into the scene there, as one dragged from the Assets panel does
  for (size_t i = 0; i < dropped.size() && i < result.imported.size(); ++i) {
    const std::string &asset = result.imported[i];
    const Kind kind = asset.empty() ? Kind::Other : AssetBrowser::classify(asset);
    const glm::vec2 inView = dropped[i].at - glm::vec2(m_viewRect.x, m_viewRect.y);
    // As a drag from the Assets panel: placeAsset itself refuses while the editor's Play runs
    const bool overView = inView.x >= 0.0f && inView.y >= 0.0f && inView.x < m_viewRect.z &&
                          inView.y < m_viewRect.w;
    if (!overView || (kind != Kind::Model && kind != Kind::Prefab))
      continue;
    std::optional<glm::vec3> normal;
    const glm::vec3 point = landingPoint(engine, inView, normal);
    placeAsset(engine, systemManager, componentManager, asset, point, normal);
  }
}
