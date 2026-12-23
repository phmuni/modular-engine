#include "systems/editor/sharedClips.h"
#include "components/model.h"
#include "foundation/core/config.h"
#include "foundation/core/engine.h"
#include "foundation/core/logger.h"
#include "foundation/ecs/systemManager.h"
#include "rendering/resources/mesh.h"
#include "rendering/resources/modelExtract.h"
#include "systems/resourceSystem.h"
#include <imgui/imgui.h>
#include <iterator>

ClipSharing::Options withBone(ClipSharing::Options options, const std::string &bone, const std::string &target,
                              bool automatic) {
  if (automatic)
    options.bones.erase(bone);
  else {
    for (auto it = options.bones.begin(); it != options.bones.end();) // one bone is one other's
      it = !target.empty() && it->second == target ? options.bones.erase(it) : std::next(it);
    options.bones[bone] = target;
  }
  return options;
}

bool shareClips(Engine &engine, Entity entity, const std::string &modelPath, const std::string &file,
                const ClipSharing::Options *options) {
  ClipSharing::Options given = options ? *options : ClipSharing::Options();
  std::string asked = file;
  const Model *model = engine.tryGet<Model>(entity);
  const MeshAnimation *animation =
      model ? engine.getSystemManager().getSystem<ResourceSystem>().getMesh(model->meshHandle).getAnimation() : nullptr;
  if (animation && !options)
    for (const ClipSharing::Source &shared : animation->sharedFrom)
      if (shared.path == EngineConfig::resolveAsset(file)) {
        given = shared.options;
        asked = shared.file;
      }
  if (!engine.addAnimationClips(entity, asked, given))
    return false;
  if (!setModelAnimation(modelPath, asked, true, given))
    LOG_W("[Editor] could not write %s.import.json", modelPath.c_str());
  return true;
}

bool unshareClips(Engine &engine, Entity entity, const std::string &modelPath, const std::string &file) {
  engine.removeAnimationClips(entity, file);
  // The import file may spell the same path another way
  bool written = true;
  const std::string path = EngineConfig::resolveAsset(file);
  for (const ModelAnimation &noted : readModelAnimations(modelPath))
    if (EngineConfig::resolveAsset(noted.file) == path)
      written = setModelAnimation(modelPath, noted.file, false) && written;
  if (!written)
    LOG_W("[Editor] could not write %s.import.json", modelPath.c_str());
  return written;
}

void drawSharedClips(Engine &engine, Entity entity, const std::string &modelPath, const MeshAnimation &animation) {
  using ClipSharing::Match;
  // Applied after the drawing: it changes what is being drawn
  std::string changed, removed;
  ClipSharing::Options options;
  for (const ClipSharing::Source &shared : animation.sharedFrom) {
    ImGui::PushID(shared.path.c_str());
    int found = 0;
    for (const ClipSharing::Bone &bone : shared.bones)
      found += bone.match != Match::None;
    const bool open =
        ImGui::TreeNodeEx("##shared", ImGuiTreeNodeFlags_SpanAvailWidth, "+ %s (%d clips, %d of %d bones)",
                          shared.file.substr(shared.file.rfind('/') + 1).c_str(), static_cast<int>(shared.clips.size()),
                          found, static_cast<int>(shared.bones.size()));
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Open to see which bone of this model each of the file's is, and to correct them");
    if (ImGui::BeginPopupContextItem("##sharedMenu")) {
      if (ImGui::MenuItem("Remove its clips"))
        removed = shared.file;
      ImGui::EndPopup();
    }
    if (open) {
      if (ImGui::SmallButton("Remove its clips"))
        removed = shared.file;
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip(
            "Takes these clips out of the model, and the file out of its .import.json (the file itself stays)");
      if (ImGui::BeginTable("bones", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY,
                            ImVec2(0.0f, ImGui::GetTextLineHeightWithSpacing() * 12.0f))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Its bone");
        ImGui::TableSetupColumn("This model's");
        ImGui::TableHeadersRow();
        for (size_t i = 0; i < shared.bones.size(); ++i) {
          const ClipSharing::Bone &bone = shared.bones[i];
          ImGui::PushID(static_cast<int>(i));
          ImGui::TableNextRow();
          ImGui::TableNextColumn();
          ImGui::AlignTextToFramePadding();
          ImGui::TextUnformatted(bone.source.c_str());
          ImGui::TableNextColumn();
          ImGui::SetNextItemWidth(-1.0f);
          const bool asked = shared.asked.count(bone.source) > 0;
          const std::string preview = (bone.target.empty() ? std::string("(none)") : bone.target) + (asked ? " *" : "");
          if (ImGui::BeginCombo("##target", preview.c_str())) {
            const auto choose = [&](const std::string &target, bool automatic) {
              changed = shared.file;
              options = withBone({shared.options.name, shared.asked}, bone.source, target, automatic);
            };
            if (ImGui::Selectable("(automatic)", !asked))
              choose("", true);
            if (ImGui::Selectable("(none)", asked && bone.target.empty()))
              choose("", false);
            ImGui::Separator();
            for (const SkeletonNode &node : animation.skeleton.nodes) {
              if (node.name.empty())
                continue;
              ImGui::PushID(&node);
              if (ImGui::Selectable(node.name.c_str(), node.name == bone.target))
                choose(node.name, false);
              ImGui::PopID();
            }
            ImGui::EndCombo();
          }
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", bone.match == Match::Name   ? "Found by its name"
                                    : bone.match == Match::Role ? "Found by its part in the body"
                                    : bone.match == Match::Map
                                        ? "Chosen here (*)"
                                        : "Not in this model: what it does reaches the bones after it");
          ImGui::PopID();
        }
        ImGui::EndTable();
      }
      ImGui::TreePop();
    }
    ImGui::PopID();
  }
  if (!removed.empty())
    unshareClips(engine, entity, modelPath, removed);
  else if (!changed.empty())
    shareClips(engine, entity, modelPath, changed, &options);
}
