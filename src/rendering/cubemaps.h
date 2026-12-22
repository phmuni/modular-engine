#pragma once
// Cubemaps at run time (see components/cubemap.h): what each probe in the open scenes captured, the
// GL cube map array that holds all their reflections, and the per-draw choice of which probes light a thing.
//
// A probe's data is its pre-filtered reflections (the same kind of map as the sky's, ibl.h: kPrefilterSize with
// kPrefilterLevels mip levels, whatever resolution it was captured at) and its diffuse light as spherical harmonics
// (sphericalHarmonics.h). It comes from the probe's baked file, or when there is none from a capture made when the
// scene loads (RenderSystem does those: the capture draws the scene). All probes' reflections live in one
// GL_TEXTURE_CUBE_MAP_ARRAY, a cube per probe, so the lit shader needs one texture unit for any number of them; it is
// made again when it is too small (a scene loads) from the data kept on the CPU (about 0.8 MB each); probes that go
// leave their cube for others. Probes are static: nothing here runs per frame but a walk over the probe components.
//
// The baked file is a small binary: a magic and version, the capture's resolution, a hash of what the bake depended
// on (position, size, resolution: when it differs from the probe's now the file is "stale"), the 9 SH coefficients, and
// the reflection cube's levels as RGB16F, level by level and face by face (+X -X +Y -Y +Z -Z).

#include "components/cubemap.h"
#include "foundation/ecs/componentManager.h"
#include "foundation/ecs/entityManager.h"
#include "rendering/ibl.h"
#include "rendering/resources/shader.h"
#include <cstdint>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <string>
#include <vector>

// What a capture or a baked file holds for one probe
struct ProbeData {
  int resolution = 128; // the capture's face size
  uint64_t hash = 0;    // probeHash() of the probe when it was captured
  Sh9 sh{};
  std::vector<uint16_t> texels; // RGB16F: texelCount() halves

  bool valid() const { return texels.size() == texelCount(); }
  // Halves in one probe's cube: 3 channels, 6 faces, every mip level
  static size_t texelCount();
};

// What a bake depends on: the probe's position, box, resolution, and (when inside an area with a sky) the area sky
// path (not its blend, intensity or box projection, which apply when drawing). Existing probes outside area skies
// pass an empty `skyPath` and keep the exact same hash.
uint64_t probeHash(const glm::vec3 &position, const Cubemap &probe, const std::string &skyPath = {});

enum class ProbeFileResult { Ok, Missing, Invalid };
bool writeProbeFile(const std::string &path, const ProbeData &data);
// `why` says what was wrong with an Invalid file (a bad magic or version, a short file)
ProbeFileResult readProbeFile(const std::string &path, ProbeData &data, std::string &why);

class Cubemaps {
public:
  static constexpr int kMaxPerDraw = 4;
  static constexpr uint32_t kNone = 0xFFFFFFFFu; // a probe selection with no probe in it

  // Makes the probes follow the scene's Cubemap components: new ones read their baked file (or are queued for a
  // capture, see takePendingCaptures), gone ones are forgotten, and the cube map array is made again when the set that
  // has data changed. Needs the GL context. Cheap when nothing changed.
  void update(ComponentManager &componentManager,
              const std::function<std::string(const glm::vec3 &)> &areaSkyAt = {});
  // The probes with no data yet (no file, or an unreadable one); each is handed over once (RenderSystem captures them
  // and calls setData)
  std::vector<Entity> takePendingCaptures();
  // Returns a probe to the capture queue (e.g. while waiting for its area's sky to finish preparing)
  void requeueCapture(Entity entity);
  // A capture's result (or a re-baked file's): `source` is the baked path it stands for (empty: none)
  void setData(Entity entity, ProbeData data, const std::string &source, bool captured);
  // The data of a probe (null if it has none yet)
  const ProbeData *data(Entity entity) const;
  // Whether its data is of another position, box or resolution than the probe has now
  bool isStale(Entity entity) const;
  // Whether what comes new is spread over frames: baked files are read on another thread, and one probe goes to the GPU
  // per update, a probe lighting nothing until it is there. Off (as at first): all in the update that finds it.
  void setSpread(bool spread) { m_spread = spread; }
  // Probes whose file is being read or whose data is not on the GPU yet (0 when not spread)
  int waitingCount() const { return m_reading + m_missing; }
  // Forget everything (the GL objects too)
  void shutdown();

