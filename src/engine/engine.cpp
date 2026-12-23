// Core engine class managing the main loop, system registration, and resource loading.

#include "engine/engine.h"
#include "foundation/developerTools.h"
#include "foundation/profiler.h"

#include "components/animationStateMachine.h"
#include "components/camera.h"
#include "components/cameraRig.h"
#include "components/collision.h"
#include "components/hidden.h"
#include "components/model.h"
#include "components/name.h"
#include "components/parent.h"
#include "components/particleEmitter.h"
#include "components/rigidBody.h"
#include "components/tags.h"
#include "editor/editorUISystem.h"
#include "engine/gameProgress.h"
#include "engine/loadingScreen.h"
#include "engine/menu.h"
#include "engine/pauseMenu.h"
#include "engine/playerSettings.h"
#include "foundation/config.h"
#include "foundation/logger.h"
#include "foundation/random.h"
#include "foundation/typeName.h"
#include "mcp/mcpService.h"
#include "rendering/resources/material.h"
#include "rendering/resources/shaderCache.h"
#include "rendering/resources/textureProcessing.h"
#include "scripting/scriptSystem.h"
#include "systems/animation/animationGraph.h"
#include "systems/animation/animationSystem.h"
#include "systems/app/cameraSystem.h"
#include "systems/app/inputSystem.h"
#include "systems/app/timeSystem.h"
#include "systems/app/windowSystem.h"
#include "systems/audio/audioSystem.h"
#include "systems/physics/collisionSystem.h"
#include "systems/physics/modelQueries.h"
#include "systems/physics/ragdollSystem.h"
#include "systems/render/lightSystem.h"
#include "systems/render/particleSystem.h"
#include "systems/render/renderSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/render/trailSystem.h"
#include "systems/scene/navigationSystem.h"
#include "systems/scene/saveData.h"
#include "systems/scene/sceneSerializer.h"
#include "systems/scene/sceneSystem.h"
#include "systems/scene/transformSystem.h"
#include "systems/ui/gameUISystem.h"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <limits>
#include <utility>

Engine::Engine()
    : m_screenWidth(EngineConfig::DEFAULT_SCREEN_WIDTH), m_screenHeight(EngineConfig::DEFAULT_SCREEN_HEIGHT) {}

Engine::~Engine() { shutdown(); }

bool Engine::initialize() {
  Logger::setLevel(Logger::Level::Info);

  registerSystems();

  m_initialized = loadResources();
  return m_initialized;
}

void Engine::run(App &app) {
  m_app = &app;
  try {
    // The game's defaults first (project.json's, configured before initialize), then what the player saved over them,
    // then the game's setup. The window's saved size and place come with startWindow, once setup is done.
    if (m_windowConfig.fullscreen)
      m_systemManager.getSystem<WindowSystem>().setFullscreen(true);
    m_systemManager.getSystem<PlayerSettings>().captureDefaults();
    m_systemManager.getSystem<PlayerSettings>().applySaved();
    m_app->setup(*this);
    startWindow();
    bool running = true;
    loop(running);
  } catch (const std::exception &ex) {
    LOG_E("[Engine] Uncaught exception in Engine::run: %s", ex.what());
    reportFatalError(ex.what());
    shutdown();
    return;
  } catch (...) {
    LOG_E("[Engine] Uncaught unknown exception in Engine::run");
    reportFatalError("Unknown error");
    shutdown();
    return;
  }
}

void Engine::reportFatalError(const std::string &message) {
  // Unattended runs (screenshots, benchmarks, scene saves) must not wait on a dialog
  if (m_screenshot || m_benchmark || m_sceneSave)
    return;
  std::string text = message + "\n\nThe engine will close. Details are in the log.";
  SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Keep", text.c_str(),
                           m_systemManager.getSystem<WindowSystem>().getWindow());
}

void Engine::shutdown() {
  if (m_shutdown)
    return;
  m_shutdown = true;
  stopMcp(); // before what its tools use goes away

  rememberWindow(); // before the save data is written
  m_systemManager.getSystem<SaveData>().writeIfChanged();
  // The slot in use, if it changed; not what an editor test session did (Stop would have thrown that away)
  // With autosave, always (the time played changes without marking the slot changed); without it, quitting is not
  // saving: the game saves at its bonfires
  if (!isTesting() && m_autosave && m_systemManager.getSystem<GameProgress>().slot() >= 1)
    m_systemManager.getSystem<GameProgress>().write(savedSceneName());
  // Attempt to clean up renderer and SDL; the game UI frees its GPU resources first, while the context is alive
  m_systemManager.getSystem<GameUISystem>().shutdown();
  m_gpuFrameTimer.shutdown();
  Profiler::global().shutdown(); // its GL queries, while the context is alive
  auto &renderSystem = m_systemManager.getSystem<RenderSystem>();
  renderSystem.shutdownSsr();
  renderSystem.shutdownSsao();
  renderSystem.shutdownTaaAndFog();
  renderSystem.shutdownLights();
  renderSystem.shutdownIbl();
  renderSystem.shutdownOcclusion();
  renderSystem.shutdownImpostors();
  renderSystem.shutdownTerrain();
  renderSystem.shutdownProbes();
  renderSystem.getRenderer().shutdown();
  SDL_Quit();
}

void Engine::loop(bool &isRunning) {
  // The first frame measures from here, not from engine start-up (which includes the app's setup)
  m_systemManager.getSystem<TimeSystem>().begin();
  SDL_AddEventWatch(&Engine::onSdlEvent, this);
  m_loopRunning = true;
  while (isRunning) {
    update(isRunning);
    if (m_liveFrameError)
      break;
    render();
    if (m_benchmark)
      recordBenchmarkFrame();
  }
  m_loopRunning = false;
  SDL_RemoveEventWatch(&Engine::onSdlEvent, this);
  if (m_liveFrameError)
    std::rethrow_exception(std::exchange(m_liveFrameError, nullptr));
}

bool SDLCALL Engine::onSdlEvent(void *userdata, SDL_Event *event) {
  Engine &engine = *static_cast<Engine *>(userdata);
  // Only from the event pump of the main loop (not, say, a fullscreen switch in a handler), and never in a
  // deterministic run, whose frame count is its output
  if (!engine.m_loopRunning || engine.m_inLiveFrame || engine.m_deterministic || !SDL_IsMainThread() ||
      !engine.m_systemManager.getSystem<InputSystem>().isPolling())
    return true;
  if (event->type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) {
    // The next frame draws at the new size before the queued event is read
    auto &renderer = engine.m_systemManager.getSystem<RenderSystem>().getRenderer();
    engine.m_systemManager.getSystem<WindowSystem>().onResize(event->window.data1, event->window.data2, renderer);
  } else if (event->type == SDL_EVENT_WINDOW_EXPOSED) {
    engine.runFrameInEventPump();
  }
  return true;
}

void Engine::runFrameInEventPump() {
  m_inLiveFrame = true;
  try {
    bool running = true;
    update(running, false);
    render();
  } catch (...) {
    m_liveFrameError = std::current_exception();
    m_quitRequested = true;
  }
  m_inLiveFrame = false;
}

