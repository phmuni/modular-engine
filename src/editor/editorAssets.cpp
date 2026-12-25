// The editor's asset panel and what its assets do (drag into the view, double-click, context menu)
// and the files dropped on the window. Part of EditorUISystem, kept apart from editorUISystem.cpp.

#include "editor/assetImport.h"
#include "editor/editorUISystem.h"
#include "systems/app/inputSystem.h"

#include "components/audioSource.h"
#include "components/camera.h"
#include "components/hidden.h"
#include "components/model.h"
#include "components/name.h"
#include "components/parent.h"
#include "components/script.h"
#include "components/transform.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "foundation/logger.h"
#include "rendering/resources/material.h"
#include "rendering/resources/mesh.h"
#include "systems/app/cameraSystem.h"
#include "systems/physics/modelQueries.h"
#include "systems/render/materialFile.h"
#include "systems/render/modelExtract.h"
#include "systems/render/resourceSystem.h"
#include "systems/render/textureSets.h"
#include "systems/scene/sceneSerializer.h"
#include "systems/scene/transformSystem.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <imgui/imgui.h>
#include <limits>
#include <unordered_map>

namespace {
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

void EditorUISystem::renderAssetPanel(Engine &engine, SystemManager &systemManager) {
  // Docked along the bottom of the view in the default layout; a request to open it brings its tab forward
  if (m_assetsOpenRequest) {
    ImGui::SetNextWindowFocus();
    m_assetsOpenRequest = false;
  }
  const bool open = ImGui::Begin("Assets");
  if (open) {
    const bool focused = (SDL_GetWindowFlags(m_window) & SDL_WINDOW_INPUT_FOCUS) != 0;
    // Materials in view get a preview; a file not loaded yet is read when its row shows, one a frame
    auto &resources = systemManager.getSystem<ResourceSystem>();
    bool loadedOne = false;
    std::unordered_map<std::string, std::vector<SourceMaterial>> inModels; // this frame's, by model
    m_assets.materialIcon = [&](const std::string &path, float side) {
      std::optional<uint32_t> handle;
      if (const auto source = AssetBrowser::modelMaterialOf(path)) {
        const auto [model, isNew] = inModels.try_emplace(source->model);
        if (isNew)
          model->second = sourceMaterials(resources, source->model);
        for (const SourceMaterial &material : model->second)
          if (material.index == source->index)
            handle = material.handle;
      } else {
        handle = resources.loadedMaterialFile(path);
        if (!handle && !loadedOne && !resources.materialFileFailed(path)) {
          loadedOne = true;
          handle = resources.loadMaterialFile(path);
        }
      }
      if (handle)
        materialPreviewImage(*handle, side);
      else
        ImGui::Dummy(ImVec2(side, side));
    };
    // A model opened there is read in the background first
    m_assets.modelMaterials = [&](const std::string &model) -> std::optional<std::vector<AssetBrowser::MaterialName>> {
      const std::string path = EngineConfig::resolveAsset(model);
      resources.preloadModel(path);
      if (resources.isModelPending(path))
        return std::nullopt;
      std::vector<AssetBrowser::MaterialName> names;
      for (const SourceMaterial &material : sourceMaterials(resources, model))
        names.push_back({material.index, material.name});
      return names;
    };
    const AssetBrowser::Event event = m_assets.draw(focused);
    m_assets.materialIcon = nullptr;
    m_assets.modelMaterials = nullptr;
    if (event.type != AssetBrowser::Event::Type::None)
      handleAssetEvent(engine, systemManager, event);
  }
  ImGui::End();
}

void EditorUISystem::requestSceneLoad(Engine &engine, const std::string &asset) {
  // The path as scene lists write it, relative to the executable
  requestScene(engine, SceneAction::Kind::Open, std::string(EngineConfig::ASSETS_PREFIX) + asset);
}

void EditorUISystem::handleAssetEvent(Engine &engine, SystemManager &systemManager, const AssetBrowser::Event &event) {
  using Kind = AssetBrowser::Kind;
  if (event.type == AssetBrowser::Event::Type::SelectInstances) {
    const auto roots = systemManager.getSystem<SceneSerializer>().instancesOf(EngineConfig::resolveAsset(event.path));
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
  if (event.type == AssetBrowser::Event::Type::CreateUi) {
    const std::string created = UiWindow::createFile(event.path);
    if (created.empty()) {
      setStatus("Could not create a UI file", true);
      return;
    }
    m_assets.refresh();
    m_assets.reveal(created);
    openUi(created);
    setStatus("Created " + created);
    return;
  }
  if (event.type == AssetBrowser::Event::Type::CreateBehavior) {
    const std::string created = BehaviorWindow::createFile(event.path);
    if (created.empty()) {
      setStatus("Could not create a behavior tree", true);
      return;
    }
    m_assets.refresh();
    m_assets.reveal(created);
    openBehavior(engine, created);
    setStatus("Created " + created);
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
    if (const auto source = AssetBrowser::modelMaterialOf(event.path)) {
      const std::string file = extractMaterial(resources, source->model, source->index);
      m_assets.refresh();
      if (!file.empty())
        m_assets.reveal(file);
      setStatus(file.empty() ? "Could not extract it (see the log)" : "Extracted " + file, file.empty());
      return;
    }
    const ExtractResult res = extractModel(resources, event.path);
    resources.applyModelImport(event.path);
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
  case Kind::Behavior:
    openBehavior(engine, event.path);
    break;
  case Kind::Shader:
    if (isShaderGraphPath(event.path))
      openShaderGraph(engine, event.path);
    else
      openInEditor(EngineConfig::resolveAsset(event.path));
    break;
  case Kind::UI:
    if (std::filesystem::u8path(event.path).extension() == ".rml")
      openUi(event.path);
    else
      openInEditor(EngineConfig::resolveAsset(event.path));
    break;
  case Kind::Model:
  case Kind::Prefab: {
    // On the surface in the middle of the view, else in front of the camera, as Add Entity > Prefab does
    glm::vec3 position(0.0f);
    std::optional<glm::vec3> normal;
    if (const Camera *camera = engine.getSystemManager().getSystem<CameraSystem>().viewCamera()) {
      position = camera->position + glm::normalize(camera->front) * 5.0f;
      if (const auto hit = engine.physics().raycastModels(camera->position, glm::normalize(camera->front), 100.0f)) {
        position = hit->point;
        normal = hit->normal;
      }
    }
    placeAsset(engine, event.path, position, normal);
    break;
  }
  default:
    openInEditor(EngineConfig::resolveAsset(event.path)); // a script opens in the editor, anything else in its program
    break;
  }
}

bool EditorUISystem::assignAssetToEntity(Engine &engine, ComponentManager &componentManager, Entity entity,
                                         const std::string &asset) {
  if (engine.editing().isTesting())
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
    engine.entity(entity).setAnimator(asset); // an animation state machine dropped on a character
    return true;
  case AssetBrowser::Kind::Behavior:
    engine.entity(entity).setBehavior(asset);
    return true;
  case AssetBrowser::Kind::Model: {
    if (!componentManager.has<Transform>(entity))
      componentManager.addInPlace<Transform>(entity);
    auto &rs = engine.getSystemManager().getSystem<ResourceSystem>();
    auto modelData = rs.loadModel(std::string(EngineConfig::ASSETS_PREFIX) + asset);
    if (Model *existing = componentManager.tryGet<Model>(entity)) {
      existing->meshHandle = modelData.meshHandle;
      existing->materialHandles = std::move(modelData.materialHandles);
    } else {
      componentManager.addInPlace<Model>(entity, modelData.meshHandle, std::move(modelData.materialHandles), 1.0f);
    }
    return true;
  }
  default:
    return false;
  }
}

Entity EditorUISystem::placeAsset(Engine &engine, const std::string &asset, const glm::vec3 &point,
                                  const std::optional<glm::vec3> &surfaceNormal) {
  if (engine.editing().isTesting())
    return -1;
  // One undo step: the click that began the drag opened it already, or it opens here
  engine.editing().beginCheckpoint();
  Entity placed = -1;
  if (AssetBrowser::classify(asset) == AssetBrowser::Kind::Prefab) {
    placed = engine.spawn(asset, point).id();
  } else {
    placed = engine.entities().create(nameOfAsset(asset)).withModel(asset, point).build();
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
  const glm::vec2 inView = viewMouse();                // what to pick: from the view's corner
  ImDrawList *drawList = ImGui::GetForegroundDrawList();

  if (kind == Kind::Model || kind == Kind::Prefab) {
    // The surface under the cursor; off any, the ground plane, or a few units into the view
    std::optional<glm::vec3> normal;
    const glm::vec3 point = landingPoint(engine, inView, normal);
    const ImU32 color = normal ? IM_COL32(110, 230, 120, 230) : IM_COL32(255, 200, 60, 230);
    drawList->AddCircle(ImVec2(mouse.x, mouse.y), 9.0f, color, 0, 2.0f);
    drawList->AddCircleFilled(ImVec2(mouse.x, mouse.y), 2.5f, color);
    if (released)
      placeAsset(engine, asset, point, normal);
  } else if (kind == Kind::Script || kind == Kind::Sound) {
    // The entity under the cursor, outlined
    const auto hit = engine.pickModel(inView);
    if (hit) {
      drawBox(systemManager, componentManager, hit->entity, IM_COL32(90, 200, 255, 240), 2.0f);
      if (released) {
        engine.editing().beginCheckpoint();
        if (assignAssetToEntity(engine, componentManager, hit->entity, asset))
          selectOnly(hit->entity);
      }
    }
  } else if (kind == Kind::Material) {
    const auto hit = engine.pickModel(inView);
    const bool onModel = hit && hit->submesh >= 0 && componentManager.has<Model>(hit->entity);
    if (onModel) {
      drawBox(systemManager, componentManager, hit->entity, IM_COL32(255, 140, 140, 240), 2.0f);
      if (released) {
        if (!engine.editing().isTesting() &&
            m_materials.assign(engine, hit->entity, io.KeyShift ? -1 : hit->submesh, asset))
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

void EditorUISystem::handleDroppedFiles(Engine &engine, SystemManager &systemManager) {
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
    setStatus(
        "Brought " + std::to_string(brought) + (brought == 1 ? " item" : " items") + " into " + where + " (" +
            std::to_string(result.filesCopied) + " files copied)" +
            (result.warnings.empty() ? "" : "; " + std::to_string(result.warnings.size()) + " warnings in the log"),
        !result.warnings.empty());

  // A model or prefab let go over the Game view goes into the scene there, as one dragged from the Assets panel does
  for (size_t i = 0; i < dropped.size() && i < result.imported.size(); ++i) {
    const std::string &asset = result.imported[i];
    const Kind kind = asset.empty() ? Kind::Other : AssetBrowser::classify(asset);
    const glm::vec2 inView = dropped[i].at - glm::vec2(m_viewRect.x, m_viewRect.y);
    // As a drag from the Assets panel: placeAsset itself refuses while the editor's Play runs
    const bool overView = inView.x >= 0.0f && inView.y >= 0.0f && inView.x < m_viewRect.z && inView.y < m_viewRect.w;
    if (!overView || (kind != Kind::Model && kind != Kind::Prefab))
      continue;
    std::optional<glm::vec3> normal;
    const glm::vec3 point = landingPoint(engine, inView, normal);
    placeAsset(engine, asset, point, normal);
  }
}
