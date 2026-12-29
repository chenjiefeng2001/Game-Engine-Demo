#pragma once
#include <memory>
#include <vector>
#include <cstdint>
#include <string>
#include "Engine/Types.h"
#include "Engine/Core/ViewMode.h"
#include "Engine/Core/RHI/MathTypes.h"
#include "Engine/Core/BufferVisualization.h"
#include "Engine/Core/LightingDebug.h"
#include "Engine/Core/GeometryDebug.h"
#include "Engine/Core/PostProcessingDebug.h"
#include "Engine/Core/TextureDebug.h"
#include "Engine/Core/HelperToggles.h"

namespace Engine {
	class VertexArray;
	namespace RHI { class IRHIVertexArray; }

	/// 单帧 GPU Pass 时间戳记录
	struct GPUTimestampRecord {
		std::string passName;
		uint64      beginTimestamp = 0; // 纳秒
		uint64      endTimestamp   = 0; // 纳秒
		float       elapsedMs      = 0.0f;
	};

	/// GPU 时间戳查询结果（一帧内所有 Pass）
	struct GPUProfileFrame {
		static constexpr uint32 kMaxPasses = 32;
		GPUTimestampRecord passes[kMaxPasses];
		uint32             passCount = 0;
		/// 获取特定 Pass 的耗时 (ms)
		float GetPassMs(const std::string& name) const {
			for (uint32 i = 0; i < passCount; ++i)
				if (passes[i].passName == name) return passes[i].elapsedMs;
			return 0.0f;
		}
		/// 总 GPU 耗时 (ms)
		float GetTotalMs() const {
			float total = 0.0f;
			for (uint32 i = 0; i < passCount; ++i)
				total += passes[i].elapsedMs;
			return total;
		}
	};

	class IRenderContext {
	public:
		virtual ~IRenderContext() = default;

		virtual void Init() = 0;
		virtual void ClearColor(float r, float g, float b, float a) = 0;
		virtual void SwapBuffers() = 0;
		virtual void DrawIndexed(const std::shared_ptr<VertexArray>& va) = 0;

		/// Draw a sub-range of the bound index buffer (index units, GL semantics).
		virtual void DrawIndexedRange(const std::shared_ptr<VertexArray>& va,
		                              uint32 firstIndex, uint32 indexCount) {
			(void)firstIndex; (void)indexCount;
			DrawIndexed(va);
		}

		/**
		 * @brief Whether this context implements real instanced drawing (9.317).
		 *
		 * Batch paths (MeshRenderer) only collapse repeated draws into one
		 * instanced call when this is true; otherwise they keep one draw per
		 * object.
		 */
		virtual bool SupportsInstancedDrawing() const { return false; }

		/** Feed per-instance model matrices consumed by the instanced shader
		 *  (column-major Mat4 array, binding 6 for the GL backend). */
		virtual void SetInstanceTransforms(const Mat4* /*matrices*/,
		                                   uint32 /*count*/) {}

		/** Per-instance entity IDs for the Object-ID pick pass (binding 7).
		 *  Contexts reporting SupportsInstancedDrawing() must implement the
		 *  auxiliary streams too; defaults are honest no-ops. */
		virtual void SetInstanceEntityIds(const int32* /*ids*/,
		                                  uint32 /*count*/) {}

		/** Per-instance previous models for the velocity pass (binding 8). */
		virtual void SetPrevInstanceTransforms(const Mat4* /*matrices*/,
		                                       uint32 /*count*/) {}

		/** Draw the whole index buffer once per instance. */
		virtual void DrawIndexedInstanced(const std::shared_ptr<VertexArray>& va,
		                                  uint32 instanceCount) {
			for (uint32 i = 0; i < instanceCount; ++i) DrawIndexed(va);
		}