void Engine::setDeterministic() {
  m_deterministic = true;
  s_deterministicRun = true;
  // The player's save file stays out of it, both ways
  m_systemManager.getSystem<SaveData>().setInMemory(true);
  // And the editor's imgui.ini (panel layout, scale, recent scenes): a run starts from the default layout, whatever
  // runs before it left in the working folder
  m_systemManager.getSystem<EditorUISystem>().keepSettingsInMemory();
  Random::seed(1);
  m_systemManager.getSystem<TimeSystem>().setFixedStep(1.0f / 60.0f);
  m_systemManager.getSystem<PhysicsSystem>().setInterpolation(false); // a step a frame: the last step, not one late
  m_systemManager.getSystem<RenderSystem>().setFarShadowsEveryOther(false);
  m_systemManager.getSystem<AnimationSystem>().setDetailBySize(false);
  // Whole textures each frame: streaming would depend on when background reads finish
  m_systemManager.getSystem<ResourceSystem>().setTextureUploadBudget(SIZE_MAX);
  ShaderCache::setEnabled(false);
}

std::vector<ProfileEntry> Engine::profile() const { return Profiler::global().entries(); }

void Engine::runBenchmark(float seconds, bool profile) {
  m_benchmark = Benchmark{};
  m_benchmark->duration = seconds;
  m_benchmark->profile = profile;
  setState(Toggle::VSync, false);
}

void Engine::recordBenchmarkFrame() {
  auto &bench = *m_benchmark;
  uint64_t now = SDL_GetTicksNS();
  if (bench.firstFrames.size() < 5) {
    const double firstMs = bench.lastFrame == 0 ? static_cast<double>(now - m_frameStartNs) / 1e6
                                                : static_cast<double>(now - bench.lastFrame) / 1e6;
    bench.firstFrames.push_back(firstMs);
    if (bench.firstFrames.size() == 5) {
      LOG_I("[Benchmark] first 5 frames (ms): %.2f, %.2f, %.2f, %.2f, %.2f", bench.firstFrames[0], bench.firstFrames[1],
            bench.firstFrames[2], bench.firstFrames[3], bench.firstFrames[4]);
    }
  }
  if (bench.lastFrame == 0) {
    bench.lastFrame = now;
    return;
  }

  double frameMs = static_cast<double>(now - bench.lastFrame) / 1e6;
  bench.lastFrame = now;
  bench.elapsed += frameMs / 1000.0;

  if (bench.elapsed < bench.warmup)
    return;
  if (bench.profile && !bench.totalsReset) {
    bench.totalsReset = true; // the table covers the measured frames, like the statistics
    Profiler::global().resetTotals();
  }
  bench.frameMs.push_back(frameMs);
  RenderSystem &render = m_systemManager.getSystem<RenderSystem>();
  bench.triangles += render.getRenderer().getStats().triangles;
  bench.meshesDrawn += render.getRenderer().getStats().meshesDrawn;
  bench.occluded += render.occlusionStats().culled;
  bench.occlusionMs += render.occlusionStats().milliseconds;
  if (bench.elapsed < bench.warmup + bench.duration)
    return;

  std::vector<double> sorted = bench.frameMs;
  std::sort(sorted.begin(), sorted.end());
  auto percentile = [&](double p) { return sorted[static_cast<size_t>(p * (sorted.size() - 1))]; };
  double total = 0.0;
  for (double ms : sorted)
    total += ms;
  double average = total / static_cast<double>(sorted.size());

  LOG_I(
      "[Benchmark] %zu frames | avg %.3f ms (%.0f FPS) | p50 %.3f | p95 %.3f | p99 %.3f | max %.3f ms | %.0f triangles "
      "per frame | %.1f meshes drawn | %.1f hidden by occlusion culling (%.3f ms)",
      sorted.size(), average, 1000.0 / average, percentile(0.50), percentile(0.95), percentile(0.99), sorted.back(),
      bench.triangles / static_cast<double>(sorted.size()), bench.meshesDrawn / static_cast<double>(sorted.size()),
      bench.occluded / static_cast<double>(sorted.size()), bench.occlusionMs / static_cast<double>(sorted.size()));

  if (bench.profile) {
    LOG_I(
        "[Profile] ms per frame over the %zu frames above ('-' in a GPU column: not a pass, or the driver has no timer queries)",
        sorted.size());
    for (const std::string &line : Profiler::format(Profiler::global().averaged()))
      LOG_I("[Profile] %s", line.c_str());
  }

  m_benchmark.reset();
  m_quitRequested = true;
}

void Engine::updateInput(bool &isRunning, bool pollInput) {
  auto &inputSystem = m_systemManager.getSystem<InputSystem>();
  // The editor has the camera while the game is frozen for editing: the right button flies it (or, with the free
  // camera on in Settings, in any mode)
  auto &cameraSystem = m_systemManager.getSystem<CameraSystem>();
  {
    const auto &toggles = m_systemManager.getSystem<StateSystem>();
    cameraSystem.setEditorNavigation(isFrozen(), toggles.isToggled(Toggle::ShowUI));
    inputSystem.setEditorFlyAllowed(cameraSystem.canNavigate(toggles));
    inputSystem.setGameUIAllowed(m_playMode != PlayMode::Editing); // not drawn then, see render()
  }
  {
    PROFILE_SCOPE("input");
    if (pollInput)
      inputSystem.update(&isRunning, m_systemManager);
    else
      inputSystem.clearFrameState();
    // Closing the window with unsaved changes in the editor asks first
    if (!isRunning && m_quitGuard && !m_deterministic && m_quitGuard())
      isRunning = true;
  }
}

void Engine::updateMenus() {
  auto &inputSystem = m_systemManager.getSystem<InputSystem>();
  // Before updateClock reads the pause state; while one is open the game sees no input
  auto &menus = m_systemManager.getSystem<MenuSystem>();
  {
    PROFILE_SCOPE("menus");
    menus.update(inputSystem.wasEscapePressed() && m_playMode != PlayMode::Editing);
  }
  inputSystem.setGameInputBlocked(menus.blocksInput() && m_playMode != PlayMode::Editing);

  auto &state = m_systemManager.getSystem<StateSystem>();
  // A cursor the game hid comes back where it has to be clicked
  m_systemManager.getSystem<WindowSystem>().setCursorVisible(m_cursorVisible || menus.showsCursor() ||
                                                             state.isToggled(Toggle::ShowUI));
}

// The game's clock, and the camera
void Engine::updateClock() {
  auto &cameraSystem = m_systemManager.getSystem<CameraSystem>();
  auto &state = m_systemManager.getSystem<StateSystem>();
  auto &timeSystem = m_systemManager.getSystem<TimeSystem>();
  timeSystem.setPaused(state.isToggled(Toggle::Paused) || isFrozen() ||
                       isHoldingForAreas()); // teleport or startup hold
  timeSystem.update();

  // The camera runs on real time, so it can still fly around a paused scene
  {
    PROFILE_SCOPE("camera");
    cameraSystem.update(timeSystem.getUnscaledDeltaTime(), m_systemManager);
  }
}

