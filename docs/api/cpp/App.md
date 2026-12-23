<!-- Written by tools/generate_api_docs.py from src/engine/app.h: edit the comments there, not this file. -->

# App

Declared in [`engine/app.h`](../../../src/engine/app.h).

Base class for user applications.

### `setup`, `update`

```cpp
virtual void setup(Engine &engine) = 0;
virtual void update(Engine &engine, float deltaTime) = 0;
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
