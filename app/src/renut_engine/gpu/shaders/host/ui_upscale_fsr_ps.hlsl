// lp2-nx (2026-12-14, menu UPSCALER = FSR1, banjo_renut_upscale_filter 3): AMD FidelityFX Super Resolution 1 EASU (edge
// adaptive spatial upsampling), a plain-float port of FsrEasuF() from ffx_fsr1.h (MIT, (c) 2021 Advanced Micro Devices;
// app/thirdparty/ffx-fsr1, license.txt there). One pass, no RCAS (ui_scale.cpp draws a single pass; CAS is option 2).
// Loads instead of gathers (deko3d's GLSL path), clamped to the source.
//   scale        1 / the source's host size
//   translate    the source's host size
//   textureIndex the source (the composite's target at the internal resolution)
#include "utility.hlsli"


#define Tap(p) src.Load(int3(clamp((p), int2(0, 0), maxPos), 0)).rgb
float Luma2(float3 c) { return c.b * 0.5 + (c.r * 0.5 + c.g); }

void EasuTap(inout float3 aC, inout float aW, float2 off, float2 dir, float2 len, float lob, float clp, float3 c)
{
    float2 v;
    v.x = off.x * dir.x + off.y * dir.y;
    v.y = off.x * -dir.y + off.y * dir.x;
    v *= len;
    float d2 = min(v.x * v.x + v.y * v.y, clp);
    float wB = (2.0 / 5.0) * d2 - 1.0;
    float wA = lob * d2 - 1.0;
    wB *= wB;
    wA *= wA;
    wB = (25.0 / 16.0) * wB - (25.0 / 16.0 - 1.0);
    const float w = wB * wA;
    aC += c * w;
    aW += w;
}

void EasuSet(inout float2 dir, inout float len, float w, float lA, float lB, float lC, float lD, float lE)
{
    const float dc = lD - lC;
    const float cb = lC - lB;
    float lenX = max(abs(dc), abs(cb));
    lenX = lenX > 0.0 ? 1.0 / lenX : 0.0;
    const float dirX = lD - lB;
    dir.x += dirX * w;
    lenX = saturate(abs(dirX) * lenX);
    len += lenX * lenX * w;
    const float ec = lE - lC;
    const float ca = lC - lA;
    float lenY = max(abs(ec), abs(ca));
    lenY = lenY > 0.0 ? 1.0 / lenY : 0.0;
    const float dirY = lE - lA;
    dir.y += dirY * w;
    lenY = saturate(abs(dirY) * lenY);
    len += lenY * lenY * w;
}

float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target0
{
    Texture2D<float4> src = g_Textures[g_Push.textureIndex];
    const int2 maxPos = int2(g_Push.translate) - 1;
    float2 pp = uv * g_Push.translate - 0.5;
    const float2 fp = floor(pp);
    pp -= fp;
    const int2 sp = int2(fp);
    //    b c
    //  e f g h
    //  i j k l
    //    n o
    const float3 b = Tap(sp + int2(0, -1)), c = Tap(sp + int2(1, -1));
    const float3 e = Tap(sp + int2(-1, 0)), f = Tap(sp), g = Tap(sp + int2(1, 0)), h = Tap(sp + int2(2, 0));
    const float3 i = Tap(sp + int2(-1, 1)), j = Tap(sp + int2(0, 1)), k = Tap(sp + int2(1, 1)), l = Tap(sp + int2(2, 1));
    const float3 n = Tap(sp + int2(0, 2)), o = Tap(sp + int2(1, 2));
    const float bL = Luma2(b), cL = Luma2(c), eL = Luma2(e), fL = Luma2(f), gL = Luma2(g), hL = Luma2(h);
    const float iL = Luma2(i), jL = Luma2(j), kL = Luma2(k), lL = Luma2(l), nL = Luma2(n), oL = Luma2(o);

    float2 dir = 0.0;
    float len = 0.0;
    EasuSet(dir, len, (1.0 - pp.x) * (1.0 - pp.y), bL, eL, fL, gL, jL);
    EasuSet(dir, len, pp.x * (1.0 - pp.y), cL, fL, gL, hL, kL);
    EasuSet(dir, len, (1.0 - pp.x) * pp.y, fL, iL, jL, kL, nL);
    EasuSet(dir, len, pp.x * pp.y, gL, jL, kL, lL, oL);

    const float2 dir2 = dir * dir;
    float dirR = dir2.x + dir2.y;
    const bool zro = dirR < (1.0 / 32768.0);
    dirR = zro ? 1.0 : rsqrt(dirR);
    dir.x = zro ? 1.0 : dir.x;
    dir *= dirR;
    len = len * 0.5;
    len *= len;
    const float stretch = (dir.x * dir.x + dir.y * dir.y) / max(abs(dir.x), abs(dir.y));
    const float2 len2 = float2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);
    const float lob = 0.5 + ((1.0 / 4.0 - 0.04) - 0.5) * len;
    const float clp = 1.0 / lob;

    const float3 min4 = min(min(f, g), min(j, k));
    const float3 max4 = max(max(f, g), max(j, k));
    float3 aC = 0.0;
    float aW = 0.0;
    EasuTap(aC, aW, float2(0.0, -1.0) - pp, dir, len2, lob, clp, b);
    EasuTap(aC, aW, float2(1.0, -1.0) - pp, dir, len2, lob, clp, c);
    EasuTap(aC, aW, float2(-1.0, 1.0) - pp, dir, len2, lob, clp, i);
    EasuTap(aC, aW, float2(0.0, 1.0) - pp, dir, len2, lob, clp, j);
    EasuTap(aC, aW, float2(0.0, 0.0) - pp, dir, len2, lob, clp, f);
    EasuTap(aC, aW, float2(-1.0, 0.0) - pp, dir, len2, lob, clp, e);
    EasuTap(aC, aW, float2(1.0, 1.0) - pp, dir, len2, lob, clp, k);
    EasuTap(aC, aW, float2(2.0, 1.0) - pp, dir, len2, lob, clp, l);
    EasuTap(aC, aW, float2(2.0, 0.0) - pp, dir, len2, lob, clp, h);
    EasuTap(aC, aW, float2(1.0, 0.0) - pp, dir, len2, lob, clp, g);
    EasuTap(aC, aW, float2(1.0, 2.0) - pp, dir, len2, lob, clp, o);
    EasuTap(aC, aW, float2(0.0, 2.0) - pp, dir, len2, lob, clp, n);
    const float3 pix = min(max4, max(min4, aC / aW));
    return float4(saturate(pix), 1.0);
}
