// Audio system implementation on top of miniaudio's high-level engine (mixing runs on miniaudio's own thread).

#include "systems/audio/audioSystem.h"

#include "components/audioSource.h"
#include "components/camera.h"
#include "components/parent.h"
#include "components/reverbZone.h"
#include "components/rigidBody.h"
#include "components/transform.h"
#include "foundation/config.h"
#include "foundation/logger.h"
#include "foundation/profiler.h"
#include "systems/app/cameraSystem.h"
#include "systems/app/timeSystem.h"
#include "systems/audio/audioReverb.h"
#include "systems/physics/physicsSystem.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <climits>
#include <cmath>
#include <filesystem>
#include <limits>
#include <miniaudio.h>
#include <unordered_map>
#include <unordered_set>

namespace {
constexpr ma_uint32 kEffectFlags = MA_SOUND_FLAG_DECODE | MA_SOUND_FLAG_ASYNC;
constexpr ma_uint32 kMusicFlags = MA_SOUND_FLAG_STREAM | MA_SOUND_FLAG_ASYNC | MA_SOUND_FLAG_NO_SPATIALIZATION;

// A sound cut dead (stopped, paused, jumping back to its start) or whose volume steps is heard as a click: those take
// this long instead. A sound's own start is not faded, which would take the punch out of a shot or a hit.
constexpr ma_uint64 kDeclickMs = 10;

// Audio occlusion parameters: up to 2 walls counted, 10 Hz staggered raycasts, 0.15 s smoothing time constant,
// logarithmic low-pass cutoff from 20 kHz (clear) down to 600 Hz (two or more walls).
constexpr float kOcclusionOneWall = 0.6f;
constexpr float kOcclusionTwoWalls = 0.9f;
constexpr float kOcclusionVolumeScale = 0.6f;
constexpr float kOcclusionInterval = 0.1f;
constexpr float kOcclusionTimeConstant = 0.15f;
constexpr float kOcclusionFilterThreshold = 0.01f;
constexpr float kOcclusionRayStep = 0.01f;
constexpr float kOcclusionEndMargin = 0.05f;
constexpr float kOcclusionMoveCooldown = 0.03f;
constexpr size_t kMaxOcclusionMeasurementsPerFrame = 16;
constexpr float kMaxCutoffHz = 20000.0f;
constexpr float kMinCutoffHz = 600.0f;
constexpr float kCutoffReinitRatio = 0.05f;
constexpr ma_uint32 kLpfOrder = 2;
constexpr int kStaggerBuckets = 6;

bool isFiniteVec3(const glm::vec3 &v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
float usablePitch(float pitch) { return std::isfinite(pitch) ? std::max(pitch, 0.01f) : 1.0f; }

// Thread-safe low-pass filter node: miniaudio's ma_lpf_node_reinit writes biquad coefficients directly while the audio
// thread runs ma_lpf_node_process_pcm_frames. This node instead passes cutoff updates through an atomic and calls
// ma_lpf_reinit on the audio thread right before processing.
struct OcclusionLpfNode {
  ma_node_base base{};
  ma_lpf lpf{};
  ma_uint32 channels = 0;
  ma_uint32 sampleRate = 0;
  std::atomic<double> pendingCutoff{0.0};
};

void occlusionLpfProcess(ma_node *pNode, const float **ppFramesIn, ma_uint32 *pFrameCountIn, float **ppFramesOut,
                         ma_uint32 *pFrameCountOut) {
  auto *node = reinterpret_cast<OcclusionLpfNode *>(pNode);
  (void)pFrameCountIn;
  const double nextCutoff = node->pendingCutoff.exchange(0.0, std::memory_order_acquire);
  if (nextCutoff > 0.0) {
    const ma_lpf_config config =
        ma_lpf_config_init(ma_format_f32, node->channels, node->sampleRate, nextCutoff, kLpfOrder);
    ma_lpf_reinit(&config, &node->lpf);
  }
  ma_lpf_process_pcm_frames(&node->lpf, ppFramesOut[0], ppFramesIn[0], *pFrameCountOut);
}

ma_node_vtable g_occlusionLpfVtable = {
    occlusionLpfProcess, nullptr, 1, 1, 0,
};

std::unique_ptr<OcclusionLpfNode> createLpfNode(ma_node_graph *graph, ma_uint32 channels, ma_uint32 sampleRate,
                                                double cutoffHz) {
  auto node = std::make_unique<OcclusionLpfNode>();
  node->channels = channels;
  node->sampleRate = sampleRate;
  const ma_lpf_config lpfConfig = ma_lpf_config_init(ma_format_f32, channels, sampleRate, cutoffHz, kLpfOrder);
  if (ma_lpf_init(&lpfConfig, nullptr, &node->lpf) != MA_SUCCESS)
    return nullptr;
  ma_node_config baseConfig = ma_node_config_init();
  baseConfig.vtable = &g_occlusionLpfVtable;
  baseConfig.pInputChannels = &channels;
  baseConfig.pOutputChannels = &channels;
  if (ma_node_init(graph, &baseConfig, nullptr, &node->base) != MA_SUCCESS) {
    ma_lpf_uninit(&node->lpf, nullptr);
    return nullptr;
  }
  return node;
}

float cutoffForOcclusion(float occlusion) {
  if (occlusion <= 0.0f)
    return kMaxCutoffHz;
  const float t = std::clamp(occlusion / kOcclusionTwoWalls, 0.0f, 1.0f);
  return kMaxCutoffHz * std::pow(kMinCutoffHz / kMaxCutoffHz, t);
}

// The effects bus goes through this on its way out: the ReverbZones' reverb (audioReverb.h). The main thread hands it
// the mix through atomics (a torn read between two of them lasts one block, and the next brings it right); the audio
// thread applies it before processing.
struct ReverbNode {
  ma_node_base base{};
  ZoneReverb reverb;
  std::atomic<uint32_t> version{0};
  std::atomic<float> wet{0.0f}, roomSize{0.5f}, damping{0.5f}, width{1.0f};
  uint32_t applied = 0; // audio thread only
};

void reverbProcess(ma_node *pNode, const float **ppFramesIn, ma_uint32 *pFrameCountIn, float **ppFramesOut,
                   ma_uint32 *pFrameCountOut) {
  auto *node = reinterpret_cast<ReverbNode *>(pNode);
  (void)pFrameCountIn;
  const uint32_t version = node->version.load(std::memory_order_acquire);
  if (version != node->applied) {
    node->applied = version;
    node->reverb.set({node->wet.load(std::memory_order_relaxed), node->roomSize.load(std::memory_order_relaxed),
                      node->damping.load(std::memory_order_relaxed), node->width.load(std::memory_order_relaxed)});
  }
  node->reverb.process(ppFramesIn[0], ppFramesOut[0], *pFrameCountOut);
}

// Processed even with nothing playing into it (silence then), so the echo rings out after the last sound ends instead
// of freezing and coming back with the next one
ma_node_vtable g_reverbVtable = {reverbProcess, nullptr, 1, 1, MA_NODE_FLAG_CONTINUOUS_PROCESSING};

// Both work on groups too (a group is a sound)
void stopFading(ma_sound *sound) { ma_sound_stop_with_fade_in_milliseconds(sound, kDeclickMs); }

// Starts a sound that stopFading stopped: from silence back to full, or (`fresh`) at full at once, for its beginning
void startAgain(ma_sound *sound, bool fresh) {
  ma_sound_reset_stop_time(sound);
  if (fresh)
    ma_sound_set_fade_in_milliseconds(sound, 1.0f, 1.0f, 0);
  else
    ma_sound_set_fade_in_milliseconds(sound, -1.0f, 1.0f, kDeclickMs); // -1: from where the fade out got to
  ma_sound_start(sound);
}
} // namespace

struct AudioSystem::Impl {
  struct Voice {
    std::unique_ptr<ma_sound> sound;
    std::unique_ptr<OcclusionLpfNode>
        lpf;                // created lazily the first time occlusion rises above kOcclusionFilterThreshold
    Entity owner = -1;      // -1 for one-shots, which are freed when they end
    std::string sourcePath; // AudioSource::path as written, to notice when it changes
    bool wantPlaying = false;
    bool fresh = true; // at its beginning: it starts without a fade
    uint64_t seenFrame = 0;

