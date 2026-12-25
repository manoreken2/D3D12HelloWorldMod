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
#include <wincodec.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <pix3.h>
#include <D3Dcompiler.h>
#include <DirectXMath.h>
#include "include/d3dx12/d3dx12.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>
#include <wrl.h>
#include <shellapi.h>
#include "D3D12HelloTexture.h"
#include "Halton.h"
#include "ffx_fsr2_dx12.h"
#include <algorithm>
#include <cfloat>

extern "C" { __declspec(dllexport) extern const UINT D3D12SDKVersion = 618; }
extern "C" { __declspec(dllexport) extern const char* D3D12SDKPath = u8".\\D3D12\\"; }

namespace
{
    // PIX command-list markers are picked up by Nsight Graphics GPU Trace as stage markers.
    void PerfBeginEvent(ID3D12GraphicsCommandList* commandList, const char* name)
    {
        PIXBeginEvent(commandList, PIX_COLOR(64, 200, 64), "%s", name);
    }

    void PerfEndEvent(ID3D12GraphicsCommandList* commandList)
    {
        PIXEndEvent(commandList);
    }

    void Fsr2MessageCallback(FfxFsr2MsgType type, const wchar_t* message)
    {
        const wchar_t* prefix = L"FSR2: ";
        if (type == FFX_FSR2_MESSAGE_TYPE_ERROR)
        {
            prefix = L"FSR2 ERROR: ";
        }
        else if (type == FFX_FSR2_MESSAGE_TYPE_WARNING)
        {
            prefix = L"FSR2 WARNING: ";
        }

        OutputDebugStringW(prefix);
        if (message != nullptr)
        {
            OutputDebugStringW(message);
        }
        OutputDebugStringW(L"\n");
    }

    bool DecodeImageWic(
        IWICImagingFactory* wicFactory,
        const std::wstring& path,
        UINT& width,
        UINT& height,
        std::vector<UINT8>& pixels)
    {
        ComPtr<IWICBitmapDecoder> decoder;
        HRESULT hr = wicFactory->CreateDecoderFromFilename(
            path.c_str(),
            nullptr,
            GENERIC_READ,
            WICDecodeMetadataCacheOnDemand,
            &decoder);
        if (FAILED(hr))
        {
            return false;
        }

        ComPtr<IWICBitmapFrameDecode> frame;
        hr = decoder->GetFrame(0, &frame);
        if (FAILED(hr))
        {
            return false;
        }

        hr = frame->GetSize(&width, &height);
        if (FAILED(hr) || width == 0 || height == 0)
        {
            return false;
        }

        ComPtr<IWICFormatConverter> converter;
        hr = wicFactory->CreateFormatConverter(&converter);
        if (FAILED(hr))
        {
            return false;
        }

        hr = converter->Initialize(
            frame.Get(),
            GUID_WICPixelFormat32bppRGBA,
            WICBitmapDitherTypeNone,
            nullptr,
            0.0,
            WICBitmapPaletteTypeCustom);
        if (FAILED(hr))
        {
            return false;
        }

        pixels.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
        hr = converter->CopyPixels(
            nullptr,
            width * 4,
            static_cast<UINT>(pixels.size()),
            pixels.data());
        if (FAILED(hr))
        {
            pixels.clear();
            return false;
        }

        return true;
    }

    float SrgbToLinearFloat(UINT8 value)
    {
        const float c = static_cast<float>(value) / 255.0f;
        return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
    }

    UINT8 LinearFloatToSrgb(float value)
    {
        value = std::clamp(value, 0.0f, 1.0f);
        const float s = value <= 0.0031308f ? value * 12.92f : 1.055f * std::pow(value, 1.0f / 2.4f) - 0.055f;
        return static_cast<UINT8>(s * 255.0f + 0.5f);
    }

    void DownsampleMip(
        const UINT8* src,
        UINT srcWidth,
        UINT srcHeight,
        UINT8* dst,
        UINT dstWidth,
        UINT dstHeight,
        bool srgb)
    {
        for (UINT y = 0; y < dstHeight; ++y)
        {
            const UINT y0 = (std::min)(y * 2, srcHeight - 1);
            const UINT y1 = (std::min)(y * 2 + 1, srcHeight - 1);
            for (UINT x = 0; x < dstWidth; ++x)
            {
                const UINT x0 = (std::min)(x * 2, srcWidth - 1);
                const UINT x1 = (std::min)(x * 2 + 1, srcWidth - 1);

                const UINT8* p00 = src + (static_cast<size_t>(y0) * srcWidth + x0) * 4;
                const UINT8* p10 = src + (static_cast<size_t>(y0) * srcWidth + x1) * 4;
                const UINT8* p01 = src + (static_cast<size_t>(y1) * srcWidth + x0) * 4;
                const UINT8* p11 = src + (static_cast<size_t>(y1) * srcWidth + x1) * 4;

                UINT8* out = dst + (static_cast<size_t>(y) * dstWidth + x) * 4;
                for (UINT c = 0; c < 3; ++c)
                {
                    if (srgb)
                    {
                        const float avg = 0.25f * (
                            SrgbToLinearFloat(p00[c]) + SrgbToLinearFloat(p10[c]) +
                            SrgbToLinearFloat(p01[c]) + SrgbToLinearFloat(p11[c]));
                        out[c] = LinearFloatToSrgb(avg);
                    }
                    else
                    {
                        const UINT sum = p00[c] + p10[c] + p01[c] + p11[c];
                        out[c] = static_cast<UINT8>((sum + 2) / 4);
                    }
                }
                const UINT alphaSum = p00[3] + p10[3] + p01[3] + p11[3];
                out[3] = static_cast<UINT8>((alphaSum + 2) / 4);
            }
        }
    }

    void UploadTexture(
        ID3D12Device* device,
        ID3D12GraphicsCommandList* commandList,
        const std::vector<UINT8>& pixels,
        UINT width,
        UINT height,
        DXGI_FORMAT format,
        std::vector<ComPtr<ID3D12Resource>>& uploadBuffers,
        ComPtr<ID3D12Resource>& outTexture)
    {
        // Generate a full mip chain with a CPU box filter (sRGB textures are filtered in linear space).
        const bool srgb = format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        UINT mipCount = 1;
        for (UINT size = (std::max)(width, height); size > 1; size >>= 1)
        {
            ++mipCount;
        }

        std::vector<std::vector<UINT8>> generatedMips(mipCount);
        std::vector<D3D12_SUBRESOURCE_DATA> subresources(mipCount, {});
        subresources[0].pData = pixels.data();
        subresources[0].RowPitch = width * 4;
        subresources[0].SlicePitch = subresources[0].RowPitch * height;

        const UINT8* previousLevel = pixels.data();
        UINT previousWidth = width;
        UINT previousHeight = height;
        for (UINT level = 1; level < mipCount; ++level)
        {
            const UINT mipWidth = (std::max)(previousWidth / 2, 1u);
            const UINT mipHeight = (std::max)(previousHeight / 2, 1u);
            generatedMips[level].resize(static_cast<size_t>(mipWidth) * mipHeight * 4);
            DownsampleMip(
                previousLevel,
                previousWidth,
                previousHeight,
                generatedMips[level].data(),
                mipWidth,
                mipHeight,
                srgb);

            subresources[level].pData = generatedMips[level].data();
            subresources[level].RowPitch = mipWidth * 4;
            subresources[level].SlicePitch = subresources[level].RowPitch * mipHeight;

            previousLevel = generatedMips[level].data();
            previousWidth = mipWidth;
            previousHeight = mipHeight;
        }

        D3D12_RESOURCE_DESC textureDesc = {};
        textureDesc.MipLevels = mipCount;
        textureDesc.Format = format;
        textureDesc.Width = width;
        textureDesc.Height = height;
        textureDesc.Flags = D3D12_RESOURCE_FLAG_NONE;
        textureDesc.DepthOrArraySize = 1;
        textureDesc.SampleDesc.Count = 1;
        textureDesc.SampleDesc.Quality = 0;
        textureDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;

        ThrowIfFailed(device->CreateCommittedResource(
            &CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT),
            D3D12_HEAP_FLAG_NONE,
            &textureDesc,
            D3D12_RESOURCE_STATE_COPY_DEST,
            nullptr,
            IID_PPV_ARGS(&outTexture)));

        const UINT64 uploadSize = GetRequiredIntermediateSize(outTexture.Get(), 0, mipCount);
        ComPtr<ID3D12Resource> uploadBuffer;
        ThrowIfFailed(device->CreateCommittedResource(
            &CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD),
            D3D12_HEAP_FLAG_NONE,
            &CD3DX12_RESOURCE_DESC::Buffer(uploadSize),
            D3D12_RESOURCE_STATE_GENERIC_READ,
            nullptr,
            IID_PPV_ARGS(&uploadBuffer)));

        UpdateSubresources(
            commandList,
            outTexture.Get(),
            uploadBuffer.Get(),
            0,
            0,
            mipCount,
            subresources.data());

        const CD3DX12_RESOURCE_BARRIER barrier = CD3DX12_RESOURCE_BARRIER::Transition(
            outTexture.Get(),
            D3D12_RESOURCE_STATE_COPY_DEST,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        commandList->ResourceBarrier(1, &barrier);

        uploadBuffers.push_back(uploadBuffer);
    }
}

