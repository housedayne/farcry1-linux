// Linux port test tool: assembles shader listings with d3d9_asm.cpp, disassembles the
// result with vkd3d-shader and compares the instructions with the listing. Use it on a
// game folder's Shaders/Cache (written on Windows by fxc/cgc):
//   g++ -std=c++17 -I<vkd3d>/include/vkd3d asm_roundtrip.cpp ../src/d3dx9/d3d9_asm.cpp -lvkd3d-shader -o asm_roundtrip
//   ./asm_roundtrip Shaders/Cache/CGPShaders/*.cgps Shaders/Cache/CGPShaders/*.cgasm Shaders/Cache/CGVShaders/*.cgvp
// Remaining differences are vkd3d's names: weight = blendweight, specular = color1, a = a0, c[a+31] = c31[a0.x].
#include <vkd3d_shader.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <stdint.h>
bool FcAssembleShader(const char *text, size_t len, std::vector<uint32_t> &bytecode, std::string &error);

static std::string norm(std::string l)
{
  size_t c = std::min(l.find("//"), l.find(';'));
  if (c != std::string::npos) l.resize(c);
  std::string o;
  for (char ch : l) if (!isspace((unsigned char)ch)) o += (char)tolower((unsigned char)ch);
  if (!o.empty() && o[0] == '+') o = o.substr(1);
  // rgba -> xyzw after '.'
  for (size_t i = 0; i < o.size(); i++)
    if (o[i] == '.') for (size_t j = i + 1; j < o.size() && isalpha((unsigned char)o[j]); j++)
      { char &q = o[j]; if (q=='r') q='x'; else if (q=='g') q='y'; else if (q=='b') q='z'; else if (q=='a') q='w'; }
  // Full masks/swizzles are the default: drop them.
  for (size_t k; (k = o.find(".xyzw")) != std::string::npos; ) o.erase(k, 5);
  // def: compare values numerically
  if (o.compare(0, 3, "def") == 0)
  {
    std::string head = o.substr(0, o.find_first_of(",="));
    std::string vals = o.substr(head.size() + 1);
    std::replace(vals.begin(), vals.end(), ',', ' ');
    std::replace(vals.begin(), vals.end(), 'f', ' ');
    std::istringstream vs(vals); double v; std::string r = head;
    while (vs >> v) { char b[32]; snprintf(b, sizeof b, ",%g", v); r += b; }
    o = r;
  }
  // dcl_usage0 == dcl_usage
  if (o.compare(0, 4, "dcl_") == 0)
  {
    size_t v = o.find_first_of("vtos", 4);
    // find end of usage name: first digit run directly before the register
    size_t e = 4; while (e < o.size() && isalpha((unsigned char)o[e])) e++;
    if (e < o.size() && o[e] == '0' && e + 1 < o.size() && !isdigit((unsigned char)o[e + 1])) o.erase(e, 1);
    (void)v;
  }
  // a swizzle that repeats its last component is written short in the source
  for (size_t i = 0; i < o.size(); i++)
    if (o[i] == '.')
    {
      size_t j = i + 1; while (j < o.size() && isalpha((unsigned char)o[j])) j++;
      if (j - i - 1 == 4) { std::string sw = o.substr(i + 1, 4); while (sw.size() > 1 && sw[sw.size()-1] == sw[sw.size()-2]) sw.pop_back(); o.replace(i + 1, 4, sw); }
    }
  // dcl of ps 2.0 inputs: vkd3d does not print the mask
  if (o.compare(0, 3, "dcl") == 0) { size_t d = o.find('.'); if (d != std::string::npos) o.resize(d); }
  return o;
}

int main(int argc, char **argv)
{
  int ok = 0, asmFail = 0, disFail = 0, mismatch = 0, shown = 0;
  for (int i = 1; i < argc; i++)
  {
    std::ifstream f(argv[i], std::ios::binary);
    std::stringstream ss; ss << f.rdbuf();
    std::string t = ss.str();
    if (t.find("!!TS1.0") != std::string::npos || t.find("!!RC1.0") != std::string::npos || t.find("!!VP") != std::string::npos) continue;
    std::vector<uint32_t> bc; std::string err;
    if (!FcAssembleShader(t.c_str(), t.size(), bc, err))
    { asmFail++; if (shown++ < 15) printf("ASM FAIL %s: %s\n", argv[i], err.c_str()); continue; }
    vkd3d_shader_compile_info info = {};
    info.type = VKD3D_SHADER_STRUCTURE_TYPE_COMPILE_INFO;
    info.source.code = bc.data(); info.source.size = bc.size() * 4;
    info.source_type = VKD3D_SHADER_SOURCE_D3D_BYTECODE;
    info.target_type = VKD3D_SHADER_TARGET_D3D_ASM;
    info.log_level = VKD3D_SHADER_LOG_ERROR;
    vkd3d_shader_code out = {}; char *msgs = NULL;
    int r = vkd3d_shader_compile(&info, &out, &msgs);
    if (r < 0) { disFail++; if (shown++ < 15) printf("DIS FAIL %s: %s\n", argv[i], msgs ? msgs : ""); vkd3d_shader_free_messages(msgs); continue; }
    std::string dis((const char *)out.code, out.size);
    vkd3d_shader_free_shader_code(&out); vkd3d_shader_free_messages(msgs);
    // Instruction lines from both
    std::vector<std::string> a, b;
    { std::istringstream s(t); std::string l; bool ver = false;
      while (std::getline(s, l)) { std::string n = norm(l); if (n.empty()) continue; if (!ver) { ver = true; continue; } a.push_back(n); } }
    { std::istringstream s(dis); std::string l; bool ver = false;
      while (std::getline(s, l)) { std::string n = norm(l); if (n.empty()) continue; if (!ver) { ver = true; continue; } b.push_back(n); } }
    if (a != b)
    {
      mismatch++;
      if (shown++ < 400)
      {
        printf("MISMATCH %s\n", argv[i]);
        for (size_t k = 0; k < std::max(a.size(), b.size()); k++)
        {
          std::string x = k < a.size() ? a[k] : "-", y = k < b.size() ? b[k] : "-";
          if (x != y) printf("   src: %-40s vkd3d: %s\n", x.c_str(), y.c_str());
        }
      }
      continue;
    }
    ok++;
  }
  printf("ok %d, assemble failed %d, disassemble failed %d, mismatched %d\n", ok, asmFail, disFail, mismatch);
}
