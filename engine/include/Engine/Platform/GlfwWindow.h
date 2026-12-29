#pragma once
#include "Engine/Core/IWindow.h"
#include "Engine/Core/IRenderContext.h"
#include <functional>
#include <thread>

struct GLFWwindow;

namespace Engine {
	class GlfwWindow : public IWindow {
	public:
		GlfwWindow(GLFWwindow* nativeWindow,
			std::unique_ptr<IRenderContext> context,
			std::function<void()> onDestroy = {});
		virtual ~GlfwWindow() override;

		// ---- IWindow 接口 ----
		virtual void OnUpdate() override;
		virtual void PollEvents() override;
		virtual void WaitEvents(double timeoutSec = 0.0) override;
		virtual bool ShouldClose() const override;
		virtual void SetShouldClose(bool close) override;

		// ── 窗口状态查询 ──
		virtual bool IsActive() const override;
		virtual bool IsMinimized() const override;
		virtual bool IsResizing() const override;

		virtual IRenderContext* GetContext() override { return m_Context.get(); }
		/// UI-DPI-1: 由 content-scale 回调缓存的当前缩放，供 InitUI 推初值。
		virtual float GetContentScale() const override { return m_ContentScale; }
		/// 切换全屏；进入时记录窗口化位置/尺寸，退出时恢复。
		virtual void SetFullscreen(bool fullscreen) override;
		virtual void SetFullscreen(bool fullscreen, int monitorIndex) override;
		virtual bool IsFullscreen() const override { return m_Fullscreen; }
		virtual int GetMonitorCount() const override;
		virtual int GetPrimaryMonitorIndex() const override;
		virtual int GetFullscreenMonitorIndex() const override {
			return m_Fullscreen ? m_FullscreenMonitorIndex : 0;
		}
		virtual void SetVSync(bool enable) override;
		virtual bool IsVSyncEnabled() const override { return m_VSync; }
		virtual void SetCursorVisible(bool visible) override;
		virtual bool IsCursorVisible() const override { return m_CursorVisible; }
		virtual void SetWindowSize(int width, int height) override;
		virtual void SetEventCallback(const EventCallbackFn& callback) override
		{
			m_EventCallback = callback;
		}

		// ---- GLFW 事件回调 ----
		void OnResize(int width, int height);
		void OnKey(int key, int scancode, int action, int mods);
		void OnClose();
		void OnFocus(int focused);
		/// UI-DPI-1: GLFW content-scale callback (monitor DPI change / cross-monitor move).
		void OnContentScale(float xScale, float yScale);
		void OnMouseMove(double x, double y);
		void OnMouseButton(int button, int action, int mods);
		void OnScroll(double xOffset, double yOffset);
		virtual void* GetNativeHandle() const override { return m_Window; }
	private:
		GLFWwindow* m_Window;
		std::thread::id m_OwnerThreadId;
		std::unique_ptr<IRenderContext> m_Context;
		std::function<void()> m_OnDestroy;
		EventCallbackFn m_EventCallback;

		// ── 窗口状态跟踪 ──
		bool m_IsActive   = true;
		bool m_IsMinimized = false;
		bool m_IsResizing = false;
		// ── UI-DPI-1：当前显示器内容缩放（1.0 = 96 DPI） ──
		float m_ContentScale = 1.0f;

		// ── 全屏状态与窗口化恢复矩形 ──
		bool m_Fullscreen = false;
		int  m_FullscreenMonitorIndex = 0;
		// GLFW sets the swap interval to 1 (vsync on) for every newly created
		// context; starting true keeps IsVSyncEnabled honest and lets
		// SetVSync(false) actually call glfwSwapInterval(0) at startup.
		bool m_VSync = true;
		bool m_CursorVisible = true;
		int  m_WindowedX = 0;
		int  m_WindowedY = 0;
		int  m_WindowedWidth = 800;
		int  m_WindowedHeight = 600;
	};
}