// The Properties panel's fields for light, sky, trails and sound.

#include "systems/editor/componentSections.h"
#include "systems/editorUISystem.h"

#include "components/audioSource.h"
#include "components/hitbox.h"
#include "components/light.h"
#include "components/reverbZone.h"
#include "components/skybox.h"
#include "components/trail.h"
#include "foundation/core/config.h"
#include "foundation/core/engine.h"
#include "systems/audioSystem.h"
#include "systems/editor/editorShared.h"
#include "systems/lightSystem.h"
#include "systems/sceneSky.h"

#include <algorithm>
#include <cstring>
#include <glm/glm.hpp>
#include <imgui/imgui.h>

using namespace EditorShared;

void EditorUISystem::drawLight(Engine &engine, Entity entity, Light &light) {
  auto &componentManager = engine.getComponentManager();
  const char *types[] = {"Directional", "Point", "Spot"};
  int type = static_cast<int>(light.type);
  if (ImGui::Combo("Type##light", &type, types, IM_ARRAYSIZE(types))) {
    if (light.type != LightType::Directional && type == static_cast<int>(LightType::Directional))
      light.castShadows = true; // a light made a sun casts the sun shadow, as a new sun does
    light.type = static_cast<LightType>(type);
  }
  const char *modes[] = {"Realtime", "Mixed", "Baked"};
  const bool differ = std::any_of(m_selection.begin(), m_selection.end(), [&](Entity other) {
    const Light *otherLight = componentManager.tryGet<Light>(other);
    return otherLight && otherLight->mode != light.mode;
  });
  // Not a Combo, which says nothing when the one shown is picked again for the others to follow
  const bool modesOpen = ImGui::BeginCombo("Mode##light", differ ? "(several)" : modes[static_cast<int>(light.mode)]);
  const bool modeHovered = ImGui::IsItemHovered();
  if (modesOpen) {
    for (int i = 0; i < IM_ARRAYSIZE(modes); ++i)
      if (ImGui::Selectable(modes[i], !differ && static_cast<int>(light.mode) == i))
        setSelectedLightModes(componentManager, static_cast<LightMode>(i));
    ImGui::EndCombo();
  }
  if (modeHovered)
    ImGui::SetTooltip("Realtime: nothing is baked.\nMixed: direct light and shadows stay real time; the light it "
                      "bounces off static\nmodels is baked into the lightmap and the light probe volumes.\n"
                      "Baked: all of it is baked, so it costs nothing as the game runs, but nothing\nthat moves "
                      "casts a shadow from it. The scene needs a Lightmap.\n\nThen Lighting > Bake Lighting.\n"
                      "With several lights selected, it changes them all.");
  ImGui::DragFloat3("Local offset##lp", &light.position.x, 0.1f);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Where the light is, relative to the entity (turned by its rotation)");
  ImGui::DragFloat3("Local direction##ld", &light.direction.x, 0.01f);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Where the light shines, relative to the entity: rotate the entity (or its parent) to aim it. "
                      "Default (0, -1, 0): straight down.");
  ImGui::ColorEdit3("Color##lc", &light.color.x);
  ImGui::DragFloat("Intensity", &light.intensity, 0.1f, 0.0f, 50.0f);
  int flicker = static_cast<int>(light.flicker);
  if (ImGui::Combo("Flicker##light", &flicker, "None\0Torch\0Pulse\0Faulty\0Script\0"))
    for (Entity each : m_selection)
      if (Light *other = componentManager.tryGet<Light>(each))
        other->flicker = static_cast<LightFlicker>(flicker);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("How its brightness changes by itself.\nTorch: trembles like a flame.\nPulse: up and down.\n"
                      "Faulty: fits of going off and on, like a bad lamp.\nScript: only when a script changes "
                      "light.dimmer.\n\nOn a Mixed or Baked light, bake again after changing from or to None:\n"
                      "the light it bounces then follows.");
  if (light.flicker != LightFlicker::None && light.flicker != LightFlicker::Script) {
    ImGui::DragFloat("Flicker speed", &light.flickerSpeed, 0.01f, 0.0f, 20.0f, "%.2f");
    ImGui::DragFloat("Flicker amount", &light.flickerAmount, 0.01f, 0.0f, 1.0f, "%.2f");
  }
  ImGui::DragFloat("Dimmer", &light.dimmer, 0.01f, 0.0f, 10.0f, "%.2f");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Times the intensity: 0 is off. What scripts change to put a light out (light.dimmer).");

  if (light.type == LightType::Spot) {
    ImGui::DragFloat("Cutoff", &light.cutOff, 0.01f, 0.0f, glm::min(light.outerCutOff - 0.01f, 0.98f));
    ImGui::DragFloat("Outer Cutoff", &light.outerCutOff, 0.01f, light.cutOff + 0.01f, 0.98f);
  }
  if (light.type == LightType::Directional) {
    ImGui::Checkbox("Cast shadows##light", &light.castShadows);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("The sun shadow. One sun casts it: the active scene's first with this on (then the Game "
                        "layer's).\nWith none on, there is no sun shadow. The others light without it (a baked "
                        "shadow still shows).");
    const Entity shadowed =
        engine.getSystemManager().getSystem<LightSystem>().shadowSun(componentManager, &engine.getEntityManager());
    if (light.castShadows && shadowed != -1 && shadowed != entity) {
      ImGui::SameLine();
      ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1.0f), "(one sun at a time: \"%s\" casts it)",
                         displayName(componentManager, shadowed).c_str());
    }
  }
  if (light.type == LightType::Point || light.type == LightType::Spot) {
    ImGui::Checkbox("Cast shadows##light", &light.castShadows);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Cube shadow map; up to %d lights at once", EngineConfig::MAX_POINT_SHADOWS);
    if (light.castShadows)
      ImGui::DragFloat("Shadow range", &light.shadowRange, 0.5f, 1.0f, 500.0f);
    ImGui::DragFloat("Range", &light.range, 0.1f, 0.0f, 500.0f);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("How far the light reaches (world units). It falls off like the inverse square of the "
                        "distance and is exactly 0 at the range.");
  }
}

