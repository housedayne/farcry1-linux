// Vulkan renderer: textures. CVKTexMan follows CD3D9TexMan::CreateTexture:
// the engine hands over pixels in D3D9 layouts (A8R8G8B8 = B,G,R,A bytes,
// DXT blocks, 8-bit alpha, ...) with their mip chain, and gets back an
// STexPic that the draw calls can bind.
#include "vk_renderer.h"

#include <string.h>

// ---------------------------------------------------------------------------
// STexPicVK

void STexPicVK::Set(int nTexSlot)
{
  if (gcpVK)
    gcpVK->SetCurrentTexture(this);
  if (gRenDev && gRenDev->m_TexMan)
    gRenDev->m_TexMan->m_LastTex = this;
}

void STexPicVK::ReleaseDriverTexture()
{
  if (gcpVK)
  {
    if (gcpVK->m_pCurTex == this)
      gcpVK->m_pCurTex = nullptr;
    if (m_bHasImage)
      gcpVK->DestroyImageLater(m_Img);
  }
  m_bHasImage = false;
  m_RefTex.m_VidTex = NULL;
}

// ---------------------------------------------------------------------------
// CVKTexMan

STexPic *CVKTexMan::CreateTexture()
{
#ifdef DEBUGALLOC
#undef new
#endif
  return new STexPicVK;
#ifdef DEBUGALLOC
#define new DEBUG_CLIENTBLOCK
#endif
}

void CVKTexMan::SetTexture(int Id, ETexType eTT)
{
  STexPic *tp = Id ? GetByID(Id) : NULL;
  gcpVK->SetCurrentTexture((STexPicVK *)tp);
  m_LastTex = tp;
}

static VkComponentMapping Swizzle(VkComponentSwizzle r, VkComponentSwizzle g, VkComponentSwizzle b, VkComponentSwizzle a)
{
  VkComponentMapping m;
  m.r = r;
  m.g = g;
  m.b = b;
  m.a = a;
  return m;
}

static int LevelSize(int w, int h, int bpp, int block)
{
  if (block)
    return ((w + 3) / 4) * ((h + 3) / 4) * block;
  return w * h * bpp;
}

