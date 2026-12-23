# Resolution and antialiasing

The window, render scale, antialiasing and upscaling. Part of the [documentation](README.md).

- [Window and render resolution](#window-and-render-resolution)
- [Dynamic resolution](#dynamic-resolution)
- [Antialiasing and upscaling](#antialiasing-and-upscaling)

## Window and render resolution

The window starts at 1280x720 (grown on a display with a content scale above 1, such as Windows at 150 %, to at most 90 %
of the screen). A Lua project sets it in `project.json`, every field optional:

```json
"window": { "width": 1600, "height": 900, "fullscreen": false, "renderScale": 1.0 }
```

A C++ game calls `engine.configureWindow({1600, 900, false, 1.0f})` before `initialize()` and the window is created at
that size; called in `setup` it resizes the window instead (visible for a moment). Sizes are in window units (points on
a Retina screen, pixels elsewhere), not framebuffer pixels.

The **render scale** (0.5 to 2, 1 by default) is the share of the framebuffer's pixels the 3D scene is drawn at before it
is stretched onto the window with linear filtering. The framebuffer is already at the display's real pixels on Retina and
other high-density screens, so 0.5 to 0.75 buys frame rate on a 4K display, and above 1 supersamples. The editor panels
and the game UI keep drawing at the framebuffer's own size, and mouse picking is unaffected. In code and in Lua:

```cpp
engine.setWindowSize(1600, 900);          // engine.windowSize()
auto sizes = engine.resolutions();         // sizes that fit the display, smallest first (never empty)
engine.graphics().setRenderScale(0.75f);              // engine.graphics().renderScale(), engine.graphics().renderResolution()
engine.setFullscreen(true);                // engine.isFullscreen()
```

`engine.setWindowSize(w, h)`, `engine.windowSize()`, `engine.resolutions()`, `engine.setRenderScale(s)`,
`engine.renderScale()`, `engine.renderResolution()`, `engine.setFullscreen(on)` and `engine.isFullscreen()` are the Lua
names. The pause menu's Options has a Window size selector and a Render scale slider, kept in the save data
(`engine.window.width`, `engine.window.height`, `engine.renderScale`). When a game closes, its window's size and place
are saved too (`engine.window.x`, `y`, `width`, `height`) and restored at the next start if they still fit on a
connected display, otherwise the window opens centered; a player's saved options win over the game's `window` defaults.
`--deterministic` runs ignore all of this: a fixed window, density 1 and render scale 1.

## Dynamic resolution

```cpp
DynamicResolutionSettings dynamic; // off by default
dynamic.enabled = true;
dynamic.targetFps = 60.0f;
dynamic.minScale = 0.6f;
engine.graphics().setDynamicResolution(dynamic);
engine.graphics().currentRenderScale(); // what the scene is drawn at now
```

```lua
engine.setDynamicResolution(true)                             -- or { targetFps = 120, minScale = 0.7 }
```

While it is on, the scene is drawn below the render scale when the GPU cannot keep up with `targetFps`, down to
`minScale`, and goes back up when there is room. It follows the GPU's time alone: a game held back by its scripts or
physics keeps its resolution. Combine it with TAA (TAAU rebuilds the picture at the window's size and keeps its history
across the steps) or, with TAA off, FSR for a sharper upscale. It does not limit the frame rate. Changes come in
5 % steps. `--deterministic` runs always draw at the render scale.

## Antialiasing and upscaling

The 3D scene is antialiased with **MSAA** (2x by default), and three options are off by default: **FXAA**,
**TAA** (temporal antialiasing) and **FSR 1** (AMD FidelityFX Super Resolution) upscaling for a render scale below 1.
With TAA on and a render scale below 1, TAA itself upscales (**TAAU**) and FSR is skipped.

```json
"graphics": { "msaa": 2, "fxaa": false, "taa": false, "taaSharpness": 0.5, "fsr": false, "fsrSharpness": 0.2,
              "dynamicResolution": false, "targetFps": 60, "minRenderScale": 0.6 }
```

In `project.json` every field is optional (a C++ game calls `engine.graphics().configure({...})`, before `initialize()` or in
`setup`). At run time:

```cpp
engine.graphics().setMsaa(4);          // 0 (off), 2, 4 or 8; other numbers snap down, the GPU's GL_MAX_SAMPLES caps it; engine.graphics().msaa()
engine.graphics().setFxaa(true);       // engine.graphics().fxaa()
engine.graphics().setTaa(true);        // engine.graphics().taa()
engine.graphics().setTaaSharpness(0.5f); // engine.graphics().taaSharpness(): 0 (none) to 1
engine.graphics().setFsr(true);        // engine.graphics().fsr(): upscales only while the render scale is below 1 and TAA is off
engine.graphics().setFsrSharpness(0.2f); // engine.graphics().fsrSharpness(): RCAS, 0 to 2 stops, 0 the sharpest
```

The same names are in Lua (`engine.setMsaa(4)`, `engine.msaa()`, ...). The pause menu's Options has an AA selector (Off,
MSAA 2x, 4x, 8x), an FXAA switch, a TAA switch, an FSR switch (greyed out while TAA is on) and a sharpness slider (in effect
when Render is below 100 % and TAA is off); the choices
are kept in the save data (`engine.msaa`, `engine.fxaa`, `engine.taa`, `engine.fsr`, `engine.fsrSharpness`) and win over the project's
defaults. The editor's Settings > Interface has the same controls next to Render scale (FSR is called FSR 1.0 there, and
is greyed out while TAA is on). `--deterministic` runs ignore the
project's and the player's choices and use the defaults.

- **Pipeline.** The lit passes draw into a multisampled RGBA16F color and depth target. It is resolved with
  `glBlitFramebuffer` into the single-sample scene texture and depth texture before anything samples them (tone mapping,
  bloom). Then: TAA, when on (on the HDR scene; with TAAU its output is already at screen size) -> tone map -> particles and trails
  (display space, not multisampled) -> FXAA -> FSR (EASU, then RCAS; not with TAA) -> composite with the bloom -> screen.
  The bloom is added after the upscale, at screen size: it is soft light that sharpening should not touch. FXAA runs
  before the upscale, at the render size (at screen size after TAAU), so EASU gets a clean image. Shadow maps stay
  single-sample.
- **Resolved depth.** `Renderer::sceneDepthTexture()` (and `sceneColorTexture()`) are single-sample, at the render size and
  valid after `resolveScene`: a `GL_DEPTH_COMPONENT24` texture with `GL_NEAREST` and no compare mode, from the depth blit.
  Passes that read depth use it, never the multisampled buffers.
- **TAA** draws each frame shifted by a different part of a pixel and gathers the pictures over the frames, so it also
  calms what shimmers (thin things, bright specks), at the cost of a little sharpness, which `taaSharpness` gives back
  by sharpening the tone mapped picture and reading textures half a mip level sharper. It works on the HDR scene, after
  MSAA's resolve and before bloom and tone mapping ([`taa.h`](../src/rendering/taa.h)). With MSAA off it costs about what
  MSAA 2x does; with both on, the costs add up. What moves by itself — rigid models, animated ones, and custom shaders
  with a `vertex()` function — is followed; see-through surfaces are not, so they soften a little more as they move.
  TAA runs `vertex()` again in its motion pass, where only `time` and the material's parameters exist: a `vertex()`
  that reads something only the lit shader has (such as `useInstancing`) logs a warning and its parts are followed as
  if it did not move them.
  Previous-frame depth rejection clears disoccluded background without ghosting, and the blend weight rises with pixel
  velocity to keep fast motion crisp. Particles are drawn after it.
- **TAAU (temporal upscaling)** turns on automatically whenever TAA is on and the render size is smaller than the
  display size (render scale below 1, or dynamic resolution stepping down): instead of resolving at the low resolution
  and stretching, TAA reconstructs directly at display resolution from jittered low-resolution frames, adjusting the
  Halton jitter phase count and texture mip bias for the scale. Because history lives at display resolution, dynamic
  resolution steps keep the accumulated picture without dropping history. When TAA is on, FSR 1's EASU/RCAS is skipped
  and sharpening uses `taaSharpness`. Above scale 1, TAA stays at render resolution and downsamples linearly as before.
- **FSR at a render scale of 1 or above (or while TAA is on) does nothing** (with TAA off and scale below 1 it upscales;
  above 1 the linear downsample is kept). EASU and RCAS are fragment-shader ports of `ffx_fsr1.h` (GLSL 330, no compute) in
  [`assets/shaders/fsrEasu.frag`](../assets/shaders/fsrEasu.frag) and [`fsrRcas.frag`](../assets/shaders/fsrRcas.frag), MIT
  licensed, copyright (c) 2021 Advanced Micro Devices, Inc., with their license header kept in each file. The optional
  RCAS denoise is left out. FXAA is NVIDIA's FXAA 3.11 (quality preset 39), [`fxaa.frag`](../assets/shaders/fxaa.frag).
- **Alpha-to-coverage.** While MSAA is on, the edges of cut-out surfaces are smoothed in the opaque pass: alpha-mask
  materials (leaves, fences) and custom shaders that call `cutBelow(value, threshold)` in `surface()`, which discards where
  `value < threshold`, or with MSAA gives a one-pixel soft edge (the dissolve example uses it). A plain `discard` in a
  custom shader stays a hard edge. Blending materials and the transparent pass are not affected.
- **Leaves.** Alpha-mask materials are drawn last of the opaque ones, their depth alone first, so that what is hidden
  behind other leaves is not lit. Custom shaders are left out of this.
- **Limits.** MSAA resolves in linear HDR, so a very bright edge (a lamp against a dark sky) is averaged before tone
  mapping and can look slightly harsher than in a post-tonemap resolve. Particles and the game UI are not multisampled
  (FXAA covers the particles).