void Engine::updateEditor() {
  auto &timeSystem = m_systemManager.getSystem<TimeSystem>();
  auto &editorUI = m_systemManager.getSystem<EditorUISystem>();
  // What the editor creates (add, duplicate, paste, drop) is the scene's, not the game's
  m_entityManager.setCreatingRuntime(false);
  {
    PROFILE_SCOPE("editor");
    editorUI.update(m_systemManager);
  }
  m_entityManager.setCreatingRuntime(true);

  // Prefab files edited while the editor is open: their linked instances follow. A stat per prefab in use, a few
  // times a second, and never in a game without the editor up.
  if (editorUI.m_renderUI && !isTesting()) {
    m_prefabPollTime += timeSystem.getUnscaledDeltaTime();
    if (m_prefabPollTime >= kPrefabPollSeconds) {
      m_prefabPollTime = 0.0f;
      getSceneSerializer().refreshPrefabs();
      // Custom shader files edited while the editor is open: they compile again and the parts using them follow
      if (m_systemManager.getSystem<ResourceSystem>().reloadChangedShaders()) {
        auto &renderSystem = m_systemManager.getSystem<RenderSystem>();
        renderSystem.reloadVolumetricFogShaders();
        renderSystem.markBatchesDirty();
      }
    }
  }
  // Custom shaders' `time` while the game is frozen in the editor, so a water surface still moves there; a running
  // game uses its own clock (and so is repeatable under --deterministic)
  if (m_playMode == PlayMode::Editing)
    m_previewTime += timeSystem.getUnscaledDeltaTime();
}

// What the game itself does: its timers, the app and the scripts
void Engine::updateGame() {
  auto &timeSystem = m_systemManager.getSystem<TimeSystem>();
  auto &state = m_systemManager.getSystem<StateSystem>();
  if (!isFrozen()) {
    PROFILE_SCOPE("timers");
    m_time.tick(timeSystem.getDeltaTime()); // the game clock and timers, before the app
    m_tween.tick(timeSystem.getDeltaTime());
    // Time played in the save slot: real time, while the game runs (not paused, not in the editor)
    if (!state.isToggled(Toggle::Paused))
      m_systemManager.getSystem<GameProgress>().addPlayTime(timeSystem.getUnscaledDeltaTime());
  }
  if (m_app && !isFrozen()) {
    PROFILE_SCOPE("app");
    m_app->update(*this, timeSystem.getDeltaTime());
  }
  // Lua scripts, after the app (frozen while editing, like it)
  if (!isFrozen()) {
    PROFILE_SCOPE("scripts");
    m_systemManager.getSystem<ScriptSystem>().update(timeSystem.getDeltaTime());
  }
}

void Engine::updateAutosave() {
  auto &timeSystem = m_systemManager.getSystem<TimeSystem>();
  // Autosave: the save slot writes itself shortly after it changes (Dark Souls style); a test session in the editor
  // does not
  GameProgress &progress = m_systemManager.getSystem<GameProgress>();
  if (m_autosave && !isFrozen() && !isTesting() && progress.slot() >= 1 && progress.isDirty()) {
    m_autosaveWait += timeSystem.getUnscaledDeltaTime();
    if (m_autosaveWait >= kAutosaveSeconds) {
      progress.write(savedSceneName());
      m_autosaveWait = 0.0f;
    }
  } else {
    m_autosaveWait = 0.0f;
  }
}

void Engine::updateScenes() {
  auto &timeSystem = m_systemManager.getSystem<TimeSystem>();
  PROFILE_SCOPE("scenes");
  // Scene switches wait until the app is done with this frame's entities
  applyPendingScene();
  syncSceneWorld(); // a scene made active without the engine's calls starts its world (or ends the one it had)
  // Areas near the focus load and far ones unload (what it asks for is made at the end of a coming frame)
  m_systemManager.getSystem<StreamingSystem>().update(isFrozen());
  updateTeleport();    // a teleport waiting for its areas ends when they are in
  updateStartupHold(); // startup/Play waiting for the focus's areas ends when they are in
  // The loading screen follows what that left pending (a scene load, or a teleport/startup hold's areas)
  const bool loadingScene = isLoadingScene();
  m_systemManager.getSystem<LoadingScreen>().update(timeSystem.getUnscaledDeltaTime(),
                                                    loadingScene || (isHoldingForAreas() && !isFrozen()),
                                                    loadingScene ? sceneLoadProgress() : teleportProgress());
}

void Engine::updateBodies() {
  auto &timeSystem = m_systemManager.getSystem<TimeSystem>();
  // Bodies fall, collide and push; then children follow where their parents went this frame.
  // If a teleport or startup hold began mid-frame (e.g. a focus entity just spawned), hold physics this frame too.
  const float simDt = isHoldingForAreas() ? 0.0f : timeSystem.getDeltaTime();
  // Agents steer first: the bodies then move with the velocity the crowd gave them
  {
    PROFILE_SCOPE("agents");
    m_systemManager.getSystem<NavigationSystem>().updateAgents(simDt);
    tellNavLinks();
  }
  // What the animation's root bones moved last frame goes in as the characters' move, over what scripts and agents set
  m_systemManager.getSystem<AnimationSystem>().applyRootMotion(simDt);
  m_systemManager.getSystem<RagdollSystem>().update(simDt);
  // Characters that start limp (RagdollSettings::startLimp) go limp as the game runs, not while the editor is open
  if (!isFrozen())
    m_systemManager.getSystem<RagdollSystem>().startLimp();
  {
    PROFILE_SCOPE("physics");
    m_systemManager.getSystem<PhysicsSystem>().update(simDt);
  }
  {
    PROFILE_SCOPE("navigation");
    // A deterministic run builds what is queued at once, so its frames do not depend on how fast the machine is
    m_systemManager.getSystem<NavigationSystem>().update(!m_deterministic);
  }
  {
    PROFILE_SCOPE("transforms");
    m_systemManager.getSystem<TransformSystem>().updateHierarchy(m_componentManager);
  }
}

void Engine::updateAnimation() {
  auto &timeSystem = m_systemManager.getSystem<TimeSystem>();
  // Skeletons posed from their clips (time stands still while paused or editing)
  auto &animationSystem = m_systemManager.getSystem<AnimationSystem>();
  m_systemManager.getSystem<RagdollSystem>().pose();
  {
    PROFILE_SCOPE("animation");
    AnimationSystem::View view;
    if (const Camera *camera = getActiveCamera())
      view = {camera->position, 1.0f / std::tan(glm::radians(camera->fov) * 0.5f), lodBias()};
    animationSystem.setView(view);
    animationSystem.update(timeSystem.getDeltaTime());
  }
  // Entities attached to bones follow the pose the animation just produced
  m_systemManager.getSystem<TransformSystem>().updateBoneAttachments(m_componentManager);
}

