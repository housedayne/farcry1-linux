// Vulkan renderer: pipelines, render state and the 2D drawing calls
// (Draw2dImage, fonts, dynamic vertex buffers), following the D3D9 renderer.
#include "vk_renderer.h"

#include <string.h>
#include <math.h>

#include "ui_vert.h"
#include "ui_frag.h"

using vk::Mat4;

// ---------------------------------------------------------------------------
// Matrices (D3DX conventions: row vectors, v * M)

Mat4 Mat4::Identity()
{
  Mat4 r;
  memset(r.m, 0, sizeof(r.m));
  r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
  return r;
}

Mat4 Mat4::OrthoOffCenterLH(float l, float r, float b, float t, float zn, float zf)
{
  Mat4 o = Identity();
  o.m[0] = 2.0f / (r - l);
  o.m[5] = 2.0f / (t - b);
  o.m[10] = 1.0f / (zf - zn);
  o.m[12] = (l + r) / (l - r);
  o.m[13] = (t + b) / (b - t);
  o.m[14] = zn / (zn - zf);
  return o;
}

Mat4 Mat4::OrthoOffCenterRH(float l, float r, float b, float t, float zn, float zf)
{
  Mat4 o = OrthoOffCenterLH(l, r, b, t, zn, zf);
  o.m[10] = 1.0f / (zn - zf);
  return o;
}

Mat4 Mat4::operator*(const Mat4 &o) const
{
  Mat4 r;
  for (int i = 0; i < 4; i++)
    for (int j = 0; j < 4; j++)
    {
      float s = 0;
      for (int k = 0; k < 4; k++)
        s += m[i * 4 + k] * o.m[k * 4 + j];
      r.m[i * 4 + j] = s;
    }
  return r;
}

// ---------------------------------------------------------------------------
// Pipelines

struct PushConsts
{
  float mvp[16];
  float params[4];
};

