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
#include "DXSample.h"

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

    // RTV heap layout: [back buffers][scene color][motion vectors].
    static constexpr UINT BackBufferRtvBase = 0;
    static constexpr UINT SceneColorRtvBase = FrameCount;
    static constexpr UINT MotionVectorRtvBase = FrameCount * 2;

    struct Vertex
    {
        XMFLOAT3 position;
        XMFLOAT3 color;
    };

    struct FrameConstants
    {
        XMFLOAT4X4 viewProjection;
        XMFLOAT2 jitterNdc;
        XMFLOAT2 padding;
    };

    struct FrameResource
    {
        ComPtr<ID3D12CommandAllocator> commandAllocator;
        UINT64 fenceValue = 0;

        ComPtr<ID3D12Resource> sceneColor;
        ComPtr<ID3D12Resource> depthBuffer;
        ComPtr<ID3D12Resource> motionVector;
        ComPtr<ID3D12Resource> constantBuffer;
    };

    // Pipeline objects.
    CD3DX12_VIEWPORT m_viewport;
    CD3DX12_RECT m_scissorRect;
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
    ComPtr<ID3D12PipelineState> m_presentPipelineState;

    // Per-frame resources.
    ComPtr<ID3D12Resource> m_backBuffers[FrameCount];
    FrameResource m_frameResources[FrameCount];

    // App resources.
    ComPtr<ID3D12Resource> m_vertexBuffer;
    D3D12_VERTEX_BUFFER_VIEW m_vertexBufferView = {};

    // Camera.
    XMMATRIX m_viewMatrix;
    XMMATRIX m_projectionMatrix;

    // Synchronization objects.
    ComPtr<ID3D12Fence> m_fence;
    HANDLE m_fenceEvent = nullptr;
    UINT64 m_nextFenceValue = 1;
    UINT64 m_frameCounter = 0;

    void LoadPipeline();
    void LoadAssets();
    void CreateRootSignatures();
    void CreatePipelineStates();
    void CreateFrameResources();
    void CreateVertexBuffer();

    void UpdateFrameConstants(UINT frameIndex);
    void PopulateCommandList(UINT frameIndex);
    void WaitForFrame(UINT frameIndex);
    void WaitForGPU();

    CD3DX12_CPU_DESCRIPTOR_HANDLE GetRtvHandle(UINT index) const;
    CD3DX12_CPU_DESCRIPTOR_HANDLE GetDsvHandle(UINT index) const;
    CD3DX12_CPU_DESCRIPTOR_HANDLE GetSrvCpuHandle(UINT index) const;
    CD3DX12_GPU_DESCRIPTOR_HANDLE GetSrvGpuHandle(UINT index) const;
};