  // The cube map array to bind (a 1x1 black one stands in when no probe has data, so the sampler is never left with
  // another kind of texture)
  GLuint texture();
  // The sky's lighting shares the array, to spare a texture unit: slot A's irradiance cube (Ibl::irradianceTexels, or
  // null for none) is layer 0 at mip level 2 and its reflections layer 1; slot B uses layers 2 and 3. `revision` says
  // when they changed. Probes follow from layer 4. Cheap when unchanged.
  void setSky(const std::vector<uint16_t> *irradiance, GLuint prefiltered, int revision);
  void setSkyB(const std::vector<uint16_t> *irradiance, GLuint prefiltered, int revision);
  // The layers and mip level of the two sky slots in the array (the lit shader reads them as constants)
  static constexpr int kSkyLayer = 0;
  static constexpr int kSkyReflectionLayer = 1;
  static constexpr int kSkyBLayer = 2;
  static constexpr int kSkyBReflectionLayer = 3;
  static constexpr int kFirstProbeLayer = 4;
  static constexpr int kSkyLevel = 2; // Ibl::kPrefilterSize >> 2 == Ibl::kIrradianceSize
  // Probes in the array that light things: those with data that are not hidden
  int layerCount() const { return static_cast<int>(m_active.size()); }
  // Total cube layers allocated in the GPU array (4 sky layers + room for probes, or 0 when no array exists)
  int totalLayerCount() const { return m_array ? static_cast<int>(m_layers.size()) + kFirstProbeLayer : 0; }
  // How many probes were captured, and how many were read from files, since the start
  int captureCount() const { return m_captures; }
  int fileLoadCount() const { return m_fileLoads; }
  // How long the last file read took (ms)
  double lastLoadMs() const { return m_loadMs; }
  // How many times a probe's cube went to the GPU
  int uploadCount() const { return m_uploads; }
  bool empty() const { return m_active.empty(); }

  // The probes whose box a sphere overlaps (a thing's world bounds), smallest box first, up to kMaxPerDraw: indices into
  // the array packed one per byte, kNone for none. Equal results compare equal, so callers can skip setting the same
  // uniforms again.
  uint32_t select(const glm::vec3 &center, float radius) const;
  // Sets the lit shader's probe uniforms (probeCount and the rest) for a selection
  void apply(const Shader &shader, uint32_t selection) const;

  // Reads the pre-filtered cube (GL_TEXTURE_CUBE_MAP, kPrefilterSize with kPrefilterLevels levels) back as RGB16F
  static std::vector<uint16_t> readCube(GLuint cube);

private:
  struct FileRead {
    ProbeData data;
    ProbeFileResult result = ProbeFileResult::Missing;
    std::string why;
    double ms = 0.0;
  };
  struct Reading {
    std::string path; // as bakedPath had it
    std::future<FileRead> file;
  };
  struct Slot {
    ProbeData data;
    bool hasData = false;
    bool active = true;       // not hidden
    bool queued = false;      // handed to the capture queue
    std::string sourcePath;   // the baked path the data stands for (what bakedPath said when it was read or captured)
    std::string triedPath;    // a path that was read and failed: not tried again until bakedPath changes
    std::shared_ptr<Reading> reading; // its file, on another thread
    uint64_t revision = 0;    // changes when the data does
    uint64_t currentHash = 0; // probeHash of the probe now
    // The component's values, copied each update
    glm::vec3 center{0.0f}, lo{0.0f}, hi{0.0f};
    float blend = 0.0f, intensity = 1.0f;
    bool boxProjection = true;
  };
  // One entry per probe that lights things, by entity
  struct Active {
    Entity entity;
    int layer; // its cube in the array, after the sky's
    const Slot *slot;
    float volume;
  };
  // A cube of the array for probes: whose it is and which data it holds (entity -1: free)
  struct Layer {
    Entity entity = -1;
    uint64_t revision = 0;
  };

  std::map<Entity, Slot> m_slots; // by entity
  std::vector<Active> m_active;
  std::vector<Entity> m_pending;
  GLuint m_array = 0;
  const std::vector<uint16_t> *m_sky = nullptr;
  GLuint m_skyReflections = 0;
  int m_skyRevision = -1;
  int m_uploadedSkyRevision = -1; // what layers 0/1 hold: -1 nothing
  const std::vector<uint16_t> *m_skyB = nullptr;
  GLuint m_skyBReflections = 0;
  int m_skyBRevision = -1;
  int m_uploadedSkyBRevision = -1; // what layers 2/3 hold: -1 nothing
  std::vector<Layer> m_layers; // the array's cubes after the sky's
  // A bigger array on its way, one probe per update, while m_array goes on being drawn with (spread only)
  GLuint m_nextArray = 0;
  // The sky revisions m_nextArray's sky layers hold, put there when it was made: written into it once it has probe
  // copies queued, they would wait for those
  int m_nextSkyRevision = -1, m_nextSkyBRevision = -1;
  std::vector<Layer> m_nextLayers;
  bool m_spread = false;
  int m_reading = 0, m_missing = 0; // see waitingCount
  GLuint m_empty = 0;
  int m_captures = 0;
  int m_fileLoads = 0;
  int m_uploads = 0;
  double m_loadMs = 0.0;

  static FileRead readFile(const std::string &path);
  // Brings the array to what the slots and the skies are now, and m_active to what of it can be drawn with
  void updateArray();
  void changeArray(size_t count, bool needed);
  void updateActive();
  static std::vector<Layer>::iterator findLayer(std::vector<Layer> &layers, Entity entity);
  static bool usable(const std::vector<uint16_t> *sky); // big enough to be an irradiance cube
  void uploadSkies(GLuint array, int &skyRevision, int &skyBRevision);
  static GLuint makeArray(int cubes);
  static void uploadLayer(GLuint array, int layer, const ProbeData &data);
  void uploadSkySlot(GLuint array, int irrLayer, int refLayer, const std::vector<uint16_t> *texels, GLuint reflections);
};