STexPic *CVKTexMan::CreateTexture(const char *name, int wdt, int hgt, int depth, uint flags, uint flags2, byte *dst, ETexType eTT, float fAmount1, float fAmount2, int DXTSize, STexPic *tp, int bind, ETEX_Format eTF, const char *szSourceName)
{
  byte *conv = NULL;

  if (!tp)
  {
    tp = TextureInfoForName(name, -1, eTT, flags, flags2, bind);
    tp->m_bBusy = true;
    tp->m_Flags = flags;
    tp->m_Flags2 = flags2;
    tp->m_Bind = TX_FIRSTBIND + tp->m_Id;
    AddToHash(tp->m_Bind, tp);
    tp->m_Height = hgt;
    tp->m_Width = wdt;
    tp->m_Depth = depth;
    tp->m_nMips = 0;
    tp->m_ETF = eTF;
  }
  if (szSourceName)
    tp->m_SourceName = szSourceName;

  STexPicVK *ti = (STexPicVK *)tp;
  bool bMips;
  if ((ti->m_Flags & FT_NOMIPS) || ti->m_nMips == 1)
  {
    bMips = false;
    ti->m_Flags |= FT_NOMIPS;
  }
  else
    bMips = true;
  ti->m_DXTSize = DXTSize;
  ti->m_fAmount1 = fAmount1;
  ti->m_fAmount2 = fAmount2;
  ti->m_RefTex.bRepeats = (ti->m_Flags & FT_CLAMP) ? false : true;
  ti->m_RefTex.m_Type = TEXTGT_2D;

  if (!dst)
    return ti;

  if (ti->m_Flags & FT_CONV_GREY)
    ti->m_pData32 = ConvertRGB_Gray(dst, ti, ti->m_Flags, eTF);
  if (ti->m_Flags & FT_NODOWNLOAD)
  {
    if (ti->m_Flags & FT_DXT)
      ti->m_pData32 = ImgConvertDXT_RGBA(dst, ti, DXTSize);
    else
      ti->m_pData32 = dst;
    return ti;
  }

  // --- pick the Vulkan format, converting where Vulkan has no match ---
  int nLevels = (bMips && ti->m_nMips > 1) ? ti->m_nMips : 1;
  VkFormat fmt = VK_FORMAT_UNDEFINED;
  int bpp = 4, block = 0;
  VkComponentMapping swz = Swizzle(VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY);

  // Total size of the mip chain at a given pixel size.
  auto chainPixels = [&](int levels) {
    int w = wdt, h = hgt, n = 0;
    for (int l = 0; l < levels; l++)
    {
      n += (w ? w : 1) * (h ? h : 1);
      w >>= 1;
      h >>= 1;
    }
    return n;
  };

  bool isDXT = (ti->m_Flags & FT_DXT) || eTF == eTF_DXT1 || eTF == eTF_DXT3 || eTF == eTF_DXT5;
  if ((ti->m_Flags & FT_PALETTED) && ti->m_pPalette)
  {
    // Expand to 32-bit exactly as the D3D9 renderer does without palette support.
    SRGBPixel *pal = ti->m_pPalette;
    int n = wdt * hgt;
    conv = new byte[n * 4];
    for (int i = 0; i < n; i++)
    {
      int l = dst[i];
      conv[i * 4 + 0] = pal[l].red;
      conv[i * 4 + 1] = pal[l].green;
      conv[i * 4 + 2] = pal[l].blue;
      conv[i * 4 + 3] = pal[l].alpha;
    }
    dst = conv;
    ti->m_Flags &= ~FT_PALETTED;
    ti->m_ETF = eTF_8888;
    nLevels = 1;
    fmt = VK_FORMAT_B8G8R8A8_UNORM;
  }
  else if (isDXT)
  {
    int kind = eTF;
    if (ti->m_Flags & FT_DXT1) kind = eTF_DXT1;
    else if (ti->m_Flags & FT_DXT3) kind = eTF_DXT3;
    else if (ti->m_Flags & FT_DXT5) kind = eTF_DXT5;
    if (kind == eTF_DXT1) { fmt = VK_FORMAT_BC1_RGBA_UNORM_BLOCK; block = 8; }
    else if (kind == eTF_DXT3) { fmt = VK_FORMAT_BC2_UNORM_BLOCK; block = 16; }
    else { fmt = VK_FORMAT_BC3_UNORM_BLOCK; block = 16; }
    if (!gcpVK->m_bHasBC)
    {
      static bool warned = false;
      if (!warned)
        iLog->LogWarning("Vulkan renderer: GPU has no BC (DXT) texture support; compressed textures are skipped");
      warned = true;
      return ti;
    }
  }
  else if (eTF == eTF_8888 || eTF == eTF_RGBA)
  {
    fmt = VK_FORMAT_B8G8R8A8_UNORM;
    if (!(ti->m_Flags & FT_HASALPHA) && !(ti->m_Flags & FT_FONT))
      swz.a = VK_COMPONENT_SWIZZLE_ONE;   // D3DFMT_X8R8G8B8
  }
  else if (eTF == eTF_0888)
  {
    int n = chainPixels(nLevels);
    conv = new byte[n * 4];
    for (int i = 0; i < n; i++)
    {
      conv[i * 4 + 0] = dst[i * 3 + 0];
      conv[i * 4 + 1] = dst[i * 3 + 1];
      conv[i * 4 + 2] = dst[i * 3 + 2];
      conv[i * 4 + 3] = 255;
    }
    dst = conv;
    fmt = VK_FORMAT_B8G8R8A8_UNORM;
  }
  else if (eTF == eTF_8000)
  {
    fmt = VK_FORMAT_R8_UNORM;
    bpp = 1;
    swz = Swizzle(VK_COMPONENT_SWIZZLE_ZERO, VK_COMPONENT_SWIZZLE_ZERO, VK_COMPONENT_SWIZZLE_ZERO, VK_COMPONENT_SWIZZLE_R);
    ti->m_Flags |= FT_HASALPHA;
  }
  else if (eTF == eTF_0088)
  {
    fmt = VK_FORMAT_R8G8_UNORM;    // D3DFMT_A8L8: L then A
    bpp = 2;
    swz = Swizzle(VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G);
    ti->m_Flags |= FT_HASALPHA;
  }
  else if (eTF == eTF_0565 || eTF == eTF_0555)
  {
    fmt = VK_FORMAT_R5G6B5_UNORM_PACK16;   // same bit layout as D3DFMT_R5G6B5
    bpp = 2;
  }
  else if (eTF == eTF_4444)
  {
    int n = chainPixels(nLevels);
    conv = new byte[n * 4];
    const unsigned short *s = (const unsigned short *)dst;
    for (int i = 0; i < n; i++)
    {
      unsigned v = s[i];   // D3DFMT_A4R4G4B4
      conv[i * 4 + 0] = (byte)((v & 0xf) * 17);
      conv[i * 4 + 1] = (byte)(((v >> 4) & 0xf) * 17);
      conv[i * 4 + 2] = (byte)(((v >> 8) & 0xf) * 17);
      conv[i * 4 + 3] = (byte)(((v >> 12) & 0xf) * 17);
    }
    dst = conv;
    fmt = VK_FORMAT_B8G8R8A8_UNORM;
  }
  else
  {
    // Bump/DSDT, depth and HDR formats arrive with the 3D renderer.
    static int warned = 0;
    if (warned++ < 8)
      iLog->LogWarning("Vulkan renderer: texture format %d not supported yet (%s)", (int)eTF, ti->m_SearchName.c_str());
    SAFE_DELETE_ARRAY(conv);
    return ti;
  }

  if (ti->m_eTT == eTT_3D && depth > 1)
  {
    static int warned = 0;
    if (warned++ < 4)
      iLog->LogWarning("Vulkan renderer: 3D textures not supported yet (%s)", ti->m_SearchName.c_str());
    SAFE_DELETE_ARRAY(conv);
    return ti;
  }

  // Mip levels: use the supplied chain, or generate on the GPU like
  // D3DXFilterTexture when the image arrives without one.
  bool genMips = false;
  int totalLevels = nLevels;
  if (bMips && nLevels <= 1 && !block &&
      gcpVK->FormatSupported(fmt, VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT))
  {
    genMips = true;
    totalLevels = 1;
    int m = wdt > hgt ? wdt : hgt;
    while (m > 1)
    {
      m >>= 1;
      totalLevels++;
    }
  }

  // Replace any earlier image (textures are recreated in place on reload).
  if (ti->m_bHasImage)
    ti->ReleaseDriverTexture();

  if (!gcpVK->CreateImage(ti->m_Img, fmt, wdt, hgt, totalLevels, swz))
  {
    SAFE_DELETE_ARRAY(conv);
    return ti;
  }

  std::vector<VkBufferImageCopy> regions;
  size_t offs = 0;
  int w = wdt, h = hgt;
  for (int l = 0; l < nLevels; l++)
  {
    VkBufferImageCopy c{};
    c.bufferOffset = offs;
    c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, (uint32_t)l, 0, 1};
    c.imageExtent = {(uint32_t)w, (uint32_t)h, 1};
    regions.push_back(c);
    offs += LevelSize(w, h, bpp, block);
    w = w > 1 ? w >> 1 : 1;
    h = h > 1 ? h >> 1 : 1;
  }
  gcpVK->UploadImage(ti->m_Img, dst, regions, offs, genMips, true);

  ti->m_bHasImage = true;
  ti->m_RefTex.m_VidTex = &ti->m_Img;
  ti->m_nMips = totalLevels;
  ti->m_SamplerFlags = (ti->m_Flags & FT_CLAMP ? VKS_CLAMP : 0) | (totalLevels > 1 ? 0 : VKS_NOMIPS);
  ti->m_Size = (int)offs;
  // In use, as the D3D9 texture manager leaves it: a texture that is not busy
  // counts as a free slot, which TextureInfoForName reuses for the next load
  // (with a fresh reference count), pulling it from under its owners.
  ti->m_bBusy = true;

  if (ti->m_eTT != eTT_Cubemap || !ti->m_CubeSide)
  {
    m_StatsCurTexMem += ti->m_Size;
    ti->Unlink();
    ti->Link(&STexPic::m_Root);
  }

  SAFE_DELETE_ARRAY(conv);
  return ti;
}

