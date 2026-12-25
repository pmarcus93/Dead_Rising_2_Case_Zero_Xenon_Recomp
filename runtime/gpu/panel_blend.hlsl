// THE PERFORMANCE PANEL, blended over the finished frame (host/pacing_graph.h).
//
// At 100% opacity the panel is copied into the swapchain image and this pass is not used. A
// copy cannot blend, so at 50% and 70% the panel is drawn instead: one triangle, cut down to
// the panel's rectangle by the scissor, with the pipeline's ordinary alpha blend.
//
// The pixels are read straight out of the buffer the CPU drew them into (R8G8B8A8, one uint
// each), by address, so there is no image to upload to and no descriptor to keep alive.
// Compiled by tools/build_rt_shaders.sh into panel_blend_spv.h, which is committed.

struct Push
{
    uint64_t pixels;     // device address of the panel's first pixel
    int2 origin;         // where its top left corner goes on the screen
    uint width;          // pixels in one of its rows
};
[[vk::push_constant]] ConstantBuffer<Push> g_push;

float4 VsMain(uint vid : SV_VertexID) : SV_Position
{
    float2 p = float2(float((vid << 1) & 2), float(vid & 2));
    return float4(p * 2.0 - 1.0, 0.0, 1.0);
}

float4 PsMain(float4 pos : SV_Position) : SV_Target0
{
    uint2 at = uint2(int2(pos.xy) - g_push.origin);
    uint c = vk::RawBufferLoad<uint>(g_push.pixels + uint64_t(at.y * g_push.width + at.x) * 4);
    return float4(c & 255, (c >> 8) & 255, (c >> 16) & 255, c >> 24) / 255.0;
}
