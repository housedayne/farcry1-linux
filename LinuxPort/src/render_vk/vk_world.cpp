// Vulkan renderer: the 3D world.
//
// The native renderer keeps Crytek's engine side (shader scripts, materials,
// meshes, the render item lists the 3D engine fills every frame) and replaces
// the drawing: instead of Crytek's per-effect D3D9 code it walks the render
// item lists itself and draws them with its own shaders.
//
// Stage 1 (this file): geometry mirrored on the GPU, the camera, the walk of
// the render item lists, and textured meshes (CREOcLeaf) with the material's
// diffuse texture, blending, alpha test, culling and depth. Lighting, terrain
// detail, sky, water, particles, shadows and post effects come in later
// stages.
#include "vk_renderer.h"

#include <string.h>
#include <math.h>
#include <algorithm>
#include <map>
#include <string>

#include "CREOcLeaf.h"
#include <ICryAnimation.h>
#include <CRESky.h>
#include <CREScreenProcess.h>
#include <RendElements/CREScreenCommon.h>
#include <RendElements/CREClientPoly.h>
#include <I3DEngine.h>
#include "mesh_vert.h"
#include "post_vert.h"
#include "aa_frag.h"
#include "mesh_frag.h"

using vk::Mat4;

// ---------------------------------------------------------------------------
// Matrices

Mat4 Mat4::PerspectiveFovRH(float fovy, float aspect, float zn, float zf)
{
  // D3DXMatrixPerspectiveFovRH
  Mat4 r;
  memset(r.m, 0, sizeof(r.m));
  float ys = 1.0f / tanf(fovy * 0.5f);
  float xs = ys / aspect;
  r.m[0] = xs;
  r.m[5] = ys;
  r.m[10] = zf / (zn - zf);
  r.m[11] = -1.0f;
  r.m[14] = zn * zf / (zn - zf);
  return r;
}

static Mat4 FromMatrix44(const Matrix44 &m)
{
  Mat4 r;
  memcpy(r.m, &m, sizeof(r.m));
  return r;
}

void CVKRenderer::SetCamera(const CCamera &cam)
{
  CNULLRenderer::SetCamera(cam);   // m_cam, read by the engine side
  Matrix44 v = cam.GetVCMatrixD3D9();
  m_View3D = FromMatrix44(v);
  float fov = cam.GetFov() * cam.GetVFovRatio();
  m_Proj3D = Mat4::PerspectiveFovRH(fov, 1.0f / cam.GetProjRatio(), cam.GetZMin(), cam.GetZMax());
  m_ViewProj3D = m_View3D * m_Proj3D;
  // First-person weapon and hands (FOB_NEAREST): as in the D3D9 pipeline, a
  // narrower field of view, a 0.01..40 m range and the front tenth of the
  // depth range, so the world never cuts into them.
  Mat4 projNear = Mat4::PerspectiveFovRH(fov * 0.6666f, 1.0f / cam.GetProjRatio(), 0.01f, 40.0f);
  m_ViewProjNear = m_View3D * projNear;
}

void CVKRenderer::GetModelViewMatrix(float *mat)
{
  memcpy(mat, m_View3D.m, sizeof(m_View3D.m));
}

void CVKRenderer::GetModelViewMatrix(double *mat)
{
  for (int i = 0; i < 16; i++)
    mat[i] = m_View3D.m[i];
}

void CVKRenderer::GetProjectionMatrix(float *mat)
{
  memcpy(mat, m_Proj3D.m, sizeof(m_Proj3D.m));
}

void CVKRenderer::GetProjectionMatrix(double *mat)
{
  for (int i = 0; i < 16; i++)
    mat[i] = m_Proj3D.m[i];
}

// ---------------------------------------------------------------------------
// Shaders and materials

IShader *CVKRenderer::EF_LoadShader(const char *name, EShClass Class, int flags, uint64 nMaskGen)
{
  return m_cEF.mfForName(name, Class, flags, NULL, nMaskGen);
}

SShaderItem CVKRenderer::EF_LoadShaderItem(const char *name, EShClass Class, bool bShare, const char *templName, int flags, SInputShaderResources *Res, uint64 nMaskGen)
{
  return m_cEF.mfShaderItemForName(name, Class, bShare, templName, flags, Res, nMaskGen);
}

// ---------------------------------------------------------------------------
// Geometry arena

enum { GEOM_CHUNK_SIZE = 64 * 1024 * 1024, GEOM_ALIGN = 256 };

bool CVKRenderer::GeomAlloc(VkDeviceSize size, GeomRange &out)
{
  size = (size + GEOM_ALIGN - 1) & ~(VkDeviceSize)(GEOM_ALIGN - 1);
  for (int pass = 0; pass < 2; pass++)
  {
    for (int c = 0; c < (int)m_GeomChunks.size(); c++)
    {
      auto &fl = m_GeomChunks[c].freeList;
      for (size_t i = 0; i < fl.size(); i++)
      {
        if (fl[i].second < size)
          continue;
        out.chunk = c;
        out.offset = fl[i].first;
        out.size = size;
        fl[i].first += size;
        fl[i].second -= size;
        if (!fl[i].second)
          fl.erase(fl.begin() + i);
        return true;
      }
    }
    if (pass == 1)
      break;
    // new chunk (large meshes get one of their own size)
    GeomChunk ch;
    VkDeviceSize csize = std::max<VkDeviceSize>(GEOM_CHUNK_SIZE, size);
    VkBufferUsageFlags usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
    if (!CreateBuffer(ch.buf, csize, usage, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) &&
        !CreateBuffer(ch.buf, csize, usage, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))
    {
      iLog->LogError("Vulkan: out of memory for geometry (%llu bytes)", (unsigned long long)csize);
      return false;
    }
    ch.freeList.push_back({0, csize});
    m_GeomChunks.push_back(std::move(ch));
  }
  return false;
}

void CVKRenderer::GeomFree(const GeomRange &r)
{
  if (r.chunk < 0)
    return;
  auto &fl = m_GeomChunks[r.chunk].freeList;
  // insert sorted and merge neighbours
  auto it = std::lower_bound(fl.begin(), fl.end(), std::make_pair(r.offset, (VkDeviceSize)0));
  it = fl.insert(it, {r.offset, r.size});
  size_t i = it - fl.begin();
  if (i + 1 < fl.size() && fl[i].first + fl[i].second == fl[i + 1].first)
  {
    fl[i].second += fl[i + 1].second;
    fl.erase(fl.begin() + i + 1);
  }
  if (i > 0 && fl[i - 1].first + fl[i - 1].second == fl[i].first)
  {
    fl[i - 1].second += fl[i].second;
    fl.erase(fl.begin() + i);
  }
}

// A range the GPU may still read: freed once the next submit has completed.
void CVKRenderer::GeomRetire(const GeomRange &r)
{
  if (r.chunk >= 0)
    m_GeomRetired.push_back({r, m_NextSerial});
}

void CVKRenderer::GeomReclaim()
{
  uint64_t done = CompletedSerial();
  size_t j = 0;
  for (size_t i = 0; i < m_GeomRetired.size(); i++)
  {
    if (m_GeomRetired[i].serial <= done)
      GeomFree(m_GeomRetired[i].range);
    else
      m_GeomRetired[j++] = m_GeomRetired[i];
  }
  m_GeomRetired.resize(j);
}

void CVKRenderer::GeomMarkDirty(const void *data)
{
  if (!data)
    return;
  GeomMirror &g = m_Geom[data];
  g.dirty = true;
  if (g.lastUpdate == m_nFrame)
    return;
  g.updateRun = (g.lastUpdate == m_nFrame - 1) ? g.updateRun + 1 : 1;
  g.lastUpdate = m_nFrame;
}

void CVKRenderer::GeomForget(const void *data)
{
  auto it = m_Geom.find(data);
  if (it == m_Geom.end())
    return;
  GeomRetire(it->second.range);
  m_Geom.erase(it);
}

// The GPU copy of [data, data+bytes): persistent for static data, copied into
// this frame's ring for data that changes every frame (skinned characters,
// particles) or is marked dynamic.
bool CVKRenderer::GeomBind(const void *data, VkDeviceSize bytes, bool bDynamic, VkBuffer &buf, VkDeviceSize &offset)
{
  if (!data || !bytes || !m_bInFrame)
    return false;
  GeomMirror &g = m_Geom[data];
  bool perFrame = bDynamic || (g.updateRun >= 2 && g.lastUpdate >= m_nFrame - 1);
  if (perFrame)
  {
    Frame &f = m_Frames[m_FrameIdx];
    if (g.ringFrame != m_nFrame || g.dirty)
    {
      VkDeviceSize off = (f.vbUsed + 15) & ~(VkDeviceSize)15;
      if (off + bytes > f.vb.size)
        return false;
      memcpy((byte *)f.vb.mapped + off, data, (size_t)bytes);
      f.vbUsed = off + bytes;
      g.ringFrame = m_nFrame;
      g.ringOffset = off;
      g.dirty = false;
    }
    buf = f.vb.buf;
    offset = g.ringOffset;
    return true;
  }
  if (g.dirty || g.range.chunk < 0 || g.range.size < bytes)
  {
    GeomRetire(g.range);
    g.range = GeomRange();
    if (!GeomAlloc(bytes, g.range))
      return false;
    memcpy((byte *)m_GeomChunks[g.range.chunk].buf.mapped + g.range.offset, data, (size_t)bytes);
    g.dirty = false;
  }
  buf = m_GeomChunks[g.range.chunk].buf.buf;
  offset = g.range.offset;
  return true;
}

// ---------------------------------------------------------------------------
// Engine buffer interface (system copies as in the NULL renderer, plus mirrors)

CVertexBuffer *CVKRenderer::CreateBuffer(int vertexcount, int vertexformat, const char *szSource, bool bDynamic)
{
  return CNULLRenderer::CreateBuffer(vertexcount, vertexformat, szSource, bDynamic);
}

void CVKRenderer::CreateBuffer(int size, int vertexformat, CVertexBuffer *buf, int Type, const char *szSource)
{
  GeomForget(buf->m_VS[Type].m_VData);
  CNULLRenderer::CreateBuffer(size, vertexformat, buf, Type, szSource);
}

void CVKRenderer::ReleaseBuffer(CVertexBuffer *bufptr)
{
  if (bufptr)
    for (int i = 0; i < VSF_NUM; i++)
      GeomForget(bufptr->m_VS[i].m_VData);
  CNULLRenderer::ReleaseBuffer(bufptr);
}

void CVKRenderer::UpdateBuffer(CVertexBuffer *dest, const void *src, int vertexcount, bool bUnlock, int offs, int Type)
{
  CNULLRenderer::UpdateBuffer(dest, src, vertexcount, bUnlock, offs, Type);
  if (dest)
    GeomMarkDirty(dest->m_VS[Type].m_VData);
}

void CVKRenderer::CreateIndexBuffer(SVertexStream *dest, const void *src, int indexcount)
{
  GeomForget(dest->m_VData);
  CNULLRenderer::CreateIndexBuffer(dest, src, indexcount);
  GeomMarkDirty(dest->m_VData);
}

void CVKRenderer::UpdateIndexBuffer(SVertexStream *dest, const void *src, int indexcount, bool bUnLock)
{
  const void *old = dest->m_VData;
  CNULLRenderer::UpdateIndexBuffer(dest, src, indexcount, bUnLock);
  if (old != dest->m_VData)
    GeomForget(old);
  GeomMarkDirty(dest->m_VData);
}

void CVKRenderer::ReleaseIndexBuffer(SVertexStream *dest)
{
  GeomForget(dest->m_VData);
  CNULLRenderer::ReleaseIndexBuffer(dest);
}

// ---------------------------------------------------------------------------
// Mesh pipelines

struct MeshPush
{
  float mvp[16];
  float world[16];      // object -> world (positions and normals for lighting)
  float params[4];      // x: alpha test, y: alpha ref / time, z: texgen, w: sea surface
  float color[4];
  float texGenS[4];
  float texGenT[4];
  float light[4];       // x: mode (0 unlit, 1 lights, 2 lightmap), y: light mask (bits), z: fog on, w: lightmap scale
  float ambient[4];
};

// Per frame, in the frame's ring buffer (std140): fog, time and the lights
// of this frame (CRenderer::m_RP.m_DLights[1], up to 32, as the engine's
// per-object light masks index them).
struct FrameUBO
{
  float fogColor[4];
  float fogParams[4];   // start, end, unused, time
  float lightPos[32][4];   // xyz, radius (0: directional, xyz = direction towards the light)
  float lightColor[32][4];
  float shadowVP[16];      // world -> sun shadow map clip space
  float shadowParams[4];   // on, texel size, strength, depth bias
};

