//
// Copyright (c) Microsoft. All rights reserved.
// This code is licensed under the MIT License (MIT).
// THIS CODE IS PROVIDED *AS IS* WITHOUT WARRANTY OF
// ANY KIND, EITHER EXPRESS OR IMPLIED, INCLUDING ANY
// IMPLIED WARRANTIES OF FITNESS FOR A PARTICULAR
// PURPOSE, MERCHANTABILITY, OR NON-INFRINGEMENT.
//
// Developed by Minigraph
//
// Author:  James Stanard 
//
// Modified by: Jonathan Åleskog 

#pragma once

#include "Graphics/Color.h"

#include "DX12/Final/DXCommandListManager.h"
#include "DX12/Final/DXPipelineState.h"
#include "DX12/Final/DXRootSignature.h"
#include "DX12/Final/DXGPUBuffers.h"
//#include "Texture.h"
#include "DX12/Final/DXPixelBuffer.h"
#include "DX12/Final/DXLinearAllocator.h"
#include "DX12/Final/DXCommandSignature.h"
#include "DX12/Final/DXShader.h"

#include "DX12/Final/DXColorBuffer.h"
#include "DX12/Final/DXDepthBuffer.h"

#include "DX12/Final/DXRenderCore.h"
#include "Utils/Misc/StringUtils.h"

#include "Core/FileWatcher.h"

#include "Utils/Misc/SIMDUtils.h"

#include <vector>
#include <queue>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

//class Texture;
namespace RS::DX12
{
    class DXGraphicsContext;
    class DXComputeContext;
    class DXUploadBuffer;
    class DXReadbackBuffer;
    class DXDynamicDescriptorHeap;

    struct DXDWParam
    {
        DXDWParam(FLOAT f) : Float(f) {}
        DXDWParam(UINT u) : Uint(u) {}
        DXDWParam(INT i) : Int(i) {}

        void operator= (FLOAT f) { Float = f; }
        void operator= (UINT u) { Uint = u; }
        void operator= (INT i) { Int = i; }

        union
        {
            FLOAT Float;
            UINT Uint;
            INT Int;
        };
    };

#define VALID_COMPUTE_QUEUE_RESOURCE_STATES \
    ( D3D12_RESOURCE_STATE_UNORDERED_ACCESS \
    | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE \
    | D3D12_RESOURCE_STATE_COPY_DEST \
    | D3D12_RESOURCE_STATE_COPY_SOURCE )

    class DXCommandContext;

    class DXContextManager
    {
        friend DXCommandContext;

    public:
        DXContextManager() { m_ShaderFileWatcher.Init("Shader File Watcher"); }
        ~DXContextManager() { m_ShaderFileWatcher.Release(); }

        DXCommandContext* AllocateContext(D3D12_COMMAND_LIST_TYPE Type);
        void FreeContext(DXCommandContext*);
        void DestroyAllContexts();

        // Must be called when a PSO is destroyed, such that shader hot-reloading does not touch it anymore.
        void OnPSODestroyed(uint64 psoID);

    private:
        std::vector<std::unique_ptr<DXCommandContext> > sm_ContextPool[4];
        std::queue<DXCommandContext*> sm_AvailableContexts[4];
        std::mutex sm_ContextAllocationMutex;

        FileWatcher m_ShaderFileWatcher;
    };

    struct NonCopyable
    {
        NonCopyable() = default;
        NonCopyable(const NonCopyable&) = delete;
        NonCopyable& operator=(const NonCopyable&) = delete;
    };

    class DXCommandContext : NonCopyable
    {
        friend DXContextManager;
    private:

        DXCommandContext(D3D12_COMMAND_LIST_TYPE Type);

        void Reset(void);

        void HotShaderReloading(DXPSO& pso);
        void ForgetPSO(uint64 psoID);
    public:

        ~DXCommandContext(void);

        static void DestroyAllContexts(void);

        static DXCommandContext& Begin(const std::wstring ID = L"");
        // A context for any queue type (direct, compute or copy).
        static DXCommandContext& Begin(D3D12_COMMAND_LIST_TYPE Type, const std::wstring& ID);

        // The queue waits on the GPU for FenceValue (any queue) before the next Flush/Finish executes this context's list.
        void AddQueueWait(uint64_t FenceValue) { m_PendingWaits.push_back(FenceValue); }

        /*
            Explicit state tracking (RHI::StateTracking::Explicit). Set right after Begin. While on:
            - TransitionResource (also when called by copy, clear and bind functions) does not read or change the
              resource's global state. It checks the state declared by ExplicitTransition in this context and logs an
              error if the resource was never declared or is in an incompatible state.
            - ExplicitTransition records a barrier from a given state, and declares the state for the checks.
            - Flush and Finish write the declared states back to the resources' global states.
        */
        void SetExplicitStateTracking(bool Enable) { m_ExplicitStates = Enable; }
        bool IsExplicitStateTracking() const { return m_ExplicitStates; }
        void ExplicitTransition(DXGPUResource& Resource, D3D12_RESOURCE_STATES Before, D3D12_RESOURCE_STATES After, bool FlushImmediate = false);

        // Flush existing commands to the GPU but keep the context alive
        uint64_t Flush(bool WaitForCompletion = false);

        // Flush existing commands and release the current context
        uint64_t Finish(bool WaitForCompletion = false);

        // Prepare to render by reserving a command list and command allocator
        void Initialize(void);

        DXGraphicsContext& GetGraphicsContext() {
            RS_ASSERT(m_Type != D3D12_COMMAND_LIST_TYPE_COMPUTE, "Cannot convert async compute context to graphics");
            return reinterpret_cast<DXGraphicsContext&>(*this);
        }

