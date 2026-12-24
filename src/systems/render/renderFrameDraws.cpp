// The scene's pass: the opaque parts, terrain, impostors, decals and the transparent surfaces; and the picture of what
// moved, for the temporal antialiasing. The depth prepass and the shadow maps draw with these too. See renderFrame.h.

#include "components/decal.h"
#include "components/terrain.h"
#include "foundation/profiler.h"
#include "foundation/sortKey.h"
#include "rendering/resources/material.h"
#include "systems/render/renderFrame.h"
#include <algorithm>
#include <glm/ext/matrix_transform.hpp>

// Blending parts are left to the transparent draws, even on opaque models
bool RenderSystem::Frame::isBlend(uint32_t material) {
  return resourceSystem.getMaterial(material).getAlphaMode() == AlphaMode::Blend;
}

// The cubemaps that light it are chosen by its world bounds: none in a probe's own capture (first bounce only)
shaders::Instance RenderSystem::Frame::instanceOf(const SceneModel &placed) {
  shaders::Instance instance;
  instance.model = placed.matrix;
  instance.normal = placed.normal;
  instance.firstJoint = system.m_joints.of(placed.entity);
  instance.lightmap = system.m_lightmaps.surfaceOf(placed.entity);
  if (probes)
    instance.probes = system.m_cubemaps.select(placed.center, placed.radius);
  return instance;
}

// The opaque parts the view sees, into m_opaqueRuns: once lit, and before that into the depth prepass
void RenderSystem::Frame::gatherOpaque() {
  PROFILE_SCOPE("gather opaque");
  DrawList &list = system.m_opaque;
  list.clear();
  system.m_moving.clear();
  system.m_movingBefore.clear();
  for (const SceneModel &placed : system.m_models) {
    const Model &model = *placed.model;
    const Mesh &mesh = *placed.mesh;
    if (model.opacity < kSoftOpacityEnter || system.leftOut(model))
      continue;
    if (!frustum.intersectsSphere(placed.center, placed.radius)) {
      ++system.m_culledCount;
      continue;
    }
    if (system.isOccluded(placed.entity) || system.drawnAsImpostor(model))
      continue;

    const shaders::Instance instance = instanceOf(placed);
    DrawPart part;
    part.mesh = model.meshHandle;
    part.instance = list.addInstance(instance);
    forEachDrawRange(
        mesh, model, system.drawLevel(model, mesh), !anyBlend, [&](uint32_t material) { return !isBlend(material); },
        [&](uint32_t start, uint32_t count, uint32_t handle) {
          const Material &material = resourceSystem.getMaterial(handle);
          part.surface = material.getSurface();
          part.material = handle;
          part.firstIndex = start;
          part.indexCount = count;
          // What is cut out costs most where it is drawn and then hidden: it comes last, its depth first. But a
          // surface shader cuts out what it wants.
          part.cutOut = system.m_cutOutDepthFirst && part.surface == 0 && material.getAlphaMode() == AlphaMode::Mask;
          list.addPart(part);
        });
    if (taa)
      addMotion(placed, instance);
  }
  list.place(system.m_opaqueRuns);
}

int RenderSystem::poseBefore(Entity entity) const {
  const Joints::Pose now = m_joints.poseOf(entity), before = m_beforeJoints.poseOf(entity);
  if (now.first < 0 || before.first < 0 || now.count != before.count)
    return before.first;
  const auto from = m_joints.matrices.begin() + now.first;
  const bool same = std::equal(from, from + now.count, m_beforeJoints.matrices.begin() + before.first);
  return same ? -1 : before.first;
}

