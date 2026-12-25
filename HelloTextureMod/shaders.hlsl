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
    float2 gJitterNdc;
    float2 gPadding;
};

struct SceneVSInput
{
    float3 position : POSITION;
    float3 color : COLOR;
};

struct ScenePSInput
{
    float4 position : SV_POSITION;
    float3 color : COLOR;
};

ScenePSInput SceneVS(SceneVSInput input)
{
    ScenePSInput output;

    float4 clipPos = mul(float4(input.position, 1.0f), gViewProjection);

    // Apply Halton32 sub-pixel jitter in clip space.
    clipPos.xy += gJitterNdc * clipPos.w;

    output.position = clipPos;
    output.color = input.color;
    return output;
}

float4 ScenePS(ScenePSInput input) : SV_TARGET
{
    return float4(input.color, 1.0f);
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
