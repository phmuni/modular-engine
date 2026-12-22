#pragma once
// Finds the parts of a humanoid in a skeleton by the names its bones usually have (KayKit's "upperleg.l", Mixamo's
// "mixamorig:LeftUpLeg", "thigh_r", "Bip001 L Thigh", ...). Foot IK, look-at and the ragdoll all start from this; a rig that names its
// bones differently gives each of them a way to say which bones it means.

#include "rendering/resources/mesh.h"
#include <string>

struct HumanoidRig {
  struct Leg {
    int hip = -1, knee = -1, foot = -1, toes = -1; // nodes: the thigh, the shin, the foot and its toes
  };
  struct Arm {
    int shoulder = -1, upper = -1, lower = -1, hand = -1;
    int wrist = -1; // of a rig with a bone of its own between the forearm and the hand (KayKit)
  };
  int hips = -1, spine = -1, chest = -1, neck = -1, head = -1;
  Leg legs[2]; // left, right
  Arm arms[2];

  bool hasLegs() const {
    for (const Leg &leg : legs)
      if (leg.hip < 0 || leg.knee < 0 || leg.foot < 0)
        return false;
    return true;
  }
};

// Control and helper nodes (IK targets, pole vectors, rolls) are skipped. Parts it does not find stay -1.
HumanoidRig detectHumanoid(const Skeleton &skeleton);

// What most of a skeleton's names begin with, up to a "_" or a space: the character's or the rig's name ("Character1_" of
// Maya's HumanIK, "Bip001 " of 3ds Max), which says nothing of the bone. "" when there is none.
std::string rigPrefix(const Skeleton &skeleton);

// The node with this exact name, or -1
int findSkeletonNode(const Skeleton &skeleton, const std::string &name);
