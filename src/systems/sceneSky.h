#pragma once
// Which Skybox lights and draws the place: the active scene's first one, else one of an entity in no scene (made by the
// game while it runs), else the Game layer's. Those of areas and of other additive scenes never count, and neither do Hidden ones (unless
// `includeHidden`, for the editor, which edits it either way). Every reader of the sky (drawing, fog and ambient,
// image-based light, the bake, Engine's setters) goes through this, so they all agree on one.

#include "components/hidden.h"
#include "components/skybox.h"
#include "foundation/ecs/componentManager.h"
#include "foundation/ecs/entityManager.h"

// What a sky is to findSceneSkyEntity: lower wins
enum class SceneSkyRank { ActiveScene = 0, NoScene = 1, GameLayer = 2, None = 3 };

inline Entity findSceneSkyEntity(ComponentManager &componentManager, const EntityManager *entityManager,
                                 bool includeHidden = false, SceneSkyRank *rankOut = nullptr) {
  Entity best = -1;
  int bestRank = 3;
  componentManager.forEachComponent<Skybox>([&](Entity entity, Skybox &) {
    if (bestRank == 0 || (!includeHidden && componentManager.has<Hidden>(entity)))
      return;
    int rank = 0;
    if (entityManager) {
      const int scene = entityManager->sceneOf(entity);
      if (scene == entityManager->activeScene())
        rank = 0;
      else if (scene == -1)
        rank = 1;
      else if (scene == entityManager->gameSceneId())
        rank = 2;
      else
        return; // an area's or another open scene's
    }
    if (rank < bestRank) {
      best = entity;
      bestRank = rank;
    }
  });
  if (rankOut)
    *rankOut = static_cast<SceneSkyRank>(bestRank);
  return best;
}

inline Skybox *findSceneSky(ComponentManager &componentManager, const EntityManager *entityManager,
                            bool includeHidden = false) {
  const Entity entity = findSceneSkyEntity(componentManager, entityManager, includeHidden);
  return entity == -1 ? nullptr : &componentManager.get<Skybox>(entity);
}
