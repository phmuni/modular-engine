#pragma once
// Plays one model's animation clips on another: a pack of animations for every character of a family, or for any
// humanoid, instead of the same clips inside each file.
//
// The clips are converted to the other skeleton once, when they are added, and are then like its own: state machines,
// blends, layers, events, root motion and IK know no difference, and playing one costs the same.
//
// Bones are matched by an explicit map, then by name (upper and lower case, separators and a rig's prefix make no
// difference: "upperarm.l", "UpperArm_L", "mixamorig:Hips", "Character1_Hips"), then by their part in a humanoid
// (rendering/resources/skeletonRoles.h: "LeftUpLeg" is "upperleg.l"). How the clips are converted depends on what that
// finds:
//
//  Rigs of one family (the names are enough, both rest in the same posture and face the same way): key by key. The same
//  skeleton gets the same clips.
//  - Turns are carried over as turns from the rest pose, so the bones' own axes may differ.
//  - Movements (the hips, a root) are made larger or smaller with the skeleton; every bone keeps its own length.
//
//  Different rigs: the clip is posed at its keys (and at least 30 times a second) and each pose is carried over.
//  - A bone turns in the model's space as its match does, so what a bone without a match does (a third spine) reaches
//    those after it.
//  - Arms and legs point where the source's do, whatever the posture each rests in (a T, an A).
//  - Models that face different ways, or have another axis up, are turned to agree.
//  - The hips and what is above them move in proportion to how high the hips are over the feet.
//
// A bone only one of them has is left alone: at rest, or not played.

#include <map>
#include <string>
#include <vector>

struct MeshAnimation;

namespace ClipSharing {
struct Options {
  std::string name;                         // for the clip of a file that has only one; "": its own
  std::map<std::string, std::string> bones; // the source's bone -> the target's; "" leaves it out
};

enum class Match { None, Name, Role, Map };

// What became of one bone that the source's clips move
struct Bone {
  std::string source;
  std::string target; // "" when none
  Match match = Match::None;
};

struct Result {
  bool matched = false; // some bone of the source's clips is in the target
  int added = 0;        // clips it did not have (one with a name it has already is not added)
  int bones = 0,
      animatedBones = 0;     // how many of the bones the source's clips move the target has, and how many those are
  bool posed = false;        // converted pose by pose, as different rigs
  std::vector<Bone> matches; // of each bone the clips move
  std::vector<std::string> clips;           // the names of those added
  std::map<std::string, std::string> asked; // the options' bones, by their exact names where there are such
};

// A file whose clips a model was given
struct Source {
  std::string file; // as it was asked for
  std::string path; // on disk
  Options options;
  std::vector<std::string> clips;
  std::vector<Bone> bones;
  std::map<std::string, std::string> asked; // as in Result
};

// Whether a clip's name is one that exporters give to all ("mixamo.com", "Take 001"): the file's says more
bool saysNothing(const std::string &clipName);

Result add(MeshAnimation &target, const MeshAnimation &source, const Options &options = {});

// The same from a glTF file (a path like any other asset's), read here. A file already added is not read again, unless
// its options changed: its clips are then converted anew, in their places (when their new name is taken, they stay as
// they were, and this is false). A clip whose name says nothing (Mixamo calls
// all of them "mixamo.com") is called after the file when it is the only one. False, with a warning, when the file
// cannot be read, has no clips, or shares no bone with the model.
bool addFrom(MeshAnimation &target, const std::string &file, const Options &options = {});

// Takes out the clips a file gave. False when it gave none. The other files are read again: a clip of theirs that was
// not added, its name being taken by one of these, now is.
bool removeFrom(MeshAnimation &target, const std::string &file);
} // namespace ClipSharing
