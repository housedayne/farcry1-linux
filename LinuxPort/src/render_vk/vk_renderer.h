// Vulkan renderer for the Linux port (xrendervk.so).
//
// CVKRenderer starts from Crytek's NULL renderer, which already carries the
// engine-side work (shader scripts, texture bookkeeping, render pipeline
// state), and adds what the NULL renderer leaves out: a window, a Vulkan
// device and swapchain, real textures, and drawing. This first stage draws
// the 2D layer (console, menus, fonts, loading screen) the way the D3D9
// renderer does; the 3D world comes next.
#pragma once

#include "RenderPCH.h"
#include "../XRenderNULL/NULL_Renderer.h"

#include <vulkan/vulkan.h>
#include <vector>
#include <unordered_set>
#include <unordered_map>
#include <string>

struct SDL_Window;

namespace vk {

// One device allocation per resource for now; textures are few until the 3D
// world is drawn, when a sub-allocator replaces this.
struct Buffer
{
  VkBuffer buf = VK_NULL_HANDLE;
  VkDeviceMemory mem = VK_NULL_HANDLE;
  void *mapped = nullptr;
  VkDeviceSize size = 0;
};

struct Image
{
  VkImage image = VK_NULL_HANDLE;
  VkImageView view = VK_NULL_HANDLE;
  VkDeviceMemory mem = VK_NULL_HANDLE;
  VkFormat format = VK_FORMAT_UNDEFINED;
  int width = 0, height = 0, mips = 1;
};

// Row-vector 4x4 matrix as D3DX uses it (v * M); passed to shaders unchanged.
struct Mat4
{
  float m[16];
  static Mat4 Identity();
  static Mat4 OrthoOffCenterLH(float l, float r, float b, float t, float zn, float zf);
  static Mat4 OrthoOffCenterRH(float l, float r, float b, float t, float zn, float zf);
  static Mat4 PerspectiveFovRH(float fovy, float aspect, float zn, float zf);
  Mat4 operator*(const Mat4 &o) const;
};

} // namespace vk

// A texture with a Vulkan image behind it.
struct STexPicVK : public STexPic
{
  vk::Image m_Img;
  bool m_bHasImage = false;
  int m_SamplerFlags = 0;   // VKS_* below

  virtual void Set(int nTexSlot = -1);
  virtual void ReleaseDriverTexture();
};

enum
{
  VKS_CLAMP = 1,
  VKS_NOMIPS = 2,
  VKS_POINT = 4,
};

class CVKTexMan : public CNULLTexMan
{
public:
  CVKTexMan() {}
  virtual ~CVKTexMan() {}

  virtual STexPic *CreateTexture();
  virtual STexPic *CreateTexture(const char *name, int wdt, int hgt, int Depth, uint flags, uint flags2, byte *dst, ETexType eTT, float fAmount1 = -1.0f, float fAmount2 = -1.0f, int DXTSize = 0, STexPic *ti = NULL, int bind = 0, ETEX_Format eTF = eTF_8888, const char *szSourceName = NULL);
  virtual void SetTexture(int Id, ETexType eTT);
  virtual void UpdateTextureRegion(STexPic *pic, byte *data, int X, int Y, int USize, int VSize);
  virtual void UpdateTextureData(STexPic *pic, byte *data, int USize, int VSize, bool bProc, int State, bool bPal);
};

class CVKRenderer : public CNULLRenderer
{
  friend class CVKTexMan;
  friend struct STexPicVK;

public:
  CVKRenderer();
  virtual ~CVKRenderer();

  // --- system ---
  virtual WIN_HWND Init(int x, int y, int width, int height, unsigned int cbpp, int zbpp, int sbits, bool fullscreen, WIN_HINSTANCE hinst, WIN_HWND Glhwnd = 0, WIN_HDC Glhdc = 0, WIN_HGLRC hGLrc = 0, bool bReInit = false);
  virtual void ShutDown(bool bReInit = false);
  virtual void BeginFrame();
  virtual void Update();
  virtual void EnableVSync(bool enable);
  virtual bool ChangeResolution(int nNewWidth, int nNewHeight, int nNewColDepth, int nNewRefreshHZ, bool bFullScreen);
  virtual void ScreenShot(const char *filename = NULL);

