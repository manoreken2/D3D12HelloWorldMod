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
#include <d3d12.h>
#include <dxgi1_6.h>
#include <D3Dcompiler.h>
#include <DirectXMath.h>
#include "include/d3dx12/d3dx12.h"
#include <cmath>
#include <cstring>
#include <string>
#include <vector>
#include <wrl.h>
#include <shellapi.h>
#include "D3D12HelloTexture.h"
#include "Halton.h"

extern "C" { __declspec(dllexport) extern const UINT D3D12SDKVersion = 618; }
extern "C" { __declspec(dllexport) extern const char* D3D12SDKPath = u8".\\D3D12\\"; }

D3D12HelloTexture::D3D12HelloTexture(UINT width, UINT height, std::wstring name) :
    DXSample(width, height, name),
    m_viewport(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height)),
    m_scissorRect(0, 0, static_cast<LONG>(width), static_cast<LONG>(height)),
    m_viewMatrix(XMMatrixIdentity()),
    m_projectionMatrix(XMMatrixIdentity())
{
}

void D3D12HelloTexture::OnInit()
{
    LoadPipeline();
    LoadAssets();
}

// Load the rendering pipeline dependencies.
void D3D12HelloTexture::LoadPipeline()
{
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

    // Create descriptor heaps.
    {
        D3D12_DESCRIPTOR_HEAP_DESC rtvHeapDesc = {};
        rtvHeapDesc.NumDescriptors = FrameCount * 3;    // back buffers + scene color + motion vectors
        rtvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        rtvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        ThrowIfFailed(m_device->CreateDescriptorHeap(&rtvHeapDesc, IID_PPV_ARGS(&m_rtvHeap)));
        SetName(m_rtvHeap.Get(), L"RTV Descriptor Heap");

        D3D12_DESCRIPTOR_HEAP_DESC dsvHeapDesc = {};
        dsvHeapDesc.NumDescriptors = FrameCount;
        dsvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        dsvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        ThrowIfFailed(m_device->CreateDescriptorHeap(&dsvHeapDesc, IID_PPV_ARGS(&m_dsvHeap)));
        SetName(m_dsvHeap.Get(), L"DSV Descriptor Heap");

        D3D12_DESCRIPTOR_HEAP_DESC srvHeapDesc = {};
        srvHeapDesc.NumDescriptors = FrameCount;
        srvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        srvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        ThrowIfFailed(m_device->CreateDescriptorHeap(&srvHeapDesc, IID_PPV_ARGS(&m_srvHeap)));
        SetName(m_srvHeap.Get(), L"SRV Descriptor Heap");

        m_rtvDescriptorSize = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        m_dsvDescriptorSize = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
        m_srvDescriptorSize = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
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

// Load the sample assets.
void D3D12HelloTexture::LoadAssets()
{
    CreateRootSignatures();
    CreatePipelineStates();
    CreateFrameResources();

    // Create the command list and leave it closed; it is reset every frame.
    ThrowIfFailed(m_device->CreateCommandList(
        0,
        D3D12_COMMAND_LIST_TYPE_DIRECT,
        m_frameResources[0].commandAllocator.Get(),
        nullptr,
        IID_PPV_ARGS(&m_commandList)));
    SetName(m_commandList.Get(), L"Frame Command List");
    ThrowIfFailed(m_commandList->Close());

    CreateVertexBuffer();

    // Left-handed view from z = -3 looking at the origin.
    const XMVECTOR eye = XMVectorSet(0.0f, 0.0f, -3.0f, 1.0f);
    const XMVECTOR target = XMVectorZero();
    const XMVECTOR up = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
    m_viewMatrix = XMMatrixLookAtLH(eye, target, up);

    // Reverse-Z perspective projection: near maps to 1.0 and far maps to 0.0.
    const float fovY = XMConvertToRadians(45.0f);
    const float aspect = static_cast<float>(m_width) / static_cast<float>(m_height);
    const float nearZ = 0.1f;
    const float farZ = 100.0f;
    const float yScale = 1.0f / std::tan(fovY * 0.5f);
    const float xScale = yScale / aspect;

    XMFLOAT4X4 projection = {};
    projection.m[0][0] = xScale;
    projection.m[1][1] = yScale;
    projection.m[2][2] = -nearZ / (farZ - nearZ);
    projection.m[2][3] = 1.0f;
    projection.m[3][2] = (nearZ * farZ) / (farZ - nearZ);
    m_projectionMatrix = XMLoadFloat4x4(&projection);
}

void D3D12HelloTexture::CreateRootSignatures()
{
    // Scene pass: root constant buffer at b0.
    {
        CD3DX12_ROOT_PARAMETER rootParameters[1];
        rootParameters[0].InitAsConstantBufferView(0);

        CD3DX12_ROOT_SIGNATURE_DESC rootSignatureDesc;
        rootSignatureDesc.Init(
            _countof(rootParameters),
            rootParameters,
            0,
            nullptr,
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

    // Scene PSO: reverse-Z depth test, HDR float render target, HDR vertex colors.
    {
        UINT vsSize = 0;
        UINT psSize = 0;
        byte* pVertexShaderData = LoadShader(L"shaders_SceneVS.cso", vsSize);
        byte* pPixelShaderData = LoadShader(L"shaders_ScenePS.cso", psSize);

        const D3D12_INPUT_ELEMENT_DESC inputElementDescs[] =
        {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "COLOR", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 }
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
        psoDesc.NumRenderTargets = 1;
        psoDesc.RTVFormats[0] = SceneColorFormat;
        psoDesc.DSVFormat = DepthFormat;
        psoDesc.SampleDesc.Count = 1;

        ThrowIfFailed(m_device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&m_scenePipelineState)));
        SetName(m_scenePipelineState.Get(), L"Scene Pipeline State");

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

        // Scene HDR color buffer (Rec.709 scene-linear, 80 nits = 1.0).
        const D3D12_RESOURCE_DESC sceneColorDesc = CD3DX12_RESOURCE_DESC::Tex2D(
            SceneColorFormat,
            m_width,
            m_height,
            1,
            1,
            1,
            0,
            D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
        ThrowIfFailed(m_device->CreateCommittedResource(
            &CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT),
            D3D12_HEAP_FLAG_NONE,
            &sceneColorDesc,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
            nullptr,
            IID_PPV_ARGS(&frame.sceneColor)));
        SetNameIndexed(frame.sceneColor.Get(), L"Scene Color HDR", i);

        m_device->CreateRenderTargetView(frame.sceneColor.Get(), nullptr, GetRtvHandle(SceneColorRtvBase + i));

        D3D12_SHADER_RESOURCE_VIEW_DESC sceneSrvDesc = {};
        sceneSrvDesc.Format = SceneColorFormat;
        sceneSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        sceneSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        sceneSrvDesc.Texture2D.MipLevels = 1;
        m_device->CreateShaderResourceView(frame.sceneColor.Get(), &sceneSrvDesc, GetSrvCpuHandle(i));

        // Reverse-Z depth buffer: clear to 0.0, near = 1.0, far = 0.0.
        D3D12_CLEAR_VALUE depthClearValue = {};
        depthClearValue.Format = DepthFormat;
        depthClearValue.DepthStencil.Depth = 0.0f;
        depthClearValue.DepthStencil.Stencil = 0;

        const D3D12_RESOURCE_DESC depthDesc = CD3DX12_RESOURCE_DESC::Tex2D(
            DepthFormat,
            m_width,
            m_height,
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

        // Motion vector buffer for future FSR2 input. Cleared each frame for now.
        const D3D12_RESOURCE_DESC motionVectorDesc = CD3DX12_RESOURCE_DESC::Tex2D(
            MotionVectorFormat,
            m_width,
            m_height,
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

        // Per-frame constant buffer (upload heap, persistently CPU-writable).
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

void D3D12HelloTexture::CreateVertexBuffer()
{
    // Two overlapping triangles at different depths to verify Reverse-Z depth testing.
    // Colors are scene-linear Rec.709 luminance with 80 nits = 1.0 (values > 1.0 are HDR).
    const Vertex vertices[] =
    {
        // Far triangle (z = 0.5), HDR green.
        { { -1.2f, -1.2f, 0.5f }, { 0.05f, 1.5f, 0.1f } },
        { {  1.2f, -1.2f, 0.5f }, { 0.05f, 1.5f, 0.1f } },
        { {  0.0f,  1.2f, 0.5f }, { 0.05f, 1.5f, 0.1f } },

        // Near triangle (z = 0.0), HDR red. Drawn second so depth test must accept it.
        { {  0.0f,  0.9f, 0.0f }, { 2.5f, 0.1f, 0.05f } },
        { {  0.9f, -0.8f, 0.0f }, { 2.5f, 0.1f, 0.05f } },
        { { -0.9f, -0.8f, 0.0f }, { 2.5f, 0.1f, 0.05f } },
    };

    const UINT vertexBufferSize = sizeof(vertices);
    const D3D12_RESOURCE_DESC vertexBufferDesc = CD3DX12_RESOURCE_DESC::Buffer(vertexBufferSize);

    ThrowIfFailed(m_device->CreateCommittedResource(
        &CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD),
        D3D12_HEAP_FLAG_NONE,
        &vertexBufferDesc,
        D3D12_RESOURCE_STATE_GENERIC_READ,
        nullptr,
        IID_PPV_ARGS(&m_vertexBuffer)));
    SetName(m_vertexBuffer.Get(), L"Scene Vertex Buffer");

    UINT8* pVertexDataBegin = nullptr;
    const CD3DX12_RANGE readRange(0, 0);
    ThrowIfFailed(m_vertexBuffer->Map(0, &readRange, reinterpret_cast<void**>(&pVertexDataBegin)));
    memcpy(pVertexDataBegin, vertices, sizeof(vertices));
    m_vertexBuffer->Unmap(0, nullptr);

    m_vertexBufferView.BufferLocation = m_vertexBuffer->GetGPUVirtualAddress();
    m_vertexBufferView.StrideInBytes = sizeof(Vertex);
    m_vertexBufferView.SizeInBytes = vertexBufferSize;
}

void D3D12HelloTexture::UpdateFrameConstants(UINT frameIndex)
{
    const Halton::JitterPixels jitter = Halton::GetHalton32JitterPixels(m_frameCounter++);

    FrameConstants constants = {};
    const XMMATRIX viewProjection = XMMatrixMultiply(m_viewMatrix, m_projectionMatrix);
    XMStoreFloat4x4(&constants.viewProjection, viewProjection);

    // Pixel-space jitter -> NDC offset.
    // +X in screen space maps to +X in NDC; +Y down in screen space maps to -Y in NDC.
    constants.jitterNdc.x = (2.0f * jitter.x) / static_cast<float>(m_width);
    constants.jitterNdc.y = (-2.0f * jitter.y) / static_cast<float>(m_height);

    FrameResource& frame = m_frameResources[frameIndex];
    UINT8* pMapped = nullptr;
    const CD3DX12_RANGE readRange(0, 0);
    ThrowIfFailed(frame.constantBuffer->Map(0, &readRange, reinterpret_cast<void**>(&pMapped)));
    memcpy(pMapped, &constants, sizeof(constants));
    frame.constantBuffer->Unmap(0, nullptr);
}

void D3D12HelloTexture::OnUpdate()
{
}

void D3D12HelloTexture::OnRender()
{
    const UINT frameIndex = m_swapChain->GetCurrentBackBufferIndex();

    PopulateCommandList(frameIndex);

    ID3D12CommandList* ppCommandLists[] = { m_commandList.Get() };
    m_commandQueue->ExecuteCommandLists(_countof(ppCommandLists), ppCommandLists);

    ThrowIfFailed(m_swapChain->Present(1, 0));

    FrameResource& frame = m_frameResources[frameIndex];
    const UINT64 fenceValue = m_nextFenceValue++;
    ThrowIfFailed(m_commandQueue->Signal(m_fence.Get(), fenceValue));
    frame.fenceValue = fenceValue;
}

void D3D12HelloTexture::OnDestroy()
{
    WaitForGPU();

    if (m_fenceEvent != nullptr)
    {
        CloseHandle(m_fenceEvent);
        m_fenceEvent = nullptr;
    }
}

void D3D12HelloTexture::PopulateCommandList(UINT frameIndex)
{
    WaitForFrame(frameIndex);
    UpdateFrameConstants(frameIndex);

    FrameResource& frame = m_frameResources[frameIndex];

    ThrowIfFailed(frame.commandAllocator->Reset());
    ThrowIfFailed(m_commandList->Reset(frame.commandAllocator.Get(), nullptr));

    // ---- Scene Pass ----
    {
        const CD3DX12_RESOURCE_BARRIER toRenderTarget = CD3DX12_RESOURCE_BARRIER::Transition(
            frame.sceneColor.Get(),
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_RENDER_TARGET);
        m_commandList->ResourceBarrier(1, &toRenderTarget);

        const CD3DX12_CPU_DESCRIPTOR_HANDLE sceneRtv = GetRtvHandle(SceneColorRtvBase + frameIndex);
        const CD3DX12_CPU_DESCRIPTOR_HANDLE depthDsv = GetDsvHandle(frameIndex);
        const CD3DX12_CPU_DESCRIPTOR_HANDLE motionRtv = GetRtvHandle(MotionVectorRtvBase + frameIndex);

        // Clear color is scene-linear luminance (80 nits = 1.0).
        const float sceneClearColor[4] = { 0.01f, 0.01f, 0.03f, 1.0f };
        m_commandList->ClearRenderTargetView(sceneRtv, sceneClearColor, 0, nullptr);

        // Reverse-Z: clear to far plane 0.0.
        m_commandList->ClearDepthStencilView(depthDsv, D3D12_CLEAR_FLAG_DEPTH, 0.0f, 0, 0, nullptr);

        // Motion vectors are not yet generated; clear them so the buffer is ready for FSR2.
        const float motionClearColor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        m_commandList->ClearRenderTargetView(motionRtv, motionClearColor, 0, nullptr);

        m_commandList->OMSetRenderTargets(1, &sceneRtv, FALSE, &depthDsv);
        m_commandList->SetGraphicsRootSignature(m_sceneRootSignature.Get());
        m_commandList->SetPipelineState(m_scenePipelineState.Get());
        m_commandList->SetGraphicsRootConstantBufferView(0, frame.constantBuffer->GetGPUVirtualAddress());
        m_commandList->RSSetViewports(1, &m_viewport);
        m_commandList->RSSetScissorRects(1, &m_scissorRect);
        m_commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        m_commandList->IASetVertexBuffers(0, 1, &m_vertexBufferView);
        m_commandList->DrawInstanced(6, 1, 0, 0);

        const CD3DX12_RESOURCE_BARRIER toShaderResource = CD3DX12_RESOURCE_BARRIER::Transition(
            frame.sceneColor.Get(),
            D3D12_RESOURCE_STATE_RENDER_TARGET,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        m_commandList->ResourceBarrier(1, &toShaderResource);
    }

    // ---- Present Pass ----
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
        m_commandList->SetGraphicsRootDescriptorTable(0, GetSrvGpuHandle(frameIndex));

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
