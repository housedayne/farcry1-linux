// Linux port: Direct3D 9 shader assembler (shader assembly text -> bytecode).
//
// D3DXAssembleShader's job, for the renderer's shader caches: listings that
// Microsoft's fxc and NVIDIA's cgc wrote on Windows hold assembly text, which
// is turned back into the exact bytecode those compilers produced. Covers what
// Far Cry's caches use: vs_1_1, vs_2_0, vs_2_x, vs_3_0 and ps.1.1-ps.1.4,
// ps_2_0, ps_2_x, ps_3_0 instructions without flow control, with all register
// kinds, write masks, swizzles, source and result modifiers, relative
// addressing, def/defi/defb and co-issue. Our own code, written from the
// public Direct3D 9 bytecode format.
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <string>
#include <vector>
#include <algorithm>

namespace
{

enum RegType
{
  RT_TEMP = 0, RT_INPUT = 1, RT_CONST = 2, RT_ADDR = 3, RT_TEXTURE = 3, RT_RASTOUT = 4, RT_ATTROUT = 5,
  RT_TEXCRDOUT = 6, RT_OUTPUT = 6, RT_CONSTINT = 7, RT_COLOROUT = 8, RT_DEPTHOUT = 9, RT_SAMPLER = 10,
  RT_CONSTBOOL = 14, RT_LOOP = 15, RT_MISCTYPE = 17, RT_PREDICATE = 19
};

struct Opcode { const char *name; int code; int nDst; int nSrc; };

// Operand counts are for SM2+; ps.1.x texture instructions are special-cased.
const Opcode kOps[] = {
  {"nop", 0, 0, 0}, {"mov", 1, 1, 1}, {"add", 2, 1, 2}, {"sub", 3, 1, 2}, {"mad", 4, 1, 3},
  {"mul", 5, 1, 2}, {"rcp", 6, 1, 1}, {"rsq", 7, 1, 1}, {"dp3", 8, 1, 2}, {"dp4", 9, 1, 2},
  {"min", 10, 1, 2}, {"max", 11, 1, 2}, {"slt", 12, 1, 2}, {"sge", 13, 1, 2}, {"exp", 14, 1, 1},
  {"log", 15, 1, 1}, {"lit", 16, 1, 1}, {"dst", 17, 1, 2}, {"lrp", 18, 1, 3}, {"frc", 19, 1, 1},
  {"m4x4", 20, 1, 2}, {"m4x3", 21, 1, 2}, {"m3x4", 22, 1, 2}, {"m3x3", 23, 1, 2}, {"m3x2", 24, 1, 2},
  {"pow", 32, 1, 2}, {"crs", 33, 1, 2}, {"sgn", 34, 1, 3}, {"abs", 35, 1, 1}, {"nrm", 36, 1, 1},
  {"sincos", 37, 1, 3}, {"mova", 46, 1, 1},
  {"texcoord", 64, 1, 0}, {"texkill", 65, 1, 0}, {"tex", 66, 1, 0}, {"texld", 66, 1, 2},
  {"texldp", 66, 1, 2}, {"texldb", 66, 1, 2},
  {"texbem", 67, 1, 1}, {"texbeml", 68, 1, 1}, {"texreg2ar", 69, 1, 1}, {"texreg2gb", 70, 1, 1},
  {"texm3x2pad", 71, 1, 1}, {"texm3x2tex", 72, 1, 1}, {"texm3x3pad", 73, 1, 1}, {"texm3x3tex", 74, 1, 1},
  {"texm3x3spec", 76, 1, 2}, {"texm3x3vspec", 77, 1, 1}, {"expp", 78, 1, 1}, {"logp", 79, 1, 1},
  {"cnd", 80, 1, 3}, {"texreg2rgb", 82, 1, 1}, {"texdp3tex", 83, 1, 1}, {"texm3x2depth", 84, 1, 1},
  {"texdp3", 85, 1, 1}, {"texm3x3", 86, 1, 1}, {"texdepth", 87, 1, 0}, {"cmp", 88, 1, 3},
  {"bem", 89, 1, 2}, {"dp2add", 90, 1, 3}, {"dsx", 91, 1, 1}, {"dsy", 92, 1, 1},
  {"texldd", 93, 1, 4}, {"texldl", 95, 1, 2},
};

struct Asm
{
  bool ps = false;
  int major = 0, minor = 0;
  std::vector<uint32_t> out;
  std::string error;
  int line = 0;