    float baseVolume = 1.0f;
    bool spatial = false;
    bool occlusionEnabled = true;
    glm::vec3 position{0.0f};
    float maxDistance = 100.0f;

    float targetOcclusion = 0.0f;
    float occlusion = 0.0f;
    float appliedCutoff = kMaxCutoffHz;
    bool occlusionMeasured = false;
    float occlusionTimer = 0.0f;
    float moveCooldown = 0.0f;
    glm::vec3 lastMeasuredListener{0.0f};
    glm::vec3 lastMeasuredSource{0.0f};
    float lastMeasuredDistance = 0.0f;
    std::array<glm::vec3, 2> lastHits{};
    int lastHitCount = 0;
  };

  struct EndingVoice {
    std::unique_ptr<ma_sound> sound;
    std::unique_ptr<OcclusionLpfNode> lpf; // kept alive while sound fades out, freed right after sound
  };

  struct PendingOcclusion {
    // Who goes first when more voices want a measurement than the frame's budget: never measured, then the most
    // overdue 10 Hz checks (a skipped voice keeps growing more overdue, so none waits forever), then movement re-checks
    float priority = 0.0f;
    float distance = 0.0f;
    uint32_t id = 0;
    Voice *voice = nullptr;
  };
  std::vector<PendingOcclusion> pendingOcclusion;

  ma_context context{}; // only for the null backend: the engine makes its own otherwise
  bool hasContext = false;
  ma_engine engine{};
  ma_sound_group effects{};
  ma_sound_group music{};
  bool ready = false;

  std::unordered_map<uint32_t, Voice> voices;
  uint32_t nextVoice = 1;
  uint64_t frame = 0;
  glm::vec3 listenerPosition{0.0f};
  bool hasListener = false;
  std::unique_ptr<ReverbNode> reverb; // null when the device's format has no reverb (see ZoneReverb::init)
  ReverbMix reverbMix;                // as heard now, smoothed toward where the listener is
  uint64_t occlusionRayCount = 0;

  std::vector<EndingVoice> ending; // cut by the game, in their last milliseconds (see kDeclickMs)

  // One decoded copy per effect, kept so replays share it instead of decoding the file again
  std::unordered_map<std::string, std::unique_ptr<ma_sound>> decoded;
  std::unordered_set<std::string> missing;

  // A track of the music stack. Its stream is paused (stopped, cursor kept) unless it is the audible one or still
  // fading out; `gain` is the crossfade, 0 to 1, and the sound's volume is `volume * gain`.
  struct Track {
    uint32_t handle = 0; // from the same counter as the voices
    std::unique_ptr<ma_sound> sound;
    float volume = 1.0f;
    float fade = kDefaultMusicFade;
    bool fadeGiven = false;
    bool base = false;
    int priority = 0;
    uint64_t order = 0; // newest wins ties
    float gain = 0.0f;
    bool started = false;
  };
  std::vector<Track> stack;   // the base track and the pushed ones
  std::vector<Track> leaving; // popped, fading out (their stream runs until the gain reaches 0)
  uint64_t trackOrder = 0;
  float crossfadeRate = 1.0f / kDefaultMusicFade; // gain per second of the transition in progress
  std::chrono::steady_clock::time_point lastUpdate = std::chrono::steady_clock::now();

  float masterVolume = 1.0f;
  float effectsVolume = 1.0f;
  float musicVolume = 1.0f;
  bool paused = false;      // the effects group is stopped
  bool musicPaused = false; // the music group is stopped

  ~Impl() {
    if (!ready) {
      if (hasContext)
        ma_context_uninit(&context);
      return;
    }
    // Sounds before their filter nodes and groups, groups before the engine
    for (auto &[id, voice] : voices) {
      destroySound(voice.sound);
      destroyLpf(voice.lpf);
    }
    for (auto &[path, sound] : decoded)
      destroySound(sound);
    for (Track &track : stack)
      destroySound(track.sound);
    for (Track &track : leaving)
      destroySound(track.sound);
    for (EndingVoice &item : ending) {
      destroySound(item.sound);
      destroyLpf(item.lpf);
    }
    ma_sound_group_uninit(&effects);
    ma_sound_group_uninit(&music);
    if (reverb)
      ma_node_uninit(&reverb->base, nullptr);
    ma_engine_uninit(&engine);
    if (hasContext)
      ma_context_uninit(&context);
  }

  static void destroySound(std::unique_ptr<ma_sound> &sound) {
    if (sound) {
      ma_sound_uninit(sound.get());
      sound.reset();
    }
  }

  static void destroyLpf(std::unique_ptr<OcclusionLpfNode> &lpf) {
    if (lpf) {
      ma_node_uninit(&lpf->base, nullptr);
      ma_lpf_uninit(&lpf->lpf, nullptr);
      lpf.reset();
    }
  }

  using Clock = std::chrono::steady_clock;
  // When a bus was resumed, until its fade is done with
  std::optional<Clock::time_point> effectsResumed, musicResumed;

