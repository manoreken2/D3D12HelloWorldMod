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

#include <windows.h>
#include <DirectXMath.h>
#include <cstring>
#include <string>
#include <vector>
#include "GltfLoader.h"

#define CGLTF_IMPLEMENTATION
#include "cgltf.h"

using namespace DirectX;

namespace
{
    std::string WideToUtf8(const std::wstring& text)
    {
        if (text.empty())
        {
            return {};
        }

        const int size = WideCharToMultiByte(
            CP_UTF8,
            0,
            text.c_str(),
            static_cast<int>(text.size()),
            nullptr,
            0,
            nullptr,
            nullptr);
        if (size <= 0)
        {
            return {};
        }

        std::string result(static_cast<size_t>(size), '\0');
        WideCharToMultiByte(
            CP_UTF8,
            0,
            text.c_str(),
            static_cast<int>(text.size()),
            &result[0],
            size,
            nullptr,
            nullptr);
        return result;
    }

    std::wstring Utf8ToWide(const char* text)
    {
        if (text == nullptr || *text == '\0')
        {
            return {};
        }

        const int size = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
        if (size <= 0)
        {
            return {};
        }

        std::wstring result(static_cast<size_t>(size - 1), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, text, -1, &result[0], size);
        return result;
    }

    std::wstring GetDirectory(const std::wstring& path)
    {
        const size_t slash = path.find_last_of(L"/\\");
        if (slash == std::wstring::npos)
        {
            return {};
        }
        return path.substr(0, slash + 1);
    }

    const char* CgltfResultToString(cgltf_result result)
    {
        switch (result)
        {
        case cgltf_result_success: return "success";
        case cgltf_result_data_too_short: return "data too short";
        case cgltf_result_unknown_format: return "unknown format";
        case cgltf_result_invalid_json: return "invalid JSON";
        case cgltf_result_invalid_gltf: return "invalid glTF";
        case cgltf_result_invalid_options: return "invalid options";
        case cgltf_result_file_not_found: return "file not found";
        case cgltf_result_io_error: return "I/O error";
        case cgltf_result_out_of_memory: return "out of memory";
        case cgltf_result_legacy_gltf: return "legacy glTF";
        default: return "unknown error";
        }
    }

    const cgltf_attribute* FindAttribute(const cgltf_primitive* primitive, cgltf_attribute_type type, int index = 0)
    {
        for (cgltf_size i = 0; i < primitive->attributes_count; ++i)
        {
            const cgltf_attribute& attribute = primitive->attributes[i];
            if (attribute.type == type && attribute.index == index)
            {
                return &attribute;
            }
        }
        return nullptr;
    }

    // cgltf's world matrix is column-major. Reinterpreting it as row-major gives the
    // transpose required for DirectXMath's row-vector multiplication convention.
    XMMATRIX GltfMatrixToDirectXMath(const cgltf_float* matrix)
    {
        XMFLOAT4X4 result;
        std::memcpy(&result, matrix, sizeof(result));
        return XMLoadFloat4x4(&result);
    }

    int TextureIndexFromView(const cgltf_texture_view& view, const cgltf_data* data)
    {
        if (view.texture == nullptr)
        {
            return -1;
        }

        const ptrdiff_t index = view.texture - data->textures;
        if (index < 0 || static_cast<size_t>(index) >= data->textures_count)
        {
            return -1;
        }
        return static_cast<int>(index);
    }
}

