// The Hurtboxes component (components/hurtboxes.h): a bone turned off, a capsule set by hand, skeletons that are not
// humanoids, scenes and prefab instances from when it was a switch of the Ragdoll component, and its section in the
// editor. How the capsules fit the knight, and that weapons hit them, is hitbox_hurtboxes_*; the Lua side is
// tests/lua/hurtboxes.lua.

#include "components/hitbox.h"
#include "components/hurtboxes.h"
#include "components/model.h"
#include "components/ragdoll.h"
#include "describe.h"
#include "editor/editorUISystem.h"
#include "editor/offsetHandles.h"
#include "editorWidgets.h"
#include "engine/engine.h"
#include "engine/engineEditing.h"
#include "rendering/resources/skeletonPose.h"
#include "rendering/resources/skeletonRoles.h"
#include "systems/app/stateSystem.h"
#include "systems/physics/hurtboxShapes.h"
#include "systems/physics/ragdollSystem.h"
#include "systems/render/resourceSystem.h"
#include "testing.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <glm/gtc/matrix_transform.hpp>
#include <limits>
#include <nlohmann/json.hpp>
#include <optional>

namespace {
using Capsules = std::vector<RagdollSystem::HurtCapsule>;

RagdollSystem &ragdolls(Engine &engine) { return engine.getSystemManager().getSystem<RagdollSystem>(); }

const RagdollSystem::HurtCapsule *capsuleOf(const Capsules &capsules, const std::string &bone) {
  for (const RagdollSystem::HurtCapsule &capsule : capsules)
    if (capsule.bone == bone)
      return &capsule;
  return nullptr;
}

GameEntity knightAt(Engine &engine, const std::string &name, float x) {
  GameEntity body = engine.create(name, Desc().at(x, 0.95f, 0).character());
  GameEntity model = engine.create(name + " Model", Desc("models/knight/knight.glb").at(x, 0.05f, 0).size(0.8f));
  model.setParent(body);
  model.setAnimator("../tests/fixtures/animators/footik_none.json");
  return body;
}

// A needle that touches only what is at its place
GameEntity needleOf(Engine &engine) {
  HitboxOptions point;
  point.start = glm::vec3(0.0f);
  point.tip = glm::vec3(0.01f, 0.0f, 0.0f);
  point.radius = 0.01f;
  return engine.create("Needle", Desc().at(-20, 0, 0).hitbox(point));
}

std::vector<SweepHit> strike(GameEntity needle, const glm::vec3 &at) {
  needle.sweep(false);
  needle.setPosition(at);
  std::vector<SweepHit> hits = needle.sweep(true);
  needle.sweep(false);
  return hits;
}

void write(const std::string &path, const nlohmann::json &content) { std::ofstream(path) << content.dump(1); }

nlohmann::json sceneOf(nlohmann::json entities) {
  return {{"format", "keep-scene"}, {"version", 4}, {"entities", std::move(entities)}};
}
} // namespace

// A bone that is off is not hit, says so and comes back; without the component or the bone nothing changes
TEST_CASE(hurtbox_of_one_bone_is_turned_off) {
  GameEntity body = knightAt(engine, "Knight", 0.0f);
  GameEntity needle = needleOf(engine);
  steps.step(10, [&engine, body, needle]() mutable {
    CHECK(!body.setHurtboxEnabled("head", false)); // no hurtboxes yet
    CHECK(!body.isHurtboxEnabled("head"));
    CHECK(!body.has("Hurtboxes"));
    body.setHurtboxes();
    CHECK(body.has("Hurtboxes"));
    CHECK(body.isHurtboxEnabled("head"));
    CHECK(!body.setHurtboxEnabled("third arm", false));
    CHECK(engine.get<Hurtboxes>(body.id()).bones.empty());

    Capsules capsules;
    CHECK(ragdolls(engine).hurtCapsules(body.id(), capsules));
    const size_t all = capsules.size();
    CHECK_EQ(all, body.hurtboxBones().size());
    const RagdollSystem::HurtCapsule *head = capsuleOf(capsules, "head");
    CHECK(head != nullptr);
    if (!head)
      return;
    // The top of the head, which no other bone reaches
    const glm::vec3 crown = (head->a.y > head->b.y ? head->a : head->b) + glm::vec3(0, head->radius * 0.8f, 0);
    std::vector<SweepHit> hits = strike(needle, crown);
    CHECK_EQ(hits.size(), size_t(1));
    if (!hits.empty())
      CHECK_EQ(hits[0].bone, std::string("head"));

    // From the model as well as from the character: the component is the character's
    CHECK(engine.find("Knight Model").setHurtboxEnabled("head", false));
    CHECK(!body.isHurtboxEnabled("head"));
    CHECK(strike(needle, crown).empty());
    CHECK(ragdolls(engine).hurtCapsules(body.id(), capsules));
    CHECK_EQ(capsules.size(), all - 1);
    CHECK(ragdolls(engine).hurtCapsules(body.id(), capsules, true)); // the editor draws it still
    CHECK_EQ(capsules.size(), all);
    CHECK(capsuleOf(capsules, "head") && !capsuleOf(capsules, "head")->enabled);

    CHECK(body.setHurtboxEnabled("head", true));
    CHECK_EQ(strike(needle, crown).size(), size_t(1));

    // Every bone off: nothing of it is hit, not its character capsule either
    for (const std::string &bone : body.hurtboxBones())
      body.setHurtboxEnabled(bone, false);
    CHECK(strike(needle, crown).empty());
    CHECK(strike(needle, body.position()).empty());
    body.removeHurtboxes(); // the character capsule again, which has no bone
    hits = strike(needle, body.position());
    CHECK_EQ(hits.size(), size_t(1));
    if (!hits.empty())
      CHECK(hits[0].bone.empty());
  });
}