D3D12HelloTexture::D3D12HelloTexture(UINT width, UINT height, std::wstring name) :
    DXSample(width, height, name),
    m_viewport(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height)),
    m_scissorRect(0, 0, static_cast<LONG>(width), static_cast<LONG>(height)),
    m_shadowViewport(0.0f, 0.0f, static_cast<float>(ShadowMapSize), static_cast<float>(ShadowMapSize)),
    m_shadowScissorRect(0, 0, static_cast<LONG>(ShadowMapSize), static_cast<LONG>(ShadowMapSize)),
    m_viewMatrix(XMMatrixIdentity()),
    m_projectionMatrix(XMMatrixIdentity())
{
}

void D3D12HelloTexture::OnInit()
{
    QueryPerformanceFrequency(&m_perfFrequency);
    QueryPerformanceCounter(&m_lastFrameCounter);

    LoadPipeline();
    LoadAssets();
}

// Load the rendering pipeline dependencies.
void D3D12HelloTexture::LoadPipeline()
{
    m_renderWidth = (m_width * RenderScaleNumerator) / RenderScaleDenominator;
    m_renderHeight = (m_height * RenderScaleNumerator) / RenderScaleDenominator;
    m_renderViewport = CD3DX12_VIEWPORT(0.0f, 0.0f, static_cast<float>(m_renderWidth), static_cast<float>(m_renderHeight));
    m_renderScissorRect = CD3DX12_RECT(0, 0, static_cast<LONG>(m_renderWidth), static_cast<LONG>(m_renderHeight));

    UINT dxgiFactoryFlags = 0;

#if defined(_DEBUG)
    // Enable the debug layer (requires the Graphics Tools "optional feature").
    // NOTE: Enabling the debug layer after device creation will invalidate the active device.
    {
        ComPtr<ID3D12Debug> debugController;
        if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debugController))))
        {
            debugController->EnableDebugLayer();

            // Enable additional debug layers.
            dxgiFactoryFlags |= DXGI_CREATE_FACTORY_DEBUG;
        }
    }
#endif

    ComPtr<IDXGIFactory4> factory;
    ThrowIfFailed(CreateDXGIFactory2(dxgiFactoryFlags, IID_PPV_ARGS(&factory)));

    if (m_useWarpDevice)
    {
        ComPtr<IDXGIAdapter> warpAdapter;
        ThrowIfFailed(factory->EnumWarpAdapter(IID_PPV_ARGS(&warpAdapter)));

        ThrowIfFailed(D3D12CreateDevice(
            warpAdapter.Get(),
            D3D_FEATURE_LEVEL_11_0,
            IID_PPV_ARGS(&m_device)
            ));
    }
    else
    {
        ComPtr<IDXGIAdapter1> hardwareAdapter;
        GetHardwareAdapter(factory.Get(), &hardwareAdapter);

        ThrowIfFailed(D3D12CreateDevice(
            hardwareAdapter.Get(),
            D3D_FEATURE_LEVEL_11_0,
            IID_PPV_ARGS(&m_device)
            ));
    }

    // Describe and create the command queue.
    D3D12_COMMAND_QUEUE_DESC queueDesc = {};
    queueDesc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
    queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;

    ThrowIfFailed(m_device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&m_commandQueue)));
    ThrowIfFailed(m_commandQueue->GetTimestampFrequency(&m_timestampFrequency));

    // Always present an HDR-capable scRGB float16 swap chain.
    // The scene color holds Rec.709 scene-linear luminance with 80 nits = 1.0,
    // which matches the scRGB convention. On SDR displays values above 1.0 saturate.
    DXGI_SWAP_CHAIN_DESC1 swapChainDesc = {};
    swapChainDesc.BufferCount = FrameCount;
    swapChainDesc.Width = m_width;
    swapChainDesc.Height = m_height;
    swapChainDesc.Format = SceneColorFormat;
    swapChainDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    swapChainDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    swapChainDesc.SampleDesc.Count = 1;

    ComPtr<IDXGISwapChain1> swapChain;
    ThrowIfFailed(factory->CreateSwapChainForHwnd(
        m_commandQueue.Get(),
        Win32Application::GetHwnd(),
        &swapChainDesc,
        nullptr,
        nullptr,
        &swapChain
        ));

    // This sample does not support fullscreen transitions.
    ThrowIfFailed(factory->MakeWindowAssociation(Win32Application::GetHwnd(), DXGI_MWA_NO_ALT_ENTER));

    ThrowIfFailed(swapChain.As(&m_swapChain));
    ThrowIfFailed(m_swapChain->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709));

    // Create descriptor heaps (the SRV heap is created after the glTF material count is known).
    {
        D3D12_DESCRIPTOR_HEAP_DESC rtvHeapDesc = {};
        rtvHeapDesc.NumDescriptors = FrameCount * 3;    // back buffers + scene color + motion vectors
        rtvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        rtvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        ThrowIfFailed(m_device->CreateDescriptorHeap(&rtvHeapDesc, IID_PPV_ARGS(&m_rtvHeap)));
        SetName(m_rtvHeap.Get(), L"RTV Descriptor Heap");

        D3D12_DESCRIPTOR_HEAP_DESC dsvHeapDesc = {};
        dsvHeapDesc.NumDescriptors = FrameCount + 1;    // per-frame reverse-Z depth + shadow map
        dsvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        dsvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        ThrowIfFailed(m_device->CreateDescriptorHeap(&dsvHeapDesc, IID_PPV_ARGS(&m_dsvHeap)));
        SetName(m_dsvHeap.Get(), L"DSV Descriptor Heap");

        m_rtvDescriptorSize = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        m_dsvDescriptorSize = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
    }

    // Create synchronization objects.
    ThrowIfFailed(m_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_fence)));
    SetName(m_fence.Get(), L"Frame Fence");

    m_fenceEvent = CreateEvent(nullptr, FALSE, FALSE, nullptr);
    if (m_fenceEvent == nullptr)
    {
        ThrowIfFailed(HRESULT_FROM_WIN32(GetLastError()));
    }
}

// Load the glTF scene and create scene resources.
void D3D12HelloTexture::LoadAssets()
{
    const std::wstring gltfPath = FindSponzaGltfPath();
    if (gltfPath.empty())
    {
        throw std::runtime_error(
            "Sponza.gltf was not found. Initialize the git submodule "
            "'HelloTextureMod/assets/glTF-Sample-Assets' and check the sparse-checkout.");
    }

    GltfScene scene;
    std::string loadError;
    if (!LoadGltfScene(gltfPath, scene, loadError))
    {
        throw std::runtime_error("Failed to load glTF: " + loadError);
    }

    m_drawItems = scene.drawItems;
    m_materialConstants.resize(scene.materials.size());
    for (size_t i = 0; i < scene.materials.size(); ++i)
    {
        const GltfMaterial& src = scene.materials[i];
        MaterialConstants& dst = m_materialConstants[i];
        dst.baseColorFactor = src.baseColorFactor;
        dst.emissiveFactor = { src.emissiveFactor.x, src.emissiveFactor.y, src.emissiveFactor.z, 0.0f };
        dst.metallicFactor = src.metallicFactor;
        dst.roughnessFactor = src.roughnessFactor;
        dst.normalScale = src.normalScale;
        dst.alphaCutoff = src.alphaCutoff;
        dst.flags = src.flags;
        dst.padding[0] = 0;
        dst.padding[1] = 0;
        dst.padding[2] = 0;
    }

    CreateSrvHeap(static_cast<UINT>(scene.materials.size()));
    CreateRootSignatures();
    CreatePipelineStates();
    CreateFrameResources();
    CreateTimestampQueries();
    CreateFsr2Context();

    // Create the command list and leave it closed; it is reset every frame.
    ThrowIfFailed(m_device->CreateCommandList(
        0,
        D3D12_COMMAND_LIST_TYPE_DIRECT,
        m_frameResources[0].commandAllocator.Get(),
        nullptr,
        IID_PPV_ARGS(&m_commandList)));
    SetName(m_commandList.Get(), L"Frame Command List");
    ThrowIfFailed(m_commandList->Close());

    CreateGeometryBuffers(scene);
    CreateTexturesAndMaterials(scene);

    // Left-handed camera placed inside the Sponza atrium (model is scaled by 0.008).
    // The Sponza courtyard is long along the X axis; look down its length.
    m_cameraPosition = { -7.0f, 1.6f, 0.0f, 1.0f };
    m_cameraYaw = 0.0f;
    m_cameraPitch = std::atan2(0.7f, 10.0f);
    UpdateCameraMatrices();
    m_previousViewProjection = XMMatrixMultiply(m_viewMatrix, m_projectionMatrix);
    m_hasPreviousFrame = false;
}

void D3D12HelloTexture::CreateSrvHeap(UINT materialCount)
{
    D3D12_DESCRIPTOR_HEAP_DESC srvHeapDesc = {};
    srvHeapDesc.NumDescriptors = MaterialSrvBase + materialCount * 3;
    srvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    srvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    ThrowIfFailed(m_device->CreateDescriptorHeap(&srvHeapDesc, IID_PPV_ARGS(&m_srvHeap)));
    SetName(m_srvHeap.Get(), L"SRV Descriptor Heap");

    m_srvDescriptorSize = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
}