// Where the model was in the last frame, if it moved since
void RenderSystem::Frame::addMotion(const SceneModel &placed, const shaders::Instance &instance) {
  const Model &model = *placed.model;
  const Mesh &mesh = *placed.mesh;
  DrawnModel &drawn = system.m_drawnModels[placed.entity];
  const bool known = drawn.frame == system.m_taa.frame() - 1 && system.m_taa.hasHistory();
  drawn.before = drawn.now;
  drawn.now = instance.model;
  drawn.frame = system.m_taa.frame();
  if (!known)
    return;
  shaders::Before before;
  before.model = drawn.before;
  if (instance.firstJoint >= 0)
    before.firstJoint = system.poseBefore(placed.entity);
  const bool moved = drawn.before != instance.model || before.firstJoint >= 0;

  DrawPart part;
  part.mesh = model.meshHandle;
  part.instance = static_cast<uint32_t>(system.m_movingBefore.size());
  bool any = false;
  forEachDrawRange(
      mesh, model, system.drawLevel(model, mesh), !anyBlend, [&](uint32_t material) { return !isBlend(material); },
      [&](uint32_t start, uint32_t count, uint32_t handle) {
        // One whose shader moves its vertices may have moved wherever it is
        const uint32_t surface = resourceSystem.getMaterial(handle).getSurface();
        const CustomShader *custom = resourceSystem.customShader(surface);
        const bool moves = custom && custom->code.hasVertex;
        if (!moved && !moves)
          return;
        part.surface = moves ? surface : 0;
        part.material = moves ? handle : 0;
        part.firstIndex = start;
        part.indexCount = count;
        system.m_moving.addPart(part);
        any = true;
      });
  if (!any)
    return;
  system.m_moving.addInstance(instance);
  system.m_movingBefore.push_back(before);
  ++system.m_movingModels;
}

void RenderSystem::Frame::drawMotion(shaders::FrameData data) {
  std::vector<uint32_t> order;
  system.m_moving.place(system.m_movingRuns, &order);
  if (order.empty())
    return;
  shaders::MotionData motion = system.m_taa.motionData();
  const gpu::Slice slice = gpu::allocate(order.size() * sizeof(shaders::Before));
  auto *placed = static_cast<shaders::Before *>(slice.data);
  for (uint32_t instance : order)
    *placed++ = system.m_movingBefore[instance];
  const uint64_t before = slice.address;
  const std::vector<glm::mat3x4> &poses = system.m_beforeJoints.matrices;
  if (!poses.empty())
    motion.beforeJoints = gpu::allocate(poses.data(), poses.size()).address;
  motion.beforeTime = system.m_beforeShaderTime;
  data.opaqueDepth = renderer.postProcess().sceneDepth();
  shaders::Draw draw;
  draw.pass = gpu::allocateValue(data);

  system.m_taa.beginMotion();
  // The back faces too: where a front one's depth is not quite what the scene shows, one close behind it answers. Left
  // out, some pixels of the edges change, no closer to the true picture.
  gpu::setCulling(false);
  const Shader *bound = nullptr;
  for (const DrawRun &run : system.m_movingRuns) {
    const Shader &shader = resourceSystem.surfaceShader(run.part.surface, SurfacePass::Motion);
    if (!shader.isValid())
      continue;
    if (&shader != bound)
      shader.use();
    bound = &shader;
    draw.instances = run.instances;
    motion.before = before + run.first * sizeof(shaders::Before);
    motion.custom = run.part.surface ? system.m_materials.of(run.part.material).params : 0;
    draw.extra = gpu::allocateValue(motion);
    renderer.drawMesh(resourceSystem.getMesh(run.part.mesh), run.part.firstIndex, run.part.indexCount, draw,
                      static_cast<int>(run.count));
  }
  system.m_taa.endMotion();
}

