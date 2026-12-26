# Animation

Clips, state machines, layers, events, root motion. Part of the [documentation](README.md).

- [Skeletal animation](#skeletal-animation)
- [Animation state machines](#animation-state-machines)
- [Animator window](#animator-window)
- [Animation layers](#animation-layers)
- [Animation events](#animation-events)
- [Root motion](#root-motion)

## Skeletal animation

glTF models with skins and animations play their clips: vertices follow up to four joints each, parts without a skin
follow their own node (a sword in a hand), clips use linear, step or cubic-spline keys, and switching clips crossfades.
What fades out is what is on screen: a blend of clips fades out whole, a clip keeps its own speed and loop, and switching
again in the middle of a fade fades out the pose the first one had reached, so nothing jumps. Shadows, sun and point lights
alike, follow the pose.

```cpp
Entity hero = engine.entities().create("Hero").withModel("../assets/models/hero.glb", {0, 0, 0})
    .withAnimation("Idle").build();
engine.entity(hero).play("Run");          // fades over from Idle in 0.2 s; also (clip, fadeSeconds, loop)
engine.entity(hero).clips();             // the model's clips, in file order

auto &animator = engine.get<Animator>(hero); // speed, time, loop, playing
```

`./bin/engine view model.glb` plays an animated model's first clip and switches clips with `1`-`9`. The Properties
panel picks a clip and scrubs through it; `Animator` is saved in scenes ([`examples/assets/scenes/animation.json`](../examples/assets/scenes/animation.json)).
[`tools/generateAnimatedTestModel.py`](../tools/generateAnimatedTestModel.py) writes the small test model it uses
([`tools/generateRootMotionTestModel.py`](../tools/generateRootMotionTestModel.py) the one for root motion), and
[`tools/trimGlb.py`](../tools/trimGlb.py) cuts a glTF down to some of its clips and nodes (it made the knight, below). Skinned
models are drawn instanced like any other mesh: the frame's poses sit in one buffer, with no limit of joints per model or
per frame. Morph targets are not supported.

### Clips shared between models

A model can play the clips of another file, so a family of characters needs one pack of animations instead of a copy in
each, and a humanoid can use clips made for another. Name the files in `<model>.import.json`, beside the model, and they are
read with it, in the background (dropping a model on the Animator section of the Properties panel writes this):

```json
{ "animations": [
  "models/packs/melee.glb",
  { "file": "models/packs/run.glb", "name": "Run", "bones": { "Bone.012": "upperarm.l", "Spine1": null } } ] }
```

or add them while the game loads, with `hero:addClips("models/packs/melee.glb", { name = "Run", bones = { Spine1 = false } })`
(C++: `hero.addClips(file, options)`; the options are optional). Every entity of the model has them from then on, and they
are like its own: state machines, blends, layers, events, root motion and IK. They are converted once, when they are read.

- **Bones** are matched by name; case, separators (`upperarm.l`, `UpperArm_L`) and what the rig puts before each
  (`mixamorig:Hips`, `Character1_Hips`) make no difference. What the names leave is matched by its part in the body, for the
  usual names of KayKit, Mixamo, Maya's HumanIK, 3ds Max's Biped and Unreal: hips, back, neck, head, shoulders, arms, hands,
  legs, feet. `bones` says which is which for the rest (its bone, then this model's; `null` leaves one out). The Animator
  section lists what was found for each file, and changes it; **Remove its clips** there takes a file out again.
- **One rig** (the names are enough, both rest in the same posture): keys are carried over as turns from the rest pose, so
  the bones' axes may differ. Movements of the hips and root scale with the skeleton; each bone keeps its own length.
- **Different rigs**: poses are carried over, 30 or more a second. Arms and legs point where the source's do even if one
  model rests in a T and the other in an A; the turns of a bone the model does not have (a third spine) reach those after it;
  models facing other ways are turned to agree; the hips move in proportion to their height over the feet. Hands and feet are
  not placed exactly: with arms of another length, a two-handed grip may drift.
- A clip with a name the model already has is not added. `name` names the clip of a file that has only one; without it, one
  called what the exporter calls them all (`mixamo.com`, `Take 001`) takes the file's name.

## Animation state machines

An `AnimationStateMachine` component drives an entity's `Animator` from a JSON file: states that play a clip (or a blend
of clips), parameters the game sets, and transitions that cross-fade between states. A character is then driven by
parameters (`speed`, `grounded`, a `jump` trigger) instead of calling `play` at the right moments.
[`examples/assets/animators/tentacle.json`](../examples/assets/animators/tentacle.json) is a small example for the tentacle model.

```json
{
  "default": "idle",
  "params": {
    "speed":    { "type": "float", "source": "speed" },
    "grounded": { "type": "bool",  "source": "grounded" },
    "jump":     "trigger"
  },
  "states": [
    { "name": "idle", "clip": "Idle" },
    { "name": "move", "blend": { "param": "speed", "clips": [{ "clip": "Walk", "at": 0.5 }, { "clip": "Run", "at": 4 }] } },
    { "name": "air",  "clip": "Fall", "loop": false }
  ],
  "transitions": [
    { "from": "idle", "to": "move", "fade": 0.2, "when": [{ "param": "speed", "op": ">", "value": 0.1 }] },
    { "from": "move", "to": "idle", "fade": 0.2, "when": [{ "param": "speed", "op": "<=", "value": 0.1 }] },
    { "from": "any",  "to": "air",  "fade": 0.1, "when": [{ "param": "grounded", "op": "false" }] },
    { "from": "air",  "to": "idle", "fade": 0.1, "when": [{ "param": "grounded" }] }
  ]
}
```

- **`params`**: a name to `"float"`, `"bool"` or `"trigger"`, or to `{ "type", "default", "source" }`. A bool is 0 or 1; a
  trigger stays raised until a transition that waits for it fires, which uses it up. `source` feeds the parameter every
  frame from the entity's `CharacterController`: `speed` (how fast it moves over the ground), `forwardSpeed` and
  `sideSpeed` (the same movement against where the entity faces: ahead and to its right, negative going back and to its
  left), `verticalSpeed` or `grounded`.
- **`states`** (a list, the first is the default unless `"default"` names one): a `name` and either a `clip`, or a `blend` over a float
  parameter: `clips` is a list of `{ "clip", "at" }`, and between two neighbours the two clips are mixed by where the value
  falls (one clip alone beyond the ends). A blend's clips play in step, whatever their lengths. A clip's own `speed` (1, above
  0) makes it go faster in the mix: the same walk can be there twice, at its own pace and quicker. Two parameters make a
  [blend in every direction](#walking-in-every-direction). A state also has `speed` (1) and `loop` (true). With
  `"time": "<a float parameter>"` the parameter says where in the clip it is, instead of the clock: 0.5 is halfway, 1.5 the
  same a lap later when it loops, and going down plays it backward. It is for what follows a distance and not the time: hands
  on a ladder's rungs (`self:climbing().height / rise`), a lever, a door. Events and transitions' `exitTime` go by it too, and
  `speed` does not count.
- **`transitions`** (checked in order, at most one fires per frame): `from` a state name or `"any"` (default; it never
  restarts the state it is in), `to`, `fade` seconds (0.2), `exitTime` (the share of the state's clip played before it may
  fire, 1 is the end; a transition with neither `exitTime` nor `when` waits for 1), and `when`, a list of conditions that
  must all hold: `{ "param", "op", "value" }` with `op` one of `>`, `<`, `>=`, `<=`, `==`, `!=` (floats), `"true"` or
  `"false"` (bool; the default for a bool), `"trigger"` (the default for a trigger).

### Walking in every direction

A character that faces its enemy while it moves walks ahead, back and to the sides. Give the blend **two parameters**, and
each clip its place on the plane they make (the first is x, the second y):

```json
"params": {
  "side":    { "type": "float", "source": "sideSpeed" },
  "forward": { "type": "float", "source": "forwardSpeed" }
},
"states": [
  { "name": "locomotion", "blend": { "param": ["side", "forward"], "clips": [
    { "clip": "Idle",         "at": [0, 0] },
    { "clip": "Walk",         "at": [0, 1.5] },
    { "clip": "Run",          "at": [0, 4] },
    { "clip": "Strafe_Left",  "at": [-3, 0] },
    { "clip": "Strafe_Right", "at": [3, 0] },
    { "clip": "Walk_Back",    "at": [0, -1.5] },
    { "clip": "Walk_Back",    "at": [0, -3], "speed": 2 }
  ] } }
]
```

At its place a clip plays alone; anywhere else the ones around the values are mixed, so diagonals need no clips of their
own. The places can be anywhere, in any number and order; beyond the farthest one, the clips on that side go on. Put each at
the velocity its feet cover, in units per second, and they do not slide. At most 8 clips are mixed at a time, those with
the largest shares.

`forwardSpeed` and `sideSpeed` come from the entity's own `CharacterController`. When the model is a child of the
character, or turns on its own, leave the sources out and set the parameters from the script, as
[`knight.lua`](../examples/assets/games/knight/scripts/knight.lua) does.

The file is read once and again when it changes on disk. A missing or invalid file is logged with the reason and the
machine does nothing. Scene and prefab files store the component as `"AnimationStateMachine": { "path": "animators/character.json",
"params": { "speed": 0.0 } }`; the state is not saved, a loaded scene starts in the default state.

```cpp
hero.setAnimator("animators/character.json");  // adds the machine (and an Animator), starts it in the default state
hero.setParam("speed", 3.5f);                  // or a bool: hero.setParam("grounded", true)
hero.trigger("jump");
hero.animationState();                         // "move"
engine.onAnimationStateChanged([](const GameEntity &e, const std::string &from, const std::string &to,
                                  const std::string &layer) { /* layer: "base", or a layer's name */ });
```

In Lua: `hero:setAnimator(path)`, `hero:setParam(name, number|boolean)`, `hero:param(name)`, `hero:trigger(name)`,
`hero.animationState`, and an entity script's `onStateChanged(self, old, new, layer)` (not called for the default state it
starts in; `layer` is `"base"` for the top-level states).

A manual `hero:play(clip)` (or `hero.play` in C++) takes the Animator over: the machine keeps running, evaluating
parameters and transitions, but stops driving the Animator until its next state change, which fades from the clip played
by hand. `setAnimator(path)` again restarts the machine. The Properties panel shows the machine (drop a file from the Assets
panel on its `File` field, or on an entity in the viewport), its current state, and a widget per parameter (a drag value, a
checkbox, a button for a trigger) to drive a character while the game plays, and under the state, each layer with its state
and its weight now (read only).

## Animator window

View > Animator (or "Open in Animator" in a Properties section, or double-click a file under `animators/` in Assets) opens a state machine file as a node graph. Each layer has its own canvas (the tabs above it), with the parameters on the left and the selected state, transition, layer or parameter on the right.

The timeline strip under the canvas shows the selected state's events on its clip (the "Timeline" button in the toolbar hides it). Each row is an event name; points are diamonds, windows are bars. The ruler is normalized (0 to 1), with seconds and frames when the clip's length is known (30 fps; a blend's cycle is normalized only). A drag moves a point or a whole window, or one edge of a window, snapped to frames (or to 0.01 when the length is unknown); hold Alt to move freely. Double-click on a row adds that name there; double-click below the rows, or "+ Event", asks for a name and point or window at the playhead. Right-click an event to rename it (or every event of its name in the state), convert it between point and window, or delete it; Delete removes the selected event. The playhead follows the running state, or can be dragged on the ruler when the state is not running. Events stay sorted by their start within a state.
- **Edit:** right-click the canvas for New state or New blend state, right-click a node for Set default, Make transition (then click the target) or Delete. Shift+drag from a node onto another makes a transition. Drag nodes to place them, middle-drag, Alt+drag or right-drag to pan, the wheel to zoom, F to frame all. While the window has the keyboard (or the mouse is over its canvas), Delete and Ctrl+C/V/D act on the canvas selection, not on the scene. Delete removes the selection. A transition's conditions, its priority among the transitions from the same state (Move up/Move down) and a state's clip, blend, speed, loop, root motion, foot IK and events are edited in the inspector. A blend by two parameters ("And by") shows its clips on a plane (the first parameter across, the second up): drag them to their places. While the game plays, an orange dot is where the parameters are, and each clip is as solid as its share of the pose.
- **Save:** Save writes the file in a compact layout (short objects on one line), keeping keys the editor does not know. A file that does not load is shown in red, and Save asks before writing it.
- **Undo:** each edit is an undo step, shared with Ctrl+Z for the scene. Revert drops the unsaved edits.
- **Live reload:** every valid edit that changes the machine (node moves do not) reaches the running machines at once (in edit mode and in Play), without restarting the scene. A running machine keeps its state if that state still exists, else it goes to the default, and keeps its parameter values. A file that fails to load keeps the last version that did running (the error goes to the log). Its live state shows a progress bar of the clip it plays.
- **Positions:** node positions are kept in a top-level `"editor"` object (`"positions": {"base": {"locomotion": [x, y]}}`). The runtime ignores it. A state without a position is laid out automatically.

## Animation layers

A state machine file can have layers that play over the top-level states (the base layer, called `"base"`): swing a sword
or block with the upper body while the legs go on walking, flinch when hit. Each layer is a machine of its own, with
states and transitions in the same syntax; the parameters are shared by all of them, and a file without `"layers"` works
as it always did.

```json
"layers": [
  { "name": "upper",
    "mask": { "spine": 0.5, "chest": 1 },
    "weight": 1.0,
    "states": [ { "name": "none" }, { "name": "attack", "clip": "1H_Melee_Attack_Chop", "loop": false } ],
    "transitions": [
      { "from": "none",   "to": "attack", "fade": 0.1, "when": [{ "param": "attack" }] },
      { "from": "attack", "to": "none",   "fade": 0.2 } ] },
  { "name": "hit", "additive": true, "mask": ["spine"],
    "states": [ { "name": "none" }, { "name": "flinch", "clip": "Hit_A", "loop": false, "reference": "Idle" } ],
    "transitions": [ ... ] }
]
```

- **`name`**: not empty, not `"base"`, not used twice. Layers apply in file order, each over the result of the ones before.
- **`mask`**: the nodes (bones) the layer acts on: a list of names (weight 1 each) or `{ "spine": 0.5, "head": 0 }`. A node
  takes the weight of the nearest node listed above it in the skeleton (itself included), 0 when there is none, so
  `["spine"]` is the spine and everything under it (chest, arms, head), and a `0` carves a part out. Without a mask the
  whole skeleton is affected. A name the model lacks is logged once. The weights are worked out once per file and model.
- **`weight`**: a number from 0 to 1 (1), or the name of a float parameter (clamped to 0..1), to fade a layer by hand.
- **states**: as in the base, and a state with no `clip` and no `blend` is allowed here (and only here): while the layer is
  in it, the layer shows nothing. `"default"` names the first state to be in (the first by default).
- **`additive`**: instead of replacing the pose below, the layer adds what its clip does beyond a reference pose: the
  rotation change (the reference's inverse times the clip's, applied in the node's own space after what is below), the
  difference of the positions, and the ratio of the scales, all scaled by weight and mask. The reference is the first frame
  of the state's clip, or of the clip the state's `"reference"` names; a blend state uses the first frames of its clips,
  mixed by the blend, and a state's own reference is used for the whole state, so give a layer's states the same
  `reference` when they should not shift the pose against each other. A node the clip does not animate adds nothing.
- Entering a state that plays something: the layer's presence rises from 0 to 1 over the transition's `fade`, showing only
  the new clip. Entering an empty state: the presence falls to 0 over the fade while the old clip plays on. From one clip
  to another the poses crossfade. Interrupting a fade starts from the presence it had reached, so nothing jumps. A layer
  whose weight times presence is 0 is not sampled (its states go on running).
- **Triggers** are used up after every layer has had its turn in the frame, so two layers waiting for the same trigger
  both react; within a layer at most one transition fires per frame, as in the base.
- A manual `play` takes over only the base layer; the other layers go on on top of it. They also apply over the rest pose
  when the base clip is missing from the model. Restarting the machine puts every layer back in its default state, and a
  file that changes on disk is matched layer by layer by name (new layers start in their default state).

```cpp
hero.animationLayerState("upper");   // "attack"; "" for a layer the file has not, "base" is animationState()
hero.animationState("upper");
```

In Lua: `hero:animationLayerState("upper")`. [`examples/assets/games/knight/animators/knight.json`](../examples/assets/games/knight/animators/knight.json) is the knight's
machine: a locomotion blend by `side` and `forward` (idle, walking, running, strafing and walking back, at the speeds their
feet cover, so they do not slide),
jump, landing, dodge and death in the base, an `upper` layer for the sword swings (two in a combo if the button is pressed
again) and the shield, and an additive `hit` layer. [`examples/assets/games/knight/scenes/character.json`](../examples/assets/games/knight/scenes/character.json) puts it
in a small level with [`examples/assets/games/knight/scripts/knight.lua`](../examples/assets/games/knight/scripts/knight.lua) (`./bin/engine scene ../examples/assets/games/knight/scenes/character.json`:
WASD runs, Shift walks, the mouse turns the camera, Space jumps, the left mouse button attacks, the right
one blocks, Q dodges (by root motion, below), H plays a hit, K lies down). A training dummy stands a few steps ahead: the sword only hurts
during the `damage` window of each swing (animation events, below), the dummy flinches once per swing whose blade passes through it,
falls after three hits and gets up a few seconds later.

## Animation events

A state can name moments and windows of its clip, and the game hears of them: a sword that only hurts during part of a
swing, invulnerability during a dodge, a footstep. In the state's JSON, base or layer, clip or blend:

```json
{ "name": "attack", "clip": "1H_Melee_Attack_Chop", "loop": false,
  "events": [ { "name": "swoosh", "at": 0.3 }, { "name": "damage", "from": 0.35, "to": 0.6 } ] }
```

- **`at`** is a moment (a *point* event), **`from`** and **`to`** a window (both, `from` less than `to`; not mixed with
  `at`). All are shares of the clip, 0 its start and 1 its end (the unit of `exitTime`); in a blend, of the cycle. A state
  with no clip to put them on (a layer's empty state), a share outside 0..1, or a missing name makes the file not load,
  with the reason in the log.
- **Measured on the playback clock**, the one that moves the clip (so it follows the state's `speed`, a loop, a blend's
  mix), not on the seconds in the state. A point fires once each time the clock crosses it: `at: 0` in the first frame
  the clock moves after the state is entered, `at: 1` when a clip that plays once reaches its end, and in a loop once per
  lap (`at: 0` and `at: 1` both at each turn, the end of a lap first), several laps in one frame included. Going backwards
  (negative `speed`) crosses them too. Nothing fires while the clock stands still: paused, `speed` 0, a clip that has
  ended, `Animator.playing` false.
- **A window** has a `begin` when the clock enters `[from, to)` and an `end` when it leaves; a frame that jumps over a
  window gives both, in that order, and a loop opens and closes it every lap (`to: 1` closes it at the end of a clip that
  plays once). **Every begin gets its end**: when the state is left (by any transition, in its layer), the machine is
  restarted or removed (`setAnimator`, the component removed), a manual `play` takes the base over, the definition is
  read again without it, the layer disappears, or the layer's weight times presence is 0 (it shows nothing: it is silent
  then). Destroying the entity tells nobody and keeps nothing.
- **Only the state the layer is in** speaks: never a clip that is fading out, a blend's events fire once (not per clip),
  a clip played by hand is silent on the base, and a state whose clip the model lacks has none.
- **Order**: in the order crossed within a layer, the base first and then the layers in file order, after the frame's
  state changes. They are collected while the machines run and delivered after, so a listener may destroy entities, call
  `setAnimator`, trigger or play; the entity is checked to be alive before each call, and the windows a listener closes
  are heard in the same frame.
- A file with no `events` costs nothing, and a state without them a check of its list: no allocation, no string work.

```cpp
engine.onAnimationEvent([](const GameEntity &e, const AnimationEvent &event) {
    // event.name, event.phase (Fire, Begin, End), event.layer ("base" for the top-level states), event.state
    if (event.name == "damage")
        e.inAnimationWindow("damage");   // true for a Begin, false for an End
});
hero.inAnimationWindow("invulnerable");  // true from its begin until its end, in any layer
```

In Lua the script of the entity that has the machine (the one `onStateChanged` goes to; nothing is passed up to a parent,
so a script that wants a child's windows asks `child:inAnimationWindow(name)` each frame) gets
`function onAnimationEvent(self, name, phase, layer)`, with `phase` "fire", "begin" or "end". The editor's inspector shows the
open windows next to the state and the layers. The knight's machine has a `damage` window on each swing (found by
measuring where the sword moves fast in front of it), `invulnerable` during the dodge and `step` at the two foot plants
of the locomotion cycle; [`examples/assets/games/knight/scripts/knight.lua`](../examples/assets/games/knight/scripts/knight.lua) asks the model whether `damage` is open
and sweeps the sword's hitbox ([bone sockets and hitboxes](characters.md#bone-sockets-weapon-hitboxes-and-hidden-parts)) while it is.

## Root motion

A clip can move its root bone, a character that lunges, rolls or climbs. By default that slides the mesh away from the
entity that is supposed to be there; with root motion the root's **horizontal** movement is taken out of the pose (the root
stays where the clip starts, so the mesh stays on the character) and given to the character instead. It is opt-in per
state, in the machine's file:

```json
{ "rootBone": "root",
  "states": [
    { "name": "dodge", "clip": "Dodge_Forward", "loop": false, "rootMotion": { "scale": 6.3 } },
    { "name": "roll",  "clip": "Roll", "rootMotion": { "rotation": true } },
    { "name": "lunge", "clip": "Lunge", "rootMotion": true } ] }
```

- **`rootMotion`** is `true`, or `{ "scale": 1, "rotation": false }`: `scale` multiplies the movement (a clip authored in
  place with a token root movement, like the knight's 0.25 units, can be given the distance the game wants);
  `rotation` also takes the root's turn about the vertical axis out of the pose and turns the character by it. Only the
  states of the base layer have it (a layer's does not load: layers do not move the character).
- **`rootBone`** (graph level) names the node whose movement counts. Without it, it is the first node at the top of the
  skeleton (the scene's node and its children, in order) that some clip moves, else the skeleton's root; which one was picked
  is logged once per model. The root's own parents are taken at their rest transform.
- **What moves**: the delta of the root's translation between the previous and the current clock of the clip, so loops
  (also several laps in a frame), a clip that stops at its end, a negative `speed`, and blends (the clips' deltas mixed
  like the pose) are exact. A crossfade moves by each side's delta times its share of the pose (`mix` for the clip that comes in,
  `1 - mix` for the one going out), and a side whose state has no root motion adds none: the character
  does not jump when a state with root motion is entered or left. **Vertical is never taken**: `y` stays in the pose
  (gravity, slopes and steps are the CharacterController's), and the layers have none.
- **Who moves**: the delta goes through the model entity's world transform (its scale and turn count) and moves the nearest
  entity, from the one with the machine up its parents, that has a `CharacterController` (the knight's capsule moves though the
  machine is on its child model), as a velocity for that physics step (`move`), so walls, slopes and steps still apply. With no
  `CharacterController` anywhere it moves the machine entity's own `Transform` (not the topmost parent: the entity that
  is animated is the one the animation is about; parent a `CharacterController` to move the whole). The turn, when asked, goes
  to the `Transform` of the same entity.
- **Who owns the movement**: while a state with root motion is active (its share of the pose is above 0, which includes the
  fade out of it), root motion owns the horizontal `move` of that character: what a script (`entity:move`) or a `NavAgent`
  sets is replaced, and the next frame after it ends it is given back. `entity:rootMotionActive()` (on the model or on the
  character it moves) says whether that is so, and `entity:rootMotionDelta()` is what it moved the entity by in the last
  step, in the world. A script that plays an attack with root motion should therefore not also move the character.
- **Order**: the animation is evaluated after physics, so the delta of frame *n* is applied in the physics step of frame
  *n + 1*: the body is one frame behind the clip. The pose never is (the root is pinned, the mesh is the body's child), so
  nothing slides; the extra frame shows only as the character starting to move, and stopping, a frame after the clip.
- **A clip played by hand**: `hero:play("Roll", { rootMotion = true })` or `{ rootMotion = { scale = 2, rotation = true } }`
  (also `{ fade = 0.1, loop = false, rootMotion = true }`; C++: `play(clip, fade, loop, RootMotion{true, 2.0f, true})`). Playing
  it again without the option takes it back.

The knight's dodge ([`examples/assets/games/knight/animators/knight.json`](../examples/assets/games/knight/animators/knight.json)) is `Dodge_Forward` with
`"rootMotion": { "scale": 6.3 }`: the clip moves its root 0.25 units in 0.4 s and the model is scaled 0.8, so the scale
makes it cover about 1.2 m, what the script's push used to (the script only turns the knight toward the dodge). Death keeps
its movement in the hips, below the root, so the mesh falls where the knight is. Costs nothing for the states without it.

## Paired animations

A backstab, a riposte, a grab: one animation made for two. `pair` puts both in place and starts both sides together:

```lua
if player:pair(guard, {
  state = "stab", targetState = "stabbed",   -- states of their animation state machines (or clip, targetClip)
  offset = vec3(0, 0, -1.6),                 -- where the guard is, as the player sees it: 1.6 ahead
  turn = 0,                                  -- the guard's back to the player; 180 (the default) is face to face
}) then ... end

function onPairEnded(self, other, broken)    -- on the scripts of both, when it is over
end
```

- **Who moves.** The one who pairs goes to its place beside the target; with `bringTarget` the target goes instead (a boss
  that pulls the player in). It takes `blend` seconds (0.15), and the animations fade in over `fade` (0.1).
- **Held in the air.** With `bone`, the other one's middle is held by a bone of the one who stays and goes wherever the
  animation takes it: lifted by a hand, swung, slammed down. `offset` is then from the bone, in its axes and scale, as in
  `attachTo`. For a fixed height without a bone, give the `offset` a `y`: how much higher the target's feet are. Held so, neither
  gravity nor steps count. Let go, a character goes on up or down at the speed the bone was taking it, and falls; from rest, if
  something was keeping it from its place. (What has no `CharacterController` stays where it was let go.)
- **While it lasts** nothing else moves or turns the two: not their scripts' `move`, not their agents. They do not push
  each other, but walls, steps and gravity count as ever. The root motion of the one who stays carries both along; with
  `hold = false`, once in place each goes where its own root motion takes it.
- **It ends** when the state or the clip of either is over, and what the other one plays goes on: give the victim a
  state that leads to a fall or to getting up. A side with neither a state nor a clip goes on with what it plays and does not
  end the pair, so a boss may take hold of someone in the middle of its thrust.
- **It is broken off** (`broken` is true) by `stopPair()`, and when one of them is destroyed (or the model whose bone it is), goes limp, is teleported or
  gets stuck more than 1.5 units from its place (behind a wall, or under a ceiling).
- **`pair` is false** when they cannot now (one is limp, on a NavLink or in another pair), and, with a warning in the log,
  when a state or a clip is not there. It does not ask how far apart they are, nor who may do it to whom: that is the game's
  to check first. `pairedWith()` is the other one, or `nil`.
- **The blow** is the game's too: windows of the states ([Animation events](#animation-events)) say when the blade goes in.
  While `pairedWith()` is there, other blows should miss both.
- A character that is the child of another entity cannot be paired. A pair is not kept in save games.

```lua
boss:pair(player, { targetState = "impaled", bringTarget = true, bone = "handslot.r", offset = vec3(0, 0.95, 0) }) -- on its blade
```

The duel has the three of them, as data, in
[`combat/critical.lua`](../examples/assets/games/duel/scripts/combat/critical.lua).

C++: `GameEntity::pair(target, PairOptions)`, `stopPair`, `pairedWith`, `Engine::onPairEnded`.
