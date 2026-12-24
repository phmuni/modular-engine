// What the editor draws over the Game view: boxes, handles and lines for the things a scene has that are not models
// (lights, probes, joints, hitboxes, navigation, sound, streaming), the stats and the hint.

#include "editor/editorUISystem.h"

#include "components/camera.h"
#include "components/cubemap.h"
#include "components/decal.h"
#include "components/hitbox.h"
#include "components/hurtboxes.h"
#include "components/joint.h"
#include "components/light.h"
#include "components/lightPlacement.h"
#include "components/lightProbeVolume.h"
#include "components/model.h"
#include "components/name.h"
#include "components/ragdoll.h"
#include "components/reverbZone.h"
#include "components/transform.h"
#include "editor/jointHandles.h"
#include "engine/engine.h"
#include "foundation/ecs/componentManager.h"
#include "foundation/profiler.h"
#include "rendering/resources/mesh.h"
#include "systems/animation/animationSystem.h"
#include "systems/app/cameraSystem.h"
#include "systems/app/stateSystem.h"
#include "systems/audio/audioSystem.h"
#include "systems/physics/ragdollSystem.h"
#include "systems/render/renderSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/navigationSystem.h"
#include "systems/scene/transformSystem.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <glm/glm.hpp>
#include <imgui/imgui.h>
#include <string>
#include <utility>
#include <vector>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/euler_angles.hpp>
#include <glm/gtx/quaternion.hpp>

void EditorUISystem::renderViewportHint(SystemManager &systemManager) {
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  if (!cameraSystem.canNavigate(systemManager.getSystem<StateSystem>()))
    return;
  ImGui::SetNextWindowPos(ImVec2(m_viewRect.x + m_viewRect.z * 0.5f, m_viewRect.y + m_viewRect.w - ui(10.0f)),
                          ImGuiCond_Always, ImVec2(0.5f, 1.0f));
  ImGui::SetNextWindowBgAlpha(0.45f);
  constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                      ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                      ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs;
  if (ImGui::Begin("##viewportHint", nullptr, kFlags)) {
    if (cameraSystem.isNavigating()) {
      ImGui::Text("Flying   speed x%.2f   Shift: faster   Q/E: up/down", cameraSystem.getFlySpeedScale());
    } else {
      ImGui::TextDisabled(
          "Right-drag: look  |  WASD: fly  |  Wheel: speed  |  Drag an object: move it (Align on: onto surfaces)");
    }
  }
  ImGui::End();
}

void EditorUISystem::recordFrame(float frameSeconds, float workSeconds, const RenderSystem &render) {
  using Count = FrameStats::Count;
  const RenderStats &drawn = render.getRenderer().getStats();
  const RenderSystem::OcclusionStats &occlusion = render.occlusionStats();
  const ClusteredLights::Stats &lights = render.lightStats();
  FrameStats::Counts counts;
  counts[Count::DrawCalls] = drawn.drawCalls;
  counts[Count::MeshesDrawn] = drawn.meshesDrawn;
  counts[Count::Culled] = render.getCulledCount();
  counts[Count::Occluded] = drawn.occlusionCulled;
  counts[Count::Triangles] = drawn.triangles;
  counts[Count::ShadowTriangles] = render.getShadowTriangles();
  counts[Count::PointShadowUpdates] = render.getPointShadowUpdates();
  counts[Count::Occluders] = occlusion.occluders;
  counts[Count::OccluderTriangles] = occlusion.occluderTriangles;
  counts[Count::OccluderCoverage] = occlusion.coverage;
  counts[Count::OcclusionTested] = occlusion.tested;
  counts[Count::OcclusionMs] = occlusion.milliseconds;
  counts[Count::Lights] = lights.lights;
  counts[Count::DirectionalLights] = lights.directional;
  counts[Count::LightBuildMs] = lights.buildMs;
  counts[Count::Particles] = drawn.particles;
  if (m_frameStats.record(frameSeconds, workSeconds, counts))
    m_overlayProfile.reset();
}

void EditorUISystem::renderStatsOverlay(Engine &engine, SystemManager &systemManager) {
  constexpr float kMargin = 10.0f;
  ImGui::SetNextWindowPos(ImVec2(m_viewRect.x + m_viewRect.z - kMargin, m_viewRect.y + kMargin), ImGuiCond_Always,
                          ImVec2(1.0f, 0.0f));
  ImGui::SetNextWindowBgAlpha(0.6f);

  constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                      ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                      ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs;
  if (ImGui::Begin("##stats", nullptr, kFlags)) {
    const FrameStats::Shown &frames = m_frameStats.shown();
    ImGui::Text("%.0f FPS", frames.fps);
    ImGui::Text("frame  %6.2f ms", frames.frameMs);
    ImGui::Text("work   %6.2f ms", frames.workMs);
    ImGui::Text("max    %6.2f ms", frames.maxMs);
    ImGui::Text("tris   %6.2f M", frames.counts[FrameStats::Count::Triangles] * 1e-6);
    if (systemManager.getSystem<RenderSystem>().occlusionStats().active)
      ImGui::Text("occl   %6.0f hidden (%.2f ms)", frames.counts[FrameStats::Count::Occluded],
                  frames.counts[FrameStats::Count::OcclusionMs]);
    // The profiler records while this overlay is up: the frame's CPU work, the GPU's span, and the dearest passes
    // (read again with the averages above, to change with them)
    if (!m_overlayProfile || m_overlayProfile->empty())
      m_overlayProfile = engine.profile();
    const std::vector<ProfileEntry> &profile = *m_overlayProfile;
    if (const ProfileEntry *frame = Profiler::find(profile, "frame")) {
      const ProfileEntry *swap = Profiler::find(profile, "swap");
      ImGui::Separator();
      ImGui::Text("cpu    %6.2f ms", frame->cpuMs - (swap ? swap->cpuMs : 0.0));
      const ProfileEntry *render = Profiler::find(profile, "frame/render");
      if (render && render->hasGpu())
        ImGui::Text("gpu    %6.2f ms", render->gpuMs);
      else
        ImGui::TextDisabled("gpu         n/a");
      // The passes with nothing timed inside them, dearest first
      std::vector<const ProfileEntry *> passes;
      for (size_t i = 0; i < profile.size(); ++i) {
        const bool inner = i + 1 < profile.size() && profile[i + 1].depth > profile[i].depth && profile[i + 1].hasGpu();
        if (profile[i].hasGpu() && !inner && profile[i].depth >= 2)
          passes.push_back(&profile[i]);
      }
      std::sort(passes.begin(), passes.end(),
                [](const ProfileEntry *a, const ProfileEntry *b) { return a->gpuMs > b->gpuMs; });
      for (size_t i = 0; i < passes.size() && i < 3; ++i)
        ImGui::Text("%-12.12s %5.2f", passes[i]->name.c_str(), passes[i]->gpuMs);
    }
    if (engine.streaming().isActive()) {
      int loaded = 0, loading = 0, total = 0;
      for (const StreamingArea &area : engine.streaming().areas()) {
        ++total;
        loaded += area.state == StreamingState::Loaded || area.state == StreamingState::Unloading;
        loading += area.state == StreamingState::Loading;
      }
      ImGui::Text("areas  %d/%d%s", loaded, total, loading ? " (loading)" : "");
    }
  }
  ImGui::End();
}