void Engine::tellAnimationEvents() {
  auto &animationSystem = m_systemManager.getSystem<AnimationSystem>();
  PROFILE_SCOPE("animation events");
  // State machines that changed state: C++ listeners, then the entity's script
  // The listener lists are copied before each round: a listener may register another (a push that would move the
  // list under the loop); one that destroys the entity ends its round
  for (const AnimationSystem::StateChange &change : animationSystem.takeStateChanges()) {
    if (!isAlive(change.entity))
      continue;
    const auto listeners = m_animationListeners;
    for (const auto &listener : listeners)
      if (isAlive(change.entity))
        listener(entity(change.entity), change.from, change.to, change.layer);
    if (isAlive(change.entity))
      m_systemManager.getSystem<ScriptSystem>().animationStateChanged(change.entity, change.from, change.to,
                                                                      change.layer);
  }
  // Animation events, after the state changes. What a listener does (a destroyed entity, a machine removed) may make
  // more events (the windows it closes), which are delivered in the rounds after, a few at most.
  for (int round = 0; round < 8; ++round) {
    const std::vector<AnimationSystem::PendingEvent> events = animationSystem.takeEvents();
    if (events.empty())
      break;
    for (const AnimationSystem::PendingEvent &pending : events) {
      animationSystem.announce(pending);
      if (!isAlive(pending.entity))
        continue;
      const auto listeners = m_animationEventListeners;
      for (const auto &listener : listeners)
        if (isAlive(pending.entity))
          listener(entity(pending.entity), pending.event);
      if (isAlive(pending.entity))
        m_systemManager.getSystem<ScriptSystem>().animationEvent(pending.entity, pending.event);
    }
  }
}

void Engine::updateCameraRigs() {
  auto &timeSystem = m_systemManager.getSystem<TimeSystem>();
  auto &cameraSystem = m_systemManager.getSystem<CameraSystem>();
  // The camera rig last of the movement: it trails where the target ended up this frame
  PROFILE_SCOPE("camera rigs");
  cameraSystem.updateRigs(timeSystem.getDeltaTime(), m_systemManager);
  // In real time: a slow motion or a hit stop does not hold a shake still, a pause does
  if (m_playMode == PlayMode::Editing)
    cameraSystem.stopShakes();
  else if (!timeSystem.isPaused())
    cameraSystem.updateShakes(timeSystem.getUnscaledDeltaTime());
  // Lock-on changes of the frame (the game's own calls, and the rig letting go or switching), told once it moved
  // C++ listeners: a follower gone by now has nothing to be told, a target gone is told as no target (-1). The
  // scripts are always told (ScriptSystem sorts out what is gone: the game script still hears the lock ended)
  for (const auto &[follower, target] : cameraSystem.takeLockChanges()) {
    if (isAlive(follower)) {
      const Entity alive = target != -1 && isAlive(target) ? target : -1;
      const auto listeners = m_lockListeners;
      for (const auto &listener : listeners)
        listener(follower, alive);
    }
    m_systemManager.getSystem<ScriptSystem>().lockChanged(follower, target);
  }
}

void Engine::updateSceneSave() {
  auto &timeSystem = m_systemManager.getSystem<TimeSystem>();
  if (m_sceneSave) {
    m_sceneSave->delay -= timeSystem.getUnscaledDeltaTime();
    if (m_sceneSave->delay <= 0.0f) {
      writeScene(m_sceneSave->path, true); // --save-scene: what the game built, runtime entities included
      m_quitRequested = m_quitRequested || m_sceneSave->quitAfter;
      m_sceneSave.reset();
    }
  }
}

void Engine::update(bool &isRunning, bool pollInput) {
  m_frameStartNs = SDL_GetTicksNS();
  // Recording follows what shows it: the panel, the overlay, a benchmark or the game's own request
  Profiler &profiler = Profiler::global();
  profiler.setEnabled(m_profiling || (m_benchmark && m_benchmark->profile) ||
                      m_systemManager.getSystem<StateSystem>().isToggled(Toggle::ShowStats) ||
                      m_systemManager.getSystem<EditorUISystem>().profilerShown());
  profiler.beginFrame();
  PROFILE_SCOPE("update");

  updateInput(isRunning, pollInput);

  // What AI assistants asked for over MCP: before Play/Stop are applied, so a play_control takes effect this frame
  if (m_mcp) {
    PROFILE_SCOPE("mcp");
    m_mcp->pump();
  }

  // Play, Stop and freezing, from the editor's last frame
  {
    PROFILE_SCOPE("play mode");
    applyPlayModeRequest();
    applyHistoryRequest();
  }

  updateMenus();
  // Upload models whose background reads finished
  {
    PROFILE_SCOPE("resources");
    m_systemManager.getSystem<ResourceSystem>().update();
  }

  updateClock();

  auto &state = m_systemManager.getSystem<StateSystem>();
  // Apply wireframe and vsync toggles
  auto &renderer = m_systemManager.getSystem<RenderSystem>().getRenderer();
  renderer.setWireframe(state.isToggled(Toggle::Wireframe));
  m_systemManager.getSystem<WindowSystem>().setVSync(state.isToggled(Toggle::VSync));

  auto &timeSystem = m_systemManager.getSystem<TimeSystem>();
  // Particle simulation (update phase, not render)
  auto &particleSystem = m_systemManager.getSystem<ParticleSystem>();
  {
    PROFILE_SCOPE("particles");
    particleSystem.update(timeSystem.getDeltaTime());
  }

  updateEditor();

  updateGame();
  updateAutosave();
  updateScenes();

  updateBodies();
  updateAnimation();
  tellAnimationEvents();
  {
    PROFILE_SCOPE("trails");
    m_systemManager.getSystem<TrailSystem>().update(timeSystem.getDeltaTime());
  }
  updateCameraRigs();
  updateSceneSave();

  // After the app had its chance to destroy entities this frame
  m_systemManager.getSystem<ResourceSystem>().collectUnusedMaterials();
  releaseClosedScenes();
  {
    PROFILE_SCOPE("audio");
    m_systemManager.getSystem<AudioSystem>().update(m_systemManager, state.isToggled(Toggle::Paused), isFrozen(),
                                                    timeSystem.getTimeScale());
  }
  {
    PROFILE_SCOPE("game ui update");
    // After the app, so data models it changed this frame are shown this frame
    m_ui.update();
    m_systemManager.getSystem<GameUISystem>().update(state.isToggled(Toggle::UIDebugger),
                                                     timeSystem.getUnscaledDeltaTime());
  }

  auto &inputSystem = m_systemManager.getSystem<InputSystem>();
  bool screenshotKey = inputSystem.isKeyDown(EngineConfig::SCREENSHOT_KEY);
  if (screenshotKey && !m_screenshotKeyDown)
    captureScreenshot(EngineConfig::resolvePath(EngineConfig::SCREENSHOT_PATH));
  m_screenshotKeyDown = screenshotKey;

  if (m_screenshot)
    m_screenshot->delay -= timeSystem.getUnscaledDeltaTime();

  if (m_quitRequested)
    isRunning = false;
}