        DXComputeContext& GetComputeContext() {
            return reinterpret_cast<DXComputeContext&>(*this);
        }

        ID3D12GraphicsCommandList* GetCommandList() {
            return m_CommandList;
        }

        void CopyBuffer(DXGPUResource& Dest, DXGPUResource& Src);
        void CopyBufferRegion(DXGPUResource& Dest, size_t DestOffset, DXGPUResource& Src, size_t SrcOffset, size_t NumBytes);
        void CopySubresource(DXGPUResource& Dest, UINT DestSubIndex, DXGPUResource& Src, UINT SrcSubIndex);
        void CopyCounter(DXGPUResource& Dest, size_t DestOffset, DXStructuredBuffer& Src);
        void CopyTextureRegion(DXGPUResource& Dest, UINT x, UINT y, UINT z, DXGPUResource& Source, RECT& rect);
        void ResetCounter(DXStructuredBuffer& Buf, uint32_t Value = 0);

        // Creates a readback buffer of sufficient size, copies the texture into it,
        // and returns row pitch in bytes.
        uint32_t ReadbackTexture(DXReadbackBuffer& DstBuffer, DXPixelBuffer& SrcBuffer);

        DXDynAlloc ReserveUploadMemory(size_t SizeInBytes)
        {
            return m_CpuLinearAllocator.Allocate(SizeInBytes);
        }
        DXDynAlloc ReserveUploadMemory(size_t SizeInBytes, size_t Alignment)
        {
            return m_CpuLinearAllocator.Allocate(SizeInBytes, Alignment);
        }

        // Copies a CPU descriptor into the shader visible heap. Needed for ClearUnorderedAccessView*.
        D3D12_GPU_DESCRIPTOR_HANDLE UploadDescriptorDirect(D3D12_CPU_DESCRIPTOR_HANDLE Handle);

        D3D12_COMMAND_LIST_TYPE GetType() const { return m_Type; }

        static void InitializeTexture(DXGPUResource& Dest, UINT NumSubresources, D3D12_SUBRESOURCE_DATA SubData[]);
        static void InitializeBuffer(DXGPUBuffer& Dest, const void* Data, size_t NumBytes, size_t DestOffset = 0);
        static void InitializeBuffer(DXGPUBuffer& Dest, const DXUploadBuffer& Src, size_t SrcOffset, size_t NumBytes = -1, size_t DestOffset = 0);
        static void InitializeTextureArraySlice(DXGPUResource& Dest, UINT SliceIndex, DXGPUResource& Src);

        void WriteBuffer(DXGPUResource& Dest, size_t DestOffset, const void* Data, size_t NumBytes);
        void FillBuffer(DXGPUResource& Dest, size_t DestOffset, DXDWParam Value, size_t NumBytes);

        void TransitionResource(DXGPUResource& Resource, D3D12_RESOURCE_STATES NewState, bool FlushImmediate = false);
        void BeginResourceTransition(DXGPUResource& Resource, D3D12_RESOURCE_STATES NewState, bool FlushImmediate = false);
        void InsertUAVBarrier(DXGPUResource& Resource, bool FlushImmediate = false);
        void InsertAliasBarrier(DXGPUResource& Before, DXGPUResource& After, bool FlushImmediate = false);
        inline void FlushResourceBarriers(void);

        void InsertTimeStamp(ID3D12QueryHeap* pQueryHeap, uint32_t QueryIdx);
        void ResolveTimeStamps(ID3D12Resource* pReadbackHeap, ID3D12QueryHeap* pQueryHeap, uint32_t NumQueries);

        void BeginEvent(const char* pLabel);
        void EndEvent();

        void PIXBeginEvent(const wchar_t* label);
        void PIXEndEvent(void);
        void PIXSetMarker(const wchar_t* label);
        void SetMarker(const char* pLabel) { PIXSetMarker(Utils::ToWString(pLabel ? pLabel : "Unnamed Marker").c_str()); }

        void SetDescriptorHeap(D3D12_DESCRIPTOR_HEAP_TYPE Type, ID3D12DescriptorHeap* HeapPtr);
        void SetDescriptorHeaps(UINT HeapCount, D3D12_DESCRIPTOR_HEAP_TYPE Type[], ID3D12DescriptorHeap* HeapPtrs[]);
        void SetPipelineState(DXPSO& pso);

        void SetPredication(ID3D12Resource* Buffer, UINT64 BufferOffset, D3D12_PREDICATION_OP Op);

    protected:

        void BindDescriptorHeaps(void);
        void BindBindlessHeap(void);
        void AddTransitionBarrier(DXGPUResource& Resource, D3D12_RESOURCE_STATES Before, D3D12_RESOURCE_STATES After, D3D12_RESOURCE_BARRIER_FLAGS Flags, bool FlushImmediate);
        void CheckExplicitState(DXGPUResource& Resource, D3D12_RESOURCE_STATES Required);
        void WriteBackExplicitStates();
        RHI::QueueType GetQueueType() const { return ToRHIQueueType(m_Type); }

        DXCommandListManager* m_OwningManager;
        ID3D12GraphicsCommandList* m_CommandList;
        ID3D12CommandAllocator* m_CurrentAllocator;

        ID3D12RootSignature* m_CurGraphicsRootSignature;
        ID3D12RootSignature* m_CurComputeRootSignature;
        ID3D12PipelineState* m_CurPipelineState;

