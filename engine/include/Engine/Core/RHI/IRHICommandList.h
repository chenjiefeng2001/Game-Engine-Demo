#pragma once

/**
 * @file IRHICommandList.h
 * @brief RHI 命令列表抽象 — 录制渲染命令到缓冲，延迟执行
 *
 * 设计理念：
 *   - 取代 OpenGL 立即模式：命令记录在内存中，由 RHICommandQueue::Execute() 统一提交
 *   - 多线程友好：每个工作线程可持有独立的 CommandList 同时录制
 *   - 适配 JobSystem：SceneRenderer 生成 RenderCommand → 多个 worker 并行录制
 *   - PSO 绑定：消除散件的 glEnable/glBlendFunc 调用
 *
 * 生命周期：
 *   1. device->CreateCommandList() → 获取 CommandList
 *   2. Begin() → 开始录制
 *   3. SetPipelineState / SetVertexBuffers / DrawIndexed ... → 录制
 *   4. End() → 结束录制
 *   5. queue->ExecuteCommandLists({list}) → 提交到 GPU
 */

#include "Engine/Core/RHI/RHITypes.h"
#include "Engine/Core/RHI/GPUMemoryBlock.h"
#include "Engine/Core/RHI/GPUAllocation.h"

namespace Engine {
namespace RHI {

    // 前向声明
    class IRHIPipelineState;
    class IRHIBuffer;
    class IRHITexture;

    // ============================================================
    // 视口 / 裁剪矩形
    // ============================================================
    struct Viewport {
        float x, y, width, height;
        float minDepth = 0.0f;
        float maxDepth = 1.0f;
    };

    struct Rect {
        int32 x, y, width, height;
    };

    // ============================================================
    // 资源屏障描述符
    // ============================================================
    struct ResourceBarrierDesc {
        enum class Type : uint8 {
            Transition,   ///< 资源布局转换
            UAV,          ///< UAV 同步
            Aliasing,     ///< 别名内存同步
        };

        Type          type        = Type::Transition;
        IRHIBuffer*   buffer      = nullptr;    ///< 或 nullptr 表示纹理
        IRHITexture*  texture     = nullptr;
        ResourceState stateBefore = ResourceState::Undefined;
        ResourceState stateAfter  = ResourceState::Undefined;
    };

    // ============================================================
    // 渲染作用域描述符
    // ============================================================
    /** 一次 BeginRendering / EndRendering 之间要写入的附件。
     *
     * 此前 IRHICommandList 完全没有渲染作用域的概念，导致 Vulkan 侧无法表达
     * 「打开渲染目标 → 绘制 → 关闭」：离屏三角形测试因此只能绕过命令列表、
     * 直接录制裸 Vulkan 命令。补充本契约后，命令列表本身即可拥有该能力。
     */
    struct RenderTargetDesc {
        static constexpr uint32 kMaxColorAttachments = 4;

        IRHITexture* color[kMaxColorAttachments] = { nullptr, nullptr, nullptr, nullptr };
        uint32        colorCount = 0;
        IRHITexture*  depth       = nullptr;

        float clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
        bool  clear         = true;   ///< false 则保留附件原有内容（loadOp = LOAD）
        /** 深度清除值，默认 1.0（Vulkan 约定中 1.0 为最远）。
         *  此前该字段根本不存在，深度附件的 clearValue.depthStencil 保持零初始化，
         *  于是深度总被清成 0.0；而 Less 系列的比较会把所有 z>0 的片元判为失败 ——
         *  深度测试形同虚设，渲染结果只剩颜色清除。 */
        float depthClearValue = 1.0f;
    };

    // ============================================================
    // IRHICommandList — 命令录制接口
    // ============================================================
    class IRHICommandList {
    public:
        virtual ~IRHICommandList() = default;

        // ── 录制周期 ──

        /** 开始录制命令 */
        virtual void Begin() = 0;

/** 结束录制（之后不可再录制） */
      virtual void End() = 0;

      /**
       * @brief 提交已录制的命令
       *
       * 此前命令列表**无法自行提交**：VulkanSwapChain::Present() 顺手把调用方录好的
       * 命令缓冲提交了，提交语义被藏在「呈现」里。于是离屏或无窗口的场景根本没有
       * 提交入口，调用方也无法知道一帧何时真正进入 GPU。
       *
       * 默认空实现：其它后端尚未提供提交入口，不应因此无法编译。
       */
      virtual void Submit() {}

        /** 重置命令列表以重新录制（重新回到 Begin 前的状态） */
        virtual void Reset() = 0;

        // ── 渲染作用域 ──

