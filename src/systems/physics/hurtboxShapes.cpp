#include "systems/physics/hurtboxShapes.h"

#include "components/hurtboxes.h"
#include "rendering/resources/skeletonPose.h"
#include "systems/physics/ragdollDescription.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <glm/gtc/quaternion.hpp>
#include <utility>

namespace {
constexpr float kRadiusShare = 0.95f; // the radius holds this share of the bone's vertices (a lone spike stays out)
constexpr float kLengthTrim = 0.01f;  // and its length all but this share at each end
constexpr float kSmallShare = 0.08f;  // a joint whose vertices span less than this of the model goes with the one above

// The value below which `share` of `values` lie (values reordered)
float percentile(std::vector<float> &values, float share) {
  const size_t at =
      std::min(values.size() - 1, static_cast<size_t>(share * static_cast<float>(values.size() - 1) + 0.5f));
  std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(at), values.end());
  return values[at];
}

glm::vec3 meanOf(const std::vector<glm::vec3> &points) {
  glm::dvec3 sum(0.0);
  for (const glm::vec3 &point : points)
    sum += glm::dvec3(point);
  return points.empty() ? glm::vec3(0.0f) : glm::vec3(sum / static_cast<double>(points.size()));
}

float spanOf(const std::vector<glm::vec3> &points) {
  if (points.empty())
    return 0.0f;
  glm::vec3 low = points.front(), high = points.front();
  for (const glm::vec3 &point : points) {
    low = glm::min(low, point);
    high = glm::max(high, point);
  }
  return glm::length(high - low);
}

// The direction the points spread the most in (the first principal axis, by power iteration)
glm::vec3 longestAxis(const std::vector<glm::vec3> &points, const glm::vec3 &mean) {
  glm::dmat3 spread(0.0);
  for (const glm::vec3 &point : points) {
    const glm::dvec3 d(point - mean);
    spread += glm::outerProduct(d, d);
  }
  const int widest =
      spread[0][0] >= spread[1][1] ? (spread[0][0] >= spread[2][2] ? 0 : 2) : (spread[1][1] >= spread[2][2] ? 1 : 2);
  glm::dvec3 axis = spread[widest]; // never across the answer: its own share of it is the largest
  if (!(glm::length(axis) > 1e-20))
    return {0.0f, 1.0f, 0.0f};
  axis = glm::normalize(axis);
  for (int i = 0; i < 48; ++i)
    axis = glm::normalize(spread * axis);
  return glm::vec3(axis);
}

// A node's turn alone: a hurtbox is in its space without the scale
glm::quat turnOf(const glm::mat4 &global) {
  glm::mat3 basis(global);
  for (int c = 0; c < 3; ++c)
    basis[c] = glm::length(basis[c]) > 1e-8f ? glm::normalize(basis[c]) : glm::mat3(1.0f)[c];
  return glm::normalize(glm::quat_cast(basis));
}
} // namespace

FittedCapsule fitCapsule(const std::vector<glm::vec3> &points, const glm::vec3 &origin, const glm::vec3 &axis) {
  FittedCapsule capsule;
  if (points.empty())
    return capsule;
  // Along the axis and across it; the axis moved to the middle of the points around it (a chest is in front of the
  // spine)
  std::vector<float> along(points.size()), across(points.size());
  for (size_t k = 0; k < points.size(); ++k) {
    const glm::vec3 d = points[k] - origin;
    along[k] = glm::dot(d, axis);
    capsule.center += d - axis * along[k];
  }
  capsule.center /= static_cast<float>(points.size());
  for (size_t k = 0; k < points.size(); ++k)
    across[k] = glm::length(points[k] - origin - axis * along[k] - capsule.center);
  capsule.radius = std::max(percentile(across, kRadiusShare), 1e-4f);
  const float low = percentile(along, kLengthTrim), high = percentile(along, 1.0f - kLengthTrim);
  capsule.start = low + capsule.radius;
  capsule.end = high - capsule.radius;
  if (capsule.start > capsule.end) // shorter than it is thick: a ball in the middle
    capsule.start = capsule.end = (low + high) * 0.5f;
  return capsule;
}

std::vector<HurtboxShape> hurtboxShapes(const RagdollDescription &humanoid) {
  std::vector<HurtboxShape> shapes;
  shapes.reserve(humanoid.bones.size());
  for (const RagdollBoneDescription &bone : humanoid.bones) {
    HurtboxShape &shape = shapes.emplace_back();
    shape.node = bone.node;
    shape.parent = bone.parent;
    shape.name = bone.name;
    shape.axis = bone.direction;
    shape.start = bone.hurtOffset + bone.direction * bone.hurtStart;
    shape.tip = bone.hurtOffset + bone.direction * bone.hurtEnd;
    shape.radius = bone.hurtRadius;
    shape.fitted = bone.hurtFitted;
  }
  return shapes;
}

