# Materials and shaders

Materials, custom shaders, the shader graph, decals. Part of the [documentation](README.md).

- [Material & Resource Management](#material--resource-management)
- [Material files](#material-files)
- [Height maps (parallax)](#height-maps-parallax)
- [Custom surface shaders](#custom-surface-shaders)
- [Shader graph](#shader-graph)
- [Shader compilation and the shader cache](#shader-compilation-and-the-shader-cache)
- [Decals](#decals)

## Material & Resource Management

The Engine provides convenient helpers for applying colors, emission, and textures:

```cpp
// Apply solid color to an entity
engine.entity(entity).setColor(glm::vec3(1.0f, 0.2f, 0.1f));  // Red

// Set emission on an entity
engine.entity(entity).setEmission(glm::vec3(1.0f, 0.2f, 0.1f), 2.0f);

// Apply texture to an entity
engine.entity(entity).setTexture(TextureSlot::Diffuse, "path/to/texture.png");

// Apply texture to specific submesh
engine.entity(entity).setTexture(TextureSlot::Diffuse, "path/to/texture.png", 0);

// Tangent-space normal map (OpenGL convention: green points up the image)
engine.entity(entity).setTexture(TextureSlot::Normal, "path/to/normal.png");

// glTF-style maps: metallic-roughness (G = roughness, B = metallic) and occlusion (R); an ORM map can be both
engine.entity(entity).setTexture(TextureSlot::MetallicRoughness, "path/to/orm.png");
engine.entity(entity).setTexture(TextureSlot::Occlusion, "path/to/orm.png");

// Metallic and roughness, 0 to 1 (they multiply the metallic-roughness map); the defaults are 0 and 0.5
engine.entity(entity).setMetallic(1.0f);
engine.entity(entity).setRoughness(0.3f);

// Address a part by name: an OBJ object/group or a glTF node, as named in the file
engine.entity(car).setColor(glm::vec3(0.9f, 0.1f, 0.1f), "wheel_2");
```

Entities created from the same file share their materials; changing one gives that entity (or part) its own copy, and materials nobody uses anymore are freed. Parts that share a material are drawn together, so a model costs about one draw call per material.

Large models can be read on a worker thread ahead of time, so creating the entity later does not stall the frame:

```cpp
void setup(Engine& engine) override {
    engine.preloadModel("../assets/models/castle/castle.glb");
}

// later, when it is needed: only the GPU upload is left
engine.entities().create("Castle").withModel("../assets/models/castle/castle.glb", pos, rot, scale).build();
```

Parsing a large model is slow, so the first load writes the result to `bin/cache/meshes`; later loads read it back (the 96 MB, 1-million-triangle room in `assets/models` goes from 485 ms of geometry to 6 ms in Release; the cathedral GLB from 819 ms to 85 ms in Debug, its embedded texture coming from the texture cache). An entry is rebuilt when its file or a `.mtl`/`.bin` in the same folder changes, and deleting the folder is always safe. The file parsers are compiled with optimizations in Debug builds too.

Textures go through the same idea. The first time one is loaded, a worker thread builds its mipmaps and, when the GPU supports S3TC, compresses it to BC1 (RGB) or BC3 (RGBA): 6 or 4 times less memory, and no PNG/JPEG decode afterwards, since the result is cached in `bin/cache/textures` (with both caches, the room and its 8192×8192 JPEG load in 65 ms in a Debug build, down from 3.5 s). Normal maps compress to BC5, which keeps their X and Y precisely (the shader rebuilds Z); a grayscale "normal map" is a height map, which some `.mtl` files give as `bump`, and is skipped with a warning. On the main thread, textures are then uploaded a few megabytes per frame (`EngineConfig::TEXTURE_UPLOAD_BUDGET`), smallest mip level first, so a large one appears blurry at once and sharpens over the next frames instead of stalling one; switching to the room scene went from a 540 ms frame to none above normal rendering. `EngineConfig::COMPRESS_TEXTURES` turns compression off.

Lit geometry renders into a 16-bit floating-point target, so light can go past white. A tone mapping pass leaves colors below about 0.76 untouched and rolls brighter ones off smoothly, keeping their hue instead of clipping them; particles then draw on top in display space, where their colors and additive blending were tuned. Bloom (`F10`) spreads light brighter than `EngineConfig::BLOOM_THRESHOLD` (emission, strong highlights) through a mip chain and adds it at the end. [`examples/assets/scenes/normal_maps.json`](../examples/assets/scenes/normal_maps.json) shows normal maps lit from the side by a point light with shadows.

For direct ResourceSystem access and full API reference, explore [`src/systems/render/resourceSystem.h`](../src/systems/render/resourceSystem.h).

## Material files

A material file (`assets/materials/*.mat.json`) holds a shader with its values, the color, the five textures and the PBR values, and is shared by every model part that uses it, like a material asset in other engines:

```json
{
  "format": "keep-material", "version": 1,
  "shader": "shaders/examples/water.glsl", "shaderParams": {"waveHeight": 0.4},
  "color": [1, 1, 1, 1],
  "textures": {"diffuse": "textures/brick_albedo.png", "normal": "textures/brick_normal.png",
               "metallicRoughness": "textures/brick_mr.png", "occlusion": "textures/brick_ao.png"},
  "metallic": 0, "roughness": 0.8, "emission": {"color": [0, 0, 0], "strength": 0},
  "alpha": "opaque", "doubleSided": false
}
```

`textures` also takes `height`, with `heightScale` (see Height maps). Every key is optional. `color` tints the diffuse texture, or is the color itself without one; `alpha` is `opaque`, `mask` (with `alphaCutoff`) or `blend`; `unlit`, `screenReflections` and `refraction` are as on a part. A value of the wrong type is a warning and keeps its default.

- **Sharing.** `entity:setMaterial("materials/brick.mat.json", part)` (C++ `GameEntity::setMaterial`; no part: every part) gives the part the file's material, and `""` gives back the model file's own. Changing that part afterwards from a script (`setColor`, `setShader`...) gives the entity a copy of its own, which still remembers the file (`entity:material(part)`).
- **Scenes.** A part stores `"material"` and only what that entity changed on top of the file, so editing the file changes every scene using it.
- **Editor.** Right-click a folder or empty space in the asset browser and choose **Create > Material** to make a new `.mat.json` with default values. Drop a material file onto a model in the Game view to give it to the part under the cursor (hold Shift for every part), or drop it on a part's Material field in the inspector. On a part not using a file, **Save as material file...** writes its values to `assets/materials/` and switches the part to it; textures inside the model become files in `<model>_textures/`, which the material names. On a shared part, the values below it edit the file's material: every part using the file follows at once, the part shows `*` until **Save** writes the file, **Revert** reads it again, and Ctrl+Z undoes either. **Make unique** gives the entity its own copy (saved in the scene); **Use the file again** drops it.
- **Thumbnails.** The inspector and the asset browser show each material as a lit sphere (studio light, not the scene's), custom shaders included.
- **Out of a model.** The arrow of a model in the asset browser opens it on its materials. Drag one onto a model in the Game view, or onto a part's Material field, as you would a material file: it gets a file of its own, with its textures, and both models share it. **Extract this material** in its right-click menu does the same without giving it to anything.
- **Extract.** Right-click a model in the asset browser and choose **Extract materials and textures** to write its embedded glTF textures to `<model>_textures/`, its materials to `<model>_materials/*.mat.json`, and a `<model>.<ext>.import.json` link file next to the model (external textures stay where they are). Every loaded and future instance of the model switches to those shared material files; parts with per-entity overrides keep their own copy. Re-running Extract never overwrites existing texture or material files and keeps existing link entries, writing only what is missing. On load, link entries match by index and name, falling back to name alone if the model was re-exported with reordered materials.
- **Texture sets by name.** In the inspector's Textures section, **Fill from folder** fills every slot from matching files in the existing texture's folder (or a folder you pick; one undo step). In the asset browser, right-clicking a texture and choosing **Create material from texture set** writes `<set>.mat.json` in that folder. File names are matched by their last keyword (ignoring resolution tokens like `2k`/`4k` and format tokens): `albedo`/`basecolor`/`diffuse`/`diff`/`color`/`col` (diffuse), `normal`/`normalgl`/`nrm`/`nor`/`norm` (OpenGL normal), `normaldx`/`nor_dx` (DirectX normal, auto-flipped to `<stem>_gl.png`), `roughness`/`rough`/`rgh` and `gloss`/`glossiness` (inverted), `metallic`/`metalness`/`metal`/`met`, `ao`/`occlusion`/`ambientocclusion`, `orm`/`arm`/`occlusionroughnessmetallic` (used for both metallic-roughness and occlusion with factors 1), and `emissive`/`emission`/`emit`/`glow`. Separate roughness and/or metallic maps are packed into `<set>_mr.png` (R=255, G=roughness, B=metallic, reused when newer, bilinearly resampled to the larger size). The Normal row also has a **Flip green** button (`<stem>_flipped.png`) for normal maps whose names did not indicate DirectX vs OpenGL.

## Height maps (parallax)

A height map in the material's `height` slot makes the standard shader trace the surface's relief (parallax occlusion
mapping, 8 to 32 steps by the viewing angle): white is the surface, black is `heightScale` below it, in texture
coordinates (default 0.02, at most 0.2). Bricks, cobblestones and carved panels get depth without more triangles.

```lua
e:setTexture("height", "textures/bricks_height.png")
e:setHeightScale(0.04)
```

In a material file, `"height"` goes in `textures` and `"heightScale"` next to them; the inspector has the slot and the
scale, and texture sets match `height`, `displacement`, `disp` and `bump`. A material without a height map costs nothing.
Limits: custom shaders, alpha masks, decals, terrain, impostors and far models stay flat, and shadows and silhouettes
are those of the flat surface. [`examples/assets/scenes/parallax.json`](../examples/assets/scenes/parallax.json) compares two
walls with and without it.

## Custom surface shaders

A material can run a small GLSL file of your own, in the style of Godot's spatial shaders. You write only the part that changes the surface; the engine puts it into its standard lit shader, so lights, shadows, fog, instancing, skinning and alpha masks keep working. A part (submesh) uses one file, and its own values for the file's parameters:

```cpp
entity.setShader("shaders/examples/water.glsl");              // every part; a part number (from 0) or name picks one
entity.setShaderParam("waveHeight", 0.3f);                    // float, vec2, vec3, vec4, or a texture path
entity.setShader("");                                         // back to the standard shader
```

```lua
e:setShader("shaders/examples/dissolve.glsl")                 -- e:setShader(path, part) for one part: a submesh number or a name
e:setShaderParam("dissolve", 0.5)                             -- a number, vec3, a table of 2 to 4 numbers, or a texture path
e:setShaderParam("edgeColor", vec3(1, 0.4, 0.1))
print(e:shader(), e:shaderParam("dissolve"))
e:setShader(nil)                                              -- standard shader again
```

The file is Vulkan GLSL (4.60) with a few additions, all optional (but it needs at least one of the two functions). [`examples/assets/shaders/examples/`](../examples/assets/shaders/examples) has four: `water.glsl` (waves, refraction and a see-through tint), `glass.glsl` (clear refractive pane), `hologram.glsl` (emission, alpha and scan lines) and `dissolve.glsl` (a noise threshold with a burning edge). [`examples/assets/scenes/custom_shaders.json`](../examples/assets/scenes/custom_shaders.json) shows them.

```glsl
#pragma blend                          // draw with alpha blending (the transparent pass)
#pragma noshadow                       // the part casts no shadow (see below)
#pragma noscreenreflections            // transparent parts skip screen-space reflections
#pragma refracts                       // every pixel refracts: cheaper glass and water with MSAA (see below)

struct Params {                        // what a material can set: float, vec2, vec3, vec4 and Texture (a path)
    vec3 tintColor;
    float speed;
    Texture noiseTexture;
};
const Params defaults = Params(vec3(1.0), 1.0, white); // the values until then; a texture is white

void vertex(inout VertexData v) {      // moves the vertex, after skinning and the model matrix
    v.position.y += sin(v.position.x + time * params.speed) * 0.1;
}

void surface(inout Surface s) {        // after base color and textures, before lighting
    s.albedo *= params.tintColor * texture(params.noiseTexture, s.uv).rgb;
    s.emission = params.tintColor * 0.2;
    s.alpha = 0.8;                     // `discard;` works too (a dissolve); cutBelow(v, t) is a discard with smooth edges under MSAA
}
```

| `Surface` field | Meaning |
|---|---|
| `albedo` (vec3), `alpha` | the base color after the texture and tint, and its opacity (alpha only shows with `#pragma blend`, or as `discard` and alpha-masked materials) |
| `emission` (vec3) | starts at zero and is added to the material's own emission; HDR values glow (and bloom) |
| `metallic`, `roughness`, `occlusion` | the PBR values after the material's factors and textures (`metallic` 0 dielectric to 1 metal, `roughness` 0 mirror to 1 matte, `occlusion` 1 unoccluded; it darkens the ambient light only) |
| `refraction` | 0 to 1 refraction strength for transparent (`#pragma blend`) surfaces (0: standard alpha blending; > 0 bends the opaque background by the surface normal and depth behind it while keeping reflections at full strength) |
| `normal` | world space, after the normal map; changing it changes the lighting |
| `uv`, `worldPos`, `viewDir` | read-only in practice: texture coordinates, world position, the direction to the camera |

`VertexData` has `position` and `normal` (both world space; change them), `uv`, and `localPosition` (in the model's own space, read only). `time` is the game clock in seconds (frozen with the game; in the editor with the game stopped it runs on its own, so a surface still moves); do not declare it. The parameters are read as `params.name`, and `defaults` can be left out (they are 0 then); its values are plain ones, a number, `vec3(1.0, 0.5, 0.0)` or `white`, with nothing to calculate. Colors are the authored ones, like the material's own (the engine converts them for lighting), and a vec3 or vec4 parameter whose name contains "color" gets a color picker in the editor. A parameter can have any name; the file's own functions and constants come before the engine's code, so its names are free too, except those in this section.

Paths are relative to `assets/` like any asset path. Files shipped with the engine (the examples) resolve from any game.

- **Errors never crash the game.** A file that does not compile (or has neither function) is logged with its name and the part draws with the standard shader; the line numbers in the message are lines of your file. The part keeps the file name and its values, so fixing the file brings the effect back.
- **Reloading.** With the editor open, a file edited on disk is compiled again within half a second and the parts follow; if the edit has an error, the last working version keeps running.
- **Caching.** One program is compiled per file and variant (normal, and alpha mask when a cut-out part uses it); every part using the file shares it, with its own parameter values, and parts are grouped by program for drawing.
- **Editor.** Each part's Material section has a Shader list (Standard and every `.glsl` of the project; a `.glsl` dropped from the asset browser works too) and a widget per parameter read from `struct Params` (a drag field per float or vector, a color picker for names with "color", a path field and drop target for textures). On a part using a material file the shader and its values belong to the file (see [Material files](#material-files)). Changes are one undo step each. Scenes and prefabs save the shader and its values with the part, and a linked prefab instance's change of them counts as an override.
- **Shadows.** Parts with a custom shader are drawn into the shadow maps (the sun's cascades and the point lights' cube maps) through a variant of the depth shaders with your file injected: `vertex()` moves the vertices as in the lit pass, so waves show in the shadow, and `surface()` runs only for its alpha, so a `discard` leaves a hole in it (a dissolve casts a dissolving shadow). A low `alpha` cuts the shadow below 0.5 too, except in files with `#pragma blend`, whose see-through surfaces keep their shadow. In the shadow pass the surface starts with a white albedo and an alpha of 1 (the material's textures are not read), `viewDir` points at the camera and `time` and your parameters are the same. `#pragma noshadow` takes the part out of the shadow maps, which suits water (the example has it); the other parts of a model still cast theirs, and parts without a custom shader cast exactly as before. A file that only the lit shader can compile (it uses something from it, such as `numLights`) keeps working, and its parts cast the shadow of their original geometry, with a warning in the log. A point light's cube map is drawn again every frame while such a part is in its range (the shader's clock moves).
- **Glass and water.** A surface that refracts mixes what is behind it into its own color, so it needs no blending, and without it a GPU with MSAA lights each pixel once instead of once per sample. The engine knows it for a material's own `refraction`, but not for what `surface()` writes: `#pragma refracts`, next to `#pragma blend`, says that every pixel of yours does (the water and glass examples have it). Where such a shader leaves `refraction` at 0 it shows the opaque scene behind it unbent, but not other transparent parts or particles there, so leave the line out of a shader that refracts only in places. It does nothing for alpha-masked materials.
- **Limits.** Frustum culling uses the original mesh bounds, so a large `vertex()` offset can make a model vanish at the screen's edge. Parts with `#pragma blend` are sorted per entity like other transparent draws, not per triangle. A shader can have as many texture parameters as it needs; `int` and `bool` are not parameter types.

## Shader graph

A `.shadergraph.json` is a surface shader made of nodes, compiled to the same text as a `.glsl` custom shader, so a part
or a material file uses it the same way (`setShader("shaders/glow.shadergraph.json")`). The outputs are Base Color,
Alpha, Emission, Metallic, Roughness, Occlusion, Normal, Refraction, Alpha Clip and Vertex Offset; an output with nothing
connected keeps the material's value. About 45 nodes: inputs (UV, time, world position, view direction...), math, vectors,
UV operations, Fresnel and noise. Parameter and Texture nodes become the shader's parameters, edited
per part or material like any other.

In the asset browser, **Create > Shader Graph** makes one and a double-click opens it in the Shader Graph window; a part's
inspector has **Edit graph**. Edits show in the scene as you make them, and Save, Revert, Ctrl+Z and **Export GLSL**
(the generated text as a `.glsl` file) are in the window. A graph with an error still saves, and the parts draw with
the standard shader until it compiles. Renaming a Parameter drops the values materials saved for it.
[`examples/assets/shaders/examples/glow_wave.shadergraph.json`](../examples/assets/shaders/examples/glow_wave.shadergraph.json)
is an example.

## Shader compilation and the shader cache

A material's shader is compiled once for each kind of pass it is drawn in: depth alone (shadows and the prepass), lit, lit
with cut-out edges, transparent and motion (TAA). The shaders of the engine's screen passes compile when it opens, and those
of a scene (its materials', the terrain's, the decals', the impostors') when it or the Game layer loads, for what it uses
(`prepareSceneShaders`, also for additive scenes and streamed areas), or else on first use. The log says how many and how
long (`[Shaders] n shaders, ms compiling (n from the cache)`).

They are compiled to SPIR-V and kept in `bin/cache/shaders`, under everything they were made from (the text, what it
includes and the compiler's version), so the next start skips that. What the graphics driver makes of them is kept beside it
(`bin/cache/pipelines.bin`, which starts over past 64 MB). Entries not used for 30 days are removed, and the cache stays
under 64 MB.
`--no-shader-cache` compiles every shader again.

## Decals

A decal is a picture stuck on the surfaces around a place: dirt, a crack, a poster, a bullet hole. It follows the shape
of the terrain and the models inside its box, animated ones included (it bends with their bones, from the pose it was
stuck on in), and is lit as they are. It goes along with what it is on.

- **In the scene:** a `Decal` component (Add Entity > Effects > Decal, or Add Component). Its box is centered on the
  entity, and it paints down the entity's own Y, so the Transform turns and stretches it; Align to surface places it.
  Fields: `texture` and `normalMap` (transparent at the borders for a soft edge), `color`, `opacity`, `size`, `depth`,
  `maxAngle` (70° by default), `blend` (`lit` covers the surface; `multiply` darkens it, keeping its look), `roughness`
  and `metallic`.
- **While the game runs:**

```lua
local id = engine.addDecal{ position = hit.point, normal = hit.normal, texture = "textures/blood.png",
                            size = 0.6, blend = "multiply", life = 20, fade = 2 }   -- nil when there is no surface
engine.removeDecal(id)       -- engine.clearDecals(), engine.decalCount()
engine.setMaxDecals(512)     -- 256 by default, 1024 at most; the oldest goes first; 0 turns them off
```

`entity` limits one to that entity. Decals added at run time all go when the scene is replaced. In C++:
`Engine::addDecal(DecalOptions)` and the same names.
