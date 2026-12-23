// Skinned models: a vertex goes with up to four joints of its instance's pose, the first of which is `first`. A macro,
// as a buffer cannot be passed to a function.

#define jointsOf(list, first, skin)                                                                                    \
  (list.at[(first) + int(skin.joints.x)] * skin.weights.x + list.at[(first) + int(skin.joints.y)] * skin.weights.y +   \
   list.at[(first) + int(skin.joints.z)] * skin.weights.z + list.at[(first) + int(skin.joints.w)] * skin.weights.w)