void D3D12HelloTexture::CreateRootSignatures()
{
    // Scene/shadow pass: b0 frame constants, b1 material root constants,
    // t0..t2 material textures, t3 shadow map, s0 linear wrap, s1 linear clamp.
    {
        CD3DX12_ROOT_PARAMETER rootParameters[4];
        rootParameters[0].InitAsConstantBufferView(0);
        rootParameters[1].InitAsConstants(16, 1);

        CD3DX12_DESCRIPTOR_RANGE materialRange;
        materialRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 3, 0);
        rootParameters[2].InitAsDescriptorTable(1, &materialRange, D3D12_SHADER_VISIBILITY_PIXEL);

        CD3DX12_DESCRIPTOR_RANGE shadowRange;
        shadowRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 3);
        rootParameters[3].InitAsDescriptorTable(1, &shadowRange, D3D12_SHADER_VISIBILITY_PIXEL);

        D3D12_STATIC_SAMPLER_DESC samplers[2] = {};
        samplers[0].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        samplers[0].AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        samplers[0].AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        samplers[0].AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        samplers[0].MipLODBias = 0.0f;
        samplers[0].MaxAnisotropy = 1;
        samplers[0].ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
        samplers[0].BorderColor = D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK;
        samplers[0].MinLOD = 0.0f;
        samplers[0].MaxLOD = D3D12_FLOAT32_MAX;
        samplers[0].ShaderRegister = 0;
        samplers[0].RegisterSpace = 0;
        samplers[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        samplers[1] = samplers[0];
        samplers[1].AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        samplers[1].AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        samplers[1].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        samplers[1].ShaderRegister = 1;

        CD3DX12_ROOT_SIGNATURE_DESC rootSignatureDesc;
        rootSignatureDesc.Init(
            _countof(rootParameters),
            rootParameters,
            _countof(samplers),
            samplers,
            D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT);

        ComPtr<ID3DBlob> signature;
        ComPtr<ID3DBlob> error;
        ThrowIfFailed(D3D12SerializeRootSignature(&rootSignatureDesc, D3D_ROOT_SIGNATURE_VERSION_1, &signature, &error));
        ThrowIfFailed(m_device->CreateRootSignature(
            0,
            signature->GetBufferPointer(),
            signature->GetBufferSize(),
            IID_PPV_ARGS(&m_sceneRootSignature)));
        SetName(m_sceneRootSignature.Get(), L"Scene Root Signature");
    }

    // Present pass: SRV descriptor table t0 + linear clamp static sampler s0.
    {
        CD3DX12_DESCRIPTOR_RANGE range;
        range.Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0);

        CD3DX12_ROOT_PARAMETER rootParameters[1];
        rootParameters[0].InitAsDescriptorTable(1, &range, D3D12_SHADER_VISIBILITY_PIXEL);

        D3D12_STATIC_SAMPLER_DESC sampler = {};
        sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.MipLODBias = 0.0f;
        sampler.MaxAnisotropy = 1;
        sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
        sampler.BorderColor = D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK;
        sampler.MinLOD = 0.0f;
        sampler.MaxLOD = D3D12_FLOAT32_MAX;
        sampler.ShaderRegister = 0;
        sampler.RegisterSpace = 0;
        sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        CD3DX12_ROOT_SIGNATURE_DESC rootSignatureDesc;
        rootSignatureDesc.Init(
            _countof(rootParameters),
            rootParameters,
            1,
            &sampler,
            D3D12_ROOT_SIGNATURE_FLAG_NONE);

        ComPtr<ID3DBlob> signature;
        ComPtr<ID3DBlob> error;
        ThrowIfFailed(D3D12SerializeRootSignature(&rootSignatureDesc, D3D_ROOT_SIGNATURE_VERSION_1, &signature, &error));
        ThrowIfFailed(m_device->CreateRootSignature(
            0,
            signature->GetBufferPointer(),
            signature->GetBufferSize(),
            IID_PPV_ARGS(&m_presentRootSignature)));
        SetName(m_presentRootSignature.Get(), L"Present Root Signature");
    }
}

void D3D12HelloTexture::CreatePipelineStates()
{
    auto LoadShader = [this](LPCWSTR fileName, UINT& byteSize) -> byte*
    {
        byte* data = nullptr;
        ThrowIfFailed(ReadDataFromFile(GetAssetFullPath(fileName).c_str(), &data, &byteSize));
        return data;
    };

    // Scene PSO: glTF vertex layout, reverse-Z depth test, HDR float render target.
    {
        UINT vsSize = 0;
        UINT psSize = 0;
        byte* pVertexShaderData = LoadShader(L"shaders_SceneVS.cso", vsSize);
        byte* pPixelShaderData = LoadShader(L"shaders_ScenePS.cso", psSize);

        const D3D12_INPUT_ELEMENT_DESC inputElementDescs[] =
        {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "TANGENT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 40, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 }
        };

        D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc = {};
        psoDesc.InputLayout = { inputElementDescs, _countof(inputElementDescs) };
        psoDesc.pRootSignature = m_sceneRootSignature.Get();
        psoDesc.VS = CD3DX12_SHADER_BYTECODE(pVertexShaderData, vsSize);
        psoDesc.PS = CD3DX12_SHADER_BYTECODE(pPixelShaderData, psSize);
        psoDesc.RasterizerState = CD3DX12_RASTERIZER_DESC(D3D12_DEFAULT);
        psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        psoDesc.BlendState = CD3DX12_BLEND_DESC(D3D12_DEFAULT);
        psoDesc.DepthStencilState.DepthEnable = TRUE;
        psoDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
        psoDesc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_GREATER_EQUAL;
        psoDesc.DepthStencilState.StencilEnable = FALSE;
        psoDesc.SampleMask = UINT_MAX;
        psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        psoDesc.NumRenderTargets = 2;
        psoDesc.RTVFormats[0] = SceneColorFormat;
        psoDesc.RTVFormats[1] = MotionVectorFormat;
        psoDesc.DSVFormat = DepthFormat;
        psoDesc.SampleDesc.Count = 1;

        ThrowIfFailed(m_device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&m_scenePipelineState)));
        SetName(m_scenePipelineState.Get(), L"Scene Pipeline State");

        free(pVertexShaderData);
        free(pPixelShaderData);
    }

    // Shadow PSO: depth-only directional light shadow map with reverse-Z and alpha MASK support.
    {
        UINT vsSize = 0;
        UINT psSize = 0;
        byte* pVertexShaderData = LoadShader(L"shaders_ShadowVS.cso", vsSize);
        byte* pPixelShaderData = LoadShader(L"shaders_ShadowPS.cso", psSize);

        const D3D12_INPUT_ELEMENT_DESC inputElementDescs[] =
        {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "TANGENT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 40, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 }
        };

        D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc = {};
        psoDesc.InputLayout = { inputElementDescs, _countof(inputElementDescs) };
        psoDesc.pRootSignature = m_sceneRootSignature.Get();
        psoDesc.VS = CD3DX12_SHADER_BYTECODE(pVertexShaderData, vsSize);
        psoDesc.PS = CD3DX12_SHADER_BYTECODE(pPixelShaderData, psSize);
        psoDesc.RasterizerState = CD3DX12_RASTERIZER_DESC(D3D12_DEFAULT);
        psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        psoDesc.RasterizerState.DepthClipEnable = TRUE;
        psoDesc.BlendState = CD3DX12_BLEND_DESC(D3D12_DEFAULT);
        psoDesc.DepthStencilState.DepthEnable = TRUE;
        psoDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
        psoDesc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_GREATER_EQUAL;
        psoDesc.DepthStencilState.StencilEnable = FALSE;
        psoDesc.SampleMask = UINT_MAX;
        psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        psoDesc.NumRenderTargets = 0;
        psoDesc.DSVFormat = DepthFormat;
        psoDesc.SampleDesc.Count = 1;

        ThrowIfFailed(m_device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&m_shadowPipelineState)));
        SetName(m_shadowPipelineState.Get(), L"Shadow Pipeline State");

        free(pVertexShaderData);
        free(pPixelShaderData);
    }

    // Present PSO: fullscreen triangle copying linear scene color to the scRGB swap chain.
    {
        UINT vsSize = 0;
        UINT psSize = 0;
        byte* pVertexShaderData = LoadShader(L"shaders_PresentVS.cso", vsSize);
        byte* pPixelShaderData = LoadShader(L"shaders_PresentPS.cso", psSize);

        D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc = {};
        psoDesc.pRootSignature = m_presentRootSignature.Get();
        psoDesc.VS = CD3DX12_SHADER_BYTECODE(pVertexShaderData, vsSize);
        psoDesc.PS = CD3DX12_SHADER_BYTECODE(pPixelShaderData, psSize);
        psoDesc.RasterizerState = CD3DX12_RASTERIZER_DESC(D3D12_DEFAULT);
        psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        psoDesc.BlendState = CD3DX12_BLEND_DESC(D3D12_DEFAULT);
        psoDesc.DepthStencilState.DepthEnable = FALSE;
        psoDesc.DepthStencilState.StencilEnable = FALSE;
        psoDesc.SampleMask = UINT_MAX;
        psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        psoDesc.NumRenderTargets = 1;
        psoDesc.RTVFormats[0] = SceneColorFormat;
        psoDesc.SampleDesc.Count = 1;

        ThrowIfFailed(m_device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&m_presentPipelineState)));
        SetName(m_presentPipelineState.Get(), L"Present Pipeline State");

        free(pVertexShaderData);
        free(pPixelShaderData);
    }
}