void EditorUISystem::drawSelectionBoxes(SystemManager &systemManager, ComponentManager &componentManager) {
  for (Entity entity : m_selection) {
    const bool primary = entity == selectedEntity;
    drawBox(systemManager, componentManager, entity,
            primary ? IM_COL32(255, 200, 60, 230) : IM_COL32(255, 140, 40, 170), primary ? 1.8f : 1.2f);
    drawProbeBox(systemManager, componentManager, entity);
    drawDecalBox(systemManager, componentManager, entity);
    drawLightProbeGizmo(systemManager, componentManager, entity);
    drawJointGizmo(systemManager, componentManager, entity);
    drawLightGizmo(systemManager, componentManager, entity);
    drawCameraGizmo(systemManager, componentManager, entity);
  }
}

void EditorUISystem::drawCameraGizmo(SystemManager &systemManager, ComponentManager &componentManager, Entity entity) {
  const Camera *shown = componentManager.tryGet<Camera>(entity);
  const auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Camera *camera = cameraSystem.viewCamera();
  if (!shown || !camera || shown == camera)
    return;
  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
  glm::vec3 from = shown->position;
  if (const Transform *transform = shown->isRelative ? componentManager.tryGet<Transform>(entity) : nullptr)
    from += transform->position;
  const glm::vec3 front = glm::normalize(shown->front);
  const glm::vec3 right = glm::normalize(glm::cross(front, shown->viewUp()));
  const glm::vec3 up = glm::cross(right, front);
  // What it sees, 1.5 units ahead
  constexpr float kAhead = 1.5f;
  const float aspect = cameraSystem.viewAspect() > 0.0f ? cameraSystem.viewAspect() : shown->aspectRatio;
  const float halfHeight = std::tan(glm::radians(std::clamp(shown->fov, 1.0f, 170.0f)) * 0.5f) * kAhead;
  const glm::vec3 center = from + front * kAhead;
  const glm::vec3 x = right * (halfHeight * aspect), y = up * halfHeight;
  const glm::vec3 corners[] = {center - x - y, center + x - y, center + x + y, center - x + y};
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  const auto line = [&](const glm::vec3 &a, const glm::vec3 &b) {
    const glm::vec4 start = toClip * glm::vec4(a, 1.0f), end = toClip * glm::vec4(b, 1.0f);
    if (start.w > 0.01f && end.w > 0.01f)
      drawList->AddLine(fromClip(start), fromClip(end), IM_COL32(230, 230, 240, 230), 1.5f);
  };
  for (int i = 0; i < 4; ++i) {
    line(from, corners[i]);
    line(corners[i], corners[(i + 1) % 4]);
  }
  line(corners[3], center + y * 1.4f); // the side that is up
  line(corners[2], center + y * 1.4f);
}

void EditorUISystem::drawLightGizmo(SystemManager &systemManager, ComponentManager &componentManager, Entity entity) {
  const auto *light = componentManager.tryGet<Light>(entity);
  const auto *transform = componentManager.tryGet<Transform>(entity);
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Camera *camera = cameraSystem.viewCamera();
  if (!light || !camera)
    return;
  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  auto line = [&](const glm::vec3 &from, const glm::vec3 &to, unsigned color, float thickness) {
    const glm::vec4 a = toClip * glm::vec4(from, 1.0f), b = toClip * glm::vec4(to, 1.0f);
    if (a.w > 0.01f && b.w > 0.01f)
      drawList->AddLine(fromClip(a), fromClip(b), color, thickness);
  };
  const unsigned color = IM_COL32(255, 235, 90, 240);
  const glm::vec3 origin = lightWorldPosition(*light, transform);
  const glm::vec4 clip = toClip * glm::vec4(origin, 1.0f);
  if (clip.w > 0.01f)
    drawList->AddCircleFilled(fromClip(clip), 5.0f, color);
  // How far it reaches, where it is exactly 0, dimmer
  const unsigned reach = IM_COL32(255, 235, 90, 110);
  const auto ring = [&](const glm::vec3 &center, const glm::vec3 &x, const glm::vec3 &y, unsigned ringColor) {
    constexpr int kSegments = 48;
    glm::vec3 previous = center + x;
    for (int i = 1; i <= kSegments; ++i) {
      const float angle = glm::two_pi<float>() * static_cast<float>(i) / kSegments;
      const glm::vec3 point = center + x * std::cos(angle) + y * std::sin(angle);
      line(previous, point, ringColor, 1.2f);
      previous = point;
    }
  };
  if (light->type == LightType::Point) {
    const glm::vec3 x(light->range, 0, 0), y(0, light->range, 0), z(0, 0, light->range);
    ring(origin, x, y, reach);
    ring(origin, x, z, reach);
    ring(origin, y, z, reach);
    return;
  }
  glm::vec3 direction = lightWorldDirection(*light, transform);
  if (glm::length(direction) < 1e-6f)
    return;
  direction = glm::normalize(direction);
  const float length = lightArrowLength(*light);
  const glm::vec3 tip = origin + direction * length;
  line(origin, tip, color, 2.0f);
  // The arrow head
  const glm::vec3 helper = std::abs(direction.y) > 0.9f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0);
  const glm::vec3 side = glm::normalize(glm::cross(direction, helper));
  const glm::vec3 up = glm::cross(side, direction);
  for (const glm::vec3 &offset : {side, -side, up, -up})
    line(tip, tip - direction * 0.3f + offset * 0.12f, color, 2.0f);
  if (light->type == LightType::Spot) {
    // The cones where the light ends and where it starts to fade (their cosines), across the arrow's tip, and on to
    // where the light stops reaching
    const float outer = std::acos(std::clamp(light->outerCutOff, 0.05f, 0.9999f));
    const float inner = std::acos(std::clamp(light->cutOff, 0.05f, 0.9999f));
    const unsigned cone = IM_COL32(255, 235, 90, 150);
    const float radius = length * std::tan(outer), faded = length * std::tan(inner);
    ring(tip, side * radius, up * radius, cone);
    ring(tip, side * faded, up * faded, reach);
    const glm::vec3 end = origin + direction * (light->range * std::cos(outer));
    const float endRadius = light->range * std::sin(outer);
    ring(end, side * endRadius, up * endRadius, reach);
    for (const glm::vec3 &offset : {side, -side, up, -up}) {
      line(origin, tip + offset * radius, cone, 1.2f);
      line(origin, end + offset * endRadius, reach, 1.2f);
    }
    // The cap over it: every point of it is as far from the light
    for (const glm::vec3 &across : {side, up}) {
      constexpr int kSegments = 16;
      const auto onCap = [&](int i) {
        const float angle = outer * (2.0f * static_cast<float>(i) / kSegments - 1.0f);
        return origin + (direction * std::cos(angle) + across * std::sin(angle)) * light->range;
      };
      for (int i = 0; i < kSegments; ++i)
        line(onCap(i), onCap(i + 1), reach, 1.2f);
    }
  }
}

