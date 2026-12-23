// A far model as one quad facing the camera, painted from pictures of the model (see impostors.h)

struct ImpostorBox {
  vec3 center; // the model's box, and half its size
  vec3 extent;
};
layout(buffer_reference, scalar) readonly buffer ImpostorBoxes { ImpostorBox data; };
#define box ImpostorBoxes(draw.extra).data

layout(location = 0) VARYING vec3 vRay;            // from the camera to this point, in the model's space
layout(location = 1) flat VARYING vec3 vEye;       // the camera, from the box's middle
layout(location = 2) flat VARYING vec4 vViews[3];  // the pictures blended: where each was taken from, and its number
layout(location = 5) flat VARYING vec3 vWeights;
layout(location = 6) flat VARYING int vInstance;
