// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// HUD overlay: alpha-blended quads in pixel coordinates, textured from the font atlas (an R8
// coverage texture that also holds a solid texel for rectangles). Drawn after the world in the
// same render pass; the negative viewport height makes clip y = +1 the top of the screen.
struct Screen { float2 size; float2 unused; };
[[vk::push_constant]] Screen screen;

[[vk::binding(0, 0)]] Texture2D<float> atlas : register(t0);
[[vk::binding(1, 0)]] SamplerState atlasSampler : register(s0);

struct TextOut {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
    [[vk::location(1)]] float4 color : COLOR0;
};

TextOut textVertex([[vk::location(0)]] float2 position : POSITION,
                   [[vk::location(1)]] float2 uv : TEXCOORD0,
                   [[vk::location(2)]] float4 color : COLOR0) {
    TextOut o;
    o.position = float4(position.x / screen.size.x * 2 - 1, 1 - position.y / screen.size.y * 2, 0, 1);
    o.uv = uv;
    o.color = color;
    return o;
}

float4 textPixel(TextOut i) : SV_Target {
    return float4(i.color.rgb, i.color.a * atlas.Sample(atlasSampler, i.uv));
}
