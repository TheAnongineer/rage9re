// Copyright 2026 The rage9re Authors
// SPDX-License-Identifier: GPL-3.0-only

// World view shaders: sky, terrain and sea, lit by the level timecycle. Compiled to SPIR-V with
// dxc (-spirv) by scripts/build.ps1, one module per entry point. RAGE world space: metres, z up,
// y north. Depth is reversed (near 1, far 0).
[[vk::binding(0, 0)]] cbuffer Frame : register(b0) {
    row_major float4x4 viewProjection;
    row_major float4x4 inverseViewProjection;
    float4 camera;          // xyz position, w fog density
    float4 lightDirection;  // xyz towards the light, w sun disc strength
    float4 lightColor;
    float4 ambient;
    float4 zenith;
    float4 horizon;
    float4 sea;             // rgb sea colour
    float4 extra;           // x exposure
};

struct DrawMode { float4 flags; };   // x = 1 while drawing the sea
[[vk::push_constant]] DrawMode mode;

float3 sky(float3 dir) {
    float up = dir.z;
    float3 color = lerp(horizon.rgb, zenith.rgb, pow(saturate(up), 0.45));
    if (up < 0) color = lerp(horizon.rgb, horizon.rgb * 0.55, saturate(-up * 3));
    float s = saturate(dot(dir, lightDirection.xyz));
    color += lightColor.rgb * (pow(s, 1500) * 40 * lightDirection.w + pow(s, 10) * 0.15);
    return color;
}

float3 finish(float3 color) {
    color *= extra.x;
    color = color * (2.51 * color + 0.03) / (color * (2.43 * color + 0.59) + 0.14);
    return pow(saturate(color), 1 / 2.2);
}

struct SkyOut {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 clip : TEXCOORD0;
};

SkyOut skyVertex(uint id : SV_VertexID) {
    SkyOut o;
    float2 uv = float2((id << 1) & 2, id & 2);
    o.clip = uv * float2(2, -2) + float2(-1, 1);
    o.position = float4(o.clip, 0, 1);
    return o;
}

float4 skyPixel(SkyOut i) : SV_Target {
    float4 far = mul(float4(i.clip, 1, 1), inverseViewProjection);
    return float4(finish(sky(normalize(far.xyz / far.w - camera.xyz))), 1);
}

struct SurfaceOut {
    float4 position : SV_Position;
    [[vk::location(0)]] float3 world : TEXCOORD0;
    [[vk::location(1)]] float3 normal : NORMAL;
    [[vk::location(2)]] float2 material : TEXCOORD1;
};

SurfaceOut surfaceVertex([[vk::location(0)]] float3 position : POSITION,
                         [[vk::location(1)]] float3 normal : NORMAL,
                         [[vk::location(2)]] float2 material : TEXCOORD) {
    SurfaceOut o;
    o.world = position;
    o.normal = normal;
    o.material = material;
    o.position = mul(float4(position, 1), viewProjection);
    return o;
}

float4 surfacePixel(SurfaceOut i) : SV_Target {
    float3 toCamera = camera.xyz - i.world;
    float distance = length(toCamera);
    float3 view = toCamera / distance;
    float3 light = lightColor.rgb * saturate(lightDirection.z * 4);
    float3 color;
    if (mode.flags.x > 0.5) {
        float fresnel = 0.02 + 0.98 * pow(1 - saturate(view.z), 5);
        float3 reflected = sky(reflect(-view, float3(0, 0, 1)));
        color = lerp(sea.rgb * (ambient.rgb + light * saturate(lightDirection.z)), reflected, fresnel);
    } else {
        float3 n = normalize(i.normal);
        float3 sand = float3(0.62, 0.56, 0.42), green = float3(0.16, 0.24, 0.10), rock = float3(0.36, 0.33, 0.29);
        float3 urban = float3(0.42, 0.42, 0.40), seabed = float3(0.48, 0.44, 0.33);
        float3 albedo = lerp(green, rock, saturate((1 - n.z) * 6));
        albedo = lerp(albedo, urban, saturate(i.material.y));
        albedo = lerp(albedo, sand, saturate(i.material.x));
        albedo = lerp(seabed, albedo, saturate(i.world.z + 1));
        color = albedo * (light * saturate(dot(n, lightDirection.xyz)) + ambient.rgb);
    }
    float fog = 1 - exp(-distance * camera.w);
    color = lerp(color, sky(normalize(float3(-view.xy, 0.02))), fog);
    return float4(finish(color), 1);
}
