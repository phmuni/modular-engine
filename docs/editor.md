# The editor

Play and Stop, undo, hierarchy, prefabs, assets. Part of the [documentation](README.md).

- [Play and Stop](#play-and-stop)
- [Undo and redo](#undo-and-redo)
- [Hierarchy and prefabs](#hierarchy-and-prefabs)
- [Assets and selection in the editor](#assets-and-selection-in-the-editor)
- [Markers: what has no model](#markers-what-has-no-model)
- [Editing a light, an emitter or a hitbox in the view](#editing-a-light-an-emitter-or-a-hitbox-in-the-view)
- [Editing joints and ragdolls in the editor](#editing-joints-and-ragdolls-in-the-editor)

## Play and Stop

`bin/engine` and the launcher's **Open** open with the game stopped (`--edit`): the app's `setup` has run and the scene
is loaded, but no script started. A game run any other way, exported ones included, starts at once. While editing, the
game's own menus and HUD are hidden.

With the editor open (`F2`), the bar at the top (or `Ctrl` + `P`) freezes the game for editing: the app's `update`
stops and time stands still, while the camera and the editor keep working. **Play** then runs the game from the scene
as it is, and **Stop** puts every entity and component back as they were at Play (game components too, since the
snapshot copies the component storage itself), then returns to editing. Materials the game changes during play are
copies, so the originals come back as well. **Resume** unfreezes without anything to go back to.

Entities the game creates while it runs (`engine.create` and `engine.spawn` in a script, `Engine::create` and `spawn` in
C++; `entity.runtime` in Lua, `GameEntity::isRuntime` in C++) are not part of the scene: the editor's **Save Scene** leaves
them out, and **Stop** discards them, even those made before Play, and then the game starts over (Lua: `onStart` runs
again; C++: `App::onPlayStopped` makes them again, like `onSceneLoaded` does after a load). Scene entities are the ones a
scene file holds (a `loadScene` by the game too) and the ones the editor makes (add, duplicate, paste, drop). They are
dimmed in the Scene Explorer. `--save-scene` is a picture of what the game built, so it keeps them.

The same from code: `engine.editing()` has `play()`, `pause()`, `resume()`, `stop()`, `playMode()`, `isFrozen()`
(editing or paused) and `isTesting()` (a Play session, paused or not). **Pause** (`Ctrl` + `Shift` + `P`) freezes a Play
session and keeps the point Stop goes back to; with the game running live (`F2` in the middle of it, no Play) the bar
offers Pause, and says that changes are kept. Entity
handles taken before Play are valid again after Stop; state an app keeps in its own members can be reset in
`App::onPlayStopped`.

**The editor's layout.** The editor's panels are docked around a **Game** window, where the game is drawn.
`Tab` or `Shift` + `Space` maximizes it (hides the panels) and brings them back, and **Maximize on Play** hides them
for Play and brings them back on Stop. While the game runs a click in the Game window is the game's (`Alt` + click
selects); editing or paused, it selects. With the editor open, `mousePosition`, `screenRay` and `pickModel` are relative to the Game window.

**The editor's view.** While editing, the picture is seen through the scene's active camera until the view is moved: by the
right mouse button, `F` on an entity, or a double click in the Explorer. From then on the editor looks from a view of its
own, and the scene's camera, which is what gets saved, stays where the game has it. Select a camera to see its outline over
the scene. In its section **Align with view** puts it where the editor is looking from, and **Look through** shows what it
sees. Play always starts from the game's camera, and Stop brings the view back to where it was.

Settings > Camera > **Editor view** has the view's own FOV, move speed and sensitivity. They start as the active camera's, and
once changed they are kept between sessions and never written to the scene. How far the view sees, and the sun's shadows, are
always the active camera's, so that its settings show as they are edited.

## Undo and redo

With the editor open, `Ctrl` + `Z` undoes the last edit and `Ctrl` + `Shift` + `Z` (or `Ctrl` + `Y`) does it again; the
bar at the top has buttons for both. Every scene edit counts: gizmo and resize drags, anything in the Properties panel,
adding and removing components, creating, deleting and parenting entities, placing prefabs. One drag or one typed value
is one step, and a click that changes nothing (selecting, opening a menu) leaves none. The editor copies the whole scene
before each edit, the same way Play does, so the last 50 steps cost 50 copies of it: a big scene uses that much more
memory. Notes:

- Undo does not restart scripts: Lua state on `self` and `game` stays, and entity scripts follow their restored
  `Script` components. The editor's view stays where it is.
- Undo works while editing and while the game runs, but not between Play and Stop. The history survives Play and Stop
  (Stop restores the scene as it was at Play, so the steps before it still apply), and loading a scene clears it.
- While the game runs, a step also contains whatever the game changed during the edit, and undoing takes that back too.
- Edits to the editor's own settings (the Settings panel) are not scene edits and are not undone.

The same from code: `engine.editing()` has `undo()`, `redo()`, `canUndo()` and `canRedo()` (each takes effect at the start of the
next frame), and `beginCheckpoint()` / `endCheckpoint()` to make code that edits the scene one step.

## Hierarchy and prefabs

An entity can follow another: a lamp on a post, a wheel on a car. Its `Transform` stays its place in the world (so
rendering, lights, audio and collisions treat it like any entity), kept at the parent's transform combined with a
local one each frame. Moving the child itself (game code, the editor's gizmo) updates the local transform instead.
Destroying a parent destroys its children, and scene files save the links.

```cpp
Entity car = engine.entities().create("Car").withModel("../assets/models/car.glb", {0, 0, 0}).build();
engine.entities().create("Light").withParent(car)          // positions given here are relative to the parent
    .withTransform({0, 1.2f, -2.0f}).withLight(Light::spot({0, -0.3f, -1}, glm::vec3(1), 8.0f)).build();

engine.entity(child).setParent(parent);        // keeps the child where it is; -1 detaches it
engine.editing().setLocalTransform(child, local); // place it relative to the parent
engine.entity(child).parent(); engine.entity(parent).children();
```

A prefab is an entity and its children saved to a file (the scene format, with the entity at the origin), placed in
the scene as often as needed:

```cpp
engine.editing().savePrefab(car, "../assets/prefabs/car.json");
GameEntity another = engine.spawn("../assets/prefabs/car.json", {5, 0, 0}, {0, 90, 0}); // position, rotation
```

In the editor, the Scene Explorer's Hierarchy shows the families: drag an entity onto another to attach it, or onto
the empty space to detach it; the Properties panel has a Parent field and **Save as prefab**, and **Add Entity** places
a prefab in front of the camera.

### Linked instances

An instance is not a plain copy: `engine.spawn` (in Lua too) and the editor mark the root with a
`PrefabInstance` (the file) and every entity that came from the file with a `PrefabPart` (its place in the file's
list). When the prefab file changes, the instances change with it, in place (same entities, so selections and
references stay valid):

- In the editor, **Save as prefab** writes the file and links the entity to it; **Apply** (Properties, on any entity of
  an instance) writes an instance back to its file, and every other instance follows. A file edited on disk is noticed
  within half a second while the editor is open (`F2`); nothing is watched with it closed, and a game that spawns a
  prefab notices a changed file at that spawn (one `stat`, no per-frame work).
- What an instance changed from the file is kept through an update: any field of any component (a wheel's opacity,
  a renamed part, a script property), entities it removed, and entities added under it. They are not stored anywhere:
  they are the JSON diff (RFC 6902 patch) between the instance as it is and the file as it was when the instance last
  matched it. The root's own Transform and parent always belong to the instance (moving it is never an override).
- The Properties panel shows the link: the file, how many overrides there are (hover for the list), **Apply**,
  **Revert** (drops the overrides, the root keeps its place), **Unpack** (breaks the link) and **Select prefab file**
  (shows it in the Assets panel). Linked entities are blue in the Scene Explorer, the root marked `[P]`.
- Scene files keep every entity in full as before, plus the link on the root (`"PrefabInstance": {"path", "overrides"}`)
  and `"PrefabPart": {"index"}` on the others. Loading brings an instance up to date with its file when the file exists
  (applying the saved overrides to it); when the file is missing the entities stay as saved, so a scene never loses
  content. Scenes saved before links load as they are: plain entities.
- Not covered: files with several roots (they are placed unlinked). A prefab file written by hand with fields left out
  shows those fields as overrides until it is saved by the editor once. Undo of **Apply** and **Save as prefab**
  restores the prefab file they wrote together with the scene.

### Nested prefabs

A prefab can contain instances of other prefabs and stay linked to them: `house.json` holds a `door.json` instance
with a different color. Build it in the editor (put a prefab instance under the entity, then **Save as prefab** or
**Apply** on the outer one) or with `savePrefab`: an instance below the saved root is written as a reference, not as a
copy of its entities:

```json
{ "components": {
    "Transform": { "position": [2, 0, 0], ... },
    "Parent": { "parent": 0, "local": { ... } },
    "PrefabInstance": { "path": "../assets/prefabs/door.json",
                        "overrides": [{ "op": "replace", "path": "/0/components/Model/color", "value": [0.8, 0.2, 0.1] }] } } }
```

`engine.spawn` and the editor load such entries recursively, so editing `door.json` changes the door in every
house instance and every scene, in place, as long as nothing changes that same property. The nested root is a
`PrefabInstance` of its own (and a `PrefabPart` of the outer instance, `"outer"` in scene files), so it shows in the
Scene Explorer as `[P door]` and can be selected, reverted or applied on its own.

- **Override layers.** The overrides are JSON patches over keys that name each entity of the instance: `"3"` is the
  fourth entity of the file itself, `"3.1"` the second entity of the prefab nested at entry 3 (`"3.1.0"` one level
  deeper). A value is taken from the innermost layer that sets it: the door file, then what `house.json` overrides in
  its door (the `overrides` above), then what a scene's house instance overrides in it (stored in that instance's
  overrides, with the nested key). `door.json` < `house.json`'s override < the scene's.
- **Apply** writes the file of the instance it is used on, nothing else. On the outer root (house) it writes
  `house.json`: its own entities in full, nested instances as references, and whatever differs in a nested instance
  from its own file (whether the scene or the house prefab made the change) becomes `house.json`'s override of it.
  On a nested root (door) it writes `door.json` (button **Apply to door.json**; the outer root's button reads
  **Apply to house.json**); `house.json` is untouched, so a house override of the same property still wins until it
  is reverted. Selecting a part inside the door and pressing Apply acts on the nearest instance, the door. Each Apply
  is one undo step that restores the file it wrote (and only that one).
- **Revert** drops the overrides below the instance it is used on: on the outer root, everything down to the files
  (door file plus the house's overrides of it); on a nested root, back to what the outer prefab makes of it.
  **Unpack** breaks one level: on the outer root its own entities become plain and the nested instances stay linked to
  their files, on their own; on a nested root its entities become plain, stay in place, and the outer instance counts
  them as removed.
- **Hot reload.** An edit of an inner file (found by the editor's poll, or at a spawn) updates the instances of every
  prefab that contains it, keeping their overrides at every level.
- **Cycles** (a prefab that contains itself, directly or through another) are refused: `savePrefab`/Apply return false
  and log which file would nest itself, `engine.spawn` returns nothing for a file on disk that does, and no recursion
  happens. A nested file that is missing or unreadable leaves its entities as they are (they are not deleted, and
  appear in the file's instances once it returns). Scenes keep every entity of a nested instance in full as before, so
  a missing inner or outer file never loses content.
- **Limits.** Entities added inside a nested instance (under the door in a house instance) are not kept when the
  house is written (a warning is logged); add them to the inner prefab, or to a part of the house. A nested
  instance's name, components and children come from its file: the house file holds only its place and its overrides.

## Assets and selection in the editor

**Assets** (a strip along the bottom of the view; starts as its title bar, open it from the arrow; `Tab` hides it with
the other panels) lists the project's `assets/` folder: folders with breadcrumbs, filtered by kind (models, prefabs
in `prefabs/*.json`, scenes in `scenes/*.json`, sounds, scripts, textures, UI) and a search box over every folder.
It is listed again with **Refresh**, when the window gets focus back, and every few seconds while open (spaced out
by how long a listing takes); nothing is read while it is closed or the editor is hidden.

| Do this | To get |
|---|---|
| Drag a model or a prefab into the view | It is placed at the surface under the cursor (its lowest point on it), selected, as one undo step |
| Drag a script, a sound or a behavior tree onto an entity (in the view, or its row in the Scene Explorer) | It gets that `Script` (replacing one, keeping its property values), `AudioSource` or `Behavior` |
| Select a model in the scene and press **Show in Assets** (Properties, Model section) | Its file is shown here, open on its materials |
| Click a model's arrow | It opens on its materials, each with its preview |
| Drag a material onto a model in the view (`Shift`: every part), or onto a part's Material field | The part under the cursor uses it. One from inside a model becomes a file beside that model first, with its textures (see [Material files](materials.md#material-files)) |
| Drag a scene into the view, or double-click it | It loads; with unsaved edits it asks first (Save and load, Load without saving, Cancel) |
| Double-click a model or a prefab | It is placed in front of the camera |
| Double-click a script | It opens in the system's editor for `.lua` files |
| Double-click a `.rml`, or **Create > UI** | It opens in the [UI Editor](ui.md#the-ui-editor) |
| Double-click a `.behavior.json`, or **Create > Behavior Tree** | It opens in the [Behavior Tree](ai.md#the-editor) window |
| Drop files or folders from the Finder or Explorer onto the window | They are copied into the folder open in Assets (a `.gltf` or `.obj` into a folder of its own with its buffers, `.mtl` and textures; an `.fbx` as a `.glb` made from it: see [FBX files](#fbx-files) below); the same file is not copied twice, another with the same name becomes "<name> 2", and a model or prefab dropped on the Game view is also placed there |
| Right-click | Reveal in file manager, Copy relative path (`prefabs/coin.json`, as games write it), and **Select instances** for a prefab |

**Multi-select.** `Ctrl` (`Cmd` on macOS) + click toggles an entity in the Scene Explorer or the view, `Shift` + click
selects a range in a list, and dragging a box over empty space in the view selects the models and markers whose center is inside
(`Ctrl` keeps the earlier selection). The last one clicked is the primary: the Properties panel shows it, and position,
rotation and scale edits there are made on all of them as changes. The gizmo (move, rotate, scale) acts on the primary
and the rest follow as one body around it; only roots move, so a parent and its selected child move once (Resize and
Solid act on one entity). Duplicate, copy, paste and delete (`Ctrl` + `D`, `C`, `V`, `Delete`) work on the whole selection
as one undo step, and every selected entity gets its outline (the primary's brighter).

**Unsaved work.** Closing the window with a scene, material, ragdoll, Animator, shader graph, UI document or behavior tree not saved asks first
("Quit without saving?").

### FBX files

The engine reads glTF and OBJ. An `.fbx` dropped on the editor's window is turned into a `.glb` in the folder open in Assets,
once; the `.fbx` stays where it was (keep it: the way back does not exist). One inside a dropped folder becomes a `.glb` there.

- **Comes over**: meshes, normals and texture coordinates, skeletons and skins (the four strongest bones of each vertex),
  every animation, and materials with their textures, which go inside the `.glb`. Textures that are not in the file are
  looked for beside it, in `textures/` and in `<name>.fbm/`; a missing one is a warning in the log.
- **Units and axes** are made the engine's (metres, y up). A skeleton rests as its skin was modelled, not in the pose the file
  was saved in, and a scale left on it (Blender's 100) is taken out, so what a bone holds keeps its size.
- **Is left out**: blend shapes, lights, cameras, constraints and IK controls (their result is in the animation). Materials
  of before PBR are an approximation: check their roughness.
- An animation alone (Mixamo's "without skin") is a `.glb` with no mesh: give it to a character by dropping it on the
  Animator section (see [Clips shared between models](animation.md#clips-shared-between-models)).

## Markers: what has no model

A light, a camera, a particle emitter, a sound, a cubemap, a light probe volume, a reverb zone, a Nav Link and an empty
entity have no model to click, so the editor draws a small wireframe where each one is, always the same size on the
screen. Under the cursor it lights up and says the entity's name.

- **Click** it to select the entity, **drag** it to move it as a model is moved: with **Align to surface** on it goes over
  the surfaces under the cursor, off it follows the cursor on the plane facing the camera. One drag is one undo step.
- **A light or an emitter kept off the model it is on** has its marker where it really is. A press there turns **Edit in
  viewport** on, and the drag moves the light alone, not the model.
- **A camera** is moved by its own position; the one being looked through has no marker.
- **Behind a model** a marker is dim and a click goes to the model. A light inside the model it is on is not behind it,
  and a directional light never is: its place changes nothing, and it is often in the floor.
- What a click on a model already gets has none (a parent of models, a decal), nor what is hidden, the sky or a terrain.

The **Markers** button beside **Grid** hides them all, and is kept between sessions. They are not there while playing.

## Editing a light, an emitter or a hitbox in the view

A light, a particle emitter, a hitbox and a character's hurtboxes keep points of their own, apart from the entity's
position. **Edit in viewport** in their section replaces the entity's gizmo with handles on them, and the entity stays in
its place. The button then reads **Done**: press it, or `Esc`, for the entity's own gizmo again. One section is edited at
a time.

| Section | Handles |
|---|---|
| Light | Offset (point and spot lights), Direction (spot and directional), Range (point and spot), Outer angle and Inner angle (spot) |
| Particle Emitter | Offset, Direction (cone and box shapes), Attract point (with Attract Mode or Distance-Based Color on) |
| Hitbox | Start and Tip of the blade, Center (both together) and Radius; its capsule is drawn meanwhile |
| [Hurtboxes](characters.md#hurtboxes) | The same four, on the capsule of the bone picked; all the capsules are drawn meanwhile |

- **Every point is a dot.** The one picked has the gizmo; click another to pick it, or drag it right away. A direction's
  dot is at the end of its arrow: click it, then turn it with the rings. The section has the same choice.
- **Radius** is the blue dot on the capsule's side: pull it out to make the capsule thicker.
- **The capsule itself** can be dragged: press on its body, away from the dots, and the whole of it follows the cursor on
  the plane facing the camera, whichever point is picked. A click without a drag moves nothing.
- **Hurtboxes:** a click or a drag on a capsule picks its bone; the one under the cursor is brighter.
- **A light's Range** is the blue dot on its limit, where the light ends: the selected light shows it as a sphere, or as a
  cone with its inner and outer angle, whose dots are where the arrow ends. The inner angle never goes past the outer.
- **Local axes** (the gizmo's option) lines the arrows up with the component: along the blade or the bone, or turned with
  the light's entity. An emitter's are always the world's, since its offset does not turn with the entity.
- **Snap** (the gizmo's option, or `Ctrl` held) goes by these handles' own **Snap step** and **Snap angle**, shown in
  the section: smaller than the ones for whole objects, the same for every component, and kept between sessions. A
  direction snaps its heading and its pitch.

Joints and Nav Links have the same dots, axes and steps. Each drag is one undo step. Not while playing. Selecting another
entity turns it off.

A light that should move by itself is easier as an entity of its own: Add Child > Light in the entity's menu, or, for one
that is already there, **Move to child entity** in the Light section. It lights the same as before, from a child with its
own Transform; a script that read `self.light` has to look for it in the child, and baked light needs another bake.

## Editing joints and ragdolls in the editor

- **Joints** (the Joint section): **Edit in viewport** replaces the entity's gizmo with handles on the joint: a move handle on
  the anchor (Anchor), on the other end of a distance joint (Target anchor), or, for a hinge or slider, a rotate handle that
  sets the axis (Axis); a configurable joint has a Frame handle that turns its X and Y axes together. Values are the joint's own (scale and rotation of the entity included), and each drag is one undo step.
  Not while playing.
- **Ragdolls** (the Ragdoll section): Go limp / Get up in Play, the bones with their radius, length, mass, swing, twist or
  flex, total mass and feet, and Save / Revert to `assets/ragdolls/<model>.json`. Settings > Debug views > **Show ragdolls**
  draws the selected model's bones in its pose (the selected bone brighter), or the bodies of a limp one.
