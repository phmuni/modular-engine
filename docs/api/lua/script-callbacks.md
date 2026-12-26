<!-- Written by tools/generate_api_docs.py from templates/common/lua/types/engine.lua: edit the comments there, not this file. -->

# Script callbacks

The game script (assets/scripts/game.lua) has no `self`: `function onStart()`, `function onUpdate(dt)`, and its onReload gets nil.

### `properties`

The numbers, booleans, strings and vec3s the Properties panel lets you edit per entity. The values here are the defaults; the entity's own values are `self.<name>`. Other kinds of value are ignored.

### `onStart(self: Entity)`

Entity script: once before its first onUpdate.

### `onUpdate(self: Entity, dt: number)`

Entity script: every frame, with the seconds since the last one.

### `onContact(self: Entity, other: Entity, point: vec3, normal: vec3)`

Entity script: when a physics body of this entity touches another one. `point` and `normal` are the contact's (the normal is flipped for the other entity's call). Called on both entities' scripts.

### `onContactEnd(self: Entity, other: Entity)`

Entity script: when a physics body of this entity stops touching another one (called on both entities' scripts, once per pair of bodies when the last part of their shapes lets go, like onContact's start). Not called when either entity is destroyed (or its body rebuilt by changing its RigidBody or scale) while they touch. Character controllers count, as for onContact.

### `onJointBroken(self: Entity, force: number, torque: number)`

The entity's joint broke (past its breakForce or breakTorque): what it held then, in N and N\*m

### `onOverlap(self: Entity, other: Entity)`

Entity script: every frame two collision shapes overlap (called on both entities' scripts).

### `onReload(self: Entity)`

Entity script: after its file was saved and loaded again while the game runs (only if the script had started).

### `onStateChanged(self: Entity, old: string, new: string, layer: string)`

Entity script: its animation state machine (see Entity:setAnimator) moved from the state `old` to `new`, in the layer `layer` ("base" for the top-level states, else the name of one of the file's layers). Not called for the default state it starts in.

### `onAnimationEvent(self: Entity, name: string, phase: string, layer: string)`

An animation event of the entity's state machine (see docs/animation.md of the engine, "Animation events"): `phase` is "fire" for a moment of a clip, "begin" and "end" for a window of it; `layer` is "base" for the top-level states. Only the script of the entity that has the machine hears it, like onStateChanged.

### `onNavLink(self: Entity, link: Entity?, phase: "start"|"end")`

The entity, a NavAgent, came to a NavLink and leaves the ground (`phase` "start"), or is over it ("end"): play the animation here. `link` is the link's entity, nil if it is gone. Over a `manual` link the script sets self.position from "start" on (neither gravity nor `move` moves it), and calls self:finishNavLink() when it is there. One that is no agent hears the same as it gets on and off a ladder (self:climb).

### `onPairEnded(self: Entity, other: Entity?, broken: boolean)`

The pair the entity was in (`self:pair`) is over: the animation of either ended, or with `broken` it was cut short (stopPair, or one of them was destroyed, went limp or was taken elsewhere). `other` is nil if it is gone.

### `behavior`

The functions that the Action and Condition nodes of the entity's behavior tree call, by name (see docs/ai.md of the engine): `function behavior.swing(self, with)`, where `with` is the node's text. An action runs as a coroutine, so it may wait(); it worked unless it returns false. A condition answers at once, true or false.

### `onActionStopped(self: Entity, name: string)`

An action of the entity's behavior tree was interrupted before it ended: undo here what it left half done.

### `onMenuOpened(menu: string)`

Game script only: a menu (ui.menu, the pause menu too, named "pause") opened.

### `onMenuClosed(menu: string)`

Game script only: a menu closed.

### `onMenuAction(menu: string, name: string)`

Game script only: a button of a menu's document asked for `action('name')`. `menu` is the menu's name.

### `onAreaLoaded(scene: string)`

Game script only: a streamed area (see `streaming`) finished loading, its entities are there. `scene` is the file as the world file spells it. Also called for an area that was already open when streaming started.

### `onAreaUnloaded(scene: string)`

Game script only: a streamed area is gone (its entities destroyed).

### `onTeleported(entity: Entity)`

A teleport is over (Entity:teleport): the areas there are loaded and the game runs again. The entity's own script gets it as onTeleported(self), the game script as onTeleported(entity).

### `onLockChanged(target: Entity|nil)`

The camera's lock-on target changed (camera.lockOn, unlock, a switch, or the lock letting go by itself); target is nil when it let go. The followed entity's own script gets it as onLockChanged(self, target), the game script as onLockChanged(target).

### `onSceneLoaded(path: string)`

Game script (and --script) only: a scene replaced the ones that were open (engine.loadScene, the editor's File > Open), its entities are there. `path` as it was asked for. Not called for additive scenes or streamed areas. A game whose scene that is not can put its menus, HUD (ui.unload) and music away.
