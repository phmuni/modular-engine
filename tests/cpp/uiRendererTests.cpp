// What RmlUi asks of its renderer (systems/ui/uiRenderer.h), seen in pictures of documents: colors and blending,
// gradients, clips that are not rectangles, transforms, and the effects that draw into layers (filters, shadows,
// masks).

#include "engine/engine.h"
#include "gpu/owned.h"
#include "systems/ui/uiRenderer.h"
#include "testing.h"
#include "uiHelpers.h"
#include <RmlUi/Core.h>
#include <SDL3/SDL.h>
#include <algorithm>
#include <memory>
#include <string>
#include <vector>

namespace {

struct Picture {
  SDL_Surface *surface = nullptr;
  float scale = 1.0f; // its pixels for one of the document's

  explicit Picture(Engine &engine, const std::string &path) : surface(SDL_LoadBMP(path.c_str())) {
    CHECK(surface != nullptr);
    if (surface)
      scale = static_cast<float>(surface->w) / static_cast<float>(engine.uiContext()->GetDimensions().x);
  }
  ~Picture() { SDL_DestroySurface(surface); }
  Picture(const Picture &) = delete;
  Picture &operator=(const Picture &) = delete;

  glm::ivec3 at(float x, float y) const { // in the document's pixels, from the top left
    Uint8 r = 0, g = 0, b = 0;
    if (surface)
      SDL_ReadSurfacePixel(surface, static_cast<int>((x + 0.5f) * scale), static_cast<int>((y + 0.5f) * scale), &r, &g,
                           &b, nullptr);
    return {r, g, b};
  }
};

bool near(const glm::ivec3 &color, const glm::ivec3 &expected, int tolerance = 3) {
  const glm::ivec3 apart = glm::abs(color - expected);
  if (std::max({apart.r, apart.g, apart.b}) <= tolerance)
    return true;
  printf("[ui] (%d, %d, %d) where (%d, %d, %d) goes\n", color.r, color.g, color.b, expected.r, expected.g, expected.b);
  return false;
}

const glm::ivec3 kWhite{255}, kRed{255, 0, 0}, kGreen{0, 255, 0}, kBlue{0, 0, 255};

// Over a white page, elements placed by their left and top
void show(Engine &engine, const std::string &body) {
  engine.setWindowSize(640, 360);
  Rml::ElementDocument *document = engine.uiContext()->LoadDocumentFromMemory(
      "<rml><head><style>body { position: absolute; left: 0; top: 0; width: 640px; height: 360px; background: #fff; }"
      "div { display: block; position: absolute; width: 80px; height: 80px; }</style></head><body>" +
      body + "</body></rml>");
  CHECK(document != nullptr);
  if (document)
    document->Show();
}

std::string box(int left, int top, const std::string &style, const std::string &inside = "") {
  return "<div style=\"left: " + std::to_string(left) + "px; top: " + std::to_string(top) + "px; " + style + "\">" +
         inside + "</div>";
}

} // namespace