void ComponentSections::draw(Skybox &sky, Engine &engine, Entity entity, SDL_Window *window) {
  // A scene has one sky: a second one in the active scene does nothing (sceneSky.h)
  if (engine.getEntityManager().sceneOf(entity) == engine.getEntityManager().activeScene()) {
    const Entity used = findSceneSkyEntity(engine.getComponentManager(), &engine.getEntityManager(), true);
    if (used != -1 && used != entity)
      ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1.0f),
                         "Ignored: \"%s\" is this scene's sky.\nA scene has one Skybox; remove this one.",
                         displayName(engine.getComponentManager(), used).c_str());
  }
  // Applied on Enter or Load, like the audio path
  static char skyPath[256] = "";
  static Entity skyPathEntity = -1;
  if (skyPathEntity != entity) {
    skyPathEntity = entity;
    std::strncpy(skyPath, sky.path.c_str(), sizeof(skyPath) - 1);
    skyPath[sizeof(skyPath) - 1] = '\0';
  }
  ImGui::SetNextItemWidth(140.0f);
  bool apply = ImGui::InputText("##skyPath", skyPath, sizeof(skyPath), ImGuiInputTextFlags_EnterReturnsTrue);
  EditorUISystem::pickFileButton("pick_sky", skyPath, sizeof(skyPath), window);
  ImGui::SameLine();
  if (ImGui::Button("Load##sky") || apply)
    sky.path = skyPath;
  ImGui::DragFloat("Intensity##sky", &sky.intensity, 0.02f, 0.0f, 20.0f, "%.2f");
  ImGui::SliderFloat("Rotation##sky", &sky.rotation, -180.0f, 180.0f, "%.0f deg");
  ImGui::ColorEdit3("Sky color##sky", &sky.color.x); // the background; the panorama draws over it

  ImGui::Separator();
  ImGui::Checkbox("Fog##sky", &sky.fog.enabled);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Lit things blend toward the fog color with distance from the camera");
  if (sky.fog.enabled) {
    int mode = static_cast<int>(sky.fog.mode);
    ImGui::Combo("Mode##fog", &mode, "Linear\0Exponential\0");
    sky.fog.mode = static_cast<FogMode>(mode);
    ImGui::Checkbox("Match sky color##fog", &sky.fog.matchSky);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Distant things fade into the sky color; a panorama is not matched, pick its color");
    if (!sky.fog.matchSky)
      ImGui::ColorEdit3("Fog color##fog", &sky.fog.color.x);
    if (sky.fog.mode == FogMode::Linear) {
      ImGui::DragFloat("Start##fog", &sky.fog.start, 0.5f, 0.0f, 10000.0f, "%.1f");
      ImGui::DragFloat("Finish##fog", &sky.fog.finish, 0.5f, 0.0f, 10000.0f, "%.1f");
    } else {
      ImGui::DragFloat("Density##fog", &sky.fog.density, 0.0005f, 0.0f, 1.0f, "%.4f");
    }
  }
  EditorUISystem::drawVolumetricFog(sky.volumetricFog);
  ImGui::Text("Ambient occlusion");
  ImGui::DragFloat("Radius##ssao", &sky.ssaoRadius, 0.01f, SsaoSettings::kMinRadius, SsaoSettings::kMaxRadius,
                   "%.2f");
  ImGui::DragFloat("Intensity##ssao", &sky.ssaoIntensity, 0.01f, 0.0f, SsaoSettings::kMaxIntensity, "%.2f");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("How far geometry shades a point (world units) and how dark; saved with the scene. "
                      "Whether it is on is the player's setting.");
  ImGui::DragFloat("Sky lighting##environment", &sky.environmentIntensity, 0.01f, 0.0f, 10.0f, "%.2f");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("How strongly the sky lights things: diffuse light and reflections from the panorama "
                      "(evenly from the sky color without one); 0 turns it off");
  ImGui::Text("Ambient light");
  ImGui::ColorEdit3("Color##ambient", &sky.ambientColor.x);
  ImGui::DragFloat("Intensity##ambient", &sky.ambientIntensity, 0.01f, 0.0f, 5.0f, "%.2f");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Light added to everything, from nowhere (color times intensity); 0 adds nothing");
}

