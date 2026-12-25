#include "systems/ui/uiPreview.h"

#include "rendering/fullscreen.h"
#include "systems/ui/uiFiles.h"
#include "systems/ui/uiRenderer.h"
#include <RmlUi/Core.h>
#include <algorithm>
#include <cctype>

namespace {
constexpr const char *kContext = "ui-preview";
constexpr const char *kNumber = "editor-element"; // the attribute that says which element of the text one is
constexpr int kLines = 3;                         // of a data-for

// What stands for "{{ expression }}": the sample's text, a text the expression chooses among, or the last name in it
std::string standIn(const std::string &expression, const UiPreview::Sample &sample) {
  if (sample)
    if (std::string text = sample(expression); !text.empty())
      return text;
  if (const size_t quote = expression.find('\''); quote != std::string::npos)
    if (const size_t close = expression.find('\'', quote + 1); close != std::string::npos && close > quote + 1)
      return expression.substr(quote + 1, close - quote - 1);
  size_t end = 0;
  const auto isName = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.'; };
  while (end < expression.size() && isName(expression[end]))
    ++end;
  const std::string name = expression.substr(0, end);
  return name.empty() ? "..." : name.substr(name.rfind('.') == std::string::npos ? 0 : name.rfind('.') + 1);
}

void appendText(std::string &out, std::string_view text, const UiPreview::Sample &sample) {
  while (!text.empty()) {
    const size_t open = text.find("{{");
    const size_t close = open == std::string_view::npos ? open : text.find("}}", open);
    out += text.substr(0, close == std::string_view::npos ? text.size() : open);
    if (close == std::string_view::npos)
      return;
    out += uiSource::encoded(standIn(uiSource::trimmed(text.substr(open + 2, close - open - 2)), sample));
    text.remove_prefix(close + 2);
  }
}

void appendElement(std::string &out, const uiSource::Document &document, int number, const UiPreview::Sample &sample) {
  const uiSource::Element &element = document[number];
  const std::string &text = document.text();
  const size_t tagEnd = element.open.begin + 1 + element.tag.size();
  std::string opening = text.substr(element.open.begin, tagEnd - element.open.begin) + " " + kNumber + "=\"" +
                        std::to_string(number) + "\"";
  size_t at = tagEnd;
  // There is no model to bind to, and RmlUi keeps what is inside a data-for for it instead of building it
  std::vector<uiSource::Range> dropped;
  for (const char *name : {"data-model", "data-for"})
    if (const uiSource::Attribute *found = element.find(name))
      dropped.push_back(found->whole);
  std::sort(dropped.begin(), dropped.end(), [](const auto &a, const auto &b) { return a.begin < b.begin; });
  for (const uiSource::Range &range : dropped) {
    opening += text.substr(at, range.begin - at);
    at = range.end;
  }
  opening += text.substr(at, element.open.end - at);
  if (element.tag == "head") {
    out += text.substr(element.whole.begin, element.whole.size());
    return;
  }
  for (int line = 0; line < (element.find("data-for") ? kLines : 1); ++line) {
    out += opening;
    size_t from = element.inner.begin;
    for (const int child : element.children) {
      appendText(out, std::string_view(text).substr(from, document[child].whole.begin - from), sample);
      appendElement(out, document, child, sample);
      from = document[child].whole.end;
    }
    appendText(out, std::string_view(text).substr(from, element.inner.end - from), sample);
    out += text.substr(element.inner.end, element.whole.end - element.inner.end);
  }
}

int numberOf(const Rml::Element &element) { return element.GetAttribute<int>(kNumber, -1); }

int topAt(Rml::Element &element, Rml::Vector2f point) {
  if (!element.IsVisible())
    return -1;
  // From the last drawn: what is placed on its own is over what is in the flow, and a z-index over both
  std::vector<std::pair<float, Rml::Element *>> children;
  for (int i = 0; i < element.GetNumChildren(); ++i) {
    Rml::Element *child = element.GetChild(i);
    const auto &style = child->GetComputedValues();
    const float z = style.z_index().type == Rml::Style::ZIndex::Auto ? 0.0f : style.z_index().value;
    children.emplace_back(style.position() == Rml::Style::Position::Static ? z : z + 0.5f, child);
  }
  std::stable_sort(children.begin(), children.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
  for (size_t i = children.size(); i > 0; --i)
    if (const int found = topAt(*children[i - 1].second, point); found >= 0)
      return found;
  Rml::Vector2f local = point;
  return numberOf(element) >= 0 && element.Project(local) && element.IsPointWithinElement(local) ? numberOf(element)
                                                                                                 : -1;
}
} // namespace

UiPreview::UiPreview(UiFiles &files, UiLog &log)
    : m_files(files), m_log(log), m_renderer(std::make_unique<UiRenderer>()) {
  if (m_renderer->isValid())
    m_context = Rml::CreateContext(kContext, Rml::Vector2i(m_size.x, m_size.y), m_renderer.get());
}

// RmlUi keeps using the renderer until it shuts down: the UI system does that first
UiPreview::~UiPreview() = default;

std::string UiPreview::prepared(const uiSource::Document &document, const Sample &sample) {
  std::string out;
  size_t from = 0;
  for (int i = 0; i < document.count(); ++i)
    if (document[i].parent < 0) {
      out += document.text().substr(from, document[i].whole.begin - from);
      appendElement(out, document, i, sample);
      from = document[i].whole.end;
    }
  return out;
}

void UiPreview::clear() {
  m_elements.clear();
  if (m_document)
    m_context->UnloadDocument(m_document);
  m_document = nullptr;
}

bool UiPreview::load(const uiSource::Document &document, const Files &files, const Sample &sample) {
  if (!m_context)
    return false;
  clear();
  m_problems.clear();
  m_log.taken = &m_problems;
  m_files.setTexts(files.texts);
  // Kept by RmlUi by path: neither the last text of a sheet for this one, nor this one's for the game
  Rml::Factory::ClearStyleSheetCache();
  Rml::Factory::ClearTemplateCache();
  m_document = m_context->LoadDocumentFromMemory(prepared(document, sample), files.url);
  Rml::Factory::ClearStyleSheetCache();
  Rml::Factory::ClearTemplateCache();
  m_files.setTexts({});
  if (m_document) {
    m_document->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
    m_elements.resize(static_cast<size_t>(document.count()));
    const auto add = [this](Rml::Element *element) {
      if (const int number = numberOf(*element); number >= 0 && number < static_cast<int>(m_elements.size()))
        m_elements[static_cast<size_t>(number)].push_back(element);
    };
    add(m_document);
    Rml::ElementList all;
    m_document->QuerySelectorAll(all, std::string("[") + kNumber + "]");
    for (Rml::Element *element : all)
      if (element != m_document)
        add(element);
    layout();
  }
  m_log.taken = nullptr;
  return m_document != nullptr;
}

void UiPreview::setView(glm::ivec2 size, float density, const glm::vec3 &background) {
  m_background = background;
  if (!m_context || (size == m_size && density == m_density))
    return;
  m_size = glm::clamp(size, glm::ivec2(16), glm::ivec2(8192));
  m_density = density;
  m_context->SetDimensions(Rml::Vector2i(m_size.x, m_size.y));
  m_context->SetDensityIndependentPixelRatio(density);
  layout();
}

void UiPreview::layout() {
  if (m_context)
    m_context->Update();
}

gpu::Texture UiPreview::draw() {
  if (!m_context)
    return {};
  layout();
  if (!m_texture || sizeOf(m_texture) != m_size)
    m_texture = makeTarget("ui preview", gpu::Format::RGBA8, m_size, gpu::Filter::Linear);
  if (!m_texture)
    return {};
  m_renderer->begin(m_texture, m_background);
  m_context->Render();
  m_renderer->end();
  return m_texture;
}

const std::vector<Rml::Element *> &UiPreview::elements(int number) const {
  static const std::vector<Rml::Element *> none;
  return number >= 0 && number < static_cast<int>(m_elements.size()) ? m_elements[static_cast<size_t>(number)] : none;
}

Rml::Element *UiPreview::element(int number) const {
  const auto &all = elements(number);
  return all.empty() ? nullptr : all.front();
}

bool UiPreview::box(Rml::Element &element, glm::vec2 &low, glm::vec2 &high) {
  if (!element.IsVisible(true))
    return false;
  const Rml::Vector2f corner = element.GetAbsoluteOffset(Rml::BoxArea::Border);
  const Rml::Vector2f size = element.GetBox().GetSize(Rml::BoxArea::Border);
  low = {corner.x, corner.y};
  high = {corner.x + size.x, corner.y + size.y};
  return true;
}

int UiPreview::at(glm::vec2 point) const { return m_document ? topAt(*m_document, {point.x, point.y}) : -1; }
