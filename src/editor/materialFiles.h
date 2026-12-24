#pragma once
// Material files and texture sets, for the Model section of the Properties panel: the files edited and not saved yet,
// writing a part's material to a file, giving a part a whole set of textures, and the two dialogs that ask for a file's
// name and which of a folder's sets to use.

#include "editor/assetHistory.h"
#include "foundation/ecs/entityManager.h"
#include "systems/render/textureSets.h"
#include <string>
#include <unordered_set>
#include <vector>

class AssetBrowser;
class EditorUISystem;
class Engine;
class ResourceSystem;

class MaterialFiles {
public:
  MaterialFiles(EditorUISystem &editor, AssetHistory &history, AssetBrowser &assets)
      : m_editor(editor), m_history(history), m_assets(assets) {}

  // Files edited in the inspector and not saved yet
  bool dirty(const std::string &file) const { return m_dirty.count(file) > 0; }
  void setDirty(const std::string &file, bool dirty);
  const std::unordered_set<std::string> &dirtyFiles() const { return m_dirty; }
  bool saveDirty(Engine &engine); // false if one could not be written

  // The start of an undo step for an edit to a material file, with the file's material as it is now
  AssetHistory::Step step(ResourceSystem &resourceSystem, const std::string &file) const;
  // Gives a part (-1: every one) the material of an asset, as one undo step: a material file, or a material inside a
  // model (AssetBrowser::ModelMaterial), which gets a file of its own first if it has none (extractMaterial). False,
  // with a message, when it could not.
  bool assign(Engine &engine, Entity entity, int part, const std::string &asset);
  // Writes a part's current material to a new file under `folder` and assigns that file to the part; its path, or ""
  // when it could not. Textures inside the model become files beside it, which the material file names.
  static std::string savePart(Engine &engine, Entity entity, int part, const std::string &name,
                              const std::string &folder);
  void applyTextureSet(Engine &engine, Entity entity, int part, const TextureSet &set);

  // The dialogs
  void askSave(Entity entity, int part, const std::string &suggestedName);
  void askTextureSet(Entity entity, int part, std::vector<TextureSet> sets);
  void draw(Engine &engine);

private:
  void drawSaveDialog(Engine &engine);
  void drawTextureSetPicker(Engine &engine);

  EditorUISystem &m_editor;
  AssetHistory &m_history;
  AssetBrowser &m_assets;
  std::unordered_set<std::string> m_dirty;
  struct {
    bool request = false;
    Entity entity = -1;
    int part = -1;
    char name[128] = "";
    std::string error;
  } m_save;
  struct {
    bool request = false;
    Entity entity = -1;
    int part = -1;
    std::vector<TextureSet> sets;
  } m_picker;
};
