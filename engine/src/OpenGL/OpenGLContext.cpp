#include "Engine/OpenGL/OpenGLContext.h"
#include "Engine/OpenGL/OpenGLAntiAliasing.h"

#include "Engine/Core/RenderResources/VertexArray.h"
#include "Engine/Core/RenderResources/IndexBuffer.h"
#include "Resources/OpenGLShader.h"
#include "Resources/OpenGLTexture.h"
#include "Resources/OpenGLVertexArray.h"
#include "Resources/OpenGLVertexBuffer.h"
#include "Resources/OpenGLIndexBuffer.h"
#include <GLFW/glfw3.h>
#include <iostream>
#include <cstring>

namespace Engine {

	OpenGLContext::OpenGLContext(GLFWwindow* windowHandle, GladGLContext& sharedGL)
		: m_WindowHandle(windowHandle)
		, m_GL(sharedGL)
	{
		std::memset(m_GPUQueryObjects, 0, sizeof(m_GPUQueryObjects));
	}

	OpenGLContext::~OpenGLContext()
	{
		CleanupGPUQueries();
		if (glfwGetCurrentContext()) {
			if (m_InstanceSsbo) {
				m_GL.DeleteBuffers(1, &m_InstanceSsbo);
				m_InstanceSsbo = 0;
			}
			if (m_InstanceEntitySsbo) {
				m_GL.DeleteBuffers(1, &m_InstanceEntitySsbo);
				m_InstanceEntitySsbo = 0;
			}
			if (m_InstancePrevSsbo) {
				m_GL.DeleteBuffers(1, &m_InstancePrevSsbo);
				m_InstancePrevSsbo = 0;
			}
		}
	}

	void OpenGLContext::SetAntiAliasingConfig(const AntiAliasingConfig& config)
	{
		if (!m_AntiAliasing) {
			return;
		}
		m_AntiAliasing->SetConfig(config);
	}

	const AntiAliasingConfig& OpenGLContext::GetAntiAliasingConfig() const
	{
		static AntiAliasingConfig defaultConfig;
		if (m_AntiAliasing)
			return m_AntiAliasing->GetConfig();
		return defaultConfig;
	}

	void OpenGLContext::SwapBuffers()
	{
		if (m_AntiAliasing && m_AntiAliasing->IsActive()) {
			m_AntiAliasing->ResolveToDefault();
		}

		if (m_GPUQueriesReady && m_ActiveQueryCount > 0) {
			GPUProfileFrame frame;
			for (uint32 i = 0; i < m_ActiveQueryCount; ++i) {
				auto& query = m_ActiveQueries[i];
				if (!query.active) continue;

				GLuint beginDone = 0, endDone = 0;
				m_GL.GetQueryObjectiv(query.queryIndex[0],
					GL_QUERY_RESULT_AVAILABLE, (GLint*)&beginDone);
				m_GL.GetQueryObjectiv(query.queryIndex[1],
					GL_QUERY_RESULT_AVAILABLE, (GLint*)&endDone);

				if (beginDone && endDone && frame.passCount < GPUProfileFrame::kMaxPasses) {
					uint64 beginTime = 0, endTime = 0;
					m_GL.GetQueryObjectui64v(query.queryIndex[0],
						GL_QUERY_RESULT, &beginTime);
					m_GL.GetQueryObjectui64v(query.queryIndex[1],
						GL_QUERY_RESULT, &endTime);

					auto& record = frame.passes[frame.passCount++];
					record.passName     = query.passName;
					record.beginTimestamp = beginTime;
					record.endTimestamp   = endTime;
					record.elapsedMs    = static_cast<float>((endTime - beginTime)) / 1'000'000.0f;
				}
				query.active = false;
			}
			m_LastGPUProfile = frame;
			m_ActiveQueryCount = 0;
		}

		glfwSwapBuffers(m_WindowHandle);
	}

	void OpenGLContext::ClearColor(float r, float g, float b, float a)
	{
		if (m_AntiAliasing && m_AntiAliasing->IsActive()) {
			m_AntiAliasing->BindForRender();
		}

		m_GL.ClearColor(r, g, b, a);
		m_GL.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
	}

void OpenGLContext::DrawIndexed(const std::shared_ptr<VertexArray>& va)
	{
		va->Bind();
		const auto& indexBuffer = va->GetIndexBuffer();
		if (indexBuffer)
		{
			uint32 indexCount = indexBuffer->GetCount();
			if (!TryConsumeDrawCall()) return;
			m_GL.DrawElements(GL_TRIANGLES, indexCount, GL_UNSIGNED_INT, nullptr);

			uint32 triCount = indexCount / 3;
			m_TriangleCount += triCount;
			m_VertexCount += indexCount;
		}
	}

