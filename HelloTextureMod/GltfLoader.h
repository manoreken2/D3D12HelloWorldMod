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

#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include <DirectXMath.h>

struct GltfVertex
{
    DirectX::XMFLOAT3 position;
    DirectX::XMFLOAT3 normal;
    DirectX::XMFLOAT4 tangent;
    DirectX::XMFLOAT2 uv;
};

struct GltfDrawItem
{
    uint32_t indexCount = 0;
    uint32_t firstIndex = 0;
    uint32_t materialIndex = 0;
};

constexpr uint32_t GltfMaterialFlagAlphaMask = 1u << 0;

struct GltfMaterial
{
    DirectX::XMFLOAT4 baseColorFactor = { 1.0f, 1.0f, 1.0f, 1.0f };
    DirectX::XMFLOAT3 emissiveFactor = { 0.0f, 0.0f, 0.0f };
    float metallicFactor = 1.0f;
    float roughnessFactor = 1.0f;
    float normalScale = 1.0f;
    float alphaCutoff = 0.5f;
    uint32_t flags = 0;

    int baseColorTexture = -1;
    int normalTexture = -1;
    int metallicRoughnessTexture = -1;
};

struct GltfTexture
{
    std::wstring imagePath;
    bool srgb = false;
};

struct GltfScene
{
    std::vector<GltfVertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<GltfDrawItem> drawItems;
    std::vector<GltfMaterial> materials;
    std::vector<GltfTexture> textures;
};

bool LoadGltfScene(const std::wstring& gltfPath, GltfScene& outScene, std::string& outError);