TEST_CASE(ui_renderer_colors_gradients_and_clips) {
  const std::string shot = testing::tempDir("ui_renderer") + "/plain.bmp";
  steps.step(0, [&engine] {
    const std::string wide = "position: static; width: 160px; height: 160px; "; // RmlUi cuts what is laid out past
    show(engine,
         box(20, 20, "background: #f00;") + box(120, 20, "background: rgba(0, 0, 255, 128);") +
             box(220, 20, "decorator: linear-gradient(to right, #000, #fff);") +
             box(320, 20, "decorator: radial-gradient(circle at center, #f00, #00f);") +
             box(420, 20, "decorator: conic-gradient(from 0deg, #f00 0deg 180deg, #0f0 180deg 360deg);") +
             box(20, 140, "overflow: hidden; border-radius: 40px;", box(0, 0, "background: #00f;")) +
             box(120, 140, "overflow: hidden;", box(0, 0, wide + "background: #00f;")) +
             box(240, 140, "background: #f00; transform: rotate(45deg);") +
             box(360, 140, "overflow: hidden; transform: rotate(45deg);", box(0, 0, wide + "background: #0f0;")));
  });
  steps.step(3, [&engine, shot] { engine.captureScreenshot(shot, 0.0f, false); });
  steps.step(3, [&engine, shot] {
    const Picture picture(engine, shot);
    CHECK(near(picture.at(5, 5), kWhite));
    CHECK(near(picture.at(22, 22), kRed));
    CHECK(near(picture.at(97, 97), kRed));
    CHECK(near(picture.at(102, 60), kWhite));
    CHECK(near(picture.at(160, 60), {127, 127, 255}));
    CHECK(near(picture.at(222, 60), {1, 1, 1}, 3));
    CHECK(near(picture.at(259, 60), glm::ivec3(127), 6));
    CHECK(near(picture.at(297, 60), {254, 254, 254}, 3));
    CHECK(near(picture.at(360, 60), kRed, 12));
    CHECK(near(picture.at(322, 22), kBlue, 12));
    CHECK(near(picture.at(480, 60), kRed)); // clockwise from the top
    CHECK(near(picture.at(440, 60), kGreen));
    // Inside a circle
    CHECK(near(picture.at(60, 180), kBlue));
    CHECK(near(picture.at(24, 144), kWhite));
    CHECK(near(picture.at(95, 215), kWhite));
    // Inside a rectangle
    CHECK(near(picture.at(196, 216), kBlue));
    CHECK(near(picture.at(204, 180), kWhite));
    CHECK(near(picture.at(160, 224), kWhite));
    // Turned: past the sides of the square it was, and not in its corners
    for (const auto &[left, color] : {std::pair(240.0f, kRed), std::pair(360.0f, kGreen)}) {
      CHECK(near(picture.at(left + 40, 180), color));
      CHECK(near(picture.at(left + 40, 130), color));
      CHECK(near(picture.at(left + 4, 144), kWhite));
      CHECK(near(picture.at(left + 76, 216), kWhite));
    }
  });
}

TEST_CASE(ui_renderer_filters_shadows_and_masks) {
  const std::string shot = testing::tempDir("ui_renderer_layers") + "/layers.bmp";
  steps.step(0, [&engine] {
    show(engine, box(20, 20, "background: #f00; filter: opacity(0.5);") +
                     box(120, 20, "background: #f00; filter: invert(1);") +
                     box(240, 20, "background: #f00; filter: blur(8px);") +
                     box(360, 20, "background: #f00;", box(40, 0, "width: 40px; backdrop-filter: invert(1);")) +
                     box(480, 20, "background: #00f; mask-image: linear-gradient(to right, transparent, #fff);") +
                     box(40, 160, "background: #0f0; box-shadow: #f00 0px 0px 12px 8px;") +
                     box(180, 160, "background: #0f0; box-shadow: #f00 20px 20px 0px 0px;") +
                     box(320, 160, "background: #0f0; box-shadow: #f00 0px 0px 0px 10px inset;") +
                     box(440, 160, "background: #f00; filter: drop-shadow(#00f 20px 20px 0px);"));
  });
  steps.step(3, [&engine, shot] { engine.captureScreenshot(shot, 0.0f, false); });
  steps.step(3, [&engine, shot] {
    const Picture picture(engine, shot);
    CHECK(near(picture.at(60, 60), {255, 127, 127}));
    CHECK(near(picture.at(160, 60), {0, 255, 255}));
    CHECK(near(picture.at(110, 60), kWhite));
    // Blurred: whole in the middle, half gone at the edge, and past it
    CHECK(near(picture.at(280, 60), kRed, 6));
    CHECK(near(picture.at(240, 60), {255, 127, 127}, 16));
    CHECK(picture.at(234, 60).g < 250 && picture.at(234, 60).g > 140);
    CHECK(near(picture.at(212, 60), kWhite));
    // What is behind the inner box
    CHECK(near(picture.at(380, 60), kRed));
    CHECK(near(picture.at(420, 60), {0, 255, 255}));
    CHECK(picture.at(484, 60).r > 230);
    CHECK(near(picture.at(520, 60), {127, 127, 255}, 6));
    CHECK(picture.at(556, 60).r < 25);
    // Shadows: soft, moved, inside, and of the pixels themselves
    CHECK(near(picture.at(80, 200), kGreen));
    CHECK(picture.at(35, 200).g < 160 && picture.at(35, 200).g < picture.at(28, 200).g);
    CHECK(near(picture.at(8, 200), kWhite, 12));
    CHECK(near(picture.at(270, 250), kRed));
    CHECK(near(picture.at(190, 250), kWhite));
    CHECK(near(picture.at(325, 200), kRed));
    CHECK(near(picture.at(360, 200), kGreen));
    CHECK(near(picture.at(530, 250), kBlue));
    CHECK(near(picture.at(480, 200), kRed));
  });
}