	void OpenGLContext::DrawIndexedRange(const std::shared_ptr<VertexArray>& va,
                                      uint32 firstIndex, uint32 indexCount)
	{
		if (!va || indexCount == 0) return;
		va->Bind();
		const auto& indexBuffer = va->GetIndexBuffer();
		if (indexBuffer)
		{
			const uint32 available = indexBuffer->GetCount();
			if (firstIndex > available || indexCount > available - firstIndex)
				return;
			const void* offset = reinterpret_cast<const void*>(
				static_cast<uintptr_t>(firstIndex) * sizeof(uint32));
			if (!TryConsumeDrawCall()) return;
			m_GL.DrawElements(GL_TRIANGLES, indexCount, GL_UNSIGNED_INT, offset);

			// A sub-range draw is still a real submission: fold it into the
			// same triangle/vertex counters the HUD and stats readback use.
			m_TriangleCount += indexCount / 3;
			m_VertexCount += indexCount;
		}
	}

	void OpenGLContext::SetInstanceTransforms(const Mat4* matrices, uint32 count) {
		m_InstanceTransforms.resize(static_cast<size_t>(count) * 16u);
		for (uint32 i = 0; i < count; ++i) {
			std::memcpy(&m_InstanceTransforms[static_cast<size_t>(i) * 16u],
			            matrices[i].data, sizeof(float) * 16);
		}
		// A new batch starts without auxiliary streams; passes that need
		// entity IDs or previous models set them right after this call.
		m_InstanceEntityIds.clear();
		m_PrevInstanceTransforms.clear();
	}

	void OpenGLContext::SetInstanceEntityIds(const int32* ids, uint32 count) {
		m_InstanceEntityIds.clear();
		if (!ids || count == 0) return;
		m_InstanceEntityIds.assign(ids, ids + count);
	}

	void OpenGLContext::SetPrevInstanceTransforms(const Mat4* matrices,
	                                              uint32 count) {
		m_PrevInstanceTransforms.resize(static_cast<size_t>(count) * 16u);
		for (uint32 i = 0; i < count; ++i) {
			std::memcpy(&m_PrevInstanceTransforms[static_cast<size_t>(i) * 16u],
			            matrices[i].data, sizeof(float) * 16);
		}
	}

	void OpenGLContext::DrawIndexedInstanced(
		const std::shared_ptr<VertexArray>& va, uint32 instanceCount) {
		if (!va || instanceCount == 0) return;
		va->Bind();
		const auto& indexBuffer = va->GetIndexBuffer();
		if (!indexBuffer) return;
		const uint32 available = indexBuffer->GetCount();
		if (available == 0) return;
		DrawIndexedInstancedRange(va, 0, available, instanceCount);
	}

