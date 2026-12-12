-- Enables TAAU (TAA at render scale 0.67) for tools/regression.py's "scene-taau" case and TAAU benchmarks.
function onStart()
  engine.setTaa(true)
  engine.setRenderScale(0.67)
end
