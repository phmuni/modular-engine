#pragma once
// The editor's asset browser: the project's assets/ folder as a folder view with breadcrumbs, filtered by kind and by
// a search box, from which assets are dragged into the scene or opened. It only lists and draws; what an asset
// does when dropped or opened is the editor's (EditorUISystem).
//
// The folder is listed again when asked (Refresh, reveal), when the window gets focus back, and every few seconds
// while the panel is open, spaced out by how long the last listing took, so a big project is not scanned often.
// Nothing is read while the panel is not drawn.

#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

class AssetBrowser {
public:
  enum class Kind {
    Folder,
    Model,
    Prefab,
    Scene,
    Sound,
    Script,
    Shader,
    Material,
    Texture,
    UI,
    Animator,
    Behavior,
    Other
  };

  // What the user did that the editor has to carry out
  struct Event {
    enum class Type {
      None,
      Open,
      SelectInstances,
      CreateMaterial,
      CreateShaderGraph,
      CreateUi,
      CreateBehavior,
      Extract, // a model, or one material of it (modelMaterialOf)
      CreateMaterialFromTextureSet
    } type = Type::None;
    std::string path; // relative to the assets folder, e.g. "prefabs/coin.json"
    Kind kind = Kind::Other;
  };

  // The drag and drop payload type; the data is the path, as above
  static constexpr const char *kPayload = "ASSET";

  // From the path relative to the assets folder: the folder a file is in (prefabs/, scenes/ and animators/ hold JSON)
  // and its extension decide
  static Kind classify(const std::string &relativePath);
  static const char *kindName(Kind kind);
  // Every file of a kind in the asset folders (the game's and the examples'), relative to the assets folder, sorted;
  // a full walk of the folders, so call it when asked (a list opening), not every frame
  static std::vector<std::string> listFiles(Kind kind);
  // A material inside a model, as the panel names one ("models/tree/oak.glb#1": the index is the model file's). It is
  // a Material to classify(), and what it is dropped on gives it a file (MaterialFiles::assign).
  struct ModelMaterial {
    std::string model;
    int index = -1;
  };
  static std::string modelMaterialPath(const std::string &model, int index) {
    return model + "#" + std::to_string(index);
  }
  static std::optional<ModelMaterial> modelMaterialOf(const std::string &path);
  // The assets folder on disk, as the engine's asset path rule resolves it
  static std::string rootPath();
  // A file:// URL for a path (a native path is not a URL: C:\x\y on Windows)
  static std::string fileUrl(const std::string &path);
  // Shows the file's folder in the system's file manager
  static void revealInFileManager(const std::string &absolutePath);

  // Draws the contents of the panel inside the window the caller began. `appFocused`: the window has the keyboard
  // focus (a rising edge lists the folder again).
  Event draw(bool appFocused);
  // Draws a material's icon (`side` across) at the start of its row, a file's or a model's; empty: no icons
  std::function<void(const std::string &relativePath, float side)> materialIcon;
  // The materials of a model whose row is open, or nothing while it is being read; empty: models do not open
  struct MaterialName {
    int index = -1;
    std::string name;
  };
  std::function<std::optional<std::vector<MaterialName>>(const std::string &model)> modelMaterials;
  // Opens a model's row, listing its materials below it, or closes it
  void setOpen(const std::string &model, bool open);
  // Goes to the file's folder and selects it, with no search or kind filter in the way
  void reveal(const std::string &relativePath);
  void refresh() { m_dirty = true; }
  // The folder being looked at, relative to the assets folder ("" for the top): where files dropped on the window go
  const std::string &currentFolder() const { return m_folder; }
  // The paths the panel lists in `folder` with a Kind shown alone (`filter`, -1 for all) and a search, as it would draw
  // them, the materials of the open models included (for tests)
  std::vector<std::string> shownRows(const std::string &folder, int filter, const std::string &search = "");

private:
  struct Entry {
    std::string path;   // relative to the assets folder, with '/'
    std::string name;   // the last part of it
    std::string folder; // the part before the name, "" at the top
    Kind kind = Kind::Other;
  };

  std::vector<Entry> m_entries; // everything, folders first inside each folder
  bool m_scanned = false;
  bool m_dirty = true;
  bool m_wasFocused = true;
  double m_lastScanTime = -1000.0;
  double m_scanSeconds = 0.0;
  unsigned m_generation = 0; // changes with each listing, to rebuild the shown rows

  std::string m_folder; // being looked at, "" for the top
  int m_filter = -1;    // a Kind shown alone; -1: all
  char m_search[128] = "";
  std::string m_selected; // path of the highlighted row
  std::string m_scrollTo; // path to bring into view next frame

  // The rows shown: rebuilt when the folder, the filter, the search or the listing changes
  struct Row {
    int entry = 0;
    int material = -1; // one of an open model's, in its list; -1: the entry itself
  };
  std::vector<Row> m_rows;
  size_t m_shownFiles = 0; // the rows that are entries
  std::string m_rowsFolder, m_rowsSearch;
  int m_rowsFilter = -2;
  unsigned m_rowsGeneration = 0;
  // The open models, with their materials once they were read
  struct OpenModel {
    bool read = false;
    std::vector<MaterialName> materials;
  };
  std::unordered_map<std::string, OpenModel> m_open;

  void scan();
  void rebuildRows();
  void readOpenModels();
  std::string pathOf(const Row &row) const;
  void drawRow(int index, Event &event);
  void drawMaterialRow(const Entry &model, const MaterialName &material, Event &event);
  void drawArrow(const Entry &model);
};
