// Linux port: shader compilation for the D3D9 renderer.
//
// On Windows the renderer ran Microsoft's fxc.exe or NVIDIA's cgc.exe and
// read back an assembly listing: register bindings in comments, which it
// parses, and the assembly, which it passed to D3DXAssembleShader. Here
// vkd3d-shader (Wine's shader compiler) compiles the source straight to D3D9
// bytecode. FcCompileShader returns a listing with the same binding comments
// (built from the bytecode's constant table) and the bytecode itself as hex,
// which D3DXAssembleShader below turns back into the bytecode.
#include <d3dx9.h>
#include <vkd3d_shader.h>

#include <string>
#include <vector>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

const char kBytecodeTag[] = "FCBYTECODE";

// ---------------------------------------------------------------------------
// ID3DXBuffer

class CBuffer : public ID3DXBuffer
{
public:
  explicit CBuffer(DWORD size) : m_Ref(1), m_Data(size) {}
  HRESULT QueryInterface(REFIID, void **ppv) { if (ppv) *ppv = NULL; return E_NOINTERFACE; }
  ULONG AddRef() { return ++m_Ref; }
  ULONG Release() { ULONG r = --m_Ref; if (!r) delete this; return r; }
  LPVOID GetBufferPointer() { return m_Data.empty() ? NULL : &m_Data[0]; }
  DWORD GetBufferSize() { return (DWORD)m_Data.size(); }
private:
  ULONG m_Ref;
  std::vector<unsigned char> m_Data;
};

CBuffer *MakeBuffer(const void *data, size_t size)
{
  CBuffer *b = new CBuffer((DWORD)size);
  if (size)
    memcpy(b->GetBufferPointer(), data, size);
  return b;
}

// ---------------------------------------------------------------------------
// Constant table (CTAB) of D3D9 bytecode

struct Constant
{
  std::string name;
  int regSet;     // 0 bool, 1 int4, 2 float4, 3 sampler
  int regIndex;
  int regCount;
  std::string typeName;
};

const char *TypeName(int cls, int type, int rows, int cols, char *buf)
{
  static const char *base[] = {"void", "bool", "int", "float", "string", "texture", "texture1D", "texture2D",
                               "texture3D", "textureCUBE", "sampler", "sampler1D", "sampler2D", "sampler3D",
                               "samplerCUBE"};
  const char *b = (type >= 0 && type < (int)(sizeof(base) / sizeof(base[0]))) ? base[type] : "float";
  if (cls == 0)   // scalar
    snprintf(buf, 32, "%s", b);
  else if (cls == 1)   // vector
    snprintf(buf, 32, "%s%d", b, cols);
  else if (cls == 2 || cls == 3)   // matrix
    snprintf(buf, 32, "%s%dx%d", b, rows, cols);
  else
    snprintf(buf, 32, "%s", b);
  return buf;
}

bool ParseConstantTable(const unsigned char *code, size_t size, std::vector<Constant> &out)
{
  const uint32_t *tok = (const uint32_t *)code;
  size_t n = size / 4;
  for (size_t i = 1; i < n; i++)
  {
    uint32_t t = tok[i];
    if ((t & 0xffff) != 0xfffe)
      break;   // comments come right after the version token
    uint32_t len = (t >> 16) & 0x7fff;
    if (i + 1 + len > n)
      break;
    if (len >= 1 && tok[i + 1] == 0x42415443)   // 'CTAB'
    {
      const unsigned char *ct = (const unsigned char *)&tok[i + 2];
      size_t ctSize = (len - 1) * 4;
      auto u32 = [&](size_t off) -> uint32_t { return off + 4 <= ctSize ? *(const uint32_t *)(ct + off) : 0; };
      auto u16 = [&](size_t off) -> uint16_t { return off + 2 <= ctSize ? *(const uint16_t *)(ct + off) : 0; };
      uint32_t count = u32(12), info = u32(16);
      for (uint32_t c = 0; c < count; c++)
      {
        size_t ci = info + c * 20;
        Constant k;
        uint32_t nameOff = u32(ci);
        if (nameOff < ctSize)
          k.name = (const char *)(ct + nameOff);
        k.regSet = u16(ci + 4);
        k.regIndex = u16(ci + 6);
        k.regCount = u16(ci + 8);
        uint32_t ti = u32(ci + 12);
        char tb[32];
        k.typeName = TypeName(u16(ti), u16(ti + 2), u16(ti + 4), u16(ti + 6), tb);
        out.push_back(k);
      }
      return true;
    }
    i += len;
  }
  return false;
}

