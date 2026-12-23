// The game API a full Lua game asked for, read back from C++: particles (burst and clear), a rolled camera, a data
// model shown in a document (values, data-if, data-class, data-for, events that call Lua, a model that goes with its
// entity), and simulated input reaching the actions and the UI. The Lua side of each is in tests/lua.

#include "components/camera.h"
#include "components/particleEmitter.h"
#include "foundation/core/engine.h"
#include "foundation/core/gameEntity.h"
#include "scripting/scriptSystem.h"
#include "systems/inputSystem.h"
#include "testing.h"
#include "uiHelpers.h"
#include <RmlUi/Core.h>
#include <cmath>
#include <sol/sol.hpp>
#include <string>

using namespace testing::ui;

namespace {
const char *kModelDocument = "../tests/fixtures/ui/model.rml";

void lua(Engine &engine, const char *code) { engine.scripts().lua().script(code); }

std::string text(Engine &engine, const char *id) {
  Rml::Element *found = element(engine, id);
  return found ? std::string(found->GetInnerRML()) : "<no such element>";
}

const char *kMakeModel = R"(
  game.bought = ""
  hud = ui.model("hud", { score = 0, lives = 3, hot = false, items = {},
                          buy = function(id, what) game.bought = what .. id end })
  ui.load("../tests/fixtures/ui/model.rml")
)";
} // namespace

TEST_CASE(particles_burst_and_clear_from_the_entity_api) {
  GameEntity fx = engine.create("Fx");
  CHECK(fx.particles() == nullptr);
  fx.burst(3); // no emitter: nothing
  ParticleEmitter *emitter = fx.addParticles();
  CHECK(emitter != nullptr);
  CHECK(fx.addParticles() == emitter); // the one it has
  emitter->active = false;
  emitter->maxParticles = 30;
  fx.burst(12);
  CHECK_EQ(emitter->particles.size(), static_cast<size_t>(12));
  fx.burst(50);
  CHECK_EQ(emitter->particles.size(), static_cast<size_t>(30)); // stops at maxParticles
  // Each particle starts at the entity's emitter origin, in the start color
  for (const Particle &particle : emitter->particles)
    CHECK(particle.color == emitter->startColor);
  fx.clearParticles();
  CHECK(emitter->particles.empty());
  fx.removeParticles();
  CHECK(fx.particles() == nullptr);
  CHECK(!fx.has("ParticleEmitter"));
}

// The burst of an emitter that is active: it adds to what the emitter makes by itself
TEST_CASE(particles_burst_while_active) {
  GameEntity fx = engine.create("Fx");
  ParticleEmitter *emitter = fx.addParticles();
  emitter->emitRate = 0.0f; // active, but emits nothing on its own
  emitter->maxParticles = 40;
  fx.burst(15);
  CHECK_EQ(emitter->particles.size(), static_cast<size_t>(15));
  steps.step(3, [fx, emitter]() mutable {
    CHECK_EQ(emitter->particles.size(), static_cast<size_t>(15)); // they live on, and none were added
    fx.destroy();
  });
}

TEST_CASE(camera_look_at_rolls_with_an_up_vector) {
  Camera *camera = engine.getActiveCamera();
  CHECK(camera != nullptr);
  if (!camera)
    return;
  const float roll = glm::radians(25.0f);
  engine.camera().lookAt({0, 2, 10}, {0, 2, 0}, glm::vec3(std::sin(roll), std::cos(roll), 0.0f));
  CHECK_NEAR(camera->up, glm::vec3(std::sin(roll), std::cos(roll), 0.0f), 1e-4f);
  CHECK_NEAR(engine.camera().up(), glm::vec3(std::sin(roll), std::cos(roll), 0.0f), 1e-4f);
  CHECK_NEAR(camera->front, glm::vec3(0, 0, -1), 1e-4f);
  engine.camera().lookAt({0, 2, 10}, {0, 2, 0}); // no up: level again
  CHECK_NEAR(camera->up, glm::vec3(0, 1, 0), 1e-6f);
  engine.camera().lookAt({0, 2, 10}, {0, 2, 0}, glm::vec3(0, 0, 1)); // along the view (it looks down -Z): no use
  CHECK_NEAR(camera->up, glm::vec3(0, 1, 0), 1e-6f);
}

