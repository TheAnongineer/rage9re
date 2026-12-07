// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// The HUD's background blur (HUD_EFFECT_BACKGROUND_BLUR): the world is drawn into a scene image,
// downsampled and blurred, then presented, and the blurred image shows through rounded rectangles
// where the HUD asks for it. Clip space is y-up (the renderer uses a negative-height viewport).

struct PostParams {
    float4 a;   // blur: step direction (xy), step size in uv (zw) | region: x, y, width, height (pixels)
    float4 b;   // region: corner radius, alpha, screen width, screen height
};
[[vk::push_constant]] PostParams p;
[[vk::combinedImageSampler]][[vk::binding(0, 0)]] Texture2D source;
[[vk::combinedImageSampler]][[vk::binding(0, 0)]] SamplerState sourceSampler;

struct FullOut {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

FullOut fullscreenVertex(uint id : SV_VertexID) {
    FullOut o;
    float2 uv = float2((id << 1) & 2, id & 2);
    o.uv = uv;
    o.position = float4(uv.x * 2 - 1, 1 - uv.y * 2, 0, 1);
    return o;
}

float4 copyPixel(FullOut i) : SV_Target {
    return float4(source.SampleLevel(sourceSampler, i.uv, 0).rgb, 1);
}

// A 9-tap Gaussian along the step direction.
float4 blurPixel(FullOut i) : SV_Target {
    const float weights[5] = {0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216};
    float2 step = p.a.xy * p.a.zw;
    float4 c = source.SampleLevel(sourceSampler, i.uv, 0) * weights[0];
    for (int k = 1; k < 5; ++k) {
        c += source.SampleLevel(sourceSampler, i.uv + step * k, 0) * weights[k];
        c += source.SampleLevel(sourceSampler, i.uv - step * k, 0) * weights[k];
    }
    return c;
}

struct RegionOut {
    float4 position : SV_Position;
    float2 pixel : TEXCOORD0;
};

RegionOut regionVertex(uint id : SV_VertexID) {
    float2 corner = float2((id == 1 || id == 4 || id == 5) ? 1 : 0, (id == 2 || id == 3 || id == 5) ? 1 : 0);
    RegionOut o;
    float2 pixel = p.a.xy + corner * p.a.zw;
    o.pixel = pixel;
    o.position = float4(pixel.x / p.b.z * 2 - 1, 1 - pixel.y / p.b.w * 2, 0, 1);
    return o;
}

// The blurred background inside a rounded rectangle (signed distance, one pixel of antialiasing).
float4 regionPixel(RegionOut i) : SV_Target {
    float2 halfSize = p.a.zw * 0.5, center = p.a.xy + halfSize;
    float r = min(p.b.x, min(halfSize.x, halfSize.y));
    float2 q = abs(i.pixel - center) - (halfSize - r);
    float d = length(max(q, 0)) + min(max(q.x, q.y), 0) - r;
    float coverage = saturate(0.5 - d) * p.b.y;
    float3 c = source.SampleLevel(sourceSampler, i.pixel / p.b.zw, 0).rgb;
    return float4(c, coverage);
}
