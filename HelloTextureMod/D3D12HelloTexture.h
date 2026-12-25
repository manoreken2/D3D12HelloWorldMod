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

#include <d3d12.h>
#include <dxgi1_6.h>
#include <DirectXMath.h>
#include <wrl.h>
#include <string>
#include <vector>
#include "DXSample.h"
#include "GltfLoader.h"
#include "ffx_fsr2.h"

using namespace DirectX;
using Microsoft::WRL::ComPtr;

class D3D12HelloTexture : public DXSample
{
public:
    D3D12HelloTexture(UINT width, UINT height, std::wstring name);

    virtual void OnInit();
    virtual void OnUpdate();
    virtual void OnRender();
    virtual void OnDestroy();

private:
    static constexpr UINT FrameCount = 2;

    // Scene HDR color: Rec.709 scene-linear luminance, 80 nits = 1.0.
    static constexpr DXGI_FORMAT SceneColorFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
    static constexpr DXGI_FORMAT DepthFormat = DXGI_FORMAT_D32_FLOAT;
    static constexpr DXGI_FORMAT MotionVectorFormat = DXGI_FORMAT_R16G16_FLOAT;
    static constexpr float ReferenceWhiteNits = 80.0f;

    // Reverse-Z camera planes. With Reverse-Z the near plane maps to 1.0 and far to 0.0.
    static constexpr float NearZ = 0.1f;
    static constexpr float FarZ = 100.0f;
    static constexpr float CameraFovYRadians = 1.0471975511965976f;    // 60 degrees

    // Internal render resolution is 2/3 of the presentation resolution (FSR2 Quality, 1.5x).
    static constexpr UINT RenderScaleNumerator = 2;
    static constexpr UINT RenderScaleDenominator = 3;

    static constexpr UINT ShadowMapSize = 2048;

    // GPU timestamp points per frame.
    static constexpr UINT TimestampCount = 5;
    enum TimestampIndex : UINT
    {
        TimestampFrameBegin = 0,
        TimestampShadowEnd = 1,
        TimestampSceneEnd = 2,
        TimestampFsr2End = 3,
        TimestampPresentEnd = 4
    };

    // RTV heap layout: [back buffers][scene color][motion vectors].
    static constexpr UINT BackBufferRtvBase = 0;
    static constexpr UINT SceneColorRtvBase = FrameCount;
    static constexpr UINT MotionVectorRtvBase = FrameCount * 2;

    // DSV heap layout: [per-frame reverse-Z depth][shadow map].
    static constexpr UINT ShadowDsvIndex = FrameCount;

    // SRV heap layout: [scene color per frame][FSR2 output per frame][shadow map][material textures (3 per material)].
    static constexpr UINT SceneColorSrvBase = 0;
    static constexpr UINT UpscaledColorSrvBase = FrameCount;
    static constexpr UINT ShadowMapSrvBase = FrameCount * 2;
    static constexpr UINT MaterialSrvBase = FrameCount * 2 + 1;

    struct FrameConstants
    {
        XMFLOAT4X4 viewProjection;
        XMFLOAT4X4 previousViewProjection;
        XMFLOAT4X4 lightViewProjection;
        XMFLOAT4 cameraPosition;
        XMFLOAT4 lightDirection;
        XMFLOAT4 lightColor;
        XMFLOAT4 ambientColor;
        XMFLOAT2 jitterNdc;
        XMFLOAT2 padding;
    };

    struct MaterialConstants
    {
        XMFLOAT4 baseColorFactor;
        XMFLOAT4 emissiveFactor;
        float metallicFactor;
        float roughnessFactor;
        float normalScale;
        float alphaCutoff;
        UINT flags;
        UINT padding[3];
    };

    struct FrameResource
    {
        ComPtr<ID3D12CommandAllocator> commandAllocator;
        UINT64 fenceValue = 0;
        bool firstFrameUse = true;

        ComPtr<ID3D12Resource> sceneColor;
        ComPtr<ID3D12Resource> depthBuffer;
        ComPtr<ID3D12Resource> motionVector;
        ComPtr<ID3D12Resource> upscaledColor;
        ComPtr<ID3D12Resource> constantBuffer;
        ComPtr<ID3D12Resource> timestampReadback;
        bool hasTimestamps = false;
    };

    struct GpuTiming
    {
        double shadowMs = 0.0;
        double sceneMs = 0.0;
        double fsr2Ms = 0.0;
        double presentMs = 0.0;
        double frameMs = 0.0;
        bool valid = false;
    };

