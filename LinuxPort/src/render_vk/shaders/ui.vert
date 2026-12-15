// Fixed-function stand-in for the D3D9 2D path (VERTEX_FORMAT_P3F_COL4UB_TEX2F).
#version 450

layout(push_constant) uniform Push {
  mat4 mvp;      // the engine's row-vector matrix, used as-is (v * M)
  vec4 params;   // x: alpha test mode, y: colour op, z,w: unused
} pc;

layout(location = 0) in vec3 inPos;
layout(location = 1) in vec4 inColor;   // D3DCOLOR, read as B8G8R8A8_UNORM
layout(location = 2) in vec2 inUV;

layout(location = 0) out vec4 outColor;
layout(location = 1) out vec2 outUV;

void main()
{
  gl_Position = pc.mvp * vec4(inPos, 1.0);
  outColor = inColor;
  outUV = inUV;
}