  void resumeBus(ma_sound_group &bus, std::optional<Clock::time_point> &resumed) {
    startAgain(&bus, false);
    resumed = Clock::now();
  }

  // A fader that reached full volume goes on as a limiter (miniaudio clips what it lets through), which would distort
  // a bus of several loud sounds before its own volume turns them down: take it off once the fade is over
  void finishResume(ma_sound_group &bus, std::optional<Clock::time_point> &resumed) {
    if (!resumed || Clock::now() - *resumed < std::chrono::milliseconds(20 * kDeclickMs))
      return;
    if (ma_sound_group_is_playing(&bus))
      ma_sound_set_fade_in_milliseconds(&bus, 1.0f, 1.0f, 0);
    resumed.reset();
  }

  // Lets go of a sound (and its optional low-pass node) without a click: it fades out and is freed by a later update
  void endVoice(std::unique_ptr<ma_sound> &sound, std::unique_ptr<OcclusionLpfNode> &lpf) {
    if (!sound) {
      destroyLpf(lpf);
      return;
    }
    if (!ma_sound_is_playing(sound.get()) || ma_sound_at_end(sound.get())) {
      destroySound(sound); // silent already
      destroyLpf(lpf);
      return;
    }
    stopFading(sound.get());
    ending.push_back({std::move(sound), std::move(lpf)});
  }

  void endSound(std::unique_ptr<ma_sound> &sound) {
    std::unique_ptr<OcclusionLpfNode> none;
    endVoice(sound, none);
  }

  void resetVoiceOcclusion(Voice &voice) {
    if (voice.occlusion > 0.0f || voice.targetOcclusion > 0.0f || voice.lastHitCount > 0 ||
        voice.appliedCutoff < kMaxCutoffHz) {
      voice.targetOcclusion = 0.0f;
      voice.occlusion = 0.0f;
      voice.lastHitCount = 0;
      voice.occlusionMeasured = false;
      applyVoiceOcclusion(voice);
    }
  }

  void applyVoiceOcclusion(Voice &voice, bool beforeStart = false) {
    ma_sound *sound = voice.sound.get();
    if (!sound)
      return;
    const float effectiveVolume = voice.baseVolume * (1.0f - voice.occlusion * kOcclusionVolumeScale);
    ma_sound_set_volume(sound, effectiveVolume);

    const float cutoff = cutoffForOcclusion(voice.occlusion);
    const ma_uint32 sampleRate = ma_engine_get_sample_rate(&engine);
    const double maxSafeCutoff = static_cast<double>(sampleRate) * 0.49;
    const double clampedCutoff = std::min<double>(cutoff, maxSafeCutoff);

    if (!voice.lpf && voice.occlusion > kOcclusionFilterThreshold) {
      const ma_uint32 channels = ma_node_get_output_channels(sound, 0);
      // Create at 20 kHz when inserting on a live voice so there is no click; before start we can init at target cutoff
      const double initCutoff = beforeStart ? clampedCutoff : std::min<double>(kMaxCutoffHz, maxSafeCutoff);
      auto lpf = createLpfNode(ma_engine_get_node_graph(&engine), channels, sampleRate, initCutoff);
      if (lpf) {
        const ma_result attachOut = ma_node_attach_output_bus(&lpf->base, 0, &effects, 0);
        const ma_result attachIn =
            attachOut == MA_SUCCESS ? ma_node_attach_output_bus(sound, 0, &lpf->base, 0) : attachOut;
        if (attachOut == MA_SUCCESS && attachIn == MA_SUCCESS) {
          voice.lpf = std::move(lpf);
          voice.appliedCutoff = beforeStart ? cutoff : kMaxCutoffHz;
        } else {
          ma_node_attach_output_bus(sound, 0, &effects, 0);
          destroyLpf(lpf);
        }
      }
    }
    if (voice.lpf) {
      const bool changedEnough = std::abs(cutoff - voice.appliedCutoff) > voice.appliedCutoff * kCutoffReinitRatio;
      const bool snappedClear = voice.occlusion <= 0.0f && voice.appliedCutoff < kMaxCutoffHz;
      if (changedEnough || snappedClear) {
        voice.lpf->pendingCutoff.store(clampedCutoff, std::memory_order_release);
        voice.appliedCutoff = cutoff;
      }
    }
  }

  // Casts up to 2 wall-counting rays from the listener toward the voice. Static and kinematic non-sensor RigidBodies on
  // `layerMask` block it; characters, dynamic bodies, sensors, bodies the listener starts inside, and the source entity
  // (plus its descendants) are ignored.
  float measureOcclusion(const PhysicsSystem &physics, ComponentManager &cm, uint32_t layerMask, Voice &voice) {
    voice.lastHitCount = 0;
    if (!isFiniteVec3(voice.position) || !isFiniteVec3(listenerPosition))
      return 0.0f;
    const glm::vec3 toSound = voice.position - listenerPosition;
    const float totalDistance = glm::length(toSound);
    const float maxRayDistance = totalDistance - kOcclusionEndMargin;
    if (!std::isfinite(totalDistance) || maxRayDistance <= 1e-4f)
      return 0.0f;
    const glm::vec3 dir = toSound / totalDistance;

    QueryOptions options;
    options.layerMask = layerMask;
    options.characters = false;
    const Entity owner = voice.owner;
    options.accept = [&cm, owner](Entity candidate) {
      const RigidBody *rb = cm.tryGet<RigidBody>(candidate);
      if (!rb || rb->type == BodyType::Dynamic || rb->sensor)
        return false;
      if (owner != -1) {
        for (Entity cur = candidate; cur != -1;) {
          if (cur == owner)
            return false;
          const Parent *parent = cm.tryGet<Parent>(cur);
          cur = parent ? parent->entity : -1;
        }
      }
      return true;
    };

    int walls = 0;
    float traveled = 0.0f;
    Entity lastWall = -1;
    // Cap retries so overlapping bodies at the origin can never loop forever
    for (int attempt = 0; attempt < 8 && walls < 2 && traveled < maxRayDistance; ++attempt) {
      const float remaining = maxRayDistance - traveled;
      if (remaining <= 1e-4f)
        break;
      const glm::vec3 origin = listenerPosition + dir * traveled;
      ++occlusionRayCount;
      const std::optional<RayHit> hit = physics.raycast(origin, dir, remaining, options);
      if (!hit)
        break;
      // A body the ray starts inside of (at the listener, or re-hitting the same solid wall right after stepping 1 cm
      // past its front face) does not count: ignore it and continue from the same spot
      if (hit->distance <= 1e-4f && (walls == 0 || hit->entity == lastWall)) {
        options.ignore.push_back(hit->entity);
        continue;
      }
      voice.lastHits[static_cast<size_t>(walls)] = hit->point;
      ++walls;
      voice.lastHitCount = walls;
      lastWall = hit->entity;
      traveled += hit->distance + kOcclusionRayStep;
    }

    if (walls >= 2)
      return kOcclusionTwoWalls;
    if (walls == 1)
      return kOcclusionOneWall;
    return 0.0f;
  }

