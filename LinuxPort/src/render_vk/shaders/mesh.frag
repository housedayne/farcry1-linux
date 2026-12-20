#version 450

layout(push_constant) uniform Push {
  mat4 mvp;
  vec4 params;
  vec4 color;
  vec4 texGenS;  // with params.z = 1: u = dot(texGenS, (pos, 1)) (Crytek's ObjectLinear texgen)
  vec4 texGenT;  //                    v = dot(texGenT, (pos, 1))
  vec4 fogColor;
  vec4 fogParams; // x: start, y: end, z: on (linear fog on view depth)
} pc;

layout(set = 0, binding = 0) uniform sampler2D diffuseTex;

layout(location = 0) in vec4 inColor;
layout(location = 1) in vec2 inUV;
layout(location = 2) in float inFog;
layout(location = 0) out vec4 outColor;

void main()
{
  vec4 c = texture(diffuseTex, inUV) * inColor;

  int at = int(pc.params.x);                  // GS_ALPHATEST_*
  if (at == 1 && !(c.a > 0.0)) discard;
  if (at == 2 && !(c.a < 0.5)) discard;
  if (at == 3 && !(c.a >= 0.5)) discard;
  if (at == 4 && !(c.a >= 0.25)) discard;
  if (at == 5 && !(c.a >= pc.params.y)) discard;   // material alpha reference
  c.rgb = mix(pc.fogColor.rgb, c.rgb, inFog);
  outColor = c;
}