	void OpenGLContext::DrawIndexedInstancedRange(
		const std::shared_ptr<VertexArray>& va, uint32 firstIndex,
		uint32 indexCount, uint32 instanceCount) {
		if (!va || indexCount == 0 || instanceCount == 0) return;
		const auto& indexBuffer = va->GetIndexBuffer();
		if (!indexBuffer) return;
		const uint32 available = indexBuffer->GetCount();
		if (firstIndex > available || indexCount > available - firstIndex) return;
		if (m_InstanceTransforms.size() <
		    static_cast<size_t>(instanceCount) * 16u) return;
		if (!TryConsumeDrawCall()) return;

		if (m_InstanceSsbo == 0) {
			m_GL.GenBuffers(1, &m_InstanceSsbo);
			if (m_InstanceSsbo == 0) return;
		}
		va->Bind();
		m_GL.BindBuffer(GL_SHADER_STORAGE_BUFFER, m_InstanceSsbo);
		m_GL.BufferData(GL_SHADER_STORAGE_BUFFER,
		                static_cast<GLsizeiptr>(m_InstanceTransforms.size() *
		                                        sizeof(float)),
		                m_InstanceTransforms.data(), GL_STREAM_DRAW);
		m_GL.BindBufferBase(GL_SHADER_STORAGE_BUFFER, 6, m_InstanceSsbo);
		bool boundEntityIds = false;
		if (m_InstanceEntityIds.size() >= instanceCount) {
			if (m_InstanceEntitySsbo == 0) {
				m_GL.GenBuffers(1, &m_InstanceEntitySsbo);
				if (m_InstanceEntitySsbo == 0) return;
			}
			m_GL.BindBuffer(GL_SHADER_STORAGE_BUFFER, m_InstanceEntitySsbo);
			m_GL.BufferData(
				GL_SHADER_STORAGE_BUFFER,
				static_cast<GLsizeiptr>(m_InstanceEntityIds.size() *
				                        sizeof(int32)),
				m_InstanceEntityIds.data(), GL_STREAM_DRAW);
			m_GL.BindBufferBase(GL_SHADER_STORAGE_BUFFER, 7,
			                    m_InstanceEntitySsbo);
			boundEntityIds = true;
		}
		bool boundPrevModels = false;
		if (m_PrevInstanceTransforms.size() >=
		    static_cast<size_t>(instanceCount) * 16u) {
			if (m_InstancePrevSsbo == 0) {
				m_GL.GenBuffers(1, &m_InstancePrevSsbo);
				if (m_InstancePrevSsbo == 0) return;
			}
			m_GL.BindBuffer(GL_SHADER_STORAGE_BUFFER, m_InstancePrevSsbo);
			m_GL.BufferData(
				GL_SHADER_STORAGE_BUFFER,
				static_cast<GLsizeiptr>(m_PrevInstanceTransforms.size() *
				                        sizeof(float)),
				m_PrevInstanceTransforms.data(), GL_STREAM_DRAW);
			m_GL.BindBufferBase(GL_SHADER_STORAGE_BUFFER, 8,
			                    m_InstancePrevSsbo);
			boundPrevModels = true;
		}
		const void* offset = reinterpret_cast<const void*>(
			static_cast<uintptr_t>(firstIndex) * sizeof(uint32));
		m_GL.DrawElementsInstanced(GL_TRIANGLES, indexCount, GL_UNSIGNED_INT,
		                           offset, instanceCount);
		m_TriangleCount += (indexCount / 3) * instanceCount;
		m_VertexCount += indexCount * instanceCount;
		if (boundEntityIds)
			m_GL.BindBufferBase(GL_SHADER_STORAGE_BUFFER, 7, 0);
		if (boundPrevModels)
			m_GL.BindBufferBase(GL_SHADER_STORAGE_BUFFER, 8, 0);
		m_GL.BindBufferBase(GL_SHADER_STORAGE_BUFFER, 6, 0);
		m_GL.BindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
	}

	void OpenGLContext::DrawIndexed_RHI(const std::shared_ptr<RHI::IRHIVertexArray>& va)
	{
		va->Bind();
		uint32 indexCount = va->GetIndexCount();
		if (indexCount > 0)
		{
			if (!TryConsumeDrawCall()) return;
			m_GL.DrawElements(GL_TRIANGLES, indexCount, GL_UNSIGNED_INT, nullptr);

			uint32 triCount = indexCount / 3;
			m_TriangleCount += triCount;
			m_VertexCount += indexCount;
		}
	}

	void OpenGLContext::OnResize(int width, int height) {
		m_BackbufferWidth  = width;
		m_BackbufferHeight = height;
		m_GL.Viewport(0, 0, width, height);

		if (m_AntiAliasing) {
			m_AntiAliasing->OnResize(width, height);
		}
	}

	void OpenGLContext::ResetPipelineState() {
		m_GL.BindFramebuffer(GL_FRAMEBUFFER, 0);
		m_GL.Disable(GL_DEPTH_TEST);
		m_GL.Disable(GL_CULL_FACE);
		m_GL.Enable(GL_BLEND);
		m_GL.BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		m_GL.PolygonMode(GL_FRONT_AND_BACK, GL_FILL);
		m_GL.Viewport(0, 0, m_BackbufferWidth, m_BackbufferHeight);
		m_GL.Disable(GL_STENCIL_TEST);
		m_GL.Disable(GL_SCISSOR_TEST);
	}

