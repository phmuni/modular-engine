#pragma once
// The files whose clips a model was given (ClipSharing), in the Animator section of the Properties panel: how many of
// their bones the model has, and a table to say which is which where the names and the usual parts did not.

#include "foundation/ecs/entityManager.h"
#include "rendering/resources/clipSharing.h"
#include <string>

class Engine;
struct MeshAnimation;

// The options that make `source`'s bone `bone` be `target` ("" none), or as found by itself when `automatic`
ClipSharing::Options withBone(ClipSharing::Options options, const std::string &bone, const std::string &target,
                              bool automatic);

// Gives the entity's model the clips of `file` with these options, and notes them in the model's import file. False
// when nothing came of it (the import file then stays as it was). Without options, a file the model has already keeps
// those it was given.
bool shareClips(Engine &engine, Entity entity, const std::string &modelPath, const std::string &file,
                const ClipSharing::Options *options = nullptr);

// Takes the file's clips out of the model, and the file out of its import file. False when the import file cannot be
// written (the clips are then back when the model is loaded again).
bool unshareClips(Engine &engine, Entity entity, const std::string &modelPath, const std::string &file);

void drawSharedClips(Engine &engine, Entity entity, const std::string &modelPath, const MeshAnimation &animation);
