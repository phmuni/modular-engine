#pragma once
// Antialiasing and upscaling settings (GameGraphics::setMsaa, setFxaa, setTaa, setFsr, setFsrSharpness; project.json's
// "graphics"). Plain data: the renderer applies it (Renderer::setMsaa and friends) and the engine, the pause menu and
// the editor pass it around.

#include <algorithm>
#include <cmath>

// Dynamic resolution (GameGraphics::setDynamicResolution, dynamicResolution.h): while on, the render scale drops below
// the one chosen, down to minScale, when the GPU cannot keep up with targetFps. Off by default.
struct DynamicResolutionSettings {
  bool enabled = false;
  float targetFps = 60.0f; // 20 to 240
  float minScale = 0.6f;   // 0.5 to 1: the lowest render scale it may use

  DynamicResolutionSettings clamped() const {
    DynamicResolutionSettings result = *this;
    result.targetFps = std::isfinite(targetFps) ? std::clamp(targetFps, 20.0f, 240.0f) : 60.0f;
    result.minScale = std::isfinite(minScale) ? std::clamp(minScale, 0.5f, 1.0f) : 0.6f;
    return result;
  }
};

// The defaults: MSAA 2x on, FXAA, TAA and FSR off. Also what deterministic runs (tools/regression.py) use.
struct AntialiasingSettings {
  // Samples per pixel of the 3D scene: 0 (off), 2, 4 or 8. Other numbers snap down to one of these; a GPU
  // without that count gives the next one it has. Shadow maps stay single-sample.
  int msaa = 2;
  // FXAA 3.11 on the tone mapped image (particles included), before the upscale and the final composite
  bool fxaa = false;
  // Temporal antialiasing (taa.h), over the others
  bool taa = false;
  // How much what TAA softens is sharpened back, 0 (not at all) to 1
  float taaSharpness = 0.5f;
  // AMD FidelityFX Super Resolution 1 (EASU upscale + RCAS sharpening) instead of the plain linear stretch, used while
  // the render scale is below 1; at 1 or above it does nothing
  bool fsr = false;
  // RCAS sharpening attenuation in stops, kMinFsrSharpness to kMaxFsrSharpness: 0 is the sharpest, each stop halves the
  // strength (2 is subtle). AMD's default is 0.2.
  float fsrSharpness = 0.2f;
  DynamicResolutionSettings dynamicResolution;
};

constexpr float kMinFsrSharpness = 0.0f;
constexpr float kMaxFsrSharpness = 2.0f;
