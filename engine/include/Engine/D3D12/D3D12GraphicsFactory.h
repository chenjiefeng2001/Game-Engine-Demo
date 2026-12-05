#pragma once

/**
 * @file D3D12GraphicsFactory.h
 * @brief Honest, minimal D3D12-backed IGraphicsFactory (Phase A)
 *
 * Only the capabilities that are genuinely backed by a real D3D12 device are
 * implemented: window creation (GLFW_NO_API via RHI::RHIWindow), render
 * context / swap chain / command-list presentation, and the RHI buffer/vertex
 * array wrappers. Everything else returns nullptr and records a deterministic
 * error in GetLastError() instead of pretending to work.
 *
 * Windows + ENGINE_HAS_D3D12 are required; on every other platform the
 * constructor is a no-op and IsReady() returns false.
 */

#include "Engine/Core/IGraphicsFactory.h"

// windows.h defines CreateWindow as a macro (CreateWindowA/W). Undefend it so
// the IGraphicsFactory override keeps its name when this header is included
// after windows.h.
#ifdef CreateWindow
#undef CreateWindow
#endif

#include <memory>
#include <string>

namespace Engine {
namespace RHI { class IRHIDevice; }

class D3D12GraphicsFactory final : public IGraphicsFactory {
public:
	D3D12GraphicsFactory();
	~D3D12GraphicsFactory() override;

	/** True only when a real D3D12 device was created and initialized. */
	bool IsReady() const noexcept;

	/** Last error recorded by a failed operation (empty after a success). */
	const std::string& GetLastError() const noexcept;

	/** Device owned by the factory (nullptr when !IsReady()). */
	RHI::IRHIDevice* GetDevice() const noexcept;

	// ---- IGraphicsFactory overrides ----
	std::unique_ptr<IWindow> CreateWindow(
		int width, int height, const std::string& title) override;

	std::unique_ptr<IRenderContext> CreateRenderContext(
		void* nativeWindowHandle) override;

	std::shared_ptr<Shader> CreateShader(
		const std::string& vertexPath,
		const std::string& fragmentPath) override;

	std::shared_ptr<Shader> CreateShaderFromStages(
		const std::vector<ShaderStage>& stages) override;

	std::shared_ptr<Texture> CreateTexture(const std::string& path) override;

	std::shared_ptr<VertexBuffer> CreateVertexBuffer(
		float* vertices, uint32 size) override;

	std::shared_ptr<IndexBuffer> CreateIndexBuffer(
		uint32* indices, uint32 count) override;

	std::shared_ptr<VertexArray> CreateVertexArray() override;

	std::shared_ptr<RHI::IRHIVertexBuffer> CreateVertexBuffer_RHI(
		const void* data, size_t size, uint32 stride) override;

	std::shared_ptr<RHI::IRHIIndexBuffer> CreateIndexBuffer_RHI(
		const uint32* data, uint32 count) override;

	std::shared_ptr<RHI::IRHIVertexArray> CreateVertexArray_RHI() override;

	std::shared_ptr<ISpriteBatch> CreateSpriteBatch(
		IRenderContext& renderContext) override;

	std::unique_ptr<IPrimitiveBatch> CreatePrimitiveBatch(
		uint32 capacity = 16384) override;

	void SetMultisampleSamples(int32 samples) override;
	int32 GetMultisampleSamples() const override;
	void SetAntiAliasingConfig(const AntiAliasingConfig& config) override;
	AntiAliasingConfig GetAntiAliasingConfig() const override;
	AntiAliasingCaps GetAntiAliasingCaps() const override;

	std::unique_ptr<GBuffer> CreateGBuffer(IRenderContext& context) override;

	std::unique_ptr<IUIManager> CreateUIManager() override;

private:
	void SetError(std::string message) const;

	std::unique_ptr<RHI::IRHIDevice> m_Device;
	bool m_ContextCreated = false;
	mutable std::string m_LastError;
};

} // namespace Engine