  // --- 2D ---
  virtual void SetViewport(int x = 0, int y = 0, int width = 0, int height = 0);
  virtual void SetScissor(int x = 0, int y = 0, int width = 0, int height = 0);
  virtual void Set2DMode(bool enable, int ortox, int ortoy);
  virtual void SetCullMode(int mode = R_CULL_BACK);
  virtual void PushMatrix();
  virtual void PopMatrix();
  virtual void ClearDepthBuffer();
  virtual void ClearColorBuffer(const Vec3d vColor);
  virtual void Draw2dImage(float xpos, float ypos, float w, float h, int textureid, float s0 = 0, float t0 = 0, float s1 = 1, float t1 = 1, float angle = 0, float r = 1, float g = 1, float b = 1, float a = 1, float z = 1);
  virtual void DrawImage(float xpos, float ypos, float w, float h, int texture_id, float s0, float t0, float s1, float t1, float r, float g, float b, float a);
  virtual void Draw2dLine(float x1, float y1, float x2, float y2);
  virtual void *GetDynVBPtr(int nVerts, int &nOffs, int Pool);
  virtual void DrawDynVB(int nOffs, int Pool, int nVerts);
  virtual void DrawDynVB(struct_VERTEX_FORMAT_P3F_COL4UB_TEX2F *pBuf, ushort *pInds, int nVerts, int nInds, int nPrimType);
  virtual void EnableTMU(bool enable);

  // --- textures ---
  virtual unsigned int DownLoadToVideoMemory(unsigned char *data, int w, int h, ETEX_Format eTFSrc, ETEX_Format eTFDst, int nummipmap, bool repeat = true, int filter = FILTER_BILINEAR, int Id = 0, char *szCacheName = NULL, int flags = 0);
  virtual void UpdateTextureInVideoMemory(uint tid, unsigned char *data, int posx, int posy, int w, int h, ETEX_Format eTF = eTF_0888);
  virtual unsigned int LoadTexture(const char *filename, int *tex_type = NULL, unsigned int def_tid = 0, bool compresstodisk = true, bool bWarn = true);
  virtual void SetTexture(int tnum, ETexType eTT = eTT_Base);

  // --- fonts (CryFont's CFFont path; the older CFBitmap path stays NULL) ---
  using CNULLRenderer::FontSetTexture;
  virtual int FontCreateTexture(int Width, int Height, byte *pData, ETEX_Format eTF = eTF_8888);
  virtual bool FontUpdateTexture(int nTexId, int X, int Y, int USize, int VSize, byte *pData);
  virtual void FontSetTexture(int nTexId, int nFilterMode);
  virtual void FontSetRenderingState(unsigned long nVirtualScreenWidth, unsigned long nVirtualScreenHeight);
  virtual void FontSetBlending(int src, int dst);
  virtual void FontRestoreRenderingState();
  virtual void FontSetState(bool bRestore);

  // --- used by the texture manager ---
  bool CreateImage(vk::Image &img, VkFormat fmt, int w, int h, int mips, VkComponentMapping swz);
  void UploadImage(vk::Image &img, const byte *data, const std::vector<VkBufferImageCopy> &regions, size_t size, bool genMips, bool firstUpload);
  void DestroyImageLater(vk::Image &img);
  bool FormatSupported(VkFormat fmt, VkFormatFeatureFlags need);
  void SetCurrentTexture(STexPicVK *tp) { m_pCurTex = tp; }

  SDL_Window *GetWindow() { return m_Window; }

