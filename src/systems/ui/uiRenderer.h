#pragma once
// Draws RmlUi's documents with the GPU layer. What has no effects goes straight over the frame, in one pass; a layer
// (filters, masks, shadows as they are made) is a texture of its own, and a clip that is not a rectangle is one that
// says how much of each pixel is inside.
//
// RmlUi counts rows from the top. The targets here have them going up, as everywhere in the engine: `Region` does.

#include "gpu/owned.h"
#include "rendering/resources/shader.h"
#include "rendering/shaderTypes.h"
#include <RmlUi/Core/RenderInterface.h>
#include <optional>
#include <vector>

class Renderer;

class UiRenderer final : public Rml::RenderInterface {
public:
  UiRenderer();
  bool isValid() const;

  // Around Rml::Context::Render(): the UI is drawn over what the frame has in the renderer's view
  void begin(Renderer &renderer);
  // Or into a texture of its own, over a color
  void begin(gpu::Texture target, const glm::vec3 &background);
  void end();
  // How many clips were drawn, not found kept, since it was made
  uint64_t clipsDrawn() const { return m_clipsDrawn; }

  Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex> vertices,
                                              Rml::Span<const int> indices) override;
  void RenderGeometry(Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation,
                      Rml::TextureHandle texture) override;
  void ReleaseGeometry(Rml::CompiledGeometryHandle geometry) override;

  Rml::TextureHandle LoadTexture(Rml::Vector2i &size, const Rml::String &source) override;
  Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte> source, Rml::Vector2i size) override;
  void ReleaseTexture(Rml::TextureHandle texture) override;

  void EnableScissorRegion(bool enable) override;
  void SetScissorRegion(Rml::Rectanglei region) override;
  void EnableClipMask(bool enable) override;
  void RenderToClipMask(Rml::ClipMaskOperation operation, Rml::CompiledGeometryHandle geometry,
                        Rml::Vector2f translation) override;
  void SetTransform(const Rml::Matrix4f *transform) override;

  Rml::LayerHandle PushLayer() override;
  void CompositeLayers(Rml::LayerHandle source, Rml::LayerHandle destination, Rml::BlendMode blend,
                       Rml::Span<const Rml::CompiledFilterHandle> filters) override;
  void PopLayer() override;
  Rml::TextureHandle SaveLayerAsTexture() override;
  Rml::CompiledFilterHandle SaveLayerAsMaskImage() override;

  Rml::CompiledFilterHandle CompileFilter(const Rml::String &name, const Rml::Dictionary &parameters) override;
  void ReleaseFilter(Rml::CompiledFilterHandle filter) override;
  Rml::CompiledShaderHandle CompileShader(const Rml::String &name, const Rml::Dictionary &parameters) override;
  void RenderShader(Rml::CompiledShaderHandle shader, Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation,
                    Rml::TextureHandle texture) override;
  void ReleaseShader(Rml::CompiledShaderHandle shader) override;

private:
  struct Region { // of a layer, in pixels
    glm::ivec2 low{0}, high{0};
  };
  struct Layer {
    gpu::OwnedTexture texture; // none for the first: it is the frame itself
    bool drawn = false;        // in this frame, so there is something to keep
  };

  Shader m_plain, m_gradient, m_clipShape, m_copy, m_colors, m_blur, m_shadow;
  // Between begin() and end(): the frame that is drawn over, or the texture
  Renderer *m_renderer = nullptr;
  gpu::Texture m_target;
  glm::vec3 m_background{0.0f};
  bool m_targetDrawn = false;
  bool drawing() const { return m_renderer || m_target; }
  void start(glm::ivec2 size);
  glm::ivec2 m_corner{0}; // where the view is in the window, from the bottom left
  glm::ivec2 m_size{0};   // the view's, and so every layer's

  std::vector<Layer> m_layers; // m_layerCount of them in use
  size_t m_layerCount = 0;
  std::optional<size_t> m_open; // the layer whose pass is open
  // Where a layer goes through its filters, from one to the next, and the mask of SaveLayerAsMaskImage
  gpu::OwnedTexture m_filtered, m_spare, m_blurred, m_mask, m_frame;
  bool m_clipped = false; // m_clip counts

  // Clips are kept while they are drawn the same, as most are from one frame to the next: drawing one takes a pass of
  // its own, and breaks the one it is for in two
  struct ClipShape {
    Rml::ClipMaskOperation operation;
    uint64_t geometry; // Geometry::id
    glm::vec2 translation;
    glm::mat4 transform;
    bool operator==(const ClipShape &other) const {
      return operation == other.operation && geometry == other.geometry && translation == other.translation &&
             transform == other.transform;
    }
  };
  struct Clip {
    gpu::OwnedTexture texture;
    std::vector<ClipShape> shapes; // all that it is made of, in order
    uint64_t lastUsed = 0;         // the frame
  };
  static constexpr size_t kNoClip = ~size_t(0), kMostClips = 8;
  std::vector<Clip> m_clips;
  size_t m_clip = kNoClip; // the last one set
  uint64_t m_frameCount = 0, m_geometryCount = 0, m_clipsDrawn = 0;
  gpu::Texture clipTexture() const;
  size_t nextClip();

  glm::mat4 m_toClip{1.0f};    // of the UI's pixels
  glm::mat4 m_transform{1.0f}; // with the element's own transform
  std::optional<Region> m_scissor;

  void openLayer(size_t layer);
  void startLayer(size_t layer) const;
  void closePass();
  gpu::Texture layerTexture(size_t layer);
  void ensureTarget(gpu::OwnedTexture &texture, const char *name, gpu::Format format = gpu::Format::RGBA8);
  Region region() const { return m_scissor.value_or(Region{glm::ivec2(0), m_size}); }
  void setScissor(const Region &region) const;
  // A pass over `region` of a target that starts out empty, or with what it has
  void beginRegion(gpu::Texture target, const Region &region, bool keep = false);

  void draw(const Shader &shader, Rml::CompiledGeometryHandle geometry, shaders::UiPush push, Rml::Vector2f translation,
            gpu::Blend blend);
  void readLayer(size_t layer); // into m_filtered
  void applyFilter(Rml::CompiledFilterHandle filter);
  // Blurs `region` of a texture in place; m_blurred is written over
  void blur(gpu::Texture texture, float sigma, const Region &region);
};