void RenderSystem::Frame::drawRuns(const std::vector<DrawRun> &runs, size_t from, size_t to, uint64_t pass,
                                   const RunStyle &style) {
  shaders::Draw draw;
  draw.pass = pass;
  const Shader *bound = nullptr;
  bool boundCoverage = false;
  for (size_t i = from; i < to; ++i) {
    const DrawRun &run = runs[i];
    const Material &material = resourceSystem.getMaterial(run.part.material);
    const CustomShader *custom = resourceSystem.customShader(run.part.surface);
    const bool holes = !style.keepsAll && material.getAlphaMode() == AlphaMode::Mask;
    const SurfacePass kind = holes ? style.cutOut : custom && custom->code.cutsHoles ? style.cutting : style.surface;
    const Shader &shader = resourceSystem.surfaceShader(run.part.surface, kind);
    if (!shader.isValid())
      continue;
    const bool coverage = style.coverage && (holes || (custom && custom->code.cutout));
    if (&shader != bound || coverage != boundCoverage)
      shader.use(style.blend, coverage, style.edges ? gpu::Topology::Lines : gpu::Topology::Triangles);
    bound = &shader;
    boundCoverage = coverage;

    gpu::setCulling(style.frontOnly || !material.isDoubleSided());
    const MaterialTable::Place &place = system.m_materials.of(run.part.material);
    draw.instances = run.instances;
    draw.material = place.material;
    draw.extra = place.params;
    draw.alphaCutoff = holes ? material.getAlphaCutoff() : -1.0f;
    draw.coverage = coverage;
    renderer.drawMesh(resourceSystem.getMesh(run.part.mesh), run.part.firstIndex, run.part.indexCount, draw,
                      static_cast<int>(run.count), style.edges);
  }
  gpu::setCulling(true);
}

// Into the open pass, all that is lit: opaque, the sky, then what blends over them. The pass is the HDR scene's, or one
// face of a probe's cube.
void RenderSystem::Frame::drawScene(const shaders::FrameData &data, uint64_t pass) {
  {
    PROFILE_SCOPE("opaque");
    drawOpaque(pass);
  }
  drawSky();
  drawDecals(pass);
  if (anyImpostor(true)) {
    gpu::setDepth(gpu::Compare::LessEqual, false);
    drawImpostors(pass, system.m_sceneShaders.get(SceneShader::Impostor), true, false);
    gpu::setDepth(gpu::Compare::LessEqual, true);
  }

  if (softDraws.empty() && transparentDraws.empty())
    return;
  PROFILE_SCOPE("transparent");
  shaders::FrameData over = data;
  over.ambientOcclusion = over.reflections = {}; // of what is behind them
  if (opaqueCopyWanted && prepassRan) {
    PostProcess &post = renderer.postProcess();
    over.opaqueColor = post.interruptScene();
    over.opaqueDepth = system.m_depthPrepass.depth();
    over.reflectionReach = ssr.maxDistance;
    over.reflectionThickness = ssr.thickness;
    over.reflectionRoughest = ssr.maxRoughness;
    over.reflectionIntensity = ssrWanted ? ssr.intensity : 0.0f;
    ++system.m_opaqueCopyCount;
    post.resumeScene();
  }
  const uint64_t overPass = gpu::allocateValue(over);
  drawTransparent(softDraws, overPass, true);
  drawTransparent(transparentDraws, overPass, false);
}

void RenderSystem::Frame::drawOpaque(uint64_t pass) {
  const std::vector<DrawRun> &runs = system.m_opaqueRuns;
  const size_t cutOuts = static_cast<size_t>(
      std::find_if(runs.begin(), runs.end(), [](const DrawRun &run) { return run.part.cutOut; }) - runs.begin());
  // Alpha-to-coverage smooths the edges of cut-out surfaces when there are samples to cover
  const bool coverage = !capture && renderer.getMsaa() > 1;
  RunStyle style;
  style.coverage = coverage;
  style.edges = wireframe;
  drawRuns(runs, 0, cutOuts, pass, style);
  if (!system.m_terrains.empty())
    drawTerrains(pass, system.m_sceneShaders.get(SceneShader::Terrain), eye, frustum, wireframe);

  // Their depth alone, then lit only where that is the nearest
  if (cutOuts < runs.size() && !wireframe) {
    RunStyle depth;
    depth.cutOut = SurfacePass::PrepassCutOut;
    depth.blend = gpu::Blend::Off;
    depth.coverage = coverage;
    drawRuns(runs, cutOuts, runs.size(), pass, depth);
    style.keepsAll = true;
    style.coverage = false;
    gpu::setDepth(gpu::Compare::Equal, false);
  }
  drawRuns(runs, cutOuts, runs.size(), pass, style);
  gpu::setDepth(gpu::Compare::LessEqual, true);

  if (anyImpostor(false))
    drawImpostors(pass, system.m_sceneShaders.get(SceneShader::Impostor), false, coverage);
}