  // --- 3D world (vk_world.cpp) ---
  // Geometry stays in the engine's system-memory copies (as in the NULL
  // renderer), which game code reads and writes; the GPU holds mirrors.
  virtual CVertexBuffer *CreateBuffer(int vertexcount, int vertexformat, const char *szSource, bool bDynamic = false);
  virtual void CreateBuffer(int size, int vertexformat, CVertexBuffer *buf, int Type, const char *szSource);
  virtual void ReleaseBuffer(CVertexBuffer *bufptr);
  virtual void UpdateBuffer(CVertexBuffer *dest, const void *src, int vertexcount, bool bUnlock, int offs = 0, int Type = 0);
  virtual void CreateIndexBuffer(SVertexStream *dest, const void *src, int indexcount);
  virtual void UpdateIndexBuffer(SVertexStream *dest, const void *src, int indexcount, bool bUnLock = true);
  virtual void ReleaseIndexBuffer(SVertexStream *dest);
  virtual void SetCamera(const CCamera &cam);
  virtual void SetFog(float density, float fogstart, float fogend, const float *color, int fogmode);
  virtual bool EnableFog(bool enable);
  virtual void SetFogColor(float *color);
  void SkinObject(class CREOcLeaf *re, CCObject *obj);
  void DrawSky(class CRESky *re, SShader *ef);
  void DrawScreenProcess(class CREScreenProcess *re);
  void DrawClientPoly(class CREClientPoly *re, SShader *ef, SRenderShaderResources *pRes, CCObject *obj);
  STexPicVK *NamedTexture(const char *name, SShader *pShader);
  // The 3D engine's coverage buffer (occlusion culling) projects bounding
  // boxes with these; the NULL renderer leaves them unset, which hid brushes.
  virtual void GetModelViewMatrix(float *mat);
  virtual void GetModelViewMatrix(double *mat);
  virtual void GetProjectionMatrix(float *mat);
  virtual void GetProjectionMatrix(double *mat);
  virtual void EF_EndEf3D(int nFlags);
  // The NULL renderer (built with NULL_RENDERER) hands out the default shader
  // for everything; a real renderer needs the materials and shader scripts.
  virtual IShader *EF_LoadShader(const char *name, EShClass Class, int flags = 0, uint64 nMaskGen = 0);
  virtual SShaderItem EF_LoadShaderItem(const char *name, EShClass Class, bool bShare, const char *templName, int flags = 0, SInputShaderResources *Res = NULL, uint64 nMaskGen = 0);

private:
  struct Frame
  {
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkSemaphore acquired = VK_NULL_HANDLE;
    uint64_t serial = 0;           // timeline value signalled by its last submit
    vk::Buffer vb;                 // per-frame vertex/index ring
    VkDeviceSize vbUsed = 0;
    std::vector<vk::Image> dead;   // destroyed once this frame's submit completes
    std::vector<vk::Buffer> deadBuffers;
  };

  struct UploadBatch
  {
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    std::vector<vk::Buffer> staging;
    uint64_t serial = 0;
  };

  bool InitWindow(int width, int height, bool fullscreen);
  bool InitInstance();
  bool InitDevice();
  bool CreateSwapchain();
  void DestroySwapchain();
  void RecreateSwapchain();
  bool CreatePipelineLayout();
  VkPipeline GetPipeline(int blendBits, int colorMask, bool lines);
  VkSampler GetSampler(int flags);
  bool CreateBuffer(vk::Buffer &b, VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags props);
  void DestroyBuffer(vk::Buffer &b);
  uint32_t FindMemoryType(uint32_t bits, VkMemoryPropertyFlags props);
  VkCommandBuffer UploadCmd();
  void FlushUploads();
  void ReclaimUploads();
  void WaitSerial(uint64_t serial);
  uint64_t CompletedSerial();
  void PumpWindowEvents();
  void BeginRendering(bool clearColor);
  void EndRendering();

  // Draws nVerts vertices of VERTEX_FORMAT_P3F_COL4UB_TEX2F with the current
  // state. topology is a VkPrimitiveTopology; pInds may be null.
  void Draw(const struct_VERTEX_FORMAT_P3F_COL4UB_TEX2F *pVerts, int nVerts, const ushort *pInds, int nInds, VkPrimitiveTopology topology, const vk::Mat4 &mvp, int colorOp);
  void ApplyDynamicState(VkCommandBuffer cmd);

  // window / device
  SDL_Window *m_Window = nullptr;
  VkInstance m_Instance = VK_NULL_HANDLE;
  VkDebugUtilsMessengerEXT m_Messenger = VK_NULL_HANDLE;
  VkSurfaceKHR m_Surface = VK_NULL_HANDLE;
  VkPhysicalDevice m_Phys = VK_NULL_HANDLE;
  VkPhysicalDeviceProperties m_PhysProps{};
  VkPhysicalDeviceMemoryProperties m_MemProps{};
  VkDevice m_Device = VK_NULL_HANDLE;
  VkQueue m_Queue = VK_NULL_HANDLE;
  uint32_t m_QueueFamily = 0;
  VkSemaphore m_Timeline = VK_NULL_HANDLE;
  uint64_t m_NextSerial = 1;
  bool m_bHasBC = false;
  float m_MaxAniso = 1.0f;
  PFN_vkCmdPushDescriptorSetKHR m_pfnPushDescriptor = nullptr;

