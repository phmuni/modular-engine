#pragma once
// Camera system for managing active camera, view/projection matrices, and input-based movement.

#include "components/camera.h"
#include "components/cameraRig.h"
#include "foundation/ecs/componentManager.h"
#include "foundation/ecs/systemManager.h"
#include "systems/app/inputSystem.h"
#include <optional>
#include <utility>
#include <vector>

class CameraSystem : public BaseSystem {

public:
  CameraSystem(ComponentManager &cm, InputSystem &in) : m_componentManager(cm), m_input(in), m_activeCamera(-1) {}

  void update(float deltaTime, SystemManager &systemManager);
  // Moves the active camera along with its CameraRig, if it has one (see components/cameraRig.h). After physics and the
  // game's update, so the camera sees where things ended up this frame. `deltaTime` is game time: 0 while the game
  // stands still, and the rig then just places the camera (no smoothing, no orbiting), so edits show in the editor.
  void updateRigs(float deltaTime, SystemManager &systemManager);
  // A game placed the camera itself this frame (GameCamera::lookAt): the rig leaves it alone for the frame
  void noteManualPlacement() { m_manualPlacement = true; }
  void updateFrontVector(Camera &cam);

  // Where the editor has the camera: the game is frozen for editing (Edit) and the editor is shown. There the camera
  // flies by the right mouse button held in the view (see InputSystem::isEditorFlying) or the cursor lock. What flies
  // is a view of the editor's own: the scene's Camera stays where the game has it, and is what is seen again once the
  // game runs (Play, Resume), or by lookThrough.
  void setEditorNavigation(bool editing, bool editorShown);
  // The camera the picture is seen with: the editor's own view once it was moved there, else the active one. Null
  // without either.
  const Camera *viewCamera() const;
  // The same for the editor to move: while editing its own view, which starts from where the picture is seen now;
  // otherwise the active camera's component.
  Camera *movableView();
  // Another number is another view, whose earlier frames say nothing about this one
  Entity viewId() const { return ownView() ? kOwnViewId : m_activeCamera; }
  bool editorHasOwnView() const { return ownView() != nullptr; }
  // The editor sees what this camera sees, until it flies away from there
  void lookThrough(Entity camera);
  // The other way around: puts a camera where the picture is seen from, looking the same way
  void alignWithView(Entity camera);
  // Kept across Play and Stop by EngineEditing; nothing: the active camera's view
  const std::optional<Camera> &editorView() const { return m_ownView; }
  void setEditorView(std::optional<Camera> view) { m_ownView = std::move(view); }
  // How the editor's own view flies and sees, 0 for as the active camera does (the Settings panel, imgui.ini)
  struct ViewSettings {
    float speed = 0.0f, sensitivity = 0.0f, fov = 0.0f;
  };
  ViewSettings viewSettings;

  // Whether the camera can be flown by hand now: in the editor as above, or with the free camera on (Settings)
  bool canNavigate(const StateSystem &state) const;
  // The camera is being flown by hand this frame (locked cursor or right button): the editor keeps its shortcuts quiet
  bool isNavigating() const { return m_navigating; }
  // The editor moved something by hand (a gizmo drag): like flying the camera, the rig stays off until the game runs
  // again, or a camera following the dragged entity would move with it and carry it further under the cursor
  void editorTookCamera() { m_editorOverridesRig = m_editorOverridesRig || (m_editing && m_editorShown); }
  // Scroll while flying changes this: a multiplier on the camera's move speed
  float getFlySpeedScale() const { return m_flySpeedScale; }

  // Shakes the view of the active camera: turned up to `degrees` (all of them together, kMostShake at most) and dying
  // away over `seconds`. Only what is seen turns, by the view matrix: the Camera component, where it is and what
  // follows it are not touched. `frequency` is about how many times a second it changes direction.
  void shake(float degrees, float seconds, float frequency);
  void stopShakes();
  void updateShakes(float seconds);          // real ones: see Engine::update
  static constexpr float kMostShake = 15.0f; // degrees