void D3D12HelloTexture::CreateFrameResources()
{
    // Directional light shadow map: reverse-Z depth rendered at 2048x2048.
    // R32_TYPELESS allows a D32_FLOAT DSV and an R32_FLOAT SRV on the same resource.
    {
        D3D12_CLEAR_VALUE shadowClearValue = {};
        shadowClearValue.Format = DepthFormat;
        shadowClearValue.DepthStencil.Depth = 0.0f;
        shadowClearValue.DepthStencil.Stencil = 0;

        const D3D12_RESOURCE_DESC shadowDesc = CD3DX12_RESOURCE_DESC::Tex2D(
            DXGI_FORMAT_R32_TYPELESS,
            ShadowMapSize,
            ShadowMapSize,
            1,
            1,
            1,
            0,
            D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
        ThrowIfFailed(m_device->CreateCommittedResource(
            &CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT),
            D3D12_HEAP_FLAG_NONE,
            &shadowDesc,
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
            &shadowClearValue,
            IID_PPV_ARGS(&m_shadowMap)));
        SetName(m_shadowMap.Get(), L"Shadow Map");

        D3D12_DEPTH_STENCIL_VIEW_DESC dsvDesc = {};
        dsvDesc.Format = DepthFormat;
        dsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        m_device->CreateDepthStencilView(m_shadowMap.Get(), &dsvDesc, GetDsvHandle(ShadowDsvIndex));

        D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
        srvDesc.Format = DXGI_FORMAT_R32_FLOAT;
        srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Texture2D.MipLevels = 1;
        m_device->CreateShaderResourceView(m_shadowMap.Get(), &srvDesc, GetSrvCpuHandle(ShadowMapSrvBase));
    }

    for (UINT i = 0; i < FrameCount; ++i)
    {
        FrameResource& frame = m_frameResources[i];

        ThrowIfFailed(m_device->CreateCommandAllocator(
            D3D12_COMMAND_LIST_TYPE_DIRECT,
            IID_PPV_ARGS(&frame.commandAllocator)));
        SetNameIndexed(frame.commandAllocator.Get(), L"Frame Command Allocator", i);

        // Swap chain back buffer.
        ThrowIfFailed(m_swapChain->GetBuffer(i, IID_PPV_ARGS(&m_backBuffers[i])));
        SetNameIndexed(m_backBuffers[i].Get(), L"Back Buffer", i);
        m_device->CreateRenderTargetView(m_backBuffers[i].Get(), nullptr, GetRtvHandle(BackBufferRtvBase + i));

        // Scene HDR color buffer at internal render resolution (Rec.709 scene-linear, 80 nits = 1.0).
        // Created in NON_PIXEL_SHADER_RESOURCE, the state FSR2 leaves it in after each dispatch.
        const D3D12_RESOURCE_DESC sceneColorDesc = CD3DX12_RESOURCE_DESC::Tex2D(
            SceneColorFormat,
            m_renderWidth,
            m_renderHeight,
            1,
            1,
            1,
            0,
            D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
        ThrowIfFailed(m_device->CreateCommittedResource(
            &CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT),
            D3D12_HEAP_FLAG_NONE,
            &sceneColorDesc,
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
            nullptr,
            IID_PPV_ARGS(&frame.sceneColor)));
        SetNameIndexed(frame.sceneColor.Get(), L"Scene Color HDR", i);

        m_device->CreateRenderTargetView(frame.sceneColor.Get(), nullptr, GetRtvHandle(SceneColorRtvBase + i));

        D3D12_SHADER_RESOURCE_VIEW_DESC sceneSrvDesc = {};
        sceneSrvDesc.Format = SceneColorFormat;
        sceneSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        sceneSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        sceneSrvDesc.Texture2D.MipLevels = 1;
        m_device->CreateShaderResourceView(frame.sceneColor.Get(), &sceneSrvDesc, GetSrvCpuHandle(SceneColorSrvBase + i));

        // Reverse-Z depth buffer at internal render resolution: clear to 0.0, near = 1.0, far = 0.0.
        D3D12_CLEAR_VALUE depthClearValue = {};
        depthClearValue.Format = DepthFormat;
        depthClearValue.DepthStencil.Depth = 0.0f;
        depthClearValue.DepthStencil.Stencil = 0;

        const D3D12_RESOURCE_DESC depthDesc = CD3DX12_RESOURCE_DESC::Tex2D(
            DepthFormat,
            m_renderWidth,
            m_renderHeight,
            1,
            1,
            1,
            0,
            D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
        ThrowIfFailed(m_device->CreateCommittedResource(
            &CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT),
            D3D12_HEAP_FLAG_NONE,
            &depthDesc,
            D3D12_RESOURCE_STATE_DEPTH_WRITE,
            &depthClearValue,
            IID_PPV_ARGS(&frame.depthBuffer)));
        SetNameIndexed(frame.depthBuffer.Get(), L"Reverse-Z Depth Buffer", i);
        m_device->CreateDepthStencilView(frame.depthBuffer.Get(), nullptr, GetDsvHandle(i));

        // Motion vector buffer at internal render resolution (UV-space delta, R16G16_FLOAT).
        const D3D12_RESOURCE_DESC motionVectorDesc = CD3DX12_RESOURCE_DESC::Tex2D(
            MotionVectorFormat,
            m_renderWidth,
            m_renderHeight,
            1,
            1,
            1,
            0,
            D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
        ThrowIfFailed(m_device->CreateCommittedResource(
            &CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT),
            D3D12_HEAP_FLAG_NONE,
            &motionVectorDesc,
            D3D12_RESOURCE_STATE_RENDER_TARGET,
            nullptr,
            IID_PPV_ARGS(&frame.motionVector)));
        SetNameIndexed(frame.motionVector.Get(), L"Motion Vector Buffer", i);
        m_device->CreateRenderTargetView(frame.motionVector.Get(), nullptr, GetRtvHandle(MotionVectorRtvBase + i));

        // FSR2 upscaled HDR output at presentation resolution. FSR2 writes to it as a UAV.
        const D3D12_RESOURCE_DESC upscaledColorDesc = CD3DX12_RESOURCE_DESC::Tex2D(
            SceneColorFormat,
            m_width,
            m_height,
            1,
            1,
            1,
            0,
            D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
        ThrowIfFailed(m_device->CreateCommittedResource(
            &CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT),
            D3D12_HEAP_FLAG_NONE,
            &upscaledColorDesc,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
            nullptr,
            IID_PPV_ARGS(&frame.upscaledColor)));
        SetNameIndexed(frame.upscaledColor.Get(), L"FSR2 Upscaled Color HDR", i);

        D3D12_SHADER_RESOURCE_VIEW_DESC upscaledSrvDesc = {};
        upscaledSrvDesc.Format = SceneColorFormat;
        upscaledSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        upscaledSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        upscaledSrvDesc.Texture2D.MipLevels = 1;
        m_device->CreateShaderResourceView(frame.upscaledColor.Get(), &upscaledSrvDesc, GetSrvCpuHandle(UpscaledColorSrvBase + i));

        // Per-frame constant buffer (upload heap, CPU-writable).
        const UINT constantBufferSize = CalculateConstantBufferByteSize(sizeof(FrameConstants));
        const D3D12_RESOURCE_DESC constantBufferDesc = CD3DX12_RESOURCE_DESC::Buffer(constantBufferSize);
        ThrowIfFailed(m_device->CreateCommittedResource(
            &CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD),
            D3D12_HEAP_FLAG_NONE,
            &constantBufferDesc,
            D3D12_RESOURCE_STATE_GENERIC_READ,
            nullptr,
            IID_PPV_ARGS(&frame.constantBuffer)));
        SetNameIndexed(frame.constantBuffer.Get(), L"Frame Constant Buffer", i);
    }
}

void D3D12HelloTexture::CreateTimestampQueries()
{
    D3D12_QUERY_HEAP_DESC queryHeapDesc = {};
    queryHeapDesc.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
    queryHeapDesc.Count = FrameCount * TimestampCount;
    queryHeapDesc.NodeMask = 0;
    ThrowIfFailed(m_device->CreateQueryHeap(&queryHeapDesc, IID_PPV_ARGS(&m_timestampQueryHeap)));
    SetName(m_timestampQueryHeap.Get(), L"GPU Timestamp Query Heap");

    for (UINT i = 0; i < FrameCount; ++i)
    {
        FrameResource& frame = m_frameResources[i];
        const D3D12_RESOURCE_DESC readbackDesc =
            CD3DX12_RESOURCE_DESC::Buffer(TimestampCount * sizeof(UINT64));
        ThrowIfFailed(m_device->CreateCommittedResource(
            &CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_READBACK),
            D3D12_HEAP_FLAG_NONE,
            &readbackDesc,
            D3D12_RESOURCE_STATE_COPY_DEST,
            nullptr,
            IID_PPV_ARGS(&frame.timestampReadback)));
        SetNameIndexed(frame.timestampReadback.Get(), L"GPU Timestamp Readback", i);
    }
}

void D3D12HelloTexture::ReadTimestamps(UINT frameIndex)
{
    FrameResource& frame = m_frameResources[frameIndex];
    if (!frame.hasTimestamps || m_timestampFrequency == 0)
    {
        return;
    }

    UINT64* timestamps = nullptr;
    const CD3DX12_RANGE readRange(0, TimestampCount * sizeof(UINT64));
    if (FAILED(frame.timestampReadback->Map(0, &readRange, reinterpret_cast<void**>(&timestamps))))
    {
        return;
    }

    const double toMs = 1000.0 / static_cast<double>(m_timestampFrequency);
    const UINT64 frameBegin = timestamps[TimestampFrameBegin];
    const UINT64 shadowEnd = timestamps[TimestampShadowEnd];
    const UINT64 sceneEnd = timestamps[TimestampSceneEnd];
    const UINT64 fsr2End = timestamps[TimestampFsr2End];
    const UINT64 presentEnd = timestamps[TimestampPresentEnd];

    m_gpuTiming.shadowMs = static_cast<double>(shadowEnd - frameBegin) * toMs;
    m_gpuTiming.sceneMs = static_cast<double>(sceneEnd - shadowEnd) * toMs;
    m_gpuTiming.fsr2Ms = static_cast<double>(fsr2End - sceneEnd) * toMs;
    m_gpuTiming.presentMs = static_cast<double>(presentEnd - fsr2End) * toMs;
    m_gpuTiming.frameMs = static_cast<double>(presentEnd - frameBegin) * toMs;
    m_gpuTiming.valid = true;

    const CD3DX12_RANGE writeRange(0, 0);
    frame.timestampReadback->Unmap(0, &writeRange);
}