  // swapchain
  VkSwapchainKHR m_Swapchain = VK_NULL_HANDLE;
  VkFormat m_SwapFormat = VK_FORMAT_UNDEFINED;
  VkExtent2D m_SwapExtent{};
  std::vector<VkImage> m_SwapImages;
  std::vector<VkImageView> m_SwapViews;
  std::vector<VkSemaphore> m_RenderDone;   // one per swapchain image
  vk::Image m_Depth;
  VkFormat m_DepthFormat = VK_FORMAT_UNDEFINED;
  bool m_bVSync = true;
  bool m_bSwapchainDirty = false;

  // frames
  enum { FRAMES = 2 };
  enum { VB_SIZE = 32 * 1024 * 1024 };
  Frame m_Frames[FRAMES];
  int m_FrameIdx = 0;
  uint32_t m_ImageIdx = 0;
  bool m_bInFrame = false;
  bool m_bRendering = false;
  int m_nFrame = 0;
  std::vector<vk::Image> m_PendingDead;
  std::vector<vk::Buffer> m_PendingDeadBuffers;

  // uploads
  VkCommandPool m_UploadPool = VK_NULL_HANDLE;
  UploadBatch m_Upload;            // being recorded
  std::vector<UploadBatch> m_UploadsInFlight;
  std::vector<VkCommandBuffer> m_FreeUploadCmds;

  // pipelines
  VkDescriptorSetLayout m_SetLayout = VK_NULL_HANDLE;
  VkDescriptorSetLayout m_MeshSetLayout = VK_NULL_HANDLE;   // diffuse, lightmap, frame data (push descriptors)
  VkPipelineLayout m_PipeLayout = VK_NULL_HANDLE;
  VkShaderModule m_VS = VK_NULL_HANDLE, m_FS = VK_NULL_HANDLE;
  std::unordered_map<uint32_t, VkPipeline> m_Pipelines;
  std::unordered_map<int, VkSampler> m_Samplers;

  // state the engine sets between draws
  STexPicVK *m_pCurTex = nullptr;
  bool m_bTMUEnabled = true;
  int m_CullMode = R_CULL_DISABLE;
  bool m_bScissor = false;
  int m_ScX = 0, m_ScY = 0, m_ScW = 0, m_ScH = 0;
  vk::Mat4 m_Proj, m_View;
  std::vector<vk::Mat4> m_ProjStack, m_ViewStack;
  bool m_bFontMode = false;
  int m_FontFilter = 0;
  std::vector<struct_VERTEX_FORMAT_P3F_COL4UB_TEX2F> m_DynVB;

  // --- 3D world (vk_world.cpp) ---
  // Geometry arena: a few large host-visible buffers, sub-allocated, so the
  // thousands of meshes in a level do not each need a device allocation.
  struct GeomRange { int chunk = -1; VkDeviceSize offset = 0, size = 0; };
  struct GeomChunk { vk::Buffer buf; std::vector<std::pair<VkDeviceSize, VkDeviceSize>> freeList; };
  struct GeomMirror
  {
    GeomRange range;           // persistent copy (static data)
    int lastUpdate = -100;     // frame of the last update
    int updateRun = 0;         // updates in consecutive frames
    bool dirty = true;
    int ringFrame = -1;        // per-frame copy (data that changes every frame)
    VkDeviceSize ringOffset = 0;
  };
  struct RetiredRange { GeomRange range; uint64_t serial; };
  bool GeomAlloc(VkDeviceSize size, GeomRange &out);
  void GeomFree(const GeomRange &r);
  void GeomRetire(const GeomRange &r);
  void GeomReclaim();
  void GeomMarkDirty(const void *data);
  void GeomForget(const void *data);
  bool GeomBind(const void *data, VkDeviceSize bytes, bool bDynamic, VkBuffer &buf, VkDeviceSize &offset);
  bool CreateMeshPipelineLayout();
  VkPipeline GetMeshPipeline(int vertexFormat, int blendBits, int colorMask, int lmStride = 0, bool bTangents = false, bool bShadow = false);
  void DrawRenderItem(struct SRendItemPre *ri);
  void DrawLeaf(class CREOcLeaf *re, struct SShader *pShader, struct SRenderShaderResources *pRes, class CCObject *obj);