// Per terrain sector with single-pass detail layers (e_terrain_single_pass):
// the layers' planes, their fade distance and the camera (std140).
struct TerrainUBO
{
  float layerS[3][4];
  float layerT[3][4];
  float params[4];   // x: number of layers, y: fade distance (0: none)
  float camera[4];
};



bool CVKRenderer::CreateMeshPipelineLayout()
{
  if (m_PhysProps.limits.maxPushConstantsSize < sizeof(MeshPush))
  {
    iLog->LogError("Vulkan renderer: the device allows %u bytes of push constants, %zu are needed",
                   m_PhysProps.limits.maxPushConstantsSize, sizeof(MeshPush));
    return false;
  }
  VkDescriptorSetLayoutBinding b[7]{};
  b[5].binding = 5;   // terrain: third single-pass detail layer
  b[5].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  b[5].descriptorCount = 1;
  b[5].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
  b[6].binding = 6;   // terrain: the layers' planes and fade (TerrainUBO)
  b[6].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
  b[6].descriptorCount = 1;
  b[6].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
  b[4].binding = 4;
  b[4].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  b[4].descriptorCount = 1;
  b[4].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
  b[3].binding = 3;
  b[3].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  b[3].descriptorCount = 1;
  b[3].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
  for (int i = 0; i < 2; i++)
  {
    b[i].binding = i;
    b[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    b[i].descriptorCount = 1;
    b[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
  }
  b[2].binding = 2;
  b[2].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
  b[2].descriptorCount = 1;
  b[2].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
  VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  li.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
  li.bindingCount = 7;
  li.pBindings = b;
  if (vkCreateDescriptorSetLayout(m_Device, &li, nullptr, &m_MeshSetLayout) != VK_SUCCESS)
    return false;
  VkPushConstantRange pr{};
  pr.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
  pr.size = sizeof(MeshPush);
  VkPipelineLayoutCreateInfo pi{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  pi.setLayoutCount = 1;
  pi.pSetLayouts = &m_MeshSetLayout;
  pi.pushConstantRangeCount = 1;
  pi.pPushConstantRanges = &pr;
  if (vkCreatePipelineLayout(m_Device, &pi, nullptr, &m_MeshLayout) != VK_SUCCESS)
    return false;

  VkShaderModuleCreateInfo si{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
  si.codeSize = sizeof(mesh_vert_spv);
  si.pCode = mesh_vert_spv;
  if (vkCreateShaderModule(m_Device, &si, nullptr, &m_MeshVS) != VK_SUCCESS)
    return false;
  si.codeSize = sizeof(mesh_frag_spv);
  si.pCode = mesh_frag_spv;
  if (vkCreateShaderModule(m_Device, &si, nullptr, &m_MeshFS) != VK_SUCCESS)
    return false;

  // default attributes: white colour (B8G8R8A8) at 0, uv (0,0) at 4,
  // normal (0,0,0: unlit) at 12, lightmap uv (0,0) at 24
  if (!CreateBuffer(m_DefaultAttribs, 64, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))
    return false;
  memset(m_DefaultAttribs.mapped, 0, 64);
  memset(m_DefaultAttribs.mapped, 0xff, 4);
  return true;
}

// One pipeline per vertex format and blend/colour-mask state; depth, culling
// and topology (within the triangle class) are dynamic.
VkPipeline CVKRenderer::GetMeshPipeline(int vf, int blendBits, int colorMask, int lmStride, bool bTangents, bool bShadow)
{
  if (!m_MeshLayout && !CreateMeshPipelineLayout())
    return VK_NULL_HANDLE;
  uint64_t key = (uint64_t)vf | ((uint64_t)blendBits << 8) | ((uint64_t)colorMask << 24) | ((uint64_t)lmStride << 32) |
                 ((uint64_t)(bTangents ? 1 : 0) << 48) | ((uint64_t)(bShadow ? 1 : 0) << 49);
  auto it = m_MeshPipelines.find(key);
  if (it != m_MeshPipelines.end())
    return it->second;

  VkPipelineShaderStageCreateInfo stages[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                               {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
  stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
  stages[0].module = m_MeshVS;
  stages[0].pName = "main";
  stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
  stages[1].module = m_MeshFS;
  stages[1].pName = "main";

  // binding 0: the mesh's vertices; 1: defaults (stride 0); 2: the
  // object's lightmap coordinates; 3: the tangent stream (normals)
  VkVertexInputBindingDescription binds[4] = {
    {0, (uint32_t)m_VertexSize[vf], VK_VERTEX_INPUT_RATE_VERTEX},
    {1, 0, VK_VERTEX_INPUT_RATE_VERTEX},
    {2, (uint32_t)lmStride, VK_VERTEX_INPUT_RATE_VERTEX},
    {3, (uint32_t)sizeof(SPipTangents), VK_VERTEX_INPUT_RATE_VERTEX},
  };
  const SBufInfoTable &bi = gBufInfoTable[vf];
  VkVertexInputAttributeDescription attrs[7] = {
    {0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
    {1, 1, VK_FORMAT_B8G8R8A8_UNORM, 0},
    {2, 1, VK_FORMAT_R32G32_SFLOAT, 4},
    {3, 1, VK_FORMAT_R32G32B32_SFLOAT, 12},
    {4, 1, VK_FORMAT_R32G32_SFLOAT, 24},
    {5, 1, VK_FORMAT_R32G32B32_SFLOAT, 12},   // tangent (default 0: no normal map)
    {6, 1, VK_FORMAT_R32G32B32_SFLOAT, 12},   // binormal
  };
  if (bTangents)
  {
    attrs[3].binding = 3;
    attrs[3].offset = offsetof(SPipTangents, m_TNormal);
    attrs[5].binding = 3;
    attrs[5].offset = offsetof(SPipTangents, m_Tangent);
    attrs[6].binding = 3;
    attrs[6].offset = offsetof(SPipTangents, m_Binormal);
  }
  else if (bi.OffsNormal)
  {
    attrs[3].binding = 0;
    attrs[3].offset = bi.OffsNormal;
  }
  if (lmStride)
  {
    attrs[4].binding = 2;
    attrs[4].offset = 0;
  }
  uint32_t nBinds = 2;
  VkVertexInputBindingDescription usedBinds[4] = {binds[0], binds[1]};
  if (lmStride)
    usedBinds[nBinds++] = binds[2];
  if (bTangents)
    usedBinds[nBinds++] = binds[3];
  if (bi.OffsColor)
  {
    attrs[1].binding = 0;
    attrs[1].offset = bi.OffsColor;
  }
  if (bi.OffsTC)
  {
    attrs[2].binding = 0;
    attrs[2].offset = bi.OffsTC;
  }
  VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  vi.vertexBindingDescriptionCount = nBinds;
  vi.pVertexBindingDescriptions = usedBinds;
  vi.vertexAttributeDescriptionCount = 7;
  vi.pVertexAttributeDescriptions = attrs;

  VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
  ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

  VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
  vp.viewportCount = 1;
  vp.scissorCount = 1;

  VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
  rs.polygonMode = VK_POLYGON_MODE_FILL;
  rs.lineWidth = 1.0f;
  if (bShadow)
  {
    rs.depthBiasEnable = VK_TRUE;
    rs.depthBiasConstantFactor = 2.0f;
    rs.depthBiasSlopeFactor = 2.5f;
  }

  VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
  ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

  VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};

  VkPipelineColorBlendAttachmentState ba{};
  ba.colorWriteMask = (VkColorComponentFlags)colorMask;
  if (blendBits)
  {
    // same factor mapping as the 2D pipelines
    extern VkBlendFactor VKSrcBlend(int v);
    extern VkBlendFactor VKDstBlend(int v);
    int src = blendBits & GS_BLSRC_MASK, dst = blendBits & GS_BLDST_MASK;
    ba.blendEnable = VK_TRUE;
    ba.srcColorBlendFactor = src ? VKSrcBlend(src) : VK_BLEND_FACTOR_ONE;
    ba.dstColorBlendFactor = dst ? VKDstBlend(dst) : VK_BLEND_FACTOR_ZERO;
    ba.colorBlendOp = VK_BLEND_OP_ADD;
    ba.srcAlphaBlendFactor = ba.srcColorBlendFactor;
    ba.dstAlphaBlendFactor = ba.dstColorBlendFactor;
    if (ba.srcAlphaBlendFactor == VK_BLEND_FACTOR_DST_COLOR) ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_DST_ALPHA;
    if (ba.srcAlphaBlendFactor == VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR) ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    if (ba.dstAlphaBlendFactor == VK_BLEND_FACTOR_SRC_COLOR) ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    if (ba.dstAlphaBlendFactor == VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR) ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    if (ba.srcAlphaBlendFactor == VK_BLEND_FACTOR_SRC_ALPHA_SATURATE) ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    ba.alphaBlendOp = VK_BLEND_OP_ADD;
  }
  VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
  cb.attachmentCount = 1;
  cb.pAttachments = &ba;

  VkDynamicState dyn[] = {
    VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_CULL_MODE, VK_DYNAMIC_STATE_FRONT_FACE,
    VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE, VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE, VK_DYNAMIC_STATE_DEPTH_COMPARE_OP,
    VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY,
  };
  VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
  dy.dynamicStateCount = sizeof(dyn) / sizeof(dyn[0]);
  dy.pDynamicStates = dyn;

  VkPipelineRenderingCreateInfo rci{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
  rci.colorAttachmentCount = bShadow ? 0 : 1;
  rci.pColorAttachmentFormats = bShadow ? nullptr : &m_SwapFormat;
  rci.depthAttachmentFormat = bShadow ? VK_FORMAT_D32_SFLOAT : m_DepthFormat;
  if (bShadow)
    cb.attachmentCount = 0;

  VkGraphicsPipelineCreateInfo gi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
  gi.pNext = &rci;
  gi.stageCount = 2;
  gi.pStages = stages;
  gi.pVertexInputState = &vi;
  gi.pInputAssemblyState = &ia;
  gi.pViewportState = &vp;
  gi.pRasterizationState = &rs;
  gi.pMultisampleState = &ms;
  gi.pDepthStencilState = &ds;
  gi.pColorBlendState = &cb;
  gi.pDynamicState = &dy;
  gi.layout = m_MeshLayout;

  VkPipeline p = VK_NULL_HANDLE;
  if (vkCreateGraphicsPipelines(m_Device, VK_NULL_HANDLE, 1, &gi, nullptr, &p) != VK_SUCCESS)
    iLog->LogError("Vulkan: mesh pipeline creation failed (format %d, state 0x%x)", vf, key);
  m_MeshPipelines[key] = p;
  return p;
}

// ---------------------------------------------------------------------------
// The render item lists

// The first pass of the shader's first hardware technique (or its general
// passes): render state and fallback texture.
static SShaderPass *FirstPass(SShader *sh)
{
  if (!sh)
    return nullptr;
  if (sh->m_HWTechniques.Num() && sh->m_HWTechniques[0] && sh->m_HWTechniques[0]->m_Passes.Num())
    return &sh->m_HWTechniques[0]->m_Passes[0];
  if (sh->m_Passes.Num())
    return &sh->m_Passes[0];
  return nullptr;
}

static STexPicVK *UsableTexture(STexPic *tp)
{
  STexPicVK *t = (STexPicVK *)tp;
  return (t && t->m_bHasImage) ? t : nullptr;
}

static int g_LeafExit[16], g_TypeCount[64];
#define LEAF_EXIT(n) do { g_LeafExit[n]++; return; } while (0)
// FC_VK_DEBUG=2: every 300 frames, each material drawn with its texture and
// draw mode, and how many times.
static int g_DebugLevel = getenv("FC_VK_DEBUG") ? atoi(getenv("FC_VK_DEBUG")) : 0;
static std::map<std::string, int> g_DrawLog;
// sun shadow map size and the half width of the area it covers, metres
static const int SHADOW_SIZE = 2048;
static const float SHADOW_RANGE = 90.0f;
// Lightmap brightness: 1 matches the D3D9 renderer (compared side by side);
// FC_VK_LMSCALE overrides it.
static float g_LightmapScale = getenv("FC_VK_LMSCALE") ? (float)atof(getenv("FC_VK_LMSCALE")) : 1.0f;

// A material texture, loaded on first use: Crytek's shader passes load the
// material textures they refer to, and this renderer does not run those.
// The renderer keeps its own reference (by path and name) rather than
// writing into the material, whose texture slots are copied between
// materials without references of their own.
STexPicVK *CVKRenderer::ResTexture(SRenderShaderResources *pRes, int slot, SShader *pShader)
{
  if (!pRes || !pRes->m_Textures[slot])
    return nullptr;
  SEfResTexture *t = pRes->m_Textures[slot];
  if (STexPicVK *tp = UsableTexture(t->m_TU.m_TexPic))
    return tp;
  if (t->m_Name.empty())
    return nullptr;
  std::string key = std::string(pRes->m_TexturePath.c_str()) + "|" + t->m_Name.c_str();
  auto it = m_ResTextures.find(key);
  if (it == m_ResTextures.end())
  {
    STexPic *tp = m_cEF.mfLoadResourceTexture(t->m_Name.c_str(), pRes->m_TexturePath.c_str(), t->m_TU.GetTexFlags(),
                                              t->m_TU.GetTexFlags2(), eTT_Base, pShader, nullptr);
    if (tp && tp->IsTextureLoaded() && slot == EFTT_DIFFUSE)
      tp->m_Flags2 |= FT2_DIFFUSETEXTURE;
    it = m_ResTextures.emplace(key, tp).first;
  }
  return UsableTexture(it->second);
}

// ---------------------------------------------------------------------------
// Sun shadows. One 2048x2048 depth map covers the area around the camera,
// seen from the sun; vegetation, characters and vehicles cast into it
// (terrain and lightmapped architecture have their shadows baked in), and
// the mesh shader darkens what it hides from the sun. e_shadow_maps 0 turns
// it off, as it does the D3D9 renderer's object shadows.


static bool CreateDepthImage(CVKRenderer *r, VkDevice dev, int size, VkImage &img, VkDeviceMemory &mem, VkImageView &view,
                             uint32_t (CVKRenderer::*findType)(uint32_t, VkMemoryPropertyFlags))
{
  VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  ii.imageType = VK_IMAGE_TYPE_2D;
  ii.format = VK_FORMAT_D32_SFLOAT;
  ii.extent = {(uint32_t)size, (uint32_t)size, 1};
  ii.mipLevels = 1;
  ii.arrayLayers = 1;
  ii.samples = VK_SAMPLE_COUNT_1_BIT;
  ii.tiling = VK_IMAGE_TILING_OPTIMAL;
  ii.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
  if (vkCreateImage(dev, &ii, nullptr, &img) != VK_SUCCESS)
    return false;
  VkMemoryRequirements mr;
  vkGetImageMemoryRequirements(dev, img, &mr);
  VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  ai.allocationSize = mr.size;
  ai.memoryTypeIndex = (r->*findType)(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
  if (vkAllocateMemory(dev, &ai, nullptr, &mem) != VK_SUCCESS || vkBindImageMemory(dev, img, mem, 0) != VK_SUCCESS)
    return false;
  VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  vi.image = img;
  vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
  vi.format = VK_FORMAT_D32_SFLOAT;
  vi.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
  return vkCreateImageView(dev, &vi, nullptr, &view) == VK_SUCCESS;
}

static void DepthBarrier(VkCommandBuffer cmd, VkImage img, VkImageLayout from, VkImageLayout to)
{
  VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
  b.oldLayout = from;
  b.newLayout = to;
  b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  b.image = img;
  b.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
  b.srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
  b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                       VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
}

bool CVKRenderer::CreateShadowMaps()
{
  m_bShadowInit = true;
  if (!CreateDepthImage(this, m_Device, SHADOW_SIZE, m_ShadowImg, m_ShadowMem, m_ShadowView, &CVKRenderer::FindMemoryType) ||
      !CreateDepthImage(this, m_Device, 1, m_ShadowDummyImg, m_ShadowDummyMem, m_ShadowDummyView, &CVKRenderer::FindMemoryType))
  {
    iLog->LogError("Vulkan renderer: no shadow map (D32 depth images not available)");
    return false;
  }
  VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  si.magFilter = si.minFilter = VK_FILTER_LINEAR;
  si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
  si.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
  si.compareEnable = VK_TRUE;
  si.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
  si.maxLod = 0.0f;
  if (vkCreateSampler(m_Device, &si, nullptr, &m_ShadowSampler) != VK_SUCCESS)
    return false;
  // both start readable; the stand-in is cleared to "nothing in front"
  VkCommandBuffer cmd = m_Frames[m_FrameIdx].cmd;
  DepthBarrier(cmd, m_ShadowImg, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  DepthBarrier(cmd, m_ShadowDummyImg, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
  VkClearDepthStencilValue one{1.0f, 0};
  VkImageSubresourceRange rng{VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
  vkCmdClearDepthStencilImage(cmd, m_ShadowDummyImg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &one, 1, &rng);
  DepthBarrier(cmd, m_ShadowDummyImg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  m_bShadowsReady = true;
  return true;
}

void CVKRenderer::DestroyShadowMaps()
{
  if (!m_Device)
    return;
  if (m_ShadowSampler) vkDestroySampler(m_Device, m_ShadowSampler, nullptr);
  if (m_ShadowView) vkDestroyImageView(m_Device, m_ShadowView, nullptr);
  if (m_ShadowImg) vkDestroyImage(m_Device, m_ShadowImg, nullptr);
  if (m_ShadowMem) vkFreeMemory(m_Device, m_ShadowMem, nullptr);
  if (m_ShadowDummyView) vkDestroyImageView(m_Device, m_ShadowDummyView, nullptr);
  if (m_ShadowDummyImg) vkDestroyImage(m_Device, m_ShadowDummyImg, nullptr);
  if (m_ShadowDummyMem) vkFreeMemory(m_Device, m_ShadowDummyMem, nullptr);
  m_ShadowSampler = VK_NULL_HANDLE;
  m_ShadowView = m_ShadowDummyView = VK_NULL_HANDLE;
  m_ShadowImg = m_ShadowDummyImg = VK_NULL_HANDLE;
  m_ShadowMem = m_ShadowDummyMem = VK_NULL_HANDLE;
  m_bShadowsReady = false;
}

// Renders the shadow casters of this frame's lists into the shadow map, with
// the main pass paused. Returns whether the map holds this frame's shadows.
bool CVKRenderer::ShadowPass(int rl)
{
  m_bShadowMapRead = false;
  // the maps (and the stand-in every mesh draw binds) are made once, with
  // the main pass paused: clears and layout changes cannot run inside it
  if (!m_bShadowInit)
  {
    const bool bWas = m_bRendering;
    EndRendering();
    CreateShadowMaps();
    if (bWas)
    {
      BeginRendering(false);
      ApplyDynamicState(m_Frames[m_FrameIdx].cmd);
    }
  }
  if (!m_bShadowsReady)
    return false;
  if (ICVar *cv = iConsole->GetCVar("e_shadow_maps"))
    if (!cv->GetIVal())
      return false;
  // the sun: the directional light of this frame's list
  const Vec3d cam = GetCamera().GetPos();
  Vec3d sunDir(0, 0, 0);
  TArray<CDLight *> &lights = m_RP.m_DLights[SRendItem::m_RecurseLevel];
  for (int i = 0; i < lights.Num(); i++)
    if (lights[i] && (lights[i]->m_Flags & DLF_SUN))
    {
      sunDir = lights[i]->m_Origin - cam;
      break;
    }
  float len = sunDir.Length();
  if (len < 1e-3f)
    return false;
  sunDir /= len;
  if (sunDir.z < 0.05f)
    return false;   // sun at or below the horizon: nothing to cast

  // sun view: looking from above the camera along the sun direction; snapped
  // to whole texels so the shadows do not shimmer as the camera moves
  Vec3d up = fabsf(sunDir.z) > 0.99f ? Vec3d(1, 0, 0) : Vec3d(0, 0, 1);
  Vec3d zax = sunDir;
  Vec3d xax = up.Cross(zax); xax.Normalize();
  Vec3d yax = zax.Cross(xax);
  const float texel = 2.0f * SHADOW_RANGE / SHADOW_SIZE;
  float cx = cam.Dot(xax), cy = cam.Dot(yax);
  cx = floorf(cx / texel) * texel;
  cy = floorf(cy / texel) * texel;
  const float depth = 400.0f;
  Mat4 view = Mat4::Identity();
  view.m[0] = xax.x; view.m[1] = yax.x; view.m[2] = zax.x;
  view.m[4] = xax.y; view.m[5] = yax.y; view.m[6] = zax.y;
  view.m[8] = xax.z; view.m[9] = yax.z; view.m[10] = zax.z;
  view.m[12] = -cx; view.m[13] = -cy; view.m[14] = -(cam.Dot(zax) + depth * 0.5f);
  Mat4 proj = Mat4::OrthoOffCenterRH(-SHADOW_RANGE, SHADOW_RANGE, -SHADOW_RANGE, SHADOW_RANGE, 0.0f, depth);
  m_ShadowVP = view * proj;

  Frame &f = m_Frames[m_FrameIdx];
  VkCommandBuffer cmd = f.cmd;
  const bool bWasRendering = m_bRendering;
  EndRendering();
  DepthBarrier(cmd, m_ShadowImg, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
  VkRenderingAttachmentInfo da{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  da.imageView = m_ShadowView;
  da.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
  da.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
  da.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  da.clearValue.depthStencil = {1.0f, 0};
  VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
  ri.renderArea = {{0, 0}, {(uint32_t)SHADOW_SIZE, (uint32_t)SHADOW_SIZE}};
  ri.layerCount = 1;
  ri.pDepthAttachment = &da;
  vkCmdBeginRendering(cmd, &ri);
  m_bRendering = true;
  VkViewport vp{0, (float)SHADOW_SIZE, (float)SHADOW_SIZE, -(float)SHADOW_SIZE, 0.0f, 1.0f};
  VkRect2D sc{{0, 0}, {(uint32_t)SHADOW_SIZE, (uint32_t)SHADOW_SIZE}};
  const int saveVX = m_VX, saveVY = m_VY, saveVW = m_VWidth, saveVH = m_VHeight;
  m_VX = 0; m_VY = 0; m_VWidth = SHADOW_SIZE; m_VHeight = SHADOW_SIZE;
  vkCmdSetViewport(cmd, 0, 1, &vp);
  vkCmdSetScissor(cmd, 0, 1, &sc);

  m_bShadowPass = true;
  static const int lists[] = {EFSLIST_GENERAL_ID, EFSLIST_UNSORTED_ID};
  for (int list : lists)
  {
    int nums = SRendItem::m_StartRI[rl - 1][list];
    int nume = SRendItem::m_RendItems[list].Num();
    for (int i = nums; i < nume; i++)
      DrawRenderItem(&SRendItem::m_RendItems[list][i]);
  }
  m_bShadowPass = false;

  vkCmdEndRendering(cmd);
  m_bRendering = false;
  DepthBarrier(cmd, m_ShadowImg, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  m_VX = saveVX; m_VY = saveVY; m_VWidth = saveVW; m_VHeight = saveVH;
  if (bWasRendering)
  {
    BeginRendering(false);
    ApplyDynamicState(cmd);
  }
  m_bShadowMapRead = true;
  return true;
}

// ---------------------------------------------------------------------------
// Edge smoothing (r_FSAA 1): after the 3D scene and its screen effects, the
// frame is copied aside and drawn back through aa.frag; the HUD comes after,
// sharp. The copy is remade when the window size changes.

void CVKRenderer::DestroyAA()
{
  if (!m_Device)
    return;
  if (m_AAPipe) vkDestroyPipeline(m_Device, m_AAPipe, nullptr);
  if (m_AALayout) vkDestroyPipelineLayout(m_Device, m_AALayout, nullptr);
  if (m_AAVS) vkDestroyShaderModule(m_Device, m_AAVS, nullptr);
  if (m_AAFS) vkDestroyShaderModule(m_Device, m_AAFS, nullptr);
  if (m_AAView) vkDestroyImageView(m_Device, m_AAView, nullptr);
  if (m_AAImg) vkDestroyImage(m_Device, m_AAImg, nullptr);
  if (m_AAMem) vkFreeMemory(m_Device, m_AAMem, nullptr);
  m_AAPipe = VK_NULL_HANDLE; m_AALayout = VK_NULL_HANDLE; m_AAVS = m_AAFS = VK_NULL_HANDLE;
  m_AAView = VK_NULL_HANDLE; m_AAImg = VK_NULL_HANDLE; m_AAMem = VK_NULL_HANDLE;
  m_AAExtent = {0, 0};
}

static void ColorBarrier(VkCommandBuffer cmd, VkImage img, VkImageLayout from, VkImageLayout to, VkAccessFlags srcA, VkAccessFlags dstA,
                         VkPipelineStageFlags srcS, VkPipelineStageFlags dstS)
{
  VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
  b.oldLayout = from;
  b.newLayout = to;
  b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  b.image = img;
  b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  b.srcAccessMask = srcA;
  b.dstAccessMask = dstA;
  vkCmdPipelineBarrier(cmd, srcS, dstS, 0, 0, nullptr, 0, nullptr, 1, &b);
}

void CVKRenderer::AAPass()
{
  if (!CRenderer::CV_r_fsaa || !m_bSwapCopy || m_bAAFailed || !m_bRendering)
    return;
  Frame &f = m_Frames[m_FrameIdx];
  VkCommandBuffer cmd = f.cmd;
  // the pipeline, once
  if (!m_AAPipe)
  {
    m_bAAFailed = true;
    VkPushConstantRange pr{VK_SHADER_STAGE_FRAGMENT_BIT, 0, 16};
    VkPipelineLayoutCreateInfo pi{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pi.setLayoutCount = 1;
    pi.pSetLayouts = &m_SetLayout;
    pi.pushConstantRangeCount = 1;
    pi.pPushConstantRanges = &pr;
    if (vkCreatePipelineLayout(m_Device, &pi, nullptr, &m_AALayout) != VK_SUCCESS)
      return;
    VkShaderModuleCreateInfo si{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    si.codeSize = sizeof(post_vert_spv);
    si.pCode = post_vert_spv;
    if (vkCreateShaderModule(m_Device, &si, nullptr, &m_AAVS) != VK_SUCCESS)
      return;
    si.codeSize = sizeof(aa_frag_spv);
    si.pCode = aa_frag_spv;
    if (vkCreateShaderModule(m_Device, &si, nullptr, &m_AAFS) != VK_SUCCESS)
      return;
    VkPipelineShaderStageCreateInfo st[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                             {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT; st[0].module = m_AAVS; st[0].pName = "main";
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; st[1].module = m_AAFS; st[1].pName = "main";
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    VkPipelineColorBlendAttachmentState ba{};
    ba.colorWriteMask = 0xf;
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1;
    cb.pAttachments = &ba;
    VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dy.dynamicStateCount = 2;
    dy.pDynamicStates = dyn;
    VkPipelineRenderingCreateInfo rci{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    rci.colorAttachmentCount = 1;
    rci.pColorAttachmentFormats = &m_SwapFormat;
    rci.depthAttachmentFormat = m_DepthFormat;
    VkGraphicsPipelineCreateInfo gi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gi.pNext = &rci;
    gi.stageCount = 2;
    gi.pStages = st;
    gi.pVertexInputState = &vi;
    gi.pInputAssemblyState = &ia;
    gi.pViewportState = &vp;
    gi.pRasterizationState = &rs;
    gi.pMultisampleState = &ms;
    gi.pDepthStencilState = &ds;
    gi.pColorBlendState = &cb;
    gi.pDynamicState = &dy;
    gi.layout = m_AALayout;
    if (vkCreateGraphicsPipelines(m_Device, VK_NULL_HANDLE, 1, &gi, nullptr, &m_AAPipe) != VK_SUCCESS)
      return;
    m_bAAFailed = false;
  }
  // the copy target, at the window's size
  if (m_AAExtent.width != m_SwapExtent.width || m_AAExtent.height != m_SwapExtent.height)
  {
    if (m_AAView) vkDestroyImageView(m_Device, m_AAView, nullptr);
    if (m_AAImg) vkDestroyImage(m_Device, m_AAImg, nullptr);
    if (m_AAMem) vkFreeMemory(m_Device, m_AAMem, nullptr);
    VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = m_SwapFormat;
    ii.extent = {m_SwapExtent.width, m_SwapExtent.height, 1};
    ii.mipLevels = ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    VkMemoryRequirements mr;
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    if (vkCreateImage(m_Device, &ii, nullptr, &m_AAImg) != VK_SUCCESS)
    {
      m_bAAFailed = true;
      return;
    }
    vkGetImageMemoryRequirements(m_Device, m_AAImg, &mr);
    ai.allocationSize = mr.size;
    ai.memoryTypeIndex = FindMemoryType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (vkAllocateMemory(m_Device, &ai, nullptr, &m_AAMem) != VK_SUCCESS || vkBindImageMemory(m_Device, m_AAImg, m_AAMem, 0) != VK_SUCCESS)
    {
      m_bAAFailed = true;
      return;
    }
    vci.image = m_AAImg;
    vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vci.format = m_SwapFormat;
    vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (vkCreateImageView(m_Device, &vci, nullptr, &m_AAView) != VK_SUCCESS)
    {
      m_bAAFailed = true;
      return;
    }
    m_AAExtent = m_SwapExtent;
  }
  // copy the frame aside
  EndRendering();
  VkImage swapImg = m_SwapImages[m_ImageIdx];
  ColorBarrier(cmd, swapImg, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
               VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
               VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
  ColorBarrier(cmd, m_AAImg, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
               VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
  VkImageCopy rg{};
  rg.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  rg.dstSubresource = rg.srcSubresource;
  rg.extent = {m_SwapExtent.width, m_SwapExtent.height, 1};
  vkCmdCopyImage(cmd, swapImg, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, m_AAImg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &rg);
  ColorBarrier(cmd, m_AAImg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
  ColorBarrier(cmd, swapImg, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
               VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
               VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
  // and draw it back smoothed
  BeginRendering(false);
  VkViewport vpt{0, 0, (float)m_SwapExtent.width, (float)m_SwapExtent.height, 0, 1};
  VkRect2D sc{{0, 0}, m_SwapExtent};
  vkCmdSetViewport(cmd, 0, 1, &vpt);
  vkCmdSetScissor(cmd, 0, 1, &sc);
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_AAPipe);
  VkDescriptorImageInfo ii{GetSampler(VKS_CLAMP | VKS_NOMIPS), m_AAView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
  w.dstBinding = 0;
  w.descriptorCount = 1;
  w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  w.pImageInfo = &ii;
  m_pfnPushDescriptor(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_AALayout, 0, 1, &w);
  float texel[4] = {1.0f / m_SwapExtent.width, 1.0f / m_SwapExtent.height, 0, 0};
  vkCmdPushConstants(cmd, m_AALayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(texel), texel);
  vkCmdDraw(cmd, 3, 1, 0, 0);
  ApplyDynamicState(cmd);   // back to the renderer's own viewport and state
}

// The frame's fog, time and lights, in the frame's ring buffer for the mesh
// shaders. Lights are the engine's light list for the main view; objects
// pick theirs through m_DynLMMask (bit i: m_RP.m_DLights[1][i]).
bool CVKRenderer::UploadFrameData()
{
  Frame &f = m_Frames[m_FrameIdx];
  const VkDeviceSize align = max((VkDeviceSize)256, m_PhysProps.limits.minUniformBufferOffsetAlignment);
  VkDeviceSize off = (f.vbUsed + align - 1) & ~(align - 1);
  if (off + sizeof(FrameUBO) > f.vb.size)
    return false;
  FrameUBO u;
  memset(&u, 0, sizeof(u));
  u.fogColor[0] = CRenderer::m_FS.m_FogColor[0];
  u.fogColor[1] = CRenderer::m_FS.m_FogColor[1];
  u.fogColor[2] = CRenderer::m_FS.m_FogColor[2];
  u.fogColor[3] = 1.0f;
  u.fogParams[0] = CRenderer::m_FS.m_FogStart;
  u.fogParams[1] = max(CRenderer::m_FS.m_FogEnd, CRenderer::m_FS.m_FogStart + 0.01f);
  u.fogParams[3] = (float)fmod(m_RP.m_RealTime, 3600.0);
  const Vec3d cam = GetCamera().GetPos();
  int n = 0;
  for (int i = 0; i < 32; i++)
    m_FrameLightIndex[i] = -1;
  m_FrameSunSlot = -1;
  TArray<CDLight *> &lights = m_RP.m_DLights[SRendItem::m_RecurseLevel];
  for (int i = 0; i < lights.Num() && i < 32; i++)
  {
    CDLight *l = lights[i];
    if (!l || (l->m_Flags & DLF_FAKE))
      continue;
    m_FrameLightIndex[i] = n;
    if (l->m_Flags & DLF_SUN)
      m_FrameSunSlot = n;
    if ((l->m_Flags & (DLF_SUN | DLF_DIRECTIONAL)) || l->m_fRadius <= 0.0f)
    {
      Vec3d d = l->m_Origin - cam;
      float len = d.Length();
      if (len < 0.001f)
        d = Vec3d(0, 0, 1), len = 1;
      u.lightPos[n][0] = d.x / len;
      u.lightPos[n][1] = d.y / len;
      u.lightPos[n][2] = d.z / len;
      u.lightPos[n][3] = 0.0f;
    }
    else
    {
      u.lightPos[n][0] = l->m_Origin.x;
      u.lightPos[n][1] = l->m_Origin.y;
      u.lightPos[n][2] = l->m_Origin.z;
      u.lightPos[n][3] = l->m_fRadius;
    }
    u.lightColor[n][0] = l->m_Color[0];
    u.lightColor[n][1] = l->m_Color[1];
    u.lightColor[n][2] = l->m_Color[2];
    u.lightColor[n][3] = 1.0f;
    n++;
  }
  memcpy(u.shadowVP, m_ShadowVP.m, sizeof(u.shadowVP));
  u.shadowParams[0] = m_bShadowMapRead ? 1.0f : 0.0f;
  u.shadowParams[1] = 1.0f / SHADOW_SIZE;
  u.shadowParams[2] = 0.45f;   // how much of the light a shadow takes away
  u.shadowParams[3] = 0.0015f;
  memcpy((byte *)f.vb.mapped + off, &u, sizeof(u));
  f.vbUsed = off + sizeof(u);
  m_FrameUBOBuf = f.vb.buf;
  m_FrameUBOOff = off;
  return true;
}

// Fog state from the 3D engine (the NULL base ignores it).
void CVKRenderer::SetFog(float density, float fogstart, float fogend, const float *color, int fogmode)
{
  CRenderer::m_FS.m_FogDensity = density;
  CRenderer::m_FS.m_FogStart = fogstart;
  CRenderer::m_FS.m_FogEnd = fogend;
  CRenderer::m_FS.m_nFogMode = fogmode;
  CRenderer::m_FS.m_nCurFogMode = fogmode;
  CRenderer::m_FS.m_FogColor = m_bHeatVision ? CFColor(0.0f, 0.0f, 0.0f, 1.0f) : CFColor(color[0], color[1], color[2], 1.0f);
}

bool CVKRenderer::EnableFog(bool enable)
{
  bool prev = CRenderer::m_FS.m_bEnable;
  CRenderer::m_FS.m_bEnable = enable;
  return prev;
}

void CVKRenderer::SetFogColor(float *color)
{
  CRenderer::m_FS.m_FogColor = CFColor(color[0], color[1], color[2], 1.0f);
}

// A texture the shader scripts name directly (water, effects), loaded once.
STexPicVK *CVKRenderer::NamedTexture(const char *name, SShader *pShader)
{
  std::string key = std::string("|") + name;
  auto it = m_ResTextures.find(key);
  if (it == m_ResTextures.end())
  {
    // Kept even if its image is not in yet: it may still be loading, and
    // UsableTexture checks again every frame (as for material textures).
    STexPic *tp = m_cEF.mfLoadResourceTexture(name, "Textures/", 0, 0, eTT_Base, pShader, nullptr);
    it = m_ResTextures.emplace(key, tp).first;
  }
  return UsableTexture(it->second);
}

void CVKRenderer::ReleaseResTextures()
{
  for (auto &e : m_ResTextures)
    if (e.second)
      e.second->Release(false);
  m_ResTextures.clear();
  if (m_pWhite3D)
    m_pWhite3D->Release(false);
  m_pWhite3D = nullptr;
}

// The renderer's own white texture (the engine's is a game file).
STexPicVK *CVKRenderer::White3D()
{
  if (!m_pWhite3D)
  {
    byte d[4 * 4 * 4];
    memset(d, 0xff, sizeof(d));
    m_pWhite3D = (STexPicVK *)m_TexMan->CreateTexture("$VKWhite3D", 4, 4, 1, FT_NOMIPS, 0, d, eTT_Base, -1.0f, -1.0f, 0, NULL, 0, eTF_8888);
  }
  return UsableTexture(m_pWhite3D);
}

// Characters are skinned on the CPU into their leaf's vertex buffer just
// before drawing, once per object and frame, as in the D3D9 pipeline
// (D3DRendPipeline.cpp, "Skinning"); without it the buffer is never filled.
void CVKRenderer::SkinObject(CREOcLeaf *re, CCObject *obj)
{
  if (!obj || !obj->m_pCharInstance || CV_r_character_nodeform)
    return;
  if (m_SkinnedFrame != m_nFrame)
  {
    m_SkinnedFrame = m_nFrame;
    m_Skinned.clear();
  }
  if (!m_Skinned.insert(obj).second)
    return;
  int nFlags = 0;
  int nVertFormat = -1;
  if (re->m_pBuffer && re->m_pBuffer->m_pMats)
  {
    for (int i = 0; i < re->m_pBuffer->m_pMats->Count(); i++)
    {
      CMatInfo *mi = re->m_pBuffer->m_pMats->Get(i);
      if (!mi->pRE || !mi->shaderItem.m_pShader)
        continue;
      SShader *pSH = (SShader *)mi->shaderItem.m_pShader->GetTemplate(-1);
      if (pSH->m_Flags3 & EF3_NODRAW)
        continue;
      if (nVertFormat < 0)
        nVertFormat = pSH->m_VertexFormatId;
      else
        nVertFormat = m_RP.m_VFormatsMerge[nVertFormat][pSH->m_VertexFormatId];
      if (pSH->m_Flags & EF_NEEDTANGENTS)
        nFlags |= SHPF_TANGENTS;
      if (mi->shaderItem.m_pShaderResources && mi->shaderItem.m_pShaderResources->m_bNeedNormals)
        nFlags |= SHPF_NORMALS;
    }
  }
  if (nVertFormat < 0)
    return;
  re->mfCheckUpdate(nVertFormat, nFlags | FHF_FORANIM);
  CLeafBuffer *pLB = re->m_pBuffer->GetVertexContainer();
  bool bForceUpdate = pLB && pLB->m_UpdateFrame == GetFrameID();
  if (pLB && pLB->m_pVertexBuffer && pLB->m_pVertexBuffer->m_bFenceSet)
    bForceUpdate = true;
  obj->m_pCharInstance->ProcessSkinning(obj->m_Matrix.GetTranslationOLD(), obj->m_Matrix, obj->m_nTemplId, obj->m_nLod, bForceUpdate);
}

void CVKRenderer::DrawLeaf(CREOcLeaf *re, SShader *pShader, SRenderShaderResources *pRes, CCObject *obj)
{
  CLeafBuffer *lb = re->m_pBuffer;
  CMatInfo *chunk = re->m_pChunk;
  if (!lb || !chunk)
    LEAF_EXIT(0);
  // Video buffers are created and refreshed on demand from the leaf's system
  // copy, as the D3D9 pipeline does before drawing; it reads the current
  // shader, object and element from m_RP.
  m_RP.m_pShader = pShader;
  m_RP.m_pCurObject = obj ? obj : m_RP.m_VisObjects[0];
  if (obj && (obj->m_ObjFlags & FOB_NEAREST) && ((m_RP.m_PersFlags & RBPF_DONTDRAWNEAREST) || CV_r_nodrawnear))
    LEAF_EXIT(9);
  m_RP.m_pRE = re;
  SkinObject(re, obj);
  // Normals for lighting come from the mesh's source tangents (below), read
  // as they are: asking the engine for a tangent stream (SHPF_TANGENTS) makes
  // it build a new one every frame, which leaked memory.
  const int nUpdFlags = 0;
  if (!re->mfCheckUpdate(pShader->m_VertexFormatId, nUpdFlags))
    LEAF_EXIT(10);
  CLeafBuffer *vlb = lb->GetVertexContainer();
  CVertexBuffer *vb = vlb ? vlb->m_pVertexBuffer : nullptr;
  if (!vb) LEAF_EXIT(1);
  if (!vb->m_VS[VSF_GENERAL].m_VData) LEAF_EXIT(2);
  if (!lb->m_Indices.m_VData || lb->m_Indices.m_nItems <= 0) LEAF_EXIT(3);
  int vf = vb->m_vertexformat;
  if (vf <= 0 || vf >= VERTEX_FORMAT_NUMS || vf == VERTEX_FORMAT_TRP3F_COL4UB_TEX2F || vf == VERTEX_FORMAT_TEX2F ||
      vf == VERTEX_FORMAT_T3F_B3F_N3F)
  {
    LEAF_EXIT(4);
  }

  if (const char *skip = getenv("FC_VK_SKIP"))   // debugging: comma-separated name prefixes
  {
    for (const char *p = skip; *p;)
    {
      const char *e = strchr(p, ',');
      size_t n = e ? (size_t)(e - p) : strlen(p);
      if (n && !strnicmp(pShader->m_Name.c_str(), p, n))
        LEAF_EXIT(9);
      p += n + (e ? 1 : 0);
    }
  }

  // Collision proxies and "nodraw" materials: their template carries the flag
  // (the D3D9 pipeline checks GetTemplate(-1) the same way).
  if ((pShader->m_Flags3 & EF3_NODRAW) ||
      (chunk->shaderItem.m_pShader && (((SShader *)chunk->shaderItem.m_pShader->GetTemplate(-1))->m_Flags3 & EF3_NODRAW)))
    LEAF_EXIT(9);

  // Not drawn yet: the terrain's detail material layers (they need the layer
  // textures and blend rules of their own).
  {
    const char *nm = pShader->m_Name.c_str();
    (void)nm;
  }

  // render state from the shader's first pass
  SShaderPass *pass = FirstPass(pShader);
  int st = pass ? (int)pass->m_RenderState : GS_DEPTHWRITE;
  int blend = st & GS_BLEND_MASK;
  if ((blend & GS_BLDST_MASK) > GS_BLDST_ONEMINUSDSTALPHA)
    blend &= GS_BLSRC_MASK;
  // Water, after the simplest techniques of Shaders/HWScripts/Techniques/
  // terrainWater.csl (their hardware techniques are not used here): the
  // surface is W01blue03 projected from above at 1/8 tiling, blended by the
  // vertex alpha with depth writes; the beach foam is "wave1" over the mesh's
  // own coordinates, blended without depth writes; the sea floor draws as
  // terrain does. All are two-sided.
  int water = 0;   // 1 surface, 2 beach foam
  {
    const char *nm = pShader->m_Name.c_str();
    // Only the water shaders (terrainwater*, ocean*): a plant such as
    // "s_beachbush" must not count.
    const bool bWaterShader = strstr(nm, "water") || strstr(nm, "Water") || strstr(nm, "ocean") || strstr(nm, "Ocean");
    if (bWaterShader && (strstr(nm, "beach") || strstr(nm, "Beach")))
      water = 2;
    else if (bWaterShader && !(strstr(nm, "bottom") || strstr(nm, "Bottom")))
      water = 1;
  }
  if (water)
  {
    st = (st & ~(GS_BLEND_MASK | GS_DEPTHWRITE | GS_ALPHATEST_MASK)) | GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA |
         (water == 1 ? GS_DEPTHWRITE : 0);
    blend = st & GS_BLEND_MASK;
  }
  // Terrain detail layers (Shaders/HWScripts/Techniques/
  // TerrainLayerTemplate.csi, first technique): the layer texture, its
  // planes and fade distance from the element (S = custom[0..2], fade =
  // custom[3], T = custom[4..6]), the vertex alpha as the layer's weight,
  // multiplied onto the terrain at double strength (DST_COLOR SRC_COLOR), so
  // mid-grey leaves the ground as it is; no depth writes, depth equal.
  const bool bLayer = !strnicmp(pShader->m_Name.c_str(), "terrainlayer", 12) && re->m_CustomData;
  if (bLayer)
  {
    st = (st & ~(GS_BLEND_MASK | GS_DEPTHWRITE | GS_ALPHATEST_MASK)) | GS_BLSRC_DSTCOL | GS_BLDST_SRCCOL;
    blend = st & GS_BLEND_MASK;
  }
  int cmask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
  if (st & GS_NOCOLMASK)
    LEAF_EXIT(5);   // depth/stencil-only passes come later
  // Lighting: lightmapped objects (most of the level's architecture) use
  // their lightmap; others with normals are lit by the ambient colour and
  // the lights in their mask; terrain, water and objects without normals
  // keep the colours they carry (terrain textures have the lighting in them).
  int lightMode = 0;
  STexPicVK *lmTex = nullptr;
  const void *lmData = nullptr;
  VkDeviceSize lmBytes = 0;
  int lmStride = 0;
  const bool bTerrain = !strnicmp(pShader->m_Name.c_str(), "Terrain", 7);
  if (!water && !bTerrain && obj && obj->m_nLMId > 0 && obj->m_pLMTCBufferO)
  {
    // The object's lightmap coordinates: its own buffer if it has one, else
    // the source copy (D3D9 reads that one too), two floats per vertex.
    CLeafBuffer *lt = obj->m_pLMTCBufferO;
    if (lt->m_pVertexBuffer && lt->m_pVertexBuffer->m_VS[VSF_GENERAL].m_VData)
    {
      lmData = lt->m_pVertexBuffer->m_VS[VSF_GENERAL].m_VData;
      lmStride = m_VertexSize[lt->m_pVertexBuffer->m_vertexformat];
      lmBytes = (VkDeviceSize)lt->m_pVertexBuffer->m_NumVerts * lmStride;
    }
    else if (lt->m_pSecVertBuffer && lt->m_pSecVertBuffer->m_VS[VSF_GENERAL].m_VData && lt->m_SecVertCount >= vb->m_NumVerts)
    {
      lmData = lt->m_pSecVertBuffer->m_VS[VSF_GENERAL].m_VData;
      lmStride = sizeof(struct_VERTEX_FORMAT_TEX2F);
      lmBytes = (VkDeviceSize)lt->m_SecVertCount * lmStride;
    }
    if (lmData)
      lmTex = UsableTexture(m_TexMan->GetByID(obj->m_nLMId));
    if (lmTex)
      lightMode = 2;
    else
      lmData = nullptr, lmStride = 0;
  }
  // the source copy of the tangents (tangent, binormal, normal per vertex),
  // in the same vertex order as the mesh's buffer
  const void *tangData = nullptr;
  VkDeviceSize tangBytes = 0;
  {
    CLeafBuffer *src = lb->GetVertexContainer();
    if (src && src->m_pSecVertBuffer && src->m_pSecVertBuffer->m_VS[VSF_TANGENTS].m_VData && src->m_SecVertCount >= vb->m_NumVerts)
    {
      tangData = src->m_pSecVertBuffer->m_VS[VSF_TANGENTS].m_VData;
      tangBytes = (VkDeviceSize)src->m_SecVertCount * sizeof(SPipTangents);
    }
  }
  const bool bTangents = tangData != nullptr;
  if (!lightMode && !water && !bTerrain && obj && (bTangents || gBufInfoTable[vf].OffsNormal))
    lightMode = 1;
  // Shadow pass: only casters (vegetation, characters, vehicles): not the
  // terrain, water, terrain layers, lightmapped architecture (its shadows are
  // baked), blended surfaces or the first-person weapon.
  if (m_bShadowPass)
  {
    if (water || bTerrain || bLayer || lightMode == 2 || blend || !obj || (obj->m_ObjFlags & FOB_NEAREST) ||
        (obj->m_nLMId > 0))
      return;
    // only casters around the shadowed area (it reaches SHADOW_RANGE each way)
    const Vec3d cam = GetCamera().GetPos();
    float dx = obj->m_Matrix(3, 0) - cam.x, dy = obj->m_Matrix(3, 1) - cam.y;
    if (dx * dx + dy * dy > (SHADOW_RANGE * 1.4f) * (SHADOW_RANGE * 1.4f))
      return;
  }
  VkPipeline pipe = m_bShadowPass ? GetMeshPipeline(vf, 0, 0, lmStride, bTangents, true)
                                  : GetMeshPipeline(vf, blend, cmask, lmStride, bTangents);
  if (!pipe)
    LEAF_EXIT(6);

  // texture: the material's diffuse map, else the shader's own first texture
  // Terrain sectors carry their texture in the element ($FromRE in the
  // shader scripts) and generate texture coordinates from the position, with
  // the planes in the element's custom data (Shaders/HWScripts/Techniques/
  // terrain.csl: S = (0, d2, 0, d0), T = (d2, 0, 0, d1)).
  STexPicVK *tex = nullptr;
  const float *texGen = nullptr;
  float tint[4] = {1, 1, 1, 1};
  float waterS[4] = {0.125f, 0, 0, 0}, waterT[4] = {0, 0.125f, 0, 0};
  if (water)
  {
    // The sea is our own shader (mesh.frag, params.w); the texture its
    // low-spec technique names is not in the retail game. The foam uses the
    // game's "wave1".
    if (water == 1)
      tex = White3D();
    else
    {
      tex = NamedTexture("wave1", pShader);
      if (!tex)
      {
        static const float foam[4] = {0.85f, 0.9f, 0.9f, 0.6f};
        memcpy(tint, foam, sizeof(tint));
        tex = White3D();
      }
    }
  }
  if (!tex && re->m_CustomTexBind[0] > 0)
    tex = UsableTexture(m_TexMan->GetByID(re->m_CustomTexBind[0]));
  if (bLayer && !tex)
    LEAF_EXIT(4);   // layer texture not loaded (yet): leave the ground as it is
  if (!water && !bLayer && re->m_CustomData && pShader->m_Name.c_str()[0] && !strnicmp(pShader->m_Name.c_str(), "Terrain", 7))
    texGen = (const float *)re->m_CustomData;
  if (!tex)
    tex = ResTexture(pRes, EFTT_DIFFUSE, pShader);
  if (!tex && pass && pass->m_TUnits.Num())
    tex = UsableTexture(pass->m_TUnits[0].m_TexPic);
  if (!tex)
    tex = White3D();
  if (!tex)
    LEAF_EXIT(7);

  VkBuffer vbuf, ibuf;
  VkDeviceSize voff, ioff;
  VkDeviceSize vbytes = (VkDeviceSize)vb->m_NumVerts * m_VertexSize[vf];
  if (!GeomBind(vb->m_VS[VSF_GENERAL].m_VData, vbytes, vb->m_bDynamic, vbuf, voff))
    LEAF_EXIT(8);
  if (!GeomBind(lb->m_Indices.m_VData, (VkDeviceSize)lb->m_Indices.m_nItems * sizeof(ushort), false, ibuf, ioff))
    LEAF_EXIT(9);

  Frame &f = m_Frames[m_FrameIdx];
  VkCommandBuffer cmd = f.cmd;
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);

  int savedState = m_CurState, savedCull = m_CullMode;
  m_CurState = st;
  m_CullMode = (m_bShadowPass || water || (pShader && pShader->m_eCull == eCULL_None)) ? R_CULL_DISABLE :
               (pShader && pShader->m_eCull == eCULL_Front) ? R_CULL_FRONT : R_CULL_BACK;
  ApplyDynamicState(cmd);
  // The D3D9 renderer culls clockwise triangles for "back" (D3DCULL_CW), so
  // front faces are counter-clockwise; the flipped viewport keeps D3D's
  // screen orientation, so the same holds here.
  vkCmdSetFrontFace(cmd, VK_FRONT_FACE_COUNTER_CLOCKWISE);
  const bool bNearest = obj && (obj->m_ObjFlags & FOB_NEAREST);
  if (bNearest)
  {
    VkViewport vp;
    vp.x = (float)m_VX;
    vp.y = (float)(m_VY + m_VHeight);
    vp.width = (float)(m_VWidth > 0 ? m_VWidth : 1);
    vp.height = -(float)(m_VHeight > 0 ? m_VHeight : 1);
    vp.minDepth = 0.0f;
    vp.maxDepth = 0.1f;
    vkCmdSetViewport(cmd, 0, 1, &vp);
  }
  m_CurState = savedState;
  m_CullMode = savedCull;

  STexPicVK *lmBind = lmTex ? lmTex : tex;
  VkDescriptorImageInfo ii[2] = {
    {GetSampler(tex->m_SamplerFlags | (water == 2 ? VKS_CLAMP : 0)), tex->m_Img.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
    {GetSampler(lmBind->m_SamplerFlags | VKS_CLAMP), lmBind->m_Img.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
  };
  VkDescriptorBufferInfo ub{m_FrameUBOBuf, m_FrameUBOOff, sizeof(FrameUBO)};
  // normal map: the material's bump map, for lit objects with tangents
  STexPicVK *bumpTex = (lightMode == 1 && bTangents) ? ResTexture(pRes, EFTT_BUMP, pShader) : nullptr;
  STexPicVK *bumpBind = bumpTex ? bumpTex : tex;
  VkDescriptorImageInfo bi3{GetSampler(bumpBind->m_SamplerFlags), bumpBind->m_Img.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  // the shadow map; the shadow pass itself (or no shadows) gets the stand-in
  VkImageView shadowView = (m_bShadowsReady && !m_bShadowPass) ? m_ShadowView : m_ShadowDummyView;
  VkDescriptorImageInfo si4{m_ShadowSampler, shadowView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  const bool bShadowBinding = m_ShadowSampler && shadowView;
  VkWriteDescriptorSet w[7]{};
  for (int i = 0; i < 7; i++)
  {
    w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[i].dstBinding = i;
    w[i].descriptorCount = 1;
    w[i].descriptorType = (i == 2 || i == 6) ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  }
  w[0].pImageInfo = &ii[0];
  w[1].pImageInfo = &ii[1];
  w[2].pBufferInfo = &ub;
  w[3].pImageInfo = &bi3;
  w[4].pImageInfo = &si4;
  // single-pass terrain detail layers: textures in the element's custom
  // slots 1..3 (bindings 1, 3 and 5; terrain uses neither lightmap nor bump
  // map), planes in its data from index 4, 8 values per layer
  STexPicVK *layerTex[3] = {nullptr, nullptr, nullptr};
  int nTerrLayers = 0;
  VkDescriptorBufferInfo tub{m_FrameUBOBuf, m_FrameUBOOff, sizeof(TerrainUBO)};
  if (texGen && bTerrain && !m_bShadowPass)
  {
    TerrainUBO tu;
    memset(&tu, 0, sizeof(tu));
    const float *cd = (const float *)re->m_CustomData;
    for (int t = 0; t < 3; t++)
    {
      int bind = re->m_CustomTexBind[t + 1];
      STexPicVK *lt = bind > 0 ? UsableTexture(m_TexMan->GetByID(bind)) : nullptr;
      if (!lt)
        continue;
      const float *po = cd + 4 + t * 8;
      layerTex[t] = lt;
      tu.layerS[t][0] = po[0]; tu.layerS[t][1] = po[1]; tu.layerS[t][2] = po[2];
      tu.layerT[t][0] = po[4]; tu.layerT[t][1] = po[5]; tu.layerT[t][2] = po[6];
      nTerrLayers = t + 1;
    }
    if (nTerrLayers)
    {
      Vec3d cp = GetCamera().GetPos();
      tu.params[0] = (float)nTerrLayers;
      tu.params[1] = cd[3];
      tu.camera[0] = cp.x; tu.camera[1] = cp.y; tu.camera[2] = cp.z;
      Frame &fr = m_Frames[m_FrameIdx];
      const VkDeviceSize align = max((VkDeviceSize)256, m_PhysProps.limits.minUniformBufferOffsetAlignment);
      VkDeviceSize off = (fr.vbUsed + align - 1) & ~(align - 1);
      if (off + sizeof(tu) <= fr.vb.size)
      {
        memcpy((byte *)fr.vb.mapped + off, &tu, sizeof(tu));
        fr.vbUsed = off + sizeof(tu);
        tub.offset = off;
      }
      else
        nTerrLayers = 0;
    }
  }
  STexPicVK *l0 = layerTex[0] ? layerTex[0] : (layerTex[1] ? layerTex[1] : layerTex[2]);
  if (nTerrLayers)
  {
    for (int t = 0; t < 3; t++)
      if (!layerTex[t])
        layerTex[t] = l0;   // a gap gets weight 0 in the shader anyway
    ii[1] = {GetSampler(layerTex[0]->m_SamplerFlags), layerTex[0]->m_Img.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    bi3 = {GetSampler(layerTex[1]->m_SamplerFlags), layerTex[1]->m_Img.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  }
  STexPicVK *l2 = nTerrLayers ? layerTex[2] : tex;
  VkDescriptorImageInfo ii5{GetSampler(l2->m_SamplerFlags), l2->m_Img.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  if (!bShadowBinding)
    LEAF_EXIT(6);   // shadow resources are created at the first 3D frame
  w[5].pImageInfo = &ii5;
  w[6].pBufferInfo = &tub;
  m_pfnPushDescriptor(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_MeshLayout, 0, 7, w);

  MeshPush pc;
  const Mat4 &vpm = m_bShadowPass ? m_ShadowVP : bNearest ? m_ViewProjNear : m_ViewProj3D;
  Mat4 mvp = obj ? FromMatrix44(obj->m_Matrix) * vpm : vpm;
  memcpy(pc.mvp, mvp.m, sizeof(pc.mvp));
  int at = 0;
  switch (st & GS_ALPHATEST_MASK)
  {
    case GS_ALPHATEST_GREATER0: at = 1; break;
    case GS_ALPHATEST_LESS128: at = 2; break;
    case GS_ALPHATEST_GEQUAL128: at = 3; break;
    case GS_ALPHATEST_GEQUAL64: at = 4; break;
  }
  pc.params[1] = pc.params[3] = 0.0f;
  // Foliage and fences cut out by the material's alpha reference (the D3D9
  // techniques turn it into an alpha test; ours are not parsed).
  if (!at && pRes && pRes->m_AlphaRef > 0.0f && !blend)
  {
    at = 5;
    pc.params[1] = pRes->m_AlphaRef;
  }
  // Plant materials: their templates (hardware scripts, not loaded here)
  // alpha-test at 128; patch 0020 marks them.
  if (!at && !blend && (pShader->m_Flags3 & EF3_HASALPHATEST))
    at = 3;
  pc.params[0] = (float)at;
  if (g_DebugLevel >= 2)
  {
    char key[384];
    snprintf(key, sizeof(key), "%s | tex %s | vf%d prim%d texgen%d alpha%d blend%x light%d%s", pShader->m_Name.c_str(),
             tex->m_SearchName.c_str(), vf, (int)lb->m_nPrimetiveType, texGen ? 1 : 0, at, blend, lightMode,
             bTangents ? " tangents" : "");
    g_DrawLog[key]++;
  }
  pc.params[2] = texGen ? 1.0f : 0.0f;
  memcpy(pc.color, tint, sizeof(pc.color));
  memset(pc.texGenS, 0, sizeof(pc.texGenS));
  memset(pc.texGenT, 0, sizeof(pc.texGenT));
  // Distance fog (D3D9: linear table fog on view depth; the frame data has
  // its colour and range), not on the first-person weapon.
  pc.light[2] = (CRenderer::m_FS.m_bEnable && !bNearest && !(pShader->m_Flags & EF_FOGSHADER)) ? 1.0f : 0.0f;
  pc.light[0] = (float)lightMode;
  {
    uint32_t mask = 0;
    if ((lightMode == 1 || lightMode == 2) && obj)
      for (int i = 0; i < 32; i++)
        if ((obj->m_DynLMMask & (1u << i)) && m_FrameLightIndex[i] >= 0)
          mask |= 1u << m_FrameLightIndex[i];
    // the sun lights every lit object: vegetation and others leave it out of
    // their mask because the D3D9 path adds it separately
    if (lightMode == 1 && m_FrameSunSlot >= 0)
      mask |= 1u << m_FrameSunSlot;
    pc.light[1] = (float)mask;   // exact below 2^24; the shader reads it back as an integer
    if (mask >= (1u << 24))
      pc.light[1] = (float)(mask & 0xffffff);
  }
  pc.light[3] = g_LightmapScale;
  if (obj)
  {
    pc.ambient[0] = obj->m_AmbColor.x;
    pc.ambient[1] = obj->m_AmbColor.y;
    pc.ambient[2] = obj->m_AmbColor.z;
  }
  else
    pc.ambient[0] = pc.ambient[1] = pc.ambient[2] = 1.0f;
  // ambient.w bits: 1 normal map bound, 2 receives sun shadows (opaque
  // ground, architecture and lit objects; not water, layers or cut-out
  // leaves, whose own shadows would speckle them)
  {
    int bits = bumpTex ? 1 : 0;
    if (!water && !bLayer && !blend && !bNearest && at == 0)
      bits |= 2;
    pc.ambient[3] = (float)bits;
  }
  {
    Mat4 world = obj ? FromMatrix44(obj->m_Matrix) : Mat4();
    memcpy(pc.world, world.m, sizeof(pc.world));
  }
  if (water == 2)
    pc.params[3] = 3.0f;   // beach foam: the wave washes in and out (mesh.frag)
  if (bTerrain && texGen && !bLayer && !water)
    pc.params[3] = 4.0f;   // terrain sector: base x vertex alpha, then its single-pass layers
  if (bLayer)
  {
    const float *cd = (const float *)re->m_CustomData;
    pc.params[2] = 1.0f;
    pc.params[3] = 2.0f;                 // terrain detail layer
    pc.params[1] = cd[3] > 0.0f ? cd[3] : 1.0f;   // fade distance
    pc.texGenS[0] = cd[0]; pc.texGenS[1] = cd[1]; pc.texGenS[2] = cd[2]; pc.texGenS[3] = 0.0f;
    pc.texGenT[0] = cd[4]; pc.texGenT[1] = cd[5]; pc.texGenT[2] = cd[6]; pc.texGenT[3] = 0.0f;
  }
  if (water == 1)
  {
    pc.params[1] = (float)fmod(m_RP.m_RealTime, 3600.0);
    pc.params[3] = 1.0f;
    pc.params[2] = 1.0f;
    memcpy(pc.texGenS, waterS, sizeof(waterS));
    memcpy(pc.texGenT, waterT, sizeof(waterT));
  }
  if (texGen)
  {
    pc.texGenS[1] = texGen[2];
    pc.texGenS[3] = texGen[0];
    pc.texGenT[0] = texGen[2];
    pc.texGenT[3] = texGen[1];
  }
  vkCmdPushConstants(cmd, m_MeshLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);

  VkBuffer bufs[4] = {vbuf, m_DefaultAttribs.buf, m_DefaultAttribs.buf, m_DefaultAttribs.buf};
  VkDeviceSize offs[4] = {voff, 0, 0, 0};
  if (lmData)
  {
    if (!GeomBind(lmData, lmBytes, false, bufs[2], offs[2]))
      LEAF_EXIT(8);
  }
  if (bTangents)
  {
    if (!GeomBind(tangData, tangBytes, false, bufs[3], offs[3]))
      LEAF_EXIT(8);
  }
  vkCmdBindVertexBuffers(cmd, 0, 4, bufs, offs);
  vkCmdBindIndexBuffer(cmd, ibuf, ioff, VK_INDEX_TYPE_UINT16);

  const int nIndices = lb->m_Indices.m_nItems;
  auto drawRange = [&](VkPrimitiveTopology topo, int first, int count) {
    if (count <= 0 || first < 0 || first + count > nIndices)
      return;
    vkCmdSetPrimitiveTopology(cmd, topo);
    vkCmdDrawIndexed(cmd, (uint32_t)count, 1, (uint32_t)first, 0, 0);
    m_n3DDrawn++;
  };
  switch (lb->m_nPrimetiveType)
  {
    case R_PRIMV_TRIANGLES:
      drawRange(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, chunk->nFirstIndexId, chunk->nNumIndices);
      break;
    case R_PRIMV_TRIANGLE_STRIP:
      drawRange(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP, chunk->nFirstIndexId, chunk->nNumIndices);
      break;
    case R_PRIMV_TRIANGLE_FAN:
      drawRange(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN, chunk->nFirstIndexId, chunk->nNumIndices);
      break;
    case R_PRIMV_MULTI_STRIPS:
    {
      list2<CMatInfo> *mats = re->mfGetMatInfoList();
      if (mats)
        for (int i = 0; i < mats->Count(); i++)
          drawRange(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP, mats->Get(i)->nFirstIndexId, mats->Get(i)->nNumIndices);
      break;
    }
    case R_PRIMV_MULTI_GROUPS:
      for (int i = 0; i < (int)chunk->m_dwNumSections; i++)
      {
        SPrimitiveGroup *g = &chunk->m_pPrimitiveGroups[i];
        drawRange(g->type == PT_STRIP ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
                  chunk->nFirstIndexId + g->offsIndex, g->numIndices);
      }
      break;
  }
}


// ---------------------------------------------------------------------------
// Client polygons: particles, decals, muzzle flashes and other small polygons
// the game hands over in world space (CREClientPoly::mfPrepare copies them
// as they are), drawn with the shader's first pass: its texture and blend.

void CVKRenderer::DrawClientPoly(CREClientPoly *re, SShader *ef, SRenderShaderResources *pRes, CCObject *obj)
{
  if (re->mNumVerts < 3 || re->mNumIndices < 3 || !ef)
    return;
  SShaderPass *pass = FirstPass(ef);
  int st = pass ? (int)pass->m_RenderState : GS_DEPTHWRITE;
  // Particle sprites carry their blend state and texture on the object
  // (CObjManager::AddPolygonToRenderer: m_RenderState, m_NumCM).
  STexPicVK *tex = nullptr;
  if (obj && obj->m_RenderState)
    st = (int)obj->m_RenderState;
  if (obj && obj->m_NumCM > 0)
    tex = UsableTexture(m_TexMan->GetByID(obj->m_NumCM));
  if (st & GS_NOCOLMASK)
    return;
  if (!tex)
    tex = ResTexture(pRes, EFTT_DIFFUSE, ef);
  if (!tex && pass && pass->m_TUnits.Num())
  {
    STexPic *tp = pass->m_TUnits[0].m_TexPic;
    if (!tp && pass->m_TUnits[0].m_AnimInfo && pass->m_TUnits[0].m_AnimInfo->m_TexPics.Num())
      tp = pass->m_TUnits[0].m_AnimInfo->m_TexPics[0];
    tex = UsableTexture(tp);
  }
  if (!tex)
    tex = White3D();
  if (!tex)
    return;

  struct_VERTEX_FORMAT_P3F_COL4UB_TEX2F v[MAX_CLIENTPOLY_VERTS];
  ushort idx[(MAX_CLIENTPOLY_VERTS - 2) * 3];
  const int nv = min((int)re->mNumVerts, (int)MAX_CLIENTPOLY_VERTS);
  const int ni = min((int)re->mNumIndices, (int)((MAX_CLIENTPOLY_VERTS - 2) * 3));
  for (int i = 0; i < nv; i++)
  {
    v[i].xyz = re->mVerts[i].vert;
    v[i].color = re->mVerts[i].color;
    v[i].st[0] = re->mVerts[i].dTC[0];
    v[i].st[1] = re->mVerts[i].dTC[1];
  }
  for (int i = 0; i < ni; i++)
    idx[i] = re->mIndices[i] < nv ? re->mIndices[i] : 0;

  const bool bNearest = obj && (obj->m_ObjFlags & FOB_NEAREST);
  const Mat4 &vpm = bNearest ? m_ViewProjNear : m_ViewProj3D;
  const Mat4 mvp = obj ? FromMatrix44(obj->m_Matrix) * vpm : vpm;

  const int prevState = m_CurState, prevCull = m_CullMode;
  STexPicVK *prevTex = m_pCurTex;
  const bool prevTMU = m_bTMUEnabled;
  m_CurState = st;
  m_CullMode = R_CULL_DISABLE;
  m_pCurTex = tex;
  m_bTMUEnabled = true;
  Draw(v, nv, idx, ni, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, mvp, 0);
  m_CurState = prevState;
  m_CullMode = prevCull;
  m_pCurTex = prevTex;
  m_bTMUEnabled = prevTMU;
}

// ---------------------------------------------------------------------------
// Screen effects (CREScreenProcess, the last list): the gameplay ones, after
// the D3D9 renderer's low-spec path (D3DScreenRender.cpp, mfDrawLowSpec):
// CryVision / night vision, the flash bang, colour transfer and screen fades,
// with the same timers. Blur, glare, motion blur and depth of field are left
// out for now.

// the flash bang's brightness over its time-out: the cubic through
// (0, 0, 1, 0.5) the D3D9 renderer uses
static float FlashBangBrightness(float t)
{
  const float p1 = 0.0f, p2 = 0.0f, p3 = 1.0f, p4 = 0.5f;
  const float t2 = t * t;
  return ((-p1 * 2.0f + p2 * 5.0f - p3 * 4.0f + p4) / 6.0f) * t2 * t + (p1 + p3 - 2.0f * p2) * t2 +
         ((-4.0f * p1 + p2 + p3 * 4.0f - p4) / 6.0f) * t + p2;
}

void CVKRenderer::DrawScreenProcess(CREScreenProcess *re)
{
  CScreenVars *v = re->GetVars();
  if (!v)
    return;
  v->m_iNightVisionActive = CRenderer::CV_r_cryvision;
  const float dt = iTimer->GetFrameTime();
  Mat4 ortho = Mat4::OrthoOffCenterLH(0, 1, 1, 0, -1, 1);   // 0..1 across the screen, y down
  const int prevState = m_CurState, prevCull = m_CullMode;
  STexPicVK *prevTex = m_pCurTex;
  const bool prevTMU = m_bTMUEnabled;
  m_CullMode = R_CULL_DISABLE;
  m_bTMUEnabled = true;
  m_pCurTex = White3D();
  auto quad = [&](float r, float g, float b, float a, int state) {
    if (!m_pCurTex)
      return;
    UCol c;
    c.bcolor[0] = (byte)(255.0f * min(1.0f, max(0.0f, b)));   // B8G8R8A8
    c.bcolor[1] = (byte)(255.0f * min(1.0f, max(0.0f, g)));
    c.bcolor[2] = (byte)(255.0f * min(1.0f, max(0.0f, r)));
    c.bcolor[3] = (byte)(255.0f * min(1.0f, max(0.0f, a)));
    struct_VERTEX_FORMAT_P3F_COL4UB_TEX2F q[4];
    const float xy[4][2] = {{0, 0}, {0, 1}, {1, 0}, {1, 1}};
    for (int i = 0; i < 4; i++)
    {
      q[i].xyz = Vec3(xy[i][0], xy[i][1], 0);
      q[i].color = c;
      q[i].st[0] = xy[i][0];
      q[i].st[1] = xy[i][1];
    }
    m_CurState = state | GS_NODEPTHTEST;
    Draw(q, 4, nullptr, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP, ortho, 0);
  };

  // CryVision (heat vision binoculars) and night vision: a cold lift, then a
  // tint multiplied in
  if (v->m_iNightVisionActive)
  {
    quad(0.0f, 0.2f, 0.3f, 1.0f, GS_BLSRC_ONE | GS_BLDST_ONE);
    quad(0.4f, 0.6f, 0.8f, 1.0f, GS_BLSRC_DSTCOL | GS_BLDST_SRCCOL);
  }
  if (v->m_bColorTransferActive)
    quad(v->m_pColorTransferColor.r, v->m_pColorTransferColor.g, v->m_pColorTransferColor.b,
         min(1.0f, v->m_fColorTransferAmount), GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA);
  // flash bang: white, fading over its time-out
  if (v->m_bFlashBangActive)
  {
    float k = FlashBangBrightness(v->m_fFlashBangTimeOut);
    quad(k, k, k, 1.0f, GS_BLSRC_ONE | GS_BLDST_ONE);
    float scale = v->m_fFlashBangTimeScale ? 1.0f / v->m_fFlashBangTimeScale : 1.0f;
    v->m_fFlashBangTimeOut -= scale * dt;
    if (v->m_fFlashBangTimeOut <= 0.01f)
    {
      v->m_bFlashBangActive = 0;
      v->m_fFlashBangTimeOut = 1.0f;
    }
  }
  // screen fade (death, level changes): the fade colour over everything,
  // after its pre-delay; the HUD fades with it
  if (v->m_bFadeActive)
  {
    float sign = v->m_fFadeTime < 0.0f ? -1.0f : 1.0f;
    if (v->m_fFadeCurrPreTime >= v->m_fFadePreTime)
    {
      v->m_fFadeCurrTime -= dt;
      if (v->m_fFadeCurrTime < 0.0f)
      {
        v->m_fFadeCurrTime = 0.0f;
        v->m_fFadePreTime = 0.0f;
        v->m_bFadeActive = 0;
        v->m_fFadeCurrPreTime = 0.0f;
      }
    }
    float step = fabsf(v->m_fFadeTime) > 1e-4f ? v->m_fFadeCurrTime / fabsf(v->m_fFadeTime) : 0.0f;
    if (sign > 0.0f)
      step = 1.0f - step;
    v->m_fFadeCurrPreTime += 1.0f;
    v->m_pFadeCurrColor.set(v->m_pFadeColor.r, v->m_pFadeColor.g, v->m_pFadeColor.b, step);
    if (ICVar *hud = iConsole->GetCVar("hud_fadeamount"))
      hud->Set(1 - step);
    quad(v->m_pFadeCurrColor.r, v->m_pFadeCurrColor.g, v->m_pFadeCurrColor.b, step,
         GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA);
  }
  m_CurState = prevState;
  m_CullMode = prevCull;
  m_pCurTex = prevTex;
  m_bTMUEnabled = prevTMU;
}

// ---------------------------------------------------------------------------
// Sky: the sky box faces around the camera, as CRESky::mfDraw does (pass 0),
// with no depth test; the sides reach below the horizon by an amount that
// follows the camera's height above the water.

void CVKRenderer::DrawSky(CRESky *re, SShader *ef)
{
  if (!ef->m_Sky || !ef->m_Sky->m_SkyBox[0] || !ef->m_Sky->m_SkyBox[1] || !ef->m_Sky->m_SkyBox[2])
    return;
  const float S = SKY_BOX_SIZE;
  Vec3d camera = GetCamera().GetPos();
  Matrix44 m;
  m.SetIdentity();
  m.SetTranslationOLD(camera);
  const Mat4 mvp = FromMatrix44(m) * m_ViewProj3D;

  camera.z = max(0.0f, camera.z);
  float fWaterCamDiff = max(0.0f, camera.z - re->m_fTerrainWaterLevel);
  float fMaxDist = iSystem->GetI3DEngine()->GetMaxViewDist() / 1024.f;
  float P = fWaterCamDiff / 128 + max(0.0f, fWaterCamDiff * 0.03f / fMaxDist);
  float D = fWaterCamDiff / 10.0f * S / 124.0f - P + 8;
  P *= re->m_fSkyBoxStretching;
  if (re->m_fTerrainWaterLevel > camera.z && SRendItem::m_RecurseLevel == 1)
    P = D = fWaterCamDiff;

  const int prevState = m_CurState, prevCull = m_CullMode;
  STexPicVK *prevTex = m_pCurTex;
  const bool prevTMU = m_bTMUEnabled;
  m_CurState = GS_NODEPTHTEST | (re->m_fAlpha < 1.f ? (GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA) : 0);
  m_CullMode = R_CULL_DISABLE;
  m_bTMUEnabled = true;
  m_bForceClamp = true;
  UCol c;
  c.bcolor[0] = c.bcolor[1] = c.bcolor[2] = 255;
  c.bcolor[3] = (byte)(255.f * min(1.0f, max(0.0f, re->m_fAlpha)));

  auto face = [&](STexPic *tex, const float (*pos)[3], const float (*uv)[2], int n) {
    struct_VERTEX_FORMAT_P3F_COL4UB_TEX2F v[6];
    for (int i = 0; i < n; i++)
    {
      v[i].xyz = Vec3(pos[i][0], pos[i][1], pos[i][2]);
      v[i].color = c;
      v[i].st[0] = uv[i][0];
      v[i].st[1] = uv[i][1];
    }
    m_pCurTex = UsableTexture(tex);
    if (m_pCurTex)
      Draw(v, n, nullptr, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP, mvp, 0);
  };
  { // top
    const float p[4][3] = {{S, -S, S}, {-S, -S, S}, {S, S, S}, {-S, S, S}};
    const float t[4][2] = {{1, 0}, {0, 0}, {1, 1}, {0, 1}};
    face(ef->m_Sky->m_SkyBox[2], p, t, 4);
  }
  const float tSide[6][2] = {{1, 0}, {0, 0}, {1, 0.5f}, {0, 0.5f}, {1, 0.5f}, {0, 0.5f}};
  const float tSide2[6][2] = {{1, 1}, {0, 1}, {1, 0.5f}, {0, 0.5f}, {1, 0.5f}, {0, 0.5f}};
  { // s
    const float p[6][3] = {{-S, -S, S}, {S, -S, S}, {-S, -S, -P}, {S, -S, -P}, {-S, -S, -D}, {S, -S, -D}};
    face(ef->m_Sky->m_SkyBox[1], p, tSide, 6);
  }
  { // e
    const float p[6][3] = {{-S, S, S}, {-S, -S, S}, {-S, S, -P}, {-S, -S, -P}, {-S, S, -D}, {-S, -S, -D}};
    face(ef->m_Sky->m_SkyBox[1], p, tSide2, 6);
  }
  { // n
    const float p[6][3] = {{S, S, S}, {-S, S, S}, {S, S, -P}, {-S, S, -P}, {S, S, -D}, {-S, S, -D}};
    face(ef->m_Sky->m_SkyBox[0], p, tSide, 6);
  }
  { // w
    const float p[6][3] = {{S, -S, S}, {S, S, S}, {S, -S, -P}, {S, S, -P}, {S, -S, -D}, {S, S, -D}};
    face(ef->m_Sky->m_SkyBox[0], p, tSide2, 6);
  }
  m_bForceClamp = false;

  // Cloud layer (CRESky::DrawSkySphere, the sky shader's second pass): a
  // shallow dome over the camera that fades out towards the horizon, with
  // the pass's texture drifting slowly and its blend state.
  if (ef->m_Passes.Num() > 1 && ef->m_Passes[1].m_TUnits.Num())
  {
    SShaderPass &cp = ef->m_Passes[1];
    STexPic *ctp = cp.m_TUnits[0].m_TexPic;
    if (!ctp && cp.m_TUnits[0].m_AnimInfo && cp.m_TUnits[0].m_AnimInfo->m_TexPics.Num())
      ctp = cp.m_TUnits[0].m_AnimInfo->m_TexPics[0];
    if ((m_pCurTex = UsableTexture(ctp)) != nullptr)
    {
      const float nWSize = 256.0f / 16.0f, fHeight = ef->m_Sky->m_fSkyLayerHeight;
      const float t = (float)fmod(m_RP.m_RealTime, 10000.0) * 0.004f;
      int cst = (int)cp.m_RenderState;
      if (!(cst & GS_BLEND_MASK))
        cst |= GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA;
      m_CurState = (cst & ~GS_DEPTHWRITE) | GS_NODEPTHTEST;
      float a_out = 1.0f;
      for (int r = 0; r < 3; r++)
      {
        float a_in = a_out;
        a_out = 1.0f - r / 2.0f;
        a_out *= a_out; a_out *= a_out; a_out *= a_out;
        struct_VERTEX_FORMAT_P3F_COL4UB_TEX2F v[20];
        int n = 0;
        for (int i = 0; i <= 360; i += 40)
        {
          float rad = i * (gf_PI / 180.0f);
          for (int k = 0; k < 2; k++)
          {
            float rr = (float)(r + k);
            v[n].xyz = Vec3(sinf(rad) * nWSize * rr, cosf(rad) * nWSize * rr, fHeight + 8 - rr * 8);
            v[n].color.bcolor[0] = v[n].color.bcolor[1] = v[n].color.bcolor[2] = 255;
            v[n].color.bcolor[3] = (byte)(255.0f * min(1.0f, max(0.0f, (k ? a_out : a_in) * re->m_fAlpha)));
            v[n].st[0] = v[n].xyz.x / (nWSize * 3) + t;
            v[n].st[1] = v[n].xyz.y / (nWSize * 3) + t * 0.6f;
            n++;
          }
        }
        Draw(v, n, nullptr, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP, mvp, 0);
      }
    }
  }
  m_CurState = prevState;
  m_CullMode = prevCull;
  m_pCurTex = prevTex;
  m_bTMUEnabled = prevTMU;
}

void CVKRenderer::DrawRenderItem(SRendItemPre *ri)
{
  int nObject, nFog;
  SShader *pShader, *pShaderState;
  SRenderShaderResources *pRes;
  SRendItem::mfGet(ri->SortVal, &nObject, &pShader, &pShaderState, &nFog, &pRes);
  CRendElement *re = ri->Item;
  if (!re || !pShader)
    return;
  m_n3DItems++;
  g_TypeCount[re->mfGetType() & 63]++;
  CCObject *obj = (nObject > 0 && m_RP.m_VisObjects) ? m_RP.m_VisObjects[nObject] : nullptr;
  switch (re->mfGetType())
  {
    case eDATA_OcLeaf:
      DrawLeaf((CREOcLeaf *)re, pShader, pRes, obj);
      break;
    case eDATA_ScreenProcess:
      if (m_bShadowPass)
        break;
      DrawScreenProcess((CREScreenProcess *)re);
      m_n3DDrawn++;
      break;
    case eDATA_ClientPoly:
      if (m_bShadowPass)
        break;
      DrawClientPoly((CREClientPoly *)re, pShader, pRes, obj);
      m_n3DDrawn++;
      break;
    case eDATA_Sky:
      if (m_bShadowPass)
        break;
      DrawSky((CRESky *)re, pShader);
      m_n3DDrawn++;
      break;
    default:
      break;   // terrain, sky, water, particles, ...: later stages
  }
}

void CVKRenderer::EF_EndEf3D(int nFlags)
{
  m_RP.m_RealTime = iTimer->GetCurrTime();
  const int rl = SRendItem::m_RecurseLevel;
  // Only the main view for now: recursion levels above 1 render into
  // textures (reflections, sprites), which come with the stages that use them.
  if (rl == 1 && m_bInFrame && m_bRendering)
  {
    GeomReclaim();
    m_n3DItems = m_n3DDrawn = 0;
    // Particles, decals and other polygons the game hands over during the
    // frame become render items here, as in the D3D9 pipeline.
    EF_UpdateSplashes(m_RP.m_RealTime);
    EF_AddClientPolys3D();
    // sort the lists first: the shadow pass walks them too
    static const int sortLists[] = {EFSLIST_PREPROCESS_ID, EFSLIST_GENERAL_ID, EFSLIST_LAST_ID};
    for (int list : sortLists)
    {
      int nums = SRendItem::m_StartRI[rl - 1][list];
      int nume = SRendItem::m_RendItems[list].Num();
      if (nume - nums > 1)
        SRendItem::mfSort(&SRendItem::m_RendItems[list][nums], nume - nums);
    }
    ShadowPass(rl);
    if (!UploadFrameData())
      return;
    // Distant vegetation: the D3D9 renderer swaps trees for sprites it renders
    // into textures (MakeSprite); this renderer keeps them as models instead,
    // out to about the fog distance, unless the player has chosen a ratio.
    static bool s_bSpriteRatioSet = false;
    if (!s_bSpriteRatioSet)
    {
      if (ICVar *cv = iConsole->GetCVar("e_vegetation_sprites_distance_ratio"))
      {
        s_bSpriteRatioSet = true;
        if (cv->GetFVal() == 1.0f)
        {
          cv->Set(3.0f);
          iLog->Log("Vulkan renderer: e_vegetation_sprites_distance_ratio 3 (trees stay models further out)");
        }
      }
    }
    static const int order[] = {EFSLIST_PREPROCESS_ID, EFSLIST_STENCIL_ID, EFSLIST_GENERAL_ID,
                                EFSLIST_UNSORTED_ID, EFSLIST_DISTSORT_ID, EFSLIST_LAST_ID};
    for (int list : order)
    {
      int nums = SRendItem::m_StartRI[rl - 1][list];
      int nume = SRendItem::m_RendItems[list].Num();
      if (nume - nums < 1)
        continue;
      if (list == EFSLIST_DISTSORT_ID)
        SRendItem::mfSortByDist(&SRendItem::m_RendItems[list][nums], nume - nums);
      for (int i = nums; i < nume; i++)
        DrawRenderItem(&SRendItem::m_RendItems[list][i]);
    }
    AAPass();
  }
  static const bool s_bDebug = getenv("FC_VK_DEBUG") != nullptr;
  if (s_bDebug && rl == 1 && (m_nFrame % 50) == 0)
  {
    fprintf(stderr, "VK3D frame %d: items %d drawn %d inframe %d rendering %d geom %zu chunks %zu\n", m_nFrame, m_n3DItems, m_n3DDrawn,
            (int)m_bInFrame, (int)m_bRendering, m_Geom.size(), m_GeomChunks.size());
    fprintf(stderr, "  exits:"); for (int i = 0; i < 11; i++) fprintf(stderr, " %d", g_LeafExit[i]); fprintf(stderr, "\n  types:");
    for (int i = 0; i < 64; i++) if (g_TypeCount[i]) fprintf(stderr, " %d:%d", i, g_TypeCount[i]);
    fprintf(stderr, "\n");
  }
  if (g_DebugLevel >= 2 && rl == 1 && (m_nFrame % 300) == 0)
  {
    fprintf(stderr, "VKDRAWS frame %d (%zu kinds):\n", m_nFrame, g_DrawLog.size());
    for (auto &e : g_DrawLog)
      fprintf(stderr, "  %6d  %s\n", e.second, e.first.c_str());
  }
  if (rl == 1 && (m_nFrame % 300) == 0)
    g_DrawLog.clear();
  EF_RemovePolysFromScene();
  SRendItem::m_RecurseLevel--;
}