void CVKTexMan::UpdateTextureRegion(STexPic *pic, byte *data, int X, int Y, int USize, int VSize)
{
  // Used by the font glyph cache: 32-bit A8R8G8B8 rows of USize pixels.
  STexPicVK *ti = (STexPicVK *)pic;
  if (!ti || !ti->m_bHasImage || ti->m_Img.format != VK_FORMAT_B8G8R8A8_UNORM)
    return;
  std::vector<VkBufferImageCopy> regions(1);
  VkBufferImageCopy &c = regions[0];
  c = VkBufferImageCopy{};
  c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  c.imageOffset = {X, Y, 0};
  c.imageExtent = {(uint32_t)USize, (uint32_t)VSize, 1};
  gcpVK->UploadImage(ti->m_Img, data, regions, (size_t)USize * VSize * 4, false, false);
}

void CVKTexMan::UpdateTextureData(STexPic *pic, byte *data, int USize, int VSize, bool bProc, int State, bool bPal)
{
  STexPicVK *ti = (STexPicVK *)pic;
  if (!ti || !ti->m_bHasImage || ti->m_Img.format != VK_FORMAT_B8G8R8A8_UNORM)
    return;
  std::vector<VkBufferImageCopy> regions(1);
  VkBufferImageCopy &c = regions[0];
  c = VkBufferImageCopy{};
  c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  c.imageExtent = {(uint32_t)USize, (uint32_t)VSize, 1};
  gcpVK->UploadImage(ti->m_Img, data, regions, (size_t)USize * VSize * 4, ti->m_Img.mips > 1, false);
}

