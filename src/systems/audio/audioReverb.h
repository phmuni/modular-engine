#pragma once
// The reverb of ReverbZones: which mix the listener hears where it stands (reverbAt), and the effect itself
// (ZoneReverb, Freeverb by way of miniaudio's verblib) that the effects bus goes through. Kept apart from the audio
// device so both can be tested without one.

#include "components/reverbZone.h"

#include <glm/glm.hpp>
#include <memory>
#include <vector>

struct ReverbMix {
  float wet = 0.0f; // 0: no reverb at all
  float roomSize = 0.5f;
  float damping = 0.5f;
  float width = 1.0f;
  bool operator==(const ReverbMix &o) const {
    return wet == o.wet && roomSize == o.roomSize && damping == o.damping && width == o.width;
  }
};

struct PlacedReverbZone {
  ReverbZone zone;
  glm::vec3 position{0.0f};
};

// How much of a zone is heard at `listener`: 1 inside its radius, down to 0 over its blendDistance
float reverbZoneWeight(const PlacedReverbZone &zone, const glm::vec3 &listener);
// The mix at `listener`: the zones that reach it, lowest priority first (in equal priority the farther first), each
// mixed in over what is below by its weight; no zone: wet 0
ReverbMix reverbAt(const std::vector<PlacedReverbZone> &zones, const glm::vec3 &listener);
// `current` moved toward `target` over about `seconds` (frame-rate independent)
ReverbMix smoothReverb(const ReverbMix &current, const ReverbMix &target, float dt, float seconds = 0.25f);

// The effect, for interleaved float frames of 1 or 2 channels. Not thread-safe: set() and process() go on the thread
// that processes (the audio thread hands set() its values through an atomic, see AudioSystem).
class ZoneReverb {
public:
  ZoneReverb();
  ~ZoneReverb();
  ZoneReverb(const ZoneReverb &) = delete;
  ZoneReverb &operator=(const ZoneReverb &) = delete;
  // False for a sample rate or channel count the reverb does not take (it then passes the sound through)
  bool init(unsigned sampleRate, unsigned channels);
  void set(const ReverbMix &mix);
  // in and out may be the same buffer. With wet 0, once the echo has died away, the sound passes through untouched
  // and the reverb costs nothing.
  void process(const float *in, float *out, unsigned frames);
  bool bypassed() const { return m_bypassed; }

private:
  struct State;
  std::unique_ptr<State> m_state;
  unsigned m_channels = 0;
  unsigned m_sampleRate = 0;
  ReverbMix m_mix;
  unsigned long m_silentFrames = 0; // since wet went to 0
  bool m_bypassed = true;
};