void ComponentSections::draw(Trail &trail, const Hitbox *hitbox) {
  ImGui::Checkbox("Active##trail", &trail.active);
  ImGui::SameLine();
  ImGui::Checkbox("Additive##trail", &trail.additive);
  ImGui::DragFloat3("Start##trail", &trail.start.x, 0.005f);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("One end of the edge that leaves the ribbon, in this entity's own space");
  ImGui::DragFloat3("Tip##trail", &trail.tip.x, 0.005f);
  if (hitbox)
    if (ImGui::Button("From the hitbox##trail")) {
      trail.start = hitbox->start;
      trail.tip = hitbox->tip;
    }
  ImGui::DragFloat("Lifetime##trail", &trail.lifetime, 0.01f, 0.01f, 10.0f, "%.2f s");
  ImGui::ColorEdit4("At the edge##trail", &trail.startColor.x);
  ImGui::ColorEdit4("At the end##trail", &trail.endColor.x);
  ImGui::TextDisabled("Seen while the game runs");
}

void ComponentSections::draw(AudioSource &src, Engine &engine, Entity entity, SDL_Window *window) {
  // Static: the file dialog fills it after this frame. Applied on Enter or Load, not on every keystroke.
  static char audioPath[256] = "";
  static Entity audioPathEntity = -1;
  if (audioPathEntity != entity) {
    audioPathEntity = entity;
    std::strncpy(audioPath, src.path.c_str(), sizeof(audioPath) - 1);
    audioPath[sizeof(audioPath) - 1] = '\0';
  }
  ImGui::SetNextItemWidth(140.0f);
  bool apply = ImGui::InputText("##audioPath", audioPath, sizeof(audioPath),
                                ImGuiInputTextFlags_EnterReturnsTrue);
  EditorUISystem::pickFileButton("pick_audio", audioPath, sizeof(audioPath), window);
  ImGui::SameLine();
  if ((ImGui::Button("Load##audio") || apply) && src.path != audioPath) {
    src.path = audioPath;
    src.playing = true;
  }
  ImGui::Checkbox("Playing##audio", &src.playing);
  ImGui::SameLine();
  ImGui::Checkbox("Loop##audio", &src.loop);
  ImGui::SameLine();
  ImGui::Checkbox("Spatial##audio", &src.spatial);
  ImGui::Checkbox("Occlusion##audio", &src.occlusion);
  if (!engine.isFrozen() && src.spatial) {
    const auto &audioSystem = engine.getSystemManager().getSystem<AudioSystem>();
    const float occ = audioSystem.entityOcclusion(entity);
    const float cutoff = audioSystem.entityCutoff(entity);
    ImGui::SameLine();
    ImGui::TextDisabled("Current: %.2f (%.0f Hz)", occ, cutoff);
  }
  ImGui::SliderFloat("Volume##audio", &src.volume, 0.0f, 2.0f, "%.2f");
  ImGui::SliderFloat("Pitch##audio", &src.pitch, 0.1f, 3.0f, "%.2f");
  if (src.spatial) {
    ImGui::DragFloat("Min distance##audio", &src.minDistance, 0.1f, 0.01f, src.maxDistance);
    ImGui::DragFloat("Max distance##audio", &src.maxDistance, 0.5f, src.minDistance, 1000.0f);
    ImGui::DragFloat("Rolloff##audio", &src.rolloff, 0.05f, 0.0f, 10.0f);
  }
}

