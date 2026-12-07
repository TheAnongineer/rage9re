// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// World models (drawables placed by the map): instanced meshes in RAGE world space, lit by the same
// timecycle constants as the terrain. Compiled to SPIR-V with dxc (-spirv) by scripts/build.ps1.
// Depth is reversed (near 1, far 0).
[[vk::binding(0, 0)]] cbuffer Frame : register(b0) {
    row_major float4x4 viewProjection;
    row_major float4x4 inverseViewProjection;
    float4 camera;          // xyz position, w fog density
    float4 lightDirection;  // xyz towards the light, w sun disc strength
    float4 lightColor;
    float4 ambient;
    float4 zenith;
    float4 horizon;
    float4 sea;
    float4 extra;           // x exposure
};

// The part's albedo texture (a white texel when the part has none).
[[vk::binding(0, 1)]] Texture2D albedoTexture : register(t0, space1);
[[vk::binding(1, 1)]] SamplerState albedoSampler : register(s0, space1);

struct Material {
    float4 tint;    // rgb multiplier, a: alpha cut-off (0 = opaque)
};
[[vk::push_constant]] Material material;

float3 sky(float3 dir) {
    float up = dir.z;
    float3 color = lerp(horizon.rgb, zenith.rgb, pow(saturate(up), 0.45));
    if (up < 0) color = lerp(horizon.rgb, horizon.rgb * 0.55, saturate(-up * 3));
    float s = saturate(dot(dir, lightDirection.xyz));
    color += lightColor.rgb * (pow(s, 10) * 0.15);
    return color;
}

float3 finish(float3 color) {
    color *= extra.x;
    color = color * (2.51 * color + 0.03) / (color * (2.43 * color + 0.59) + 0.14);
    return pow(saturate(color), 1 / 2.2);
}

struct ModelIn {
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float3 normal : NORMAL;
    [[vk::location(2)]] float2 uv : TEXCOORD0;
    [[vk::location(3)]] float4 color : COLOR0;
    // Per instance: the rows of the 3 x 4 object-to-world matrix.
    [[vk::location(4)]] float4 row0 : TEXCOORD1;
    [[vk::location(5)]] float4 row1 : TEXCOORD2;
    [[vk::location(6)]] float4 row2 : TEXCOORD3;
};

struct ModelOut {
    float4 position : SV_Position;
    [[vk::location(0)]] float3 world : TEXCOORD0;
    [[vk::location(1)]] float3 normal : NORMAL;
    [[vk::location(2)]] float2 uv : TEXCOORD1;
    [[vk::location(3)]] float4 color : COLOR0;
};

ModelOut modelVertex(ModelIn i) {
    ModelOut o;
    float4 p = float4(i.position, 1);
    o.world = float3(dot(i.row0, p), dot(i.row1, p), dot(i.row2, p));
    o.normal = float3(dot(i.row0.xyz, i.normal), dot(i.row1.xyz, i.normal), dot(i.row2.xyz, i.normal));
    o.uv = i.uv;
    o.color = i.color;
    o.position = mul(float4(o.world, 1), viewProjection);
    return o;
}

float4 modelPixel(ModelOut i, bool front : SV_IsFrontFace) : SV_Target {
    float4 texel = albedoTexture.Sample(albedoSampler, i.uv);
    float alpha = texel.a * i.color.a;
    if (material.tint.a > 0 && alpha < material.tint.a) discard;
    float3 albedo = pow(texel.rgb, 2.2) * i.color.rgb * material.tint.rgb;
    float3 n = normalize(i.normal);
    if (!front) n = -n;   // two-sided parts (foliage, signs)
    float3 toCamera = camera.xyz - i.world;
    float distance = length(toCamera);
    float3 view = toCamera / max(distance, 0.001);
    float3 light = lightColor.rgb * saturate(lightDirection.z * 4);
    float3 color = albedo * (light * saturate(dot(n, lightDirection.xyz)) + ambient.rgb * (0.6 + 0.4 * saturate(n.z)));
    float fog = 1 - exp(-distance * camera.w);
    color = lerp(color, sky(normalize(float3(-view.xy, 0.02))), fog);
    return float4(finish(color), 1);
}
