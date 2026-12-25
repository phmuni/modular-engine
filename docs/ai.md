# Behavior trees

What a character does and when: a guard that walks its round, goes after the player it sees, strikes when in reach and
gives up a while later. A **behavior tree** is a file of nodes (`assets/ai/guard.behavior.json`) that the editor draws and
that shows which node is active while the game plays. The engine does the common parts (seeing, walking, turning,
waiting); the blows and the rules of your game stay in the entity's script.

## A first one

1. In Assets: **Create > Behavior Tree**. The new file already goes after the player when it sees them. Double-click opens
   it in the [editor](#the-editor).
2. Drag the file onto the character, in the view or in the Scene Explorer: it gets a `Behavior` component. To walk, the
   character needs a `NavAgent` and the scene a navigation map (see [Navigation](navigation.md)).
3. Tag the player `player`, and press Play.

From a script: `engine.create("Guard", { behavior = "ai/guard.behavior.json", agent = true, character = true })`.

## How a tree runs

Every frame, from the root. Each node **works**, **fails**, or is **still at it**, and its parent goes by that:

- A **Selector** tries its children in order until one works. Put the most important first.
- A **Sequence** does its children in order, as long as each works: checks first, then what to do.

```
Selector
├─ Sequence            Hunts the player
│  ├─ Sees             player, within 12
│  └─ Move To          player, within 1.5
└─ Sequence            Walks its round
   ├─ Patrol           Post A, Post B
   └─ Wait             1.5 s
```

**What is more important interrupts.** While the guard above walks its round, the Selector goes on asking whether the hunt,
which comes before, can begin: a branch that **begins with a check** takes over as soon as its checks pass. While it hunts,
the Sequence goes on asking its checks: when it no longer sees the player, the hunt ends, and the round goes on. Both nodes have a
**Keep checking** field (`recheck`) to turn this off. An action with **Finish once begun** (`finish`) is not
interrupted by either: a strike already swung. A Time Limit over it, a Parallel that ends and `enableBehavior(false)` do end it.

A branch whose checks pass but that fails all the same (no way to the player) waits a second before it interrupts what is
less important again, so a character does not hesitate between the two. When the root ends, it begins again on the next frame.

## The nodes

| Node | `type` | What it does |
|---|---|---|
| **Flow** | | |
| Selector | `selector` | Its children in order, until one works |
| Sequence | `sequence` | Its children in order, as long as each works |
| Parallel | `parallel` | Its children at the same time, `until` `all` or `any` of them end. Its checks must go on passing |
| Random | `random` | One of its children, by chance (each has a `weight`), and another if that one fails |
| **Modifiers** (one child) | | |
| Not | `invert` | Works when the child fails, and fails when it works |
| Always Works | `succeed` | For what is optional in a sequence |
| Repeat | `repeat` | The child again and again until it fails, or `times` times |
| Cooldown | `cooldown` | After the child ends, it cannot begin again for `seconds` |
| Time Limit | `limit` | Interrupts the child, and fails, after `seconds` |
| Chance | `chance` | Does the child `percent` of the times |
| **Checks** | | |
| Sees | `see` | The `target` is within `range`, in the field of view (`angle`) and not behind a wall. It goes on passing for `remember` seconds after losing sight, and can `store` where it was last seen |
| Is Near | `near` | The `target` is `closer` or `farther` (`when`) than `distance` |
| Memory Is | `check` | Compares a memory (`key`): `set`, `unset`, `equal`, `different`, `less`, `greater` (`is`) than `value` |
| Condition | `condition` | Asks a function of the script (`name`, `with`) |
| **Actions** | | |
| Action | `action` | Runs a function of the script (`name`, `with`, `finish`) |
| Wait | `wait` | `seconds`, or a time by chance between that and `upTo` |
| Move To | `move` | Walks to the `target`, following it, until `within` that distance, at `speed` (0: the agent's own). Fails when there is no way, unless `nearest`: then it goes as near as it can and waits for one |
| Patrol | `patrol` | Walks to the next of its `points` (names of entities, with commas) and ends; the next time, to another. `random`: in any order |
| Face | `face` | Turns to the `target`, `speed` degrees per second, until `angle` degrees are left |
| Animation Trigger | `trigger` | Fires a trigger (`name`) of the [state machine](animation.md) and, with `wait`, stays until the state it goes to is left |
| Set Memory | `set` | Gives a memory (`key`) a `value`; none forgets it |
| Run Tree | `tree` | Another file as part of this one |

A `target` is a tag (the nearest entity that has it), an entity's name, or `$name` for an entity in memory; Move To
also goes to a place in memory. Any node can have a `note`, which the editor shows on it.

## One tree, many characters: `$name`

Each entity with a tree has a **memory**: named values (true or false, a number, a text, a place, an entity). A field that
reads `$reach` is the entity's own `reach`, so one file serves the guard with the sword and the one with the spear. The
file's `"values"` are what an entity without its own reads:

```json
{
  "format": "keep-behavior",
  "values": { "reach": 1.4, "round": "" },
  "root": {
    "type": "selector",
    "children": [
      { "type": "sequence", "children": [
        { "type": "see", "target": "player", "range": 12, "remember": 5 },
        { "type": "move", "target": "player", "within": "$reach" },
        { "type": "action", "name": "swing", "finish": true }
      ] },
      { "type": "patrol", "points": "$round" }
    ]
  }
}
```

Properties, **Behavior Tree** lists the values a character's tree reads and gives it its own, saved in the scene. While the
game plays, `set` nodes, `store` and scripts change them; that is not saved. A tree that runs others hands them its values
in place of theirs.

## The game's own actions and conditions

They are functions in the `behavior` table of the entity's script:

```lua
behavior = {}

-- An action runs as a coroutine: it may wait(). It worked, unless it returns false.
function behavior.swing(self, with)
  self.model:trigger("attack")
  wait(0.6)
end

-- A condition answers at once.
function behavior.isHurt(self, with)
  return self.health < (tonumber(with) or 50)
end

-- An action was interrupted before it ended
function onActionStopped(self, name)
  if name == "swing" then self.sword:sweep(false) end
end
```

`with` is the node's text (`$name` works in it), "" when it has none. A tree waits for its entity's script to have run
`onStart`. An error in one of these functions stops the script, as in any callback, and the node fails.

| Lua | C++ (`GameEntity`) | |
|---|---|---|
| `e:setBehavior("ai/guard.behavior.json")` | `setBehavior` | Another tree; `""` takes it off |
| `e:behavior()` | `behavior` | The file, or `""` |
| `e:enableBehavior(false)`, `e:behaviorEnabled()` | `enableBehavior`, `behaviorEnabled` | Off, what it was doing ends at once: for a character that dies. On again, it begins from the root |
| `e:setMemory("angry", true)`, `e:memory("angry")` | `setMemory`, `memory` | Values, places and entities; `nil` forgets |

In C++, an action is called every frame until it returns something other than `Running`. The entity's script is asked first.

```cpp
engine.registerAction("swing", [](GameEntity &self, const BehaviorCall &call) {
  if (call.time == 0.0f) // the first call
    self.trigger("attack");
  return call.stopped || call.time > 0.6f ? BehaviorStatus::Success : BehaviorStatus::Running;
});
engine.registerCondition("isHurt", [&engine](GameEntity &self, const std::string &with) {
  return engine.get<Health>(self.id()).value < 50.0f;
});
```

`call.stopped` is true in one last call when something interrupted it. Register them in `setup`, before the scene loads.

## The editor

Double-click a `.behavior.json` in Assets, press **Open** in Properties, or use View > Behavior Tree.

![The Behavior Tree window while an enemy hunts the player](images/behavior-tree.png)

- **Reading**: the root is at the top left, the children of a node to its right, in the order they are tried. The colors tell
  flow, modifiers, checks and actions apart. The wheel zooms, the middle or right button pans, and `F` shows it all.
- **Editing**: click a node for its fields. Its **+** adds a child; right-click has the rest (add after it, put it under
  a new node, change its type, duplicate, copy, remove). Drag a node onto the middle of another to put it there, or onto its upper
  or lower edge to go before or after it. `Delete` removes, the arrows walk through the tree, `Ctrl`+`Up` and `Down` reorder.
  Undo and redo work as in the rest of the editor.
- **`$`** beside a field reads it from the memory. With nothing selected, the right side lists the tree's values.
- **While the game plays**: what is active has a green border, and the dot on a node tells how it ended last (green: it worked, red:
  it failed; dim after half a second). The list in the toolbar, or selecting a character in the scene, chooses whose; its memory is
  on the right. **Follow** keeps the active node in sight, until you move the canvas.
- **Edits run at once** in the characters that use the file, before you save. Changed values do not interrupt what they
  are doing; changed nodes start the tree again. With a problem in it (the toolbar counts them, the node has a red border), the last
  version without any goes on. Closing without saving brings the file's version back.

A game in development reads a tree again when its file is saved, by this editor or another program. An exported game does not.

## An example

The enemy knights of [`character.json`](../examples/assets/games/knight/scenes/character.json) run
[`enemy.behavior.json`](../examples/assets/games/knight/ai/enemy.behavior.json): each has its own `patrol`, and
[`enemy_knight.lua`](../examples/assets/games/knight/scripts/enemy_knight.lua) has only the blow, the turn of the head and what a hit does.
Run it with `cd bin && ./engine scene ../examples/assets/games/knight/scenes/character.json`, press `F2`, and
double-click the file in Assets.