        DXDynamicDescriptorHeap* m_pDynamicViewDescriptorHeap;        // HEAP_TYPE_CBV_SRV_UAV
        DXDynamicDescriptorHeap* m_pDynamicSamplerDescriptorHeap;     // HEAP_TYPE_SAMPLER

        D3D12_RESOURCE_BARRIER m_ResourceBarrierBuffer[16];
        UINT m_NumBarriersToFlush;

        ID3D12DescriptorHeap* m_CurrentDescriptorHeaps[D3D12_DESCRIPTOR_HEAP_TYPE_NUM_TYPES];

        DXLinearAllocator m_CpuLinearAllocator;
        DXLinearAllocator m_GpuLinearAllocator;

        std::wstring m_ID;
        void SetID(const std::wstring& ID) { m_ID = ID; }

        D3D12_COMMAND_LIST_TYPE m_Type;

        std::vector<uint64_t> m_PendingWaits; // Applied by the next Flush/Finish.

        bool m_ExplicitStates = false;
        std::unordered_map<DXGPUResource*, D3D12_RESOURCE_STATES> m_DeclaredStates; // Explicit mode only.
        std::unordered_set<DXGPUResource*> m_ReportedStateErrors;                   // One error per resource and context.

        // --------- Debug Hot-shader reloading ---------
        struct ShaderRecompileState
        {
            ID3D12PipelineState* m_pCompiledPSO = nullptr;
            DXPSO* m_pPSO = nullptr;
            ShaderTypeFlag m_FinishedShaderTypes = ShaderTypeFlag::NONE;
            ShaderTypeFlag m_ShaderTypes = ShaderTypeFlag::NONE;
            std::vector<std::shared_ptr<DXShader>> m_pShadersToRelease;
            ShaderRecompileState() {}
            ShaderRecompileState(DXPSO* pPSO, ShaderTypeFlag shaderTypes) : m_pPSO(pPSO), m_ShaderTypes(shaderTypes), m_FinishedShaderTypes(0u) {}
        };
        std::vector<ShaderRecompileState> m_PSOs;
        std::unordered_map<uint64, uint32> m_IDToPSOIndexMap;
        std::mutex m_ShaderRecompileMutex;
    };

    class DXGraphicsContext : public DXCommandContext
    {
    public:

        static DXGraphicsContext& Begin(const std::wstring& ID = L"")
        {
            return DXCommandContext::Begin(ID).GetGraphicsContext();
        }

        void ClearUAV(DXGPUBuffer& Target);
        void ClearUAV(DXColorBuffer& Target);
        void ClearColor(DXColorBuffer& Target, D3D12_RECT* Rect = nullptr);
        void ClearColor(DXColorBuffer& Target, float Colour[4], D3D12_RECT* Rect = nullptr);
        void ClearDepth(DXDepthBuffer& Target);
        void ClearStencil(DXDepthBuffer& Target);
        void ClearDepthAndStencil(DXDepthBuffer& Target);

        void BeginQuery(ID3D12QueryHeap* QueryHeap, D3D12_QUERY_TYPE Type, UINT HeapIndex);
        void EndQuery(ID3D12QueryHeap* QueryHeap, D3D12_QUERY_TYPE Type, UINT HeapIndex);
        void ResolveQueryData(ID3D12QueryHeap* QueryHeap, D3D12_QUERY_TYPE Type, UINT StartIndex, UINT NumQueries, ID3D12Resource* DestinationBuffer, UINT64 DestinationBufferOffset);

        void SetRootSignature(const DXRootSignature& RootSig);

        void SetRenderTargets(UINT NumRTVs, const D3D12_CPU_DESCRIPTOR_HANDLE RTVs[]);
        void SetRenderTargets(UINT NumRTVs, const D3D12_CPU_DESCRIPTOR_HANDLE RTVs[], D3D12_CPU_DESCRIPTOR_HANDLE DSV);
        void SetRenderTarget(D3D12_CPU_DESCRIPTOR_HANDLE RTV) { SetRenderTargets(1, &RTV); }
        void SetRenderTarget(D3D12_CPU_DESCRIPTOR_HANDLE RTV, D3D12_CPU_DESCRIPTOR_HANDLE DSV) { SetRenderTargets(1, &RTV, DSV); }
        void SetDepthStencilTarget(D3D12_CPU_DESCRIPTOR_HANDLE DSV) { SetRenderTargets(0, nullptr, DSV); }

        void SetViewport(const D3D12_VIEWPORT& vp);
        void SetViewport(FLOAT x, FLOAT y, FLOAT w, FLOAT h, FLOAT minDepth = 0.0f, FLOAT maxDepth = 1.0f);
        void SetScissor(const D3D12_RECT& rect);
        void SetScissor(UINT left, UINT top, UINT right, UINT bottom);
        void SetViewportAndScissor(const D3D12_VIEWPORT& vp, const D3D12_RECT& rect);
        void SetViewportAndScissor(UINT x, UINT y, UINT w, UINT h);
        void SetStencilRef(UINT StencilRef);
        void SetBlendFactor(Color32 BlendFactor);
        void SetPrimitiveTopology(D3D12_PRIMITIVE_TOPOLOGY Topology);