    // Pipeline objects.
    CD3DX12_VIEWPORT m_viewport;
    CD3DX12_RECT m_scissorRect;
    CD3DX12_VIEWPORT m_renderViewport;
    CD3DX12_RECT m_renderScissorRect;
    CD3DX12_VIEWPORT m_shadowViewport;
    CD3DX12_RECT m_shadowScissorRect;
    ComPtr<IDXGISwapChain3> m_swapChain;
    ComPtr<ID3D12Device> m_device;
    ComPtr<ID3D12CommandQueue> m_commandQueue;
    ComPtr<ID3D12GraphicsCommandList> m_commandList;
    ComPtr<ID3D12DescriptorHeap> m_rtvHeap;
    ComPtr<ID3D12DescriptorHeap> m_dsvHeap;
    ComPtr<ID3D12DescriptorHeap> m_srvHeap;
    UINT m_rtvDescriptorSize = 0;
    UINT m_dsvDescriptorSize = 0;
    UINT m_srvDescriptorSize = 0;
    ComPtr<ID3D12RootSignature> m_sceneRootSignature;
    ComPtr<ID3D12RootSignature> m_presentRootSignature;
    ComPtr<ID3D12PipelineState> m_scenePipelineState;
    ComPtr<ID3D12PipelineState> m_shadowPipelineState;
    ComPtr<ID3D12PipelineState> m_presentPipelineState;

    // Per-frame resources.
    ComPtr<ID3D12Resource> m_backBuffers[FrameCount];
    FrameResource m_frameResources[FrameCount];

    // Scene resources.
    ComPtr<ID3D12Resource> m_shadowMap;
    bool m_shadowMapDirty = true;
    XMMATRIX m_lightViewProjection;
    XMFLOAT4 m_lightDirection = { 0.35f, 0.85f, 0.4f, 0.0f };
    XMVECTOR m_sceneCenter = XMVectorZero();
    float m_sceneRadius = 10.0f;
    ComPtr<ID3D12Resource> m_vertexBuffer;
    D3D12_VERTEX_BUFFER_VIEW m_vertexBufferView = {};
    ComPtr<ID3D12Resource> m_indexBuffer;
    D3D12_INDEX_BUFFER_VIEW m_indexBufferView = {};
    std::vector<ComPtr<ID3D12Resource>> m_textures;
    ComPtr<ID3D12Resource> m_whiteSrgbTexture;
    ComPtr<ID3D12Resource> m_whiteLinearTexture;
    ComPtr<ID3D12Resource> m_flatNormalTexture;
    std::vector<GltfDrawItem> m_drawItems;
    std::vector<MaterialConstants> m_materialConstants;

    // Internal render resolution.
    UINT m_renderWidth = 0;
    UINT m_renderHeight = 0;

    // Camera.
    XMMATRIX m_viewMatrix;
    XMMATRIX m_projectionMatrix;
    XMMATRIX m_previousViewProjection;
    bool m_hasPreviousFrame = false;
    XMFLOAT4 m_cameraPosition = { -7.0f, 1.6f, 0.0f, 1.0f };
    float m_cameraYaw = 0.0f;
    float m_cameraPitch = 0.0699f;

    // Timing / statistics.
    LARGE_INTEGER m_perfFrequency = {};
    LARGE_INTEGER m_lastFrameCounter = {};
    float m_deltaTimeSeconds = 1.0f / 60.0f;
    double m_fpsElapsedSeconds = 0.0;
    UINT m_fpsFrameCount = 0;

    // FSR2.
    FfxFsr2Context m_fsr2Context = {};
    void* m_fsr2ScratchBuffer = nullptr;
    bool m_fsr2ContextCreated = false;
    bool m_fsr2Reset = true;
    float m_currentJitterX = 0.0f;
    float m_currentJitterY = 0.0f;

    // Synchronization / GPU timing objects.
    ComPtr<ID3D12Fence> m_fence;
    HANDLE m_fenceEvent = nullptr;
    UINT64 m_nextFenceValue = 1;
    UINT64 m_frameCounter = 0;
    ComPtr<ID3D12QueryHeap> m_timestampQueryHeap;
    UINT64 m_timestampFrequency = 0;
    GpuTiming m_gpuTiming;

    void LoadPipeline();
    void LoadAssets();
    void CreateSrvHeap(UINT materialCount);
    void CreateRootSignatures();
    void CreatePipelineStates();
    void CreateFrameResources();
    void CreateTimestampQueries();
    void ReadTimestamps(UINT frameIndex);
    void CreateFsr2Context();
    void CreateGeometryBuffers(const GltfScene& scene);
    void CreateTexturesAndMaterials(const GltfScene& scene);
    void CreateMaterialSrv(UINT materialIndex, UINT slot, ID3D12Resource* resource);
    void ComputeLightViewProjection();

    void UpdateCamera(float deltaTime);
    void UpdateCameraMatrices();
    void UpdateFrameConstants(UINT frameIndex);
    void PopulateCommandList(UINT frameIndex);
    void WaitForFrame(UINT frameIndex);
    void WaitForGPU();

    std::wstring FindSponzaGltfPath() const;

    CD3DX12_CPU_DESCRIPTOR_HANDLE GetRtvHandle(UINT index) const;
    CD3DX12_CPU_DESCRIPTOR_HANDLE GetDsvHandle(UINT index) const;
    CD3DX12_CPU_DESCRIPTOR_HANDLE GetSrvCpuHandle(UINT index) const;
    CD3DX12_GPU_DESCRIPTOR_HANDLE GetSrvGpuHandle(UINT index) const;
};