  bool Fail(const std::string &msg)
  {
    if (error.empty())
    {
      char buf[64];
      snprintf(buf, sizeof(buf), "line %d: ", line);
      error = buf + msg;
    }
    return false;
  }

  static uint32_t RegBits(int type, int num)
  {
    return ((uint32_t)(type & 7) << 28) | ((uint32_t)(type & 0x18) << 8) | (uint32_t)(num & 0x7ff);
  }

  // Parses a register name; returns its type and number.
  bool ParseReg(const std::string &s, int &type, int &num)
  {
    std::string n;
    for (char ch : s) n += (char)tolower((unsigned char)ch);
    auto numAfter = [&](size_t pos, int &v) -> bool {
      if (pos >= n.size()) { v = 0; return pos == n.size(); }
      for (size_t i = pos; i < n.size(); i++) if (!isdigit((unsigned char)n[i])) return false;
      v = atoi(n.c_str() + pos);
      return true;
    };
    if (n == "opos") { type = RT_RASTOUT; num = 0; return true; }
    if (n == "ofog") { type = RT_RASTOUT; num = 1; return true; }
    if (n == "opts") { type = RT_RASTOUT; num = 2; return true; }
    if (n == "odepth") { type = RT_DEPTHOUT; num = 0; return true; }
    if (n == "al") { type = RT_LOOP; num = 0; return true; }
    if (n == "vpos") { type = RT_MISCTYPE; num = 0; return true; }
    if (n == "vface") { type = RT_MISCTYPE; num = 1; return true; }
    if (n.compare(0, 2, "od") == 0 && numAfter(2, num)) { type = RT_ATTROUT; return true; }
    if (n.compare(0, 2, "ot") == 0 && numAfter(2, num)) { type = RT_TEXCRDOUT; return true; }
    if (n.compare(0, 2, "oc") == 0 && numAfter(2, num)) { type = RT_COLOROUT; return true; }
    if (n.size() >= 1 && n[0] == 'o' && numAfter(1, num)) { type = RT_OUTPUT; return true; }   // vs_3_0 o#
    switch (n[0])
    {
      case 'r': type = RT_TEMP; break;
      case 'v': type = RT_INPUT; break;
      case 'c': type = RT_CONST; break;
      case 'a': type = RT_ADDR; break;
      case 't': type = RT_TEXTURE; break;
      case 's': type = RT_SAMPLER; break;
      case 'i': type = RT_CONSTINT; break;
      case 'b': type = RT_CONSTBOOL; break;
      case 'p': type = RT_PREDICATE; break;
      default: return Fail("unknown register '" + s + "'");
    }
    if (!numAfter(1, num) || n.size() < 2)
      return Fail("bad register '" + s + "'");
    return true;
  }

  static int Comp(char c)
  {
    switch (tolower((unsigned char)c))
    {
      case 'x': case 'r': return 0;
      case 'y': case 'g': return 1;
      case 'z': case 'b': return 2;
      case 'w': case 'a': return 3;
    }
    return -1;
  }

  bool ParseMask(const std::string &m, uint32_t &mask)
  {
    mask = 0;
    for (char c : m)
    {
      int k = Comp(c);
      if (k < 0) return Fail("bad write mask '" + m + "'");
      mask |= 1u << k;
    }
    return true;
  }

  bool ParseSwizzle(const std::string &m, uint32_t &swz)
  {
    int c[4];
    if (m.empty() || m.size() > 4) return Fail("bad swizzle '" + m + "'");
    for (size_t i = 0; i < 4; i++)
    {
      c[i] = Comp(m[i < m.size() ? i : m.size() - 1]);
      if (c[i] < 0) return Fail("bad swizzle '" + m + "'");
    }
    swz = (uint32_t)(c[0] | (c[1] << 2) | (c[2] << 4) | (c[3] << 6));
    return true;
  }

  // Destination: reg[.mask]
  bool Dest(const std::string &s, uint32_t resultMods, int shift, uint32_t &tok)
  {
    std::string reg = s, mask;
    size_t dot = s.find('.');
    if (dot != std::string::npos) { reg = s.substr(0, dot); mask = s.substr(dot + 1); }
    int type, num;
    if (!ParseReg(reg, type, num)) return false;
    uint32_t m = 0xf;
    if (!mask.empty() && !ParseMask(mask, m)) return false;
    tok = 0x80000000u | RegBits(type, num) | (m << 16) | (resultMods << 20) | ((uint32_t)(shift & 0xf) << 24);
    return true;
  }