std::vector<HurtboxShape> hurtboxShapes(const MeshAnimation &animation) {
  const Skeleton &skeleton = animation.skeleton;
  const size_t count = skeleton.nodes.size();
  // The joints of the skin; a model of rigid pieces alone has none, and then every node with a piece is one
  std::vector<bool> joint(count, false);
  for (size_t i = 0; i < std::min(animation.skinJointCount, skeleton.jointNodes.size()); ++i)
    if (const int node = skeleton.jointNodes[i]; node >= 0 && static_cast<size_t>(node) < count)
      joint[static_cast<size_t>(node)] = true;
  if (animation.skinJointCount == 0)
    for (const BodyPoint &point : animation.bodyPoints)
      if (point.node >= 0 && static_cast<size_t>(point.node) < count)
        joint[static_cast<size_t>(point.node)] = true;

  std::vector<int> jointAbove(count, -1); // at or above each node
  for (int node : skeleton.order) {
    const size_t n = static_cast<size_t>(node);
    const int parent = skeleton.nodes[n].parent;
    jointAbove[n] = joint[n] ? node : parent >= 0 ? jointAbove[static_cast<size_t>(parent)] : -1;
  }
  // As for a humanoid: a rigid piece counts on a joint or hung right on one, not further down (what a hand holds)
  std::vector<std::vector<glm::vec3>> points(count);
  std::vector<glm::vec3> all;
  for (const BodyPoint &point : animation.bodyPoints) {
    if (point.node < 0 || static_cast<size_t>(point.node) >= count)
      continue;
    int owner = jointAbove[static_cast<size_t>(point.node)];
    if (point.rigid && owner != point.node && owner != skeleton.nodes[static_cast<size_t>(point.node)].parent)
      owner = -1;
    if (owner < 0)
      continue;
    points[static_cast<size_t>(owner)].push_back(point.position);
    all.push_back(point.position);
  }

  // From the tips up: a joint that moves little hands it to the one above
  const float small = kSmallShare * spanOf(all);
  for (auto it = skeleton.order.rbegin(); it != skeleton.order.rend(); ++it) {
    std::vector<glm::vec3> &mine = points[static_cast<size_t>(*it)];
    if (mine.empty() || (mine.size() >= kMinFitPoints && spanOf(mine) >= small))
      continue;
    const int parent = skeleton.nodes[static_cast<size_t>(*it)].parent;
    if (const int above = parent >= 0 ? jointAbove[static_cast<size_t>(parent)] : -1; above >= 0) {
      std::vector<glm::vec3> &theirs = points[static_cast<size_t>(above)];
      theirs.insert(theirs.end(), mine.begin(), mine.end());
      mine.clear();
    } else if (mine.size() < kMinFitPoints) {
      mine.clear();
    }
  }

  std::vector<glm::mat4> globals, joints;
  SkeletonPose::jointMatrices(skeleton, SkeletonPose::rest(skeleton), globals, joints);
  std::vector<HurtboxShape> shapes;
  std::vector<int> shapeAbove(count, -1);
  for (int node : skeleton.order) {
    const size_t n = static_cast<size_t>(node);
    const int parent = skeleton.nodes[n].parent;
    shapeAbove[n] = parent >= 0 ? shapeAbove[static_cast<size_t>(parent)] : -1;
    if (points[n].empty())
      continue;
    const glm::quat toNode = glm::inverse(turnOf(globals[n]));
    const glm::vec3 origin(globals[n][3]), mean = meanOf(points[n]);
    glm::vec3 axis = longestAxis(points[n], mean);
    if (glm::dot(axis, mean - origin) < 0.0f) // away from the joint
      axis = -axis;
    const FittedCapsule capsule = fitCapsule(points[n], origin, axis);
    HurtboxShape shape;
    shape.node = node;
    shape.parent = shapeAbove[n];
    shape.name = skeleton.nodes[n].name.empty() ? "node " + std::to_string(node) : skeleton.nodes[n].name;
    shape.axis = toNode * axis;
    shape.start = toNode * (capsule.center + axis * capsule.start);
    shape.tip = toNode * (capsule.center + axis * capsule.end);
    shape.radius = capsule.radius;
    shape.fitted = true;
    shapeAbove[n] = static_cast<int>(shapes.size());
    shapes.push_back(std::move(shape));
  }
  return shapes;
}

HurtboxShape withSettings(HurtboxShape shape, const Hurtboxes &settings) {
  const float scale = std::isfinite(settings.scale) ? std::max(settings.scale, 0.01f) : 1.0f;
  const auto finite = [](const glm::vec3 &v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); };
  const HurtboxBone *own = settings.find(shape.name);
  if (own && own->custom && finite(own->start) && finite(own->tip) && std::isfinite(own->radius)) {
    shape.start = own->start;
    shape.tip = own->tip;
    shape.radius = std::max(own->radius, 1e-4f) * scale; // the ends stay where they were put
    shape.fitted = false;
    return shape;
  }
  if (scale == 1.0f)
    return shape;
  // Thicker (or thinner) around the same ends: the caps reach as far as they did
  const glm::vec3 low = shape.start - shape.axis * shape.radius, high = shape.tip + shape.axis * shape.radius;
  const float half = glm::length(high - low) * 0.5f;
  shape.radius *= scale;
  const float inset = std::min(shape.radius, half);
  shape.start = low + shape.axis * inset;
  shape.tip = high - shape.axis * inset;
  return shape;
}

