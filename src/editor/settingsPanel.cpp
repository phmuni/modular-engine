// The Settings panel: graphics, the editor's own options, the layers and what the overlays show.

#include "editor/editorUISystem.h"

#include "components/camera.h"
#include "components/cameraRig.h"
#include "components/collision.h"
#include "components/hitbox.h"
#include "components/light.h"
#include "components/model.h"
#include "components/skybox.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "foundation/ecs/componentManager.h"
#include "foundation/logger.h"
#include "rendering/renderer.h"
#include "rendering/resources/textureUploader.h"
#include "systems/app/cameraSystem.h"
#include "systems/app/stateSystem.h"
#include "systems/app/timeSystem.h"
#include "systems/app/windowSystem.h"
#include "systems/audio/audioSystem.h"
#include "systems/render/renderSystem.h"
#include "systems/render/resourceSystem.h"

#include <cmath>
#include <cstring>
#include <filesystem>
#include <glm/glm.hpp>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h> // MarkIniSettingsDirty
#include <string>

namespace {
// Name of the key bound to a toggle in the default keybinds, or nullptr
const char *toggleKeyName(Toggle toggle) {
  for (const auto &[scancode, bound] : EngineConfig::DEFAULT_TOGGLE_KEYBINDS)
    if (bound == toggle)
      return SDL_GetScancodeName(scancode);
  return nullptr;
}
} // namespace