// A selected cubemap's influence box (the world-aligned one the lit shader uses) in cyan, and inside it the
// box where the probe is at full strength (the blend distance in from each face) in a dimmer one
void EditorUISystem::drawProbeBox(SystemManager &systemManager, ComponentManager &componentManager, Entity entity) {
  const auto *probe = componentManager.tryGet<Cubemap>(entity);
  const auto *transform = componentManager.tryGet<Transform>(entity);
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Camera *camera = cameraSystem.viewCamera();
  if (!probe || !transform || !camera)
    return;
  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  auto drawWire = [&](const glm::vec3 &half, unsigned color, float thickness) {
    glm::vec4 corners[8];
    for (int i = 0; i < 8; ++i)
      corners[i] =
          toClip * glm::vec4(transform->position + glm::vec3(i & 1 ? half.x : -half.x, i & 2 ? half.y : -half.y,
                                                             i & 4 ? half.z : -half.z),
                             1.0f);
    for (int a = 0; a < 8; ++a)
      for (int bit = 1; bit < 8; bit <<= 1) {
        const int b = a | bit;
        if (b == a || corners[a].w <= 0.01f || corners[b].w <= 0.01f)
          continue;
        drawList->AddLine(fromClip(corners[a]), fromClip(corners[b]), color, thickness);
      }
  };
  const glm::vec3 half = glm::max(probe->size, glm::vec3(0.0f)) * 0.5f;
  drawWire(half, IM_COL32(80, 220, 255, 230), 1.6f);
  const glm::vec3 inner = glm::max(half - glm::vec3(std::max(probe->blendDistance, 0.0f)), glm::vec3(0.0f));
  if (probe->blendDistance > 0.0f && inner != half)
    drawWire(inner, IM_COL32(80, 220, 255, 110), 1.0f);
}

// A selected decal's box, and an arrow the way it goes
void EditorUISystem::drawDecalBox(SystemManager &systemManager, ComponentManager &componentManager, Entity entity) {
  const auto *decal = componentManager.tryGet<Decal>(entity);
  const auto *transform = componentManager.tryGet<Transform>(entity);
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Camera *camera = cameraSystem.viewCamera();
  if (!decal || !transform || !camera)
    return;
  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera) *
                           TransformSystem::calculateModelMatrix(*transform);
  const glm::vec3 half = glm::vec3(decal->size.x, decal->depth, decal->size.y) * 0.5f;
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  const auto line = [&](const glm::vec3 &from, const glm::vec3 &to, float thickness) {
    const glm::vec4 a = toClip * glm::vec4(from * half, 1.0f), b = toClip * glm::vec4(to * half, 1.0f);
    if (a.w > 0.01f && b.w > 0.01f)
      drawList->AddLine(fromClip(a), fromClip(b), IM_COL32(255, 120, 200, 230), thickness);
  };
  for (int a = 0; a < 8; ++a)
    for (int axis = 0; axis < 3; ++axis)
      if (!(a & (1 << axis))) {
        glm::vec3 from(a & 1 ? 1.0f : -1.0f, a & 2 ? 1.0f : -1.0f, a & 4 ? 1.0f : -1.0f), to = from;
        to[axis] = 1.0f;
        line(from, to, 1.4f);
      }
  const glm::vec3 tip(0.0f, -1.0f, 0.0f);
  line(glm::vec3(0.0f, 1.0f, 0.0f), tip, 2.0f);
  for (const glm::vec3 &offset : {glm::vec3(0.15f, 0.3f, 0.0f), glm::vec3(-0.15f, 0.3f, 0.0f)})
    line(tip, tip + offset, 2.0f);
}

void EditorUISystem::drawLightProbeGizmo(SystemManager &systemManager, ComponentManager &componentManager,
                                         Entity entity) {
  const auto *volume = componentManager.tryGet<LightProbeVolume>(entity);
  const auto *transform = componentManager.tryGet<Transform>(entity);
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Camera *camera = cameraSystem.viewCamera();
  if (!volume || !transform || !camera)
    return;
  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  const glm::vec3 half = glm::max(volume->size, glm::vec3(0.0f)) * 0.5f;
  const glm::ivec3 counts = volume->pointCounts();
  auto clipAt = [&](const glm::vec3 &share) {
    return toClip * glm::vec4(transform->position - half + 2.0f * half * share, 1.0f);
  };
  for (int a = 0; a < 8; ++a)
    for (int bit = 1; bit < 8; bit <<= 1) {
      const int b = a | bit;
      const glm::vec4 from = clipAt(glm::vec3(a & 1, (a >> 1) & 1, (a >> 2) & 1));
      const glm::vec4 to = clipAt(glm::vec3(b & 1, (b >> 1) & 1, (b >> 2) & 1));
      if (b != a && from.w > 0.01f && to.w > 0.01f)
        drawList->AddLine(fromClip(from), fromClip(to), IM_COL32(255, 220, 110, 230), 1.6f);
    }
  for (int z = 0; z < counts.z; ++z)
    for (int y = 0; y < counts.y; ++y)
      for (int x = 0; x < counts.x; ++x) {
        const glm::vec4 at = clipAt(glm::vec3(x, y, z) / glm::vec3(counts - 1));
        if (at.w > 0.01f)
          drawList->AddCircleFilled(fromClip(at), 2.0f, IM_COL32(255, 220, 110, 150), 6);
      }
}

