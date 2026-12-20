// lp2-nx (2026-12-14, menu UPSCALER = FSR1, banjo_renut_upscale_filter 3): the second FSR1 pass, RCAS, after EASU, as
// the SDK presenter of xmow-nx/lp3-nx chains them (EASU to an intermediate image, then RCAS at 1:1). A plain-float port of
// FsrRcasF() from ffx_fsr1.h (MIT, (c) 2021 Advanced Micro Devices; app/thirdparty/ffx-fsr1, license.txt there), without
// FSR_RCAS_DENOISE (as the presenter) and with exact rcp. Loads clamped to the image.
//   translate    the image's size (EASU's output, the display's size)
//   textureIndex EASU's output
//   param0       exp2(-sharpness reduction in stops) (the presenter's default 0.2 stops)
#include "utility.hlsli"

#define Tap(p) src.Load(int3(clamp((p), int2(0, 0), maxPos), 0)).rgb
float Rcp(float x) { return x != 0.0 ? 1.0 / x : 0.0; }
float Min3(float a, float b, float c) { return min(a, min(b, c)); }
float Max3(float a, float b, float c) { return max(a, max(b, c)); }

float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target0
{
    Texture2D<float4> src = g_Textures[g_Push.textureIndex];
    const int2 maxPos = int2(g_Push.translate) - 1;
    const int2 sp = int2(position.xy);
    //    b
    //  d e f
    //    h
    const float3 b = Tap(sp + int2(0, -1));
    const float3 d = Tap(sp + int2(-1, 0));
    const float3 e = Tap(sp);
    const float3 f = Tap(sp + int2(1, 0));
    const float3 h = Tap(sp + int2(0, 1));
    const float3 mn4 = min(min(b, d), min(f, h));
    const float3 mx4 = max(max(b, d), max(f, h));
    const float2 peakC = float2(1.0, -4.0);
    float3 hitMin, hitMax;
    hitMin.r = min(mn4.r, e.r) * Rcp(4.0 * mx4.r);
    hitMin.g = min(mn4.g, e.g) * Rcp(4.0 * mx4.g);
    hitMin.b = min(mn4.b, e.b) * Rcp(4.0 * mx4.b);
    hitMax.r = (peakC.x - max(mx4.r, e.r)) * Rcp(4.0 * mn4.r + peakC.y);
    hitMax.g = (peakC.x - max(mx4.g, e.g)) * Rcp(4.0 * mn4.g + peakC.y);
    hitMax.b = (peakC.x - max(mx4.b, e.b)) * Rcp(4.0 * mn4.b + peakC.y);
    const float3 lobe3 = max(-hitMin, hitMax);
    const float kLimit = 0.25 - 1.0 / 16.0;
    const float lobe = max(-kLimit, min(Max3(lobe3.r, lobe3.g, lobe3.b), 0.0)) * g_Push.param0;
    const float rcpL = 1.0 / (4.0 * lobe + 1.0);
    const float3 pix = (lobe * b + lobe * d + lobe * h + lobe * f + e) * rcpL;
    return float4(saturate(pix), 1.0);
}