		/** Instanced draw of an index sub-range (index units, GL semantics). */
		virtual void DrawIndexedInstancedRange(const std::shared_ptr<VertexArray>& va,
		                                       uint32 firstIndex, uint32 indexCount,
		                                       uint32 instanceCount) {
			for (uint32 i = 0; i < instanceCount; ++i)
				DrawIndexedRange(va, firstIndex, indexCount);
		}

		/**
		 * @brief 使用 RHI 顶点数组绘制索引网格
		 * @param va RHI 顶点数组（不依赖 OpenGL 具体类型）
		 */
		virtual void DrawIndexed_RHI(const std::shared_ptr<RHI::IRHIVertexArray>& va) = 0;

		virtual void OnResize(int32 width, int32 height) = 0;

		// ── 统计 ──
		/** 获取并重置本帧的 DrawCall 次数 */
		virtual uint32 GetAndResetDrawCallCount() { return 0; }

		/**
		 * @brief Frame draw-call budget (0 = unlimited). Callers should call
		 *        TryConsumeDrawCall() before submitting a counted draw and skip
		 *        the submission when it returns false.
		 */
		virtual void SetDrawCallLimit(uint32 limit) { m_DrawCallLimit = limit; }
		virtual uint32 GetDrawCallLimit() const { return m_DrawCallLimit; }
		virtual uint32 GetDroppedDrawCalls() const { return m_DroppedDrawCalls; }
		virtual bool TryConsumeDrawCall() {
			if (m_DrawCallLimit > 0 && GetDrawCallCount() >= m_DrawCallLimit) {
				++m_DroppedDrawCalls;
				return false;
			}
			AddDrawCalls(1);
			return true;
		}

		/**
		 * @brief Non-destructive read of the current frame's DrawCall counter.
		 *        Observation only: it must never clear the counter, because the
		 *        in-engine HUD owns the destructive read.
		 */
		virtual uint32 GetDrawCallCount() const { return 0; }

		/**
		 * @brief Non-destructive read of the current frame's submitted vertex
		 *        counter. Like GetDrawCallCount(), it never clears the counter;
		 *        the in-engine HUD owns the destructive read.
		 */
		virtual uint32 GetVertexCount() const { return 0; }

		/**
		 * @brief Non-destructive read of the current frame's submitted triangle
		 *        counter. Only indexed TriangleList draws are counted, which is
		 *        the same number the in-engine performance window reports.
		 */
		virtual uint32 GetTriangleCount() const { return 0; }

		/**
		 * @brief Report submissions that bypass DrawIndexed() (primitive/sprite
		 *        batches own their VAO/EBO). Keeps the frame draw-call counter a
		 *        single authoritative number for HUD and tests.
		 */
		virtual void AddDrawCalls(uint32 count) { (void)count; }
		/** 获取并重置本帧的顶点计数 */
		virtual uint32 GetAndResetVertexCount() { return 0; }

		/** 获取并重置本帧的三角形/索引计数 */
		virtual uint32 GetAndResetTriangleCount() { return 0; }

		// ── GPU 时间戳查询 ──
		/**
		 * @brief 开始一个 GPU Pass 时间戳查询
		 * @param passName Pass 名称标识
		 * @param queryIndex 返回分配的查询索引 (0 ~ kMaxPasses-1)，-1 表示失败
		 */
		virtual int32 BeginGPUPass(const std::string& passName) { (void)passName; return -1; }

		/** 结束一个 GPU Pass 时间戳查询 */
		virtual void EndGPUPass(int32 queryIndex) { (void)queryIndex; }

		/**
		 * @brief 获取本帧 GPU Profiler 结果
		 * @param[out] outFrame 填充结果
		 * @return 是否有有效数据
		 */
		virtual bool GetGPUProfileFrame(GPUProfileFrame& outFrame) {
			(void)outFrame;
			return false;
		}

		// ── 渲染模式切换 ──
		/** 设置当前渲染调试模式 */
		virtual void SetViewMode(ViewMode mode) { m_ViewMode = mode; }
		/** 获取当前渲染调试模式 */
		virtual ViewMode GetViewMode() const { return m_ViewMode; }
		/** 将当前 view mode 绑定为 shader uniform（在所有渲染前调用） */
		virtual void BindViewModeUniform(const class Shader* shader) { (void)shader; }

