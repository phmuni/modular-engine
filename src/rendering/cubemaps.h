#pragma once
// Cubemaps at run time (see components/cubemap.h): what each probe in the open scenes captured, its reflections as a
// cube map on the GPU, and the choice of which probes light a thing.
//
// A probe's data is its pre-filtered reflections (the same kind of map as the sky's, ibl.h: kPrefilterSize with
// kPrefilterLevels mip levels, whatever resolution it was captured at) and its diffuse light as spherical harmonics
// (sphericalHarmonics.h). It comes from the probe's baked file, or when there is none from a capture made when the
// scene loads (RenderSystem does those: the capture draws the scene). Probes are static: nothing here runs per frame
// but a walk over the probe components.
//
// The baked file is a small binary: a magic and version, the capture's resolution, a hash of what the bake depended
// on (position, size, resolution: when it differs from the probe's now the file is "stale"), the 9 SH coefficients, and
// the reflection cube's levels as RGB16F, level by level and face by face (+X -X +Y -Y +Z -Z).

#include "components/cubemap.h"
#include "foundation/ecs/componentManager.h"
#include "foundation/ecs/entityManager.h"
#include "rendering/ibl.h"
#include "rendering/shaderTypes.h"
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
  // capture, see takePendingCaptures), what has new data goes to the GPU, gone ones are forgotten. Cheap when nothing
  // changed.
  void update(ComponentManager &componentManager, const std::function<std::string(const glm::vec3 &)> &areaSkyAt = {});
  // The probes with no data yet (no file, or an unreadable one); each is handed over once (RenderSystem captures them
  // and calls setData)
  std::vector<Entity> takePendingCaptures();
  // Returns a probe to the capture queue (e.g. while waiting for its area's sky to finish preparing)
  void requeueCapture(Entity entity);
  // A capture's result (or a re-baked file's): `source` is the baked path it stands for (empty: none)
  void setData(Entity entity, ProbeData data, const std::string &source, bool captured);
  // The data of a probe (null if it has none yet)
  const ProbeData *data(Entity entity) const;
  // Its pre-filtered cube on the GPU, none while it is not there
  gpu::Texture reflections(Entity entity) const;
  // Whether its data is of another position, box or resolution than the probe has now
  bool isStale(Entity entity) const;
  // Whether what comes new is spread over frames: baked files are read on another thread, and one probe goes to the GPU
  // per update, a probe lighting nothing until it is there. Off (as at first): all in the update that finds it.
  void setSpread(bool spread) { m_spread = spread; }
  // Probes whose file is being read or whose data is not on the GPU yet (0 when not spread)
  int waitingCount() const { return m_reading + m_missing; }
  // Forget everything
  void shutdown();

  // Probes that light things: those on the GPU that are not hidden
  int count() const { return static_cast<int>(m_active.size()); }
  // How many probes were captured, and how many were read from files, since the start
  int captureCount() const { return m_captures; }
  int fileLoadCount() const { return m_fileLoads; }
  // How long the last file read took (ms)
  double lastLoadMs() const { return m_loadMs; }
  // How many times a probe's cube went to the GPU
  int uploadCount() const { return m_uploads; }
  bool empty() const { return m_active.empty(); }

  // The probes whose box a sphere overlaps (a thing's world bounds), smallest box first, up to kMaxPerDraw: their
  // places in list() packed one per byte, kNone for none. An instance carries it (shaders::Instance::probes).
  uint32_t select(const glm::vec3 &center, float radius) const;
  // What the lit shader reads of them, in this frame's memory: the address of a shaders::ProbeData each, 0 for none
  uint64_t list() const;

  // Reads a pre-filtered cube (Ibl::prefilterCube) back as RGB halves; waits for the GPU
  static std::vector<uint16_t> readCube(gpu::Texture cube);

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
    bool active = true;     // not hidden
    bool queued = false;    // handed to the capture queue
    std::string sourcePath; // the baked path the data stands for (what bakedPath said when it was read or captured)
    std::string triedPath;  // a path that was read and failed: not tried again until bakedPath changes
    std::unique_ptr<Reading> reading; // its file, on another thread
    gpu::OwnedTexture reflections;
    bool uploaded = false;    // reflections has the data
    uint64_t currentHash = 0; // probeHash of the probe now
    // The component's values, copied each update
    glm::vec3 center{0.0f}, lo{0.0f}, hi{0.0f};
    float blend = 0.0f, intensity = 1.0f;
    bool boxProjection = true;
  };
  struct Active {
    const Slot *slot;
    float volume;
  };

  std::map<Entity, Slot> m_slots; // by entity
  std::vector<Active> m_active;
  std::vector<Entity> m_pending;
  bool m_spread = false;
  int m_reading = 0, m_missing = 0; // see waitingCount
  int m_captures = 0;
  int m_fileLoads = 0;
  int m_uploads = 0;
  double m_loadMs = 0.0;

  static FileRead readFile(const std::string &path);
  // Sends what the GPU lacks, and brings m_active to what can be drawn with
  void uploadNew();
  static void uploadCube(Slot &slot);
};
