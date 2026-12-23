// The numbers lighting is computed in: 16 bits where the GPU has them, which is most of the cost of a light. Positions,
// distances and texture coordinates stay in 32.

#ifdef HALF_FLOATS
#define half float16_t
#define half2 f16vec2
#define half3 f16vec3
#define half4 f16vec4
#else
#define half float
#define half2 vec2
#define half3 vec3
#define half4 vec4
#endif

const float PI = 3.14159265359;
