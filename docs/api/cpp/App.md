<!-- Written by tools/generate_api_docs.py from src/engine/app.h: edit the comments there, not this file. -->

# App

Declared in `engine/app.h`.

A game's own C++ code: what the engine calls. Override what the game needs; a project written in Lua alone needs none. runProject (engine/project.h) runs it with the scenes and the script the project's project.json names.

### `setup`

Once, after the engine started and before the first scene loads: register components, hand functions to the scripts

```cpp
virtual void setup(Engine & /*engine*/);
```

### `update`

Every frame; deltaTime is in seconds of game time

```cpp
virtual void update(Engine & /*engine*/, float /*deltaTime*/);
```

### `onSceneLoaded`

After Engine::loadScene replaced the entities; entities the app kept handles to are gone

```cpp
virtual void onSceneLoaded(Engine & /*engine*/, const std::string & /*path*/);
```

### `onPlayStopped`

After the editor's Stop put back the entities and components it saved on Play. Entity handles taken before Play are valid again; state the app keeps in its own members (not in components) may want resetting here.

```cpp
virtual void onPlayStopped(Engine & /*engine*/);
```
