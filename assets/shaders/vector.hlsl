// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// Scaleform vector shapes for the HUD layer. Fills use stencil-then-cover: the stencil pass draws
// a triangle fan per fill (no colour), the cover pass draws the fill's bounding quad where the
// stencil parity bit is set. Vertices are in HUD-target pixels; the negative viewport height
// makes clip y = +1 the top. The output is premultiplied for the composite over the world.
struct Params {
    float4 mul;        // colour transform multiply
    float4 add;        // colour transform add
    float4 gradient;   // target pixel -> gradient space: a b c d
    float4 gradientT;  // tx ty, kind (0 solid, 1 linear, 2 radial, 3 missing image, 4 image), ramp mix
    float4 rows;       // ramp row A, row B (texture v) or image slot; target width, height
    float4 color;      // solid colour, straight alpha
};
[[vk::push_constant]] Params p;

[[vk::binding(0, 0)]] Texture2D ramps : register(t0);
[[vk::binding(1, 0)]] SamplerState rampSampler : register(s0);
[[vk::binding(2, 0)]] Texture2D hudLayer : register(t1);
[[vk::binding(3, 0)]] Texture2D images[128] : register(t2);

struct VectorOut {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 pixel : TEXCOORD0;
};

VectorOut vectorVertex([[vk::location(0)]] float2 position : POSITION) {
    VectorOut o;
    o.position = float4(position.x / p.rows.z * 2 - 1, 1 - position.y / p.rows.w * 2, 0, 1);
    o.pixel = position;
    return o;
}

float4 vectorPixel(VectorOut i) : SV_Target {
    int kind = int(p.gradientT.z + 0.5);
    float4 c = p.color;
    if (kind == 1 || kind == 2) {
        float2 g = float2(p.gradient.x * i.pixel.x + p.gradient.z * i.pixel.y + p.gradientT.x,
                          p.gradient.y * i.pixel.x + p.gradient.w * i.pixel.y + p.gradientT.y);
        float t = kind == 1 ? (g.x + 16384) / 32768 : length(g) / 16384;
        float u = (saturate(t) * 255 + 0.5) / 256;
        c = lerp(ramps.SampleLevel(rampSampler, float2(u, p.rows.x), 0), ramps.SampleLevel(rampSampler, float2(u, p.rows.y), 0), p.gradientT.w);
    } else if (kind == 4) {
        // gradient/gradientT hold the target pixel -> image uv matrix for bitmap fills.
        float2 uv = float2(p.gradient.x * i.pixel.x + p.gradient.z * i.pixel.y + p.gradientT.x,
                           p.gradient.y * i.pixel.x + p.gradient.w * i.pixel.y + p.gradientT.y);
        c = images[int(p.rows.x + 0.5)].SampleLevel(rampSampler, uv, 0);
    } else if (kind == 3) {
        c = float4(0.6, 0.6, 0.6, 0.55);   // an external image that is not in the package under its name
    }
    c = saturate(c * p.mul + p.add);
    return float4(c.rgb * c.a, c.a);
}

// Composite of the resolved HUD layer over the world (premultiplied).
struct CompositeOut {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
};

CompositeOut compositeVertex(uint id : SV_VertexID) {
    CompositeOut o;
    // Both passes use the same y-up clip space with a flipped viewport, so the layer's first
    // row is the top of the screen.
    float2 uv = float2((id << 1) & 2, id & 2);
    o.uv = uv;
    o.position = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}

float4 compositePixel(CompositeOut i) : SV_Target {
    return hudLayer.SampleLevel(rampSampler, i.uv, 0);
}
