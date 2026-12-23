// A material's own surface() applied to what its textures say. Gives how much of the pixel its cuts leave.

float customLook(inout Look look, vec3 toEye, bool softCuts) {
  time = frame.time;
  cutsSoftly = softCuts;
#ifdef CUSTOM_HAS_PARAMS
  params = CustomParams(draw.extra).data;
#endif
#ifdef CUSTOM_HAS_SURFACE
  Surface custom = Surface(look.color, look.alpha, vec3(0.0), look.metallic, look.roughness, look.occlusion,
                           look.refraction, look.normal, look.uv, look.at, toEye);
  surface(custom);
  look.color = custom.albedo;
  look.alpha = custom.alpha;
  look.emission += toLinear(frame.gammaCorrect, custom.emission);
  look.metallic = clamp(custom.metallic, 0.0, 1.0);
  look.roughness = clamp(custom.roughness, 0.0, 1.0);
  look.occlusion = clamp(custom.occlusion, 0.0, 1.0);
  look.refraction = clamp(custom.refraction, 0.0, 1.0);
  look.normal = normalize(custom.normal);
#endif
  return cutCoverage;
}