void RenderSystem::Frame::drawTerrains(uint64_t pass, const Shader &shader, const glm::vec3 &from, const Frustum &seen,
                                       bool edges) {
  if (!shader.isValid())
    return;
  shader.use(gpu::Blend::None, false, edges ? gpu::Topology::Lines : gpu::Topology::Triangles);
  shaders::Draw draw;
  draw.pass = pass;
  system.m_terrains.draw(renderer, componentManager, {from, seen.planes, seen.count, system.terrainDetail(), edges},
                         draw);
}

void RenderSystem::Frame::drawDecals(uint64_t pass) {
  if (capture || system.m_decals.batches().empty())
    return;
  PROFILE_SCOPE("decals");
  shaders::Draw draw;
  draw.pass = pass;
  draw.extra = system.m_decals.vertexAddress();
  gpu::setDepth(gpu::Compare::LessEqual, false);
  for (const Decals::Batch &batch : system.m_decals.batches()) {
    const auto *transform = componentManager.tryGet<Transform>(batch.entity);
    auto *model = componentManager.tryGet<Model>(batch.entity);
    const bool ground = componentManager.has<Terrain>(batch.entity);
    if (!transform || (!model && !ground) || isHidden(componentManager, batch.entity) ||
        system.isOccluded(batch.entity) ||
        (model && !ground &&
         (system.leftOut(*model) || system.drawnAsImpostor(*model) || model->opacity < kSoftOpacityEnter)))
      continue;
    shaders::Instance instance;
    if (ground) {
      instance.model = glm::translate(glm::mat4(1.0f), transform->position);
    } else {
      SceneModel placed;
      placed.place(batch.entity, *model, resourceSystem.getMesh(model->meshHandle), *transform);
      instance = instanceOf(placed);
      if (!batch.skinned)
        instance.firstJoint = -1;
    }
    // On an animated model: wherever the bones took it, it is drawn when the model is
    const glm::vec3 center = glm::vec3(instance.model * glm::vec4(batch.center, 1.0f));
    if (batch.skinned ? instance.firstJoint < 0
                      : !frustum.intersectsSphere(center, batch.radius * maxScaleOf(instance.model)))
      continue;

    const bool multiply = batch.blend == DecalBlend::Multiply;
    const Shader &shader = system.m_sceneShaders.get(multiply ? SceneShader::DecalMultiply : SceneShader::Decal);
    if (!shader.isValid())
      continue;
    shader.use(multiply ? gpu::Blend::Multiply : gpu::Blend::Alpha);
    shaders::MaterialData material;
    material.diffuse = batch.texture;
    material.normal = batch.normalMap;
    material.roughness = batch.roughness;
    material.metallic = batch.metallic;
    material.flags = (batch.normalMap ? shaders::kHasNormalMap : 0) | (batch.bothSides ? shaders::kDoubleSided : 0);
    draw.instances = gpu::allocateValue(instance);
    draw.material = gpu::allocateValue(material);
    gpu::setCulling(!batch.bothSides);
    gpu::push(draw);
    gpu::draw(static_cast<uint32_t>(batch.count), 1, static_cast<uint32_t>(batch.first));
    renderer.countDraw(0, batch.count / 3);
  }
  gpu::setDepth(gpu::Compare::LessEqual, true);
  gpu::setCulling(true);
}

bool RenderSystem::Frame::anyImpostor(bool fading) const {
  return !capture && std::any_of(system.m_impostorModels.begin(), system.m_impostorModels.end(),
                                 [&](const ImpostorModel &each) { return fading == (each.fade < kSolidFade); });
}