	bool OpenGLContext::CaptureFrameBuffer(int32& outWidth, int32& outHeight,
	                                       std::vector<uint8_t>& outPixels) {
		// ── 确保默认帧缓冲被绑定 ──
		// 如果当前仍绑定着视口 FBO 或 MSAA FBO，glReadPixels 会从错误的缓冲读取，
		// 甚至因写入位置超出默认缓冲范围而访问冲突。
		m_GL.BindFramebuffer(GL_FRAMEBUFFER, 0);

		if (m_AntiAliasing && m_AntiAliasing->IsActive()) {
			m_AntiAliasing->ResolveToDefault();
		}

		// ── 显式设置视口为后备缓冲区尺寸 ──
		// 在 UI 渲染完成后 Viewport 可能已被 ImGui/子视口修改，
		// 此处必须用真实的后备缓冲区尺寸覆盖。
		m_GL.Viewport(0, 0, m_BackbufferWidth, m_BackbufferHeight);

		GLint viewport[4] = {};
		m_GL.GetIntegerv(GL_VIEWPORT, viewport);
		outWidth  = viewport[2];
		outHeight = viewport[3];
		if (outWidth <= 0 || outHeight <= 0) return false;

		outPixels.resize(static_cast<size_t>(outWidth) * static_cast<size_t>(outHeight) * 3);

		// ── 设置像素读取对齐 ──
		// GL_PACK_ALIGNMENT 默认为 4（用于 32 位对齐）。对于 RGB（3 字节/像素），
		// 每行字节数可能不是 4 的倍数。设置为 1 避免行对齐导致的越界读。
		// 如果不设置且图像宽度不是 4 的倍数，ReadPixels 可能读取到未分配内存。
		m_GL.PixelStorei(GL_PACK_ALIGNMENT, 1);

		m_GL.ReadPixels(0, 0, outWidth, outHeight, GL_RGB, GL_UNSIGNED_BYTE,
		                outPixels.data());
		return true;
	}

	void OpenGLContext::ResolveToDefault()
	{
		if (m_AntiAliasing && m_AntiAliasing->IsActive()) {
			m_AntiAliasing->ResolveToDefault();
		} else {
			m_GL.BindFramebuffer(GL_FRAMEBUFFER, 0);
		}
	}

	void OpenGLContext::Init()
	{
		m_GL.Enable(GL_DEPTH_TEST);
		// Reverse-Z: 近平面 → depth=1.0, 远平面 → depth=0.0
		// 使用 GL_GEQUAL 确保深度大于等于当前深度时才通过（传统是 GL_LESS）
		m_GL.DepthFunc(GL_GEQUAL);
		// 设置深度清除值为 0.0（远平面），匹配 Reverse-Z 的深度映射
		m_GL.ClearDepth(0.0);
		m_GL.Enable(GL_BLEND);
		m_GL.BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		m_GL.Enable(GL_MULTISAMPLE);

		m_AntiAliasing = std::make_unique<OpenGLAntiAliasing>(m_GL, this);
		m_AntiAliasingInitialized = true;

		InitGPUQueries();

		glfwSwapInterval(1);
	}

	void OpenGLContext::SetDepthMask(bool enable) {
		m_GL.DepthMask(enable ? GL_TRUE : GL_FALSE);
	}
	void OpenGLContext::SetColorMask(bool r, bool g, bool b, bool a) {
		m_GL.ColorMask(r ? GL_TRUE : GL_FALSE, g ? GL_TRUE : GL_FALSE,
		               b ? GL_TRUE : GL_FALSE, a ? GL_TRUE : GL_FALSE);
	}
	void OpenGLContext::SetDepthFunc(uint32 func) {
		m_GL.DepthFunc(func);
	}

	void OpenGLContext::SetViewMode(ViewMode mode) {
		const bool wireframe = mode == ViewMode::Wireframe;
		const bool xray = mode == ViewMode::XRay;
		IRenderContext::SetViewMode(mode);

		// X-Ray is a depth-occlusion override: the mesh pass keeps blending
		// but never tests or writes depth, so hidden faces and objects remain
		// visible through the translucent shell.
		if (xray != m_XRayActive) {
			if (xray) {
				m_XRayDepthTestWasEnabled = m_GL.IsEnabled(GL_DEPTH_TEST) != 0;
				m_XRayBlendWasEnabled = m_GL.IsEnabled(GL_BLEND) != 0;
				m_GL.Enable(GL_BLEND);
				m_GL.BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
				m_GL.Disable(GL_DEPTH_TEST);
				m_GL.DepthMask(GL_FALSE);
			} else {
				m_GL.DepthMask(GL_TRUE);
				if (m_XRayDepthTestWasEnabled) m_GL.Enable(GL_DEPTH_TEST);
				else m_GL.Disable(GL_DEPTH_TEST);
				if (m_XRayBlendWasEnabled) m_GL.Enable(GL_BLEND);
				else m_GL.Disable(GL_BLEND);
			}
			m_XRayActive = xray;
		}

		m_GL.PolygonMode(GL_FRONT_AND_BACK, wireframe ? GL_LINE : GL_FILL);

		if (wireframe && !m_WireframeActive) {
			m_WireframeCullWasEnabled = m_GL.IsEnabled(GL_CULL_FACE) != 0;
			m_GL.Disable(GL_CULL_FACE);
			m_WireframeActive = true;
		} else if (!wireframe && m_WireframeActive) {
			if (m_WireframeCullWasEnabled) m_GL.Enable(GL_CULL_FACE);
			m_WireframeActive = false;
		}
	}