void D3D12HelloTexture::CreateFsr2Context()
{
    const size_t scratchBufferSize = ffxFsr2GetScratchMemorySizeDX12();
    m_fsr2ScratchBuffer = malloc(scratchBufferSize);
    if (m_fsr2ScratchBuffer == nullptr)
    {
        throw std::runtime_error("Failed to allocate FSR2 scratch memory.");
    }

    FfxFsr2ContextDescription contextDesc = {};
    FfxErrorCode errorCode = ffxFsr2GetInterfaceDX12(
        &contextDesc.callbacks,
        m_device.Get(),
        m_fsr2ScratchBuffer,
        scratchBufferSize);
    if (errorCode != FFX_OK)
    {
        free(m_fsr2ScratchBuffer);
        m_fsr2ScratchBuffer = nullptr;
        throw std::runtime_error("ffxFsr2GetInterfaceDX12 failed.");
    }

    contextDesc.device = ffxGetDeviceDX12(m_device.Get());
    contextDesc.maxRenderSize.width = m_renderWidth;
    contextDesc.maxRenderSize.height = m_renderHeight;
    contextDesc.displaySize.width = m_width;
    contextDesc.displaySize.height = m_height;
    contextDesc.flags = FFX_FSR2_ENABLE_HIGH_DYNAMIC_RANGE
        | FFX_FSR2_ENABLE_DEPTH_INVERTED
        | FFX_FSR2_ENABLE_AUTO_EXPOSURE;
#if defined(_DEBUG)
    contextDesc.flags |= FFX_FSR2_ENABLE_DEBUG_CHECKING;
#endif
    contextDesc.fpMessage = &Fsr2MessageCallback;

    errorCode = ffxFsr2ContextCreate(&m_fsr2Context, &contextDesc);
    if (errorCode != FFX_OK)
    {
        free(m_fsr2ScratchBuffer);
        m_fsr2ScratchBuffer = nullptr;
        throw std::runtime_error("ffxFsr2ContextCreate failed.");
    }

    m_fsr2ContextCreated = true;
}

void D3D12HelloTexture::CreateGeometryBuffers(const GltfScene& scene)
{
    // Vertex buffer.
    {
        const UINT vertexBufferSize = static_cast<UINT>(scene.vertices.size() * sizeof(GltfVertex));
        const D3D12_RESOURCE_DESC vertexBufferDesc = CD3DX12_RESOURCE_DESC::Buffer(vertexBufferSize);
        ThrowIfFailed(m_device->CreateCommittedResource(
            &CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD),
            D3D12_HEAP_FLAG_NONE,
            &vertexBufferDesc,
            D3D12_RESOURCE_STATE_GENERIC_READ,
            nullptr,
            IID_PPV_ARGS(&m_vertexBuffer)));
        SetName(m_vertexBuffer.Get(), L"Scene Vertex Buffer");

        UINT8* pMapped = nullptr;
        const CD3DX12_RANGE readRange(0, 0);
        ThrowIfFailed(m_vertexBuffer->Map(0, &readRange, reinterpret_cast<void**>(&pMapped)));
        memcpy(pMapped, scene.vertices.data(), vertexBufferSize);
        m_vertexBuffer->Unmap(0, nullptr);

        m_vertexBufferView.BufferLocation = m_vertexBuffer->GetGPUVirtualAddress();
        m_vertexBufferView.StrideInBytes = sizeof(GltfVertex);
        m_vertexBufferView.SizeInBytes = vertexBufferSize;
    }

    // Index buffer.
    {
        const UINT indexBufferSize = static_cast<UINT>(scene.indices.size() * sizeof(uint32_t));
        const D3D12_RESOURCE_DESC indexBufferDesc = CD3DX12_RESOURCE_DESC::Buffer(indexBufferSize);
        ThrowIfFailed(m_device->CreateCommittedResource(
            &CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD),
            D3D12_HEAP_FLAG_NONE,
            &indexBufferDesc,
            D3D12_RESOURCE_STATE_GENERIC_READ,
            nullptr,
            IID_PPV_ARGS(&m_indexBuffer)));
        SetName(m_indexBuffer.Get(), L"Scene Index Buffer");

        UINT8* pMapped = nullptr;
        const CD3DX12_RANGE readRange(0, 0);
        ThrowIfFailed(m_indexBuffer->Map(0, &readRange, reinterpret_cast<void**>(&pMapped)));
        memcpy(pMapped, scene.indices.data(), indexBufferSize);
        m_indexBuffer->Unmap(0, nullptr);

        m_indexBufferView.BufferLocation = m_indexBuffer->GetGPUVirtualAddress();
        m_indexBufferView.Format = DXGI_FORMAT_R32_UINT;
        m_indexBufferView.SizeInBytes = indexBufferSize;
    }

    // Scene bounds drive the directional light shadow orthographic frustum.
    if (!scene.vertices.empty())
    {
        XMVECTOR boundsMin = XMVectorSet(FLT_MAX, FLT_MAX, FLT_MAX, 0.0f);
        XMVECTOR boundsMax = XMVectorSet(-FLT_MAX, -FLT_MAX, -FLT_MAX, 0.0f);
        for (const GltfVertex& vertex : scene.vertices)
        {
            const XMVECTOR p = XMVectorSet(vertex.position.x, vertex.position.y, vertex.position.z, 0.0f);
            boundsMin = XMVectorMin(boundsMin, p);
            boundsMax = XMVectorMax(boundsMax, p);
        }
        m_sceneCenter = XMVectorScale(XMVectorAdd(boundsMin, boundsMax), 0.5f);
        const XMVECTOR extent = XMVectorSubtract(boundsMax, boundsMin);
        m_sceneRadius = (std::max)(0.5f * XMVectorGetX(XMVector3Length(extent)), 1.0f);
    }
    ComputeLightViewProjection();
}

void D3D12HelloTexture::ComputeLightViewProjection()
{
    const XMVECTOR lightDirection = XMVector3Normalize(XMLoadFloat4(&m_lightDirection));
    const float radius = m_sceneRadius;
    const float distance = radius * 2.0f;

    const XMVECTOR eye = XMVectorAdd(m_sceneCenter, XMVectorScale(lightDirection, distance));
    const XMVECTOR up = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
    const XMMATRIX lightView = XMMatrixLookAtLH(eye, m_sceneCenter, up);

    const float nearZ = (std::max)(distance - radius * 1.2f, 0.1f);
    const float farZ = distance + radius * 1.2f;
    const float extent = radius * 1.1f;

    // Reverse-Z orthographic projection matching the scene depth convention:
    // near maps to 1.0, far maps to 0.0.
    XMFLOAT4X4 ortho = {};
    ortho.m[0][0] = 1.0f / extent;
    ortho.m[1][1] = 1.0f / extent;
    ortho.m[2][2] = -1.0f / (farZ - nearZ);
    ortho.m[3][2] = farZ / (farZ - nearZ);
    ortho.m[3][3] = 1.0f;

    m_lightViewProjection = XMMatrixMultiply(lightView, XMLoadFloat4x4(&ortho));
}

void D3D12HelloTexture::CreateTexturesAndMaterials(const GltfScene& scene)
{
    ThrowIfFailed(m_commandList->Reset(m_frameResources[0].commandAllocator.Get(), nullptr));

    std::vector<ComPtr<ID3D12Resource>> uploadBuffers;
    m_textures.resize(scene.textures.size());

    const HRESULT comResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(comResult))
    {
        ThrowIfFailed(comResult);
    }

    {
        ComPtr<IWICImagingFactory> wicFactory;
        ThrowIfFailed(CoCreateInstance(
            CLSID_WICImagingFactory,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(&wicFactory)));

        for (size_t i = 0; i < scene.textures.size(); ++i)
        {
            UINT width = 0;
            UINT height = 0;
            std::vector<UINT8> pixels;
            if (!DecodeImageWic(wicFactory.Get(), scene.textures[i].imagePath, width, height, pixels))
            {
                throw std::runtime_error("Failed to decode a glTF texture image with WIC.");
            }

            const DXGI_FORMAT format = scene.textures[i].srgb
                ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB
                : DXGI_FORMAT_R8G8B8A8_UNORM;
            UploadTexture(m_device.Get(), m_commandList.Get(), pixels, width, height, format, uploadBuffers, m_textures[i]);
        }

        // Fallback textures.
        const std::vector<UINT8> white = { 255, 255, 255, 255 };
        const std::vector<UINT8> flatNormal = { 128, 128, 255, 255 };
        UploadTexture(m_device.Get(), m_commandList.Get(), white, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, uploadBuffers, m_whiteSrgbTexture);
        UploadTexture(m_device.Get(), m_commandList.Get(), white, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, uploadBuffers, m_whiteLinearTexture);
        UploadTexture(m_device.Get(), m_commandList.Get(), flatNormal, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, uploadBuffers, m_flatNormalTexture);
    }

    CoUninitialize();

    ThrowIfFailed(m_commandList->Close());
    ID3D12CommandList* ppCommandLists[] = { m_commandList.Get() };
    m_commandQueue->ExecuteCommandLists(_countof(ppCommandLists), ppCommandLists);
    WaitForGPU();
    uploadBuffers.clear();

    // Material SRV tables: 3 consecutive SRVs per material (baseColor, normal, metallicRoughness).
    for (UINT i = 0; i < static_cast<UINT>(scene.materials.size()); ++i)
    {
        const GltfMaterial& material = scene.materials[i];

        ID3D12Resource* baseColorResource = m_whiteSrgbTexture.Get();
        if (material.baseColorTexture >= 0 && static_cast<size_t>(material.baseColorTexture) < m_textures.size())
        {
            baseColorResource = m_textures[material.baseColorTexture].Get();
        }
        CreateMaterialSrv(i, 0, baseColorResource);

        ID3D12Resource* normalResource = m_flatNormalTexture.Get();
        if (material.normalTexture >= 0 && static_cast<size_t>(material.normalTexture) < m_textures.size())
        {
            normalResource = m_textures[material.normalTexture].Get();
        }
        CreateMaterialSrv(i, 1, normalResource);

        ID3D12Resource* metallicRoughnessResource = m_whiteLinearTexture.Get();
        if (material.metallicRoughnessTexture >= 0 && static_cast<size_t>(material.metallicRoughnessTexture) < m_textures.size())
        {
            metallicRoughnessResource = m_textures[material.metallicRoughnessTexture].Get();
        }
        CreateMaterialSrv(i, 2, metallicRoughnessResource);
    }
}