// A selected joint: the anchor as a dot, the axis through it, the limits (an arc around a hinge's axis, a segment along
// a slider's) and a line to the other end (the target's origin, or the distance joint's far point). Where the limits
// are drawn assumes the joint was built where the bodies are now, which is so in the editor (moving a body builds it
// again).
void EditorUISystem::drawJointGizmo(SystemManager &systemManager, ComponentManager &componentManager, Entity entity) {
  const auto *joint = componentManager.tryGet<Joint>(entity);
  const auto *transform = componentManager.tryGet<Transform>(entity);
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Camera *camera = cameraSystem.viewCamera();
  if (!joint || !transform || !camera)
    return;
  auto &transformSystem = systemManager.getSystem<TransformSystem>();
  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  auto line = [&](const glm::vec3 &from, const glm::vec3 &to, unsigned color, float thickness) {
    const glm::vec4 a = toClip * glm::vec4(from, 1.0f), b = toClip * glm::vec4(to, 1.0f);
    if (a.w > 0.01f && b.w > 0.01f)
      drawList->AddLine(fromClip(a), fromClip(b), color, thickness);
  };
  const glm::mat4 model = transformSystem.calculateModelMatrix(*transform);
  const glm::mat3 rotation = jointRotation(model); // what the physics turns the axes by (a parent's scale left out too)
  const glm::vec3 anchor = glm::vec3(model * glm::vec4(joint->anchor, 1.0f));
  glm::vec3 axis = rotation * joint->axis;
  axis = glm::length(axis) > 1e-6f ? glm::normalize(axis) : glm::vec3(0, 1, 0);

  // The dot
  const glm::vec4 clip = toClip * glm::vec4(anchor, 1.0f);
  if (clip.w > 0.01f)
    drawList->AddCircleFilled(fromClip(clip), 5.0f, IM_COL32(255, 160, 40, 240));

  // What it holds on to
  glm::vec3 other = anchor; // the world
  bool hasOther = false;
  if (!joint->target.empty()) {
    Entity found = -1;
    componentManager.forEachComponent<Name>([&](Entity candidate, Name &name) {
      if (name.name == joint->target && (found == -1 || candidate < found) &&
          componentManager.has<Transform>(candidate))
        found = candidate;
    });
    if (found != -1) {
      const Transform &target = componentManager.get<Transform>(found);
      other = joint->type == JointType::Distance
                  ? glm::vec3(transformSystem.calculateModelMatrix(target) * glm::vec4(joint->targetAnchor, 1.0f))
                  : target.position;
      hasOther = true;
    }
  } else if (joint->type == JointType::Distance) {
    other = joint->targetAnchor;
    hasOther = true;
  }
  if (hasOther)
    line(anchor, other, IM_COL32(255, 160, 40, 200), 1.5f);

  if (joint->type == JointType::Configurable) {
    // The frame: X (the twist axis) cyan, Y magenta, as the physics makes Y perpendicular to X
    glm::vec3 second = rotation * joint->secondaryAxis;
    second -= axis * glm::dot(second, axis);
    line(anchor, anchor + axis * 0.8f, IM_COL32(80, 220, 255, 230), 2.0f);
    if (glm::length(second) > 1e-6f)
      line(anchor, anchor + glm::normalize(second) * 0.6f, IM_COL32(235, 90, 235, 230), 2.0f);
    return;
  }
  if (joint->type != JointType::Hinge && joint->type != JointType::Slider)
    return;
  const float length = 0.8f;
  line(anchor - axis * length, anchor + axis * length, IM_COL32(80, 220, 255, 230), 2.0f);
  if (!joint->limits)
    return;
  if (joint->type == JointType::Slider) {
    line(anchor + axis * std::min(joint->min, 0.0f), anchor + axis * std::max(joint->max, 0.0f),
         IM_COL32(120, 255, 120, 230), 3.0f);
    return;
  }
  // The same normal axis as the physics uses, so the arc starts where the hinge's 0 is
  const glm::vec3 zero = std::fabs(axis.x) > std::fabs(axis.y) ? glm::normalize(glm::vec3(-axis.z, 0.0f, axis.x))
                                                               : glm::normalize(glm::vec3(0.0f, axis.z, -axis.y));
  const float low = glm::radians(std::clamp(joint->min, -180.0f, 0.0f));
  const float high = glm::radians(std::clamp(joint->max, 0.0f, 180.0f));
  const int segments = 24;
  glm::vec3 previous = anchor + glm::angleAxis(low, axis) * zero * length;
  line(anchor, previous, IM_COL32(120, 255, 120, 200), 1.2f);
  for (int i = 1; i <= segments; ++i) {
    const float angle = low + (high - low) * static_cast<float>(i) / segments;
    const glm::vec3 point = anchor + glm::angleAxis(angle, axis) * zero * length;
    line(previous, point, IM_COL32(120, 255, 120, 230), 2.0f);
    previous = point;
  }
  line(anchor, previous, IM_COL32(120, 255, 120, 200), 1.2f);
  line(anchor, anchor + zero * length, IM_COL32(120, 255, 120, 90), 1.0f); // where it was built: 0
}

void EditorUISystem::drawBox(SystemManager &systemManager, ComponentManager &componentManager, Entity entity,
                             unsigned color, float thickness) {
  const auto *model = componentManager.tryGet<Model>(entity);
  const auto *transform = componentManager.tryGet<Transform>(entity);
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Camera *camera = cameraSystem.viewCamera();
  if (!model || !transform || !camera)
    return;

  const Mesh &mesh = systemManager.getSystem<ResourceSystem>().getMesh(model->meshHandle);
  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera) *
                           systemManager.getSystem<TransformSystem>().calculateModelMatrix(*transform);
  const glm::vec3 low = mesh.getBoundsMin(), high = mesh.getBoundsMax();
  glm::vec4 corners[8];
  for (int i = 0; i < 8; ++i)
    corners[i] = toClip * glm::vec4(i & 1 ? high.x : low.x, i & 2 ? high.y : low.y, i & 4 ? high.z : low.z, 1.0f);

  auto toScreen = [&](const glm::vec4 &clip) { return fromClip(clip); };
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  // The 12 edges: corners that differ in one bit
  for (int a = 0; a < 8; ++a)
    for (int bit = 1; bit < 8; bit <<= 1) {
      const int b = a | bit;
      if (b == a || corners[a].w <= 0.01f || corners[b].w <= 0.01f) // skip edges behind the camera
        continue;
      drawList->AddLine(toScreen(corners[a]), toScreen(corners[b]), color, thickness);
    }
}