        void SetConstantArray(UINT RootIndex, UINT NumConstants, const void* pConstants);
        void SetConstant(UINT RootIndex, UINT Offset, DXDWParam Val);
        void SetConstants(UINT RootIndex, DXDWParam X);
        void SetConstants(UINT RootIndex, DXDWParam X, DXDWParam Y);
        void SetConstants(UINT RootIndex, DXDWParam X, DXDWParam Y, DXDWParam Z);
        void SetConstants(UINT RootIndex, DXDWParam X, DXDWParam Y, DXDWParam Z, DXDWParam W);
        void SetConstantBuffer(UINT RootIndex, D3D12_GPU_VIRTUAL_ADDRESS CBV);
        void SetDynamicConstantBufferView(UINT RootIndex, size_t BufferSize, const void* BufferData);
        void SetBufferSRV(UINT RootIndex, const DXGPUBuffer& SRV, UINT64 Offset = 0);
        void SetBufferUAV(UINT RootIndex, const DXGPUBuffer& UAV, UINT64 Offset = 0);
        void SetDescriptorTable(UINT RootIndex, D3D12_GPU_DESCRIPTOR_HANDLE FirstHandle);

        void SetDynamicDescriptor(UINT RootIndex, UINT Offset, D3D12_CPU_DESCRIPTOR_HANDLE Handle);
        void SetDynamicDescriptors(UINT RootIndex, UINT Offset, UINT Count, const D3D12_CPU_DESCRIPTOR_HANDLE Handles[]);
        void SetDynamicSampler(UINT RootIndex, UINT Offset, D3D12_CPU_DESCRIPTOR_HANDLE Handle);
        void SetDynamicSamplers(UINT RootIndex, UINT Offset, UINT Count, const D3D12_CPU_DESCRIPTOR_HANDLE Handles[]);

        void SetIndexBuffer(const D3D12_INDEX_BUFFER_VIEW& IBView);
        void SetVertexBuffer(UINT Slot, const D3D12_VERTEX_BUFFER_VIEW& VBView);
        void SetVertexBuffers(UINT StartSlot, UINT Count, const D3D12_VERTEX_BUFFER_VIEW VBViews[]);
        void SetDynamicVB(UINT Slot, size_t NumVertices, size_t VertexStride, const void* VBData);
        void SetDynamicIB(size_t IndexCount, const uint16_t* IBData);
        void SetDynamicSRV(UINT RootIndex, size_t BufferSize, const void* BufferData);

        void Draw(UINT VertexCount, UINT VertexStartOffset = 0);
        void DrawIndexed(UINT IndexCount, UINT StartIndexLocation = 0, INT BaseVertexLocation = 0);
        void DrawInstanced(UINT VertexCountPerInstance, UINT InstanceCount,
            UINT StartVertexLocation = 0, UINT StartInstanceLocation = 0);
        void DrawIndexedInstanced(UINT IndexCountPerInstance, UINT InstanceCount, UINT StartIndexLocation,
            INT BaseVertexLocation, UINT StartInstanceLocation);
        void DrawIndirect(DXGPUBuffer& ArgumentBuffer, uint64_t ArgumentBufferOffset = 0);
        void ExecuteIndirect(DXCommandSignature& CommandSig, DXGPUBuffer& ArgumentBuffer, uint64_t ArgumentStartOffset = 0,
            uint32_t MaxCommands = 1, DXGPUBuffer* CommandCounterBuffer = nullptr, uint64_t CounterOffset = 0);

    private:
    };

    class DXComputeContext : public DXCommandContext
    {
    public:

        static DXComputeContext& Begin(const std::wstring& ID = L"", bool Async = false);

        void ClearUAV(DXGPUBuffer& Target);
        void ClearUAV(DXColorBuffer& Target);

        void SetRootSignature(const DXRootSignature& RootSig);

        void SetConstantArray(UINT RootIndex, UINT NumConstants, const void* pConstants);
        void SetConstant(UINT RootIndex, UINT Offset, DXDWParam Val);
        void SetConstants(UINT RootIndex, DXDWParam X);
        void SetConstants(UINT RootIndex, DXDWParam X, DXDWParam Y);
        void SetConstants(UINT RootIndex, DXDWParam X, DXDWParam Y, DXDWParam Z);
        void SetConstants(UINT RootIndex, DXDWParam X, DXDWParam Y, DXDWParam Z, DXDWParam W);
        void SetConstantBuffer(UINT RootIndex, D3D12_GPU_VIRTUAL_ADDRESS CBV);
        void SetDynamicConstantBufferView(UINT RootIndex, size_t BufferSize, const void* BufferData);
        void SetDynamicSRV(UINT RootIndex, size_t BufferSize, const void* BufferData);
        void SetBufferSRV(UINT RootIndex, const DXGPUBuffer& SRV, UINT64 Offset = 0);
        void SetBufferUAV(UINT RootIndex, const DXGPUBuffer& UAV, UINT64 Offset = 0);
        void SetDescriptorTable(UINT RootIndex, D3D12_GPU_DESCRIPTOR_HANDLE FirstHandle);

        void SetDynamicDescriptor(UINT RootIndex, UINT Offset, D3D12_CPU_DESCRIPTOR_HANDLE Handle);
        void SetDynamicDescriptors(UINT RootIndex, UINT Offset, UINT Count, const D3D12_CPU_DESCRIPTOR_HANDLE Handles[]);
        void SetDynamicSampler(UINT RootIndex, UINT Offset, D3D12_CPU_DESCRIPTOR_HANDLE Handle);
        void SetDynamicSamplers(UINT RootIndex, UINT Offset, UINT Count, const D3D12_CPU_DESCRIPTOR_HANDLE Handles[]);

