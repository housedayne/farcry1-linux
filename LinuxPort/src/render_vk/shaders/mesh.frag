#version 450

#extension GL_GOOGLE_include_directive : require
#include "mesh_common.glsl"

layout(set = 0, binding = 0) uniform sampler2D diffuseTex;
layout(set = 0, binding = 1) uniform sampler2D lightmapTex;
layout(set = 0, binding = 3) uniform sampler2D bumpTex;
layout(set = 0, binding = 4) uniform sampler2DShadow shadowMap;
layout(set = 0, binding = 5) uniform sampler2D terrainLayer2;
layout(set = 0, binding = 6, std140) uniform Terrain {
  vec4 layerS[3];
  vec4 layerT[3];
  vec4 params;    // x: layers, y: fade distance (0: none)
  vec4 camera;
} tr;

layout(location = 0) in vec4 inColor;
layout(location = 1) in vec2 inUV;
layout(location = 2) in float inFog;
layout(location = 3) in vec3 inWorldPos;
layout(location = 4) in vec3 inWorldN;
layout(location = 5) in vec2 inLMUV;
layout(location = 6) in vec3 inWorldT;
layout(location = 7) in vec3 inWorldB;

// Sun visibility from the shadow map: 1 lit, 0 shadowed; four filtered
// taps, faded out towards the edge of the covered area.
float SunVisibility()
{
  if (fr.shadowParams.x < 0.5)
    return 1.0;
  vec4 p = fr.shadowVP * vec4(inWorldPos, 1.0);
  vec3 ndc = p.xyz / p.w;
  vec2 uv = vec2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
  if (uv.x <= 0.0 || uv.y <= 0.0 || uv.x >= 1.0 || uv.y >= 1.0 || ndc.z >= 1.0)
    return 1.0;
  float t = fr.shadowParams.y;
  float z = ndc.z - fr.shadowParams.w;
  float v = 0.25 * (texture(shadowMap, vec3(uv + vec2(-0.5, -0.5) * t, z)) +
                    texture(shadowMap, vec3(uv + vec2( 0.5, -0.5) * t, z)) +
                    texture(shadowMap, vec3(uv + vec2(-0.5,  0.5) * t, z)) +
                    texture(shadowMap, vec3(uv + vec2( 0.5,  0.5) * t, z)));
  float edge = smoothstep(0.0, 0.08, min(min(uv.x, uv.y), min(1.0 - uv.x, 1.0 - uv.y)));
  return mix(1.0, v, edge);
}

float g_SunVis = 1.0;

// Ambient plus the lights in the object's mask: directional lights (the sun)
// by the angle of the surface, point lights also fading out to their radius.
vec3 Lighting(vec3 n, bool withAmbient, bool withSun)
{
  vec3 sum = withAmbient ? pc.ambient.rgb : vec3(0.0);
  uint mask = uint(pc.light.y);
  for (int i = 0; i < 32; i++)
  {
    if (((mask >> uint(i)) & 1u) != 0u)
    {
      vec4 lp = fr.lightPos[i];
      bool directional = lp.w <= 0.0;
      if (!directional || withSun)
      {
        vec3 l;
        float att;
        if (directional)
        {
          l = lp.xyz;
          att = g_SunVis;
        }
        else
        {
          vec3 d = lp.xyz - inWorldPos;
          float dist = length(d);
          l = d / max(dist, 1e-4);
          float x = clamp(1.0 - dist / lp.w, 0.0, 1.0);
          att = x * x;
        }
        sum += fr.lightColor[i].rgb * max(dot(n, l), 0.0) * att;
      }
    }
  }
  return sum;
}
layout(location = 0) out vec4 outColor;