  glm::mat4 getViewMatrix(const Camera &cam) const;
  glm::mat4 getProjectionMatrix(const Camera &cam) const;
  // The aspect ratio of the picture the game is drawn in when it is not the whole window (the editor's Game panel):
  // projections use it instead of the camera's own. 0 goes back to the camera's.
  void setViewAspect(float aspect) { m_viewAspect = aspect; }
  float viewAspect() const { return m_viewAspect; }

  // Lock-on (see CameraRig): of the active camera's rig. lockOn(-1) picks the target as CameraRig says, lockOn(e)
  // takes that one (no tag or range needed); both return the target, -1 when there is none (or no rig following
  // anything). switchLockTarget goes to the next candidate left (direction < 0) or right of the current one.
  Entity lockOn(Entity target, SystemManager &systemManager);
  void unlock();
  Entity lockTarget() const;
  bool switchLockTarget(int direction, SystemManager &systemManager);
  // Changes of lock-on target since the last call: (the followed entity, the new target or -1), for the engine to tell
  // the game after the rigs moved
  // (either may be gone by then)
  std::vector<std::pair<Entity, Entity>> takeLockChanges() {
    std::vector<std::pair<Entity, Entity>> changes;
    changes.swap(m_lockChanges);
    return changes;
  }

  Entity getActiveCamera() const;
  void removeActiveCamera();
  void setActiveCamera(Entity newCamera);
  uint64_t activeCameraGeneration() const { return m_activeCameraGeneration; }

private:
  ComponentManager &m_componentManager;
  InputSystem &m_input;
  Entity m_activeCamera;
  uint64_t m_activeCameraGeneration = 0;
  bool m_manualPlacement = false;
  bool m_editing = false;
  bool m_editorShown = false;
  std::optional<Camera> m_ownView; // the editor's, in the world; seen only while editing with the editor shown
  static constexpr Entity kOwnViewId = -2;
  const Camera *ownView() const { return m_editing && m_editorShown && m_ownView ? &*m_ownView : nullptr; }
  void followLens();                 // what the own view takes from the active camera and `viewSettings`
  bool m_editorOverridesRig = false; // flown by hand in the editor: the rig stays off until the game runs again
  bool m_navigating = false;
  float m_flySpeedScale = 1.0f;
  float m_viewAspect = 0.0f;
  struct Shake {
    float degrees, seconds, frequency;
    float time = 0.0f;
  };
  std::vector<Shake> m_shakes;
  glm::vec3 m_shake{0.0f}; // the view's turn now, in radians: up and down, sideways, roll
  std::vector<std::pair<Entity, Entity>> m_lockChanges;

  CameraRig *activeRig() const;
  // The best target for `rig` (direction 0: nearest the middle of the screen; -1 / 1: the nearest one left / right of
  // the current target on screen), -1 for none
  Entity findLockTarget(const CameraRig &rig, int direction, SystemManager &systemManager) const;
  bool inSight(const CameraRig &rig, Entity target, SystemManager &systemManager) const;
  void setLock(CameraRig &rig, Entity target, bool byTag);
  void updateLock(CameraRig &rig, float deltaTime, SystemManager &systemManager);
  // How much of the way from `from` to `to` a camera goes before a wall, 1 for all of it
  float clearShare(const CameraRig &rig, const glm::vec3 &from, const glm::vec3 &to,
                   SystemManager &systemManager) const;

  // Finds the entity a rig follows by its name; false when there is none (yet)
  bool resolveRigTarget(CameraRig &rig, float deltaTime);
  void updateOrientation(Camera &cam);
  bool flyingFast() const; // Shift
  void updatePositionFromInput(Camera &cam, float deltaTime, const StateSystem &state);
  // Right button flight: along where the camera looks, W A S D, Q up, E/Ctrl down, Shift faster, wheel for speed
  void updateEditorFlight(Camera &cam, float deltaTime, const StateSystem &state);
};
