// Native 3D path: meshes in the engine's vertex formats. Attributes a format
// lacks come from a constant default (white, uv 0, normal 0 = unlit).
#version 450
#extension GL_GOOGLE_include_directive : require
#include "mesh_common.glsl"

layout(location = 0) in vec3 inPos;
layout(location = 1) in vec4 inColor;   // D3DCOLOR, read as B8G8R8A8_UNORM
layout(location = 2) in vec2 inUV;
layout(location = 3) in vec3 inNormal;
layout(location = 4) in vec2 inLMUV;
layout(location = 5) in vec3 inTangent;
layout(location = 6) in vec3 inBinormal;

layout(location = 0) out vec4 outColor;
layout(location = 1) out vec2 outUV;
layout(location = 2) out float outFog;   // 1: no fog, 0: all fog
layout(location = 3) out vec3 outWorldPos;
layout(location = 4) out vec3 outWorldN;
layout(location = 5) out vec2 outLMUV;
layout(location = 6) out vec3 outWorldT;
layout(location = 7) out vec3 outWorldB;

void main()
{
  gl_Position = pc.mvp * vec4(inPos, 1.0);
  outColor = inColor * pc.color;
  outUV = inUV;
  if (pc.params.z > 0.5)
    outUV = vec2(dot(pc.texGenS, vec4(inPos, 1.0)), dot(pc.texGenT, vec4(inPos, 1.0)));
  outFog = 1.0;
  if (pc.light.z > 0.5)
    outFog = clamp((fr.fogParams.y - gl_Position.w) / (fr.fogParams.y - fr.fogParams.x), 0.0, 1.0);
  // row-vector convention: world-space = (pos, 1) * world
  outWorldPos = (pc.world * vec4(inPos, 1.0)).xyz;
  outWorldN = (pc.world * vec4(inNormal, 0.0)).xyz;
  outLMUV = inLMUV;
  outWorldT = (pc.world * vec4(inTangent, 0.0)).xyz;
  outWorldB = (pc.world * vec4(inBinormal, 0.0)).xyz;
}
