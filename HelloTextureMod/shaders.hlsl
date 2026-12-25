//*********************************************************
//
// Copyright (c) Microsoft. All rights reserved.
// This code is licensed under the MIT License (MIT).
// THIS CODE IS PROVIDED *AS IS* WITHOUT WARRANTY OF
// ANY KIND, EITHER EXPRESS OR IMPLIED, INCLUDING ANY
// IMPLIED WARRANTIES OF FITNESS FOR A PARTICULAR
// PURPOSE, MERCHANTABILITY, OR NON-INFRINGEMENT.
//
//*********************************************************

// Scene constants. Scene color is Rec.709 scene-linear luminance with 80 nits = 1.0.
cbuffer FrameConstants : register(b0)
{
    row_major float4x4 gViewProjection;
    row_major float4x4 gPreviousViewProjection;
    row_major float4x4 gLightViewProjection;
    float4 gCameraPosition;
    float4 gLightDirection;    // Direction from surface toward the light (normalized).
    float4 gLightColor;        // RGB radiance.
    float4 gAmbientColor;      // RGB ambient radiance.
    float2 gJitterNdc;
    float2 gPadding;
};

cbuffer MaterialConstants : register(b1)
{
    float4 gBaseColorFactor;
    float4 gEmissiveFactor;
    float gMetallicFactor;
    float gRoughnessFactor;
    float gNormalScale;
    float gAlphaCutoff;
    uint gFlags;
    uint3 gMaterialPadding;
};

Texture2D<float4> gBaseColorTexture : register(t0);
Texture2D<float4> gNormalTexture : register(t1);
Texture2D<float4> gMetallicRoughnessTexture : register(t2);
Texture2D<float> gShadowMap : register(t3);
SamplerState gLinearWrapSampler : register(s0);
SamplerState gShadowSampler : register(s1);

struct SceneVSInput
{
    float3 position : POSITION;
    float3 normal : NORMAL;
    float4 tangent : TANGENT;
    float2 uv : TEXCOORD0;
};

struct ScenePSInput
{
    float4 position : SV_POSITION;
    float3 worldPosition : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float4 tangent : TEXCOORD2;
    float2 uv : TEXCOORD3;
};

struct ScenePSOutput
{
    float4 color : SV_TARGET0;
    float2 motionVector : SV_TARGET1;
};

ScenePSInput SceneVS(SceneVSInput input)
{
    ScenePSInput output;

    float4 clipPos = mul(float4(input.position, 1.0f), gViewProjection);

    // Apply Halton32 sub-pixel jitter in clip space.
    clipPos.xy += gJitterNdc * clipPos.w;

    output.position = clipPos;
    output.worldPosition = input.position;
    output.normal = input.normal;
    output.tangent = input.tangent;
    output.uv = input.uv;
    return output;
}

static const float PI = 3.14159265359f;

float DistributionGGX(float NdotH, float roughness)
{
    float a = roughness * roughness;
    float a2 = a * a;
    float d = (NdotH * NdotH) * (a2 - 1.0f) + 1.0f;
    return a2 / max(PI * d * d, 1e-7f);
}

float3 FresnelSchlick(float cosTheta, float3 F0)
{
    float t = pow(saturate(1.0f - cosTheta), 5.0f);
    return F0 + (1.0f - F0) * t;
}

float VisibilitySmithGGXCorrelated(float NdotV, float NdotL, float roughness)
{
    float a = roughness * roughness;
    float a2 = a * a;
    float lambdaV = NdotL * sqrt(NdotV * NdotV * (1.0f - a2) + a2);
    float lambdaL = NdotV * sqrt(NdotL * NdotL * (1.0f - a2) + a2);
    return 0.5f / max(lambdaV + lambdaL, 1e-5f);
}

static const float SHADOW_MAP_SIZE = 2048.0f;

// 3x3 PCF shadow lookup against the reverse-Z directional light shadow map.
// Returns 1.0 when fully lit, 0.0 when fully shadowed.
float SampleShadowFactor(float3 worldPosition, float3 N, float3 L)
{
    const float4 lightClip = mul(float4(worldPosition, 1.0f), gLightViewProjection);
    const float2 uv = float2(lightClip.x * 0.5f + 0.5f, -lightClip.y * 0.5f + 0.5f);
    const float fragmentDepth = lightClip.z;

    if (uv.x < 0.0f || uv.x > 1.0f || uv.y < 0.0f || uv.y > 1.0f ||
        fragmentDepth < 0.0f || fragmentDepth > 1.0f)
    {
        return 1.0f;
    }

    // Simple normal-dependent bias, tuned for the orthographic light frustum.
    const float bias = 0.0007f + 0.0025f * (1.0f - saturate(dot(N, L)));
    const float2 texelSize = 1.0f / float2(SHADOW_MAP_SIZE, SHADOW_MAP_SIZE);

    float lit = 0.0f;
    for (int y = -1; y <= 1; ++y)
    {
        for (int x = -1; x <= 1; ++x)
        {
            const float2 sampleUv = uv + float2(x, y) * texelSize;
            const float storedDepth = gShadowMap.Sample(gShadowSampler, sampleUv);
            // Reverse-Z: closer surfaces have larger depth. An occluder is closer to the
            // light than the fragment when storedDepth > fragmentDepth, so the fragment is
            // lit when fragmentDepth + bias >= storedDepth.
            lit += (fragmentDepth + bias >= storedDepth) ? 1.0f : 0.0f;
        }
    }
    return lit / 9.0f;
}

