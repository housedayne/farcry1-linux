// Edge smoothing (r_FSAA): finds edges by the brightness of the neighbours,
// works out which way the edge runs and blends across it, more where the
// contrast is high. A light post-process anti-aliasing of our own.
#version 450
layout(set = 0, binding = 0) uniform sampler2D scene;
layout(push_constant) uniform Push { vec4 texel; } pc;   // xy: 1/width, 1/height
layout(location = 0) in vec2 inUV;
layout(location = 0) out vec4 outColor;

float Luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }

void main()
{
  vec2 t = pc.texel.xy;
  vec3 cM = texture(scene, inUV).rgb;
  float lM = Luma(cM);
  float lN = Luma(texture(scene, inUV + vec2(0, -t.y)).rgb);
  float lS = Luma(texture(scene, inUV + vec2(0, t.y)).rgb);
  float lW = Luma(texture(scene, inUV + vec2(-t.x, 0)).rgb);
  float lE = Luma(texture(scene, inUV + vec2(t.x, 0)).rgb);
  float lMin = min(lM, min(min(lN, lS), min(lW, lE)));
  float lMax = max(lM, max(max(lN, lS), max(lW, lE)));
  float range = lMax - lMin;
  if (range < max(0.05, lMax * 0.125))
  {
    outColor = vec4(cM, 1.0);
    return;
  }
  float lNW = Luma(texture(scene, inUV + vec2(-t.x, -t.y)).rgb);
  float lNE = Luma(texture(scene, inUV + vec2(t.x, -t.y)).rgb);
  float lSW = Luma(texture(scene, inUV + vec2(-t.x, t.y)).rgb);
  float lSE = Luma(texture(scene, inUV + vec2(t.x, t.y)).rgb);
  // the edge's direction: across the stronger of the two gradients
  vec2 dir;
  dir.x = -((lNW + lNE) - (lSW + lSE));
  dir.y = ((lNW + lSW) - (lNE + lSE));
  float reduce = max((lN + lS + lW + lE) * 0.03125, 1.0 / 128.0);
  float rcpMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + reduce);
  dir = clamp(dir * rcpMin, vec2(-8.0), vec2(8.0)) * t;
  vec3 a = 0.5 * (texture(scene, inUV + dir * (1.0 / 3.0 - 0.5)).rgb + texture(scene, inUV + dir * (2.0 / 3.0 - 0.5)).rgb);
  vec3 b = a * 0.5 + 0.25 * (texture(scene, inUV - dir * 0.5).rgb + texture(scene, inUV + dir * 0.5).rgb);
  float lB = Luma(b);
  outColor = vec4((lB < lMin || lB > lMax) ? a : b, 1.0);
}