// RmlUi keeps the picture of a shadow (SaveLayerAsTexture): textures made and gone since leave it as it was
TEST_CASE(ui_renderer_shadows_are_kept) {
  const std::string shot = testing::tempDir("ui_renderer_kept") + "/kept.bmp";
  steps.step(0, [&engine] { show(engine, box(40, 40, "background: #0f0; box-shadow: #f00 20px 20px 0px 0px;")); });
  const auto others = std::make_shared<std::vector<gpu::OwnedTexture>>();
  for (int round = 0; round < 6; ++round)
    steps.step(1, [others, round] {
      if (round % 2 == 1)
        others->clear();
      const std::vector<uint32_t> blue(256 * 256, 0xFFFF0000u);
      for (int i = 0; i < 8; ++i) {
        gpu::TextureDesc desc;
        desc.width = desc.height = 256;
        others->push_back(gpu::createTexture(desc));
        gpu::upload(others->back(), blue.data(), blue.size() * 4);
      }
    });
  steps.step(1, [&engine, shot] { engine.captureScreenshot(shot, 0.0f, false); });
  steps.step(3, [&engine, shot, others] {
    others->clear();
    const Picture picture(engine, shot);
    CHECK(near(picture.at(80, 80), kGreen));
    CHECK(near(picture.at(130, 130), kRed));
    CHECK(near(picture.at(50, 130), kWhite));
  });
}