        void Dispatch(size_t GroupCountX = 1, size_t GroupCountY = 1, size_t GroupCountZ = 1);
        void Dispatch1D(size_t ThreadCountX, size_t GroupSizeX = 64);
        void Dispatch2D(size_t ThreadCountX, size_t ThreadCountY, size_t GroupSizeX = 8, size_t GroupSizeY = 8);
        void Dispatch3D(size_t ThreadCountX, size_t ThreadCountY, size_t ThreadCountZ, size_t GroupSizeX, size_t GroupSizeY, size_t GroupSizeZ);
        void DispatchIndirect(DXGPUBuffer& ArgumentBuffer, uint64_t ArgumentBufferOffset = 0);
        void ExecuteIndirect(DXCommandSignature& CommandSig, DXGPUBuffer& ArgumentBuffer, uint64_t ArgumentStartOffset = 0,
            uint32_t MaxCommands = 1, DXGPUBuffer* CommandCounterBuffer = nullptr, uint64_t CounterOffset = 0);

    private:
    };

    inline void DXCommandContext::FlushResourceBarriers(void)
    {
        if (m_NumBarriersToFlush > 0)
        {
            m_CommandList->ResourceBarrier(m_NumBarriersToFlush, m_ResourceBarrierBuffer);
            m_NumBarriersToFlush = 0;
        }
    }

    inline void DXGraphicsContext::SetViewportAndScissor(UINT x, UINT y, UINT w, UINT h)
    {
        SetViewport((float)x, (float)y, (float)w, (float)h);
        SetScissor(x, y, x + w, y + h);
    }

    inline void DXGraphicsContext::SetScissor(UINT left, UINT top, UINT right, UINT bottom)
    {
        SetScissor(CD3DX12_RECT(left, top, right, bottom));
    }

    inline void DXGraphicsContext::SetStencilRef(UINT ref)
    {
        m_CommandList->OMSetStencilRef(ref);
    }

    inline void DXGraphicsContext::SetBlendFactor(Color32 BlendFactor)
    {
        glm::vec4 data = Color::ToVec4(BlendFactor);
        m_CommandList->OMSetBlendFactor((FLOAT*)(&data.x));
    }

    inline void DXGraphicsContext::SetPrimitiveTopology(D3D12_PRIMITIVE_TOPOLOGY Topology)
    {
        m_CommandList->IASetPrimitiveTopology(Topology);
    }

    inline void DXComputeContext::SetConstantArray(UINT RootEntry, UINT NumConstants, const void* pConstants)
    {
        m_CommandList->SetComputeRoot32BitConstants(RootEntry, NumConstants, pConstants, 0);
    }

    inline void DXComputeContext::SetConstant(UINT RootEntry, UINT Offset, DXDWParam Val)
    {
        m_CommandList->SetComputeRoot32BitConstant(RootEntry, Val.Uint, Offset);
    }

    inline void DXComputeContext::SetConstants(UINT RootEntry, DXDWParam X)
    {
        m_CommandList->SetComputeRoot32BitConstant(RootEntry, X.Uint, 0);
    }

    inline void DXComputeContext::SetConstants(UINT RootEntry, DXDWParam X, DXDWParam Y)
    {
        m_CommandList->SetComputeRoot32BitConstant(RootEntry, X.Uint, 0);
        m_CommandList->SetComputeRoot32BitConstant(RootEntry, Y.Uint, 1);
    }

    inline void DXComputeContext::SetConstants(UINT RootEntry, DXDWParam X, DXDWParam Y, DXDWParam Z)
    {
        m_CommandList->SetComputeRoot32BitConstant(RootEntry, X.Uint, 0);
        m_CommandList->SetComputeRoot32BitConstant(RootEntry, Y.Uint, 1);
        m_CommandList->SetComputeRoot32BitConstant(RootEntry, Z.Uint, 2);
    }

    inline void DXComputeContext::SetConstants(UINT RootEntry, DXDWParam X, DXDWParam Y, DXDWParam Z, DXDWParam W)
    {
        m_CommandList->SetComputeRoot32BitConstant(RootEntry, X.Uint, 0);
        m_CommandList->SetComputeRoot32BitConstant(RootEntry, Y.Uint, 1);
        m_CommandList->SetComputeRoot32BitConstant(RootEntry, Z.Uint, 2);
        m_CommandList->SetComputeRoot32BitConstant(RootEntry, W.Uint, 3);
    }

    inline void DXGraphicsContext::SetConstantArray(UINT RootIndex, UINT NumConstants, const void* pConstants)
    {
        m_CommandList->SetGraphicsRoot32BitConstants(RootIndex, NumConstants, pConstants, 0);
    }

    inline void DXGraphicsContext::SetConstant(UINT RootEntry, UINT Offset, DXDWParam Val)
    {
        m_CommandList->SetGraphicsRoot32BitConstant(RootEntry, Val.Uint, Offset);
    }

    inline void DXGraphicsContext::SetConstants(UINT RootIndex, DXDWParam X)
    {
        m_CommandList->SetGraphicsRoot32BitConstant(RootIndex, X.Uint, 0);
    }

    inline void DXGraphicsContext::SetConstants(UINT RootIndex, DXDWParam X, DXDWParam Y)
    {
        m_CommandList->SetGraphicsRoot32BitConstant(RootIndex, X.Uint, 0);
        m_CommandList->SetGraphicsRoot32BitConstant(RootIndex, Y.Uint, 1);
    }

    inline void DXGraphicsContext::SetConstants(UINT RootIndex, DXDWParam X, DXDWParam Y, DXDWParam Z)
    {
        m_CommandList->SetGraphicsRoot32BitConstant(RootIndex, X.Uint, 0);
        m_CommandList->SetGraphicsRoot32BitConstant(RootIndex, Y.Uint, 1);
        m_CommandList->SetGraphicsRoot32BitConstant(RootIndex, Z.Uint, 2);
    }

