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

  // Sea surface (params.w = 1): our own water, no texture. inUV is the
  // world position / 8 (texgen); params.y is the time in seconds. A few
  // travelling sine waves give a height field whose slope lights the surface;
  // the crests catch a sun highlight.
  if (pc.params.w > 0.5)
  {
    vec2 p = inUV * 8.0;
    float t = pc.params.y;
    const vec2 d1 = vec2(0.35, 0.10), d2 = vec2(-0.12, 0.27), d3 = vec2(0.45, 0.42), d4 = vec2(1.10, -0.70);
    float a1 = dot(p, d1) + t * 1.1, a2 = dot(p, d2) - t * 0.9, a3 = dot(p, d3) + t * 1.7, a4 = dot(p, d4) - t * 2.3;
    vec2 g = d1 * (0.50 * cos(a1)) + d2 * (0.50 * cos(a2)) + d3 * (0.25 * cos(a3)) + d4 * (0.10 * cos(a4));
    vec3 n = normalize(vec3(-g * 0.9, 1.0));
    const vec3 L = vec3(0.32, 0.40, 0.86);
    const vec3 H = vec3(0.17, 0.21, 0.96);   // normalize(L + up)
    float diffuse = 0.70 + 0.30 * max(dot(n, L), 0.0);
    float sparkle = pow(max(dot(n, H), 0.0), 96.0) * 0.55;
    float shallow = clamp(1.0 - inColor.a, 0.0, 1.0);
    vec3 deep = vec3(0.04, 0.20, 0.28), near = vec3(0.10, 0.40, 0.42);
    c.rgb = mix(deep, near, shallow) * diffuse + vec3(sparkle);
    c.a = mix(0.85, 0.45, shallow) * pc.color.a;
  }

  int at = int(pc.params.x);                  // GS_ALPHATEST_*
  if (at == 1 && !(c.a > 0.0)) discard;
  if (at == 2 && !(c.a < 0.5)) discard;
  if (at == 3 && !(c.a >= 0.5)) discard;
  if (at == 4 && !(c.a >= 0.25)) discard;
  if (at == 5 && !(c.a >= pc.params.y)) discard;   // material alpha reference
  c.rgb = mix(pc.fogColor.rgb, c.rgb, inFog);
  outColor = c;
}