        /**
         * @brief 打开渲染作用域，声明本段绘制写入哪些附件
         *
         * **默认实现为空操作**：立即模式后端（OpenGL）没有作用域概念，这正是
         * 正确默认值。因此新增本方法不会破坏任何既有后端实现。
         *
         * 需要作用域的后端（Vulkan / D3D12）必须覆盖，并在 BeginRendering 与
         * EndRendering 之间保证作用域成对。未覆盖的后端调用本方法不会有任何效果，
         * 调用方不应据此假定发生了作用域切换。
         */
        virtual void BeginRendering(const RenderTargetDesc& /*desc*/) {}

        /** 关闭渲染作用域。与 BeginRendering 成对。 */
        virtual void EndRendering() {}

        /**
         * @brief 绑定原生帧缓冲（后端特定句柄，OpenGL 为 GLuint FBO）
         *
         * 默认空操作：仅 OpenGL 等即时模式后端覆盖，用于在 RenderGraph
         * 执行 Pass 前绑定目标 FBO，确保绘制命令进入正确的离屏缓冲。
         */
        virtual void BindNativeFramebuffer(uintptr_t /*nativeHandle*/) {}

        /**
         * @brief 将多重采样纹理解析到单采样纹理（9.281）
         *
         * 默认空实现：无多重采样概念或未提供解析路径的后端不改即可。
         * 两纹理须同尺寸；GL46 以 BlitFramebuffer 实现。
         */
        virtual void ResolveTexture(IRHITexture* /*source*/,
                                    IRHITexture* /*destination*/) {}

        // ── 管线状态 ──

        /**
         * @brief 设置渲染管线状态对象
         *
         * 所有 blende / depth / rasterizer 状态由 PSO 一元化锁定。
         * OpenGL 后端在此使用影子状态追踪器避免冗余 GL 调用。
         */
        virtual void SetPipelineState(IRHIPipelineState* pso) = 0;

        // ── 几何体 ──

        /** 设置顶点缓冲（按槽位） */
        virtual void SetVertexBuffer(uint32 slot, IRHIBuffer* buffer,
                                     uint32 stride, uint32 offset = 0) = 0;

        /** 设置索引缓冲 */
        virtual void SetIndexBuffer(IRHIBuffer* buffer,
                                    uint32 offset = 0) = 0;

        /** 设置图元拓扑 */
        virtual void SetPrimitiveTopology(PrimitiveTopology topology) = 0;

        // ── 绘制 ──

        /** 绘制索引几何体 */
        virtual void DrawIndexed(uint32 indexCount,
                                 uint32 startIndex = 0,
                                 uint32 baseVertex = 0) = 0;

        /** 绘制未索引几何体 */
        virtual void Draw(uint32 vertexCount,
                          uint32 startVertex = 0) = 0;

        /**
         * @brief 实例化索引绘制（9.314）
         *
         * 默认空实现：不支持的后端不改即可。着色器经 gl_InstanceID /
         * SV_InstanceID / gl_InstanceIndex 区分实例。
         */
        virtual void DrawIndexedInstanced(uint32 indexCount,
                                          uint32 instanceCount,
                                          uint32 startIndex = 0,
                                          uint32 baseVertex = 0,
                                          uint32 startInstance = 0) {
            (void)indexCount; (void)instanceCount; (void)startIndex;
            (void)baseVertex; (void)startInstance;
        }

        /** 间接绘制（参数从 GPU 缓冲读取） */
        virtual void DrawIndexedIndirect(IRHIBuffer* argsBuffer,
                                         uint32 offset = 0) = 0;

        // ── 视口 / 裁剪 ──

        virtual void SetViewport(const Viewport& vp) = 0;
        virtual void SetScissorRect(const Rect& rect) = 0;

        // ── 同步 ──

        /**
         * @brief 插入资源屏障
         *
         * 多线程录制场景下，渲染层通过 RenderGraph 自动推导屏障，
         * IRHICommandList 仅负责接收和提交。
         */
        virtual void ResourceBarrier(uint32 count,
                                     const ResourceBarrierDesc* barriers) = 0;

        /**
         * @brief 派发 Compute Shader
         */
        virtual void Dispatch(uint32_t groupX = 1, uint32_t groupY = 1, uint32_t groupZ = 1) = 0;

        /**
         * @brief 绑定 UAV / SSBO 到 Compute Shader
         */
        virtual void SetUnorderedAccess(uint32 slot, IRHIBuffer* buffer) = 0;