TEST_CASE(ui_model_values_show_in_the_document) {
  Engine *game = &engine;
  lua(*game, kMakeModel);
  steps.step(2, [game] {
    CHECK_EQ(text(*game, "score"), std::string("0"));
    CHECK_EQ(text(*game, "lives"), std::string("lives 3"));
    CHECK(element(*game, "lives")->IsVisible());
    CHECK(!element(*game, "dead")->IsVisible());
    CHECK(!element(*game, "flag")->IsClassSet("hot"));
    CHECK_EQ(text(*game, "count"), std::string("0"));
    lua(*game, "hud.score = 5; hud.lives = 0; hud.hot = true");
  });
  steps.step(2, [game] {
    CHECK_EQ(text(*game, "score"), std::string("5")); // a whole number shows as one
    CHECK(!element(*game, "lives")->IsVisible());
    CHECK(element(*game, "dead")->IsVisible());
    CHECK(element(*game, "flag")->IsClassSet("hot"));
    lua(*game, "hud.score = 7.5");
  });
  steps.step(2, [game] {
    CHECK_EQ(text(*game, "score"), std::string("7.5"));
    lua(*game, R"(hud.score = "ready")");
  });
  steps.step(2, [game] { CHECK_EQ(text(*game, "score"), std::string("ready")); });
}

TEST_CASE(ui_model_arrays_of_records_with_data_for) {
  Engine *game = &engine;
  lua(*game, kMakeModel);
  steps.step(2, [game] {
    lua(*game, R"(
      hud.items[1] = { name = "pear", qty = 2 }
      table.insert(hud.items, { name = "fig", qty = 4 })
    )");
  });
  steps.step(2, [game] {
    CHECK_EQ(text(*game, "count"), std::string("2"));
    Rml::Element *list = element(*game, "list");
    CHECK(list != nullptr);
    if (!list)
      return;
    // data-for makes one div per element, and the first of the list's children may be RmlUi's own marker
    std::string all = list->GetInnerRML();
    CHECK(all.find("pear:2") != std::string::npos);
    CHECK(all.find("fig:4") != std::string::npos);
    lua(*game, R"(hud.items[2].qty = 40; hud.items[1].name = "apple")");
  });
  steps.step(2, [game] {
    std::string all = element(*game, "list")->GetInnerRML();
    CHECK(all.find("apple:2") != std::string::npos);
    CHECK(all.find("fig:40") != std::string::npos);
    CHECK(all.find("pear") == std::string::npos);
    lua(*game, "hud.items[#hud.items] = nil");
  });
  steps.step(2, [game] {
    std::string all = element(*game, "list")->GetInnerRML();
    CHECK_EQ(text(*game, "count"), std::string("1"));
    CHECK(all.find("apple:2") != std::string::npos);
    CHECK(all.find("fig") == std::string::npos);
    lua(*game, "hud.items = { { name = 'a', qty = 1 }, { name = 'b', qty = 2 }, { name = 'c', qty = 3 } }");
  });
  steps.step(2, [game] {
    std::string all = element(*game, "list")->GetInnerRML();
    CHECK_EQ(text(*game, "count"), std::string("3"));
    CHECK(all.find("c:3") != std::string::npos);
  });
}

TEST_CASE(ui_model_event_calls_the_lua_function_with_the_documents_arguments) {
  Engine *game = &engine;
  lua(*game, kMakeModel);
  steps.step(2, [game] {
    CHECK_EQ(gameString(*game, "bought"), std::string(""));
    click(*game, "buy");
  });
  steps.step(1, [game] { CHECK_EQ(gameString(*game, "bought"), std::string("pear7")); });
}

// A handler that removes its own model (a "close" button) or makes it again: RmlUi is still in that model's event, so
// the model goes once the handler returns, and frames go on
TEST_CASE(ui_model_event_handler_may_remove_its_own_model) {
  Engine *game = &engine;
  lua(*game, R"(
    game.bought = ""
    ui.model("hud", { score = 0, lives = 3, hot = false, items = {},
                      buy = function(id, what)
                        ui.model("hud", { buy = function() game.bought = "rebuilt" end }) -- its handlers replaced
                        game.bought = "removed"
                        ui.removeModel("hud")
                      end })
    ui.load("../tests/fixtures/ui/model.rml")
  )");
  steps.step(2, [game] { click(*game, "buy"); });
  steps.step(3, [game] {
    CHECK_EQ(gameString(*game, "bought"), std::string("removed"));
    CHECK(game->ui().findModel("hud") == nullptr);
  });
}

// Removed and made again inside its own handler: not yet (RmlUi is still in its event), nil and a warning; on a later
// frame the name is free again
TEST_CASE(ui_model_removed_in_its_handler_can_be_made_again_later) {
  Engine *game = &engine;
  lua(*game, R"(
    game.bought = ""
    ui.model("hud", { score = 0, lives = 3, hot = false, items = {},
                      buy = function()
                        ui.removeModel("hud")
                        game.bought = ui.model("hud", { score = 1 }) == nil and "refused" or "made"
                      end })
    ui.load("../tests/fixtures/ui/model.rml")
  )");
  steps.step(2, [game] { click(*game, "buy"); });
  steps.step(2, [game] {
    CHECK_EQ(gameString(*game, "bought"), std::string("refused"));
    lua(*game, R"(game.bought = ui.model("hud", { score = 2 }) == nil and "refused" or "made")");
    CHECK_EQ(gameString(*game, "bought"), std::string("made"));
  });
}