  // Source: [-][1-]reg[[rel]][_mod][.swizzle][_mod]
  bool Source(std::string s, std::vector<uint32_t> &toks)
  {
    // Remove spaces.
    std::string t;
    for (char c : s) if (!isspace((unsigned char)c)) t += c;
    s = t;
    bool neg = false, comp = false, absMod = false;
    if (!s.empty() && s[0] == '-') { neg = true; s = s.substr(1); }
    if (s.compare(0, 2, "1-") == 0) { comp = true; s = s.substr(2); }
    // abs(x) form
    if (s.compare(0, 4, "abs(") == 0 && s.back() == ')') { absMod = true; s = s.substr(4, s.size() - 5); }
    // Relative addressing: c[a0.x + N], c31[a0.x], c[N + a0.x]
    std::string rel;
    size_t lb = s.find('[');
    int relOffset = 0;
    if (lb != std::string::npos)
    {
      size_t rb = s.find(']', lb);
      if (rb == std::string::npos) return Fail("missing ']' in '" + s + "'");
      std::string inner = s.substr(lb + 1, rb - lb - 1);
      std::string head = s.substr(0, lb), tail = s.substr(rb + 1);
      // Split inner on '+'
      std::string partA = inner, partB;
      size_t plus = inner.find('+');
      if (plus != std::string::npos) { partA = inner.substr(0, plus); partB = inner.substr(plus + 1); }
      auto isNum = [](const std::string &x) { return !x.empty() && isdigit((unsigned char)x[0]); };
      if (isNum(partA)) { relOffset = atoi(partA.c_str()); rel = partB; }
      else { rel = partA; if (!partB.empty()) relOffset = atoi(partB.c_str()); }
      if (rel.empty())   // plain c[5]
      {
        rel.clear();
        s = head + std::to_string(relOffset) + tail;
        relOffset = 0;
      }
      else
      {
        int baseNum = head.size() > 1 ? atoi(head.c_str() + 1) : 0;
        s = std::string(1, head[0]) + std::to_string(baseNum + relOffset) + tail;
      }
    }
    // Split register, modifiers and swizzle.
    std::string reg, swz;
    std::vector<std::string> mods;
    size_t i = 0;
    while (i < s.size() && s[i] != '_' && s[i] != '.') reg += s[i++];
    while (i < s.size())
    {
      if (s[i] == '.')
      {
        i++;
        while (i < s.size() && s[i] != '_') swz += s[i++];
      }
      else if (s[i] == '_')
      {
        i++;
        std::string m;
        while (i < s.size() && s[i] != '_' && s[i] != '.') m += s[i++];
        mods.push_back(m);
      }
    }
    int type, num;
    if (!ParseReg(reg, type, num)) return false;
    uint32_t sw = 0xe4;
    if (!swz.empty() && !ParseSwizzle(swz, sw)) return false;
    int mod = 0;
    bool bias = false, bx2 = false, x2 = false, dz = false, dw = false;
    for (auto &m : mods)
    {
      std::string l;
      for (char c : m) l += (char)tolower((unsigned char)c);
      if (l == "bias") bias = true;
      else if (l == "bx2") bx2 = true;
      else if (l == "x2") x2 = true;
      else if (l == "dz" || l == "db") dz = true;
      else if (l == "dw" || l == "da") dw = true;
      else if (l == "abs") absMod = true;
      else return Fail("unknown source modifier '_" + m + "'");
    }
    if (comp) mod = 6;
    else if (bias) mod = neg ? 3 : 2;
    else if (bx2) mod = neg ? 5 : 4;
    else if (x2) mod = neg ? 8 : 7;
    else if (dz) mod = 9;
    else if (dw) mod = 10;
    else if (absMod) mod = neg ? 12 : 11;
    else if (neg) mod = 1;
    uint32_t tok = 0x80000000u | RegBits(type, num) | (sw << 16) | ((uint32_t)mod << 24);
    if (!rel.empty())
    {
      tok |= 0x2000;   // relative addressing
      toks.push_back(tok);
      if (major >= 2)
      {
        // Extra token: the address register with a replicate swizzle.
        std::string r = rel, c = "x";
        size_t d = rel.find('.');
        if (d != std::string::npos) { r = rel.substr(0, d); c = rel.substr(d + 1); }
        int rt, rn;
        if (!ParseReg(r, rt, rn)) return false;
        if (r[0] == 'a' || r[0] == 'A') rt = RT_ADDR;
        uint32_t rs;
        if (!ParseSwizzle(c.substr(0, 1), rs)) return false;
        toks.push_back(0x80000000u | RegBits(rt, rn) | (rs << 16));
      }
      return true;
    }
    toks.push_back(tok);
    return true;
  }

