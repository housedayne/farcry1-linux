// Shared by mesh.vert and mesh.frag: per-draw push constants and per-frame data.
layout(push_constant) uniform Push {
  mat4 mvp;       // world * view * projection, row-vector convention (v * M), used as-is
  mat4 world;     // object -> world
  vec4 params;    // x: alpha test (GS_ALPHATEST_*), y: alpha ref, z: texgen on, w: sea surface
  vec4 color;     // constant colour (object / material)
  vec4 texGenS;   // with params.z = 1: u = dot(texGenS, (pos, 1)) (Crytek's ObjectLinear texgen)
  vec4 texGenT;   //                    v = dot(texGenT, (pos, 1))
  vec4 light;     // x: 0 unlit, 1 lights, 2 lightmap; y: light mask; z: fog on; w: lightmap scale
  vec4 ambient;
} pc;

layout(set = 0, binding = 2, std140) uniform Frame {
  vec4 fogColor;
  vec4 fogParams;      // start, end, unused, time (seconds)
  vec4 lightPos[32];   // xyz, radius (0: directional; xyz = direction towards the light)
  vec4 lightColor[32];
  mat4 shadowVP;       // world -> shadow map clip space (row-vector convention, used as-is)
  vec4 shadowParams;   // on, texel size, strength, depth bias
} fr;
