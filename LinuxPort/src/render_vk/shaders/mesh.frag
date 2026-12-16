#version 450

layout(push_constant) uniform Push {
  mat4 mvp;
  vec4 params;
  vec4 color;
} pc;

layout(set = 0, binding = 0) uniform sampler2D diffuseTex;

layout(location = 0) in vec4 inColor;
layout(location = 1) in vec2 inUV;
layout(location = 0) out vec4 outColor;

void main()
{
  vec4 c = texture(diffuseTex, inUV) * inColor;

  int at = int(pc.params.x);                  // GS_ALPHATEST_*
  if (at == 1 && !(c.a > 0.0)) discard;
  if (at == 2 && !(c.a < 0.5)) discard;
  if (at == 3 && !(c.a >= 0.5)) discard;
  if (at == 4 && !(c.a >= 0.25)) discard;
  outColor = c;
}