void EditorUISystem::drawNavigation(Engine &engine, SystemManager &systemManager) {
  const NavigationSystem &navigation = engine.getSystemManager().getSystem<NavigationSystem>();
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Camera *camera = cameraSystem.viewCamera();
  if (!navigation.isBuilt() || !camera)
    return;

  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
  // False for a point behind the camera
  auto project = [&](const glm::vec3 &point, ImVec2 &screen) {
    const glm::vec4 clip = toClip * glm::vec4(point, 1.0f);
    if (clip.w <= 0.01f)
      return false;
    screen = fromClip(clip);
    return true;
  };

  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  constexpr float kDrawDistance = 40.0f; // far polygons are small and many: leave them out to keep this cheap
  const glm::vec3 lift(0.0f, 0.03f, 0.0f);
  navigation.forEachPolygon(camera->position, kDrawDistance, [&](const glm::vec3 *corners, int count) {
    ImVec2 screen[6];
    for (int i = 0; i < count; ++i)
      if (!project(corners[i] + lift, screen[i]))
        return;
    drawList->AddConvexPolyFilled(screen, count, IM_COL32(60, 200, 120, 70));
    drawList->AddPolyline(screen, count, IM_COL32(60, 220, 130, 160), ImDrawFlags_Closed, 1.0f);
  });

  const std::vector<glm::vec3> &path = navigation.getLastPath();
  for (size_t i = 0; i < path.size(); ++i) {
    ImVec2 point;
    if (!project(path[i] + glm::vec3(0.0f, 0.08f, 0.0f), point))
      continue;
    ImVec2 previous;
    if (i > 0 && project(path[i - 1] + glm::vec3(0.0f, 0.08f, 0.0f), previous))
      drawList->AddLine(previous, point, IM_COL32(255, 220, 60, 255), 2.5f);
    drawList->AddCircleFilled(point, 4.0f, IM_COL32(255, 120, 40, 255));
  }
}

void EditorUISystem::drawAgents(Engine &engine, SystemManager &systemManager) {
  const NavigationSystem &navigation = engine.getSystemManager().getSystem<NavigationSystem>();
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Camera *camera = cameraSystem.viewCamera();
  if (!camera)
    return;
  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
  auto project = [&](const glm::vec3 &point, ImVec2 &screen) {
    const glm::vec4 clip = toClip * glm::vec4(point, 1.0f);
    if (clip.w <= 0.01f)
      return false;
    screen = fromClip(clip);
    return true;
  };
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  const glm::vec3 lift(0.0f, 0.1f, 0.0f);
  auto line = [&](const glm::vec3 &a, const glm::vec3 &b, unsigned color, float thickness) {
    ImVec2 from, to;
    if (project(a, from) && project(b, to))
      drawList->AddLine(from, to, color, thickness);
  };

  navigation.forEachAgent([&](const NavigationSystem::AgentView &agent) {
    unsigned color = IM_COL32(150, 160, 180, 255); // idle
    switch (agent.state) {
    case AgentState::Moving:
      color = IM_COL32(255, 220, 60, 255);
      break;
    case AgentState::Arrived:
      color = IM_COL32(80, 230, 120, 255);
      break;
    case AgentState::Unreachable:
      color = IM_COL32(255, 90, 70, 255);
      break;
    case AgentState::Idle:
      break;
    }
    // The way: from the agent through its next corners to the target
    glm::vec3 previous = agent.position + lift;
    for (const glm::vec3 &corner : agent.corners) {
      line(previous, corner + lift, color, 2.0f);
      previous = corner + lift;
      ImVec2 screen;
      if (project(previous, screen))
        drawList->AddCircleFilled(screen, 3.0f, color);
    }
    if (agent.hasTarget && agent.state != AgentState::Idle) {
      line(previous, agent.target + lift, color, 1.0f);
      const glm::vec3 t = agent.target + lift;
      line(t - glm::vec3(0.2f, 0.0f, 0.0f), t + glm::vec3(0.2f, 0.0f, 0.0f), color, 2.0f);
      line(t - glm::vec3(0.0f, 0.0f, 0.2f), t + glm::vec3(0.0f, 0.0f, 0.2f), color, 2.0f);
    }
    // Its velocity, one second ahead
    if (glm::length(agent.velocity) > 0.05f)
      line(agent.position + lift, agent.position + lift + agent.velocity, IM_COL32(80, 200, 255, 255), 3.0f);
  });

  // The cones: the range along the field of view's edges and an arc between them, on the ground below the eye
  navigation.forEachSight([&](const NavigationSystem::SightView &sight) {
    const unsigned color = sight.seen ? IM_COL32(80, 230, 120, 200) : IM_COL32(255, 90, 70, 160);
    const float half = glm::radians(glm::clamp(sight.angle, 0.0f, 360.0f) * 0.5f);
    const float heading = std::atan2(-sight.forward.x, -sight.forward.z);
    auto edge = [&](float offset) {
      const float yaw = heading + offset;
      return sight.eye + glm::vec3(-std::sin(yaw), 0.0f, -std::cos(yaw)) * sight.range;
    };
    constexpr int kArcSteps = 16;
    glm::vec3 last = edge(-half);
    line(sight.eye, last, color, 1.5f);
    for (int i = 1; i <= kArcSteps; ++i) {
      const glm::vec3 next = edge(-half + 2.0f * half * static_cast<float>(i) / kArcSteps);
      line(last, next, color, 1.5f);
      last = next;
    }
    line(sight.eye, last, color, 1.5f);
  });
}