// A capsule set by hand stands in for the fitted one, in the bone's space; the scale of all thickens both kinds
TEST_CASE(hurtbox_set_by_hand_and_scaled) {
  GameEntity body = knightAt(engine, "Knight", 0.0f);
  steps.step(10, [&engine, body]() mutable {
    body.setHurtboxes();
    Capsules fitted, now;
    CHECK(ragdolls(engine).hurtCapsules(body.id(), fitted));
    Hurtboxes settings;
    settings.scale = 1.5f;
    HurtboxBone &head = settings.edit("head");
    head.custom = true;
    head.start = glm::vec3(0.0f, 0.1f, 0.0f);
    head.tip = glm::vec3(0.0f, 0.5f, 0.0f);
    head.radius = 0.2f;
    body.setHurtboxes(settings);
    CHECK(ragdolls(engine).hurtCapsules(body.id(), now));
    CHECK_EQ(now.size(), fitted.size());
    for (size_t i = 0; i < now.size() && i < fitted.size(); ++i)
      CHECK_NEAR(now[i].radius, (now[i].bone == "head" ? 0.2f * 0.8f : fitted[i].radius) * 1.5f, 1e-4f);
    const std::optional<glm::mat4> frame = ragdolls(engine).hurtboxFrame(body.id(), "head");
    const RagdollSystem::HurtCapsule *capsule = capsuleOf(now, "head");
    CHECK(frame && capsule);
    if (frame && capsule) {
      CHECK_NEAR(capsule->a, glm::vec3(*frame * glm::vec4(head.start, 1.0f)), 1e-4f);
      CHECK_NEAR(glm::length(capsule->b - capsule->a), 0.4f * 0.8f, 1e-4f); // the model's scale
    }
    CHECK(!ragdolls(engine).hurtboxFrame(body.id(), "third arm"));

    // Numbers a scene or a script should not hold: the fitted capsule, and a scale of 1
    engine.get<Hurtboxes>(body.id()).edit("head").start.x = std::numeric_limits<float>::quiet_NaN();
    engine.get<Hurtboxes>(body.id()).scale = std::numeric_limits<float>::infinity();
    CHECK(ragdolls(engine).hurtCapsules(body.id(), now));
    for (size_t i = 0; i < now.size() && i < fitted.size(); ++i) {
      CHECK_NEAR(now[i].radius, fitted[i].radius, 1e-5f);
      CHECK_NEAR(now[i].a, fitted[i].a, 1e-5f);
    }
    for (const float bad : {-2.0f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
      settings.scale = bad;
      settings.edit("head").custom = true;
      settings.edit("head").tip.y = std::numeric_limits<float>::infinity();
      body.setHurtboxes(settings); // kept as numbers a file can hold
      const Hurtboxes &kept = engine.get<Hurtboxes>(body.id());
      CHECK_NEAR(kept.scale, 1.0f, 1e-6f);
      CHECK(!kept.find("head")->custom);
      CHECK_NEAR(kept.find("head")->tip, glm::vec3(0.0f), 1e-6f);
    }
  });
}

// A skeleton that is not a humanoid, made by hand: a body with a long neck, a leg with small toes, an ear with too few
// vertices, a rigid collar hung right on a joint and a bell hung further down
TEST_CASE(hurtbox_shapes_fit_any_skeleton) {
  MeshAnimation animal;
  const auto node = [&](const std::string &name, int parent, glm::vec3 at) {
    SkeletonNode added;
    added.name = name;
    added.parent = parent;
    added.translation = at;
    animal.skeleton.nodes.push_back(added);
    animal.skeleton.order.push_back(static_cast<int>(animal.skeleton.nodes.size()) - 1);
    return animal.skeleton.order.back();
  };
  const int trunk = node("trunk", -1, {0, 1, 0});
  const int neck = node("neck", trunk, {0, 0, 1});
  const int ear = node("ear", neck, {0, 0.9f, 0});
  const int leg = node("leg", trunk, {0.2f, 0, -0.8f});
  const int toe = node("toe", leg, {0, -0.95f, 0});
  const int collar = node("collar", neck, {0, 0.2f, 0});
  const int string = node("string", collar, {0, 0, 0.1f});
  const int bell = node("bell", string, {0, 0, 3.0f});
  for (int joint : {trunk, neck, ear, leg, toe}) {
    animal.skeleton.jointNodes.push_back(joint);
    animal.skeleton.inverseBind.push_back(glm::mat4(1.0f));
  }
  animal.skinJointCount = animal.skeleton.jointNodes.size();
  // A tube of vertices from `from` to `to`
  const auto tube = [&](int owner, glm::vec3 from, glm::vec3 to, float radius, int rings, bool rigid = false) {
    const glm::vec3 axis = glm::normalize(to - from);
    const glm::vec3 u = glm::normalize(glm::cross(axis, glm::vec3(0.3f, 0.5f, 0.81f))), v = glm::cross(axis, u);
    for (int i = 0; i < rings; ++i)
      for (int k = 0; k < 8; ++k) {
        const float angle = 0.7853982f * static_cast<float>(k);
        const glm::vec3 at = glm::mix(from, to, static_cast<float>(i) / static_cast<float>(std::max(rings - 1, 1)));
        animal.bodyPoints.push_back({at + (u * std::cos(angle) + v * std::sin(angle)) * radius, owner, rigid});
      }
  };
  tube(trunk, {0, 1, -1}, {0, 1, 1}, 0.3f, 20);
  tube(neck, {0, 1, 1}, {0, 1.9f, 1}, 0.12f, 12);
  tube(leg, {0.2f, 1, -0.8f}, {0.2f, 0.05f, -0.8f}, 0.1f, 12);
  tube(toe, {0.2f, 0.03f, -0.8f}, {0.2f, 0, -0.75f}, 0.02f, 3); // small: the leg's
  animal.bodyPoints.push_back({{0, 2.1f, 1}, ear, false});      // one vertex: the neck's
  tube(collar, {0, 1.2f, 1}, {0, 1.25f, 1}, 0.14f, 2, true);
  tube(bell, {0, 1.2f, 4}, {0, 1.4f, 4}, 0.1f, 3, true); // held, not body

  const std::vector<HurtboxShape> shapes = hurtboxShapes(animal);
  CHECK_EQ(shapes.size(), size_t(3));
  const auto shape = [&](const std::string &name) {
    const auto found =
        std::find_if(shapes.begin(), shapes.end(), [&](const HurtboxShape &s) { return s.name == name; });
    CHECK(found != shapes.end());
    return found != shapes.end() ? *found : HurtboxShape();
  };
  const HurtboxShape body = shape("trunk"), long_ = shape("neck"), limb = shape("leg");
  CHECK_NEAR(body.radius, 0.3f, 0.02f);
  CHECK_NEAR(std::abs(body.axis.z), 1.0f, 1e-2f);
  CHECK_NEAR(glm::length(body.tip - body.start), 1.4f, 0.1f); // the caps reach the ends
  CHECK_NEAR(long_.radius, 0.12f, 0.03f);
  CHECK(long_.axis.y > 0.99f); // from the joint outward
  CHECK_NEAR(limb.radius, 0.1f, 0.02f);
  CHECK(limb.axis.y < -0.99f);
  CHECK_EQ(shapes[static_cast<size_t>(long_.parent)].name, std::string("trunk"));
  CHECK_EQ(body.parent, -1);
  for (const HurtboxShape &each : shapes)
    CHECK(each.fitted);

  CHECK(hurtboxShapes(MeshAnimation()).empty());
  // Rigid pieces alone, with no skin: every node with one
  animal.skeleton.jointNodes.clear();
  animal.skeleton.inverseBind.clear();
  animal.skinJointCount = 0;
  CHECK(hurtboxShapes(animal).size() >= 3);
}

// The tentacle has no hips or arms: no ragdoll, but weapons find its bones as the animation poses them
TEST_CASE(hurtboxes_of_a_model_that_is_not_a_humanoid) {
  GameEntity beast = engine.create("Beast", Desc("models/tentacle/tentacle.glb").at(0, 1, 0).character());
  GameEntity needle = needleOf(engine);
  steps.step(10, [&engine, beast, needle]() mutable {
    beast.setHurtboxes();
    CHECK(!beast.ragdoll(true));
    const std::vector<std::string> bones = beast.hurtboxBones();
    CHECK(bones.size() >= 2);
    Capsules capsules;
    CHECK(ragdolls(engine).hurtCapsules(beast.id(), capsules));
    CHECK_EQ(capsules.size(), bones.size());
    // They hold the mesh, and each is struck in its middle
    const Mesh &mesh =
        engine.getSystemManager().getSystem<ResourceSystem>().getMesh(engine.get<Model>(beast.id()).meshHandle);
    const float size = glm::length(mesh.getBoundsMax() - mesh.getBoundsMin());
    for (const RagdollSystem::HurtCapsule &capsule : capsules) {
      CHECK(std::isfinite(capsule.radius) && capsule.radius > 0.0f && capsule.radius < size);
      const std::vector<SweepHit> hits = strike(needle, (capsule.a + capsule.b) * 0.5f);
      CHECK_EQ(hits.size(), size_t(1));
      if (!hits.empty())
        CHECK(std::find(bones.begin(), bones.end(), hits[0].bone) != bones.end());
    }
  });
  // On a model that is not animated there is nothing to fit
  GameEntity box = engine.create("Box", Desc("box").at(6, 0, 0));
  box.setHurtboxes();
  CHECK(box.hurtboxBones().empty());
  CHECK(!box.setHurtboxEnabled("head", false));
}

// The body is a RigidBody above the model, with no character: the component is the body's. And a model far larger than
// its body is struck far out of it, where the body itself is not near
TEST_CASE(hurtboxes_of_a_body_above_its_model) {
  GameEntity body = engine.create("Animal", Desc("box").at(0, 1, 0).size(0.5f, 0.5f, 0.5f).body(BodyType::Static));
  GameEntity model = engine.create("Animal Model", Desc("models/tentacle/tentacle.glb").at(0, 1, 0).size(6.0f));
  model.setParent(body);
  GameEntity needle = needleOf(engine);
  steps.step(10, [&engine, body, needle]() mutable {
    CHECK(!ragdolls(engine).usesHurtboxes(body.id()));
    std::vector<SweepHit> hits = strike(needle, body.position());
    CHECK_EQ(hits.size(), size_t(1));
    if (!hits.empty())
      CHECK(hits[0].bone.empty());
    body.setHurtboxes();
    CHECK(ragdolls(engine).usesHurtboxes(body.id()));
    Capsules capsules;
    CHECK(ragdolls(engine).hurtCapsules(body.id(), capsules));
    float farthest = 0.0f;
    for (const RagdollSystem::HurtCapsule &capsule : capsules) {
      const glm::vec3 middle = (capsule.a + capsule.b) * 0.5f;
      farthest = std::max(farthest, glm::distance(middle, body.position()));
      hits = strike(needle, middle);
      CHECK_EQ(hits.size(), size_t(1));
      if (!hits.empty()) {
        CHECK(hits[0].entity == body);
        CHECK(!hits[0].bone.empty());
      }
    }
    CHECK(farthest > 2.0f); // out of the body's reach
  });
}

TEST_CASE(hurtboxes_round_trip_through_a_scene_and_a_prefab) {
  const std::string folder = testing::tempDir("hurtboxes_saved");
  GameEntity box = engine.create("Guard", Desc("box").at(0, 1, 0));
  Hurtboxes settings;
  settings.scale = 1.25f;
  settings.edit("head").enabled = false;
  HurtboxBone &arm = settings.edit("upperarm.l");
  arm.custom = true;
  arm.start = glm::vec3(1, 2, 3);
  arm.tip = glm::vec3(4, 5, 6);
  arm.radius = 0.3f;
  box.setHurtboxes(settings);
  CHECK(testing::saveWholeScene(engine, folder + "/scene.json"));
  CHECK(engine.editing().savePrefab(box.id(), folder + "/guard.json"));
  engine.loadScene(folder + "/scene.json");
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(1, [&engine, folder]() {
    for (const GameEntity &entity : {engine.find("Guard"), engine.spawn(folder + "/guard.json", glm::vec3(3, 1, 0))}) {
      CHECK(entity.has("Hurtboxes"));
      const Hurtboxes &saved = engine.get<Hurtboxes>(entity.id());
      CHECK_NEAR(saved.scale, 1.25f, 1e-6f);
      CHECK_EQ(saved.bones.size(), size_t(2));
      CHECK(saved.find("head") && !saved.find("head")->enabled && !saved.find("head")->custom);
      const HurtboxBone *arm = saved.find("upperarm.l");
      CHECK(arm && arm->enabled && arm->custom);
      if (arm) {
        CHECK_NEAR(arm->tip, glm::vec3(4, 5, 6), 1e-6f);
        CHECK_NEAR(arm->radius, 0.3f, 1e-6f);
      }
    }
  });
}

// Files from when it was a switch of the Ragdoll component: on in the scene, on in a prefab, turned on, off or
// brought whole by an instance's overrides
TEST_CASE(hurtboxes_are_separated_from_the_ragdoll_of_older_files) {
  using json = nlohmann::json;
  const std::string folder = testing::tempDir("hurtboxes_older");
  const auto ragdoll = [](bool on) { return json{{"massScale", 2.0}, {"hurtboxes", on}}; };
  const auto entity = [](const std::string &name, json components) {
    components["Transform"] = json{{"position", {0, 0, 0}}, {"rotation", {0, 0, 0}}, {"scale", {1, 1, 1}}};
    return json{{"name", name}, {"components", std::move(components)}};
  };
  write(folder + "/on.json", sceneOf({entity("On", {{"Ragdoll", ragdoll(true)}})}));
  write(folder + "/off.json", sceneOf({entity("Off", {{"Ragdoll", ragdoll(false)}})}));
  const auto instance = [&](const std::string &name, const std::string &file, bool on, json overrides) {
    json components = {{"PrefabInstance", {{"path", folder + "/" + file}, {"overrides", std::move(overrides)}}},
                       {"PrefabPart", {{"index", 0}}}};
    components["Ragdoll"] = ragdoll(on);
    components["PrefabInstance"]["overrides"].push_back({{"op", "replace"}, {"path", "/0/name"}, {"value", name}});
    return entity(name, std::move(components));
  };
  const auto replace = [](const std::string &path, json value) {
    return json{{"op", "replace"}, {"path", path}, {"value", std::move(value)}};
  };
  const json whole = {{"massScale", 5.0}, {"hurtboxes", true}};
  write(folder + "/scene.json",
        sceneOf(
            {entity("Yes", {{"Ragdoll", ragdoll(true)}}), entity("No", {{"Ragdoll", ragdoll(false)}}),
             entity("Odd", {{"Ragdoll", {{"hurtboxes", "maybe"}}}}),
             entity("Both", {{"Ragdoll", ragdoll(true)}, {"Hurtboxes", {{"scale", 3.0}}}}),
             instance("Same", "on.json", true, json::array()),
             instance("Turned off", "on.json", false, json::array({replace("/0/components/Ragdoll/hurtboxes", false)})),
             instance("Turned on", "off.json", true, json::array({replace("/0/components/Ragdoll/hurtboxes", true)})),
             instance("Whole", "off.json", true, json::array({replace("/0/components/Ragdoll", whole)}))}));
  engine.loadScene(folder + "/scene.json");
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(1, [&engine]() {
    const auto has = [&engine](const std::string &name) {
      const GameEntity found = engine.find(name);
      CHECK(found.valid());
      CHECK(found.has("Ragdoll"));
      return found.has("Hurtboxes");
    };
    CHECK(has("Yes"));
    CHECK_NEAR(engine.get<RagdollSettings>(engine.find("Yes").id()).massScale, 2.0f, 1e-6f);
    CHECK(!has("No"));
    CHECK(!has("Odd"));
    CHECK(has("Both"));
    CHECK_NEAR(engine.get<Hurtboxes>(engine.find("Both").id()).scale, 3.0f, 1e-6f);
    CHECK(has("Same"));
    CHECK(!has("Turned off"));
    CHECK(has("Turned on"));
    CHECK(has("Whole"));
  });
  const std::string on = folder + "/on.json", off = folder + "/off.json";
  steps.step(1, [&engine, on, off]() {
    CHECK(engine.spawn(on, glm::vec3(0.0f)).has("Hurtboxes"));
    CHECK(!engine.spawn(off, glm::vec3(0.0f)).has("Hurtboxes"));
  });
}

// The section: a bone's tick, "Edit in viewport" for the bone picked, the handle written back in the bone's space, and
// Ctrl+Z
TEST_CASE(hurtbox_section_turns_a_bone_off_and_edits_its_capsule) {
  GameEntity body = knightAt(engine, "Knight", 0.0f);
  body.setHurtboxes();
  engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
  engine.time().setPaused(true);
  EditorUISystem &editor = engine.getSystemManager().getSystem<EditorUISystem>();
  const Entity id = body.id();
  steps.step(5, [&editor, id]() { editor.selectOnly(id); });
  steps.step(3, [&editor, &engine]() {
    editor.editOffset(OffsetHandle::HurtboxStart);
    CHECK(editor.offsetHandle(engine) == OffsetHandle::None); // no bone picked
    editor.editOffset(OffsetHandle::None);
    ImGuiWindow *panel = testing::widgets::window("PropertiesScroll");
    const ImGuiWindow *list = testing::widgets::window("hurtboxBones"); // drawn only while it is in sight
    if (panel && list)
      ImGui::SetScrollY(panel, panel->Scroll.y + list->Pos.y - panel->Pos.y);
  });
  steps.step(3, []() { testing::widgets::press("hurtboxBones", {0, "##on"}); });
  steps.step(3, [&engine, body]() {
    const std::string first = body.hurtboxBones().front();
    CHECK(!body.isHurtboxEnabled(first));
    engine.editing().beginCheckpoint(); // what the mouse's click does before the tick
    CHECK(engine.find("Knight").setHurtboxEnabled(first, true));
    engine.editing().endCheckpoint();
    engine.editing().undo(); // carried out as the frame ends
  });
  steps.step(3, [&editor, &engine]() {
    const GameEntity knight = engine.find("Knight");
    CHECK(!knight.isHurtboxEnabled(knight.hurtboxBones().front()));
    editor.pickHurtboxBone("head");
  });
  steps.step(3, []() {
    testing::widgets::press("PropertiesScroll",
                            {"offsetHandles", static_cast<int>(OffsetHandleOwner::Hurtbox), "###editInViewport"});
  });
  steps.step(3, [&editor, &engine]() {
    CHECK(editor.offsetHandle(engine) == OffsetHandle::HurtboxStart);
    testing::widgets::press("PropertiesScroll", {"offsetHandles", static_cast<int>(OffsetHandleOwner::Hurtbox), "Tip"});
  });
  steps.step(3, [&editor, &engine]() {
    CHECK(editor.offsetHandle(engine) == OffsetHandle::HurtboxTip);
    const Entity id = editor.selectedEntity;
    ComponentManager &components = engine.getComponentManager();
    SystemManager &systems = engine.getSystemManager();
    Capsules before, after;
    CHECK(ragdolls(engine).hurtCapsules(id, before));
    const RagdollSystem::HurtCapsule *head = capsuleOf(before, "head");
    CHECK(head != nullptr);
    if (!head)
      return;
    const std::optional<glm::mat4> place = editor.hurtboxHandleMatrix(systems, components, OffsetHandle::HurtboxTip);
    CHECK(place.has_value());
    if (place)
      CHECK_NEAR(glm::vec3((*place)[3]), head->b, 1e-4f);
    const glm::vec3 target = head->b + glm::vec3(0.3f, 0.2f, -0.1f);
    editor.setHurtboxHandle(systems, components, OffsetHandle::HurtboxTip, target);
    CHECK(ragdolls(engine).hurtCapsules(id, after));
    const RagdollSystem::HurtCapsule *moved = capsuleOf(after, "head");
    CHECK(moved != nullptr);
    if (!moved)
      return;
    CHECK_NEAR(moved->b, target, 1e-3f);
    CHECK_NEAR(moved->a, head->a, 1e-3f); // the rest as the fit had it
    CHECK_NEAR(moved->radius, head->radius, 1e-4f);
    CHECK_EQ(engine.get<Hurtboxes>(id).bones.size(), size_t(2)); // the first bone's tick and this
    testing::widgets::press("PropertiesScroll", {"Back to the fit##hurtboxes"});
  });
  steps.step(3, [&editor, &engine]() {
    const Entity id = editor.selectedEntity;
    CHECK(!engine.get<Hurtboxes>(id).find("head")->custom);
    engine.getComponentManager().removeComponent<Hurtboxes>(id);
    CHECK(editor.offsetHandle(engine) == OffsetHandle::None);
  });
}

// The pair of a bone is the one named the same but for the side
TEST_CASE(hurtbox_twins_are_found_by_name) {
  const auto twinOf = [](const std::string &bone, std::vector<std::string> names) {
    names.push_back(bone);
    std::vector<HurtboxShape> shapes;
    for (const std::string &name : names)
      shapes.emplace_back().name = name;
    const HurtboxTwin twin = hurtboxTwin(shapes, bone);
    return twin.index < 0 ? std::string() : (twin.left ? "left of " : "right of ") + names[size_t(twin.index)];
  };
  CHECK_EQ(twinOf("upperarm.l", {"head", "upperarm.r"}), std::string("left of upperarm.r"));
  CHECK_EQ(twinOf("upperarm.r", {"head", "upperarm.l"}), std::string("right of upperarm.l"));
  CHECK_EQ(twinOf("mixamorig:LeftArm", {"mixamorig:RightArm"}), std::string("left of mixamorig:RightArm"));
  CHECK_EQ(twinOf("Bip001 R Thigh", {"Bip001 L Thigh"}), std::string("right of Bip001 L Thigh"));
  CHECK_EQ(twinOf("ThighL", {"ThighR"}), std::string("left of ThighR"));
  CHECK_EQ(twinOf("LThigh", {"RThigh"}), std::string("left of RThigh"));
  CHECK_EQ(twinOf("rShldr", {"lShldr"}), std::string("right of lShldr"));
  CHECK_EQ(twinOf("leg_l_01", {"leg_r_01", "leg_l_02"}), std::string("left of leg_r_01"));
  CHECK_EQ(twinOf("tail", {"tair", "taiR"}), std::string()); // no side in it
  CHECK_EQ(twinOf("hand_l", {"head"}), std::string());       // its pair is not there
}

// A capsule set by hand on the left arm, copied: the mirror image at rest, whatever way each bone's own axes point
TEST_CASE(hurtbox_mirrored_to_the_other_side) {
  GameEntity body = knightAt(engine, "Knight", 0.0f);
  body.setHurtboxes();
  const Entity id = body.id();
  const std::vector<HurtboxShape> shapes = ragdolls(engine).hurtboxShapesOf(id);
  const Entity model = engine.find("Knight Model").id();
  const Skeleton &skeleton = engine.getSystemManager()
                                 .getSystem<ResourceSystem>()
                                 .getMesh(engine.get<Model>(model).meshHandle)
                                 .getAnimation()
                                 ->skeleton;
  std::vector<glm::mat4> globals, joints;
  SkeletonPose::jointMatrices(skeleton, SkeletonPose::rest(skeleton), globals, joints);
  const auto atRest = [&](const std::string &bone, const glm::vec3 &point) {
    return glm::vec3(globals[static_cast<size_t>(findSkeletonNode(skeleton, bone))] * glm::vec4(point, 1.0f));
  };
  const auto mirror = [](const glm::vec3 &at) { return glm::vec3(-at.x, at.y, at.z); };

  Hurtboxes &hurtboxes = engine.get<Hurtboxes>(id);
  for (const std::string limb : {"upperarm", "lowerleg"}) {
    HurtboxBone &left = hurtboxes.edit(limb + ".l");
    left.custom = true;
    left.enabled = false;
    left.start = glm::vec3(0.05f, 0.1f, -0.02f);
    left.tip = glm::vec3(-0.03f, 0.3f, 0.08f);
    left.radius = 0.123f;
    const HurtboxBone own = left;
    const std::optional<HurtboxBone> right = ragdolls(engine).mirroredHurtbox(id, hurtboxes, limb + ".l");
    CHECK(right.has_value());
    if (!right)
      return;
    CHECK_EQ(right->bone, limb + ".r");
    CHECK(right->custom && !right->enabled);
    CHECK_NEAR(right->radius, 0.123f, 1e-6f);
    CHECK_NEAR(atRest(right->bone, right->start), mirror(atRest(own.bone, own.start)), 5e-3f);
    CHECK_NEAR(atRest(right->bone, right->tip), mirror(atRest(own.bone, own.tip)), 5e-3f);
    // And back: as it was
    hurtboxes.edit(right->bone) = *right;
    const std::optional<HurtboxBone> back = ragdolls(engine).mirroredHurtbox(id, hurtboxes, limb + ".r");
    CHECK(back.has_value());
    if (back)
      CHECK_NEAR(back->tip, own.tip, 1e-4f);
  }
  CHECK(!ragdolls(engine).mirroredHurtbox(id, hurtboxes, "head")); // in the middle
  // One that is fitted leaves its pair fitted
  hurtboxes.edit("upperarm.l").custom = false;
  CHECK(!ragdolls(engine).mirroredHurtbox(id, hurtboxes, "upperarm.l")->custom);
}

// Two wings on one joint, turned apart: no pair says which way is across, so it is the model's X
TEST_CASE(hurtbox_mirrored_between_bones_that_start_at_one_point) {
  Skeleton skeleton;
  std::vector<HurtboxShape> shapes;
  for (const char *name : {"body", "wing_l", "wing_r"}) {
    SkeletonNode node;
    node.name = name;
    node.parent = shapes.empty() ? -1 : 0;
    if (!shapes.empty()) // the right one's own axes point elsewhere
      node.rotation = glm::angleAxis(glm::radians(shapes.size() == 1 ? 30.0f : -75.0f), glm::vec3(0, 0, 1));
    skeleton.nodes.push_back(node);
    skeleton.order.push_back(static_cast<int>(shapes.size()));
    HurtboxShape &shape = shapes.emplace_back();
    shape.node = static_cast<int>(shapes.size()) - 1;
    shape.name = name;
  }
  Hurtboxes settings;
  HurtboxBone &left = settings.edit("wing_l");
  left.custom = true;
  left.start = glm::vec3(0.1f, 0.2f, 0.3f);
  left.tip = glm::vec3(1.0f, 0.5f, -0.2f);
  const std::optional<HurtboxBone> right = mirroredHurtbox(skeleton, shapes, settings, "wing_l");
  CHECK(right.has_value());
  if (!right)
    return;
  const glm::vec3 there = skeleton.nodes[1].rotation * left.tip, here = skeleton.nodes[2].rotation * right->tip;
  CHECK_NEAR(here, glm::vec3(-there.x, there.y, there.z), 1e-4f);
}

// The section's buttons: one bone, and then the whole side
TEST_CASE(hurtbox_section_copies_to_the_other_side) {
  GameEntity body = knightAt(engine, "Knight", 0.0f);
  body.setHurtboxes();
  body.setHurtboxEnabled("lowerarm.l", false);
  engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
  engine.time().setPaused(true);
  EditorUISystem &editor = engine.getSystemManager().getSystem<EditorUISystem>();
  const Entity id = body.id();
  HurtboxBone &arm = engine.get<Hurtboxes>(id).edit("upperarm.l");
  arm.custom = true;
  arm.tip = glm::vec3(0, 0.3f, 0);
  steps.step(3, [&editor, id]() {
    editor.selectOnly(id);
    editor.pickHurtboxBone("upperarm.l");
  });
  steps.step(3, []() { testing::widgets::press("PropertiesScroll", {"###mirrorBone"}); });
  steps.step(3, [&engine, id]() {
    const Hurtboxes &hurtboxes = engine.get<Hurtboxes>(id);
    const HurtboxBone *other = hurtboxes.find("upperarm.r");
    CHECK(other && other->custom);
    CHECK(!hurtboxes.find("lowerarm.r")); // only that bone
    testing::widgets::press("PropertiesScroll", {"###mirrorSide"});
  });
  steps.step(3, [&engine, id]() {
    const Hurtboxes &hurtboxes = engine.get<Hurtboxes>(id);
    const HurtboxBone *other = hurtboxes.find("lowerarm.r");
    CHECK(other && !other->enabled && !other->custom);
    CHECK_EQ(hurtboxes.bones.size(), size_t(4)); // nothing for the bones that are as they come
    engine.get<Hurtboxes>(id).edit("upperarm.l").custom = false;
    testing::widgets::press("PropertiesScroll", {"###mirrorBone"});
  });
  steps.step(3, [&engine, id]() { CHECK(!engine.get<Hurtboxes>(id).find("upperarm.r")->custom); }); // fitted again
}
