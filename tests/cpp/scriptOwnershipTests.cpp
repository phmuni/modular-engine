// What an entity script opens goes with its entity (the Lua side of it is in tests/lua/script_ownership.lua): here the
// bookkeeping is checked from C++, through a destroy, many create/destroy cycles and the editor's Stop.

#include "engine/engine.h"
#include "foundation/config.h"
#include "scripting/scriptSystem.h"
#include "testing.h"
#include <sol/sol.hpp>

namespace {
const char *kDocument = "../tests/fixtures/ui/test.rml";

void create(Engine &engine) {
  engine.scripts().lua().script("last = engine.create('Owner', { script = '../tests/fixtures/ownership_entity.lua' })");
}

void destroyLast(Engine &engine) { engine.scripts().lua().script("last:destroy()"); }
} // namespace

TEST_CASE(script_ownership_bookkeeping_is_released_with_the_entity) {
  Engine *game = &engine;
  game->scripts().lua().script("game.menu = nil");
  create(*game);
  steps.step(3, [game] {
    CHECK_EQ(game->scripts().getOwnerCount(), static_cast<size_t>(1));
    CHECK(game->ui().isLoaded(kDocument));
    CHECK(game->sound().isMusicPlaying());
    destroyLast(*game);
  });
  steps.step(2, [game] {
    CHECK_EQ(game->scripts().getOwnerCount(), static_cast<size_t>(0));
    CHECK(!game->ui().isLoaded(kDocument));
    CHECK(!game->sound().isMusicPlaying());
  });
}

// Created and destroyed again and again: nothing of it stays, not even a holder
TEST_CASE(script_ownership_many_cycles_leave_nothing) {
  Engine *game = &engine;
  for (int round = 0; round < 30; ++round) {
    steps.step(2, [game] { create(*game); });
    steps.step(2, [game] { destroyLast(*game); });
  }
  steps.step(3, [game] {
    CHECK_EQ(game->scripts().getOwnerCount(), static_cast<size_t>(0));
    CHECK(!game->ui().isLoaded(kDocument));
    CHECK(!game->sound().isMusicPlaying());
  });
}

// Stop replaces the entities wholesale (no destroy of each): what their scripts opened goes all the same
TEST_CASE(script_ownership_is_released_by_stop) {
  Engine *game = &engine;
  steps.step(1, [game] { game->editing().play(); });
  steps.step(2, [game] { create(*game); });
  steps.step(3, [game] {
    CHECK_EQ(game->scripts().getOwnerCount(), static_cast<size_t>(1));
    CHECK(game->ui().isLoaded(kDocument));
    game->editing().stop();
  });
  steps.step(4, [game] {
    CHECK_EQ(game->scripts().getOwnerCount(), static_cast<size_t>(0));
    CHECK(!game->ui().isLoaded(kDocument));
    CHECK(!game->sound().isMusicPlaying());
  });
}