// Each Hitbox's capsule over the scene, and the volume its last sweep covered (Debug views > Show hitboxes)
void EditorUISystem::drawHitboxes(SystemManager &systemManager, ComponentManager &componentManager, Entity only) {
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Camera *camera = cameraSystem.viewCamera();
  if (!camera)
    return;
  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
  auto project = [&](const glm::vec3 &point, ImVec2 &screen) {
    const glm::vec4 clip = toClip * glm::vec4(point, 1.0f);
    if (clip.w <= 0.01f)
      return false;
    screen = fromClip(clip);
    return true;
  };
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  auto line = [&](const glm::vec3 &a, const glm::vec3 &b, unsigned color, float thickness) {
    ImVec2 from, to;
    if (project(a, from) && project(b, to))
      drawList->AddLine(from, to, color, thickness);
  };
  // A capsule as a wireframe that reads its shape from afar: rings along it (one per radius of length, the two ends
  // included), eight lines along it, and round caps of four half circles over each end with two rings of latitude. A
  // capsule as short as it is thick, a ball, shows as one.
  auto capsule = [&](const glm::vec3 &start, const glm::vec3 &tip, float radius, unsigned color, float thickness) {
    glm::vec3 axis = tip - start;
    const float length = glm::length(axis);
    axis = length > 1e-6f ? axis / length : glm::vec3(0.0f, 1.0f, 0.0f);
    const glm::vec3 helper = std::abs(axis.y) < 0.9f ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
    const glm::vec3 u = glm::normalize(glm::cross(axis, helper)), v = glm::cross(axis, u);
    constexpr int kSegments = 16;
    constexpr float kTau = 6.2831853f;
    const auto around = [&](float angle) { return u * std::cos(angle) + v * std::sin(angle); };
    const auto ring = [&](const glm::vec3 &center, float ringRadius) {
      glm::vec3 last = center + around(0.0f) * ringRadius;
      for (int i = 1; i <= kSegments; ++i) {
        const glm::vec3 next = center + around(kTau * static_cast<float>(i) / kSegments) * ringRadius;
        line(last, next, color, thickness);
        last = next;
      }
    };
    const int rings = std::clamp(static_cast<int>(length / std::max(radius, 1e-4f)), 0, 8) + 2;
    for (int i = 0; i < rings; ++i)
      ring(start + axis * (length * static_cast<float>(i) / static_cast<float>(rings - 1)), radius);
    for (int k = 0; k < 8; ++k) {
      const glm::vec3 side = around(kTau * static_cast<float>(k) / 8.0f) * radius;
      line(start + side, tip + side, color, thickness);
    }
    for (const auto &[end, outward] : {std::pair{start, -axis}, std::pair{tip, axis}}) {
      for (int k = 0; k < 4; ++k) { // half circles over the end, from one side to the opposite one
        const glm::vec3 side = around(kTau * static_cast<float>(k) / 8.0f);
        glm::vec3 last = end + side * radius;
        for (int i = 1; i <= kSegments / 2; ++i) {
          const float angle = kTau * 0.5f * static_cast<float>(i) / (static_cast<float>(kSegments) * 0.5f);
          const glm::vec3 next = end + (side * std::cos(angle) + outward * std::sin(angle)) * radius;
          line(last, next, color, thickness);
          last = next;
        }
      }
      for (const float latitude : {0.5235988f, 1.0471976f}) // 30 and 60 degrees up from the end's ring
        ring(end + outward * (std::sin(latitude) * radius), std::cos(latitude) * radius);
    }
  };

  componentManager.forEachComponent<Hitbox>([&](Entity entity, Hitbox &hitbox) {
    const Transform *transform = componentManager.tryGet<Transform>(entity);
    if (!transform || (only != -1 && entity != only))
      return;
    const glm::mat4 world = TransformSystem::calculateModelMatrix(*transform);
    const glm::vec3 start = glm::vec3(world * glm::vec4(hitbox.start, 1.0f));
    const glm::vec3 tip = glm::vec3(world * glm::vec4(hitbox.tip, 1.0f));
    const float scale = std::max(
        {glm::length(glm::vec3(world[0])), glm::length(glm::vec3(world[1])), glm::length(glm::vec3(world[2]))});
    const float radius = std::max(hitbox.radius * scale, 0.001f);
    const bool selected = isSelected(entity);
    if (hitbox.active) {
      // The blade's previous pose and where it is now, joined at both ends: what the sweep covered
      const unsigned fill = IM_COL32(255, 80, 60, 70), edge = IM_COL32(255, 90, 60, 255);
      ImVec2 quad[4];
      if (project(hitbox.sweptFromStart, quad[0]) && project(hitbox.sweptFromTip, quad[1]) &&
          project(hitbox.sweptToTip, quad[2]) && project(hitbox.sweptToStart, quad[3])) {
        drawList->AddConvexPolyFilled(quad, 4, fill);
        drawList->AddPolyline(quad, 4, edge, ImDrawFlags_Closed, 1.5f);
      }
      capsule(hitbox.sweptFromStart, hitbox.sweptFromTip, hitbox.sweptRadius, IM_COL32(255, 150, 60, 200), 1.0f);
      capsule(start, tip, radius, edge, 2.0f);
    } else {
      const bool lit = entity == selectedEntity && m_hitboxHovered;
      capsule(start, tip, radius,
              lit        ? IM_COL32(190, 250, 255, 255)
              : selected ? IM_COL32(90, 230, 255, 255)
                         : IM_COL32(60, 170, 210, 170),
              lit        ? 3.0f
              : selected ? 2.0f
                         : 1.0f);
    }
  });

  // Hurtboxes, in yellow: the capsules on the bones that weapons hit; one that is off, gray; the picked bone's, and the
  // one a click would pick, brighter
  auto &ragdolls = systemManager.getSystem<RagdollSystem>();
  std::vector<RagdollSystem::HurtCapsule> capsules;
  componentManager.forEachComponent<Hurtboxes>([&](Entity entity, Hurtboxes &) {
    if ((only != -1 && entity != only) || !ragdolls.hurtCapsules(entity, capsules, true))
      return;
    for (const RagdollSystem::HurtCapsule &hurt : capsules) {
      const bool picked = entity == selectedEntity && (hurt.bone == m_hurtboxBone || hurt.bone == m_hurtboxHovered);
      const unsigned color =
          hurt.enabled ? IM_COL32(255, 220, 60, picked ? 255 : 170) : IM_COL32(170, 170, 170, picked ? 220 : 90);
      capsule(hurt.a, hurt.b, hurt.radius, color, picked ? 2.5f : 1.0f);
    }
  });
}

