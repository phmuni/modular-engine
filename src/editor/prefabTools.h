#pragma once
// Prefabs in the editor: the section of Properties for an instance (its file, what it changed, Apply / Revert / Unpack)
// and Save as Prefab, which asks for a name, and before an existing file is replaced.

#include "foundation/ecs/entityManager.h"
#include <string>
#include <vector>

class ComponentManager;
class EditorUISystem;
class Engine;
class SystemManager;

class PrefabTools {
public:
  explicit PrefabTools(EditorUISystem &editor) : m_editor(editor) {}

  static constexpr const char *kFolder = "../assets/prefabs/";
  void askSave(Engine &engine, Entity entity); // the dialog, its name suggested from the entity's
  const char *suggestedName() const { return m_save.name; }
  // Writes `file` (a plain name, as sceneFiles::fileName gives) in assets/prefabs and links the entity to it, unless it
  // is a part of another instance (then only written). False if it could not be written
  static bool save(Engine &engine, Entity entity, const std::string &file);
  void drawSaveDialog(Engine &engine);

  // In Properties, for an entity of an instance; nothing for the others
  void drawInstance(SystemManager &systemManager, ComponentManager &componentManager, Entity entity);
  void forgetDead(const EntityManager &entityManager);

private:
  EditorUISystem &m_editor;

  struct SaveDialog {
    bool request = false;
    Entity entity = -1;
    char name[128] = "";
    std::string overwrite; // the file asked about, "" while not asking
    std::string error;
    bool testing = false; // engine.editing().isTesting() when opened: Play or Stop meanwhile closes it
  } m_save;

  Entity m_overrideRoot = -1; // the instance m_overrides lists
  double m_overrideTime = kNever;
  std::vector<std::string> m_overrides; // what it changed from the file, looked up twice a second
  static constexpr double kNever = -1000.0;
};
