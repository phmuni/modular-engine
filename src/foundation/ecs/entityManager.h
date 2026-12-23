#pragma once

#include <cstddef>
#include <glm/vec3.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using Entity = int;

// How an area of a scene loads: with the scene (never streamed out), by distance from the focus, or only when a script
// asks for it (streaming.load / streaming.unload).
enum class AreaLoadMode { Always, Distance, Script };
const char *areaLoadModeName(AreaLoadMode mode);
std::optional<AreaLoadMode> areaLoadModeFromName(std::string_view name);

// Per-area environment overrides (sky color, ambient/IBL, fog, sun, music) blended smoothly as the focus/camera enters
// the area's bounds. Only written to the scene file when `enabled` is true.
struct AreaEnvironment {
  bool enabled = false;
  float blendDistance = 8.0f; // world units outside bounds where blending begins (0 = instant at box edge)
  int priority = 0;           // higher priority wins when two area boxes overlap

  bool overrideSkyColor = false;
  glm::vec3 skyColor{0.0f};

  bool overrideSky = false;
  std::string skyPath; // relative to assets/, e.g. "textures/snow_sky.hdr"
  float skyIntensity = 1.0f;
  float skyRotation = 0.0f; // degrees around +Y

  bool overrideAmbient = false;
  glm::vec3 ambientColor{1.0f};
  float ambientIntensity = 0.0f;
  float environmentIntensity = 1.0f;

  bool overrideFog = false;
  bool fogEnabled = true;
  int fogMode = 0; // 0 = Linear, 1 = Exponential
  glm::vec3 fogColor{0.5f, 0.6f, 0.7f};
  float fogStart = 10.0f;
  float fogFinish = 100.0f;
  float fogDensity = 0.02f;

  bool overrideSun = false;
  glm::vec3 sunColor{1.0f};
  float sunIntensity = 1.0f;
  glm::vec3 sunDirection{-0.3f, -1.0f, -0.3f};
  bool sunShadows = true; // used when the scene has no directional light of its own

  bool overrideMusic = false;
  std::string music; // relative to assets/, e.g. "sounds/dungeon.ogg"
  float musicVolume = 1.0f;
  float musicFade = 1.5f;

  bool operator==(const AreaEnvironment &o) const {
    return enabled == o.enabled && blendDistance == o.blendDistance && priority == o.priority &&
           overrideSkyColor == o.overrideSkyColor && skyColor == o.skyColor && overrideSky == o.overrideSky &&
           skyPath == o.skyPath && skyIntensity == o.skyIntensity && skyRotation == o.skyRotation &&
           overrideAmbient == o.overrideAmbient && ambientColor == o.ambientColor &&
           ambientIntensity == o.ambientIntensity && environmentIntensity == o.environmentIntensity &&
           overrideFog == o.overrideFog && fogEnabled == o.fogEnabled && fogMode == o.fogMode &&
           fogColor == o.fogColor && fogStart == o.fogStart && fogFinish == o.fogFinish && fogDensity == o.fogDensity &&
           overrideSun == o.overrideSun && sunColor == o.sunColor && sunIntensity == o.sunIntensity &&
           sunDirection == o.sunDirection && sunShadows == o.sunShadows && overrideMusic == o.overrideMusic &&
           music == o.music && musicVolume == o.musicVolume && musicFade == o.musicFade;
  }
  bool operator!=(const AreaEnvironment &o) const { return !(*this == o); }
};

// One area listed in a scene file (format version 3).
struct SceneArea {
  std::string scene; // as the scene file spells it
  AreaLoadMode load = AreaLoadMode::Distance;
  bool hasBounds = false;
  glm::vec3 min{0.0f}, max{0.0f};
  float loadDistance = -1.0f, unloadDistance = -1.0f;
  bool ownDistances = false;
  bool ownLoadDistance = false;
  bool ownUnloadDistance = false;
  bool autoBounds = false;
  float margin = 2.0f;
  AreaEnvironment environment;
  bool operator==(const SceneArea &other) const {
    return scene == other.scene && load == other.load && hasBounds == other.hasBounds && min == other.min &&
           max == other.max && loadDistance == other.loadDistance && unloadDistance == other.unloadDistance &&
           ownDistances == other.ownDistances && ownLoadDistance == other.ownLoadDistance &&
           ownUnloadDistance == other.ownUnloadDistance && autoBounds == other.autoBounds && margin == other.margin &&
           environment == other.environment;
  }
  bool operator!=(const SceneArea &other) const { return !(*this == other); }
};

// A scene's streaming areas and focus (EngineEditing::sceneWorld). In format version 3, areas live directly in the
// scene file; `world` is kept only for legacy v2 scenes whose world file was not yet folded in or failed to read.
struct SceneWorld {
  std::string world; // legacy v2 world file path (empty for v3 scenes)
  std::string focus;
  float loadDistance = -1.0f, unloadDistance = -1.0f;
  std::vector<SceneArea> areas;
  bool hasStreaming() const { return !world.empty() || !areas.empty(); }
  bool operator==(const SceneWorld &other) const {
    return world == other.world && focus == other.focus && loadDistance == other.loadDistance &&
           unloadDistance == other.unloadDistance && areas == other.areas;
  }
  bool operator!=(const SceneWorld &other) const { return !(*this == other); }
};