// Three rings per zone at its radius (bright) and where its blend starts (dim). The position is the Transform's, as
// the audio system reads it.
void EditorUISystem::drawReverbZones(SystemManager &systemManager, ComponentManager &componentManager, Entity only) {
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Camera *camera = cameraSystem.viewCamera();
  if (!camera)
    return;
  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
  constexpr float kNearW = 0.05f;
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  auto drawSegment = [&](const glm::vec3 &a, const glm::vec3 &b, ImU32 color) {
    glm::vec4 ca = toClip * glm::vec4(a, 1.0f);
    glm::vec4 cb = toClip * glm::vec4(b, 1.0f);
    if (ca.w <= kNearW && cb.w <= kNearW)
      return;
    if (ca.w <= kNearW)
      ca = ca + (cb - ca) * ((kNearW - ca.w) / (cb.w - ca.w));
    else if (cb.w <= kNearW)
      cb = cb + (ca - cb) * ((kNearW - cb.w) / (ca.w - cb.w));
    drawList->AddLine(fromClip(ca), fromClip(cb), color, 1.5f);
  };
  auto drawSphere = [&](const glm::vec3 &center, float radius, ImU32 color) {
    constexpr int kSegments = 48;
    for (int axis = 0; axis < 3; ++axis) {
      glm::vec3 previous{};
      for (int i = 0; i <= kSegments; ++i) {
        const float angle = glm::two_pi<float>() * static_cast<float>(i) / kSegments;
        const float u = std::cos(angle) * radius, v = std::sin(angle) * radius;
        const glm::vec3 point = center + (axis == 0   ? glm::vec3(u, v, 0.0f)
                                          : axis == 1 ? glm::vec3(u, 0.0f, v)
                                                      : glm::vec3(0.0f, u, v));
        if (i > 0)
          drawSegment(previous, point, color);
        previous = point;
      }
    }
  };
  componentManager.forEachComponent<ReverbZone>([&](Entity entity, ReverbZone &zone) {
    if (only != -1 && entity != only)
      return;
    const Transform *transform = componentManager.tryGet<Transform>(entity);
    if (!transform || !(zone.radius > 0.0f))
      return;
    drawSphere(transform->position, zone.radius, IM_COL32(120, 170, 255, 200));
    const float inner = zone.radius - std::max(zone.blendDistance, 0.0f);
    if (inner > 0.0f)
      drawSphere(transform->position, inner, IM_COL32(120, 170, 255, 90));
  });
}

// Listener-to-voice rays and wall hit dots for spatial sounds within range (Debug views > Show audio occlusion)
void EditorUISystem::drawAudioOcclusion(SystemManager &systemManager) {
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Camera *camera = cameraSystem.viewCamera();
  if (!camera)
    return;
  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
  constexpr float kNearW = 0.05f;
  auto project = [&](const glm::vec3 &point, ImVec2 &screen) {
    const glm::vec4 clip = toClip * glm::vec4(point, 1.0f);
    if (clip.w <= kNearW)
      return false;
    screen = fromClip(clip);
    return true;
  };
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  auto drawSegment = [&](const glm::vec3 &a, const glm::vec3 &b, ImU32 color, float thickness) {
    glm::vec4 ca = toClip * glm::vec4(a, 1.0f);
    glm::vec4 cb = toClip * glm::vec4(b, 1.0f);
    if (ca.w <= kNearW && cb.w <= kNearW)
      return;
    if (ca.w <= kNearW) {
      const float t = (kNearW - ca.w) / (cb.w - ca.w);
      ca = ca + (cb - ca) * t;
    } else if (cb.w <= kNearW) {
      const float t = (kNearW - cb.w) / (ca.w - cb.w);
      cb = cb + (ca - cb) * t;
    }
    drawList->AddLine(fromClip(ca), fromClip(cb), color, thickness);
  };
  auto occlusionColor = [](float occlusion) -> ImU32 {
    if (occlusion <= 0.01f)
      return IM_COL32(70, 225, 90, 220);
    const float t = std::clamp(occlusion / 0.9f, 0.0f, 1.0f);
    int r = 0, g = 0, b = 0;
    if (t < 0.5f) {
      const float u = t * 2.0f;
      r = static_cast<int>(70 + (245 - 70) * u);
      g = static_cast<int>(225 + (215 - 225) * u);
      b = static_cast<int>(90 + (50 - 90) * u);
    } else {
      const float u = (t - 0.5f) * 2.0f;
      r = static_cast<int>(245 + (240 - 245) * u);
      g = static_cast<int>(215 + (60 - 215) * u);
      b = 50;
    }
    return IM_COL32(r, g, b, 220);
  };

  const auto &audioSystem = systemManager.getSystem<AudioSystem>();
  for (const AudioOcclusionDebugRay &ray : audioSystem.occlusionDebugRays()) {
    const ImU32 color = occlusionColor(ray.occlusion);
    drawSegment(ray.listener, ray.source, color, 2.0f);
    ImVec2 sourceScreen;
    if (project(ray.source, sourceScreen))
      drawList->AddCircleFilled(sourceScreen, 3.5f, color);
    for (const glm::vec3 &hit : ray.hits) {
      ImVec2 hitScreen;
      if (project(hit, hitScreen))
        drawList->AddCircleFilled(hitScreen, 5.0f, IM_COL32(255, 80, 60, 255));
    }
  }
}

