// Native 3D path, stage 1: textured meshes in the engine's vertex formats.
// Attributes a format lacks come from a constant default (white, uv 0).
#version 450

layout(push_constant) uniform Push {
  mat4 mvp;      // world * view * projection, row-vector convention (v * M), used as-is
  vec4 params;   // x: alpha test mode (GS_ALPHATEST_*), y: unused, z: texgen on, w: unused
  vec4 color;    // constant colour (object / material)
  vec4 texGenS;  // with params.z = 1: u = dot(texGenS, (pos, 1)) (Crytek's ObjectLinear texgen)
  vec4 texGenT;  //                    v = dot(texGenT, (pos, 1))
} pc;

layout(location = 0) in vec3 inPos;
layout(location = 1) in vec4 inColor;   // D3DCOLOR, read as B8G8R8A8_UNORM
layout(location = 2) in vec2 inUV;

layout(location = 0) out vec4 outColor;
layout(location = 1) out vec2 outUV;

void main()
{
  gl_Position = pc.mvp * vec4(inPos, 1.0);
  outColor = inColor * pc.color;
  outUV = inUV;
  if (pc.params.z > 0.5)
    outUV = vec2(dot(pc.texGenS, vec4(inPos, 1.0)), dot(pc.texGenT, vec4(inPos, 1.0)));
}