// ---------------------------------------------------------------------------
// Renderer texture entry points

unsigned int CVKRenderer::LoadTexture(const char *filename, int *tex_type, unsigned int def_tid, bool compresstodisk, bool bWarn)
{
  if (def_tid == 0)
    def_tid = (unsigned int)-1;
  ITexPic *pPic = EF_LoadTexture((char *)filename, 0, 0, eTT_Base, -1, -1, def_tid);
  return (pPic && pPic->IsTextureLoaded()) ? pPic->GetTextureID() : 0;
}

unsigned int CVKRenderer::DownLoadToVideoMemory(unsigned char *data, int w, int h, ETEX_Format eTFSrc, ETEX_Format eTFDst, int nummipmap, bool repeat, int filter, int Id, char *szCacheName, int flags)
{
  char name[128];
  if (!szCacheName)
    sprintf(name, "$AutoDownload_%d", m_TexGenID++);
  else
    strcpy(name, szCacheName);

  int flags2 = FT2_NODXT;
  if (!nummipmap && filter != FILTER_BILINEAR && filter != FILTER_TRILINEAR)
    flags |= FT_NOMIPS;
  int DXTSize = 0, blockSize = 0;
  if (eTFDst == eTF_DXT1) { flags |= FT_DXT1; blockSize = 8; }
  else if (eTFDst == eTF_DXT3) { flags |= FT_DXT3; blockSize = 16; }
  else if (eTFDst == eTF_DXT5) { flags |= FT_DXT5; blockSize = 16; }
  if (blockSize)
  {
    if (!nummipmap)
      nummipmap = 1;
    int wdt = w, hgt = h;
    for (int i = 0; i < nummipmap; i++)
    {
      DXTSize += ((wdt + 3) / 4) * ((hgt + 3) / 4) * blockSize;
      wdt = wdt > 1 ? wdt >> 1 : 1;
      hgt = hgt > 1 ? hgt >> 1 : 1;
    }
  }
  if (eTFSrc == eTF_RGBA && data)
  {
    for (int i = 0; i < w * h; i++)
    {
      byte t = data[i * 4];
      data[i * 4] = data[i * 4 + 2];
      data[i * 4 + 2] = t;
    }
  }
  if (!repeat)
    flags |= FT_CLAMP;
  if (eTFDst == eTF_RGBA)
    flags |= FT_HASALPHA;
  if (!szCacheName)
    flags |= FT_NOSTREAM;
  else
    flags2 |= FT2_DISCARDINCACHE;
  flags2 |= FT2_NOANISO;

  unsigned char *pData = data;
  std::vector<unsigned char> scratch;
  if (eTFSrc != eTFDst)
  {
    scratch.assign((size_t)w * h * 4, 0);
    pData = scratch.data();
  }

  STexPic *tp = NULL;
  if (Id > TX_FIRSTBIND)
    tp = m_TexMan->m_Textures[Id - TX_FIRSTBIND];
  tp = m_TexMan->CreateTexture(name, w, h, 1, flags, flags2, pData, eTT_Base, -1.0f, -1.0f, DXTSize, tp, 0, eTFDst);
  if (!tp)
    return 0;
  if (data && eTFSrc != eTFDst)
    UpdateTextureInVideoMemory(tp->m_Bind, data, 0, 0, w, h, eTFSrc);
  return tp->m_Bind;
}

void CVKRenderer::UpdateTextureInVideoMemory(uint tid, unsigned char *data, int posx, int posy, int w, int h, ETEX_Format eTF)
{
  STexPicVK *tp = (STexPicVK *)m_TexMan->GetByID((int)tid);
  if (!tp || !tp->m_bHasImage || !data || tp->m_Img.format != VK_FORMAT_B8G8R8A8_UNORM)
    return;
  std::vector<byte> conv;
  const byte *src = data;
  if (eTF == eTF_0888)
  {
    conv.resize((size_t)w * h * 4);
    for (int i = 0; i < w * h; i++)
    {
      conv[i * 4 + 0] = data[i * 3 + 0];
      conv[i * 4 + 1] = data[i * 3 + 1];
      conv[i * 4 + 2] = data[i * 3 + 2];
      conv[i * 4 + 3] = 255;
    }
    src = conv.data();
  }
  else if (eTF != eTF_8888)
    return;
  std::vector<VkBufferImageCopy> regions(1);
  regions[0] = VkBufferImageCopy{};
  regions[0].imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  regions[0].imageOffset = {posx, posy, 0};
  regions[0].imageExtent = {(uint32_t)w, (uint32_t)h, 1};
  UploadImage(tp->m_Img, src, regions, (size_t)w * h * 4, tp->m_Img.mips > 1, false);
}