// Each SpringBones component's simulated bone segments and colliders (Debug views > Show spring bones)
void EditorUISystem::drawSpringBones(SystemManager &systemManager, ComponentManager &componentManager) {
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Camera *camera = cameraSystem.viewCamera();
  if (!camera)
    return;
  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
  auto project = [&](const glm::vec3 &point, ImVec2 &screen) {
    const glm::vec4 clip = toClip * glm::vec4(point, 1.0f);
    if (clip.w <= 0.01f)
      return false;
    screen = fromClip(clip);
    return true;
  };
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  auto line = [&](const glm::vec3 &a, const glm::vec3 &b, unsigned color, float thickness) {
    ImVec2 from, to;
    if (project(a, from) && project(b, to))
      drawList->AddLine(from, to, color, thickness);
  };
  auto capsule = [&](const glm::vec3 &start, const glm::vec3 &tip, float radius, unsigned color, float thickness) {
    if (radius <= 1e-4f)
      return;
    glm::vec3 axis = tip - start;
    const float length = glm::length(axis);
    axis = length > 1e-6f ? axis / length : glm::vec3(0.0f, 1.0f, 0.0f);
    const glm::vec3 helper = std::abs(axis.y) < 0.9f ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
    const glm::vec3 u = glm::normalize(glm::cross(axis, helper)), v = glm::cross(axis, u);
    constexpr int kSegments = 16;
    constexpr float kTau = 6.2831853f;
    const auto around = [&](float angle) { return u * std::cos(angle) + v * std::sin(angle); };
    const auto ring = [&](const glm::vec3 &center, float ringRadius) {
      glm::vec3 last = center + around(0.0f) * ringRadius;
      for (int i = 1; i <= kSegments; ++i) {
        const glm::vec3 next = center + around(kTau * static_cast<float>(i) / kSegments) * ringRadius;
        line(last, next, color, thickness);
        last = next;
      }
    };
    const int rings = std::clamp(static_cast<int>(length / std::max(radius, 1e-4f)), 0, 8) + 2;
    for (int i = 0; i < rings; ++i)
      ring(start + axis * (length * static_cast<float>(i) / static_cast<float>(rings - 1)), radius);
    for (int k = 0; k < 8; ++k) {
      const glm::vec3 side = around(kTau * static_cast<float>(k) / 8.0f) * radius;
      line(start + side, tip + side, color, thickness);
    }
    for (const auto &[end, outward] : {std::pair{start, -axis}, std::pair{tip, axis}}) {
      for (int k = 0; k < 4; ++k) {
        const glm::vec3 side = around(kTau * static_cast<float>(k) / 8.0f);
        glm::vec3 last = end + side * radius;
        for (int i = 1; i <= kSegments / 2; ++i) {
          const float angle = kTau * 0.5f * static_cast<float>(i) / (static_cast<float>(kSegments) * 0.5f);
          const glm::vec3 next = end + (side * std::cos(angle) + outward * std::sin(angle)) * radius;
          line(last, next, color, thickness);
          last = next;
        }
      }
    }
  };

  auto &animationSystem = systemManager.getSystem<AnimationSystem>();
  std::vector<AnimationSystem::SpringDebugSegment> segments;
  std::vector<AnimationSystem::SpringDebugCollider> colliders;
  componentManager.forEachComponent<SpringBones>([&](Entity entity, SpringBones &) {
    animationSystem.springBoneDebug(entity, segments, colliders);
    const bool selected = isSelected(entity);
    const unsigned boneColor = selected ? IM_COL32(255, 90, 230, 255) : IM_COL32(220, 70, 200, 190);
    const unsigned colColor = selected ? IM_COL32(190, 130, 255, 220) : IM_COL32(160, 100, 230, 150);
    for (const AnimationSystem::SpringDebugSegment &seg : segments) {
      line(seg.head, seg.tail, boneColor, selected ? 2.5f : 1.5f);
      ImVec2 tipScreen;
      if (project(seg.tail, tipScreen))
        drawList->AddCircleFilled(tipScreen, selected ? 3.5f : 2.5f, boneColor);
    }
    for (const AnimationSystem::SpringDebugCollider &col : colliders)
      capsule(col.a, col.b, col.radius, colColor, selected ? 1.5f : 1.0f);
  });
}

// The occlusion buffer in the Game view's bottom left corner (Debug views > Show occlusion buffer)
void EditorUISystem::drawOcclusionBuffer(SystemManager &systemManager) {
  const RenderSystem &renderSystem = systemManager.getSystem<RenderSystem>();
  const gpu::Texture texture = renderSystem.occlusionDebugTexture();
  const glm::ivec2 size = renderSystem.occlusionDebugSize();
  if (!texture || size.x <= 0 || size.y <= 0 || !renderSystem.occlusionStats().active)
    return;
  constexpr float kMargin = 10.0f;
  const float width = std::min(m_viewRect.z * 0.4f, static_cast<float>(size.x) * 2.0f);
  const float height = width * static_cast<float>(size.y) / static_cast<float>(size.x);
  const ImVec2 low(m_viewRect.x + kMargin, m_viewRect.y + m_viewRect.w - kMargin - height);
  const ImVec2 high(low.x + width, low.y + height);
  ImDrawList *draw = ImGui::GetForegroundDrawList();
  draw->AddImage(texture.id, low, high);
  draw->AddRect(low, high, IM_COL32(255, 255, 255, 200));
  const RenderSystem::OcclusionStats &stats = renderSystem.occlusionStats();
  char label[96];
  std::snprintf(label, sizeof(label), "occlusion buffer %dx%d: %d occluders, %d hidden", size.x, size.y,
                stats.occluders, stats.culled);
  draw->AddText(ImVec2(low.x + 4.0f, low.y + 2.0f), IM_COL32(255, 255, 0, 255), label);
}

void EditorUISystem::drawStreaming(Engine &engine, SystemManager &systemManager) {
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Camera *camera = cameraSystem.viewCamera();
  if (!engine.streaming().isActive() || !camera)
    return;
  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  for (const StreamingArea &area : engine.streaming().areas()) {
    unsigned color = IM_COL32(150, 160, 180, 200);
    switch (area.state) {
    case StreamingState::Loading:
      color = IM_COL32(255, 220, 60, 255);
      break;
    case StreamingState::Loaded:
      color = IM_COL32(80, 230, 120, 255);
      break;
    case StreamingState::Unloading:
      color = IM_COL32(255, 150, 50, 255);
      break;
    case StreamingState::Unloaded:
      break;
    }
    glm::vec4 corners[8];
    for (int i = 0; i < 8; ++i)
      corners[i] = toClip * glm::vec4(i & 1 ? area.max.x : area.min.x, i & 2 ? area.max.y : area.min.y,
                                      i & 4 ? area.max.z : area.min.z, 1.0f);
    for (int a = 0; a < 8; ++a)
      for (int bit = 1; bit < 8; bit <<= 1) {
        const int b = a | bit;
        if (b == a || corners[a].w <= 0.01f || corners[b].w <= 0.01f) // skip edges behind the camera
          continue;
        drawList->AddLine(fromClip(corners[a]), fromClip(corners[b]), color, 2.0f);
      }
    // The scene's name and state at the box's middle, when that is in front of the camera
    const glm::vec4 middle = toClip * glm::vec4((area.min + area.max) * 0.5f, 1.0f);
    if (middle.w > 0.01f) {
      const std::string label =
          std::filesystem::path(area.scene).stem().string() + " (" + streamingStateName(area.state) + ")";
      drawList->AddText(fromClip(middle), color, label.c_str());
    }
  }
}