void Engine::render() {
  auto &renderSystem = m_systemManager.getSystem<RenderSystem>();
  auto &renderer = renderSystem.getRenderer();
  auto &editorUI = m_systemManager.getSystem<EditorUISystem>();

  updateLightingBake();
  updateFarModels();
  updateDynamicResolution();
  const bool timeGpu = m_dynamicResolutionSettings.enabled && !m_deterministic;
  if (timeGpu)
    m_gpuFrameTimer.begin(renderer.getDrawScale());
  {
    // Its GPU time runs from the first command of the frame to the last one before the swap
    PROFILE_GPU("render");
    renderer.beginFrame();

    {
      PROFILE_SCOPE("editor begin");
      editorUI.beginFrame(*this);
    }
    // With the editor docked the game is drawn into its Game panel: the picture, its aspect, the game UI and the mouse
    // follow that rectangle (the whole window when it is not docked)
    const ViewRect view = editorUI.gameViewPixels();
    renderer.setViewRect(view);
    const glm::vec4 viewUnits = editorUI.gameViewRect();
    m_systemManager.getSystem<CameraSystem>().setViewAspect(view.active ? view.width / static_cast<float>(view.height)
                                                                        : 0.0f);
    m_systemManager.getSystem<GameUISystem>().setView(view);
    m_systemManager.getSystem<InputSystem>().setView(view.active ? glm::vec2(viewUnits.x, viewUnits.y)
                                                                 : glm::vec2(0.0f),
                                                     editorUI.gameHasMouse(), editorUI.gameFocused());

    renderSystem.setShaderTime(m_playMode == PlayMode::Editing ? m_previewTime : m_time.elapsed());
    renderSystem.setEditorGridEnabled(m_playMode == PlayMode::Editing && editorUI.editorGridShown());
    updateAreaEnvironment();
    renderSystem.setDecalContext(
        m_time.elapsed(), [this](Entity entity) { return isStaticModel(entity); }, m_playMode != PlayMode::Editing);

    // A scene that replaced the others is shown whole; an area that comes during play may take a few frames more, the
    // baked light of what it brought starting in the one after
    const bool spread = !m_deterministic && m_lastLoadStreamed && !isHoldingForAreas();
    renderSystem.setSpreadWork(spread, !m_deterministic, spread && m_sceneCame);
    m_sceneCame = false;
    renderSystem.renderPipeline(m_systemManager, m_componentManager);

    {
      // Game UI over the scene, debug panels over the game UI
      PROFILE_GPU("game ui");
      // Not while the editor edits: a main menu would cover the scene
      if (m_playMode != PlayMode::Editing)
        m_systemManager.getSystem<GameUISystem>().render();
    }

    {
      PROFILE_SCOPE("editor ui");
      m_entityManager.setCreatingRuntime(false); // the editor's edits are the scene's
      editorUI.render(*this, m_entityManager, m_systemManager, m_componentManager);
      m_entityManager.setCreatingRuntime(true);
    }

    {
      PROFILE_GPU("editor draw");
      editorUI.endFrame();
    }

    // Everything this frame did before the swap, which may wait on vsync
    float workSeconds = static_cast<float>(static_cast<double>(SDL_GetTicksNS() - m_frameStartNs) / 1e9);
    editorUI.recordFrame(m_systemManager.getSystem<TimeSystem>().getUnscaledDeltaTime(), workSeconds);

    if (m_mcp)
      m_mcp->afterDraw();
    if (m_screenshot && m_screenshot->delay <= 0.0f) {
      renderer.saveScreenshot(m_screenshot->path);
      m_quitRequested = m_screenshot->quitAfter;
      m_screenshot.reset();
    }
  }

  if (timeGpu)
    m_gpuFrameTimer.end();

  {
    // Time spent waiting (vsync, the driver's frame queue) is in the tree but not in the frame's work
    PROFILE_IDLE("swap");
    renderer.endFrame();
  }
  Profiler::global().endFrame();
}

Camera *Engine::getActiveCamera() {
  Entity camera = m_systemManager.getSystem<CameraSystem>().getActiveCamera();
  return camera == -1 ? nullptr : m_componentManager.tryGet<Camera>(camera);
}

InputSystem &Engine::input() { return m_systemManager.getSystem<InputSystem>(); }

PhysicsSystem &Engine::physics() { return m_systemManager.getSystem<PhysicsSystem>(); }

NavigationSystem &Engine::navigation() { return m_systemManager.getSystem<NavigationSystem>(); }

ScriptSystem &Engine::scripts() { return m_systemManager.getSystem<ScriptSystem>(); }

bool Engine::getState(Toggle toggle) { return m_systemManager.getSystem<StateSystem>().isToggled(toggle); }

void Engine::setState(Toggle toggle, bool value) {
  auto &stateSystem = m_systemManager.getSystem<StateSystem>();
  stateSystem.setToggle(toggle, value);
}

void Engine::preloadSound(std::string_view path) {
  m_systemManager.getSystem<AudioSystem>().preload(std::string(path));
}

uint32_t Engine::playSound(std::string_view path, float volume, float pitch) {
  return m_systemManager.getSystem<AudioSystem>().playOneShot(std::string(path), std::nullopt, volume, pitch);
}

uint32_t Engine::playSoundAt(std::string_view path, glm::vec3 position, float volume, float pitch, bool occlusion) {
  return m_systemManager.getSystem<AudioSystem>().playOneShot(std::string(path), position, volume, pitch, occlusion);
}

void Engine::stopSound(uint32_t sound) { m_systemManager.getSystem<AudioSystem>().stopVoice(sound); }

void Engine::setSoundVolume(uint32_t sound, float volume) {
  m_systemManager.getSystem<AudioSystem>().setVoiceVolume(sound, volume);
}

bool Engine::isSoundPlaying(uint32_t sound) { return m_systemManager.getSystem<AudioSystem>().isVoicePlaying(sound); }

void Engine::setMusicVolume(float volume, uint32_t music) {
  m_systemManager.getSystem<AudioSystem>().setMusicVolume(volume, music);
}

uint32_t Engine::playMusic(std::string_view path, float volume, bool loop) {
  return m_systemManager.getSystem<AudioSystem>().playMusic(std::string(path), volume, loop);
}

uint32_t Engine::pushMusic(std::string_view path, const MusicOptions &options) {
  return m_systemManager.getSystem<AudioSystem>().pushMusic(std::string(path), options);
}

void Engine::popMusic(uint32_t music, std::optional<float> fade) {
  m_systemManager.getSystem<AudioSystem>().popMusic(music, fade);
}

uint32_t Engine::currentMusic() { return m_systemManager.getSystem<AudioSystem>().currentMusic(); }

std::vector<MusicState> Engine::musicStack() { return m_systemManager.getSystem<AudioSystem>().musicStack(); }

void Engine::setMusicPausesWithGame(bool enabled) {
  m_systemManager.getSystem<AudioSystem>().setMusicPausesWithGame(enabled);
}

bool Engine::musicPausesWithGame() const { return m_systemManager.getSystem<AudioSystem>().musicPausesWithGame(); }

void Engine::setAudioOcclusion(bool enabled) { m_systemManager.getSystem<AudioSystem>().setOcclusion(enabled); }

bool Engine::audioOcclusion() const { return m_systemManager.getSystem<AudioSystem>().occlusion(); }

void Engine::setAudioOcclusionLayers(uint32_t mask) {
  m_systemManager.getSystem<AudioSystem>().setOcclusionLayers(mask);
}