  // Checked up front: an asynchronous load would otherwise fail silently later
  bool exists(const std::string &path) {
    if (std::filesystem::exists(path))
      return true;
    if (missing.insert(path).second)
      LOG_W("[AudioSystem] Sound not found: %s", path.c_str());
    return false;
  }

  std::unique_ptr<ma_sound> createSound(const std::string &path, ma_uint32 flags, ma_sound_group *group) {
    if (!ready || !exists(path))
      return nullptr;
    auto sound = std::make_unique<ma_sound>();
    ma_result result = ma_sound_init_from_file(&engine, path.c_str(), flags, group, nullptr, sound.get());
    if (result != MA_SUCCESS) {
      LOG_W("[AudioSystem] Could not load %s: %s", path.c_str(), ma_result_description(result));
      return nullptr;
    }
    return sound;
  }

  void ensureDecoded(const std::string &path) {
    if (decoded.count(path))
      return;
    if (auto sound = createSound(path, kEffectFlags, &effects))
      decoded.emplace(path, std::move(sound));
  }

  // An effect voice: shares the decoded data of `path`
  std::unique_ptr<ma_sound> createEffect(const std::string &path) {
    ensureDecoded(path);
    return decoded.count(path) ? createSound(path, kEffectFlags, &effects) : nullptr;
  }

  // The audible track: the highest priority, the newest of equals (the base is below every priority)
  Track *top() {
    Track *best = nullptr;
    for (Track &track : stack) {
      const long long rank = track.base ? LLONG_MIN : track.priority;
      const long long bestRank = !best ? LLONG_MIN : (best->base ? LLONG_MIN : best->priority);
      if (!best || rank > bestRank || (rank == bestRank && track.order > best->order))
        best = &track;
    }
    return best;
  }
  Track *findTrack(uint32_t handle) {
    if (handle == 0)
      return top();
    for (Track &track : stack)
      if (track.handle == handle)
        return &track;
    return nullptr;
  }
  const Track *findTrack(uint32_t handle) const { return const_cast<Impl *>(this)->findTrack(handle); }

  bool anyAudible() const {
    for (const Track &track : stack)
      if (track.gain > 0.0f)
        return true;
    return false;
  }

  void setTrackVolume(Track &track) {
    ma_sound_set_volume(track.sound.get(), std::max(track.volume, 0.0f) * track.gain);
  }

  std::unique_ptr<ma_sound> openMusic(const std::string &path, bool loop) {
    auto sound = createSound(EngineConfig::resolveAsset(path), kMusicFlags, &music);
    if (sound)
      ma_sound_set_looping(sound.get(), loop);
    return sound;
  }

  // Moves the gains toward the audible track's, `seconds` of game-independent time at a time: the others fade out and
  // park paused, the audible one fades in and plays on from its cursor
  void updateMusic(float seconds) {
    Track *audible = top();
    const float step = crossfadeRate * seconds;
    for (Track &track : stack) {
      const float target = &track == audible ? 1.0f : 0.0f;
      if (track.gain < target)
        track.gain = std::min(track.gain + step, target);
      else if (track.gain > target)
        track.gain = std::max(track.gain - step, target);
      if (track.gain > 0.0f || &track == audible) {
        if (!track.started) {
          ma_sound_start(track.sound.get());
          track.started = true;
        }
      } else if (track.started) {
        ma_sound_stop(track.sound.get()); // paused where it is: start() continues from the cursor
        track.started = false;
      }
      setTrackVolume(track);
    }
    for (auto it = leaving.begin(); it != leaving.end();) {
      it->gain = std::max(it->gain - step, 0.0f);
      if (it->gain <= 0.0f) {
        destroySound(it->sound);
        it = leaving.erase(it);
      } else {
        setTrackVolume(*it);
        ++it;
      }
    }
  }