// A clip that is not a rectangle is drawn once and kept until something of it changes; more of them than are kept, and
// one inside another, are right too
TEST_CASE(ui_renderer_clips_are_kept) {
  const std::string dir = testing::tempDir("ui_renderer_clips");
  const auto drawn = [] { return static_cast<UiRenderer *>(Rml::GetRenderInterface())->clipsDrawn(); };
  const auto before = std::make_shared<uint64_t>(0);
  // `count` circles of `color`, 60 apart, and at the end a circle cut by another one
  const auto circles = [&engine](const std::string &color, int count) {
    std::string body;
    for (int i = 0; i < count; ++i)
      body += "<div id=\"c" + std::to_string(i) + "\" style=\"left: " + std::to_string(10 + i * 60) +
              "px; top: 20px; width: 50px; height: 50px; overflow: hidden; border-radius: 25px;\">" +
              box(0, 0, "background: " + color + ";") + "</div>";
    body += "<div id=\"outer\" style=\"left: 100px; top: 120px; overflow: hidden; border-radius: 40px;\">" +
            box(40, 0, "overflow: hidden; border-radius: 40px;", box(0, 0, "background: " + color + ";")) + "</div>";
    show(engine, body);
  };
  const auto check = [&engine](const std::string &path, const glm::ivec3 &color, int count, int movedBy) {
    const Picture picture(engine, path);
    for (int i = 0; i < count; ++i) {
      const float left = 10.0f + static_cast<float>(i * 60 + (i == 0 ? movedBy : 0));
      const float top = i == 0 && movedBy > 0 ? 260.0f : 20.0f;
      CHECK(near(picture.at(left + 25, top + 25), color));
      CHECK(near(picture.at(left + 2, top + 2), kWhite));
      CHECK(near(picture.at(left + 47, top + 47), kWhite));
    }
    CHECK(near(picture.at(160, 160), color));  // inside both
    CHECK(near(picture.at(120, 160), kWhite)); // of the outer one alone
    CHECK(near(picture.at(144, 124), kWhite)); // in the corner that the inner one cuts
    CHECK(near(picture.at(190, 160), kWhite)); // past the outer one
  };

  steps.step(0, [circles] { circles("#f00", 3); });
  steps.step(3, [drawn, before] { *before = drawn(); });
  steps.step(5, [&engine, drawn, before, dir] {
    CHECK(*before > 0);
    CHECK_EQ(drawn(), *before);
    engine.captureScreenshot(dir + "/still.bmp", 0.0f, false);
  });
  steps.step(2, [&engine, check, dir] {
    check(dir + "/still.bmp", kRed, 3, 0);
    Rml::Element *first = testing::ui::element(engine, "c0");
    CHECK(first != nullptr);
    if (!first)
      return;
    first->SetProperty("top", "260px");
    first->SetProperty("left", "310px");
  });
  steps.step(2, [&engine, drawn, before, dir] {
    CHECK_EQ(drawn(), *before + 1); // the one that moved, once
    engine.captureScreenshot(dir + "/moved.bmp", 0.0f, false);
  });
  steps.step(2, [&engine, drawn, before] { // turned alone, it is another clip too
    *before = drawn();
    if (Rml::Element *first = testing::ui::element(engine, "c0"))
      first->SetProperty("transform", "rotate(30deg)");
  });
  steps.step(2, [drawn, before] { CHECK_EQ(drawn(), *before + 1); });
  // Another document, whose shapes may be where the first one's were in memory
  steps.step(2, [&engine, check, circles, dir] {
    check(dir + "/moved.bmp", kRed, 3, 300);
    if (Rml::Element *first = testing::ui::element(engine, "c0"))
      first->GetOwnerDocument()->Close();
    circles("#00f", 10);
  });
  steps.step(3, [&engine, dir] { engine.captureScreenshot(dir + "/many.bmp", 0.0f, false); });
  // Another size of the window: what was kept is of the old one
  steps.step(2, [&engine, check, dir] {
    check(dir + "/many.bmp", kBlue, 10, 0);
    engine.setWindowSize(800, 450);
  });
  steps.step(4, [&engine, dir] { engine.captureScreenshot(dir + "/larger.bmp", 0.0f, false); });
  steps.step(2, [check, dir] { check(dir + "/larger.bmp", kBlue, 10, 0); });
}

// Measured, the UI has a pass of its own, as the GPU's time is told between passes; else it goes on in the one that
// puts the scene on the window. It looks the same.
TEST_CASE(ui_renderer_draws_the_same_while_profiled) {
  const std::string dir = testing::tempDir("ui_renderer_profiled");
  steps.step(0, [&engine] {
    show(engine, box(20, 20, "background: #f00;") +
                     box(120, 20, "overflow: hidden; border-radius: 40px;", box(0, 0, "background: #00f;")));
  });
  for (const bool profiled : {false, true, false}) {
    const std::string shot = dir + "/shot.bmp";
    steps.step(1, [&engine, profiled] { engine.setProfiling(profiled); });
    steps.step(3, [&engine, shot] { engine.captureScreenshot(shot, 0.0f, false); });
    steps.step(2, [&engine, shot] {
      const Picture picture(engine, shot);
      CHECK(near(picture.at(60, 60), kRed));
      CHECK(near(picture.at(160, 60), kBlue));
      CHECK(near(picture.at(123, 23), kWhite));
    });
  }
}