    inline void DXGraphicsContext::SetConstants(UINT RootIndex, DXDWParam X, DXDWParam Y, DXDWParam Z, DXDWParam W)
    {
        m_CommandList->SetGraphicsRoot32BitConstant(RootIndex, X.Uint, 0);
        m_CommandList->SetGraphicsRoot32BitConstant(RootIndex, Y.Uint, 1);
        m_CommandList->SetGraphicsRoot32BitConstant(RootIndex, Z.Uint, 2);
        m_CommandList->SetGraphicsRoot32BitConstant(RootIndex, W.Uint, 3);
    }

    inline void DXComputeContext::SetConstantBuffer(UINT RootIndex, D3D12_GPU_VIRTUAL_ADDRESS CBV)
    {
        m_CommandList->SetComputeRootConstantBufferView(RootIndex, CBV);
    }

    inline void DXGraphicsContext::SetConstantBuffer(UINT RootIndex, D3D12_GPU_VIRTUAL_ADDRESS CBV)
    {
        m_CommandList->SetGraphicsRootConstantBufferView(RootIndex, CBV);
    }

    inline void DXGraphicsContext::SetDynamicConstantBufferView(UINT RootIndex, size_t BufferSize, const void* BufferData)
    {
        RS_ASSERT(BufferData != nullptr && Utils::IsAligned(BufferData, 16));
        DXDynAlloc cb = m_CpuLinearAllocator.Allocate(BufferSize);
        Utils::SIMDMemCopy(cb.DataPtr, BufferData, Utils::AlignUp(BufferSize, 16) >> 4);
        memcpy(cb.DataPtr, BufferData, BufferSize);
        m_CommandList->SetGraphicsRootConstantBufferView(RootIndex, cb.GpuAddress);
    }

    inline void DXComputeContext::SetDynamicConstantBufferView(UINT RootIndex, size_t BufferSize, const void* BufferData)
    {
        RS_ASSERT(BufferData != nullptr && Utils::IsAligned(BufferData, 16));
        DXDynAlloc cb = m_CpuLinearAllocator.Allocate(BufferSize);
        Utils::SIMDMemCopy(cb.DataPtr, BufferData, Utils::AlignUp(BufferSize, 16) >> 4);
        memcpy(cb.DataPtr, BufferData, BufferSize);
        m_CommandList->SetComputeRootConstantBufferView(RootIndex, cb.GpuAddress);
    }

    inline void DXGraphicsContext::SetDynamicVB(UINT Slot, size_t NumVertices, size_t VertexStride, const void* VertexData)
    {
        RS_ASSERT(VertexData != nullptr && Utils::IsAligned(VertexData, 16));

        size_t BufferSize = Utils::AlignUp(NumVertices * VertexStride, 16);
        DXDynAlloc vb = m_CpuLinearAllocator.Allocate(BufferSize);

        Utils::SIMDMemCopy(vb.DataPtr, VertexData, BufferSize >> 4);

        D3D12_VERTEX_BUFFER_VIEW VBView;
        VBView.BufferLocation = vb.GpuAddress;
        VBView.SizeInBytes = (UINT)BufferSize;
        VBView.StrideInBytes = (UINT)VertexStride;

        m_CommandList->IASetVertexBuffers(Slot, 1, &VBView);
    }

    inline void DXGraphicsContext::SetDynamicIB(size_t IndexCount, const uint16_t* IndexData)
    {
        RS_ASSERT(IndexData != nullptr);
        //RS_ASSERT(IndexData != nullptr && Math::IsAligned(IndexData, 16));

        size_t BufferSize = Utils::AlignUp(IndexCount * sizeof(uint16_t), 16);
        DXDynAlloc ib = m_CpuLinearAllocator.Allocate(BufferSize);

        Utils::SIMDMemCopy(ib.DataPtr, IndexData, BufferSize >> 4);

        D3D12_INDEX_BUFFER_VIEW IBView;
        IBView.BufferLocation = ib.GpuAddress;
        IBView.SizeInBytes = (UINT)(IndexCount * sizeof(uint16_t));
        IBView.Format = DXGI_FORMAT_R16_UINT;

        m_CommandList->IASetIndexBuffer(&IBView);
    }

    inline void DXGraphicsContext::SetDynamicSRV(UINT RootIndex, size_t BufferSize, const void* BufferData)
    {
        RS_ASSERT(BufferData != nullptr && Utils::IsAligned(BufferData, 16));
        DXDynAlloc cb = m_CpuLinearAllocator.Allocate(BufferSize);
        Utils::SIMDMemCopy(cb.DataPtr, BufferData, Utils::AlignUp(BufferSize, 16) >> 4);
        m_CommandList->SetGraphicsRootShaderResourceView(RootIndex, cb.GpuAddress);
    }

    inline void DXComputeContext::SetDynamicSRV(UINT RootIndex, size_t BufferSize, const void* BufferData)
    {
        RS_ASSERT(BufferData != nullptr && Utils::IsAligned(BufferData, 16));
        DXDynAlloc cb = m_CpuLinearAllocator.Allocate(BufferSize);
        Utils::SIMDMemCopy(cb.DataPtr, BufferData, Utils::AlignUp(BufferSize, 16) >> 4);
        m_CommandList->SetComputeRootShaderResourceView(RootIndex, cb.GpuAddress);
    }