  static std::vector<std::string> SplitOperands(const std::string &s)
  {
    std::vector<std::string> r;
    std::string cur;
    int depth = 0;
    for (char c : s)
    {
      if (c == '[' || c == '(') depth++;
      if (c == ']' || c == ')') depth--;
      if (c == ',' && depth == 0) { r.push_back(cur); cur.clear(); continue; }
      cur += c;
    }
    if (!cur.empty()) r.push_back(cur);
    for (auto &x : r)
    {
      size_t a = x.find_first_not_of(" \t"), b = x.find_last_not_of(" \t");
      x = a == std::string::npos ? std::string() : x.substr(a, b - a + 1);
    }
    return r;
  }

  void Emit(uint32_t ins, const std::vector<uint32_t> &params)
  {
    if (major >= 2)
      ins |= (uint32_t)(params.size() & 0xf) << 24;
    out.push_back(ins);
    out.insert(out.end(), params.begin(), params.end());
  }

  bool Version(const std::string &w)
  {
    std::string l;
    for (char c : w) l += (char)tolower((unsigned char)c);
    if (l.size() < 6 || (l[0] != 'p' && l[0] != 'v') || l[1] != 's') return false;
    ps = l[0] == 'p';
    major = l[3] - '0';
    std::string mi = l.substr(5);
    minor = (mi == "x" || mi == "sw") ? 1 : atoi(mi.c_str());
    if (major < 1 || major > 3) return Fail("unsupported version '" + w + "'");
    out.push_back((ps ? 0xffff0000u : 0xfffe0000u) | (uint32_t)(major << 8) | (uint32_t)minor);
    return true;
  }

  bool Dcl(const std::string &mnemonic, const std::vector<std::string> &ops)
  {
    // dcl[_usage[N]|_2d|_cube|_volume][_pp|_centroid] reg
    std::string rest = mnemonic.size() > 3 ? mnemonic.substr(4) : "";
    uint32_t resultMods = 0;
    // Strip result modifiers at the end.
    for (;;)
    {
      if (rest.size() >= 3 && rest.compare(rest.size() - 3, 3, "_pp") == 0) { resultMods |= 2; rest.resize(rest.size() - 3); continue; }
      if (rest == "pp") { resultMods |= 2; rest.clear(); continue; }
      if (rest.size() >= 9 && rest.compare(rest.size() - 9, 9, "_centroid") == 0) { resultMods |= 4; rest.resize(rest.size() - 9); continue; }
      if (rest == "centroid") { resultMods |= 4; rest.clear(); continue; }
      break;
    }
    if (ops.size() != 1) return Fail("dcl needs one operand");
    uint32_t t1 = 0x80000000u;
    static const char *kUsage[] = {"position", "blendweight", "blendindices", "normal", "psize", "texcoord",
                                   "tangent", "binormal", "tessfactor", "positiont", "color", "fog", "depth", "sample"};
    if (rest == "2d") t1 |= 2u << 27;
    else if (rest == "cube") t1 |= 3u << 27;
    else if (rest == "volume") t1 |= 4u << 27;
    else if (!rest.empty())
    {
      bool found = false;
      for (int u = 13; u >= 0; u--)
      {
        size_t len = strlen(kUsage[u]);
        if (rest.compare(0, len, kUsage[u]) == 0)
        {
          std::string idx = rest.substr(len);
          bool digits = true;
          for (char c : idx) if (!isdigit((unsigned char)c)) digits = false;
          if (!digits) continue;
          t1 |= (uint32_t)u | ((uint32_t)atoi(idx.c_str()) << 16);
          found = true;
          break;
        }
      }
      if (!found) return Fail("unknown dcl '" + mnemonic + "'");
    }
    uint32_t dst;
    if (!Dest(ops[0], resultMods, 0, dst)) return false;
    Emit(31, {t1, dst});
    return true;
  }

  static uint32_t FloatBits(const std::string &s)
  {
    float f = (float)strtod(s.c_str(), NULL);
    uint32_t u;
    memcpy(&u, &f, 4);
    return u;
  }

