#include "rendering/resources/skeletonRoles.h"

#include <algorithm>
#include <cctype>
#include <map>

namespace {
struct Parsed {
  std::string core; // lower case letters and digits, with the side and the rig's prefix taken out
  int side = -1;    // 0 left, 1 right, -1 none
};

bool endsWith(const std::string &text, const char *tail) {
  const std::string suffix(tail);
  return text.size() >= suffix.size() && text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}
bool startsWith(const std::string &text, const char *head) { return text.rfind(head, 0) == 0; }

Parsed parse(std::string name) {
  Parsed parsed;
  // "mixamorig:Hips", "Armature|hips": what follows the last colon or bar
  const size_t cut = name.find_last_of(":|");
  if (cut != std::string::npos)
    name = name.substr(cut + 1);
  std::string lower;
  for (char c : name)
    lower += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  for (const char *tail : {".l", "_l", "-l", " l"})
    if (endsWith(lower, tail)) {
      parsed.side = 0;
      lower.resize(lower.size() - 2);
    }
  for (const char *tail : {".r", "_r", "-r", " r"})
    if (endsWith(lower, tail)) {
      parsed.side = 1;
      lower.resize(lower.size() - 2);
    }
  for (const char *head : {"left", "right"}) {
    if (startsWith(lower, head)) {
      parsed.side = head[0] == 'l' ? 0 : 1;
      lower.erase(0, std::string(head).size());
    } else if (endsWith(lower, head)) {
      parsed.side = head[0] == 'l' ? 0 : 1;
      lower.resize(lower.size() - std::string(head).size());
    }
  }
  for (const char *head : {"l_", "l.", "l ", "r_", "r.", "r "})
    if (parsed.side < 0 && startsWith(lower, head)) {
      parsed.side = head[0] == 'l' ? 0 : 1;
      lower.erase(0, 2);
    }
  for (char c : lower)
    if (std::isalnum(static_cast<unsigned char>(c)))
      parsed.core += c;
  return parsed;
}

bool isHelper(const std::string &core) {
  return startsWith(core, "ik") || endsWith(core, "ik") || core.find("control") != std::string::npos ||
         core.find("pole") != std::string::npos || core.find("roll") != std::string::npos ||
         core.find("slot") != std::string::npos || core.find("target") != std::string::npos;
}

int depthOf(const Skeleton &skeleton, int node) {
  int depth = 0;
  for (int n = skeleton.nodes[node].parent; n >= 0; n = skeleton.nodes[n].parent)
    ++depth;
  return depth;
}

bool descendsFrom(const Skeleton &skeleton, int node, int ancestor) {
  for (int n = skeleton.nodes[node].parent; n >= 0; n = skeleton.nodes[n].parent)
    if (n == ancestor)
      return true;
  return false;
}
} // namespace

std::string rigPrefix(const Skeleton &skeleton) {
  std::map<std::string, int> counts;
  int named = 0;
  for (const SkeletonNode &node : skeleton.nodes) {
    named += !node.name.empty();
    if (const size_t cut = node.name.find_first_of("_ ");
        cut != std::string::npos && cut > 1 && cut + 1 < node.name.size())
      ++counts[node.name.substr(0, cut + 1)];
  }
  for (const auto &[prefix, count] : counts)
    if (count >= 5 && count * 5 >= named * 3) // of three in five: a side ("left_") is of fewer than half
      return prefix;
  return {};
}

int findSkeletonNode(const Skeleton &skeleton, const std::string &name) {
  for (size_t i = 0; i < skeleton.nodes.size(); ++i)
    if (skeleton.nodes[i].name == name)
      return static_cast<int>(i);
  return -1;
}

HumanoidRig detectHumanoid(const Skeleton &skeleton) {
  HumanoidRig rig;
  // The shallowest node of each role wins, so a helper deep in the tree does not take the place of the bone
  auto better = [&](int current, int candidate) {
    return current < 0 || depthOf(skeleton, candidate) < depthOf(skeleton, current);
  };
  int lowSpine = -1, highSpine = -1, namedChest = -1;
  const std::string prefix = rigPrefix(skeleton);
  for (int i : skeleton.order) {
    const std::string &name = skeleton.nodes[i].name;
    const Parsed p = parse(!prefix.empty() && startsWith(name, prefix.c_str()) ? name.substr(prefix.size()) : name);
    const std::string &c = p.core;
    if (c.empty() || isHelper(c))
      continue;
    auto setLimb = [&](int &slot) {
      if (better(slot, i))
        slot = i;
    };
    if (c == "hips" || c == "pelvis") {
      setLimb(rig.hips);
    } else if (c == "head") {
      setLimb(rig.head);
    } else if (c == "neck") {
      setLimb(rig.neck);
    } else if (c == "chest" || c == "upperchest") {
      namedChest = namedChest < 0 ? i : namedChest;
    } else if (c.rfind("spine", 0) == 0) {
      if (lowSpine < 0 || depthOf(skeleton, i) < depthOf(skeleton, lowSpine))
        lowSpine = i;
      if (highSpine < 0 || depthOf(skeleton, i) > depthOf(skeleton, highSpine))
        highSpine = i;
    } else if (p.side >= 0) {
      HumanoidRig::Leg &leg = rig.legs[p.side];
      HumanoidRig::Arm &arm = rig.arms[p.side];
      if (c == "upperleg" || c == "upleg" || c == "thigh")
        setLimb(leg.hip);
      else if (c == "lowerleg" || c == "calf" || c == "shin" || c == "leg")
        setLimb(leg.knee);
      else if (c == "foot")
        setLimb(leg.foot);
      else if (c == "toes" || c == "toe" || c == "toebase" || c == "toe0" || c == "ball")
        setLimb(leg.toes);
      else if (c == "upperarm" || c == "arm")
        setLimb(arm.upper);
      else if (c == "lowerarm" || c == "forearm")
        setLimb(arm.lower);
      else if (c == "hand")
        setLimb(arm.hand);
      else if (c == "wrist")
        setLimb(arm.wrist);
      else if (c == "shoulder" || c == "clavicle" || c == "collar" || c == "collarbone")
        setLimb(arm.shoulder);
    }
  }
  rig.spine = lowSpine;
  rig.chest = namedChest >= 0 ? namedChest : (highSpine != lowSpine ? highSpine : -1);
  if (rig.chest < 0)
    rig.chest = lowSpine;

  // A leg or arm whose bones are not a chain under each other is not one
  for (HumanoidRig::Leg &leg : rig.legs)
    if (leg.hip >= 0 && leg.knee >= 0 && leg.foot >= 0 &&
        !(descendsFrom(skeleton, leg.knee, leg.hip) && descendsFrom(skeleton, leg.foot, leg.knee)))
      leg = HumanoidRig::Leg();
  for (HumanoidRig::Arm &arm : rig.arms)
    if (arm.upper >= 0 && arm.lower >= 0 && !descendsFrom(skeleton, arm.lower, arm.upper))
      arm = HumanoidRig::Arm();
  return rig;
}