// Far models, as pictures of themselves; or, with `fading`, those that still let their mesh through (impostorFade)
void RenderSystem::Frame::drawImpostors(uint64_t pass, const Shader &shader, bool fading, bool coverage) {
  if (!shader.isValid())
    return;
  shader.use(fading ? gpu::Blend::Alpha : gpu::Blend::None, coverage, gpu::Topology::TriangleStrip);
  gpu::setCulling(false);
  shaders::Draw draw;
  draw.pass = pass;
  draw.alphaCutoff = 0.5f;
  draw.coverage = coverage;

  std::vector<shaders::Instance> instances;
  const Impostors::Atlas *atlas = nullptr;
  int fade = kFadeSteps;
  const auto flush = [&] {
    if (instances.empty())
      return;
    Impostors::describe(*atlas, draw);
    draw.instances = gpu::allocate(instances.data(), instances.size()).address;
    draw.opacity = std::min(static_cast<float>(fade) / kSolidFade, 1.0f);
    gpu::push(draw);
    gpu::draw(4, static_cast<uint32_t>(instances.size()));
    renderer.countDraw(static_cast<int>(instances.size()), 2 * static_cast<int>(instances.size()));
    instances.clear();
  };
  for (const ImpostorModel &each : system.m_impostorModels) { // (by atlas, then by fade)
    if (fading != (each.fade < kSolidFade))
      continue;
    if (system.isOccluded(each.source->entity) || !frustum.intersectsSphere(each.source->center, each.source->radius))
      continue;
    if (each.atlas != atlas || (fading && each.fade != fade))
      flush();
    atlas = each.atlas;
    fade = each.fade;
    instances.push_back(instanceOf(*each.source));
    instances.back().lightmap = Lightmaps::kNone;
  }
  flush();
  gpu::setCulling(true);
}

bool RenderSystem::alwaysRefracts(ResourceSystem &resourceSystem, const Material &material, bool ownShader) {
  if (material.getAlphaMode() == AlphaMode::Mask)
    return false; // the cut-out variant does not read what is behind it
  const CustomShader *custom = resourceSystem.customShader(material.getSurface());
  return ownShader && custom && custom->code.hasSurface ? custom->code.refracts : material.getRefraction() > 0.0f;
}

bool RenderSystem::Frame::wantsRefraction(uint32_t handle) {
  const Material &material = resourceSystem.getMaterial(handle);
  const CustomShader *custom = resourceSystem.customShader(material.getSurface());
  return material.getRefraction() > 0.0f || (custom && custom->code.usesRefraction);
}

bool RenderSystem::Frame::wantsReflections(uint32_t handle) {
  if (!ssrWanted)
    return false;
  const Material &material = resourceSystem.getMaterial(handle);
  const CustomShader *custom = resourceSystem.customShader(material.getSurface());
  return material.screenReflections() && !material.isUnlit() && (!custom || custom->code.screenReflections);
}

// Models that are nearly solid, or fading over their impostors, write depth; the rest only blend
void RenderSystem::Frame::gatherTransparent() {
  PROFILE_SCOPE("gather transparent");
  softDraws.clear();
  transparentDraws.clear();
  transparentInstances.clear();
  opaqueCopyWanted = refractionWanted = false;
  for (const SceneModel &placed : system.m_models) {
    const Model &model = *placed.model;
    const Mesh &mesh = *placed.mesh;
    const int impostor = system.impostorFade(model);
    const bool fading = impostor >= kSolidFade && impostor < kFadeSteps; // out, over its impostor
    const bool transparentModel = fading || model.opacity < kSoftOpacityEnter;
    if ((!transparentModel && !anyBlend) || system.leftOut(model))
      continue;
    // Transparent models draw every part here; opaque models only their blending parts
    if (!transparentModel && std::none_of(model.materialHandles.begin(), model.materialHandles.end(),
                                          [&](uint32_t material) { return isBlend(material); }))
      continue;
    if (!frustum.intersectsSphere(placed.center, placed.radius)) {
      if (model.opacity < kSoftOpacityEnter) // the others are among the opaque ones too
        ++system.m_culledCount;
      continue;
    }
    if (system.isOccluded(placed.entity))
      continue;

    TransparentDraw draw;
    draw.distance = glm::length(camera.position - glm::vec3(placed.matrix[3]));
    draw.opacity = fading ? 2.0f * (1.0f - model.impostorFade) : model.opacity;
    draw.part.mesh = model.meshHandle;
    draw.part.instance = static_cast<uint32_t>(transparentInstances.size());
    transparentInstances.push_back(instanceOf(placed));
    auto &draws = fading || (transparentModel && model.opacity >= kSoftOpacityExit) ? softDraws : transparentDraws;
    forEachDrawRange(
        mesh, model, system.drawLevel(model, mesh), transparentModel,
        [&](uint32_t material) { return transparentModel || isBlend(material); },
        [&](uint32_t start, uint32_t count, uint32_t material) {
          draw.part.surface = resourceSystem.getMaterial(material).getSurface();
          draw.part.material = material;
          draw.part.firstIndex = start;
          draw.part.indexCount = count;
          draws.push_back(draw);
          if (!capture) {
            refractionWanted = refractionWanted || wantsRefraction(material);
            opaqueCopyWanted = opaqueCopyWanted || refractionWanted || wantsReflections(material);
          }
        });
  }
}