void ComponentSections::draw(ReverbZone &zone, Engine &engine) {
  static const char *const kPresets[] = {"small", "room", "bathroom", "hall", "cave"};
  ImGui::SetNextItemWidth(140.0f);
  if (ImGui::BeginCombo("Preset##reverb", "Apply...")) {
    for (const char *preset : kPresets)
      if (ImGui::Selectable(preset))
        zone.applyPreset(preset);
    ImGui::EndCombo();
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Sets the room size, damping, wet and width; radius and priority stay");
  ImGui::DragFloat("Radius##reverb", &zone.radius, 0.1f, 0.0f, 1000.0f, "%.1f m");
  ImGui::DragFloat("Blend##reverb", &zone.blendDistance, 0.1f, 0.0f, 1000.0f, "%.1f m");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("The reverb fades in over this distance inside the edge");
  ImGui::DragInt("Priority##reverb", &zone.priority, 0.1f);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Where zones overlap, the higher priority is laid over the lower (a room inside a cave)");
  ImGui::SliderFloat("Room size##reverb", &zone.roomSize, 0.0f, 1.0f, "%.2f");
  ImGui::SliderFloat("Damping##reverb", &zone.damping, 0.0f, 1.0f, "%.2f");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("How fast the high frequencies die out: soft rooms high, stone and tile low");
  ImGui::SliderFloat("Wet##reverb", &zone.wet, 0.0f, 1.0f, "%.2f");
  ImGui::SliderFloat("Width##reverb", &zone.width, 0.0f, 1.0f, "%.2f");
  if (!engine.isFrozen()) {
    const AudioSystem::Reverb now = engine.audioReverb();
    ImGui::TextDisabled("Heard now: wet %.2f, room %.2f", now.wet, now.roomSize);
  }
  ImGui::TextDisabled("Sound effects only; music stays dry");
}
