#include "systems/audio/audioReverb.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#define VERBLIB_IMPLEMENTATION
#ifdef _MSC_VER
#pragma warning(push, 0)
#else
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wold-style-cast"
#pragma GCC diagnostic ignored "-Wdouble-promotion"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#endif
#include <extras/nodes/ma_reverb_node/verblib.h>
#ifdef _MSC_VER
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#endif

namespace {
// A 0..1 setting as the reverb takes it: NaN or infinite (from C++ or a hand-written file) is 0
float unit(float value) { return std::isfinite(value) ? std::clamp(value, 0.0f, 1.0f) : 0.0f; }
bool finite(const ReverbMix &mix) {
  return std::isfinite(mix.wet) && std::isfinite(mix.roomSize) && std::isfinite(mix.damping) &&
         std::isfinite(mix.width);
}
} // namespace

float reverbZoneWeight(const PlacedReverbZone &placed, const glm::vec3 &listener) {
  const ReverbZone &zone = placed.zone;
  if (!std::isfinite(zone.radius) || !std::isfinite(zone.blendDistance))
    return 0.0f;
  const float distance = glm::length(listener - placed.position);
  const float radius = std::max(zone.radius, 0.0f);
  if (distance <= radius)
    return 1.0f;
  const float blend = std::max(zone.blendDistance, 0.0f);
  if (blend <= 0.0f || distance >= radius + blend)
    return 0.0f;
  return 1.0f - (distance - radius) / blend;
}

ReverbMix reverbAt(const std::vector<PlacedReverbZone> &zones, const glm::vec3 &listener) {
  struct Reaching {
    const ReverbZone *zone;
    float weight;
    float distance;
  };
  std::vector<Reaching> reaching;
  for (const PlacedReverbZone &placed : zones) {
    const float weight = reverbZoneWeight(placed, listener);
    if (weight > 0.0f)
      reaching.push_back({&placed.zone, weight, glm::length(listener - placed.position)});
  }
  ReverbMix mix;
  if (reaching.empty())
    return mix;
  std::sort(reaching.begin(), reaching.end(), [](const Reaching &a, const Reaching &b) {
    return a.zone->priority != b.zone->priority ? a.zone->priority < b.zone->priority : a.distance > b.distance;
  });
  // Under the first there is no reverb: only its loudness fades in, its room is the room
  const ReverbZone &first = *reaching.front().zone;
  mix.roomSize = unit(first.roomSize);
  mix.damping = unit(first.damping);
  mix.width = unit(first.width);
  for (const Reaching &each : reaching) {
    const ReverbZone &zone = *each.zone;
    const float w = each.weight;
    mix.wet += (unit(zone.wet) - mix.wet) * w;
    mix.roomSize += (unit(zone.roomSize) - mix.roomSize) * w;
    mix.damping += (unit(zone.damping) - mix.damping) * w;
    mix.width += (unit(zone.width) - mix.width) * w;
  }
  return mix;
}

ReverbMix smoothReverb(const ReverbMix &current, const ReverbMix &target, float dt, float seconds) {
  if (!(dt > 0.0f) || seconds <= 0.0f || !finite(current))
    return target;
  const float t = 1.0f - std::exp(-dt / (seconds / 3.0f)); // within 5% of the target after `seconds`
  auto toward = [t](float from, float to) {
    const float next = from + (to - from) * t;
    return std::fabs(next - to) < 1e-4f ? to : next;
  };
  ReverbMix mix;
  // With nothing heard, the room follows at once: a reverb fading in starts in its own room
  const bool silent = current.wet <= 0.0f;
  mix.wet = toward(current.wet, target.wet);
  mix.roomSize = silent ? target.roomSize : toward(current.roomSize, target.roomSize);
  mix.damping = silent ? target.damping : toward(current.damping, target.damping);
  mix.width = silent ? target.width : toward(current.width, target.width);
  return mix;
}

struct ZoneReverb::State {
  verblib verb;
};

ZoneReverb::ZoneReverb() = default;
ZoneReverb::~ZoneReverb() = default;

bool ZoneReverb::init(unsigned sampleRate, unsigned channels) {
  m_state.reset();
  m_channels = 0;
  if (channels < 1 || channels > 2)
    return false;
  auto state = std::make_unique<State>();
  if (!verblib_initialize(&state->verb, sampleRate, channels))
    return false;
  verblib_set_dry(&state->verb, 0.5f); // verblib scales dry by 2: the sound itself at full
  verblib_set_wet(&state->verb, 0.0f);
  m_state = std::move(state);
  m_channels = channels;
  m_sampleRate = sampleRate;
  m_mix = ReverbMix{};
  m_bypassed = true;
  m_silentFrames = 0;
  return true;
}

void ZoneReverb::set(const ReverbMix &mix) {
  if (!m_state || mix == m_mix)
    return;
  verblib &verb = m_state->verb;
  if (mix.roomSize != m_mix.roomSize)
    verblib_set_room_size(&verb, std::clamp(mix.roomSize, 0.0f, 1.0f));
  if (mix.damping != m_mix.damping)
    verblib_set_damping(&verb, std::clamp(mix.damping, 0.0f, 1.0f));
  if (mix.width != m_mix.width)
    verblib_set_width(&verb, std::clamp(mix.width, 0.0f, 1.0f));
  if (mix.wet != m_mix.wet)
    verblib_set_wet(&verb, std::clamp(mix.wet, 0.0f, 1.0f) / 3.0f); // verblib scales wet by 3: 1 is a full echo
  if (mix.wet > 0.0f) {
    if (m_bypassed)
      verblib_mute(&verb); // no stale echo from the last time
    m_bypassed = false;
    m_silentFrames = 0;
  }
  m_mix = mix;
}

void ZoneReverb::process(const float *in, float *out, unsigned frames) {
  const size_t samples = static_cast<size_t>(frames) * std::max(m_channels, 1u);
  if (!m_state || m_bypassed) {
    if (in != out)
      std::memmove(out, in, samples * sizeof(float));
    return;
  }
  // A sample that is not a number (a damaged sound file) would go round the echoes for good, and all sound with it
  for (size_t i = 0; i < samples; ++i)
    out[i] = std::isfinite(in[i]) ? in[i] : 0.0f;
  verblib_process(&m_state->verb, out, out, frames);
  if (m_mix.wet <= 0.0f) {
    // Off: the echo rings out, then the sound goes past untouched
    m_silentFrames += frames;
    if (m_silentFrames > verblib_get_decay_time_in_frames(&m_state->verb) + m_sampleRate / 2)
      m_bypassed = true;
  }
}