void AppendHex(std::string &s, const unsigned char *p, size_t n)
{
  static const char hex[] = "0123456789abcdef";
  s.reserve(s.size() + n * 2 + n / 32 + 8);
  for (size_t i = 0; i < n; i++)
  {
    s += hex[p[i] >> 4];
    s += hex[p[i] & 15];
  }
}

}  // namespace

// ---------------------------------------------------------------------------

HRESULT D3DXCreateBuffer(DWORD size, LPD3DXBUFFER *buffer)
{
  if (!buffer)
    return D3DERR_INVALIDCALL;
  *buffer = new CBuffer(size);
  return D3D_OK;
}

bool FcAssembleShader(const char *text, size_t len, std::vector<uint32_t> &bytecode, std::string &error);

char *FcCompileShader(const char *source, const char *profile, const char *entry, bool cgStyle, bool rowMajor,
                      int cgcDefine, char **errors)
{
  if (errors)
    *errors = NULL;

  struct vkd3d_shader_compile_option options[3];
  unsigned int nOptions = 0;
  options[nOptions].name = VKD3D_SHADER_COMPILE_OPTION_PACK_MATRIX_ORDER;
  options[nOptions].value = rowMajor ? VKD3D_SHADER_COMPILE_OPTION_PACK_MATRIX_ROW_MAJOR
                                     : VKD3D_SHADER_COMPILE_OPTION_PACK_MATRIX_COLUMN_MAJOR;
  nOptions++;
  // Old fxc/Cg accepted 'half' and 'double' everywhere.
  options[nOptions].name = VKD3D_SHADER_COMPILE_OPTION_BACKWARD_COMPATIBILITY;
  options[nOptions].value = VKD3D_SHADER_COMPILE_OPTION_DOUBLE_AS_FLOAT_ALIAS | 0x00000008 /* ALLOW_HALF_GLOBALS (2.1) */;
  nOptions++;

  char cgcValue[2] = {(char)('0' + (cgcDefine ? 1 : 0)), 0};
  struct vkd3d_shader_macro macros[1] = {{"CGC", cgcValue}};

  struct vkd3d_shader_preprocess_info pp;
  memset(&pp, 0, sizeof(pp));
  pp.type = VKD3D_SHADER_STRUCTURE_TYPE_PREPROCESS_INFO;
  pp.macros = macros;
  pp.macro_count = 1;

  struct vkd3d_shader_hlsl_source_info hlsl;
  memset(&hlsl, 0, sizeof(hlsl));
  hlsl.type = VKD3D_SHADER_STRUCTURE_TYPE_HLSL_SOURCE_INFO;
  hlsl.next = &pp;
  hlsl.entry_point = entry && *entry ? entry : "main";
  hlsl.profile = profile;

  struct vkd3d_shader_compile_info info;
  memset(&info, 0, sizeof(info));
  info.type = VKD3D_SHADER_STRUCTURE_TYPE_COMPILE_INFO;
  info.next = &hlsl;
  // Cg standard-library functions that HLSL lacks, written with Cg's own
  // definitions. Function-like macros, so they cost nothing where unused.
  // (vkd3d ignores #line, so error line numbers are 4 higher than the source's.)
  std::string full;
  if (cgStyle)
  {
    full =
      "#define offsettex2D(t, st, p, m) tex2D(t, (st) + (m).xy * (p).xx + (m).zw * (p).yy)\n"
      "#define offsettexRECT(t, st, p, m) texRECT(t, (st) + (m).xy * (p).xx + (m).zw * (p).yy)\n"
      "#define offsettex2DScaleBias(t, st, p, m, s, b) (tex2D(t, (st) + (m).xy * (p).xx + (m).zw * (p).yy) * saturate((p).z * (s) + (b)))\n"
      "#define offsettexRECTScaleBias(t, st, p, m, s, b) (texRECT(t, (st) + (m).xy * (p).xx + (m).zw * (p).yy) * saturate((p).z * (s) + (b)))\n"
      ;
    full += source;
    source = full.c_str();
  }
  info.source.code = source;
  info.source.size = strlen(source);
  info.source_type = VKD3D_SHADER_SOURCE_HLSL;
  info.target_type = VKD3D_SHADER_TARGET_D3D_BYTECODE;
  info.options = options;
  info.option_count = nOptions;
  info.log_level = VKD3D_SHADER_LOG_WARNING;
  info.source_name = "shader";

  struct vkd3d_shader_code out;
  memset(&out, 0, sizeof(out));
  char *messages = NULL;
  int ret = vkd3d_shader_compile(&info, &out, &messages);
  if (ret < 0)
  {
    if (errors)
    {
      const char *m = messages ? messages : "vkd3d-shader failed without a message";
      *errors = new char[strlen(m) + 1];
      strcpy(*errors, m);
    }
    vkd3d_shader_free_messages(messages);
    return NULL;
  }
  vkd3d_shader_free_messages(messages);

  const unsigned char *code = (const unsigned char *)out.code;
  std::vector<Constant> consts;
  ParseConstantTable(code, out.size, consts);

  // The listing. Binding lines first, in the format of the compiler the
  // renderer expects, then the bytecode. No '/' may appear outside the
  // comment markers: the renderer splits the listing on '/'.
  std::string s;
  if (cgStyle)
  {
    s += "// cgc-compatible listing (vkd3d-shader)\n";
    for (const Constant &k : consts)
    {
      char line[512];
      if (k.regSet == 3)
        snprintf(line, sizeof(line), "//var %s %s : TEXUNIT%d : texunit %d : 0 : 1\n", k.typeName.c_str(),
                 k.name.c_str(), k.regIndex, k.regIndex);
      else if (k.regCount > 1)
        snprintf(line, sizeof(line), "//var %s %s :  : c[%d], %d : 0 : 1\n", k.typeName.c_str(), k.name.c_str(),
                 k.regIndex, k.regCount);
      else
        snprintf(line, sizeof(line), "//var %s %s :  : c[%d] : 0 : 1\n", k.typeName.c_str(), k.name.c_str(),
                 k.regIndex);
      s += line;
    }
  }
  else
  {
    s += "//\n// Generated by vkd3d-shader (fxc-compatible listing)\n//\n// Registers:\n//\n";
    s += "//   Name Reg Size\n";
    for (const Constant &k : consts)
    {
      char line[512];
      const char set = k.regSet == 3 ? 's' : k.regSet == 1 ? 'i' : k.regSet == 0 ? 'b' : 'c';
      snprintf(line, sizeof(line), "//   %s %c%d %d\n", k.name.c_str(), set, k.regIndex, k.regCount);
      s += line;
    }
    s += "//\n";
  }
  s += "    ";
  s += profile;
  s += "\n";
  s += kBytecodeTag;
  s += " ";
  AppendHex(s, code, out.size);
  s += "\n";
  vkd3d_shader_free_shader_code(&out);

  char *r = new char[s.size() + 1];
  memcpy(r, s.c_str(), s.size() + 1);
  return r;
}