class EntityManager {
public:
  // An open scene file (or the Game layer). `path` is as it was asked for (empty: no file yet), `key` the same file
  // however it is spelled (resolved, normalized), to tell whether two paths are one file. `id` never repeats. `world`
  // is what the scene file says about its areas and focus (only the active scene's is in effect). `kind` is "area"
  // for an area file, empty for a scene or game file.
  struct Scene {
    int id = -1;
    std::string path;
    std::string key;
    SceneWorld world;
    std::string kind;
  };

private:
  Entity m_nextEntity = 0;
  std::unordered_set<Entity> m_activeEntities;
  // Entities the game made while it ran (see GameEntity::isRuntime); the rest belong to the scene or Game layer. Copied
  // with the manager, so undo and redo keep who is who.
  std::unordered_set<Entity> m_runtimeEntities;
  bool m_creatingRuntime = true; // not part of what restore() puts back: it says who is creating now

  // Open scenes of the current place (the active scene and its loaded areas). Copied with the manager, so Play/Stop
  // and undo keep who belongs where. Runtime entities are in none.
  std::vector<Scene> m_scenes; // in the order they were opened
  // The Game layer slot (entities that survive loadScene: player, camera, HUD, managers). Not part of m_scenes.
  std::optional<Scene> m_gameScene;
  std::unordered_map<Entity, int> m_sceneOf;
  int m_activeScene = -1;
  int m_nextScene = 0;
  int m_creatingInto = -1; // not restored: the scene the entities being created go to (-1: the active one)

public:
  Entity createEntity();
  void destroyEntity(Entity entity);
  // Puts back the entities `saved` had. Numbers handed out since stay taken, so an entity that existed only in
  // between never shares its number with a later one (per-entity state kept elsewhere, like a script's fields,
  // would mistake the new one for it). Which scene each belongs to comes back too; with `wholeScenes` so does the
  // set of open scenes (their files, the Game layer, and which is active), without it (undo and redo: those do not
  // change by editing) only who belongs to which.
  void restore(const EntityManager &saved, bool wholeScenes = true);

  // Whether the entities created from now on are the game's (true at first) or the scene's: the editor and scene
  // loading turn it off around what they create.
  void setCreatingRuntime(bool runtime) { m_creatingRuntime = runtime; }
  bool creatingRuntime() const { return m_creatingRuntime; }
  bool isRuntime(Entity entity) const { return m_runtimeEntities.count(entity) > 0; }
  const std::unordered_set<Entity> &runtimeEntities() const { return m_runtimeEntities; }

  // Scenes of the place. Entities created while creatingRuntime() is off go to the scene being created into
  // (setCreatingInto) or else the active one; with none open an untitled one (no file) is opened for them.
  const std::vector<Scene> &scenes() const { return m_scenes; }
  const Scene *findScene(int id) const;
  int findSceneByKey(const std::string &key) const;    // place scenes only (-1 if not open)
  int findAnySceneByKey(const std::string &key) const; // place scenes and Game layer (-1 if not open)
  int activeScene() const { return m_activeScene; }
  void setActiveScene(int id);                      // ignored if not an open place scene
  int openScene(std::string path, std::string key); // makes it the active one when it is the first
  void setScenePath(int id, std::string path, std::string key);
  void setSceneWorld(int id, SceneWorld world); // ignored if not open
  void setSceneKind(int id, std::string kind);  // ignored if not open
  // Forgets the scene; its entities are not destroyed (SceneSerializer::unloadScene does), they just belong to none.
  // The active one moves to the first still open.
  void closeScene(int id);
  // Closes all place scenes (leaves the Game layer alone).
  void closeAllScenes();

  // The Game layer slot (survives loadScene; reset on Stop like everything else).
  const Scene *gameScene() const { return m_gameScene ? &*m_gameScene : nullptr; }
  int gameSceneId() const { return m_gameScene ? m_gameScene->id : -1; }
  bool isInGame(Entity entity) const;
  int openGameScene(std::string path, std::string key);
  void closeGameScene();

  int sceneOf(Entity entity) const;
  // True when the entity belongs to a loaded area (not the active scene, not the Game layer, not a runtime entity).
  bool isAreaEntity(Entity entity) const {
    const int scene = sceneOf(entity);
    return scene != -1 && scene != m_activeScene && scene != gameSceneId();
  }
  void setSceneOf(Entity entity, int id);
  std::vector<Entity> entitiesOf(int id) const; // ascending
  void setCreatingInto(int id) { m_creatingInto = id; }

  bool isAlive(Entity entity) const { return m_activeEntities.count(entity) > 0; }
  std::size_t count() const { return m_activeEntities.size(); }
  const std::unordered_set<Entity> &entities() const { return m_activeEntities; }
};
