// What a frame draws from: SceneModels (which models there are and where each is, kept while they stand still) and
// DrawList (the alike parts of them together, in the order they came).

#include "components/model.h"
#include "components/modelMatrix.h"
#include "components/transform.h"
#include "describe.h"
#include "engine/engine.h"
#include "foundation/ecs/componentManager.h"
#include "systems/render/drawList.h"
#include "systems/render/resourceSystem.h"
#include "systems/render/sceneModels.h"
#include "testing.h"
#include <algorithm>
#include <memory>
#include <vector>

namespace {
const SceneModel *find(const SceneModels &models, const GameEntity &entity) {
  const auto found = std::find_if(models.begin(), models.end(),
                                  [&](const SceneModel &placed) { return placed.entity == entity.id(); });
  return found == models.end() ? nullptr : &*found;
}

// Whether what is kept of a model is what its Transform and its mesh say now
void checkPlaced(Engine &engine, const SceneModels &models, const GameEntity &entity) {
  const SceneModel *placed = find(models, entity);
  CHECK(placed);
  if (!placed)
    return;
  Model &model = engine.get<Model>(entity.id());
  const Mesh &mesh = engine.getSystemManager().getSystem<ResourceSystem>().getMesh(model.meshHandle);
  const glm::mat4 matrix = modelMatrixOf(engine.get<Transform>(entity.id()));
  CHECK(placed->model == &model);
  CHECK(placed->mesh == &mesh);
  CHECK(placed->matrix == matrix);
  const glm::vec3 center = glm::vec3(matrix * glm::vec4(mesh.getBoundsCenter(), 1.0f));
  CHECK_NEAR(glm::length(placed->center - center), 0.0f, 1e-5f);
  CHECK_NEAR(placed->radius, mesh.getBoundsRadius() * placed->scale, 1e-5f);
  // Normals stay across the surface, whatever the scale
  const glm::vec3 along = glm::mat3(matrix) * glm::vec3(1.0f, -1.0f, 0.0f);
  CHECK_NEAR(glm::dot(placed->normal * glm::vec3(1.0f, 1.0f, 0.0f), along), 0.0f, 1e-4f);
}

DrawPart partOf(uint32_t surface, uint32_t material, uint32_t mesh, uint32_t instance, bool cutOut = false) {
  DrawPart part;
  part.cutOut = cutOut;
  part.surface = surface;
  part.material = material;
  part.mesh = mesh;
  part.indexCount = 3;
  part.instance = instance;
  return part;
}
} // namespace

TEST_CASE(scene_models_follow_what_moves_hides_changes_mesh_and_goes) {
  struct State {
    SceneModels models;
    GameEntity first, second, third;
  };
  auto state = std::make_shared<State>();
  const auto update = [&engine, state]() {
    state->models.update(engine.getComponentManager(), engine.getSystemManager().getSystem<ResourceSystem>());
  };

  steps.step(0, [&engine, state]() {
    state->first = engine.create("First", Desc("box").at(1, 2, 3).size(1, 4, 2));
    state->second = engine.create("Second", Desc("sphere").at(-3, 0, 0).size(2));
    state->third = engine.create("Third", Desc("box").at(0, 0, 9));
  });

  steps.step(2, [&engine, state, update]() {
    update();
    for (const GameEntity &entity : {state->first, state->second, state->third})
      checkPlaced(engine, state->models, entity);

    // Moved, turned and scaled; the others stay as they are
    Transform &transform = engine.get<Transform>(state->first.id());
    transform.position.x += 5.0f;
    transform.rotation.y = 30.0f;
    transform.scale = glm::vec3(3.0f, 1.0f, 0.5f);
    update();
    for (const GameEntity &entity : {state->first, state->second, state->third})
      checkPlaced(engine, state->models, entity);

    // Another mesh in the same place
    Model &model = engine.get<Model>(state->first.id());
    model.meshHandle = engine.get<Model>(state->second.id()).meshHandle;
    update();
    checkPlaced(engine, state->models, state->first);

    // Hidden: gone, so the ones after it take its place in the list, and its level of detail starts over
    model.lodLevel = 2;
    model.drawnAsImpostor = true;
    model.impostorFade = 0.5f;
    state->first.setVisible(false);
    update();
    CHECK(!find(state->models, state->first));
    CHECK_EQ(model.lodLevel, 0);
    CHECK(!model.drawnAsImpostor);
    CHECK_NEAR(model.impostorFade, 0.0f, 0.0f);
    checkPlaced(engine, state->models, state->second);
    checkPlaced(engine, state->models, state->third);

    state->first.setVisible(true);
    update();
    checkPlaced(engine, state->models, state->first);
    state->second.destroy();
  });

  steps.step(2, [&engine, state, update]() {
    update();
    CHECK(!find(state->models, state->second));
    checkPlaced(engine, state->models, state->first);
    checkPlaced(engine, state->models, state->third);
  });
}

TEST_CASE(draw_list_puts_alike_parts_together_and_cut_outs_last) {
  steps.step(0, []() {
    DrawList list;
    std::vector<uint32_t> instances;
    for (int i = 0; i < 6; ++i) {
      shaders::Instance instance;
      instance.model[3].x = static_cast<float>(i);
      instances.push_back(list.addInstance(instance));
    }
    list.addPart(partOf(0, 1, 1, instances[0], true)); // cut out: after everything else, whatever its numbers are
    list.addPart(partOf(2, 1, 1, instances[1]));
    list.addPart(partOf(0, 7, 2, instances[2]));
    list.addPart(partOf(0, 7, 1, instances[3]));
    list.addPart(partOf(0, 7, 2, instances[4]));
    list.addPart(partOf(0, 7, 2, instances[5]));

    std::vector<DrawRun> runs;
    std::vector<uint32_t> order;
    list.place(runs, &order);
    CHECK((order == std::vector<uint32_t>{3, 2, 4, 5, 1, 0}));
    CHECK_EQ(runs.size(), size_t(4));
    if (runs.size() == 4) {
      CHECK_EQ(runs[1].count, 3u);
      CHECK_EQ(runs[1].part.mesh, 2u);
      CHECK_EQ(runs[1].instances - runs[0].instances, uint64_t(sizeof(shaders::Instance)));
      CHECK_EQ(runs[2].part.surface, 2u);
      CHECK(runs[3].part.cutOut);
    }

    // Some of them only: a run nothing is left of is not there
    list.place(runs, [](uint32_t instance) { return instance == 4 || instance == 1; }, &order);
    CHECK((order == std::vector<uint32_t>{4, 1}));
    CHECK_EQ(runs.size(), size_t(2));

    // One added after a placing goes where it belongs all the same
    list.addPart(partOf(0, 7, 1, instances[1]));
    list.place(runs, &order);
    CHECK((order == std::vector<uint32_t>{3, 1, 2, 4, 5, 1, 0}));
    CHECK_EQ(runs.front().count, 2u);

    list.clear();
    list.place(runs, &order);
    CHECK(runs.empty() && order.empty() && list.empty());

    // Models of one mesh, some with their last part hidden: ranges that start alike and end apart
    for (uint32_t instance : instances) {
      list.addInstance(shaders::Instance());
      DrawPart part = partOf(0, 0, 1, instance);
      part.indexCount = instance % 2 ? 3 : 9;
      list.addPart(part);
    }
    list.place(runs, &order);
    CHECK_EQ(runs.size(), size_t(2));
    CHECK((order == std::vector<uint32_t>{1, 3, 5, 0, 2, 4}));
  });
}