uint32_t Engine::audioOcclusionLayers() const { return m_systemManager.getSystem<AudioSystem>().occlusionLayers(); }

AudioSystem::Reverb Engine::audioReverb() const { return m_systemManager.getSystem<AudioSystem>().reverb(); }

bool Engine::isMusicPlaying(uint32_t music) { return m_systemManager.getSystem<AudioSystem>().isMusicPlaying(music); }

Rml::Context *Engine::getUIContext() { return m_systemManager.getSystem<GameUISystem>().getContext(); }

Rml::ElementDocument *Engine::loadUIDocument(std::string_view path, bool show) {
  return m_systemManager.getSystem<GameUISystem>().loadDocument(std::string(path), show);
}

bool Engine::loadUIFont(std::string_view path, bool fallback) {
  return m_systemManager.getSystem<GameUISystem>().loadFont(std::string(path), fallback);
}

void Engine::stopMusic(uint32_t music) { m_systemManager.getSystem<AudioSystem>().stopMusic(music); }

void Engine::setDeveloperTools(bool enabled) { DeveloperTools::setEnabled(enabled); }
bool Engine::developerTools() { return DeveloperTools::enabled(); }

Engine::CommandLine Engine::parseCommandLine(int argc, char **argv) {
  CommandLine result;
  if (!DeveloperTools::enabled()) {
    for (int i = 1; i < argc; ++i)
      result.arguments.push_back(argv[i]);
    return result;
  }
  // An optional number after an option: a following argument that does not start with '-'
  auto number = [&](int &i, float &value) {
    if (i + 1 < argc && argv[i + 1][0] != '-')
      value = std::strtof(argv[++i], nullptr);
  };
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--screenshot" && i + 1 < argc) {
      result.screenshotPath = std::filesystem::absolute(argv[++i]).string(); // relative to where it was started
      number(i, result.screenshotDelay);
    } else if (arg == "--benchmark") {
      result.benchmarkSeconds = 10.0f;
      number(i, result.benchmarkSeconds);
    } else if (arg == "--profile" || arg == "--profile-cpu") {
      result.profile = true;
      result.profileGpu = arg == "--profile";
    } else if (arg == "--save-scene" && i + 1 < argc) {
      result.saveScenePath = std::filesystem::absolute(argv[++i]).string();
      number(i, result.saveSceneDelay);
    } else if (arg == "--script" && i + 1 < argc) {
      result.scriptPath = std::filesystem::absolute(argv[++i]).string();
    } else if (arg == "--edit") {
      result.edit = true;
    } else if (arg == "--play") {
      result.play = true;
    } else if (arg == "--no-occlusion") {
      result.noOcclusion = true;
    } else if (arg == "--no-shader-cache") {
      result.noShaderCache = true;
      ShaderCache::setEnabled(false);
    } else if (arg == "--no-mcp") {
      result.noMcp = true;
    } else if (arg == "--mcp-port" && i + 1 < argc) {
      result.mcpPort = std::atoi(argv[++i]);
    } else if (arg == "--deterministic") {
      result.deterministic = true;
      s_deterministicRun = true;
      ShaderCache::setEnabled(false);
      WindowSystem::setHighDensity(false); // the same pixels on any screen: the window is created after this
      WindowSystem::setUnattended(true);   // nobody to bring the window to the front
      AudioSystem::setNullBackend(true);   // nobody to listen: skip the sound card
    } else {
      result.arguments.push_back(arg);
    }
  }
  return result;
}

const char *Engine::commandLineHelp() {
  if (!DeveloperTools::enabled())
    return ""; // none of them is taken
  return "  --screenshot <file.bmp> [seconds]   Save a frame after that long (3 s by default) and quit\n"
         "  --benchmark [seconds]               Log frame-time statistics (10 s by default) and quit\n"
         "  --profile                           With --benchmark: also log CPU and GPU time per stage\n"
         "  --profile-cpu                       Like --profile, with CPU times only (GPU timers cost time on macOS)\n"
         "  --save-scene <file.json> [seconds]  Save what the game built (after 0 s by default) and quit\n"
         "  --no-occlusion                      Turn occlusion culling off, to compare\n"
         "  --no-shader-cache                   Disable the on-disk shader binary cache\n"
         "  --deterministic                     Fixed 1/60 s frames and seeded randomness, for repeatable runs\n"
         "  --edit                              Open in the editor, with the game stopped until Play\n"
         "  --play                              Start the game at once\n"
         "  --script <file.lua>                 Run a Lua script beside the game (onStart, onUpdate, engine.run)\n"
         "  --no-mcp                            Do not start the MCP server AI assistants use to reach the editor\n"
         "  --mcp-port <port>                   Listen for them there (47621 or the next free port by default)\n";
}

void Engine::applyCommandLine(const CommandLine &commandLine) {
  // Before the app exists, so its setup already runs on fixed frames and seeded randomness
  if (commandLine.deterministic)
    setDeterministic();
  if (commandLine.noOcclusion)
    setOcclusionCulling(false);
  if (commandLine.noShaderCache)
    ShaderCache::setEnabled(false);
  if (!commandLine.screenshotPath.empty())
    captureScreenshot(commandLine.screenshotPath, commandLine.screenshotDelay, true);
  if (!commandLine.saveScenePath.empty())
    saveSceneAfter(commandLine.saveScenePath, commandLine.saveSceneDelay, true);
  Profiler::global().setGpuTiming(commandLine.profileGpu);
  if (commandLine.benchmarkSeconds > 0.0f)
    runBenchmark(commandLine.benchmarkSeconds, commandLine.profile);
  // The app's setup still runs, so what it makes is there to edit; its update and the scripts wait for Play
  if (commandLine.edit && !commandLine.play) {
    m_playMode = PlayMode::Editing;
    setState(Toggle::ShowUI, true);
  }
  if (!commandLine.scriptPath.empty())
    scripts().runSideScript(commandLine.scriptPath);
  // Nobody is at the editor in an unattended run, and two of them at once would take each other's port
  if (DeveloperTools::enabled() && !commandLine.noMcp && !commandLine.unattended() && !m_deterministic) {
    // --mcp-port, else the port the project's .mcp.json names (picked per project by the launcher), else the default
    // or the next free one
    const int projectPort = McpService::projectPort(EngineConfig::resolvePath("../.mcp.json"));
    if (!m_mcp)
      m_mcp = std::make_unique<McpService>(*this);
    if (commandLine.mcpPort > 0)
      m_mcp->start(commandLine.mcpPort, false);
    else if (projectPort > 0)
      m_mcp->start(projectPort, false);
    else
      m_mcp->start(McpService::kDefaultPort);
  }
}

bool Engine::startMcp(int port) {
  if (!m_mcp)
    m_mcp = std::make_unique<McpService>(*this);
  if (m_mcp->running())
    return true;
  return m_mcp->start(port);
}

void Engine::stopMcp() {
  if (m_mcp)
    m_mcp->stop();
}

int Engine::mcpPort() const { return m_mcp && m_mcp->running() ? m_mcp->port() : 0; }