void D3D12HelloTexture::CreateMaterialSrv(UINT materialIndex, UINT slot, ID3D12Resource* resource)
{
    const D3D12_RESOURCE_DESC resourceDesc = resource->GetDesc();

    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Format = resourceDesc.Format;
    srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = resourceDesc.MipLevels;

    const UINT srvIndex = MaterialSrvBase + materialIndex * 3 + slot;
    m_device->CreateShaderResourceView(resource, &srvDesc, GetSrvCpuHandle(srvIndex));
}

void D3D12HelloTexture::UpdateFrameConstants(UINT frameIndex)
{
    const Halton::JitterPixels jitter = Halton::GetHalton32JitterPixels(m_frameCounter++);

    FrameConstants constants = {};
    const XMMATRIX currentViewProjection = XMMatrixMultiply(m_viewMatrix, m_projectionMatrix);
    const XMMATRIX previousViewProjection = m_hasPreviousFrame ? m_previousViewProjection : currentViewProjection;
    XMStoreFloat4x4(&constants.viewProjection, currentViewProjection);
    XMStoreFloat4x4(&constants.previousViewProjection, previousViewProjection);
    XMStoreFloat4x4(&constants.lightViewProjection, m_lightViewProjection);
    constants.cameraPosition = m_cameraPosition;

    const XMVECTOR lightDirection = XMVector3Normalize(XMLoadFloat4(&m_lightDirection));
    XMStoreFloat4(&constants.lightDirection, lightDirection);
    constants.lightColor = { 4.0f, 3.8f, 3.4f, 1.0f };
    constants.ambientColor = { 0.25f, 0.26f, 0.30f, 1.0f };

    // Pixel-space jitter -> NDC offset at the internal render resolution.
    m_currentJitterX = jitter.x;
    m_currentJitterY = jitter.y;
    constants.jitterNdc.x = (2.0f * jitter.x) / static_cast<float>(m_renderWidth);
    constants.jitterNdc.y = (-2.0f * jitter.y) / static_cast<float>(m_renderHeight);

    FrameResource& frame = m_frameResources[frameIndex];
    UINT8* pMapped = nullptr;
    const CD3DX12_RANGE readRange(0, 0);
    ThrowIfFailed(frame.constantBuffer->Map(0, &readRange, reinterpret_cast<void**>(&pMapped)));
    memcpy(pMapped, &constants, sizeof(constants));
    frame.constantBuffer->Unmap(0, nullptr);

    m_previousViewProjection = currentViewProjection;
    m_hasPreviousFrame = true;
}

void D3D12HelloTexture::UpdateCamera(float deltaTime)
{
    if (deltaTime <= 0.0f)
    {
        return;
    }

    auto keyDown = [](int virtualKey) -> bool
    {
        return (GetAsyncKeyState(virtualKey) & 0x8000) != 0;
    };

    const float yawInput = (keyDown(VK_LEFT) ? 1.0f : 0.0f) - (keyDown(VK_RIGHT) ? 1.0f : 0.0f);
    const float pitchInput = (keyDown(VK_UP) ? 1.0f : 0.0f) - (keyDown(VK_DOWN) ? 1.0f : 0.0f);
    m_cameraYaw += yawInput * 1.4f * deltaTime;
    m_cameraPitch = std::clamp(m_cameraPitch + pitchInput * 1.0f * deltaTime, -1.3f, 1.3f);

    const float forwardInput = (keyDown('W') ? 1.0f : 0.0f) - (keyDown('S') ? 1.0f : 0.0f);
    const float rightInput = (keyDown('D') ? 1.0f : 0.0f) - (keyDown('A') ? 1.0f : 0.0f);
    const float upInput = (keyDown('E') ? 1.0f : 0.0f) - (keyDown('Q') ? 1.0f : 0.0f);

    if (forwardInput != 0.0f || rightInput != 0.0f || upInput != 0.0f)
    {
        const float speed = (keyDown(VK_SHIFT) ? 6.0f : 3.0f) * deltaTime;
        const float cosYaw = std::cos(m_cameraYaw);
        const float sinYaw = std::sin(m_cameraYaw);

        // Left-handed view with +Y up: forward XZ = (cosYaw, sinYaw), right XZ = (sinYaw, -cosYaw).
        m_cameraPosition.x += (cosYaw * forwardInput + sinYaw * rightInput) * speed;
        m_cameraPosition.z += (sinYaw * forwardInput - cosYaw * rightInput) * speed;
        m_cameraPosition.y = std::clamp(m_cameraPosition.y + upInput * speed, 0.2f, 8.0f);
    }
}

void D3D12HelloTexture::UpdateCameraMatrices()
{
    const float cosPitch = std::cos(m_cameraPitch);
    const XMVECTOR forward = XMVectorSet(
        cosPitch * std::cos(m_cameraYaw),
        std::sin(m_cameraPitch),
        cosPitch * std::sin(m_cameraYaw),
        0.0f);
    const XMVECTOR eye = XMLoadFloat4(&m_cameraPosition);
    const XMVECTOR up = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
    m_viewMatrix = XMMatrixLookToLH(eye, forward, up);

    // Reverse-Z perspective projection: near maps to 1.0 and far maps to 0.0.
    const float aspect = static_cast<float>(m_renderWidth) / static_cast<float>(m_renderHeight);
    const float yScale = 1.0f / std::tan(CameraFovYRadians * 0.5f);
    const float xScale = yScale / aspect;

    XMFLOAT4X4 projection = {};
    projection.m[0][0] = xScale;
    projection.m[1][1] = yScale;
    projection.m[2][2] = -NearZ / (FarZ - NearZ);
    projection.m[2][3] = 1.0f;
    projection.m[3][2] = (NearZ * FarZ) / (FarZ - NearZ);
    m_projectionMatrix = XMLoadFloat4x4(&projection);
}

void D3D12HelloTexture::OnUpdate()
{
    LARGE_INTEGER now = {};
    QueryPerformanceCounter(&now);
    const double elapsed = static_cast<double>(now.QuadPart - m_lastFrameCounter.QuadPart)
        / static_cast<double>(m_perfFrequency.QuadPart);
    m_lastFrameCounter = now;
    m_deltaTimeSeconds = static_cast<float>(std::clamp(elapsed, 0.0, 0.1));

    UpdateCamera(m_deltaTimeSeconds);
    UpdateCameraMatrices();
}

void D3D12HelloTexture::OnRender()
{
    const UINT frameIndex = m_swapChain->GetCurrentBackBufferIndex();

    PopulateCommandList(frameIndex);

    ID3D12CommandList* ppCommandLists[] = { m_commandList.Get() };
    m_commandQueue->ExecuteCommandLists(_countof(ppCommandLists), ppCommandLists);

    ThrowIfFailed(m_swapChain->Present(1, 0));

    // Report smoothed frame rate and FSR2 resolutions in the window title.
    m_fpsElapsedSeconds += m_deltaTimeSeconds;
    ++m_fpsFrameCount;
    if (m_fpsElapsedSeconds >= 0.5)
    {
        const double fps = static_cast<double>(m_fpsFrameCount) / m_fpsElapsedSeconds;
        wchar_t title[384] = {};
        if (m_gpuTiming.valid)
        {
            swprintf_s(
                title,
                L"D3D12 Hello Texture Mod | %.1f FPS | GPU %.2f ms [Sh %.2f Sc %.2f FSR %.2f Pr %.2f] | %ux%u -> %ux%u FSR2",
                fps,
                m_gpuTiming.frameMs,
                m_gpuTiming.shadowMs,
                m_gpuTiming.sceneMs,
                m_gpuTiming.fsr2Ms,
                m_gpuTiming.presentMs,
                m_renderWidth,
                m_renderHeight,
                m_width,
                m_height);
        }
        else
        {
            swprintf_s(
                title,
                L"D3D12 Hello Texture Mod | %.1f FPS | %ux%u -> %ux%u FSR2",
                fps,
                m_renderWidth,
                m_renderHeight,
                m_width,
                m_height);
        }
        SetWindowTextW(Win32Application::GetHwnd(), title);
        m_fpsElapsedSeconds = 0.0;
        m_fpsFrameCount = 0;
    }

    FrameResource& frame = m_frameResources[frameIndex];
    const UINT64 fenceValue = m_nextFenceValue++;
    ThrowIfFailed(m_commandQueue->Signal(m_fence.Get(), fenceValue));
    frame.fenceValue = fenceValue;
}