HurtboxTwin hurtboxTwin(const std::vector<HurtboxShape> &shapes, const std::string &bone) {
  const auto indexOf = [&](const std::string &name) {
    for (size_t i = 0; i < shapes.size(); ++i)
      if (shapes[i].name == name)
        return static_cast<int>(i);
    return -1;
  };
  // The name with each side in it turned into the other: only one that another bone has counts, so a word that
  // merely has a "left" in it does no harm
  static constexpr std::pair<const char *, const char *> kWords[] = {
      {"left", "right"}, {"Left", "Right"}, {"LEFT", "RIGHT"}, {"right", "left"}, {"Right", "Left"}, {"RIGHT", "LEFT"}};
  for (const auto &[from, to] : kWords)
    for (size_t at = bone.find(from); at != std::string::npos; at = bone.find(from, at + 1)) {
      std::string other = bone;
      other.replace(at, std::string(from).size(), to);
      if (const int index = indexOf(other); index >= 0)
        return {index, std::tolower(static_cast<unsigned char>(from[0])) == 'l'};
    }
  const auto is = [&bone](size_t at, int (*kind)(int)) { return kind(static_cast<unsigned char>(bone[at])) != 0; };
  for (size_t i = 0; i < bone.size(); ++i) {
    const char letter = static_cast<char>(std::tolower(static_cast<unsigned char>(bone[i])));
    if (letter != 'l' && letter != 'r')
      continue;
    // On its own ("arm_l", "L Thigh"), or a capital where a word ends or begins ("ThighL", "LThigh"), or before one
    // that opens the name ("lThigh")
    const bool upper = is(i, std::isupper);
    const bool opens = i == 0 || !is(i - 1, std::isalpha) || (upper && is(i - 1, std::islower));
    const bool closes =
        i + 1 == bone.size() || !is(i + 1, std::isalpha) || ((upper || i == 0) && is(i + 1, std::isupper));
    if (!opens || !closes)
      continue;
    std::string other = bone;
    other[i] = letter == 'l' ? (upper ? 'R' : 'r') : (upper ? 'L' : 'l');
    if (const int index = indexOf(other); index >= 0)
      return {index, letter == 'l'};
  }
  return {};
}

std::optional<HurtboxBone> mirroredHurtbox(const Skeleton &skeleton, const std::vector<HurtboxShape> &shapes,
                                           const Hurtboxes &settings, const std::string &bone) {
  const HurtboxTwin twin = hurtboxTwin(shapes, bone);
  if (twin.index < 0)
    return std::nullopt;
  const HurtboxBone *own = settings.find(bone);
  HurtboxBone result = own ? *own : HurtboxBone();
  result.bone = shapes[static_cast<size_t>(twin.index)].name;
  if (!result.custom)
    return result;

  std::vector<glm::mat4> globals, joints;
  SkeletonPose::jointMatrices(skeleton, SkeletonPose::rest(skeleton), globals, joints);
  const auto placed = [&](const HurtboxShape &shape) {
    return shape.node >= 0 && static_cast<size_t>(shape.node) < globals.size();
  };
  // Which way is across: from the right bones to the left ones, all the pairs together
  glm::vec3 across(0.0f);
  const HurtboxShape *from = nullptr;
  for (const HurtboxShape &shape : shapes) {
    if (!from && shape.name == bone) // the first of that name, as hurtboxFrame
      from = &shape;
    const HurtboxTwin pair = hurtboxTwin(shapes, shape.name);
    if (pair.index < 0 || !pair.left || !placed(shape) || !placed(shapes[static_cast<size_t>(pair.index)]))
      continue;
    across += glm::vec3(globals[static_cast<size_t>(shape.node)][3]) -
              glm::vec3(globals[static_cast<size_t>(shapes[static_cast<size_t>(pair.index)].node)][3]);
  }
  const HurtboxShape &to = shapes[static_cast<size_t>(twin.index)];
  if (!from || !placed(*from) || !placed(to))
    return std::nullopt;
  // Pairs that all start at the same point (two wings on one joint) do not say: the side a model faces +Z with
  across = glm::length(across) > 1e-6f ? glm::normalize(across) : glm::vec3(1.0f, 0.0f, 0.0f);
  // Around each bone's own joint, so a pair that is not quite even at rest still has it at the same place on the limb
  const glm::quat outOf = turnOf(globals[static_cast<size_t>(from->node)]);
  const glm::quat into = glm::inverse(turnOf(globals[static_cast<size_t>(to.node)]));
  const auto mirrored = [&](const glm::vec3 &point) { return into * glm::reflect(outOf * point, across); };
  result.start = mirrored(result.start);
  result.tip = mirrored(result.tip);
  return result;
}
