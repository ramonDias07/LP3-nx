// banjo-nx (2026-10-18): a colour resolve drawn instead of copied (draw.cpp, DrawResolveCopy). deko3d copies images on
// the copy engine, which needs the whole GPU idle before and after it; a draw is ordered like any other. The destination
// pixel plus g_Push.translate is the source texel, read with Load through a view of the surface's own format (the
// destination has the same format, so every texel is written back with its bits). present_vs draws the fullscreen
// triangle; the scissor limits it to the resolved rect.
#include "utility.hlsli"

float4 main(float4 position : SV_Position) : SV_Target0
{
    const int2 texel = int2(position.xy) + int2(g_Push.translate);
    // blur-nx (2026-11-10, port 76; its key 219: blur_renut_resolve_exp_bias): scale.x is the resolve's colour scale,
    // 2^exponent bias (1 without).
    // lp3-nx (2026-11-27, lp3_renut_fixed16_bias_at_resolve): scale.y > 0 clamps the texel to [-scale.y, scale.y] first
    // (a 16-bit fixed-point target's stored range, -32..32, in its export's units); 0 none.
    float4 v = g_Textures[NonUniformResourceIndex(g_Push.textureIndex)].Load(int3(texel, 0));
    // lp3-nx (2026-11-27, lp3_renut_diag_dof_blur_scale): param1 != 0 multiplies the colour (not alpha) by param0 first,
    // as if the pixel shader had exported it so (0 in every other resolve: the push is zeroed).
    if (g_Push.param1 != 0.0)
        v.rgb *= g_Push.param0;
    if (g_Push.scale.y > 0.0)
        v = clamp(v, -g_Push.scale.y, g_Push.scale.y);
    return v * g_Push.scale.x;
}
