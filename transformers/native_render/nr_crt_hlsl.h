// nr_crt_hlsl.h - the CRT filter's passes as HLSL, for the Vulkan window (compiled to SPIR-V by vulkan/bake_spirv.cpp). OpenGL's
// GLSL is nr_crt.cpp's: the same nr_crt_body.inc under another prelude.
#pragma once

namespace nr::crt
{
    inline constexpr char kHlsl[] = R"(
cbuffer Crt : register(b0) { float4 k[16]; };
Texture2D<float4> texture0 : register(t0);
Texture2D<float4> texture1 : register(t1);
SamplerState linearClamp : register(s0);
#define SAMPLE0(uv) texture0.SampleLevel(linearClamp, uv, 0.0)
#define SAMPLE1(uv) texture1.SampleLevel(linearClamp, uv, 0.0)
struct V { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
V crtVs(uint id : SV_VertexID)
{
    V o;
    float2 t = float2((id << 1) & 2, id & 2);
    o.uv = t;
    o.pos = float4(t.x * 2.0 - 1.0, 1.0 - t.y * 2.0, 0.0, 1.0);
    return o;
}
)"
#include "nr_crt_body.inc"
                                      R"(
float4 crtTvPs(V v) : SV_Target { return crtTv(v.uv); }
float4 crtSignalPs(V v) : SV_Target { return crtSignal(v.uv); }
float4 crtGlowAcrossPs(V v) : SV_Target { return crtGlowAcross(v.uv); }
float4 crtGlowDownPs(V v) : SV_Target { return crtGlowDown(v.uv); }
float4 crtScreenPs(V v) : SV_Target { return crtScreen(v.uv); }
)";
    inline constexpr const char *kHlslEntries[] = {"crtTvPs", "crtSignalPs", "crtGlowAcrossPs", "crtGlowDownPs", "crtScreenPs"};
}