  std::vector<GeomChunk> m_GeomChunks;
  std::unordered_map<const void *, GeomMirror> m_Geom;
  std::vector<RetiredRange> m_GeomRetired;
  VkPipelineLayout m_MeshLayout = VK_NULL_HANDLE;
  VkShaderModule m_MeshVS = VK_NULL_HANDLE, m_MeshFS = VK_NULL_HANDLE;
  std::unordered_map<uint64_t, VkPipeline> m_MeshPipelines;
  STexPicVK *White3D();
  STexPicVK *ResTexture(SRenderShaderResources *pRes, int slot, SShader *pShader);
  void ReleaseResTextures();
  std::unordered_map<std::string, STexPic *> m_ResTextures;
  STexPicVK *m_pWhite3D = nullptr;
  vk::Buffer m_DefaultAttribs;   // white colour, uv 0: attributes a vertex format lacks
  vk::Mat4 m_View3D, m_Proj3D, m_ViewProj3D, m_ViewProjNear;
  std::unordered_set<CCObject *> m_Skinned;   // characters skinned this frame
  int m_SkinnedFrame = -1;
  bool m_bForceClamp = false;
  // per-frame lighting and fog (FrameUBO in vk_world.cpp), in the frame's ring
  VkBuffer m_FrameUBOBuf = VK_NULL_HANDLE;
  VkDeviceSize m_FrameUBOOff = 0;
  int m_FrameLightIndex[32];   // engine light slot -> UBO slot, -1: none
  int m_FrameSunSlot = -1;     // UBO slot of the sun
  bool UploadFrameData();
  // Sun shadows: one depth map following the camera (vk_world.cpp)
  VkImage m_ShadowImg = VK_NULL_HANDLE, m_ShadowDummyImg = VK_NULL_HANDLE;
  VkDeviceMemory m_ShadowMem = VK_NULL_HANDLE, m_ShadowDummyMem = VK_NULL_HANDLE;
  VkImageView m_ShadowView = VK_NULL_HANDLE, m_ShadowDummyView = VK_NULL_HANDLE;
  VkSampler m_ShadowSampler = VK_NULL_HANDLE;
  bool m_bShadowPass = false, m_bShadowsReady = false, m_bShadowMapRead = false, m_bShadowInit = false;
  vk::Mat4 m_ShadowVP;
  bool CreateShadowMaps();
  void DestroyShadowMaps();
  bool ShadowPass(int rl);
  // Edge smoothing after the 3D scene (r_FSAA), vk_world.cpp
  VkImage m_AAImg = VK_NULL_HANDLE;
  VkDeviceMemory m_AAMem = VK_NULL_HANDLE;
  VkImageView m_AAView = VK_NULL_HANDLE;
  VkExtent2D m_AAExtent{0, 0};
  VkPipelineLayout m_AALayout = VK_NULL_HANDLE;
  VkPipeline m_AAPipe = VK_NULL_HANDLE;
  VkShaderModule m_AAVS = VK_NULL_HANDLE, m_AAFS = VK_NULL_HANDLE;
  bool m_bSwapCopy = false;   // swapchain images can be copied from
  bool m_bAAFailed = false;
  void AAPass();
  void DestroyAA();   // sky faces: no wrap-around at their edges
  int m_n3DItems = 0, m_n3DDrawn = 0;

  // testing aids (see README: FC_SCREENSHOT_FRAMES, FC_QUIT_AFTER_FRAMES)
  std::vector<int> m_ShotFrames;
  std::string m_ShotDir;
  std::string m_PendingShot;
  int m_nValidationErrors = 0;

public:
  void OnValidationMessage(int severity, const char *msg);
};

extern CVKRenderer *gcpVK;
