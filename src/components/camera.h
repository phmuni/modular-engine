#pragma once
// Camera component data for view and projection.

#include <cmath>
#include <glm/glm.hpp>

struct Camera {
  glm::vec3 position{0.0f, 0.0f, 0.0f};
  glm::vec3 front{0.0f, 0.0f, -1.0f};
  glm::vec3 up{0.0f, 1.0f, 0.0f};
  glm::vec3 worldUp{0.0f, 1.0f, 0.0f};

  bool isRelative = false;

  float yaw = 0.0f;
  float pitch = 0.0f;
  float moveSpeed = 3.0f;
  float mouseSensitivity = 1.0f;
  float smoothFactor = 9.0f;
  float fov = 90.0f;
  float viewDistance = 100.0f; // how far it sees, in world units
  // How far the sun's shadows go. They are drawn with the same detail in all, so farther is less sharp up close.
  float shadowDistance = 80.0f;
  float aspectRatio = 16.0f / 9.0f;

  Camera() = default;

  // After changing yaw or pitch by hand: points front along them (yaw 0 looks down -Z, positive pitch looks up)
  void updateFront() {
    float pitchRad = glm::radians(pitch);
    float yawRad = glm::radians(yaw);
    front = glm::normalize(glm::vec3(cos(pitchRad) * sin(yawRad), sin(pitchRad), -cos(pitchRad) * cos(yawRad)));
  }

  // Places the camera at `from`, facing `target` (yaw and pitch follow, so the free camera continues from there). `up`
  // is what the top of the screen points at, for a camera that rolls (banking, a ship upside down); it is kept as given,
  // so it can sit off the view direction (along it, the view falls back to viewUp's). The overload without it is the
  // world's up.
  void lookAt(const glm::vec3 &from, const glm::vec3 &target) { lookAt(from, target, worldUp); }
  void lookAt(const glm::vec3 &from, const glm::vec3 &target, const glm::vec3 &upDirection) {
    position = from;
    // A target on the camera (or a NaN) gives no direction: the camera keeps facing where it did
    const glm::vec3 offset = target - from;
    const float distance = glm::length(offset);
    if (std::isfinite(distance) && distance > 1e-6f) {
      const glm::vec3 direction = offset / distance;
      yaw = glm::degrees(std::atan2(direction.x, -direction.z));
      pitch = glm::degrees(std::asin(glm::clamp(direction.y, -1.0f, 1.0f)));
      updateFront();
    }
    const float upLength = glm::length(upDirection);
    if (std::isfinite(upLength) && upLength > 1e-6f)
      up = upDirection;
  }

  // The up the view is built with: `up`, unless it is (nearly) along the view direction, which has no roll to give;
  // then the world's up, and looking straight up or down the up a camera turned from there would have
  glm::vec3 viewUp() const {
    auto across = [this](const glm::vec3 &candidate) {
      const glm::vec3 side = glm::cross(front, candidate);
      return glm::dot(side, side) > 1e-8f * glm::dot(candidate, candidate);
    };
    if (across(up))
      return up;
    if (across(worldUp))
      return worldUp;
    const float yawRad = glm::radians(yaw);
    return glm::vec3(std::sin(yawRad), 0.0f, -std::cos(yawRad)) * (front.y > 0.0f ? -1.0f : 1.0f);
  }
};