    inline void DXGraphicsContext::SetBufferSRV(UINT RootIndex, const DXGPUBuffer& SRV, UINT64 Offset)
    {
        RS_ASSERT(m_ExplicitStates || (SRV.m_UsageState & (D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)) != 0);
        m_CommandList->SetGraphicsRootShaderResourceView(RootIndex, SRV.GetGpuVirtualAddress() + Offset);
    }

    inline void DXComputeContext::SetBufferSRV(UINT RootIndex, const DXGPUBuffer& SRV, UINT64 Offset)
    {
        RS_ASSERT(m_ExplicitStates || (SRV.m_UsageState & D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE) != 0);
        m_CommandList->SetComputeRootShaderResourceView(RootIndex, SRV.GetGpuVirtualAddress() + Offset);
    }

    inline void DXGraphicsContext::SetBufferUAV(UINT RootIndex, const DXGPUBuffer& UAV, UINT64 Offset)
    {
        RS_ASSERT(m_ExplicitStates || (UAV.m_UsageState & D3D12_RESOURCE_STATE_UNORDERED_ACCESS) != 0);
        m_CommandList->SetGraphicsRootUnorderedAccessView(RootIndex, UAV.GetGpuVirtualAddress() + Offset);
    }

    inline void DXComputeContext::SetBufferUAV(UINT RootIndex, const DXGPUBuffer& UAV, UINT64 Offset)
    {
        RS_ASSERT(m_ExplicitStates || (UAV.m_UsageState & D3D12_RESOURCE_STATE_UNORDERED_ACCESS) != 0);
        m_CommandList->SetComputeRootUnorderedAccessView(RootIndex, UAV.GetGpuVirtualAddress() + Offset);
    }

    inline void DXComputeContext::Dispatch1D(size_t ThreadCountX, size_t GroupSizeX)
    {
        Dispatch(Utils::DivideByMultiple(ThreadCountX, GroupSizeX), 1, 1);
    }

    inline void DXComputeContext::Dispatch2D(size_t ThreadCountX, size_t ThreadCountY, size_t GroupSizeX, size_t GroupSizeY)
    {
        Dispatch(
            Utils::DivideByMultiple(ThreadCountX, GroupSizeX),
            Utils::DivideByMultiple(ThreadCountY, GroupSizeY), 1);
    }

    inline void DXComputeContext::Dispatch3D(size_t ThreadCountX, size_t ThreadCountY, size_t ThreadCountZ, size_t GroupSizeX, size_t GroupSizeY, size_t GroupSizeZ)
    {
        Dispatch(
            Utils::DivideByMultiple(ThreadCountX, GroupSizeX),
            Utils::DivideByMultiple(ThreadCountY, GroupSizeY),
            Utils::DivideByMultiple(ThreadCountZ, GroupSizeZ));
    }

    inline void DXCommandContext::SetDescriptorHeap(D3D12_DESCRIPTOR_HEAP_TYPE Type, ID3D12DescriptorHeap* HeapPtr)
    {
        if (m_CurrentDescriptorHeaps[Type] != HeapPtr)
        {
            m_CurrentDescriptorHeaps[Type] = HeapPtr;
            BindDescriptorHeaps();
        }
    }

    inline void DXCommandContext::SetDescriptorHeaps(UINT HeapCount, D3D12_DESCRIPTOR_HEAP_TYPE Type[], ID3D12DescriptorHeap* HeapPtrs[])
    {
        bool AnyChanged = false;

        for (UINT i = 0; i < HeapCount; ++i)
        {
            if (m_CurrentDescriptorHeaps[Type[i]] != HeapPtrs[i])
            {
                m_CurrentDescriptorHeaps[Type[i]] = HeapPtrs[i];
                AnyChanged = true;
            }
        }

        if (AnyChanged)
            BindDescriptorHeaps();
    }

    inline void DXCommandContext::SetPredication(ID3D12Resource* Buffer, UINT64 BufferOffset, D3D12_PREDICATION_OP Op)
    {
        m_CommandList->SetPredication(Buffer, BufferOffset, Op);
    }

    inline void DXGraphicsContext::SetDynamicDescriptor(UINT RootIndex, UINT Offset, D3D12_CPU_DESCRIPTOR_HANDLE Handle)
    {
        SetDynamicDescriptors(RootIndex, Offset, 1, &Handle);
    }

    inline void DXComputeContext::SetDynamicDescriptor(UINT RootIndex, UINT Offset, D3D12_CPU_DESCRIPTOR_HANDLE Handle)
    {
        SetDynamicDescriptors(RootIndex, Offset, 1, &Handle);
    }

    inline void DXGraphicsContext::SetDynamicSampler(UINT RootIndex, UINT Offset, D3D12_CPU_DESCRIPTOR_HANDLE Handle)
    {
        SetDynamicSamplers(RootIndex, Offset, 1, &Handle);
    }

    inline void DXComputeContext::SetDynamicSampler(UINT RootIndex, UINT Offset, D3D12_CPU_DESCRIPTOR_HANDLE Handle)
    {
        SetDynamicSamplers(RootIndex, Offset, 1, &Handle);
    }

    inline void DXGraphicsContext::SetDescriptorTable(UINT RootIndex, D3D12_GPU_DESCRIPTOR_HANDLE FirstHandle)
    {
        m_CommandList->SetGraphicsRootDescriptorTable(RootIndex, FirstHandle);
    }

    inline void DXComputeContext::SetDescriptorTable(UINT RootIndex, D3D12_GPU_DESCRIPTOR_HANDLE FirstHandle)
    {
        m_CommandList->SetComputeRootDescriptorTable(RootIndex, FirstHandle);
    }