bool CVKRenderer::CreatePipelineLayout()
{
  VkDescriptorSetLayoutBinding b{};
  b.binding = 0;
  b.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  b.descriptorCount = 1;
  b.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
  VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  li.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
  li.bindingCount = 1;
  li.pBindings = &b;
  if (vkCreateDescriptorSetLayout(m_Device, &li, nullptr, &m_SetLayout) != VK_SUCCESS)
    return false;

  VkPushConstantRange pr{};
  pr.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
  pr.size = sizeof(PushConsts);
  VkPipelineLayoutCreateInfo pi{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  pi.setLayoutCount = 1;
  pi.pSetLayouts = &m_SetLayout;
  pi.pushConstantRangeCount = 1;
  pi.pPushConstantRanges = &pr;
  if (vkCreatePipelineLayout(m_Device, &pi, nullptr, &m_PipeLayout) != VK_SUCCESS)
    return false;

  VkShaderModuleCreateInfo si{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
  si.codeSize = sizeof(ui_vert_spv);
  si.pCode = ui_vert_spv;
  if (vkCreateShaderModule(m_Device, &si, nullptr, &m_VS) != VK_SUCCESS)
    return false;
  si.codeSize = sizeof(ui_frag_spv);
  si.pCode = ui_frag_spv;
  if (vkCreateShaderModule(m_Device, &si, nullptr, &m_FS) != VK_SUCCESS)
    return false;
  return true;
}

VkBlendFactor VKSrcBlend(int v)
{
  switch (v)
  {
    case GS_BLSRC_ZERO: return VK_BLEND_FACTOR_ZERO;
    case GS_BLSRC_ONE: return VK_BLEND_FACTOR_ONE;
    case GS_BLSRC_DSTCOL: return VK_BLEND_FACTOR_DST_COLOR;
    case GS_BLSRC_ONEMINUSDSTCOL: return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
    case GS_BLSRC_SRCALPHA: return VK_BLEND_FACTOR_SRC_ALPHA;
    case GS_BLSRC_ONEMINUSSRCALPHA: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case GS_BLSRC_DSTALPHA: return VK_BLEND_FACTOR_DST_ALPHA;
    case GS_BLSRC_ONEMINUSDSTALPHA: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    case GS_BLSRC_ALPHASATURATE: return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
  }
  return VK_BLEND_FACTOR_ONE;
}

VkBlendFactor VKDstBlend(int v)
{
  switch (v)
  {
    case GS_BLDST_ZERO: return VK_BLEND_FACTOR_ZERO;
    case GS_BLDST_ONE: return VK_BLEND_FACTOR_ONE;
    case GS_BLDST_SRCCOL: return VK_BLEND_FACTOR_SRC_COLOR;
    case GS_BLDST_ONEMINUSSRCCOL: return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case GS_BLDST_SRCALPHA: return VK_BLEND_FACTOR_SRC_ALPHA;
    case GS_BLDST_ONEMINUSSRCALPHA: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case GS_BLDST_DSTALPHA: return VK_BLEND_FACTOR_DST_ALPHA;
    case GS_BLDST_ONEMINUSDSTALPHA: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
  }
  return VK_BLEND_FACTOR_ZERO;
}

// blendBits: GS_BLEND_MASK part of the state (0 = blending off).
// colorMask: VkColorComponentFlags. lines: line topology class.
VkPipeline CVKRenderer::GetPipeline(int blendBits, int colorMask, bool lines)
{
  uint32_t key = (uint32_t)blendBits | ((uint32_t)colorMask << 8) | (lines ? 0x1000u : 0u);
  auto it = m_Pipelines.find(key);
  if (it != m_Pipelines.end())
    return it->second;

  VkPipelineShaderStageCreateInfo stages[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                               {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
  stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
  stages[0].module = m_VS;
  stages[0].pName = "main";
  stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
  stages[1].module = m_FS;
  stages[1].pName = "main";

  VkVertexInputBindingDescription bind{0, sizeof(struct_VERTEX_FORMAT_P3F_COL4UB_TEX2F), VK_VERTEX_INPUT_RATE_VERTEX};
  VkVertexInputAttributeDescription attrs[3] = {
    {0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
    {1, 0, VK_FORMAT_B8G8R8A8_UNORM, 12},
    {2, 0, VK_FORMAT_R32G32_SFLOAT, 16},
  };
  VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  vi.vertexBindingDescriptionCount = 1;
  vi.pVertexBindingDescriptions = &bind;
  vi.vertexAttributeDescriptionCount = 3;
  vi.pVertexAttributeDescriptions = attrs;

  VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
  ia.topology = lines ? VK_PRIMITIVE_TOPOLOGY_LINE_LIST : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

  VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
  vp.viewportCount = 1;
  vp.scissorCount = 1;

  VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
  rs.polygonMode = VK_POLYGON_MODE_FILL;
  rs.lineWidth = 1.0f;

  VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
  ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

  VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};

  VkPipelineColorBlendAttachmentState ba{};
  ba.colorWriteMask = (VkColorComponentFlags)colorMask;
  if (blendBits)
  {
    ba.blendEnable = VK_TRUE;
    int src = blendBits & GS_BLSRC_MASK, dst = blendBits & GS_BLDST_MASK;
    ba.srcColorBlendFactor = src ? VKSrcBlend(src) : VK_BLEND_FACTOR_ONE;
    ba.dstColorBlendFactor = dst ? VKDstBlend(dst) : VK_BLEND_FACTOR_ZERO;
    ba.colorBlendOp = VK_BLEND_OP_ADD;
    ba.srcAlphaBlendFactor = ba.srcColorBlendFactor;
    ba.dstAlphaBlendFactor = ba.dstColorBlendFactor;
    // Alpha factors cannot use colour terms; D3D9 applies the same factor's
    // alpha part, which these are.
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
  rci.colorAttachmentCount = 1;
  rci.pColorAttachmentFormats = &m_SwapFormat;
  rci.depthAttachmentFormat = m_DepthFormat;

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
  gi.layout = m_PipeLayout;

  VkPipeline p = VK_NULL_HANDLE;
  if (vkCreateGraphicsPipelines(m_Device, VK_NULL_HANDLE, 1, &gi, nullptr, &p) != VK_SUCCESS)
    iLog->LogError("Vulkan: pipeline creation failed (state 0x%x)", key);
  m_Pipelines[key] = p;
  return p;
}

VkSampler CVKRenderer::GetSampler(int flags)
{
  auto it = m_Samplers.find(flags);
  if (it != m_Samplers.end())
    return it->second;
  VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  VkFilter f = (flags & VKS_POINT) ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
  si.magFilter = f;
  si.minFilter = f;
  si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
  VkSamplerAddressMode am = (flags & VKS_CLAMP) ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT;
  si.addressModeU = si.addressModeV = si.addressModeW = am;
  si.minLod = 0.0f;
  si.maxLod = (flags & VKS_NOMIPS) ? 0.0f : VK_LOD_CLAMP_NONE;
  // anisotropic filtering for mipmapped textures: keeps ground and walls seen
  // at a slant sharp
  if (!(flags & (VKS_NOMIPS | VKS_POINT)) && m_MaxAniso > 1.0f)
  {
    si.anisotropyEnable = VK_TRUE;
    si.maxAnisotropy = m_MaxAniso < 16.0f ? m_MaxAniso : 16.0f;
  }
  VkSampler s = VK_NULL_HANDLE;
  vkCreateSampler(m_Device, &si, nullptr, &s);
  m_Samplers[flags] = s;
  return s;
}

// ---------------------------------------------------------------------------
// Draw

void CVKRenderer::Draw(const struct_VERTEX_FORMAT_P3F_COL4UB_TEX2F *pVerts, int nVerts, const ushort *pInds, int nInds,
                       VkPrimitiveTopology topology, const Mat4 &mvp, int colorOp)
{
  if (!m_bInFrame || !m_bRendering || nVerts <= 0)
    return;
  Frame &f = m_Frames[m_FrameIdx];

  VkDeviceSize vbytes = (VkDeviceSize)nVerts * sizeof(struct_VERTEX_FORMAT_P3F_COL4UB_TEX2F);
  VkDeviceSize ibytes = pInds ? (VkDeviceSize)nInds * sizeof(ushort) : 0;
  VkDeviceSize voff = (f.vbUsed + 15) & ~(VkDeviceSize)15;
  VkDeviceSize ioff = (voff + vbytes + 3) & ~(VkDeviceSize)3;
  if (ioff + ibytes > f.vb.size)
  {
    static bool warned = false;
    if (!warned)
      iLog->LogWarning("Vulkan renderer: per-frame vertex buffer full; dropping draws");
    warned = true;
    return;
  }
  memcpy((byte *)f.vb.mapped + voff, pVerts, (size_t)vbytes);
  if (pInds)
    memcpy((byte *)f.vb.mapped + ioff, pInds, (size_t)ibytes);
  f.vbUsed = ioff + ibytes;

  const int st = m_CurState;
  int blend = st & GS_BLEND_MASK;
  if ((blend & GS_BLDST_MASK) > GS_BLDST_ONEMINUSDSTALPHA)   // GS_BUMP/GS_ENV/GS_DXT* are not blend modes
    blend &= GS_BLSRC_MASK;
  int cmask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
  if (st & GS_NOCOLMASK)
    cmask = 0;
  else if (st & GS_COLMASKONLYALPHA)
    cmask = VK_COLOR_COMPONENT_A_BIT;
  else if (st & GS_COLMASKONLYRGB)
    cmask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
  bool lines = topology == VK_PRIMITIVE_TOPOLOGY_LINE_LIST || topology == VK_PRIMITIVE_TOPOLOGY_LINE_STRIP;
  VkPipeline pipe = GetPipeline(blend, cmask, lines);
  if (!pipe)
    return;

  VkCommandBuffer cmd = f.cmd;
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
  ApplyDynamicState(cmd);
  vkCmdSetPrimitiveTopology(cmd, topology);

  // Texture (white when texturing is off or the texture has no image).
  STexPicVK *tp = m_pCurTex;
  if (!m_bTMUEnabled || !tp || !tp->m_bHasImage)
  {
    STexPic *w = m_TexMan->m_Text_White;
    tp = (w && ((STexPicVK *)w)->m_bHasImage) ? (STexPicVK *)w : nullptr;
  }
  if (!tp)
    return;   // nothing to sample yet (default textures not loaded)
  int sflags = tp->m_SamplerFlags | (m_bForceClamp ? VKS_CLAMP : 0);
  if (m_bFontMode)
    sflags = (sflags & VKS_CLAMP) | VKS_NOMIPS | (m_FontFilter == FILTER_NONE ? VKS_POINT : 0);
  VkDescriptorImageInfo ii{GetSampler(sflags), tp->m_Img.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
  w.dstBinding = 0;
  w.descriptorCount = 1;
  w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  w.pImageInfo = &ii;
  m_pfnPushDescriptor(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_PipeLayout, 0, 1, &w);

  PushConsts pc;
  memcpy(pc.mvp, mvp.m, sizeof(pc.mvp));
  int at = 0;
  switch (st & GS_ALPHATEST_MASK)
  {
    case GS_ALPHATEST_GREATER0: at = 1; break;
    case GS_ALPHATEST_LESS128: at = 2; break;
    case GS_ALPHATEST_GEQUAL128: at = 3; break;
    case GS_ALPHATEST_GEQUAL64: at = 4; break;
  }
  pc.params[0] = (float)at;
  pc.params[1] = (float)colorOp;
  pc.params[2] = pc.params[3] = 0.0f;
  vkCmdPushConstants(cmd, m_PipeLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);

  vkCmdBindVertexBuffers(cmd, 0, 1, &f.vb.buf, &voff);
  if (pInds)
  {
    vkCmdBindIndexBuffer(cmd, f.vb.buf, ioff, VK_INDEX_TYPE_UINT16);
    vkCmdDrawIndexed(cmd, (uint32_t)nInds, 1, 0, 0, 0);
  }
  else
    vkCmdDraw(cmd, (uint32_t)nVerts, 1, 0, 0);
}

void CVKRenderer::ApplyDynamicState(VkCommandBuffer cmd)
{
  // D3D9 viewports are top-left based; a negative height flips Vulkan's
  // y-down clip space so the engine's D3D matrices work unchanged.
  VkViewport vp;
  vp.x = (float)m_VX;
  vp.y = (float)(m_VY + m_VHeight);
  vp.width = (float)(m_VWidth > 0 ? m_VWidth : 1);
  vp.height = -(float)(m_VHeight > 0 ? m_VHeight : 1);
  vp.minDepth = 0.0f;
  vp.maxDepth = 1.0f;
  vkCmdSetViewport(cmd, 0, 1, &vp);

  int x0 = m_VX, y0 = m_VY, x1 = m_VX + m_VWidth, y1 = m_VY + m_VHeight;
  if (m_bScissor)
  {
    x0 = m_ScX;
    y0 = m_ScY;
    x1 = m_ScX + m_ScW;
    y1 = m_ScY + m_ScH;
  }
  x0 = std::max(0, std::min(x0, (int)m_SwapExtent.width));
  y0 = std::max(0, std::min(y0, (int)m_SwapExtent.height));
  x1 = std::max(x0, std::min(x1, (int)m_SwapExtent.width));
  y1 = std::max(y0, std::min(y1, (int)m_SwapExtent.height));
  VkRect2D sc{{x0, y0}, {(uint32_t)(x1 - x0), (uint32_t)(y1 - y0)}};
  vkCmdSetScissor(cmd, 0, 1, &sc);

  VkCullModeFlags cull = VK_CULL_MODE_NONE;
  if (m_CullMode == R_CULL_BACK) cull = VK_CULL_MODE_BACK_BIT;
  else if (m_CullMode == R_CULL_FRONT) cull = VK_CULL_MODE_FRONT_BIT;
  vkCmdSetCullMode(cmd, cull);
  vkCmdSetFrontFace(cmd, VK_FRONT_FACE_CLOCKWISE);

  const int st = m_CurState;
  vkCmdSetDepthTestEnable(cmd, (st & GS_NODEPTHTEST) ? VK_FALSE : VK_TRUE);
  vkCmdSetDepthWriteEnable(cmd, (st & GS_DEPTHWRITE) ? VK_TRUE : VK_FALSE);
  VkCompareOp op = VK_COMPARE_OP_LESS_OR_EQUAL;
  if (st & GS_DEPTHFUNC_EQUAL) op = VK_COMPARE_OP_EQUAL;
  else if (st & GS_DEPTHFUNC_GREAT) op = VK_COMPARE_OP_GREATER;
  vkCmdSetDepthCompareOp(cmd, op);
}

// ---------------------------------------------------------------------------
// State

void CVKRenderer::SetViewport(int x, int y, int width, int height)
{
  if (!x && !y && !width && !height)
  {
    // Restore: D3D9 re-applies the stored viewport.
    return;
  }
  m_VX = x;
  m_VY = y;
  m_VWidth = width;
  m_VHeight = height;
}

void CVKRenderer::SetScissor(int x, int y, int width, int height)
{
  if (!x && !y && !width && !height)
  {
    m_bScissor = false;
    return;
  }
  m_bScissor = true;
  m_ScX = x;
  m_ScY = y;
  m_ScW = width;
  m_ScH = height;
}

void CVKRenderer::SetCullMode(int mode)
{
  m_CullMode = mode;
}

void CVKRenderer::PushMatrix()
{
  m_ViewStack.push_back(m_View);
}

void CVKRenderer::PopMatrix()
{
  if (!m_ViewStack.empty())
  {
    m_View = m_ViewStack.back();
    m_ViewStack.pop_back();
  }
}

void CVKRenderer::Set2DMode(bool enable, int ortox, int ortoy)
{
  if (enable)
  {
    m_ProjStack.push_back(m_Proj);
    m_ViewStack.push_back(m_View);
    m_Proj = Mat4::OrthoOffCenterLH(0.0f, (float)ortox, (float)ortoy, 0.0f, -1e30f, 1e30f);
    m_View = Mat4::Identity();
  }
  else
  {
    if (!m_ProjStack.empty())
    {
      m_Proj = m_ProjStack.back();
      m_ProjStack.pop_back();
    }
    PopMatrix();
  }
}

void CVKRenderer::EnableTMU(bool enable)
{
  m_bTMUEnabled = enable;
}

void CVKRenderer::SetTexture(int tnum, ETexType eTT)
{
  m_TexMan->SetTexture(tnum, eTT);
}

void CVKRenderer::ClearDepthBuffer()
{
  if (!m_bRendering)
    return;
  VkClearAttachment ca{};
  ca.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
  ca.clearValue.depthStencil = {1.0f, 0};
  VkClearRect r{{{0, 0}, m_SwapExtent}, 0, 1};
  vkCmdClearAttachments(m_Frames[m_FrameIdx].cmd, 1, &ca, 1, &r);
}

void CVKRenderer::ClearColorBuffer(const Vec3d vColor)
{
  if (!m_bRendering)
    return;
  VkClearAttachment ca{};
  ca.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
  ca.colorAttachment = 0;
  ca.clearValue.color = {{vColor[0], vColor[1], vColor[2], 1.0f}};
  VkClearRect r{{{0, 0}, m_SwapExtent}, 0, 1};
  vkCmdClearAttachments(m_Frames[m_FrameIdx].cmd, 1, &ca, 1, &r);
}

// ---------------------------------------------------------------------------
// 2D

static inline DWORD PackColor(float r, float g, float b, float a)
{
  // D3DRGBA: 0xAARRGGBB
  auto c = [](float v) { int i = (int)(v * 255.0f + 0.5f); return (DWORD)(i < 0 ? 0 : (i > 255 ? 255 : i)); };
  return (c(a) << 24) | (c(r) << 16) | (c(g) << 8) | c(b);
}

void CVKRenderer::Draw2dImage(float xpos, float ypos, float w, float h, int textureid, float s0, float t0, float s1, float t1, float angle, float r, float g, float b, float a, float z)
{
  if (textureid > TX_FIRSTBIND && unsigned(textureid - TX_FIRSTBIND) >= (unsigned)m_TexMan->m_Textures.Num())
    return;
  if (!m_bInFrame)
    return;

  DWORD col = PackColor(r, g, b, a);
  xpos = ScalePosX(xpos);
  w = ScaleCoordX(w);
  ypos = ScaleCoordY(ypos);
  h = ScaleCoordY(h);

  bool tmu = m_bTMUEnabled;
  STexPicVK *cur = m_pCurTex;
  if (textureid > 0)
  {
    SetTexture(textureid);
    m_bTMUEnabled = true;
  }
  else
    m_bTMUEnabled = false;

  struct_VERTEX_FORMAT_P3F_COL4UB_TEX2F v[4];
  if (angle != 0)
  {
    float xsub = xpos + w / 2.0f, ysub = ypos + h / 2.0f;
    float mc = cosf(DEG2RAD(angle)), ms = sinf(DEG2RAD(angle));
    float px[4] = {xpos, xpos + w, xpos + w, xpos};
    float py[4] = {ypos, ypos, ypos + h, ypos + h};
    for (int i = 0; i < 4; i++)
    {
      float x = px[i] - xsub, y = py[i] - ysub;
      v[i].xyz.x = x * mc - y * ms + xsub;
      v[i].xyz.y = x * ms + y * mc + ysub;
    }
  }
  else
  {
    v[0].xyz.x = xpos;     v[0].xyz.y = ypos;
    v[1].xyz.x = xpos + w; v[1].xyz.y = ypos;
    v[2].xyz.x = xpos + w; v[2].xyz.y = ypos + h;
    v[3].xyz.x = xpos;     v[3].xyz.y = ypos + h;
  }
  v[0].st[0] = s0; v[0].st[1] = 1.0f - t0;
  v[1].st[0] = s1; v[1].st[1] = 1.0f - t0;
  v[2].st[0] = s1; v[2].st[1] = 1.0f - t1;
  v[3].st[0] = s0; v[3].st[1] = 1.0f - t1;
  for (int i = 0; i < 4; i++)
  {
    v[i].color.dcolor = col;
    v[i].xyz.z = z;
  }

  int cull = m_CullMode;
  m_CullMode = R_CULL_DISABLE;
  Mat4 proj = Mat4::OrthoOffCenterLH(0.0f, (float)m_width, (float)m_height, 0.0f, -1e30f, 1e30f);
  Draw(v, 4, nullptr, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN, proj, 0);
  m_CullMode = cull;
  m_bTMUEnabled = tmu;
  m_pCurTex = textureid > 0 ? m_pCurTex : cur;
}

void CVKRenderer::DrawImage(float xpos, float ypos, float w, float h, int texture_id, float s0, float t0, float s1, float t1, float r, float g, float b, float a)
{
  if (!m_bInFrame)
    return;
  DWORD col = PackColor(r, g, b, a);
  struct_VERTEX_FORMAT_P3F_COL4UB_TEX2F v[4];
  v[0].xyz = Vec3(xpos, ypos, 1.0f);         v[0].st[0] = s0; v[0].st[1] = 1.0f - t0;
  v[1].xyz = Vec3(xpos + w, ypos, 1.0f);     v[1].st[0] = s1; v[1].st[1] = 1.0f - t0;
  v[2].xyz = Vec3(xpos + w, ypos + h, 1.0f); v[2].st[0] = s1; v[2].st[1] = 1.0f - t1;
  v[3].xyz = Vec3(xpos, ypos + h, 1.0f);     v[3].st[0] = s0; v[3].st[1] = 1.0f - t1;
  for (int i = 0; i < 4; i++)
    v[i].color.dcolor = col;
  SetTexture(texture_id);
  bool tmu = m_bTMUEnabled;
  m_bTMUEnabled = true;
  int cull = m_CullMode;
  m_CullMode = R_CULL_DISABLE;
  Draw(v, 4, nullptr, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN, m_View * m_Proj, 0);
  m_CullMode = cull;
  m_bTMUEnabled = tmu;
}

void CVKRenderer::Draw2dLine(float x1, float y1, float x2, float y2)
{
  if (!m_bInFrame)
    return;
  struct_VERTEX_FORMAT_P3F_COL4UB_TEX2F v[2];
  v[0].xyz = Vec3((float)(int)ScalePosX(x1), (float)(int)ScaleCoordY(y1), 0.0f);
  v[1].xyz = Vec3((float)(int)ScalePosX(x2), (float)(int)ScaleCoordY(y2), 0.0f);
  v[0].color.dcolor = v[1].color.dcolor = 0xffffffff;
  v[0].st[0] = v[0].st[1] = v[1].st[0] = v[1].st[1] = 0.0f;
  bool tmu = m_bTMUEnabled;
  m_bTMUEnabled = false;
  Mat4 proj = Mat4::OrthoOffCenterLH(0.0f, (float)m_width, (float)m_height, 0.0f, -1e30f, 1e30f);
  Draw(v, 2, nullptr, 0, VK_PRIMITIVE_TOPOLOGY_LINE_LIST, proj, 0);
  m_bTMUEnabled = tmu;
}

void *CVKRenderer::GetDynVBPtr(int nVerts, int &nOffs, int Pool)
{
  nOffs = 0;
  if ((int)m_DynVB.size() < nVerts)
    m_DynVB.resize(nVerts);
  return m_DynVB.data();
}

void CVKRenderer::DrawDynVB(int nOffs, int Pool, int nVerts)
{
  if (nVerts <= 0 || (int)m_DynVB.size() < nOffs + nVerts)
    return;
  Draw(m_DynVB.data() + nOffs, nVerts, nullptr, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, m_View * m_Proj, m_bFontMode ? 1 : 0);
}

void CVKRenderer::DrawDynVB(struct_VERTEX_FORMAT_P3F_COL4UB_TEX2F *pBuf, ushort *pInds, int nVerts, int nInds, int nPrimType)
{
  if (!pBuf || !nVerts)
    return;
  VkPrimitiveTopology topo = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  if (nPrimType == R_PRIMV_TRIANGLE_STRIP) topo = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
  else if (nPrimType == R_PRIMV_TRIANGLE_FAN) topo = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN;
  Draw(pBuf, nVerts, (pInds && nInds) ? pInds : nullptr, nInds, topo, m_View * m_Proj, m_bFontMode ? 1 : 0);
}

// ---------------------------------------------------------------------------
// Fonts (CryFont's CFFont): 32-bit glyph cache texture, alpha-blended quads.

int CVKRenderer::FontCreateTexture(int Width, int Height, byte *pData, ETEX_Format eTF)
{
  if (!pData)
    return -1;
  char szName[128];
  sprintf(szName, "$AutoFont_%d", m_TexGenID++);
  int iFlags = FT_HASALPHA | FT_FONT | FT_NOSTREAM | FT_NOMIPS;
  STexPic *tp = m_TexMan->CreateTexture(szName, Width, Height, 1, iFlags, 0, pData, eTT_Base, -1.0f, -1.0f, 0, NULL, 0, eTF);
  return tp ? tp->GetTextureID() : -1;
}

bool CVKRenderer::FontUpdateTexture(int nTexId, int X, int Y, int USize, int VSize, byte *pData)
{
  STexPic *tp = m_TexMan->GetByID(nTexId);
  if (!tp)
    return false;
  m_TexMan->UpdateTextureRegion(tp, pData, X, Y, USize, VSize);
  return true;
}

void CVKRenderer::FontSetTexture(int nTexId, int nFilterMode)
{
  SetTexture(nTexId);
  m_bTMUEnabled = true;
  m_FontFilter = nFilterMode;
}

void CVKRenderer::FontSetState(bool bRestore)
{
  static int sState;
  static int sCull;
  if (!bRestore)
  {
    sState = m_CurState;
    sCull = m_CullMode;
    m_bFontMode = true;
    m_CullMode = R_CULL_DISABLE;
    EF_SetState(GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA | GS_NODEPTHTEST | GS_ALPHATEST_GREATER0);
  }
  else
  {
    m_bFontMode = false;
    m_CullMode = sCull;
    EF_SetState(sState);
  }
}

void CVKRenderer::FontSetRenderingState(unsigned long nVirtualScreenWidth, unsigned long nVirtualScreenHeight)
{
  FontSetState(false);
  m_ProjStack.push_back(m_Proj);
  m_Proj = Mat4::OrthoOffCenterRH(0.0f, (float)m_VWidth, (float)m_VHeight, 0.0f, -1.0f, 1.0f);
  PushMatrix();
  m_View = Mat4::Identity();
}

void CVKRenderer::FontSetBlending(int src, int dst)
{
  // The D3D9 renderer ignores per-pass blending too.
}

void CVKRenderer::FontRestoreRenderingState()
{
  if (!m_ProjStack.empty())
  {
    m_Proj = m_ProjStack.back();
    m_ProjStack.pop_back();
  }
  PopMatrix();
  FontSetState(true);
}