  // Takes a track out of the stack: faded out when `fade` is given, else cut. The new audible one crossfades in.
  void removeTrack(uint32_t handle, std::optional<float> fade) {
    for (auto it = stack.begin(); it != stack.end(); ++it) {
      if (it->handle != handle)
        continue;
      Track track = std::move(*it);
      stack.erase(it);
      if (fade && track.gain > 0.0f && track.started) {
        crossfadeRate = 1.0f / std::max(*fade, 0.01f);
        leaving.push_back(std::move(track));
      } else {
        crossfadeRate = 1.0f / std::max(fade.value_or(track.fade), 0.01f);
        endSound(track.sound);
      }
      return;
    }
  }
};

AudioSystem::AudioSystem(ComponentManager &cm) : m_impl(std::make_unique<Impl>()), m_componentManager(cm) {
  ma_engine_config config = ma_engine_config_init();
  // Volume changes glide rather than step (at the usual 48 kHz)
  config.defaultVolumeSmoothTimeInPCMFrames = static_cast<ma_uint32>(kDeclickMs) * 48;
  if (s_nullBackend) {
    const ma_backend backends[] = {ma_backend_null};
    if (ma_context_init(backends, 1, nullptr, &m_impl->context) == MA_SUCCESS) {
      m_impl->hasContext = true;
      config.pContext = &m_impl->context;
    }
  }
  ma_result result = ma_engine_init(&config, &m_impl->engine);
  if (result != MA_SUCCESS) {
    LOG_W("[AudioSystem] No audio device, sound disabled: %s", ma_result_description(result));
    return;
  }
  ma_sound_group_init(&m_impl->engine, 0, nullptr, &m_impl->effects);
  ma_sound_group_init(&m_impl->engine, 0, nullptr, &m_impl->music);
  // Effects -> reverb -> out (music goes straight out)
  {
    const ma_uint32 channels = ma_engine_get_channels(&m_impl->engine);
    auto reverb = std::make_unique<ReverbNode>();
    ma_node_config nodeConfig = ma_node_config_init();
    nodeConfig.vtable = &g_reverbVtable;
    nodeConfig.pInputChannels = &channels;
    nodeConfig.pOutputChannels = &channels;
    if (reverb->reverb.init(ma_engine_get_sample_rate(&m_impl->engine), channels) &&
        ma_node_init(ma_engine_get_node_graph(&m_impl->engine), &nodeConfig, nullptr, &reverb->base) == MA_SUCCESS) {
      ma_node_attach_output_bus(&reverb->base, 0, ma_engine_get_endpoint(&m_impl->engine), 0);
      ma_node_attach_output_bus(&m_impl->effects, 0, &reverb->base, 0);
      m_impl->reverb = std::move(reverb);
    } else {
      LOG_W("[AudioSystem] No reverb zones: the reverb could not start (it takes 1 or 2 channels; the device has %u)",
            channels);
    }
  }
  m_impl->ready = true;
  LOG_I("[AudioSystem] Audio device ready: %u Hz, %u channels", ma_engine_get_sample_rate(&m_impl->engine),
        ma_engine_get_channels(&m_impl->engine));
}

AudioSystem::~AudioSystem() = default;

bool AudioSystem::isAvailable() const { return m_impl->ready; }

AudioSystem::Reverb AudioSystem::reverb() const {
  const ReverbMix &mix = m_impl->reverbMix;
  return {mix.wet, mix.roomSize, mix.damping, mix.width};
}

void AudioSystem::update(SystemManager &systemManager, bool paused, bool editorFrozen, float timeScale) {
  auto &impl = *m_impl;
  if (!impl.ready)
    return;
  ++impl.frame;

  // Sounds that were cut and have faded out
  impl.ending.erase(std::remove_if(impl.ending.begin(), impl.ending.end(),
                                   [](Impl::EndingVoice &item) {
                                     if (ma_sound_is_playing(item.sound.get()) && !ma_sound_at_end(item.sound.get()))
                                       return false;
                                     Impl::destroySound(item.sound);
                                     Impl::destroyLpf(item.lpf);
                                     return true;
                                   }),
                    impl.ending.end());

  // A stopped group stops pulling audio from its sounds, which pauses them where they are
  // The editor's freeze stops music too; the game's pause only by option; the time scale never
  const bool musicPaused = editorFrozen || (paused && m_musicPausesWithGame);
  paused = paused || editorFrozen || timeScale <= 0.0f;
  if (paused != impl.paused) {
    impl.paused = paused;
    if (paused)
      stopFading(&impl.effects);
    else
      impl.resumeBus(impl.effects, impl.effectsResumed);
  }
  if (musicPaused != impl.musicPaused) {
    impl.musicPaused = musicPaused;
    if (musicPaused)
      stopFading(&impl.music);
    else
      impl.resumeBus(impl.music, impl.musicResumed);
  }
  if (!impl.paused)
    impl.finishResume(impl.effects, impl.effectsResumed);
  if (!impl.musicPaused)
    impl.finishResume(impl.music, impl.musicResumed);
  if (timeScale > 0.0f) // at 0 they are paused: fading out, which a bend down would be heard in
    ma_sound_group_set_pitch(&impl.effects, std::max(timeScale, 0.01f));

  // Crossfades run on the wall clock (the time scale never touches music) and stand still while music is paused
  const auto now = std::chrono::steady_clock::now();
  const float seconds = std::min(std::chrono::duration<float>(now - impl.lastUpdate).count(), 0.25f);
  impl.lastUpdate = now;
  impl.updateMusic(impl.musicPaused ? 0.0f : seconds);

  // Listener at the active camera
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  Entity cameraEntity = cameraSystem.getActiveCamera();
  if (auto *camera = cameraEntity != -1 ? m_componentManager.tryGet<Camera>(cameraEntity) : nullptr) {
    glm::vec3 position = camera->position;
    if (camera->isRelative)
      if (auto *transform = m_componentManager.tryGet<Transform>(cameraEntity))
        position += transform->position;
    impl.listenerPosition = position;
    impl.hasListener = true;
    if (isFiniteVec3(position))
      ma_engine_listener_set_position(&impl.engine, 0, position.x, position.y, position.z);
    ma_engine_listener_set_direction(&impl.engine, 0, camera->front.x, camera->front.y, camera->front.z);
    const glm::vec3 up = camera->viewUp(); // never along the direction, which would leave left and right undefined
    ma_engine_listener_set_world_up(&impl.engine, 0, up.x, up.y, up.z);
  } else {
    impl.hasListener = false;
  }

  // Reverb zones around the listener
  if (impl.reverb) {
    ReverbMix target;
    if (impl.hasListener && isFiniteVec3(impl.listenerPosition)) {
      std::vector<PlacedReverbZone> zones;
      m_componentManager.forEachComponent<ReverbZone>([&](Entity entity, ReverbZone &zone) {
        if (const auto *transform = m_componentManager.tryGet<Transform>(entity))
          if (isFiniteVec3(transform->position))
            zones.push_back({zone, transform->position});
      });
      target = reverbAt(zones, impl.listenerPosition);
    }
    impl.reverbMix = smoothReverb(impl.reverbMix, target, seconds);
    ReverbNode &node = *impl.reverb;
    node.wet.store(impl.reverbMix.wet, std::memory_order_relaxed);
    node.roomSize.store(impl.reverbMix.roomSize, std::memory_order_relaxed);
    node.damping.store(impl.reverbMix.damping, std::memory_order_relaxed);
    node.width.store(impl.reverbMix.width, std::memory_order_relaxed);
    node.version.fetch_add(1, std::memory_order_release);
  }

  // Sources
  m_componentManager.forEachComponent<AudioSource>([&](Entity entity, AudioSource &source) {
    auto it = impl.voices.find(source.voice);
    if (it != impl.voices.end() && (it->second.owner != entity || it->second.sourcePath != source.path))
      it = impl.voices.end(); // copied from another entity, or given a new file: the old voice is freed below

    // Started over, or stopped (which rewinds), while it sounds: jumping back would click, so this voice fades out and
    // the sound, if it goes on, gets a new one
    if (it != impl.voices.end() && source.rewind && it->second.wantPlaying &&
        !ma_sound_at_end(it->second.sound.get())) {
      impl.endVoice(it->second.sound, it->second.lpf);
      impl.voices.erase(it);
      it = impl.voices.end();
    }

    if (it == impl.voices.end()) {
      source.voice = 0;
      source.rewind = false; // a new voice starts at the beginning anyway
      if (!source.playing || source.path.empty())
        return;
      auto sound = impl.createEffect(EngineConfig::resolveAsset(source.path));
      if (!sound) {
        source.playing = false;
        return;
      }
      uint32_t id = impl.nextVoice++;
      Impl::Voice created;
      created.sound = std::move(sound);
      created.owner = entity;
      created.sourcePath = source.path;
      it = impl.voices.emplace(id, std::move(created)).first;
      source.voice = id;
    }

    Impl::Voice &voice = it->second;
    voice.seenFrame = impl.frame;
    ma_sound *sound = voice.sound.get();

    voice.baseVolume = source.volume > 0.0f ? source.volume : 0.0f;
    ma_sound_set_volume(sound, voice.baseVolume * (1.0f - voice.occlusion * kOcclusionVolumeScale));
    ma_sound_set_pitch(sound, usablePitch(source.pitch));
    ma_sound_set_looping(sound, source.loop);

    auto *transform = m_componentManager.tryGet<Transform>(entity);
    bool spatial = source.spatial && transform;
    voice.spatial = spatial;
    voice.occlusionEnabled = source.occlusion;
    voice.maxDistance = source.maxDistance;
    ma_sound_set_spatialization_enabled(sound, spatial);
    if (spatial) {
      voice.position = transform->position;
      if (isFiniteVec3(voice.position)) // or it is heard from where it was
        ma_sound_set_position(sound, voice.position.x, voice.position.y, voice.position.z);
      ma_sound_set_min_distance(sound, source.minDistance);
      ma_sound_set_max_distance(sound, source.maxDistance);
      ma_sound_set_rolloff(sound, source.rolloff);
    }

    if (source.rewind) {
      // One that just ended runs until the mixer's next pass (~10 ms), and a start before that would do nothing: stop
      // it here, so the start below plays it over
      if (ma_sound_at_end(sound)) {
        ma_sound_stop(sound);
        voice.wantPlaying = false;
      }
      ma_sound_seek_to_pcm_frame(sound, 0);
      voice.fresh = true;
      source.rewind = false;
    }
    const bool wantPlaying = source.playing && !source.paused;
    if (wantPlaying && !voice.wantPlaying) {
      startAgain(sound, voice.fresh); // from the start again if it had ended
      voice.fresh = false;
      voice.wantPlaying = true;
    } else if (!wantPlaying && voice.wantPlaying) {
      stopFading(sound);
      voice.wantPlaying = false;
    } else if (voice.wantPlaying && ma_sound_at_end(sound)) {
      ma_sound_stop(sound); // now, not at the mixer's next pass: see above
      source.playing = false;
      voice.wantPlaying = false;
      voice.fresh = true;
    }
  });

  // Finished one-shots, and voices whose source was removed (or whose entity was destroyed)
  for (auto it = impl.voices.begin(); it != impl.voices.end();) {
    Impl::Voice &voice = it->second;
    bool done = voice.owner == -1 ? ma_sound_at_end(voice.sound.get()) : voice.seenFrame != impl.frame;
    if (done) {
      impl.endVoice(voice.sound, voice.lpf);
      it = impl.voices.erase(it);
    } else {
      ++it;
    }
  }

  // Occlusion for playing spatial voices: held unchanged while effects are paused, and skipped entirely when off
  m_physics = &systemManager.getSystem<PhysicsSystem>();
  if (!impl.paused && m_occlusionEnabled && impl.hasListener && !impl.voices.empty()) {
    const float dt = std::min(systemManager.getSystem<TimeSystem>().getUnscaledDeltaTime(), 0.25f);
    const auto &physics = *m_physics;
    const float smoothAlpha = dt > 0.0f ? (1.0f - std::exp(-dt / kOcclusionTimeConstant)) : 0.0f;
    PROFILE_SCOPE("audio occlusion");

    impl.pendingOcclusion.clear();
    for (auto &[id, voice] : impl.voices) {
      if (!voice.spatial || !voice.occlusionEnabled || !voice.wantPlaying || !isFiniteVec3(voice.position) ||
          !isFiniteVec3(impl.listenerPosition)) {
        impl.resetVoiceOcclusion(voice);
        continue;
      }

      const float distance = glm::length(voice.position - impl.listenerPosition);
      if (!std::isfinite(distance) || distance > voice.maxDistance) {
        impl.resetVoiceOcclusion(voice);
        continue;
      }

      voice.moveCooldown = std::max(0.0f, voice.moveCooldown - dt);
      bool shouldMeasure = !voice.occlusionMeasured;
      float priority = std::numeric_limits<float>::max();
      if (!shouldMeasure) {
        voice.occlusionTimer -= dt;
        if (voice.occlusionTimer <= 0.0f) {
          shouldMeasure = true;
          priority = -voice.occlusionTimer; // seconds overdue
        } else if (voice.moveCooldown <= 0.0f && voice.lastMeasuredDistance > 1e-4f) {
          const float halfDist = voice.lastMeasuredDistance * 0.5f;
          if (glm::length(impl.listenerPosition - voice.lastMeasuredListener) > halfDist ||
              glm::length(voice.position - voice.lastMeasuredSource) > halfDist) {
            shouldMeasure = true;
            priority = -1.0f; // after every overdue check
          }
        }
      }
      if (shouldMeasure)
        impl.pendingOcclusion.push_back({priority, distance, id, &voice});
    }

    if (impl.pendingOcclusion.size() > kMaxOcclusionMeasurementsPerFrame) {
      std::nth_element(impl.pendingOcclusion.begin(), impl.pendingOcclusion.begin() + kMaxOcclusionMeasurementsPerFrame,
                       impl.pendingOcclusion.end(),
                       [](const Impl::PendingOcclusion &a, const Impl::PendingOcclusion &b) {
                         if (a.priority != b.priority)
                           return a.priority > b.priority;
                         return a.distance < b.distance;
                       });
      impl.pendingOcclusion.resize(kMaxOcclusionMeasurementsPerFrame);
    }

    for (const Impl::PendingOcclusion &item : impl.pendingOcclusion) {
      Impl::Voice &voice = *item.voice;
      const bool firstMeasure = !voice.occlusionMeasured;
      voice.targetOcclusion = impl.measureOcclusion(physics, m_componentManager, m_occlusionLayers, voice);
      voice.lastMeasuredListener = impl.listenerPosition;
      voice.lastMeasuredSource = voice.position;
      voice.lastMeasuredDistance = item.distance;
      voice.occlusionMeasured = true;
      voice.moveCooldown = kOcclusionMoveCooldown;
      // Stagger subsequent 10 Hz checks by voice id so frames share the raycast work
      voice.occlusionTimer =
          firstMeasure ? kOcclusionInterval * static_cast<float>((item.id % kStaggerBuckets) + 1) / kStaggerBuckets
                       : kOcclusionInterval;
      if (firstMeasure)
        voice.occlusion = voice.targetOcclusion;
    }

    for (auto &[id, voice] : impl.voices) {
      if (!voice.spatial || !voice.occlusionEnabled || !voice.wantPlaying || !voice.occlusionMeasured)
        continue;
      if (voice.occlusion != voice.targetOcclusion && smoothAlpha > 0.0f) {
        voice.occlusion += (voice.targetOcclusion - voice.occlusion) * smoothAlpha;
        if (voice.targetOcclusion <= 0.0f && voice.occlusion < 1e-4f)
          voice.occlusion = 0.0f;
      }
      if (voice.occlusion > 0.0f || voice.lpf)
        impl.applyVoiceOcclusion(voice);
    }
  } else if (!m_occlusionEnabled || (!impl.paused && !impl.hasListener)) {
    for (auto &[id, voice] : impl.voices)
      impl.resetVoiceOcclusion(voice);
  }
}

void AudioSystem::preload(const std::string &path) {
  if (m_impl->ready)
    m_impl->ensureDecoded(EngineConfig::resolveAsset(path));
}

uint32_t AudioSystem::playOneShot(const std::string &path, std::optional<glm::vec3> position, float volume, float pitch,
                                  bool occlusion) {
  auto &impl = *m_impl;
  auto sound = impl.ready ? impl.createEffect(EngineConfig::resolveAsset(path)) : nullptr;
  if (!sound)
    return 0;
  if (position && !isFiniteVec3(*position))
    position.reset(); // its samples would not be numbers either

  const float cleanVolume = volume > 0.0f ? volume : 0.0f;
  const AudioSource defaults;
  ma_sound_set_volume(sound.get(), cleanVolume);
  ma_sound_set_pitch(sound.get(), usablePitch(pitch));
  ma_sound_set_spatialization_enabled(sound.get(), position.has_value());
  if (position) {
    ma_sound_set_position(sound.get(), position->x, position->y, position->z);
    ma_sound_set_min_distance(sound.get(), defaults.minDistance);
    ma_sound_set_max_distance(sound.get(), defaults.maxDistance);
    ma_sound_set_rolloff(sound.get(), defaults.rolloff);
  }

  const uint32_t id = impl.nextVoice++;
  Impl::Voice voice;
  voice.sound = std::move(sound);
  voice.owner = -1;
  voice.wantPlaying = true;
  voice.fresh = false;
  voice.seenFrame = impl.frame;
  voice.baseVolume = cleanVolume;
  voice.spatial = position.has_value();
  voice.occlusionEnabled = occlusion;
  voice.position = position.value_or(glm::vec3(0.0f));
  voice.maxDistance = defaults.maxDistance;

  if (m_occlusionEnabled && impl.hasListener && m_physics && voice.spatial && voice.occlusionEnabled &&
      isFiniteVec3(voice.position) && isFiniteVec3(impl.listenerPosition)) {
    const float distance = glm::length(voice.position - impl.listenerPosition);
    if (std::isfinite(distance) && distance <= voice.maxDistance) {
      voice.targetOcclusion = impl.measureOcclusion(*m_physics, m_componentManager, m_occlusionLayers, voice);
      voice.occlusion = voice.targetOcclusion;
      voice.lastMeasuredListener = impl.listenerPosition;
      voice.lastMeasuredSource = voice.position;
      voice.lastMeasuredDistance = distance;
      voice.occlusionMeasured = true;
      voice.moveCooldown = kOcclusionMoveCooldown;
      voice.occlusionTimer = kOcclusionInterval * static_cast<float>((id % kStaggerBuckets) + 1) / kStaggerBuckets;
      if (voice.occlusion > 0.0f)
        impl.applyVoiceOcclusion(voice, /*beforeStart=*/true);
    }
  }

  ma_sound_start(voice.sound.get());
  impl.voices.emplace(id, std::move(voice));
  return id;
}

void AudioSystem::stopVoice(uint32_t voice) {
  auto it = m_impl->voices.find(voice);
  if (it == m_impl->voices.end() || it->second.owner != -1) // a source's voice belongs to its component
    return;
  m_impl->endVoice(it->second.sound, it->second.lpf);
  m_impl->voices.erase(it);
}

void AudioSystem::setVoiceVolume(uint32_t voice, float volume) {
  auto it = m_impl->voices.find(voice);
  if (it != m_impl->voices.end() && it->second.owner == -1) {
    it->second.baseVolume = volume > 0.0f ? volume : 0.0f;
    ma_sound_set_volume(it->second.sound.get(),
                        it->second.baseVolume * (1.0f - it->second.occlusion * kOcclusionVolumeScale));
  }
}

bool AudioSystem::isVoicePlaying(uint32_t voice) const {
  auto it = m_impl->voices.find(voice);
  return it != m_impl->voices.end() && it->second.owner == -1 && !ma_sound_at_end(it->second.sound.get());
}

uint32_t AudioSystem::playMusic(const std::string &path, float volume, bool loop) {
  auto &impl = *m_impl;
  if (!impl.ready)
    return 0;
  for (auto it = impl.stack.begin(); it != impl.stack.end(); ++it)
    if (it->base) {
      impl.endSound(it->sound);
      impl.stack.erase(it);
      break;
    }
  auto sound = impl.openMusic(path, loop);
  if (!sound)
    return 0;
  Impl::Track track;
  track.handle = impl.nextVoice++;
  track.sound = std::move(sound);
  track.volume = volume;
  track.base = true;
  track.order = impl.trackOrder++;
  impl.stack.push_back(std::move(track));
  // The base is audible at once when nothing is pushed over it (as music always was), else it waits paused under them
  Impl::Track &added = impl.stack.back();
  if (impl.top() == &added) {
    added.gain = 1.0f;
    ma_sound_start(added.sound.get());
    added.started = true;
  }
  impl.setTrackVolume(added);
  return added.handle;
}

uint32_t AudioSystem::pushMusic(const std::string &path, const MusicOptions &options) {
  auto &impl = *m_impl;
  if (!impl.ready)
    return 0;
  auto sound = impl.openMusic(path, options.loop);
  if (!sound)
    return 0;
  const bool silent = !impl.anyAudible();
  Impl::Track track;
  track.handle = impl.nextVoice++;
  track.sound = std::move(sound);
  track.volume = options.volume;
  track.fade = std::max(options.fade.value_or(kDefaultMusicFade), 0.0f);
  track.fadeGiven = options.fade.has_value();
  track.priority = options.priority;
  track.order = impl.trackOrder++;
  // Over nothing audible it starts at full volume, unless a fade was asked for
  track.gain = silent && !track.fadeGiven ? 1.0f : 0.0f;
  impl.stack.push_back(std::move(track));
  Impl::Track &added = impl.stack.back();
  if (impl.top() == &added) {
    impl.crossfadeRate = 1.0f / std::max(added.fade, 0.01f);
    ma_sound_start(added.sound.get());
    added.started = true;
  }
  impl.setTrackVolume(added);
  return added.handle;
}

void AudioSystem::popMusic(uint32_t music, std::optional<float> fade) {
  if (music == 0 || !m_impl->findTrack(music))
    return;
  const Impl::Track *track = m_impl->findTrack(music);
  m_impl->removeTrack(music, fade.value_or(track->fade));
}

void AudioSystem::stopMusic(uint32_t music) {
  Impl::Track *track = m_impl->findTrack(music);
  if (!track)
    return;
  m_impl->removeTrack(track->handle, std::nullopt);
}

void AudioSystem::setMusicVolume(float volume, uint32_t music) {
  if (Impl::Track *track = m_impl->findTrack(music)) {
    track->volume = (volume > 0.0f ? volume : 0.0f);
    m_impl->setTrackVolume(*track);
  }
}

bool AudioSystem::isMusicPlaying(uint32_t music) const {
  const Impl::Track *track = m_impl->findTrack(music);
  return track && !ma_sound_at_end(track->sound.get());
}

uint32_t AudioSystem::currentMusic() const {
  auto *track = const_cast<Impl &>(*m_impl).top();
  return track ? track->handle : 0;
}

std::vector<MusicState> AudioSystem::musicStack() const {
  std::vector<MusicState> states;
  auto describe = [&](const Impl::Track &track, bool leaving) {
    MusicState state;
    state.handle = track.handle;
    state.priority = track.priority;
    state.base = track.base;
    state.gain = track.gain;
    state.playing = track.started;
    state.leaving = leaving;
    state.volume = track.volume;
    ma_uint64 cursor = 0;
    ma_sound_get_cursor_in_pcm_frames(track.sound.get(), &cursor);
    state.cursor = cursor;
    states.push_back(state);
  };
  for (const Impl::Track &track : m_impl->stack)
    describe(track, false);
  for (const Impl::Track &track : m_impl->leaving)
    describe(track, true);
  return states;
}

void AudioSystem::setOcclusion(bool enabled) {
  m_occlusionEnabled = enabled;
  if (!enabled && m_impl->ready) {
    for (auto &[id, voice] : m_impl->voices) {
      if (voice.occlusion > 0.0f || voice.targetOcclusion > 0.0f || voice.lastHitCount > 0) {
        voice.targetOcclusion = 0.0f;
        voice.occlusion = 0.0f;
        voice.lastHitCount = 0;
        voice.occlusionMeasured = false;
        m_impl->applyVoiceOcclusion(voice);
      }
    }
  }
}

bool AudioSystem::isBusRunning(Bus bus) const {
  return m_impl->ready && ma_sound_group_is_playing(bus == Bus::Music ? &m_impl->music : &m_impl->effects);
}

uint64_t AudioSystem::voiceCursor(uint32_t voice) const {
  if (voice == 0)
    return musicCursor();
  auto it = m_impl->voices.find(voice);
  ma_uint64 cursor = 0;
  if (it != m_impl->voices.end())
    ma_sound_get_cursor_in_pcm_frames(it->second.sound.get(), &cursor);
  return cursor;
}

uint64_t AudioSystem::musicCursor(uint32_t music) const {
  ma_uint64 cursor = 0;
  if (const Impl::Track *track = m_impl->findTrack(music))
    ma_sound_get_cursor_in_pcm_frames(track->sound.get(), &cursor);
  return cursor;
}

float AudioSystem::voiceOcclusion(uint32_t voice) const {
  auto it = m_impl->voices.find(voice);
  return it != m_impl->voices.end() ? it->second.occlusion : 0.0f;
}

float AudioSystem::voiceCutoff(uint32_t voice) const {
  auto it = m_impl->voices.find(voice);
  if (it == m_impl->voices.end() || !it->second.lpf)
    return kMaxCutoffHz;
  return it->second.appliedCutoff;
}

float AudioSystem::voiceVolume(uint32_t voice) const {
  auto it = m_impl->voices.find(voice);
  return it != m_impl->voices.end() && it->second.sound ? ma_sound_get_volume(it->second.sound.get()) : 0.0f;
}

float AudioSystem::entityOcclusion(Entity entity) const {
  const AudioSource *source = m_componentManager.tryGet<AudioSource>(entity);
  return source && source->voice != 0 ? voiceOcclusion(source->voice) : 0.0f;
}

float AudioSystem::entityCutoff(Entity entity) const {
  const AudioSource *source = m_componentManager.tryGet<AudioSource>(entity);
  return source && source->voice != 0 ? voiceCutoff(source->voice) : kMaxCutoffHz;
}

uint64_t AudioSystem::occlusionRayCount() const { return m_impl->occlusionRayCount; }

size_t AudioSystem::activeFilterCount() const {
  size_t count = 0;
  for (const auto &[id, voice] : m_impl->voices)
    if (voice.lpf)
      ++count;
  for (const Impl::EndingVoice &item : m_impl->ending)
    if (item.lpf)
      ++count;
  return count;
}

std::vector<AudioOcclusionDebugRay> AudioSystem::occlusionDebugRays() const {
  std::vector<AudioOcclusionDebugRay> rays;
  if (!m_impl->hasListener)
    return rays;
  for (const auto &[id, voice] : m_impl->voices) {
    if (!voice.spatial || !voice.wantPlaying)
      continue;
    if (glm::length(voice.position - m_impl->listenerPosition) > voice.maxDistance)
      continue;
    AudioOcclusionDebugRay ray;
    ray.listener = m_impl->listenerPosition;
    ray.source = voice.position;
    ray.occlusion = voice.occlusion;
    for (int i = 0; i < voice.lastHitCount; ++i)
      ray.hits.push_back(voice.lastHits[static_cast<size_t>(i)]);
    rays.push_back(std::move(ray));
  }
  return rays;
}

void AudioSystem::setMasterVolume(float volume) {
  m_impl->masterVolume = (volume > 0.0f ? volume : 0.0f);
  if (m_impl->ready)
    ma_engine_set_volume(&m_impl->engine, m_impl->masterVolume);
}

float AudioSystem::getMasterVolume() const { return m_impl->masterVolume; }

void AudioSystem::setBusVolume(Bus bus, float volume) {
  volume = (volume > 0.0f ? volume : 0.0f);
  float &stored = bus == Bus::Music ? m_impl->musicVolume : m_impl->effectsVolume;
  stored = volume;
  if (m_impl->ready)
    ma_sound_group_set_volume(bus == Bus::Music ? &m_impl->music : &m_impl->effects, volume);
}

float AudioSystem::getBusVolume(Bus bus) const {
  return bus == Bus::Music ? m_impl->musicVolume : m_impl->effectsVolume;
}

size_t AudioSystem::getVoiceCount() const { return m_impl->voices.size(); }
