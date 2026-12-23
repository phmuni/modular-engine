<!-- Written by tools/generate_api_docs.py from templates/common/lua/types/engine.lua: edit the comments there, not this file. -->

# Components

### Transform

An entity's position, rotation (degrees) and scale.

| Field | Type | |
| --- | --- | --- |
| `position` | `vec3` |  |
| `rotation` | `vec3` |  |
| `scale` | `vec3` |  |

### Light

A light component. It is placed and aimed by its entity: a spot light on a child entity (a headlight, a torch) turns with its parent.

| Field | Type | |
| --- | --- | --- |
| `color` | `vec3` |  |
| `intensity` | `number` |  |
| `range` | `number` | How far a point or spot light reaches, in world units: it falls off like the inverse square of the distance and is exactly 0 at the range |
| `mode` | `"realtime"\|"mixed"\|"baked"` | What engine.bakeLighting does with it: "mixed" bakes the light it bounces off static models (its direct light stays real time), "baked" all of it (the scene needs a Lightmap) |
| `flicker` | `"none"\|"torch"\|"pulse"\|"faulty"\|"script"` | How its brightness changes by itself; "script": the game changes it, through `dimmer`. What a mixed or baked light bounced follows, when it was baked with any of these but "none" |
| `flickerSpeed` | `number` | 1 is the normal speed |
| `flickerAmount` | `number` | How much of the light the flicker takes away at most, from 0 to 1 |
| `dimmer` | `number` | Times the intensity: 0 is off, 1 (the default) as it is. Change this one, not `intensity`, to put out a light whose bounce is baked |

### ParticleEmitter

The particle emitter of an entity (`entity.particles`). Colors are an rgb vec3 with the alpha apart, so setting `startColor` keeps the alpha. Whatever you change applies to the particles emitted from then on.

| Field | Type | |
| --- | --- | --- |
| `active` | `boolean` | Whether it emits continuously (false: it only emits when you call Entity:burst; live particles keep flying) |
| `emitRate` | `number` | Particles per second while active |
| `lifetime` | `number` | Seconds a particle lives (varies by up to 20%) |
| `speed` | `number` | Initial speed |
| `speedVariance` | `number` |  |
| `size` | `number` | Initial size |
| `sizeDecay` | `number` | Size at the end of life, as a fraction of the size at the start |
| `gravity` | `vec3` |  |
| `startColor` | `vec3` | Color at birth (rgb) |
| `startAlpha` | `number` |  |
| `endColor` | `vec3` | Color at the end of life (rgb) |
| `endAlpha` | `number` |  |
| `direction` | `vec3` | The way a cone or box emitter points |
| `offset` | `vec3` | From the entity's position |
| `spread` | `number` | How far the cone opens (0: a line) |
| `maxParticles` | `integer` | The most alive at once; emitting and Entity:burst stop there |
| `additive` | `boolean` | Additive blending (glowing) instead of alpha |
| `friction` | `number` |  |
| `shape` | `string` | "cone", "sphere", "box" or "ring" |
| `radius` | `number` | Of the "sphere" shape |
| `surfaceOnly` | `boolean` | "sphere": spawn on its surface instead of inside |
| `innerRadius` | `number` | "ring" |
| `outerRadius` | `number` | "ring" |
| `thickness` | `number` | "ring": half its height |
| `halfExtents` | `vec3` | "box" |
| `count` | `integer` | (read-only) particles alive now |

### Trail

A ribbon left behind by an edge that moves: a sword's swing, a projectile, a dash.

| Field | Type | |
| --- | --- | --- |
| `active` | `boolean` | Whether it leaves a ribbon (false: what there is fades) |
| `start` | `vec3` | One end of the edge, in the entity's own space |
| `tip` | `vec3` | The other end, where the ribbon is strongest |
| `lifetime` | `number` | Seconds until a piece of it is gone. Defaults to 0.2 |
| `startColor` | `vec3` | Color at the edge (rgb) |
| `startAlpha` | `number` |  |
| `endColor` | `vec3` | Color where it ends (rgb) |
| `endAlpha` | `number` |  |
| `additive` | `boolean` | Additive blending (glowing, the default) instead of alpha |
| `count` | `integer` | (read-only) points it has now |