	void OpenGLContext::BindViewModeUniform(const Shader* shader) {
		if (!shader) return;

		GLuint programID = static_cast<GLuint>(shader->GetNativeHandle());
		if (programID == 0) return;

		GLint location = m_GL.GetUniformLocation(programID, "u_ViewMode");
		if (location != -1) {
			m_GL.Uniform1i(location, ViewModeToShaderInt(m_ViewMode));
		}

		int32 pbrChannel = -1;
		switch (m_ViewMode) {
			case ViewMode::GBuffer_Albedo:    pbrChannel = 0; break;
			case ViewMode::GBuffer_Roughness: pbrChannel = 1; break;
			case ViewMode::GBuffer_Metallic:  pbrChannel = 2; break;
			case ViewMode::GBuffer_Specular:  pbrChannel = 3; break;
			default: break;
		}
		GLint pbrLoc = m_GL.GetUniformLocation(programID, "u_PBRChannel");
		if (pbrLoc != -1) {
			m_GL.Uniform1i(pbrLoc, pbrChannel);
		}
	}

	bool OpenGLContext::ReadDepthBuffer(std::vector<float>& outDepth, int32& outW, int32& outH) {
		GLint viewport[4] = {};
		m_GL.GetIntegerv(GL_VIEWPORT, viewport);
		outW = viewport[2];
		outH = viewport[3];
		if (outW <= 0 || outH <= 0) return false;

		outDepth.resize(static_cast<size_t>(outW) * static_cast<size_t>(outH));
		m_GL.ReadPixels(0, 0, outW, outH, GL_DEPTH_COMPONENT, GL_FLOAT, outDepth.data());

		for (size_t i = 0; i < outDepth.size(); ++i) {
			outDepth[i] = 1.0f - outDepth[i];
		}

		return true;
	}

	bool OpenGLContext::InitGPUQueries() {
		if (m_GPUQueriesReady) return true;

		GLint bits = 0;
		m_GL.GetQueryiv(GL_TIMESTAMP, GL_QUERY_COUNTER_BITS, &bits);
		if (bits == 0) {
			return false;
		}

		m_GL.GenQueries(kMaxGPUQueries, m_GPUQueryObjects);
		m_GPUQueryCount = kMaxGPUQueries;
		m_GPUQueriesReady = true;
		return true;
	}

	void OpenGLContext::CleanupGPUQueries() {
		if (!glfwGetCurrentContext()) {
			m_GPUQueryCount = 0;
			m_GPUQueriesReady = false;
			return;
		}
		if (m_GPUQueryCount > 0 && m_GPUQueryObjects[0] != 0) {
			m_GL.DeleteQueries(m_GPUQueryCount, m_GPUQueryObjects);
			m_GPUQueryCount = 0;
			m_GPUQueriesReady = false;
		}
	}

	int32 OpenGLContext::BeginGPUPass(const std::string& passName) {
		if (!m_GPUQueriesReady) return -1;
		if (m_ActiveQueryCount >= GPUProfileFrame::kMaxPasses) return -1;

		uint32 nextSlot = m_ActiveQueryCount;
		uint32 qBegin = nextSlot * 2;
		uint32 qEnd   = nextSlot * 2 + 1;

		if (qEnd >= m_GPUQueryCount) return -1;

		auto& query = m_ActiveQueries[nextSlot];
		query.passName      = passName;
		query.queryIndex[0] = m_GPUQueryObjects[qBegin];
		query.queryIndex[1] = m_GPUQueryObjects[qEnd];
		query.active        = true;

		m_GL.QueryCounter(query.queryIndex[0], GL_TIMESTAMP);

		m_ActiveQueryCount = nextSlot + 1;
		return static_cast<int32>(nextSlot);
	}

	void OpenGLContext::EndGPUPass(int32 queryIndex) {
		if (!m_GPUQueriesReady) return;
		if (queryIndex < 0 || queryIndex >= static_cast<int32>(m_ActiveQueryCount))
			return;

		auto& query = m_ActiveQueries[queryIndex];
		if (!query.active) return;

		m_GL.QueryCounter(query.queryIndex[1], GL_TIMESTAMP);
	}

	bool OpenGLContext::GetGPUProfileFrame(GPUProfileFrame& outFrame) {
		outFrame = m_LastGPUProfile;
		return m_LastGPUProfile.passCount > 0;
	}

} // namespace Engine