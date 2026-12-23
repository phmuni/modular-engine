# Terrain and large worlds

Terrain, levels of detail, impostors, occlusion culling. Part of the [documentation](README.md).

- [Terrain](#terrain)
- [Levels of detail](#levels-of-detail)
- [Impostors](#impostors)
- [Far models](#far-models)
- [Occlusion culling](#occlusion-culling)

## Terrain

3D Object > Terrain makes the ground, and View > Terrain has the brushes, used by dragging in the view: **Sculpt** (Raise,
which Shift turns to lowering, Lower, Smooth, Flatten), **Paint** (its layers) and **Scatter** (trees, rocks and prefabs,
over any surface, with Shift to remove them). The ground changed is the selected one, or the scene's. A stroke is one
undo step. In Properties, **Import heightmap** takes a
black and white picture (a 16-bit PNG is best) or a square .r16/.raw file. Up to four layers, each with a color, a texture,
a normal map and a size; a place is a mix of them.

The heights and the paint are in a file of their own (`assets/terrains/*.terrain`), written when the scene is saved. The
ground is solid, the navigation map covers it, and the detail goes down with the distance. It is never turned or scaled:
only the position of its entity counts. It gets no lightmap (light probes light it), though a light bake sees it.

```cpp
engine.terrainHeight(x, z);   // the ground's height there, if there is any (Lua: engine.terrainHeight(x, z), or nil)
engine.terrainLayer(x, z);    // 1 to 4, the layer painted the most there, for footsteps; 0 for none (Lua: nil)
engine.editing().createTerrain("Ground", glm::vec3(0.0f), 512.0f, 120.0f, 513);  // size, lowest to highest, samples per side
engine.get<Terrain>(id).edit().importHeightmap(file);
engine.camera().setShadowDistance(200);  // how far the sun's shadows go, 80 by default (Lua: camera.setShadowDistance)
```

## Levels of detail

A mesh of 1000 triangles or more gets up to three simplified versions when it loads (on the loading thread, with
[meshoptimizer](https://github.com/zeux/meshoptimizer), kept in the mesh cache so they are made once). Each level aims at
half the triangles of the one before and is kept only if it saves a quarter or more. Parts are simplified one by one, so
materials, part colors and per-part shaders stay right, and each part's open border is held in place, so no crack opens
between parts that touch. A skinned model's levels use the same vertices, joints and weights, and the simplifier is told
where each vertex's joints are, so it does not collapse a limb into its neighbor. The levels' indices follow the original
ones in the same index buffer; the original (level 0) is what picking, physics, navigation and the bounds always use.

Every frame each model is given the coarsest level whose error (how far the simplified surface can lie from the original,
in model units, times the model's scale), seen from the camera, is under one pixel of the render target (so the render
scale counts). The same level is used in every pass of the frame (the depth prepass, the lit pass, the sun's cascades and
the point lights' faces), so shadows match what is drawn; a probe's capture always draws full detail. A model goes to a
coarser level only when it is under 0.8 pixels, and to a finer one as soon as it is over one, so one at a boundary does not
change level every frame. Models at the same level are still drawn in one instanced call.

```cpp
engine.graphics().setLodBias(2.0f);   // engine.graphics().lodBias(): scales the pixel; above 1 takes coarser levels sooner, 0 turns them off (0 to 8)
engine.get<Model>(id).lod = false;   // this model always draws at full detail (saved in scenes as "lod": false)
```

`engine.setLodBias` and `engine.lodBias` are in Lua too, and the player setting `lodBias` (0 to 4) is in the pause menu's
settings service. In the editor, a model's inspector shows its levels' triangle counts and the level it is drawn at, with
a "Level of detail" switch; Settings > Interface has the LOD bias slider, and Settings > Performance and the stats overlay
(F5) show the triangles drawn per frame (`RenderStats::triangles`).

## Impostors

A detailed model that is small on the screen (under 96 pixels across, times the LOD bias) is drawn as a picture of itself
on one quad: two triangles, however detailed it is. The engine takes the pictures on its own the first time they are worth
having: 64 views of the model from its upper half sphere, in one texture (about 11 MB for each kind of model, shared by
every copy of it, at most 16 kinds at a time). The shader blends the three views nearest to the camera's. The pictures hold
the surface (color, normal, depth), not the lit result, so the sun, point lights, shadows and fog work as on the model.

| `Model::impostor` | In scenes | |
|---|---|---|
| `Auto` (default) | | when the far models of its kind add up to 4000 triangles or more, and it has no lightmap |
| `Yes` | `"impostor": true` | always |
| `No` | `"impostor": false` | never |

Skinned models, see-through ones, and ones with a custom shader or a hidden part never are, nor those with the level of
detail off. Their shadows are still the mesh's. Long thin parts (antennas, wings edge-on) are what the pictures show worst:
say No for a model where it can be seen.

```cpp
engine.graphics().setImpostors(false);                             // engine.graphics().impostors(): on by default (Lua too)
engine.get<Model>(id).impostor = ImpostorMode::No;
engine.camera().setViewDistance(800);                   // how far the camera sees, 100 by default (Lua: camera.setViewDistance)
```

## Far models

A far model is one simple model drawn instead of a whole group of them (a village, a castle) when the camera is far: one
draw, a tenth of the triangles, one texture painted with what their materials look like.

1. Put the group's models under one entity, and create 3D Object > Far Model in it.
2. Properties > Far Model > **Bake Far Model**, then save the scene. The panel says "Stale" when the models have changed
   since: press it again.

It stands for the static models under its parent; with no parent, for all the ones of its scene; or for those of a
streaming `area`, in which case it is also what is seen while that area is not loaded. The file is a .glb in
`assets/models/far`. What moves (a door, a person) is still drawn itself, see-through parts are left out, and near `distance`
(150) the two change places at once. Collision, clicks and the light bake are always the real models'.

## Occlusion culling

Models completely hidden behind large opaque ones (walls, floors, pillars) are not drawn in the camera's passes (the
SSAO depth prepass, the lit pass and the transparent pass). Because OpenGL 4.1 has no compute shaders, each frame the CPU
rasterizes the front faces of nearby occluders into a small conservative depth image (`OcclusionBuffer`, 320 pixels along
its longer side, storing `1 / distance` minus half a pixel's slope, with a min-nearness mip pyramid) and tests every other
in-frustum model's world bounding box (widened by a pixel in every direction) against it. Everything is computed from the
current frame's transforms, so a camera cut never flashes missing geometry, and shadow passes and cubemap captures
still draw every caster so hidden objects cast visible shadows.

By default (`Model::occluder == OccluderMode::Auto`), opaque, unskinned, standard-shaded models with no physics body or a
static one, at most 2000 triangles, and covering enough of the view act as occluders (up to 20,000 triangles per frame,
nearest first). `OccluderMode::Always` includes moving or higher-poly opaque models (such as a moving platform), `Never`
excludes a model, and `Model::occludable = false` keeps a model drawn even when covered.

```cpp
engine.graphics().setOcclusionCulling(false);                  // engine.graphics().occlusionCulling(): on by default; also --no-occlusion on the CLI
engine.get<Model>(id).occluder = OccluderMode::Always; // saved in scenes as "occluder": "always" | "never"
engine.get<Model>(id).occludable = false;           // saved in scenes as "occludable": false
```

`engine.setOcclusionCulling` and `engine.occlusionCulling` are in Lua too, alongside the `occlusionCulling` player setting.
In the editor, a model's Material inspector has **Occluder** and **Occludable**, Settings > Interface has **Occlusion
culling**, Settings > Debug views has **Show occlusion buffer** (draws the depth buffer in the corner of the Game view),
and Settings > Performance and F5 show how many models were hidden and the CPU time spent (`examples/assets/scenes/dungeon.json` is
an interior test scene of rooms and corridors with ~400 props).