// The model made again (a game script that runs again after Stop) keeps the documents bound to it
TEST_CASE(ui_model_made_again_keeps_the_bound_document) {
  Engine *game = &engine;
  lua(*game, kMakeModel);
  steps.step(2, [game] {
    lua(*game, R"(
      ui.model("hud", { score = 41, lives = 1, hot = false, items = {},
                        buy = function(id, what) game.bought = "again" end })
    )");
  });
  steps.step(2, [game] {
    CHECK_EQ(text(*game, "score"), std::string("41"));
    click(*game, "buy");
  });
  steps.step(1, [game] { CHECK_EQ(gameString(*game, "bought"), std::string("again")); }); // the new handler
}

// A model the entity script makes, and the document that uses it, go with the entity; frames go on without a break
TEST_CASE(ui_model_of_an_entity_goes_with_it) {
  Engine *game = &engine;
  lua(*game, "last = engine.create('Hud', { script = '../tests/fixtures/model_entity.lua' })");
  steps.step(3, [game] {
    CHECK(game->ui().findModel("hud") != nullptr);
    CHECK(game->ui().isLoaded(kModelDocument));
    CHECK_EQ(text(*game, "score"), std::string("3"));
    CHECK_EQ(game->scripts().getOwnerCount(), static_cast<size_t>(1));
    lua(*game, "last:destroy()");
  });
  steps.step(1, [game] {
    CHECK(game->ui().findModel("hud") == nullptr);
    CHECK(!game->ui().isLoaded(kModelDocument));
    CHECK_EQ(game->scripts().getOwnerCount(), static_cast<size_t>(0));
    // The reference the script kept is dead: reading it is an error, not a crash
    sol::state &state = game->scripts().lua();
    CHECK(!state["pcall"](state.load("return function() return game.model.score end")().get<sol::function>())
               .get<bool>());
  });
  steps.step(3, [] {}); // RmlUi closes the document and carries on
}

// What another holder keeps open stays: the model of an entity is removed under a document the game also holds, which
// goes on showing what it had without crashing
TEST_CASE(ui_model_removed_under_a_document_that_stays) {
  Engine *game = &engine;
  lua(*game, "game.doc = ui.load('../tests/fixtures/ui/model.rml')"); // loaded first: the game holds it
  lua(*game, "last = engine.create('Hud', { script = '../tests/fixtures/model_entity.lua' })");
  steps.step(3, [game] { lua(*game, "last:destroy()"); });
  steps.step(3, [game] {
    CHECK(game->ui().isLoaded(kModelDocument));
    CHECK(game->ui().findModel("hud") == nullptr);
  });
}

TEST_CASE(input_simulated_key_reaches_the_actions) {
  Engine *game = &engine;
  InputSystem &input = game->input();
  CHECK(!input.simulateKey("No Such Key", true));
  steps.step(2, [&input] { CHECK(input.simulateKey("Space", true)); });
  steps.step(1, [&input] {
    CHECK(input.wasKeyPressed("Space"));
    CHECK(input.isKeyDown("Space"));
    CHECK(input.simulateKey("Space", false));
  });
  steps.step(1, [&input] {
    CHECK(input.wasKeyReleased("Space"));
    CHECK(!input.isKeyDown("Space"));
  });
}

TEST_CASE(input_simulated_click_presses_a_ui_button) {
  Engine *game = &engine;
  InputSystem &input = game->input();
  auto clicks = std::make_shared<int>(0);
  CHECK(game->ui().load("../tests/fixtures/ui/click_target.rml"));
  steps.step(3, [game, clicks, &input] {
    CHECK(game->ui().onClick("target", [clicks] { ++*clicks; }));
    input.simulateMouseMove(60, 40);
  });
  steps.step(1, [&input] {
    CHECK_NEAR(input.getMousePosition(), glm::vec2(60, 40), 0.5f);
    input.simulateMouseButton(MouseButton::Left, true);
  });
  steps.step(1, [clicks, &input] {
    CHECK_EQ(*clicks, 0);
    CHECK(!input.wasMouseButtonPressed(MouseButton::Left)); // the UI had it, not the game
    input.simulateMouseButton(MouseButton::Left, false);
  });
  steps.step(2, [clicks] { CHECK_EQ(*clicks, 1); });
}