void main()
{
  vec4 c;
  if (pc.params.w > 3.5)
  {
    // Terrain sector (e_terrain_single_pass): the base texture scaled by the
    // vertex alpha, then up to three detail layers, each weighted by a vertex
    // colour channel (r, g, b), faded in with distance when a material layer
    // takes over near the camera, multiplied on at double strength
    vec3 base = texture(diffuseTex, inUV).rgb * inColor.a;
    int n = int(tr.params.x + 0.5);
    float fade = 1.0;
    if (tr.params.y > 0.0)
    {
      float d = min(length(tr.camera.xyz - inWorldPos) / tr.params.y, 1.0);
      d *= d;
      fade = d * d;
    }
    vec4 wp = vec4(inWorldPos, 1.0);
    if (n > 0)
    {
      vec3 d = texture(lightmapTex, vec2(dot(tr.layerS[0], wp), dot(tr.layerT[0], wp))).rgb;
      base *= mix(vec3(0.5), d, inColor.r * fade) * 2.0;
    }
    if (n > 1)
    {
      vec3 d = texture(bumpTex, vec2(dot(tr.layerS[1], wp), dot(tr.layerT[1], wp))).rgb;
      base *= mix(vec3(0.5), d, inColor.g * fade) * 2.0;
    }
    if (n > 2)
    {
      vec3 d = texture(terrainLayer2, vec2(dot(tr.layerS[2], wp), dot(tr.layerT[2], wp))).rgb;
      base *= mix(vec3(0.5), d, inColor.b * fade) * 2.0;
    }
    c = vec4(base, 1.0);
  }
  else if (pc.params.w > 2.5)
  {
    // Beach foam (TerrainWaterBeach): the "wave1" band slides up and back
    // along the shore on a slow sine (translate amp 0.25, scale 2 +- 0.9,
    // 0.1 Hz, the scale lagging a little behind), edges clamped.
    float t = fr.fogParams.w;
    float shift = 0.25 * sin(6.2832 * 0.1 * t);
    float scale = 2.0 + 0.9 * sin(6.2832 * (0.1 * t + 0.15));
    vec2 uv = vec2(inUV.x, (inUV.y - 0.5) * scale + 0.5 + shift);
    c = texture(diffuseTex, uv) * inColor;
    if (uv.y < 0.0 || uv.y > 1.0)
      c.a = 0.0;
  }
  else
    c = texture(diffuseTex, inUV) * inColor;
  int lightMode = int(pc.light.x + 0.5);
  bool receives = (int(pc.ambient.w + 0.5) & 2) != 0;
  if (receives)
    g_SunVis = SunVisibility();
  if (lightMode == 2)
  {
    // The lightmap holds the static lights, the sun included (compared with
    // the D3D9 renderer); the object's ambient and its dynamic point lights
    // (muzzle flashes, lamps) are added on top, as the D3D9 lightmap
    // techniques do unless told otherwise (LMNoAmbient, LMIgnoreLights).
    vec3 lm = texture(lightmapTex, inLMUV).rgb * pc.light.w + pc.ambient.rgb;
    float nl = length(inWorldN);
    if (nl > 1e-4)
      lm += Lighting(inWorldN / nl, false, false);
    c.rgb *= lm;
  }
  else if (lightMode == 1)
  {
    float nl = length(inWorldN);
    if (nl > 1e-4)
    {
      vec3 n = inWorldN / nl;
      // normal map (ambient.w = 1): tangent-space normal, 0..1 -> -1..1
      if ((int(pc.ambient.w + 0.5) & 1) != 0 && length(inWorldT) > 1e-4 && length(inWorldB) > 1e-4)
      {
        vec3 tn = texture(bumpTex, inUV).xyz * 2.0 - 1.0;
        vec3 pn = normalize(inWorldT) * tn.x + normalize(inWorldB) * tn.y + n * tn.z;
        if (dot(pn, pn) > 1e-6)
          n = normalize(pn);
      }
      c.rgb *= Lighting(n, true, true);
    }
    else
      c.rgb *= pc.ambient.rgb + fr.lightColor[0].rgb * 0.5;
  }

  // Terrain detail layer (params.w = 2): fades to neutral grey with
  // distance (params.y) and by the vertex alpha, blended DST_COLOR SRC_COLOR
  if (pc.params.w > 1.5 && pc.params.w < 2.5)
  {
    float viewDist = 1.0 / gl_FragCoord.w;
    float k = inColor.a * clamp(1.0 - viewDist / pc.params.y, 0.0, 1.0);
    vec3 d = texture(diffuseTex, inUV).rgb;
    outColor = vec4(mix(vec3(0.5), d, k), 1.0);
    return;
  }
  // Sea surface (params.w = 1): our own water, no texture. inUV is the
  // world position / 8 (texgen); params.y is the time in seconds. A few
  // travelling sine waves give a height field whose slope lights the surface;
  // the crests catch a sun highlight.
  if (pc.params.w > 0.5 && pc.params.w < 1.5)
  {
    vec2 p = inUV * 8.0;
    float t = fr.fogParams.w;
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
  // the ground (its lighting is baked into its texture): a shadow
  // from a moving or growing caster takes away part of what is there
  if (receives && lightMode == 0)
    c.rgb *= mix(1.0 - fr.shadowParams.z, 1.0, g_SunVis);
  c.rgb = mix(fr.fogColor.rgb, c.rgb, inFog);
  outColor = c;
}
