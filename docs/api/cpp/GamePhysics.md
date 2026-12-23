<!-- Written by tools/generate_api_docs.py from src/engine/gamePhysics.h, src/foundation/collisionLayers.h: edit the comments there, not this file. -->

# GamePhysics

Declared in [`engine/gamePhysics.h`](../../../src/engine/gamePhysics.h).

The game API for the physics world: rays and shapes against it, contacts, gravity and the collision layers. Lua's `physics` table is this class (see scripting/lua), reached from C++ as engine.physics(). Bodies come from RigidBody components and characters from CharacterController ones; what is about one of them (velocity, impulses, its joint) is on its handle, GameEntity.

### `raycast`

The nearest body along a ray; `accept` skips entities it returns false for, and only bodies on the layers in `layerMask` (see CollisionLayers::maskOf) are hit. Characters are not hit: see QueryOptions.

```cpp
std::optional<RayHit> raycast(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance,
                              const std::function<bool(Entity)> &accept = nullptr,
                              uint32_t layerMask = CollisionLayers::kAllLayers) const;
```

The same with options: layers, entities to ignore, and `characters` to let the ray hit character controllers, which it passes through by default

```cpp
std::optional<RayHit> raycast(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance,
                              const QueryOptions &options) const;
```

### `raycastBoxes`

The nearest Collision box along a ray, which is not a physics body, within maxDistance, on the layers in `layerMask` (all by default); see CollisionSystem::raycast

```cpp
std::optional<RayHit> raycastBoxes(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance,
                                   const std::function<bool(Entity)> &accept = nullptr,
                                   uint32_t layerMask = CollisionLayers::kAllLayers) const;
```

The same with options: the layers and entities to ignore (`characters` does nothing here)

```cpp
std::optional<RayHit> raycastBoxes(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance,
                                   const QueryOptions &options) const;
```

Only entities that have component T, e.g. raycastBoxes&lt;Enemy>(muzzle, forward, 100.0f)

```cpp
template <typename T>
std::optional<RayHit> raycastBoxes(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance) const;
```

### `raycastModels`

The nearest triangle of a visible model or terrain along a ray, with the surface normal there (see ModelQueries); `accept` skips entities it returns false for

```cpp
std::optional<RayHit> raycastModels(const glm::vec3 &origin, const glm::vec3 &direction,
                                    float maxDistance = std::numeric_limits<float>::max(),
                                    const std::function<bool(Entity)> &accept = nullptr) const;
```

### `overlapSphere`, `overlapBox`