void D3D12HelloTexture::OnDestroy()
{
    WaitForGPU();

    if (m_fsr2ContextCreated)
    {
        ffxFsr2ContextDestroy(&m_fsr2Context);
        m_fsr2ContextCreated = false;
    }
    if (m_fsr2ScratchBuffer != nullptr)
    {
        free(m_fsr2ScratchBuffer);
        m_fsr2ScratchBuffer = nullptr;
    }

    if (m_fenceEvent != nullptr)
    {
        CloseHandle(m_fenceEvent);
        m_fenceEvent = nullptr;
    }
}

void D3D12HelloTexture::PopulateCommandList(UINT frameIndex)
{
    WaitForFrame(frameIndex);
    ReadTimestamps(frameIndex);
    UpdateFrameConstants(frameIndex);

    FrameResource& frame = m_frameResources[frameIndex];

    ThrowIfFailed(frame.commandAllocator->Reset());
    ThrowIfFailed(m_commandList->Reset(frame.commandAllocator.Get(), nullptr));

    const UINT queryBase = frameIndex * TimestampCount;
    m_commandList->EndQuery(m_timestampQueryHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, queryBase + TimestampFrameBegin);

    // ---- Shadow Pass (directional light depth-only, 2048x2048) ----
    // Sponza and the directional light are static, so the shadow map is rendered once and cached.
    if (m_shadowMapDirty)
    {
        PerfBeginEvent(m_commandList.Get(), "Shadow Pass");
        {
            const CD3DX12_RESOURCE_BARRIER shadowToDepthWrite = CD3DX12_RESOURCE_BARRIER::Transition(
                m_shadowMap.Get(),
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                D3D12_RESOURCE_STATE_DEPTH_WRITE);
            m_commandList->ResourceBarrier(1, &shadowToDepthWrite);

            const CD3DX12_CPU_DESCRIPTOR_HANDLE shadowDsv = GetDsvHandle(ShadowDsvIndex);
            m_commandList->ClearDepthStencilView(shadowDsv, D3D12_CLEAR_FLAG_DEPTH, 0.0f, 0, 0, nullptr);

            m_commandList->OMSetRenderTargets(0, nullptr, FALSE, &shadowDsv);
            m_commandList->SetGraphicsRootSignature(m_sceneRootSignature.Get());
            m_commandList->SetPipelineState(m_shadowPipelineState.Get());
            m_commandList->SetGraphicsRootConstantBufferView(0, frame.constantBuffer->GetGPUVirtualAddress());
            m_commandList->RSSetViewports(1, &m_shadowViewport);
            m_commandList->RSSetScissorRects(1, &m_shadowScissorRect);
            m_commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            m_commandList->IASetVertexBuffers(0, 1, &m_vertexBufferView);
            m_commandList->IASetIndexBuffer(&m_indexBufferView);

            ID3D12DescriptorHeap* ppHeaps[] = { m_srvHeap.Get() };
            m_commandList->SetDescriptorHeaps(_countof(ppHeaps), ppHeaps);

            for (const GltfDrawItem& drawItem : m_drawItems)
            {
                const MaterialConstants& material = m_materialConstants[drawItem.materialIndex];
                m_commandList->SetGraphicsRoot32BitConstants(1, 16, &material, 0);
                m_commandList->SetGraphicsRootDescriptorTable(
                    2,
                    GetSrvGpuHandle(MaterialSrvBase + drawItem.materialIndex * 3));
                m_commandList->DrawIndexedInstanced(drawItem.indexCount, 1, drawItem.firstIndex, 0, 0);
            }

            const CD3DX12_RESOURCE_BARRIER shadowToShaderResource = CD3DX12_RESOURCE_BARRIER::Transition(
                m_shadowMap.Get(),
                D3D12_RESOURCE_STATE_DEPTH_WRITE,
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            m_commandList->ResourceBarrier(1, &shadowToShaderResource);
        }
        m_shadowMapDirty = false;
        PerfEndEvent(m_commandList.Get());
    }
    m_commandList->EndQuery(m_timestampQueryHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, queryBase + TimestampShadowEnd);

    // ---- Scene Pass (internal render resolution) ----
    PerfBeginEvent(m_commandList.Get(), "Scene Pass");
    {
        // sceneColor is left in NON_PIXEL_SHADER_RESOURCE by FSR2 (and starts in that state).
        const CD3DX12_RESOURCE_BARRIER toRenderTarget = CD3DX12_RESOURCE_BARRIER::Transition(
            frame.sceneColor.Get(),
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_RENDER_TARGET);
        m_commandList->ResourceBarrier(1, &toRenderTarget);

        if (!frame.firstFrameUse)
        {
            const CD3DX12_RESOURCE_BARRIER depthToDepthWrite = CD3DX12_RESOURCE_BARRIER::Transition(
                frame.depthBuffer.Get(),
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                D3D12_RESOURCE_STATE_DEPTH_WRITE);
            const CD3DX12_RESOURCE_BARRIER motionToRenderTarget = CD3DX12_RESOURCE_BARRIER::Transition(
                frame.motionVector.Get(),
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                D3D12_RESOURCE_STATE_RENDER_TARGET);
            D3D12_RESOURCE_BARRIER barriers[] = { depthToDepthWrite, motionToRenderTarget };
            m_commandList->ResourceBarrier(_countof(barriers), barriers);
        }

        const CD3DX12_CPU_DESCRIPTOR_HANDLE sceneRtv = GetRtvHandle(SceneColorRtvBase + frameIndex);
        const CD3DX12_CPU_DESCRIPTOR_HANDLE depthDsv = GetDsvHandle(frameIndex);
        const CD3DX12_CPU_DESCRIPTOR_HANDLE motionRtv = GetRtvHandle(MotionVectorRtvBase + frameIndex);

        // Clear color is scene-linear luminance (80 nits = 1.0).
        const float sceneClearColor[4] = { 0.01f, 0.01f, 0.02f, 1.0f };
        m_commandList->ClearRenderTargetView(sceneRtv, sceneClearColor, 0, nullptr);

        // Reverse-Z: clear to far plane 0.0.
        m_commandList->ClearDepthStencilView(depthDsv, D3D12_CLEAR_FLAG_DEPTH, 0.0f, 0, 0, nullptr);

        // Background pixels keep zero motion vectors.
        const float motionClearColor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        m_commandList->ClearRenderTargetView(motionRtv, motionClearColor, 0, nullptr);

        D3D12_CPU_DESCRIPTOR_HANDLE renderTargets[] = { sceneRtv, motionRtv };
        m_commandList->OMSetRenderTargets(_countof(renderTargets), renderTargets, FALSE, &depthDsv);
        m_commandList->SetGraphicsRootSignature(m_sceneRootSignature.Get());
        m_commandList->SetPipelineState(m_scenePipelineState.Get());
        m_commandList->SetGraphicsRootConstantBufferView(0, frame.constantBuffer->GetGPUVirtualAddress());
        m_commandList->RSSetViewports(1, &m_renderViewport);
        m_commandList->RSSetScissorRects(1, &m_renderScissorRect);
        m_commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        m_commandList->IASetVertexBuffers(0, 1, &m_vertexBufferView);
        m_commandList->IASetIndexBuffer(&m_indexBufferView);

        ID3D12DescriptorHeap* ppHeaps[] = { m_srvHeap.Get() };
        m_commandList->SetDescriptorHeaps(_countof(ppHeaps), ppHeaps);
        m_commandList->SetGraphicsRootDescriptorTable(3, GetSrvGpuHandle(ShadowMapSrvBase));

        for (const GltfDrawItem& drawItem : m_drawItems)
        {
            const MaterialConstants& material = m_materialConstants[drawItem.materialIndex];
            m_commandList->SetGraphicsRoot32BitConstants(1, 16, &material, 0);
            m_commandList->SetGraphicsRootDescriptorTable(
                2,
                GetSrvGpuHandle(MaterialSrvBase + drawItem.materialIndex * 3));
            m_commandList->DrawIndexedInstanced(drawItem.indexCount, 1, drawItem.firstIndex, 0, 0);
        }

        // Hand scene color, Reverse-Z depth and motion vectors to FSR2 as compute-readable SRVs.
        const CD3DX12_RESOURCE_BARRIER toShaderResource[] =
        {
            CD3DX12_RESOURCE_BARRIER::Transition(
                frame.sceneColor.Get(),
                D3D12_RESOURCE_STATE_RENDER_TARGET,
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
            CD3DX12_RESOURCE_BARRIER::Transition(
                frame.depthBuffer.Get(),
                D3D12_RESOURCE_STATE_DEPTH_WRITE,
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
            CD3DX12_RESOURCE_BARRIER::Transition(
                frame.motionVector.Get(),
                D3D12_RESOURCE_STATE_RENDER_TARGET,
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)
        };
        m_commandList->ResourceBarrier(_countof(toShaderResource), toShaderResource);
    }
    m_commandList->EndQuery(m_timestampQueryHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, queryBase + TimestampSceneEnd);
    PerfEndEvent(m_commandList.Get());

    // ---- FSR2 Upscale Pass (render resolution -> presentation resolution) ----
    PerfBeginEvent(m_commandList.Get(), "FSR2 Upscale");
    {
        const CD3DX12_RESOURCE_BARRIER upscaledToUav = CD3DX12_RESOURCE_BARRIER::Transition(
            frame.upscaledColor.Get(),
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        m_commandList->ResourceBarrier(1, &upscaledToUav);

        FfxFsr2DispatchDescription dispatchDesc = {};
        dispatchDesc.commandList = ffxGetCommandListDX12(m_commandList.Get());
        dispatchDesc.color = ffxGetResourceDX12(
            &m_fsr2Context,
            frame.sceneColor.Get(),
            L"FSR2_InputColor",
            FFX_RESOURCE_STATE_COMPUTE_READ);
        dispatchDesc.depth = ffxGetResourceDX12(
            &m_fsr2Context,
            frame.depthBuffer.Get(),
            L"FSR2_InputDepth",
            FFX_RESOURCE_STATE_COMPUTE_READ);
        dispatchDesc.motionVectors = ffxGetResourceDX12(
            &m_fsr2Context,
            frame.motionVector.Get(),
            L"FSR2_InputMotionVectors",
            FFX_RESOURCE_STATE_COMPUTE_READ);
        dispatchDesc.exposure = ffxGetResourceDX12(&m_fsr2Context, nullptr, L"FSR2_InputExposure");
        dispatchDesc.reactive = ffxGetResourceDX12(&m_fsr2Context, nullptr, L"FSR2_EmptyInputReactiveMap");
        dispatchDesc.transparencyAndComposition = ffxGetResourceDX12(
            &m_fsr2Context,
            nullptr,
            L"FSR2_EmptyTransparencyAndCompositionMap");
        dispatchDesc.output = ffxGetResourceDX12(
            &m_fsr2Context,
            frame.upscaledColor.Get(),
            L"FSR2_OutputUpscaledColor",
            FFX_RESOURCE_STATE_UNORDERED_ACCESS);
        dispatchDesc.jitterOffset.x = m_currentJitterX;
        dispatchDesc.jitterOffset.y = m_currentJitterY;
        dispatchDesc.motionVectorScale.x = static_cast<float>(m_renderWidth);
        dispatchDesc.motionVectorScale.y = static_cast<float>(m_renderHeight);
        dispatchDesc.renderSize.width = m_renderWidth;
        dispatchDesc.renderSize.height = m_renderHeight;
        dispatchDesc.enableSharpening = false;
        dispatchDesc.sharpness = 0.0f;
        dispatchDesc.frameTimeDelta = (std::max)(m_deltaTimeSeconds * 1000.0f, 1.0f);
        dispatchDesc.preExposure = 1.0f;
        dispatchDesc.reset = m_fsr2Reset;
        // FSR2 uses near/far as the depth range: for inverted depth cameraNear > cameraFar.
        dispatchDesc.cameraNear = FarZ;
        dispatchDesc.cameraFar = NearZ;
        dispatchDesc.cameraFovAngleVertical = CameraFovYRadians;
        dispatchDesc.viewSpaceToMetersFactor = 1.0f;
        dispatchDesc.enableAutoReactive = false;
        dispatchDesc.colorOpaqueOnly = ffxGetResourceDX12(&m_fsr2Context, nullptr, L"FSR2_EmptyColorOpaqueOnly");

        const FfxErrorCode fsr2Result = ffxFsr2ContextDispatch(&m_fsr2Context, &dispatchDesc);
        if (fsr2Result != FFX_OK)
        {
            throw std::runtime_error("ffxFsr2ContextDispatch failed.");
        }
        m_fsr2Reset = false;

        const CD3DX12_RESOURCE_BARRIER upscaledToShaderResource = CD3DX12_RESOURCE_BARRIER::Transition(
            frame.upscaledColor.Get(),
            D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        m_commandList->ResourceBarrier(1, &upscaledToShaderResource);
    }
    m_commandList->EndQuery(m_timestampQueryHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, queryBase + TimestampFsr2End);
    PerfEndEvent(m_commandList.Get());

    // ---- Present Pass ----
    PerfBeginEvent(m_commandList.Get(), "Present Pass");
    {
        ID3D12Resource* pBackBuffer = m_backBuffers[frameIndex].Get();

        const CD3DX12_RESOURCE_BARRIER toRenderTarget = CD3DX12_RESOURCE_BARRIER::Transition(
            pBackBuffer,
            D3D12_RESOURCE_STATE_PRESENT,
            D3D12_RESOURCE_STATE_RENDER_TARGET);
        m_commandList->ResourceBarrier(1, &toRenderTarget);

        const CD3DX12_CPU_DESCRIPTOR_HANDLE backBufferRtv = GetRtvHandle(BackBufferRtvBase + frameIndex);
        m_commandList->OMSetRenderTargets(1, &backBufferRtv, FALSE, nullptr);
        m_commandList->SetGraphicsRootSignature(m_presentRootSignature.Get());
        m_commandList->SetPipelineState(m_presentPipelineState.Get());

        ID3D12DescriptorHeap* ppHeaps[] = { m_srvHeap.Get() };
        m_commandList->SetDescriptorHeaps(_countof(ppHeaps), ppHeaps);
        m_commandList->SetGraphicsRootDescriptorTable(0, GetSrvGpuHandle(UpscaledColorSrvBase + frameIndex));

        m_commandList->RSSetViewports(1, &m_viewport);
        m_commandList->RSSetScissorRects(1, &m_scissorRect);
        m_commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        m_commandList->DrawInstanced(3, 1, 0, 0);

        const CD3DX12_RESOURCE_BARRIER toPresent = CD3DX12_RESOURCE_BARRIER::Transition(
            pBackBuffer,
            D3D12_RESOURCE_STATE_RENDER_TARGET,
            D3D12_RESOURCE_STATE_PRESENT);
        m_commandList->ResourceBarrier(1, &toPresent);
    }
    m_commandList->EndQuery(m_timestampQueryHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, queryBase + TimestampPresentEnd);
    PerfEndEvent(m_commandList.Get());

    m_commandList->ResolveQueryData(
        m_timestampQueryHeap.Get(),
        D3D12_QUERY_TYPE_TIMESTAMP,
        queryBase,
        TimestampCount,
        frame.timestampReadback.Get(),
        0);
    frame.hasTimestamps = true;

    frame.firstFrameUse = false;
    ThrowIfFailed(m_commandList->Close());
}

void D3D12HelloTexture::WaitForFrame(UINT frameIndex)
{
    FrameResource& frame = m_frameResources[frameIndex];
    if (frame.fenceValue != 0 && m_fence->GetCompletedValue() < frame.fenceValue)
    {
        ThrowIfFailed(m_fence->SetEventOnCompletion(frame.fenceValue, m_fenceEvent));
        WaitForSingleObject(m_fenceEvent, INFINITE);
    }
}

void D3D12HelloTexture::WaitForGPU()
{
    if (m_fence == nullptr || m_commandQueue == nullptr)
    {
        return;
    }

    const UINT64 fenceValue = m_nextFenceValue++;
    ThrowIfFailed(m_commandQueue->Signal(m_fence.Get(), fenceValue));

    if (m_fence->GetCompletedValue() < fenceValue)
    {
        ThrowIfFailed(m_fence->SetEventOnCompletion(fenceValue, m_fenceEvent));
        WaitForSingleObject(m_fenceEvent, INFINITE);
    }
}

std::wstring D3D12HelloTexture::FindSponzaGltfPath() const
{
    const std::wstring relative = L"assets\\glTF-Sample-Assets\\Models\\Sponza\\glTF\\Sponza.gltf";

    WCHAR exePath[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameW(nullptr, exePath, _countof(exePath));
    if (length == 0 || length == _countof(exePath))
    {
        return {};
    }

    std::wstring directory(exePath);
    const size_t slash = directory.find_last_of(L"/\\");
    if (slash == std::wstring::npos)
    {
        return {};
    }
    directory.resize(slash + 1);

    for (int i = 0; i < 8; ++i)
    {
        const std::wstring candidate = directory + relative;
        if (GetFileAttributesW(candidate.c_str()) != INVALID_FILE_ATTRIBUTES)
        {
            return candidate;
        }

        std::wstring trimmed = directory;
        if (!trimmed.empty() && (trimmed.back() == L'\\' || trimmed.back() == L'/'))
        {
            trimmed.pop_back();
        }
        const size_t parentSlash = trimmed.find_last_of(L"/\\");
        if (parentSlash == std::wstring::npos)
        {
            break;
        }
        directory = trimmed.substr(0, parentSlash + 1);
    }

    if (GetFileAttributesW(relative.c_str()) != INVALID_FILE_ATTRIBUTES)
    {
        return relative;
    }

    return {};
}

CD3DX12_CPU_DESCRIPTOR_HANDLE D3D12HelloTexture::GetRtvHandle(UINT index) const
{
    return CD3DX12_CPU_DESCRIPTOR_HANDLE(
        m_rtvHeap->GetCPUDescriptorHandleForHeapStart(),
        static_cast<INT>(index),
        m_rtvDescriptorSize);
}

CD3DX12_CPU_DESCRIPTOR_HANDLE D3D12HelloTexture::GetDsvHandle(UINT index) const
{
    return CD3DX12_CPU_DESCRIPTOR_HANDLE(
        m_dsvHeap->GetCPUDescriptorHandleForHeapStart(),
        static_cast<INT>(index),
        m_dsvDescriptorSize);
}

CD3DX12_CPU_DESCRIPTOR_HANDLE D3D12HelloTexture::GetSrvCpuHandle(UINT index) const
{
    return CD3DX12_CPU_DESCRIPTOR_HANDLE(
        m_srvHeap->GetCPUDescriptorHandleForHeapStart(),
        static_cast<INT>(index),
        m_srvDescriptorSize);
}

CD3DX12_GPU_DESCRIPTOR_HANDLE D3D12HelloTexture::GetSrvGpuHandle(UINT index) const
{
    return CD3DX12_GPU_DESCRIPTOR_HANDLE(
        m_srvHeap->GetGPUDescriptorHandleForHeapStart(),
        static_cast<INT>(index),
        m_srvDescriptorSize);
}