ScenePSOutput ScenePS(ScenePSInput input)
{
    ScenePSOutput output;

    // Motion vector in UV space from the current pixel to its previous-frame position.
    // The jittered projection is intentionally NOT used here: FSR2 wants unjittered motion vectors.
    const float4 currentClip = mul(float4(input.worldPosition, 1.0f), gViewProjection);
    const float4 previousClip = mul(float4(input.worldPosition, 1.0f), gPreviousViewProjection);
    const float2 currentNdc = currentClip.xy / currentClip.w;
    const float2 previousNdc = previousClip.xy / previousClip.w;
    output.motionVector = (previousNdc - currentNdc) * float2(0.5f, -0.5f);

    const float4 baseColorSample = gBaseColorTexture.Sample(gLinearWrapSampler, input.uv);

    // glTF alpha MASK mode.
    if ((gFlags & 1u) != 0u && baseColorSample.a * gBaseColorFactor.a < gAlphaCutoff)
    {
        discard;
    }

    const float3 albedo = baseColorSample.rgb * gBaseColorFactor.rgb;

    // glTF metallicRoughnessTexture: G = roughness, B = metallic.
    const float3 metallicRoughnessSample = gMetallicRoughnessTexture.Sample(gLinearWrapSampler, input.uv).rgb;
    const float metallic = saturate(metallicRoughnessSample.b * gMetallicFactor);
    const float roughness = clamp(metallicRoughnessSample.g * gRoughnessFactor, 0.045f, 1.0f);

    // Normal mapping.
    const float3 N = normalize(input.normal);
    float3 T = input.tangent.xyz - N * dot(N, input.tangent.xyz);
    const float tangentLength = length(T);
    if (tangentLength > 1e-5f)
    {
        T /= tangentLength;
    }
    else
    {
        const float3 up = abs(N.y) < 0.99f ? float3(0.0f, 1.0f, 0.0f) : float3(1.0f, 0.0f, 0.0f);
        T = normalize(cross(up, N));
    }
    const float tangentSign = input.tangent.w < 0.0f ? -1.0f : 1.0f;
    const float3 B = cross(N, T) * tangentSign;

    float3 tangentNormal = gNormalTexture.Sample(gLinearWrapSampler, input.uv).xyz * 2.0f - 1.0f;
    tangentNormal.xy *= gNormalScale;
    const float3 shadingNormal = normalize(
        tangentNormal.x * T +
        tangentNormal.y * B +
        tangentNormal.z * N);

    const float3 V = normalize(gCameraPosition.xyz - input.worldPosition);
    const float3 L = normalize(gLightDirection.xyz);
    const float3 H = normalize(V + L);

    const float NdotL = saturate(dot(shadingNormal, L));
    const float NdotV = saturate(dot(shadingNormal, V));
    const float NdotH = saturate(dot(shadingNormal, H));
    const float VdotH = saturate(dot(V, H));

    const float3 F0 = lerp(float3(0.04f, 0.04f, 0.04f), albedo, metallic);
    const float D = DistributionGGX(NdotH, roughness);
    const float Vis = VisibilitySmithGGXCorrelated(max(NdotV, 1e-4f), max(NdotL, 1e-4f), roughness);
    const float3 F = FresnelSchlick(VdotH, F0);

    const float3 specular = D * Vis * F;
    const float3 kD = (1.0f - F) * (1.0f - metallic);
    const float3 diffuse = kD * albedo / PI;

    const float shadow = SampleShadowFactor(input.worldPosition, shadingNormal, L);
    const float3 directLighting = (diffuse + specular) * gLightColor.rgb * NdotL * shadow;

    // Simple ambient approximation until IBL is added.
    const float3 ambient = albedo * (1.0f - metallic) * gAmbientColor.rgb;
    const float3 emissive = gEmissiveFactor.rgb;

    output.color = float4(directLighting + ambient + emissive, 1.0f);
    return output;
}

struct ShadowVSInput
{
    float3 position : POSITION;
    float2 uv : TEXCOORD0;
};

struct ShadowVSOutput
{
    float4 position : SV_POSITION;
    float2 uv : TEXCOORD0;
};

ShadowVSOutput ShadowVS(ShadowVSInput input)
{
    ShadowVSOutput output;
    output.position = mul(float4(input.position, 1.0f), gLightViewProjection);
    output.uv = input.uv;
    return output;
}

void ShadowPS(ShadowVSOutput input)
{
    // Alpha MASK materials must not cast solid quad shadows.
    // Only sample the base color texture for alpha-masked materials to avoid texture
    // bandwidth on the many opaque Sponza materials.
    if ((gFlags & 1u) != 0u)
    {
        const float4 baseColorSample = gBaseColorTexture.Sample(gLinearWrapSampler, input.uv);
        if (baseColorSample.a * gBaseColorFactor.a < gAlphaCutoff)
        {
            discard;
        }
    }
}

struct PresentVSOutput
{
    float4 position : SV_POSITION;
    float2 uv : TEXCOORD0;
};

Texture2D<float4> gSceneColor : register(t0);
SamplerState gLinearClampSampler : register(s0);

PresentVSOutput PresentVS(uint vertexId : SV_VertexID)
{
    PresentVSOutput output;

    // Fullscreen triangle.
    const float2 uv = float2((vertexId << 1) & 2, vertexId & 2);
    output.uv = uv;
    output.position = float4(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f, 0.0f, 1.0f);
    return output;
}

float4 PresentPS(PresentVSOutput input) : SV_TARGET
{
    // The scene buffer already holds Rec.709 scene-linear luminance with
    // 80 nits = 1.0, which is exactly the scRGB convention. No color
    // conversion or tonemapping is performed here.
    return gSceneColor.Sample(gLinearClampSampler, input.uv);
}