The entities whose bodies overlap a sphere or a box (`rotation` in degrees, as a Transform's), each once; sensors count. The options are the raycast's: layers, entities to ignore, and characters (left out by default).

```cpp
std::vector<Entity> overlapSphere(const glm::vec3 &center, float radius, const QueryOptions &options = {}) const;
std::vector<Entity> overlapBox(const glm::vec3 &center, const glm::vec3 &halfExtents,
                               const glm::vec3 &rotation = glm::vec3(0.0f), const QueryOptions &options = {}) const;
```

### `sweepCapsule`

Sweeps a capsule (segment `fromStart..fromTip` at the start of the step to `toStart..toTip` at the end, `radius` thick) across both translation and rotation, returning each hit entity once (earliest hit first) with its contact point and surface normal.

```cpp
std::vector<RayHit> sweepCapsule(const glm::vec3 &fromStart, const glm::vec3 &fromTip, const glm::vec3 &toStart,
                                 const glm::vec3 &toTip, float radius, const QueryOptions &options = {}) const;
```

### `contacts`, `contactEnds`, `jointBreaks`

The pairs of bodies that started touching during the last update, those that stopped, and the joints that came apart. Nothing is reported to have stopped for an entity destroyed while touching.

```cpp
const std::vector<PhysicsContact> &contacts() const;
const std::vector<PhysicsContactEnd> &contactEnds() const;
const std::vector<PhysicsJointBreak> &jointBreaks() const;
```

### `forEachContact`, `forEachContactEnd`

The contacts between an entity with component A and one with B, as fn(Entity, A &, Entity, B &), each pair once, e.g. forEachContact&lt;Player, Coin>; and the same for those that stopped touching

```cpp
template <typename A, typename B, typename Fn> void forEachContact(Fn &&fn) const;
template <typename A, typename B, typename Fn> void forEachContactEnd(Fn &&fn) const;
```

### `layers`

The collision layers and which of them collide: the names bodies, characters and Collision boxes are put on (RigidBody::layer, GameEntity::setLayer), the matrix, and the masks raycasts take. Set them up in `setup`; a Lua project's project.json does it for you. See CollisionLayers.

```cpp
CollisionLayers &layers() const;
```

### `gravity`, `setGravity`

```cpp
glm::vec3 gravity() const;
void setGravity(const glm::vec3 &gravity);
```

### `setInterpolation`, `interpolation`

On (as the engine starts, except in --deterministic runs), dynamic bodies and characters show the simulation between its last two steps, so they move smoothly at any frame rate. Off, each frame shows the last step as it is.

```cpp
void setInterpolation(bool on);
bool interpolation() const;
```

## CollisionLayers

### `kMaxLayers`, `kBuiltInLayers`, `kAllLayers`, `kDefaultLayer`

```cpp
static constexpr int kMaxLayers = 32;
static constexpr int kBuiltInLayers = 7;
static constexpr uint32_t kAllLayers = 0xFFFFFFFFu; // a layer mask with every layer in it
static constexpr const char *kDefaultLayer = "default";
```

### `reset`

Back to the built-in layers, all colliding

```cpp
void reset();
```

### `count`, `name`, `names`

```cpp
int count() const;
const std::string &name(int index) const;
const std::vector<std::string> &names() const;
```

### `indexOf`

The layer's number, or -1 for a name no layer has

```cpp
int indexOf(std::string_view name) const;
```

### `resolve`

The layer's number, with the default layer (0) for an empty or unknown name

```cpp
int resolve(std::string_view name) const;
```

### `add`

Defines a layer (the number of the one already so named, if there is); -1 when all 32 are taken or the name is empty

```cpp
int add(std::string_view name);
```

### `remove`

Removes a layer a game defined (not a built-in one): its components fall back to "default"

```cpp
bool remove(std::string_view name);
```

### `collide`

Whether things on these layers interact

```cpp
bool collide(int a, int b) const;
```

By name; one that is no layer counts as "default"

```cpp
bool collide(std::string_view a, std::string_view b) const;
```

### `setCollide`

False when either name is not a layer

```cpp
bool setCollide(std::string_view a, std::string_view b, bool collide);
```

### `allCollide`

Every pair collides: the state nothing was configured in, where checks can be skipped

```cpp
bool allCollide() const;
```

### `maskOf`

The mask of the named layers (bit n is layer n), for raycasts. Names that are no layer are left out and, when `unknown` is given, added to it.

```cpp
uint32_t maskOf(const std::vector<std::string> &layers, std::vector<std::string> *unknown = nullptr) const;
```

### `version`

Changes whenever the layers or the matrix do, for what keeps a copy of the result (bodies)

```cpp
uint32_t version() const;
```

### `fromJson`

project.json's "layers": { "names": ["water"], "ignore": [["enemy", "enemy"]] } (the layers a game defines, and the pairs that do not collide). Reading starts from the built-in layers.

```cpp
void fromJson(const nlohmann::json &json);
```

### `merge`, `toJson`

The same format, added to what there is instead of replacing it: new names are defined, listed pairs stop colliding, and nothing is removed or switched back on (a scene's layers on top of the project's)

```cpp
void merge(const nlohmann::json &json);
nlohmann::json toJson() const;
```

### `isDefault`

Whether there is nothing to write: a game that never touched the layers has no "layers" in its project.json

```cpp
bool isDefault() const;
```

### `saveToProjectFile`

Writes `layers` into the project file, leaving the rest of it as it is (or taking the key out when default)

```cpp
bool saveToProjectFile(const std::string &path) const;
```