bool LoadGltfScene(const std::wstring& gltfPath, GltfScene& outScene, std::string& outError)
{
    outScene = {};
    outError.clear();

    const std::string utf8Path = WideToUtf8(gltfPath);

    cgltf_options options = {};
    cgltf_data* data = nullptr;
    cgltf_result result = cgltf_parse_file(&options, utf8Path.c_str(), &data);
    if (result != cgltf_result_success)
    {
        outError = std::string("cgltf_parse_file failed: ") + CgltfResultToString(result);
        return false;
    }

    result = cgltf_load_buffers(&options, data, utf8Path.c_str());
    if (result != cgltf_result_success)
    {
        outError = std::string("cgltf_load_buffers failed: ") + CgltfResultToString(result);
        cgltf_free(data);
        return false;
    }

    // Materials.
    outScene.materials.resize(data->materials_count);
    std::vector<uint8_t> textureIsSrgb(data->textures_count, 0);

    for (cgltf_size i = 0; i < data->materials_count; ++i)
    {
        const cgltf_material& src = data->materials[i];
        GltfMaterial& dst = outScene.materials[i];

        if (src.has_pbr_metallic_roughness)
        {
            const cgltf_pbr_metallic_roughness& pbr = src.pbr_metallic_roughness;
            dst.baseColorFactor = {
                pbr.base_color_factor[0],
                pbr.base_color_factor[1],
                pbr.base_color_factor[2],
                pbr.base_color_factor[3]
            };
            dst.metallicFactor = pbr.metallic_factor;
            dst.roughnessFactor = pbr.roughness_factor;

            dst.baseColorTexture = TextureIndexFromView(pbr.base_color_texture, data);
            if (dst.baseColorTexture >= 0)
            {
                textureIsSrgb[dst.baseColorTexture] = 1;
            }

            dst.metallicRoughnessTexture = TextureIndexFromView(pbr.metallic_roughness_texture, data);
        }

        dst.normalTexture = TextureIndexFromView(src.normal_texture, data);
        if (dst.normalTexture >= 0)
        {
            dst.normalScale = src.normal_texture.scale;
        }

        dst.emissiveFactor = {
            src.emissive_factor[0],
            src.emissive_factor[1],
            src.emissive_factor[2]
        };

        const int emissiveTexture = TextureIndexFromView(src.emissive_texture, data);
        if (emissiveTexture >= 0)
        {
            textureIsSrgb[emissiveTexture] = 1;
        }

        if (src.alpha_mode == cgltf_alpha_mode_mask)
        {
            dst.flags |= GltfMaterialFlagAlphaMask;
            dst.alphaCutoff = (src.alpha_cutoff > 0.0f) ? src.alpha_cutoff : 0.5f;
        }
    }

    // Textures (external image files).
    const std::wstring baseDirectory = GetDirectory(gltfPath);
    outScene.textures.resize(data->textures_count);

    for (cgltf_size i = 0; i < data->textures_count; ++i)
    {
        const cgltf_texture& texture = data->textures[i];
        if (texture.image == nullptr || texture.image->uri == nullptr || texture.image->uri[0] == '\0')
        {
            outError = "glTF texture " + std::to_string(i) + " has no external image URI (embedded images are not supported)";
            cgltf_free(data);
            return false;
        }

        outScene.textures[i].imagePath = baseDirectory + Utf8ToWide(texture.image->uri);
        outScene.textures[i].srgb = (textureIsSrgb[i] != 0);
    }

    // Geometry. Bake each node's world transform into the vertex data.
    int defaultMaterialIndex = -1;

    for (cgltf_size nodeIndex = 0; nodeIndex < data->nodes_count; ++nodeIndex)
    {
        const cgltf_node& node = data->nodes[nodeIndex];
        if (node.mesh == nullptr)
        {
            continue;
        }

        cgltf_float worldMatrixArray[16];
        cgltf_node_transform_world(&node, worldMatrixArray);
        const XMMATRIX worldMatrix = GltfMatrixToDirectXMath(worldMatrixArray);

        for (cgltf_size primitiveIndex = 0; primitiveIndex < node.mesh->primitives_count; ++primitiveIndex)
        {
            const cgltf_primitive& primitive = node.mesh->primitives[primitiveIndex];

            const cgltf_attribute* positionAttribute = FindAttribute(&primitive, cgltf_attribute_type_position);
            if (positionAttribute == nullptr || positionAttribute->data == nullptr)
            {
                continue;
            }

            const cgltf_accessor* positionAccessor = positionAttribute->data;
            const cgltf_attribute* normalAttribute = FindAttribute(&primitive, cgltf_attribute_type_normal);
            const cgltf_attribute* tangentAttribute = FindAttribute(&primitive, cgltf_attribute_type_tangent);
            const cgltf_attribute* texcoordAttribute = FindAttribute(&primitive, cgltf_attribute_type_texcoord, 0);

            const cgltf_accessor* normalAccessor = normalAttribute ? normalAttribute->data : nullptr;
            const cgltf_accessor* tangentAccessor = tangentAttribute ? tangentAttribute->data : nullptr;
            const cgltf_accessor* texcoordAccessor = texcoordAttribute ? texcoordAttribute->data : nullptr;

            const uint32_t vertexCount = static_cast<uint32_t>(positionAccessor->count);
            const uint32_t vertexOffset = static_cast<uint32_t>(outScene.vertices.size());
            outScene.vertices.resize(static_cast<size_t>(vertexOffset) + vertexCount);

            for (uint32_t v = 0; v < vertexCount; ++v)
            {
                float position[3] = {};
                float normal[3] = { 0.0f, 1.0f, 0.0f };
                float tangent[4] = { 1.0f, 0.0f, 0.0f, 1.0f };
                float uv[2] = {};

                cgltf_accessor_read_float(positionAccessor, v, position, 3);
                if (normalAccessor != nullptr)
                {
                    cgltf_accessor_read_float(normalAccessor, v, normal, 3);
                }
                if (tangentAccessor != nullptr)
                {
                    cgltf_accessor_read_float(tangentAccessor, v, tangent, 4);
                }
                if (texcoordAccessor != nullptr)
                {
                    cgltf_accessor_read_float(texcoordAccessor, v, uv, 2);
                }

                XMVECTOR positionVector = XMVector3TransformCoord(
                    XMLoadFloat3(reinterpret_cast<const XMFLOAT3*>(position)),
                    worldMatrix);
                XMVECTOR normalVector = XMVector3TransformNormal(
                    XMLoadFloat3(reinterpret_cast<const XMFLOAT3*>(normal)),
                    worldMatrix);
                normalVector = XMVector3Normalize(normalVector);

                const float tangentXyz[3] = { tangent[0], tangent[1], tangent[2] };
                XMVECTOR tangentVector = XMVector3TransformNormal(
                    XMLoadFloat3(reinterpret_cast<const XMFLOAT3*>(tangentXyz)),
                    worldMatrix);
                tangentVector = XMVector3Normalize(tangentVector);

                GltfVertex& dst = outScene.vertices[static_cast<size_t>(vertexOffset) + v];
                XMStoreFloat3(&dst.position, positionVector);
                XMStoreFloat3(&dst.normal, normalVector);
                XMFLOAT3 tangentOut;
                XMStoreFloat3(&tangentOut, tangentVector);
                dst.tangent = { tangentOut.x, tangentOut.y, tangentOut.z, tangent[3] };
                dst.uv = { uv[0], uv[1] };
            }

            const uint32_t firstIndex = static_cast<uint32_t>(outScene.indices.size());
            const uint32_t indexCount = primitive.indices
                ? static_cast<uint32_t>(primitive.indices->count)
                : vertexCount;
            outScene.indices.reserve(static_cast<size_t>(firstIndex) + indexCount);

            for (uint32_t i = 0; i < indexCount; ++i)
            {
                const uint32_t localIndex = primitive.indices
                    ? static_cast<uint32_t>(cgltf_accessor_read_index(primitive.indices, i))
                    : i;
                outScene.indices.push_back(vertexOffset + localIndex);
            }

            uint32_t materialIndex = 0;
            if (primitive.material != nullptr)
            {
                materialIndex = static_cast<uint32_t>(primitive.material - data->materials);
            }
            else
            {
                if (defaultMaterialIndex < 0)
                {
                    defaultMaterialIndex = static_cast<int>(outScene.materials.size());
                    outScene.materials.push_back(GltfMaterial{});
                }
                materialIndex = static_cast<uint32_t>(defaultMaterialIndex);
            }

            GltfDrawItem drawItem;
            drawItem.indexCount = indexCount;
            drawItem.firstIndex = firstIndex;
            drawItem.materialIndex = materialIndex;
            outScene.drawItems.push_back(drawItem);
        }
    }

    cgltf_free(data);

    if (outScene.vertices.empty() || outScene.indices.empty())
    {
        outError = "glTF scene contains no geometry";
        return false;
    }

    return true;
}
