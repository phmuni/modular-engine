#pragma once
// A document of the UI shown on its own, drawn into a texture: what the editor's UI window works on. It is laid out and
// drawn by RmlUi, like in the game, in a context of its own that no input reaches.
//
// The document comes as text, with the style sheets edited with it, so nothing has to be saved to be seen. There is no
// game to fill it in: a data model's text shows the name of what goes there, a data-for shows a few lines, and nothing
// is hidden by a data-if (the editor says what is).

#include "gpu/owned.h"
#include "systems/ui/uiSource.h"
#include <functional>
#include <glm/glm.hpp>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace Rml {
class Context;
class Element;
class ElementDocument;
} // namespace Rml

class UiFiles;
class UiLog;
class UiRenderer;

class UiPreview {
public:
  struct Files {
    std::string url;                          // where the document is, for what it links
    std::map<std::string, std::string> texts; // those edited, by their path on the disk, over what the disk has
  };
  // What a text of a data model ("labels.shadows") shows; empty for its name
  using Sample = std::function<std::string(const std::string &expression)>;

  UiPreview(UiFiles &files, UiLog &log);
  ~UiPreview();
  UiPreview(const UiPreview &) = delete;
  UiPreview &operator=(const UiPreview &) = delete;

  // Shows a document in place of the last one. False if RmlUi cannot read it.
  bool load(const uiSource::Document &document, const Files &files, const Sample &sample = {});
  void clear();
  Rml::ElementDocument *document() const { return m_document; }
  // What RmlUi said about the document loaded, a line each
  const std::vector<std::string> &problems() const { return m_problems; }

  // Its size in pixels, how many of them a dp is, and what is behind it. Laid out again at once.
  void setView(glm::ivec2 size, float density, const glm::vec3 &background);
  glm::ivec2 size() const { return m_size; }
  float density() const { return m_density; }
  void layout();
  // Outside any pass. Its rows go up, like every target's.
  gpu::Texture draw();

  // What an element of the document (its number in uiSource::Document) is on the screen: one, more in a data-for, none
  // in the head. Good until the next load().
  const std::vector<Rml::Element *> &elements(int number) const;
  Rml::Element *element(int number) const; // the first; null for none
  // The border box of an element, from the top left corner; false if it is not shown
  static bool box(Rml::Element &element, glm::vec2 &low, glm::vec2 &high);
  // The one on top at a point; -1 for none
  int at(glm::vec2 point) const;

  // The text RmlUi is given: each element says its number, and the data model's parts are filled in
  static std::string prepared(const uiSource::Document &document, const Sample &sample);

private:
  UiFiles &m_files;
  UiLog &m_log;
  std::unique_ptr<UiRenderer> m_renderer;
  Rml::Context *m_context = nullptr;
  Rml::ElementDocument *m_document = nullptr;
  std::vector<std::vector<Rml::Element *>> m_elements;
  std::vector<std::string> m_problems;
  gpu::OwnedTexture m_texture;
  glm::ivec2 m_size{1280, 720};
  float m_density = 1.0f;
  glm::vec3 m_background{0.1f};
};