void Engine::enablePauseMenu(bool enabled) { pauseMenu().setEnabled(enabled); }
PauseMenu &Engine::pauseMenu() { return m_systemManager.getSystem<MenuSystem>().pauseMenu(); }
MenuSystem &Engine::menus() { return m_systemManager.getSystem<MenuSystem>(); }
LoadingScreen &Engine::loadingScreen() { return m_systemManager.getSystem<LoadingScreen>(); }
PlayerSettings &Engine::settings() { return m_systemManager.getSystem<PlayerSettings>(); }

void Engine::setGameName(std::string_view name) {
  m_systemManager.getSystem<SaveData>().setGameName(name);
  // A game that names itself in setup has the player's choices from its own save applied now (the engine applied those
  // of the default name before setup); before run() they are applied there
  if (m_app)
    m_systemManager.getSystem<PlayerSettings>().applySaved();
}
SaveData &Engine::saveData() { return m_systemManager.getSystem<SaveData>(); }

GameProgress &Engine::progress() { return m_systemManager.getSystem<GameProgress>(); }

SystemManager &Engine::getSystemManager() { return m_systemManager; }
ComponentManager &Engine::getComponentManager() { return m_componentManager; }
EntityManager &Engine::getEntityManager() { return m_entityManager; }

void Engine::registerSystems() {
  m_systemManager.insert<WindowSystem>(m_screenWidth, m_screenHeight);
  if (!m_systemManager.getSystem<WindowSystem>().ready()) {
    // Every system after this one needs the window or its OpenGL context: stop here with the reason already logged,
    // instead of crashing in the first of them
    LOG_E("[Engine] Cannot start without a window and an OpenGL 4.1 context; exiting");
    std::fflush(nullptr);
    std::exit(1);
  }
  m_systemManager.insert<StateSystem>();
  m_systemManager.insert<InputSystem>();
  m_systemManager.insert<TimeSystem>();
  m_systemManager.insert<ResourceSystem>(m_componentManager);
  m_systemManager.insert<RenderSystem>();
  m_systemManager.insert<TransformSystem>();
  m_systemManager.getSystem<TransformSystem>().setEntityManager(m_entityManager);
  m_systemManager.insert<CameraSystem>(m_componentManager, m_systemManager.getSystem<InputSystem>());
  m_systemManager.insert<LightSystem>();
  m_systemManager.insert<SceneSystem>(m_entityManager, m_componentManager, m_systemManager);
  m_systemManager.insert<SceneSerializer>(m_entityManager, m_componentManager, m_systemManager);
  m_systemManager.getSystem<SceneSerializer>().setCollisionLayers(m_layers);
  m_systemManager.insert<ParticleSystem>(m_componentManager);
  m_systemManager.insert<TrailSystem>(m_componentManager);
  m_systemManager.insert<CollisionSystem>(m_layers);
  m_systemManager.insert<PhysicsSystem>(m_componentManager, m_systemManager.getSystem<ResourceSystem>(),
                                        m_systemManager.getSystem<TransformSystem>(), m_layers);
  m_systemManager.getSystem<PhysicsSystem>().setInterpolation(true);
  m_systemManager.getSystem<RenderSystem>().setFarShadowsEveryOther(true);
  m_systemManager.insert<NavigationSystem>(m_systemManager.getSystem<PhysicsSystem>(), m_componentManager);
  m_systemManager.insert<AnimationSystem>(m_componentManager, m_systemManager.getSystem<ResourceSystem>());
  m_systemManager.getSystem<TransformSystem>().setAnimationSystems(m_systemManager.getSystem<ResourceSystem>(),
                                                                   m_systemManager.getSystem<AnimationSystem>());
  // Foot IK finds the ground with a ray through the physics world: not through the character itself, a trigger or a
  // ragdoll
  m_systemManager.getSystem<AnimationSystem>().setGroundProbe(
      [this](const glm::vec3 *origins, size_t count, float distance, Entity ignore, AnimationSystem::GroundHit *hits) {
        QueryOptions options;
        options.layerMask = CollisionLayers::kAllLayers & ~(1u << m_layers.resolve("ragdoll"));
        options.accept = [this, ignore](Entity entity) {
          const RigidBody *body = m_componentManager.tryGet<RigidBody>(entity);
          return entity != ignore && !(body && body->sensor);
        };
        std::optional<RayHit> found[AnimationSystem::kGroundRays];
        count = std::min(count, AnimationSystem::kGroundRays);
        m_systemManager.getSystem<PhysicsSystem>().raycastGroup(origins, count, glm::vec3(0.0f, -1.0f, 0.0f), distance,
                                                                options, found);
        for (size_t i = 0; i < count; ++i)
          if (found[i])
            hits[i] = {true, found[i]->point, found[i]->normal};
      });
  m_systemManager.insert<RagdollSystem>(
      m_componentManager, m_systemManager.getSystem<ResourceSystem>(), m_systemManager.getSystem<PhysicsSystem>(),
      m_systemManager.getSystem<AnimationSystem>(), m_systemManager.getSystem<TransformSystem>());
  m_systemManager.insert<ScriptSystem>(*this);
  // What an entity's script opened goes with it
  m_systemManager.getSystem<SceneSystem>().setOnDestroy([this](Entity entity) { scripts().entityDestroyed(entity); });
  m_systemManager.insert<StreamingSystem>(*this);
  m_systemManager.insert<AudioSystem>(m_componentManager);
  m_systemManager.insert<GameUISystem>(m_systemManager.getSystem<WindowSystem>().getWindow());
  m_systemManager.insert<SaveData>();
  m_systemManager.insert<GameProgress>(m_systemManager.getSystem<SaveData>());
  m_systemManager.insert<PlayerSettings>(*this);
  m_systemManager.insert<MenuSystem>(*this);
  m_systemManager.insert<LoadingScreen>(*this);
  m_systemManager.insert<EditorUISystem>(m_systemManager.getSystem<WindowSystem>().getWindow(),
                                         m_systemManager.getSystem<WindowSystem>().getContext());
}

void Engine::updateAreaEnvironment() {
  auto &renderSystem = m_systemManager.getSystem<RenderSystem>();
  auto &audioSystem = m_systemManager.getSystem<AudioSystem>();
  const EntityManager::Scene *active = m_entityManager.findScene(m_entityManager.activeScene());
  if (!active || active->world.areas.empty()) {
    renderSystem.setAreaEnvironment({});
    if (m_areaMusicHandle != 0) {
      audioSystem.popMusic(m_areaMusicHandle, m_areaMusicFade);
      m_areaMusicHandle = 0;
      m_areaMusicPath.clear();
    }
    return;
  }

  glm::vec3 point(0.0f);
  bool hasPoint = false;
  if (m_playMode != PlayMode::Editing) {
    auto &streaming = m_systemManager.getSystem<StreamingSystem>();
    if (streaming.isActive())
      hasPoint = streaming.focusPosition(point);
  }
  if (!hasPoint) {
    if (const Camera *cam = getActiveCamera()) {
      point = cam->position;
      hasPoint = true;
    }
  }

  const ResolvedAreaEnvironment env =
      hasPoint ? evaluateAreaEnvironment(active->world, point) : ResolvedAreaEnvironment{};
  renderSystem.setAreaEnvironment(env);

  if (m_playMode == PlayMode::Running || m_playMode == PlayMode::Testing) {
    if (env.music != m_areaMusicPath) {
      if (m_areaMusicHandle != 0) {
        audioSystem.popMusic(m_areaMusicHandle, m_areaMusicFade);
        m_areaMusicHandle = 0;
      }
      m_areaMusicPath = env.music;
      m_areaMusicFade = env.musicFade;
      if (!env.music.empty()) {
        MusicOptions opts;
        opts.priority = 10 + env.musicPriority;
        opts.volume = env.musicVolume;
        opts.fade = env.musicFade;
        m_areaMusicHandle = audioSystem.pushMusic(EngineConfig::resolveAsset(env.music), opts);
      }
    }
  } else if (m_playMode == PlayMode::Editing && m_areaMusicHandle != 0) {
    audioSystem.popMusic(m_areaMusicHandle, 0.2f);
    m_areaMusicHandle = 0;
    m_areaMusicPath.clear();
  }
}