    inline void DXGraphicsContext::SetIndexBuffer(const D3D12_INDEX_BUFFER_VIEW& IBView)
    {
        m_CommandList->IASetIndexBuffer(&IBView);
    }

    inline void DXGraphicsContext::SetVertexBuffer(UINT Slot, const D3D12_VERTEX_BUFFER_VIEW& VBView)
    {
        SetVertexBuffers(Slot, 1, &VBView);
    }

    inline void DXGraphicsContext::SetVertexBuffers(UINT StartSlot, UINT Count, const D3D12_VERTEX_BUFFER_VIEW VBViews[])
    {
        m_CommandList->IASetVertexBuffers(StartSlot, Count, VBViews);
    }

    inline void DXGraphicsContext::Draw(UINT VertexCount, UINT VertexStartOffset)
    {
        DrawInstanced(VertexCount, 1, VertexStartOffset, 0);
    }

    inline void DXGraphicsContext::DrawIndexed(UINT IndexCount, UINT StartIndexLocation, INT BaseVertexLocation)
    {
        DrawIndexedInstanced(IndexCount, 1, StartIndexLocation, BaseVertexLocation, 0);
    }

    inline void DXGraphicsContext::DrawIndirect(DXGPUBuffer& ArgumentBuffer, uint64_t ArgumentBufferOffset)
    {
        ExecuteIndirect(DXRenderCore::DrawIndirectCommandSignature, ArgumentBuffer, ArgumentBufferOffset);
    }

    inline void DXComputeContext::DispatchIndirect(DXGPUBuffer& ArgumentBuffer, uint64_t ArgumentBufferOffset)
    {
        ExecuteIndirect(DXRenderCore::DispatchIndirectCommandSignature, ArgumentBuffer, ArgumentBufferOffset);
    }

    inline void DXCommandContext::CopyBuffer(DXGPUResource& Dest, DXGPUResource& Src)
    {
        TransitionResource(Dest, D3D12_RESOURCE_STATE_COPY_DEST);
        TransitionResource(Src, D3D12_RESOURCE_STATE_COPY_SOURCE);
        FlushResourceBarriers();
        m_CommandList->CopyResource(Dest.GetResource(), Src.GetResource());
    }

    inline void DXCommandContext::CopyBufferRegion(DXGPUResource& Dest, size_t DestOffset, DXGPUResource& Src, size_t SrcOffset, size_t NumBytes)
    {
        TransitionResource(Dest, D3D12_RESOURCE_STATE_COPY_DEST);
        //TransitionResource(Src, D3D12_RESOURCE_STATE_COPY_SOURCE);
        FlushResourceBarriers();
        m_CommandList->CopyBufferRegion(Dest.GetResource(), DestOffset, Src.GetResource(), SrcOffset, NumBytes);
    }

    inline void DXCommandContext::CopyCounter(DXGPUResource& Dest, size_t DestOffset, DXStructuredBuffer& Src)
    {
        TransitionResource(Dest, D3D12_RESOURCE_STATE_COPY_DEST);
        TransitionResource(Src.GetCounterBuffer(), D3D12_RESOURCE_STATE_COPY_SOURCE);
        FlushResourceBarriers();
        m_CommandList->CopyBufferRegion(Dest.GetResource(), DestOffset, Src.GetCounterBuffer().GetResource(), 0, 4);
    }

    inline void DXCommandContext::CopyTextureRegion(DXGPUResource& Dest, UINT x, UINT y, UINT z, DXGPUResource& Source, RECT& Rect)
    {
        TransitionResource(Dest, D3D12_RESOURCE_STATE_COPY_DEST);
        TransitionResource(Source, D3D12_RESOURCE_STATE_COPY_SOURCE);
        FlushResourceBarriers();

        D3D12_TEXTURE_COPY_LOCATION destLoc = CD3DX12_TEXTURE_COPY_LOCATION(Dest.GetResource(), 0);
        D3D12_TEXTURE_COPY_LOCATION srcLoc = CD3DX12_TEXTURE_COPY_LOCATION(Source.GetResource(), 0);

        D3D12_BOX box = {};
        box.back = 1;
        box.left = Rect.left;
        box.right = Rect.right;
        box.top = Rect.top;
        box.bottom = Rect.bottom;

        m_CommandList->CopyTextureRegion(&destLoc, x, y, z, &srcLoc, &box);
    }

    inline void DXCommandContext::ResetCounter(DXStructuredBuffer& Buf, uint32_t Value)
    {
        FillBuffer(Buf.GetCounterBuffer(), 0, Value, sizeof(uint32_t));
        TransitionResource(Buf.GetCounterBuffer(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    }

    inline void DXCommandContext::InsertTimeStamp(ID3D12QueryHeap* pQueryHeap, uint32_t QueryIdx)
    {
        m_CommandList->EndQuery(pQueryHeap, D3D12_QUERY_TYPE_TIMESTAMP, QueryIdx);
    }

    inline void DXCommandContext::ResolveTimeStamps(ID3D12Resource* pReadbackHeap, ID3D12QueryHeap* pQueryHeap, uint32_t NumQueries)
    {
        m_CommandList->ResolveQueryData(pQueryHeap, D3D12_QUERY_TYPE_TIMESTAMP, 0, NumQueries, pReadbackHeap, 0);
    }

    inline void DXCommandContext::BeginEvent(const char* pLabel)
    {
        PIXBeginEvent(Utils::ToWString(pLabel ? pLabel : "Unnamed Event").c_str());
    }

    inline void DXCommandContext::EndEvent()
    {
        PIXEndEvent();
    }
}