HRESULT D3DXAssembleShader(const char *src, UINT len, const D3DXMACRO *, LPD3DXINCLUDE, DWORD, LPD3DXBUFFER *shader,
                           LPD3DXBUFFER *errors)
{
  if (shader)
    *shader = NULL;
  if (errors)
    *errors = NULL;
  if (!src)
    return D3DERR_INVALIDCALL;

  std::string text(src, len ? len : strlen(src));
  size_t p = text.find(kBytecodeTag);
  if (p != std::string::npos)
  {
    p += sizeof(kBytecodeTag) - 1;
    while (p < text.size() && (text[p] == ' ' || text[p] == '\t'))
      p++;
    std::vector<unsigned char> bytes;
    auto nib = [](char c) -> int {
      if (c >= '0' && c <= '9') return c - '0';
      if (c >= 'a' && c <= 'f') return c - 'a' + 10;
      if (c >= 'A' && c <= 'F') return c - 'A' + 10;
      return -1;
    };
    while (p + 1 < text.size())
    {
      int hi = nib(text[p]), lo = nib(text[p + 1]);
      if (hi < 0 || lo < 0)
        break;
      bytes.push_back((unsigned char)(hi * 16 + lo));
      p += 2;
    }
    if (bytes.empty() || bytes.size() % 4)
      return D3DXERR_INVALIDDATA;
    if (shader)
      *shader = MakeBuffer(&bytes[0], bytes.size());
    return D3D_OK;
  }

  // Shader assembly: the listings fxc and cgc wrote on Windows (shader
  // caches in the game folder), hand-tuned .cgasm files and the one
  // hand-written effect shader. See d3d9_asm.cpp.
  std::vector<uint32_t> code;
  std::string err;
  if (FcAssembleShader(text.c_str(), text.size(), code, err))
  {
    if (shader)
      *shader = MakeBuffer(code.data(), code.size() * 4);
    return D3D_OK;
  }
  err = "D3DXAssembleShader: " + err;
  if (errors)
    *errors = MakeBuffer(err.c_str(), err.size() + 1);
  return D3DXERR_INVALIDDATA;
}