        /**
         * @brief 绑定 SSBO 到 Graphics Shader（9.319；默认空实现）
         *
         * 供需要直接读取 GPU 数据缓冲的图形管线使用（例如 GPU 粒子：
         * billboard 顶点着色器按 gl_InstanceID 索引粒子数组）。GL46
         * 立即以 glBindBufferBase(GL_SHADER_STORAGE_BUFFER, slot, ...) 绑定；
         * 其它后端可在引入图形存储描述符时再实现。
         */
        virtual void SetGraphicsStorageBuffer(uint32 /*slot*/,
                                              IRHIBuffer* /*buffer*/) {}

        // ── Compute Shader Uniforms ──

        /**
         * @brief 设置计算着色器的 float uniform
         * @param name   uniform 名称
         * @param value  float 值
         */
        virtual void SetComputeFloat(const char* name, float value) { (void)name; (void)value; }

        /**
         * @brief 设置计算着色器的 vec3 uniform
         */
        virtual void SetComputeVec3(const char* name, float x, float y, float z) {
            (void)name; (void)x; (void)y; (void)z;
        }

        /**
         * @brief 设置计算着色器的 int/uint uniform
         */
        virtual void SetComputeInt(const char* name, int32_t value) { (void)name; (void)value; }

        /** 设置计算着色器 mat4 uniform（列主序 16 floats，9.331）。
         *  默认空实现；GL46 立即写 glUniformMatrix4fv（程序已由
         *  SetPipelineState 绑定），并缓存供 Dispatch 重放。 */
        virtual void SetComputeMat4(const char* name,
                                    const float* columnMajor16) {
            (void)name; (void)columnMajor16;
        }

        /**
         * @brief 设置图形着色器 float uniform（9.246 起；默认空实现）
         *
         * 与 SetCompute* 对偶：值由后端在绘制时写入当前图形程序。
         * 后端基类之外的命令列表默认无操作。
         */
        virtual void SetGraphicsFloat(const char* name, float value) { (void)name; (void)value; }

        /** @brief 设置图形着色器 vec2 uniform */
        virtual void SetGraphicsVec2(const char* name, float x, float y) {
            (void)name; (void)x; (void)y;
        }

        /** @brief 设置图形着色器 vec3 uniform */
        virtual void SetGraphicsVec3(const char* name, float x, float y, float z) {
            (void)name; (void)x; (void)y; (void)z;
        }

        /** @brief 设置图形着色器 int uniform */
        virtual void SetGraphicsInt(const char* name, int32_t value) { (void)name; (void)value; }

        /** @brief 设置图形着色器 mat4 uniform（列主序 16 floats） */
        virtual void SetGraphicsMat4(const char* name, const float* columnMajor16) {
            (void)name; (void)columnMajor16;
        }

        // ── 描述符绑定 ──

        /**
         * @brief 绑定常量/Uniform Buffer（动态偏移）
         *
         * @param set      Descriptor set index
         * @param binding  Binding 槽位
         * @param buffer   GPU buffer
         * @param offset   动态偏移（用于 Dynamic UBO 切换材质参数）
         * @param size     数据大小（字节）
         */
        virtual void SetConstantBuffer(uint32 set, uint32 binding,
                                       IRHIBuffer* buffer,
                                       uint64_t offset = 0,
                                       uint64_t size = 0) = 0;

        /**
         * @brief 绑定纹理（Sampled Image）
         */
        virtual void SetShaderResource(uint32 set, uint32 binding,
                                       IRHITexture* texture) = 0;

        // ── GPU 时间戳（Phase 0 Benchmark Baseline，见 docs/GPU-Physics-v3.0）──

        /// 无效时间戳槽位索引
        static constexpr uint32_t kInvalidTimestamp = 0xFFFFFFFFu;

        /**
         * @brief 在命令流当前位置记录一个 GPU 时间戳
         * @return 槽位索引（供 ResolveTimestampSpan 使用）；后端不支持或未在录制期返回 kInvalidTimestamp
         */
        virtual uint32_t WriteTimestamp() { return kInvalidTimestamp; }

        /**
         * @brief 解析 [beginIdx, endIdx] 两时间戳之间的 GPU 耗时
         * @note  必须在 GPU 完成对应命令之后调用（WaitIdle 或 fence 已 signal）
         * @return false 表示后端不支持或槽位无效
         */
        virtual bool ResolveTimestampSpan(uint32 beginIdx, uint32 endIdx, double& outMs) {
            (void)beginIdx; (void)endIdx; (void)outMs;
            return false;
        }

        /**
         * @brief 重置时间戳环（复用查询对象，不释放资源）
         * @note  必须在 GPU 完成所有已记录时间戳之后调用
         */
        virtual void ResetTimestamps() {}

        // ── 查询 ──

        /** 获取命令列表类型（Direct / Bundle / Compute / Transfer） */
        virtual CommandListType GetType() const noexcept = 0;
    };

} // namespace RHI
} // namespace Engine
