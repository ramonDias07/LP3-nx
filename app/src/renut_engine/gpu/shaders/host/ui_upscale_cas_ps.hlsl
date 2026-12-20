// lp2-nx (2026-12-14, menu UPSCALER = CAS, banjo_renut_upscale_filter 2): AMD FidelityFX Contrast Adaptive Sharpening with
// resize, a plain-float port of CasFilter()'s scaling path (green coefficients, exact rcp/sqrt) from ffx_cas.h (MIT,
// (c) 2019-2020 Advanced Micro Devices; app/thirdparty/ffx-cas, license.txt there). Loads clamped to the source.
//   scale        1 / the source's host size
//   translate    the source's host size
//   textureIndex the source (the composite's target at the internal resolution)
//   param0       sharpness 0..1 (banjo_renut_upscale_sharpness / 100)
#include "utility.hlsli"


#define Tap(p) src.Load(int3(clamp((p), int2(0, 0), maxPos), 0)).rgb
float Min5(float a, float b, float c, float d, float e) { return min(min(min(a, b), min(c, d)), e); }
float Max5(float a, float b, float c, float d, float e) { return max(max(max(a, b), max(c, d)), e); }

float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target0
{
    Texture2D<float4> src = g_Textures[g_Push.textureIndex];
    const int2 maxPos = int2(g_Push.translate) - 1;
    float2 pp = uv * g_Push.translate - 0.5;
    const float2 fp = floor(pp);
    pp -= fp;
    const int2 sp = int2(fp);
    //  a b c d
    //  e f g h
    //  i j k l
    //  m n o p
    const float3 b = Tap(sp + int2(0, -1)), c = Tap(sp + int2(1, -1));
    const float3 e = Tap(sp + int2(-1, 0)), f = Tap(sp), g = Tap(sp + int2(1, 0)), h = Tap(sp + int2(2, 0));
    const float3 i = Tap(sp + int2(-1, 1)), j = Tap(sp + int2(0, 1)), k = Tap(sp + int2(1, 1)), l = Tap(sp + int2(2, 1));
    const float3 n = Tap(sp + int2(0, 2)), o = Tap(sp + int2(1, 2));

    // Green only (CAS's fast path: one set of weights for the three channels).
    const float mnf = Min5(b.g, e.g, f.g, g.g, j.g), mxf = Max5(b.g, e.g, f.g, g.g, j.g);
    const float mng = Min5(c.g, f.g, g.g, h.g, k.g), mxg = Max5(c.g, f.g, g.g, h.g, k.g);
    const float mnj = Min5(f.g, i.g, j.g, k.g, n.g), mxj = Max5(f.g, i.g, j.g, k.g, n.g);
    const float mnk = Min5(g.g, j.g, k.g, l.g, o.g), mxk = Max5(g.g, j.g, k.g, l.g, o.g);
    const float ampf = sqrt(saturate(min(mnf, 1.0 - mxf) / max(mxf, 1.0e-5)));
    const float ampg = sqrt(saturate(min(mng, 1.0 - mxg) / max(mxg, 1.0e-5)));
    const float ampj = sqrt(saturate(min(mnj, 1.0 - mxj) / max(mxj, 1.0e-5)));
    const float ampk = sqrt(saturate(min(mnk, 1.0 - mxk) / max(mxk, 1.0e-5)));
    const float peak = -1.0 / lerp(8.0, 5.0, saturate(g_Push.param0));
    const float wf = ampf * peak, wg = ampg * peak, wj = ampj * peak, wk = ampk * peak;

    const float thinB = 1.0 / 32.0;
    const float s = (1.0 - pp.x) * (1.0 - pp.y) / (thinB + (mxf - mnf));
    const float t = pp.x * (1.0 - pp.y) / (thinB + (mxg - mng));
    const float u = (1.0 - pp.x) * pp.y / (thinB + (mxj - mnj));
    const float v = pp.x * pp.y / (thinB + (mxk - mnk));
    const float qbe = wf * s, qch = wg * t;
    const float qf = wg * t + wj * u + s, qg = wf * s + wk * v + t;
    const float qj = wf * s + wk * v + u, qk = wg * t + wj * u + v;
    const float qin = wj * u, qlo = wk * v;
    const float rcpW = 1.0 / (2.0 * qbe + 2.0 * qch + 2.0 * qin + 2.0 * qlo + qf + qg + qj + qk);
    const float3 pix = (b * qbe + e * qbe + c * qch + h * qch + i * qin + n * qin + l * qlo + o * qlo + f * qf + g * qg +
                        j * qj + k * qk) * rcpW;
    return float4(saturate(pix), 1.0);
}