		// ── 缓冲区可视化 ──
		/** 获取当前帧的缓冲区可视化数据（纹理句柄等） */
		virtual bool GetBufferVisData(BufferVisFrameData& outData) {
			(void)outData;
			return false;
		}

		/**
		 * True when this renderer actually provides data for the requested
		 * buffer-visualization mode (e.g. ReadDepthBuffer for Depth). UI panels
		 * use this instead of listing modes that can only say "not available".
		 */
		virtual bool SupportsBufferVisMode(BufferVisMode mode) const {
			(void)mode;
			return false;
		}

		/** 读取深度缓冲区像素（线性化后的 float 深度值，用于 UI 显示） */
		virtual bool ReadDepthBuffer(std::vector<float>& outDepth, int32& outW, int32& outH) {
			(void)outDepth; (void)outW; (void)outH;
			return false;
		}

		// ── 光照与阴影调试 ──
		/** 获取当前光照调试数据（包含开关状态和光源列表） */
		virtual LightingDebugFrameData* GetLightingDebugData() { return nullptr; }

		// ── 几何体与空间管理调试 ──
		/** 获取当前几何体与空间管理调试数据 */
		virtual GeometryDebugFrameData* GetGeometryDebugData() { return nullptr; }

		// ── 后期处理调试 ──
		/** 获取当前后期处理调试数据（包含所有后期开关和参数） */
		virtual PostProcessingDebugFrameData* GetPostProcessingDebugData() { return nullptr; }

		// ── 纹理与资源调试 ──
		/** 获取当前纹理调试数据 */
		virtual TextureDebugFrameData* GetTextureDebugData() { return nullptr; }

		/**
		 * True only when a renderer both populates TextureDebugFrameData and
		 * consumes its debug tool flags (mipmap colors/checker/streaming).
		 * UI panels use this to avoid exposing no-op checkboxes.
		 */
		virtual bool HasTextureDebugConsumer() const { return false; }

		// ── 常用调试开关 ──
		/** 获取常用调试开关数据 */
		virtual HelperTogglesFrameData* GetHelperTogglesData() { return nullptr; }

		// ── GPU 显存统计（可选重写） ──
		/** 获取已创建的纹理总显存 (bytes) */
		virtual uint64 GetTextureVRAMBytes() const { return 0; }
		/** 获取已创建的缓冲总显存 (bytes) */
		virtual uint64 GetBufferVRAMBytes() const { return 0; }

		// ── 截屏（崩溃预捕获） ──
		/**
		 * @brief 捕获当前帧缓冲区像素
		 * @param[out] outWidth  帧宽度
		 * @param[out] outHeight 帧高度
		 * @param[out] outPixels RGB888 像素数据
		 * @return 是否成功
		 */
		virtual bool CaptureFrameBuffer(int32& outWidth, int32& outHeight,
		                                std::vector<uint8_t>& outPixels) { return false; }

		// ── 深度预渲染状态控制（用于 Early-Z 优化） ──
		/** 设置深度写入掩码 */
		virtual void SetDepthMask(bool enable) { (void)enable; }
		/** 设置颜色通道写入掩码 */
		virtual void SetColorMask(bool r, bool g, bool b, bool a) { (void)r; (void)g; (void)b; (void)a; }
		/** 设置深度比较函数 */
		virtual void SetDepthFunc(uint32 func) { (void)func; }

		// ── 管道状态重置（用于 UI Pass 前，防止 3D 深度/混合状态污染 ImGui） ──
		/** 重置所有渲染状态到默认值 */
		virtual void ResetPipelineState() {}

	protected:
		ViewMode m_ViewMode = ViewMode::Normal;
		uint32 m_DrawCallLimit = 0;
		uint32 m_DroppedDrawCalls = 0;
	};
}