bool Engine::loadResources() {
  auto &renderer = m_systemManager.getSystem<RenderSystem>().getRenderer();
  auto &windowSystem = m_systemManager.getSystem<WindowSystem>();
  auto &resourceSystem = m_systemManager.getSystem<ResourceSystem>();
  renderer.setRenderScale(m_windowConfig.renderScale); // before init: it makes the targets at that size
  renderer.setMsaa(m_graphicsConfig.msaa);             // ... and with that many samples
  renderer.setFxaa(m_graphicsConfig.fxaa);
  setTaa(m_graphicsConfig.taa);
  setTaaSharpness(m_graphicsConfig.taaSharpness);
  renderer.setFsr(m_graphicsConfig.fsr);
  renderer.setFsrSharpness(m_graphicsConfig.fsrSharpness);
  setDynamicResolution(m_graphicsConfig.dynamicResolution);
  renderer.init(windowSystem.getWindow());
  TextureProcessing::detectSupport();
  ShaderCache::detectSupport();

  uint32_t baseShader = resourceSystem.loadShader(EngineConfig::resolvePath(EngineConfig::SHADER_VERTEX),
                                                  EngineConfig::resolvePath(EngineConfig::SHADER_FRAGMENT));
  uint32_t shadowShader = resourceSystem.loadShader(EngineConfig::resolvePath(EngineConfig::SHADER_VERTEX_SHADOW),
                                                    EngineConfig::resolvePath(EngineConfig::SHADER_FRAGMENT_SHADOW));
  uint32_t particleShader =
      resourceSystem.loadShader(EngineConfig::resolvePath(EngineConfig::SHADER_VERTEX_PARTICLE),
                                EngineConfig::resolvePath(EngineConfig::SHADER_FRAGMENT_PARTICLE));
  const uint32_t trailShader =
      resourceSystem.loadShader(EngineConfig::resolvePath(EngineConfig::SHADER_VERTEX_TRAIL),
                                EngineConfig::resolvePath(EngineConfig::SHADER_FRAGMENT_TRAIL));
  uint32_t maskShader =
      resourceSystem.loadShader(EngineConfig::resolvePath(EngineConfig::SHADER_VERTEX),
                                EngineConfig::resolvePath(EngineConfig::SHADER_FRAGMENT), "#define ALPHA_MASK\n");
  const uint32_t terrainShadow =
      resourceSystem.loadShader(EngineConfig::resolvePath(EngineConfig::SHADER_VERTEX),
                                EngineConfig::resolvePath(EngineConfig::SHADER_FRAGMENT_SHADOW), "#define TERRAIN\n");
  auto fullscreen = [&](const char *fragment) {
    return resourceSystem.loadShader(EngineConfig::resolvePath(EngineConfig::SHADER_VERTEX_FULLSCREEN),
                                     EngineConfig::resolvePath(fragment));
  };
  uint32_t tonemap = fullscreen(EngineConfig::SHADER_FRAGMENT_TONEMAP);
  uint32_t bloomDownsample = fullscreen(EngineConfig::SHADER_FRAGMENT_BLOOM_DOWNSAMPLE);
  uint32_t bloomUpsample = fullscreen(EngineConfig::SHADER_FRAGMENT_BLOOM_UPSAMPLE);
  uint32_t composite = fullscreen(EngineConfig::SHADER_FRAGMENT_COMPOSITE);
  uint32_t fxaa = fullscreen(EngineConfig::SHADER_FRAGMENT_FXAA);
  uint32_t fsrEasu = fullscreen(EngineConfig::SHADER_FRAGMENT_FSR_EASU);
  uint32_t fsrRcas = fullscreen(EngineConfig::SHADER_FRAGMENT_FSR_RCAS);
  uint32_t skybox = resourceSystem.loadShader(EngineConfig::resolvePath(EngineConfig::SHADER_VERTEX_SKYBOX),
                                              EngineConfig::resolvePath(EngineConfig::SHADER_FRAGMENT_SKYBOX));
  uint32_t editorGrid = resourceSystem.loadShader(EngineConfig::resolvePath(EngineConfig::SHADER_VERTEX_EDITOR_GRID),
                                                  EngineConfig::resolvePath(EngineConfig::SHADER_FRAGMENT_EDITOR_GRID));
  if (!baseShader || !shadowShader || !particleShader || !maskShader || !tonemap || !bloomDownsample ||
      !bloomUpsample || !composite || !fxaa || !fsrEasu || !fsrRcas || !skybox || !editorGrid || !terrainShadow ||
      !trailShader) {
    LOG_E("[Engine] Failed to load shaders.");
    return false;
  }

  m_baseShaderHandle = baseShader;
  resourceSystem.setMaskVariant(baseShader, maskShader);
  resourceSystem.initLitVariants(baseShader, maskShader);
  resourceSystem.getMaterial(0).setShaderHandle(baseShader);
  m_systemManager.getSystem<RenderSystem>().setShadowShaderHandle(shadowShader);
  m_systemManager.getSystem<RenderSystem>().setPostProcessShaders(tonemap, bloomDownsample, bloomUpsample, composite);
  m_systemManager.getSystem<RenderSystem>().setAntialiasingShaders(fxaa, fsrEasu, fsrRcas);
  m_systemManager.getSystem<RenderSystem>().setSkyboxShader(skybox);
  m_systemManager.getSystem<RenderSystem>().setTerrainShadowShader(terrainShadow);
  m_systemManager.getSystem<RenderSystem>().decals().setPoses(
      [this](Entity entity) { return m_systemManager.getSystem<AnimationSystem>().getJointMatrices(entity); });
  m_systemManager.getSystem<RenderSystem>().setEditorGridShader(editorGrid);
  m_systemManager.getSystem<RenderSystem>().setEntityManager(&m_entityManager);

  auto &particleSystem = m_systemManager.getSystem<ParticleSystem>();
  particleSystem.setShaderHandle(particleShader);
  m_systemManager.getSystem<TrailSystem>().setShaderHandle(trailShader);

  resourceSystem.logShaderCompileStats();
  return true;
}
