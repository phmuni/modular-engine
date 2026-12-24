// The textures a compute shader writes, of the same table (textures.glsl)

#include "textures.glsl"

layout(set = 0, binding = 1) uniform writeonly image2D images2D[];
#define image2DOf(t) images2D[(t).id]
