#pragma once
// Plays one model's animation clips on another: a pack of animations for every character of a family, instead of the same
// clips inside each file. The skeletons are matched by the names of their bones; upper and lower case, separators
// ("upperarm.l", "UpperArm_L") and a rig's prefix ("mixamorig:Hips") make no difference.
//
// The clips are converted to the other skeleton once, when they are added, and are then like its own: state machines,
// blends, layers, events, root motion and IK know no difference, and playing one costs the same.
//  - Turns are carried over as turns from the rest pose, so the bones' own axes may differ. Both models must rest in the
//    same posture (both in a T, say) and face the same way.
//  - Movements (the hips, a root) are made larger or smaller with the skeleton; every bone keeps its own length.
//  - A bone only one of them has is left alone: at rest, or not played.

#include <string>

struct MeshAnimation;

namespace ClipSharing {
struct Result {
  bool matched = false; // some bone of the source's clips is in the target
  int added = 0;        // clips it did not have (one with a name it has already is not added)
  int bones = 0, animatedBones = 0; // how many of the bones the source's clips move the target has, and how many those are
};
Result add(MeshAnimation &target, const MeshAnimation &source);

// The same from a glTF file (a path like any other asset's), read here; a file already added is not read again. False,
// with a warning, when it cannot be read, has no clips, or shares no bone with the model.
bool addFrom(MeshAnimation &target, const std::string &file);
} // namespace ClipSharing