// From the farthest to the nearest; those next to each other that are alike go out together
void RenderSystem::Frame::drawTransparent(std::vector<TransparentDraw> &draws, uint64_t pass, bool writesDepth) {
  if (draws.empty())
    return;
  std::stable_sort(draws.begin(), draws.end(), [](const TransparentDraw &a, const TransparentDraw &b) {
    return sortKey(a.distance) > sortKey(b.distance);
  });
  const gpu::Slice slice = gpu::allocate(draws.size() * sizeof(shaders::Instance));
  auto *placed = static_cast<shaders::Instance *>(slice.data);
  if (!placed)
    return;
  for (size_t i = 0; i < draws.size(); ++i)
    placed[i] = transparentInstances[draws[i].part.instance];

  shaders::Draw draw;
  draw.pass = pass;
  gpu::setDepth(gpu::Compare::LessEqual, writesDepth);
  const Shader *bound = nullptr;
  gpu::Blend boundBlend = gpu::Blend::Alpha;
  for (size_t i = 0, end; i < draws.size(); i = end) {
    const TransparentDraw &first = draws[i];
    end = i + 1;
    while (end < draws.size() && draws[end].part.alike() == first.part.alike() && draws[end].opacity == first.opacity)
      ++end;
    const Material &material = resourceSystem.getMaterial(first.part.material);
    const bool holes = material.getAlphaMode() == AlphaMode::Mask;
    const Shader &shader =
        resourceSystem.surfaceShader(first.part.surface, holes ? SurfacePass::LitCutOut : SurfacePass::Transparent);
    if (!shader.isValid())
      continue;
    // One that refracts has what is behind it in its own color already (surface.frag). Blending it all the same would
    // have a tile-based GPU light every sample of a pixel instead of the pixel.
    const bool own = &shader != &resourceSystem.surfaceShader(0, SurfacePass::Transparent);
    const bool whole = opaqueCopyWanted && prepassRan && alwaysRefracts(resourceSystem, material, own);
    const gpu::Blend blend = whole ? gpu::Blend::None : gpu::Blend::Alpha;
    if (&shader != bound || blend != boundBlend)
      shader.use(blend, false, wireframe ? gpu::Topology::Lines : gpu::Topology::Triangles);
    bound = &shader;
    boundBlend = blend;
    gpu::setCulling(!material.isDoubleSided());
    const MaterialTable::Place &place = system.m_materials.of(first.part.material);
    draw.instances = slice.address + i * sizeof(shaders::Instance);
    draw.material = place.material;
    draw.extra = place.params;
    draw.opacity = first.opacity;
    draw.alphaCutoff = holes ? material.getAlphaCutoff() : -1.0f;
    renderer.drawMesh(resourceSystem.getMesh(first.part.mesh), first.part.firstIndex, first.part.indexCount, draw,
                      static_cast<int>(end - i), wireframe);
  }
  gpu::setCulling(true);
  gpu::setDepth(gpu::Compare::LessEqual, true);
}

// The edges of a mesh are made the first time they are asked for, from what the GPU has: not once a pass is open
void RenderSystem::Frame::prepareEdges() {
  for (const DrawRun &run : system.m_opaqueRuns)
    resourceSystem.getMesh(run.part.mesh).edgeBuffer();
  for (const std::vector<TransparentDraw> *draws : {&softDraws, &transparentDraws})
    for (const TransparentDraw &draw : *draws)
      resourceSystem.getMesh(draw.part.mesh).edgeBuffer();
}