void EditorUISystem::renderSettingsPanel(Engine &engine, EntityManager &entityManager, SystemManager &systemManager,
                                         ComponentManager &componentManager) {
  auto &state = systemManager.getSystem<StateSystem>();
  auto &timeSystem = systemManager.getSystem<TimeSystem>();
  auto &renderSystem = systemManager.getSystem<RenderSystem>();
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();

  // Docked under the Scene Explorer in the default layout
  if (!ImGui::Begin("Settings")) {
    ImGui::End();
    return;
  }
  // Leave room for slider labels
  ImGui::PushItemWidth(-ImGui::GetFontSize() * 6.0f);

  auto toggleCheckbox = [&](const char *label, Toggle toggle, const char *tooltip = nullptr) {
    bool value = state.isToggled(toggle);
    if (ImGui::Checkbox(label, &value))
      state.setToggle(toggle, value);
    if (tooltip && ImGui::IsItemHovered())
      ImGui::SetTooltip("%s", tooltip);
    if (const char *key = toggleKeyName(toggle)) {
      ImGui::SameLine();
      ImGui::TextDisabled("[%s]", key);
    }
  };

  if (ImGui::CollapsingHeader("Performance")) {
    using Count = FrameStats::Count;
    const FrameStats::Shown &frames = m_frameStats.shown();
    const FrameStats::Counts &counts = frames.counts;
    ImGui::Text("%.0f FPS  |  %.2f ms frame", frames.fps, frames.frameMs);
    ImGui::Text("Work before swap: %.2f ms", frames.workMs);
    ImGui::Text("Draw calls: %.0f", counts[Count::DrawCalls]);
    ImGui::Text("Meshes drawn: %.0f  (culled: %.0f, occluded: %.0f)", counts[Count::MeshesDrawn], counts[Count::Culled],
                counts[Count::Occluded]);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Includes the shadow pass; culled meshes were outside the camera, occluded ones behind others");
    ImGui::Text("Triangles: %.0f  (shadow passes: %.0f)", counts[Count::Triangles], counts[Count::ShadowTriangles]);
    if (int pointShadows = renderSystem.getPointShadowCount())
      ImGui::Text("Point shadows: %d  (rendered again per frame: %.1f)", pointShadows,
                  counts[Count::PointShadowUpdates]);
    if (renderSystem.occlusionStats().active)
      ImGui::Text("Occlusion: %.0f occluders (%.0f triangles, %.0f%% of the view), %.0f tested, %.0f hidden (%.2f ms)",
                  counts[Count::Occluders], counts[Count::OccluderTriangles], counts[Count::OccluderCoverage] * 100.0,
                  counts[Count::OcclusionTested], counts[Count::Occluded], counts[Count::OcclusionMs]);
    else
      ImGui::TextDisabled("Occlusion: off");
    ImGui::Text("Lights: %.0f point/spot, %.0f directional (cluster build %.2f ms)", counts[Count::Lights],
                counts[Count::DirectionalLights], counts[Count::LightBuildMs]);
    ImGui::Text("Particles: %.0f", counts[Count::Particles]);
    ImGui::Text("Entities: %zu", entityManager.count());
    auto &resourceSystem = systemManager.getSystem<ResourceSystem>();
    ImGui::Text("Materials: %zu  |  Cached textures: %zu", resourceSystem.getMaterialCount(),
                resourceSystem.getTextureCount());
    if (size_t streaming = TextureUploader::pendingCount())
      ImGui::Text("Textures still uploading: %zu", streaming);
    toggleCheckbox("Performance overlay", Toggle::ShowStats);
    toggleCheckbox("Profiler panel", Toggle::ShowProfiler,
                   "CPU time per engine stage and GPU time per render pass (it records while it is open)");
    toggleCheckbox("VSync", Toggle::VSync, "Off shows how fast the engine can actually run");
  }

  // What the scene looks like and what it costs: resolution, antialiasing, detail and lighting
  if (ImGui::CollapsingHeader("Rendering")) {
    // The 3D scene only: these panels stay at the screen's own resolution
    int renderPercent = static_cast<int>(std::lround(engine.graphics().renderScale() * 100.0f));
    if (ImGui::SliderInt("Render scale", &renderPercent, static_cast<int>(Renderer::kMinRenderScale * 100.0f),
                         static_cast<int>(Renderer::kMaxRenderScale * 100.0f), "%d%%"))
      engine.graphics().setRenderScale(static_cast<float>(renderPercent) / 100.0f);
    if (ImGui::IsItemHovered()) {
      const glm::ivec2 scene = engine.graphics().renderResolution();
      ImGui::SetTooltip("Resolution the scene is drawn at, as a share of the screen's pixels (now %d x %d): below "
                        "100%% is faster, above sharper. The panels are not affected.",
                        scene.x, scene.y);
    }
    DynamicResolutionSettings dynamic = engine.graphics().dynamicResolution();
    bool dynamicChanged = ImGui::Checkbox("Dynamic resolution", &dynamic.enabled);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip(
          "Draws the scene below Render scale while the GPU cannot keep up with the target, and goes back "
          "up when it can");
    if (dynamic.enabled) {
      dynamicChanged |= ImGui::SliderFloat("Target FPS", &dynamic.targetFps, 20.0f, 240.0f, "%.0f");
      int lowest = static_cast<int>(std::lround(dynamic.minScale * 100.0f));
      if (ImGui::SliderInt("Lowest scale", &lowest, 50, 100, "%d%%")) {
        dynamic.minScale = static_cast<float>(lowest) / 100.0f;
        dynamicChanged = true;
      }
      ImGui::TextDisabled("Drawn at %.0f%% now", engine.graphics().currentRenderScale() * 100.0f);
    }
    if (dynamicChanged)
      engine.graphics().setDynamicResolution(dynamic);
    // Antialiasing and upscaling (graphicsSettings.h)
    {
      static const char *const kMsaaNames[] = {"Off", "2x", "4x", "8x"};
      const int samples = engine.graphics().msaa();
      int msaaIndex = samples >= 8 ? 3 : samples >= 4 ? 2 : samples >= 2 ? 1 : 0;
      if (ImGui::Combo("MSAA", &msaaIndex, kMsaaNames, 4))
        engine.graphics().setMsaa(msaaIndex == 0 ? 0 : 1 << msaaIndex);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip(
            "Multisampling of the 3D scene (a GPU without that count gives the next one it has). Also smooths the edges of "
            "cut-out materials.");
      bool fxaa = engine.graphics().fxaa();
      if (ImGui::Checkbox("FXAA", &fxaa))
        engine.graphics().setFxaa(fxaa);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Post filter on the tone mapped image; softens remaining jagged edges");
      bool taa = engine.graphics().taa();
      if (ImGui::Checkbox("TAA", &taa))
        engine.graphics().setTaa(taa);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Temporal antialiasing: smooths over several frames, so it also calms what shimmers, at the "
                          "cost of a little sharpness. Works with or without MSAA.");
      ImGui::BeginDisabled(!taa);
      float taaSharpness = engine.graphics().taaSharpness();
      if (ImGui::SliderFloat("TAA sharpness", &taaSharpness, 0.0f, 1.0f, "%.2f"))
        engine.graphics().setTaaSharpness(taaSharpness);
      ImGui::EndDisabled();
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("How much what TAA softens is sharpened back. Also sharpens what TAAU upscales.");
      // With TAA on, TAAU does the upscaling and FSR is skipped (see PostProcess), so its controls do nothing
      ImGui::BeginDisabled(taa);
      bool fsr = engine.graphics().fsr();
      if (ImGui::Checkbox("FSR 1.0", &fsr))
        engine.graphics().setFsr(fsr);
      ImGui::EndDisabled();
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip(
            taa ? "Not used while TAA is on: TAAU upscales the scene instead"
                : "AMD FidelityFX Super Resolution 1.0: upscales the scene when Render scale is below 100%%");
      ImGui::BeginDisabled(taa || !fsr);
      float sharpness = engine.graphics().fsrSharpness();
      if (ImGui::SliderFloat("FSR 1.0 sharpness", &sharpness, kMinFsrSharpness, kMaxFsrSharpness, "%.2f stops"))
        engine.graphics().setFsrSharpness(sharpness);
      ImGui::EndDisabled();
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("RCAS sharpening: 0 is the sharpest, each stop halves it (AMD's default is 0.2)");
    }
    // Levels of detail (Model > Level of detail): how soon far models take their simplified versions
    float lodBias = engine.graphics().lodBias();
    if (ImGui::SliderFloat("LOD bias", &lodBias, 0.0f, 4.0f, lodBias <= 0.0f ? "off" : "%.2f"))
      engine.graphics().setLodBias(lodBias);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Models far enough that a simplified version differs by under a pixel times this are drawn "
                        "with it. 1 is about a pixel; higher takes coarser versions sooner, 0 turns them off.");
    bool impostors = engine.graphics().impostors();
    if (ImGui::Checkbox("Impostors", &impostors))
      engine.graphics().setImpostors(impostors);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Detailed models far away are drawn as flat pictures of themselves. See Model > Impostor.\n"
                        "%d drawn this way now, %d kinds of model with pictures.",
                        renderSystem.impostorCount(), renderSystem.impostorAtlases());
    bool occlusion = engine.graphics().occlusionCulling();
    if (ImGui::Checkbox("Occlusion culling", &occlusion))
      engine.graphics().setOcclusionCulling(occlusion);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Models fully hidden behind large opaque ones (walls, floors) are not drawn. The picture is "
                        "the same; shadows are not affected. See Model > Occluder / Occludable.");
    toggleCheckbox("Shadows", Toggle::Shadows);
    toggleCheckbox("Gamma-correct lighting", Toggle::GammaCorrect, "Lights in linear space; off is the old look");
    toggleCheckbox("Bloom", Toggle::Bloom, "Glow around light brighter than white (emission, highlights)");
    // Ambient occlusion (the scene's radius and intensity are the Skybox's: this edits those when there is one)
    bool ssaoOn = engine.graphics().ssao();
    if (ImGui::Checkbox("Ambient occlusion", &ssaoOn))
      engine.graphics().setSsao(ssaoOn);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Contact shadows in the ambient light, where objects meet and in creases. Direct lights and "
                        "emission are not affected.");
    if (ssaoOn) {
      SsaoSettings ssao = engine.graphics().ssaoSettings();
      bool changed = false;
      int quality = static_cast<int>(ssao.quality);
      if (ImGui::Combo("Quality##ssao", &quality, "Low\0Medium\0High\0")) {
        ssao.quality = static_cast<SsaoQuality>(quality);
        changed = true;
      }
      int method = static_cast<int>(ssao.method);
      if (ImGui::Combo("Method##ssao", &method, "SSAO\0GTAO\0")) {
        ssao.method = static_cast<AoMethod>(method);
        changed = true;
      }
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("GTAO is closer to how light really gets into corners, with no dark halos around things");
      changed |= ImGui::Checkbox("Half resolution##ssao", &ssao.halfResolution);
      changed |= ImGui::DragFloat("Radius##ssao", &ssao.radius, 0.01f, SsaoSettings::kMinRadius,
                                  SsaoSettings::kMaxRadius, "%.2f");
      changed |= ImGui::DragFloat("Intensity##ssao", &ssao.intensity, 0.01f, 0.0f, SsaoSettings::kMaxIntensity, "%.2f");
      if (changed)
        engine.graphics().setSsaoSettings(ssao);
    }
    bool ssrOn = engine.graphics().ssr();
    if (ImGui::Checkbox("Screen-space reflections", &ssrOn))
      engine.graphics().setSsr(ssrOn);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Reflects what is on the screen in glossy opaque surfaces (wet floors, polished metal) instead "
                        "of only the sky and baked probes. This is the player's setting: a scene's Skybox has "
                        "to ask for them too.");
    if (ssrOn) {
      if (!engine.graphics().ssrActive())
        ImGui::TextDisabled("Off in this scene: its Skybox turns them on");
      SsrSettings ssr = engine.graphics().ssrSettings();
      bool changed = false;
      int quality = static_cast<int>(ssr.quality);
      if (ImGui::Combo("Quality##ssr", &quality, "Low\0Medium\0High\0")) {
        ssr.quality = static_cast<SsrQuality>(quality);
        changed = true;
      }
      changed |= ImGui::Checkbox("Half resolution##ssr", &ssr.halfResolution);
      changed |= drawSsrSettings(ssr); // the scene's: this edits its Skybox
      if (changed)
        engine.graphics().setSsrSettings(ssr);
    }
    int fogQuality = static_cast<int>(engine.graphics().volumetricFogQuality());
    if (ImGui::Combo("Volumetric fog", &fogQuality, "Off\0Low\0Medium\0High\0"))
      engine.graphics().setVolumetricFogQuality(static_cast<VolumetricFogQuality>(fogQuality));
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip(
          "How finely fog that the lights show in is drawn, in scenes that have it (Skybox > Volumetric fog)");
  }

  // Views for finding problems: they change what is drawn, not the game
  if (ImGui::CollapsingHeader("Debug views")) {
    toggleCheckbox("Wireframe", Toggle::Wireframe);
    ImGui::Checkbox("Show navigation", &m_showNavigation);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("The walkable cells of the navigation map (nav.build) and the last path found");
    ImGui::Checkbox("Show agents", &m_showAgents);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip(
          "Each NavAgent's next path corners, target (a cross) and velocity (an arrow), by state; and the\n"
          "vision cone of what asked canSee lately: green when it saw the target, red when not");
    ImGui::Checkbox("Show hitboxes", &m_showHitboxes);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip(
          "Each Hitbox's capsule (the selected one brighter); while a swing is sweeping, the volume the\n"
          "blade covered since the last frame, in red; and the hurtboxes on characters' bones, in yellow");
    ImGui::Checkbox("Show audio occlusion", &m_showAudioOcclusion);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("A line from the listener to each spatial sound within range (green clear, yellow to red\n"
                        "occluded), a dot at each wall hit, and every reverb zone's sphere");
    ImGui::Checkbox("Show spring bones", &m_showSpringBones);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip(
          "Each SpringBones component's simulated bone chains (magenta) and sphere/capsule colliders (violet)");
    ImGui::Checkbox("Show ragdolls", &m_showRagdolls);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip(
          "Each ragdoll's capsules: the selected model's bones in its pose (the selected bone brighter), and\n"
          "the bodies of every model that is limp now");
    ImGui::Checkbox("Show streaming areas", &m_showStreaming);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("The box of each area of the world being streamed (streaming.start), by state: grey unloaded, "
                        "yellow loading, green loaded, orange unloading");
    if (engine.graphics().ssao()) {
      bool debugView = engine.editing().ssaoDebugView();
      if (ImGui::Checkbox("Show AO only##ssao", &debugView))
        engine.editing().setSsaoDebugView(debugView);
    }
    if (engine.graphics().ssr()) {
      bool ssrDebug = engine.editing().ssrDebugView();
      if (ImGui::Checkbox("Show SSR##ssr", &ssrDebug))
        engine.editing().setSsrDebugView(ssrDebug);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Shows the screen-space reflection result alone (reflected color times confidence)");
    }
    {
      bool heatMap = engine.editing().lightHeatMap();
      if (ImGui::Checkbox("Light heat map", &heatMap))
        engine.editing().setLightHeatMap(heatMap);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Colors the scene by how many lights reach each pixel (blue: 1, red: 16 or more)");
    }
    {
      bool occlusionView = engine.editing().occlusionDebugView();
      if (ImGui::Checkbox("Show occlusion buffer", &occlusionView))
        engine.editing().setOcclusionDebugView(occlusionView);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("The depth image the occlusion culling tests against, in the Game view's corner: brighter is "
                          "nearer, blue is where no occluder covers");
    }
    toggleCheckbox("Game UI debugger", Toggle::UIDebugger, "RmlUi's element inspector and log for the game UI");
  }

  if (ImGui::CollapsingHeader("Simulation")) {
    toggleCheckbox("Paused", Toggle::Paused, "Freezes particles and game logic; the camera keeps moving");
    float timeScale = timeSystem.getTimeScale();
    if (ImGui::SliderFloat("Time scale", &timeScale, 0.0f, 4.0f, "%.2fx"))
      timeSystem.setTimeScale(timeScale);
    if (ImGui::SmallButton("Reset to 1x"))
      timeSystem.setTimeScale(1.0f);
  }

  // The editor itself: the size of its panels and how they are laid out
  if (ImGui::CollapsingHeader("Interface", ImGuiTreeNodeFlags_DefaultOpen)) {
    int percent = static_cast<int>(std::lround(m_uiScale * 100.0f));
    if (ImGui::SliderInt("UI scale", &percent, static_cast<int>(kMinUiScale * 100.0f),
                         static_cast<int>(kMaxUiScale * 100.0f), "%d%%")) {
      m_uiScaleUser = static_cast<float>(percent) / 100.0f;
      ImGui::MarkIniSettingsDirty();
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Size of the panels and text. Starts from the display's scale (%.0f%% here); kept between runs",
                        systemManager.getSystem<WindowSystem>().getAutoUiScale() * 100.0f);
    if (ImGui::SmallButton("Reset scale")) {
      m_uiScaleUser = 0.0f;
      ImGui::MarkIniSettingsDirty();
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Reset layout"))
      m_resetLayout = true;
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Puts every panel back where it starts");
    if (ImGui::Button("Maximize view"))
      toggleMaximized();
    ImGui::SameLine();
    ImGui::TextDisabled("[Shift+Space, Tab]");
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Hides every panel and keeps the editor going: click to select, the gizmo, flying the camera");
    ImGui::Checkbox("Maximize on Play", &m_maximizeOnPlay);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("The game view fills the window while the game plays, and the panels come back at Stop");
    if (ImGui::IsItemDeactivatedAfterEdit() || ImGui::IsItemEdited())
      ImGui::MarkIniSettingsDirty();
  }

  if (ImGui::CollapsingHeader("Collision layers")) {
    CollisionLayers &layers = engine.physics().layers();
    ImGui::TextDisabled("Checked pairs collide. An entity picks its layer in its own panel.");
    std::string removed;
    if (ImGui::BeginTable("##layerMatrix", layers.count() + 1,
                          ImGuiTableFlags_ScrollX | ImGuiTableFlags_Borders | ImGuiTableFlags_SizingFixedFit |
                              ImGuiTableFlags_RowBg)) {
      ImGui::TableSetupScrollFreeze(1, 0);
      ImGui::TableSetupColumn("");
      for (int j = 0; j < layers.count(); ++j)
        ImGui::TableSetupColumn(layers.name(j).c_str());
      ImGui::TableHeadersRow();
      for (int i = 0; i < layers.count(); ++i) {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::PushID(i);
        ImGui::TextUnformatted(layers.name(i).c_str());
        if (i >= CollisionLayers::kBuiltInLayers) {
          ImGui::SameLine();
          if (ImGui::SmallButton("x"))
            removed = layers.name(i);
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Remove this layer; what is on it goes back to \"default\"");
        }
        // The matrix is symmetric: one checkbox per pair, on and below the diagonal
        for (int j = 0; j <= i; ++j) {
          ImGui::TableSetColumnIndex(j + 1);
          ImGui::PushID(j);
          bool collide = layers.collide(i, j);
          if (ImGui::Checkbox("##pair", &collide))
            layers.setCollide(layers.name(i), layers.name(j), collide);
          ImGui::PopID();
        }
        ImGui::PopID();
      }
      ImGui::EndTable();
    }
    if (!removed.empty())
      layers.remove(removed);
    static char newLayer[32] = "";
    ImGui::SetNextItemWidth(140.0f);
    const bool enter = ImGui::InputText("##newLayer", newLayer, sizeof(newLayer), ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if ((ImGui::Button("Add layer") || enter) && newLayer[0] != '\0') {
      layers.add(newLayer);
      newLayer[0] = '\0';
    }
    // Lua projects keep their layers in project.json
    const std::string projectPath = EngineConfig::resolvePath("../project.json");
    if (PathUtils::exists(projectPath)) {
      if (ImGui::Button("Save to project.json") && !layers.saveToProjectFile(projectPath))
        LOG_W("[Editor] Could not write the layers to %s", projectPath.c_str());
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Layers are not part of the scene: they load with the project");
    } else {
      ImGui::TextDisabled("Not saved: a C++ game sets its layers in code (engine.physics().layers())");
    }
  }

  if (ImGui::CollapsingHeader("Camera", ImGuiTreeNodeFlags_DefaultOpen)) {
    toggleCheckbox("Free camera", Toggle::FreeCamera,
                   "Fly the camera yourself in any mode, instead of the game or its CameraRig: hold the right mouse\n"
                   "button in the view and use W A S D, or lock the cursor. Off by default; a game drives its camera.\n"
                   "While frozen (editing or paused), the right button flies the camera without this.");
    if (engine.editing().isFrozen())
      ImGui::TextDisabled("  Frozen: right-drag in the view to fly");
    else if (!state.isToggled(Toggle::FreeCamera))
      ImGui::TextDisabled("  The game drives the camera");
    else if (!state.isToggled(Toggle::CursorLock))
      ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "  Right-drag in the view to fly (or lock: %s)",
                         toggleKeyName(Toggle::CursorLock) ? toggleKeyName(Toggle::CursorLock) : "Cursor lock");
    // Only a setting of the free camera: greyed out while it is off, so a ticked box does not read as flying being on
    ImGui::BeginDisabled(!state.isToggled(Toggle::FreeCamera));
    ImGui::Indent();
    toggleCheckbox("Up / down", Toggle::FreeCameraVertical,
                   "The free camera also moves up and down: Q / E (or Ctrl while right-dragging).\n"
                   "Off: it moves on the ground plane, at its height. Key: F4");
    ImGui::Unindent();
    ImGui::EndDisabled();
    toggleCheckbox("Cursor lock", Toggle::CursorLock,
                   "Holds the mouse for looking around (with the free camera on or while editing)");

    // How the editor's own view flies and sees: never the scene's camera (Properties > Camera has that one)
    const Entity cameraEntity = cameraSystem.getActiveCamera();
    const Camera *active = cameraEntity != -1 ? componentManager.tryGet<Camera>(cameraEntity) : nullptr;
    ImGui::SeparatorText("Editor view");
    CameraSystem::ViewSettings &view = cameraSystem.viewSettings;
    const auto slider = [&](const char *label, float &own, float ofActive, float low, float high, const char *format,
                            ImGuiSliderFlags flags = 0) {
      float value = own > 0.0f ? own : ofActive;
      if (!ImGui::SliderFloat(label, &value, low, high, format, flags | ImGuiSliderFlags_AlwaysClamp))
        return false;
      own = value;
      ImGui::MarkIniSettingsDirty();
      return true;
    };
    const Camera defaults;
    const Camera &from = active ? *active : defaults;
    if (slider("FOV##view", view.fov, from.fov, 20.0f, 120.0f, "%.0f deg") && engine.editing().isFrozen())
      cameraSystem.movableView(); // seen at once
    slider("Move speed##view", view.speed, from.moveSpeed, 0.5f, 50.0f, "%.1f", ImGuiSliderFlags_Logarithmic);
    slider("Sensitivity##view", view.sensitivity, from.mouseSensitivity, 0.1f, 5.0f, "%.2f");
    const bool changed = view.fov > 0.0f || view.speed > 0.0f || view.sensitivity > 0.0f;
    ImGui::BeginDisabled(!changed);
    if (ImGui::Button("As the game's camera##view")) {
      view = {};
      ImGui::MarkIniSettingsDirty();
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("The editor's view goes back to the FOV, speed and sensitivity of the active camera");
    if (!active)
      ImGui::TextDisabled("No active camera");
    else if (cameraSystem.editorHasOwnView() && ImGui::Button("Look through the game's camera##view"))
      cameraSystem.lookThrough(cameraEntity);
  }

  if (ImGui::CollapsingHeader("Audio")) {
    auto &audio = systemManager.getSystem<AudioSystem>();
    if (!audio.isAvailable()) {
      ImGui::TextDisabled("No audio device");
    } else {
      float master = audio.getMasterVolume();
      if (ImGui::SliderFloat("Master", &master, 0.0f, 1.0f, "%.2f"))
        audio.setMasterVolume(master);
      float effects = audio.getBusVolume(AudioSystem::Bus::Effects);
      if (ImGui::SliderFloat("Effects", &effects, 0.0f, 1.0f, "%.2f"))
        audio.setBusVolume(AudioSystem::Bus::Effects, effects);
      float music = audio.getBusVolume(AudioSystem::Bus::Music);
      if (ImGui::SliderFloat("Music", &music, 0.0f, 1.0f, "%.2f"))
        audio.setBusVolume(AudioSystem::Bus::Music, music);
      ImGui::Text("Voices: %zu", audio.getVoiceCount());
    }
  }

  if (ImGui::CollapsingHeader("Capture")) {
    if (ImGui::Button("Take screenshot"))
      engine.captureScreenshot(EngineConfig::resolvePath(EngineConfig::SCREENSHOT_PATH));
    ImGui::SameLine();
    ImGui::TextDisabled("[%s]", SDL_GetScancodeName(EngineConfig::SCREENSHOT_KEY));
    ImGui::TextDisabled("Saved to bin/%s", EngineConfig::SCREENSHOT_PATH);
  }

  ImGui::Separator();
  toggleCheckbox("Show debug UI", Toggle::ShowUI, "Hides these panels");

  ImGui::PopItemWidth();
  ImGui::End();
}