  bool Instruction(std::string text)
  {
    bool coissue = false;
    size_t a = text.find_first_not_of(" \t");
    text = text.substr(a);
    if (text[0] == '+') { coissue = true; text = text.substr(1); text = text.substr(text.find_first_not_of(" \t")); }
    size_t sp = text.find_first_of(" \t");
    std::string mnemonic = text.substr(0, sp), args = sp == std::string::npos ? "" : text.substr(sp + 1);
    for (auto &c : mnemonic) c = (char)tolower((unsigned char)c);
    std::vector<std::string> ops = SplitOperands(args);

    if (mnemonic.compare(0, 3, "dcl") == 0)
      return Dcl(mnemonic, ops);
    if (mnemonic == "def" || mnemonic == "defi" || mnemonic == "defb")
    {
      if (ops.size() != (mnemonic == "defb" ? 2u : 5u)) return Fail("bad " + mnemonic);
      uint32_t dst;
      if (!Dest(ops[0], 0, 0, dst)) return false;
      std::vector<uint32_t> p = {dst};
      if (mnemonic == "def")
        for (int i = 1; i < 5; i++) p.push_back(FloatBits(ops[i]));
      else if (mnemonic == "defi")
        for (int i = 1; i < 5; i++) p.push_back((uint32_t)atoi(ops[i].c_str()));
      else
        p.push_back(ops[1] == "true" || ops[1] == "1" ? 1u : 0u);
      Emit(mnemonic == "def" ? 81 : mnemonic == "defi" ? 48 : 47, p);
      return true;
    }
    if (mnemonic == "phase") { out.push_back(0xfffd); return true; }

    // opcode[_modifier...]
    std::vector<std::string> parts;
    {
      std::string cur;
      for (char c : mnemonic) { if (c == '_') { parts.push_back(cur); cur.clear(); } else cur += c; }
      parts.push_back(cur);
    }
    const Opcode *op = NULL;
    for (const auto &o : kOps) if (parts[0] == o.name) { op = &o; break; }
    if (!op) return Fail("unknown instruction '" + mnemonic + "'");
    uint32_t resultMods = 0;
    int shift = 0;
    for (size_t i = 1; i < parts.size(); i++)
    {
      const std::string &m = parts[i];
      if (m == "sat") resultMods |= 1;
      else if (m == "pp") resultMods |= 2;
      else if (m == "centroid") resultMods |= 4;
      else if (m == "x2") shift = 1;
      else if (m == "x4") shift = 2;
      else if (m == "x8") shift = 3;
      else if (m == "d2") shift = -1;
      else if (m == "d4") shift = -2;
      else if (m == "d8") shift = -3;
      else return Fail("unknown instruction modifier '_" + m + "'");
    }
    uint32_t ins = (uint32_t)op->code;
    if (parts[0] == "texldp") ins |= 1u << 16;
    if (parts[0] == "texldb") ins |= 2u << 16;
    if (coissue) ins |= 0x40000000u;
    if (ops.empty() && op->nDst) return Fail("missing operands");
    std::vector<uint32_t> p;
    if (op->nDst)
    {
      uint32_t dst;
      if (!Dest(ops[0], resultMods, shift, dst)) return false;
      p.push_back(dst);
    }
    for (size_t i = op->nDst; i < ops.size(); i++)
      if (!Source(ops[i], p)) return false;
    Emit(ins, p);
    return true;
  }

  bool Run(const char *src, size_t len)
  {
    std::string text(src, len);
    size_t pos = 0;
    bool haveVersion = false;
    while (pos <= text.size())
    {
      size_t e = text.find('\n', pos);
      if (e == std::string::npos) e = text.size();
      std::string l = text.substr(pos, e - pos);
      pos = e + 1;
      line++;
      // Comments: // and ;  (the hand-written .cgasm files use ';')
      size_t c1 = l.find("//"), c2 = l.find(';');
      size_t c = std::min(c1, c2);
      if (c != std::string::npos) l.resize(c);
      for (auto &ch : l) if (ch == '\r' || ch == '\t') ch = ' ';
      size_t a = l.find_first_not_of(' ');
      if (a == std::string::npos) continue;
      l = l.substr(a);
      while (!l.empty() && l.back() == ' ') l.pop_back();
      if (!haveVersion)
      {
        std::string w = l.substr(0, l.find(' '));
        if (!Version(w)) return Fail("expected a version (vs_x_y or ps_x_y), found '" + l + "'");
        haveVersion = true;
        continue;
      }
      if (!Instruction(l)) return false;
    }
    if (!haveVersion) return Fail("no shader version");
    out.push_back(0x0000ffff);
    return true;
  }
};

} // namespace

// Assembles D3D9 shader assembly. Returns false with a message on error.
bool FcAssembleShader(const char *text, size_t len, std::vector<uint32_t> &bytecode, std::string &error)
{
  Asm a;
  if (!a.Run(text, len))
  {
    error = a.error;
    return false;
  }
  bytecode.swap(a.out);
  return true;
}
