#pragma once
// A place where sounds echo (Unity's AudioReverbZone): a sphere around the entity's position. While the listener (the
// active camera) is inside `radius` the sound effects get this reverb in full; over the next `blendDistance` it fades
// out. Where zones overlap, the higher priority is mixed in over the lower (in equal priority, the nearer). Music is
// not reverberated. See AudioSystem and systems/audio/audioReverb.h.

#include <string>

struct ReverbZone {
  float radius = 10.0f;
  float blendDistance = 4.0f;
  int priority = 0;
  // The reverb (Freeverb): how big the room sounds and how long it rings (0 to 1), how much the walls soak up high
  // tones (0 bright, 1 dull), how loud the echo is next to the sound itself (0 to 1), and how wide it spreads (0 mono,
  // 1 full stereo)
  float roomSize = 0.6f;
  float damping = 0.5f;
  float wet = 0.3f;
  float width = 1.0f;

  // Preset values by name: "room", "hall", "cave", "bathroom" or "small"; false (unchanged) for any other name
  bool applyPreset(const std::string &name) {
    struct Preset {
      const char *name;
      float roomSize, damping, wet, width;
    };
    static const Preset presets[] = {{"small", 0.3f, 0.6f, 0.2f, 0.8f},
                                     {"room", 0.6f, 0.5f, 0.3f, 1.0f},
                                     {"bathroom", 0.55f, 0.15f, 0.45f, 1.0f},
                                     {"hall", 0.85f, 0.4f, 0.4f, 1.0f},
                                     {"cave", 0.95f, 0.25f, 0.55f, 1.0f}};
    for (const Preset &preset : presets)
      if (name == preset.name) {
        roomSize = preset.roomSize;
        damping = preset.damping;
        wet = preset.wet;
        width = preset.width;
        return true;
      }
    return false;
  }
};
