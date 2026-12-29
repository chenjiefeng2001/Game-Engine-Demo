#include "Engine/Platform/GlfwWindow.h"
#include "Engine/Core/Input.h"
#include "Engine/Core/IWindow.h"
#include "Engine/OpenGL/OpenGLContext.h"

#include "Engine/Core/Log.h"
#include "Engine/UIManager.h"
#include <cmath>
#include <GLFW/glfw3.h>
#include <glad/gl.h>
#include <cstdio>
#include <exception>

#ifdef _WIN32
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#define NOMINMAX
#include <windows.h>
#include <cstdio>
#endif

namespace {
    Engine::Logger s_Log("GlfwWindow");
}

namespace Engine {

	GlfwWindow::GlfwWindow(GLFWwindow* nativeWindow,
		std::unique_ptr<IRenderContext> context,
		std::function<void()> onDestroy)
		: m_Window(nativeWindow)
		, m_OwnerThreadId(std::this_thread::get_id())
		, m_Context(std::move(context))
		, m_OnDestroy(std::move(onDestroy))
	{
		if (!m_Window)
		{
			s_Log.Error("Received null native window handle");
		}
		glfwSetWindowUserPointer(m_Window, this);  // 重要：将 this 传给回调

		glfwSetFramebufferSizeCallback(m_Window, [](GLFWwindow* win, int w, int h) {
			auto* self = static_cast<GlfwWindow*>(glfwGetWindowUserPointer(win));
			self->OnResize(w, h);
			});

		glfwSetKeyCallback(m_Window, [](GLFWwindow* win, int key, int sc, int action, int mods) {
			auto* self = static_cast<GlfwWindow*>(glfwGetWindowUserPointer(win));
			self->OnKey(key, sc, action, mods);
			});

		// 窗口关闭 → 可以拦截/自定义行为
		glfwSetWindowCloseCallback(m_Window, [](GLFWwindow* win) {
			auto* self = static_cast<GlfwWindow*>(glfwGetWindowUserPointer(win));
			self->OnClose();
			});
		glfwSetCursorPosCallback(m_Window, [](GLFWwindow* win, double x, double y) {
			auto* self = static_cast<GlfwWindow*>(glfwGetWindowUserPointer(win));
			self->OnMouseMove(x, y);
			});

		glfwSetMouseButtonCallback(m_Window, [](GLFWwindow* win, int button, int action, int mods) {
			auto* self = static_cast<GlfwWindow*>(glfwGetWindowUserPointer(win));
			self->OnMouseButton(button, action, mods);
			});

		glfwSetScrollCallback(m_Window, [](GLFWwindow* win, double xOff, double yOff) {
			auto* self = static_cast<GlfwWindow*>(glfwGetWindowUserPointer(win));
			self->OnScroll(xOff, yOff);
			});

		// ── 窗口焦点变化回调（用于激活/后台双模式消息泵） ──
		glfwSetWindowFocusCallback(m_Window, [](GLFWwindow* win, int focused) {
			auto* self = static_cast<GlfwWindow*>(glfwGetWindowUserPointer(win));
			self->OnFocus(focused);
			});
		// ── UI-DPI-1: 内容缩放回调（跨显示器拖动 / 系统 DPI 变化） ──
		// 与 ImGuiUIManager::Init 的启动初值走同一条 UIManager::SetScale 路径，
		// 由 Begin() 在帧间重建图集并重缩放样式。
		glfwSetWindowContentScaleCallback(m_Window, [](GLFWwindow* win, float xs, float ys) {
			auto* self = static_cast<GlfwWindow*>(glfwGetWindowUserPointer(win));
			if (self) self->OnContentScale(xs, ys);
			});

		// 启动即同步一次：保证 DPI 初值与当前显示器一致（不依赖后端默认）。
		{
			float xs = 1.0f, ys = 1.0f;
			glfwGetWindowContentScale(m_Window, &xs, &ys);
			OnContentScale(xs, ys);
		}
	}
	void GlfwWindow::OnResize(int width, int height) {
		// 例如：更新 OpenGL 视口
		// 但最好委托给 IRenderContext
		if (m_Context) {
			m_Context->OnResize(width, height);  // 需要在 IRenderContext 加虚方法
		}
		// 或者通过事件回调通知 Application
		if (m_EventCallback) {
			Event e{ EventType::WindowResize };
			e.resize.width = width;
			e.resize.height = height;
			m_EventCallback(e);
		}
	}
	void GlfwWindow::OnKey(int key, int scancode, int action, int mods) {
		// 当 ImGui 捕获键盘时，不向引擎输入系统转发事件
		if (!Input::IsKeyboardBlocked()) {
			if (auto* input = Input::Get())
				input->OnKeyEvent(key, action);
		}

		if (m_EventCallback) {
			Event e{ EventType::KeyPress };   // 或根据 action 区分 KeyPress/KeyRelease
			e.key.key = key;
			e.key.scancode = scancode;
			e.key.action = action;
			e.key.mods = mods;
			m_EventCallback(e);
		}
	}

	void GlfwWindow::OnClose() {
		// GP1-DX 启动调查（2026-08-26）：此事件此前零消费者、无任何痕迹 ——
		// 异常自行退出（如 8 秒退出）无法区分"OS 发来关闭"与"内部置位"。
		// Warn 级 = 即时刷盘，不受缓冲滞后影响。
		s_Log.Warn("WindowClose: OS-initiated close received (WM_CLOSE/X/taskkill)");
#ifdef _WIN32
		// WM_CLOSE 来源取证（2026-08-26 悬案：无人值守启动 ~6s 外部关闭）。
		// InSendMessage 区分跨线程 SendMessage（发送方阻塞等待）与队列投递；
		// 前台进程三要素（pid/exe/标题）定位潜在发送者。
		{
			HWND hwnd = m_Window ? glfwGetWin32Window(m_Window) : nullptr;
			HWND fg = GetForegroundWindow();
			DWORD fgPid = 0;
			if (fg) GetWindowThreadProcessId(fg, &fgPid);
			wchar_t fgTitle[128] = L"<none>";
			if (fg) GetWindowTextW(fg, fgTitle, 128);
			wchar_t fgExe[MAX_PATH] = L"<unknown>";
			if (fgPid) {
				HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, fgPid);
				if (h) {
					DWORD sz = MAX_PATH;
					QueryFullProcessImageNameW(h, 0, fgExe, &sz);
					CloseHandle(h);
				}
			}
			char line[768];
			// 人为点击 X 时 WM_CLOSE 紧随真实键鼠输入（间隔 <~500ms）；
			// 外部程序 PostMessage 则与最后输入相距甚远。以此自证来源。
			LASTINPUTINFO lii{ sizeof(LASTINPUTINFO) };
			DWORD inputAgeMs = DWORD(-1);
			if (GetLastInputInfo(&lii)) {
				inputAgeMs = GetTickCount() - lii.dwTime;
			}
			std::snprintf(line, sizeof(line),
				"CloseForensics: via=%s ourHwndFocused=%d fgPid=%lu fgExe=%ls "
				"fgTitle=%ls msgQueueTime=%lu lastInputAgeMs=%lu "
				"(%s)",
				InSendMessage() ? "SendMessage(caller-waiting)"
								: "PostMessage/queued",
				(fg == hwnd && hwnd) ? 1 : 0,
				static_cast<unsigned long>(fgPid), fgExe, fgTitle,
				static_cast<unsigned long>(GetMessageTime()),
				static_cast<unsigned long>(inputAgeMs),
				inputAgeMs < 750 ? "HUMAN-LIKE (recent input)"
								 : "PROGRAMMATIC (no recent input)");
			s_Log.Warn("{}", line);
		}
#endif
		if (m_EventCallback) {
			Event e{ EventType::WindowClose };
			m_EventCallback(e);
		}
		// 默认行为：GLFW 已经设置了窗口关闭标志，不需要额外操作
		// 如果你想阻止关闭，可以调用 glfwSetWindowShouldClose(m_Window, GLFW_FALSE);
	}

	void GlfwWindow::OnContentScale(float xScale, float yScale) {
		// 取两轴较大值（非整数缩放/极窄窗口下 x != y），并夹到 ImGui 支持区间。
		// 注意：windows.h 的 min/max 宏可能经 PCH 生效，这里避免 std::max/clamp 宏碰撞。
		float scale = (xScale > yScale) ? xScale : yScale;
		if (!std::isfinite(scale) || scale <= 0.0f) return;
		if (scale < 0.5f) scale = 0.5f;
		if (scale > 3.0f) scale = 3.0f;

		// 始终缓存：窗口构造期的同步回调发生在 UIManager::Init 之前，
		// Application::InitUI 之后要靠 GetContentScale() 拿这个值推初值。
		if (m_ContentScale == scale) return;
		m_ContentScale = scale;

		// 转发到 UI 管理器；未初始化时 no-op（Init 会按 content scale 自取初值）。
		if (Engine::UIManager::IsInitialized()) {
			Engine::UIManager::SetScale(scale);
			s_Log.Info("Content scale changed: {}x{} -> UI scale {}", xScale, yScale, scale);
		}
	}

	void GlfwWindow::OnFocus(int focused) {
		m_IsActive = (focused == GLFW_TRUE);
	}

	void GlfwWindow::WaitEvents(double timeoutSec) {
		if (m_OwnerThreadId != std::this_thread::get_id()) return;
		if (timeoutSec > 0.0) {
			glfwWaitEventsTimeout(timeoutSec);
		} else {
			glfwWaitEvents();
		}
	}

	bool GlfwWindow::IsActive() const {
		if (m_OwnerThreadId != std::this_thread::get_id()) return false;
		return m_Window && glfwGetWindowAttrib(m_Window, GLFW_FOCUSED);
	}

	bool GlfwWindow::IsMinimized() const {
		if (m_OwnerThreadId != std::this_thread::get_id()) return false;
		return m_Window && glfwGetWindowAttrib(m_Window, GLFW_ICONIFIED);
	}

	bool GlfwWindow::IsResizing() const {
		return m_IsResizing;
	}

	GlfwWindow::~GlfwWindow()
	{
		if (m_OwnerThreadId != std::this_thread::get_id()) {
			std::fprintf(stderr, "GlfwWindow destroyed on non-owner thread\n");
			std::terminate();
		}
		if (m_Window)
		{
			glfwMakeContextCurrent(m_Window);
			if (glfwGetCurrentContext() == m_Window)
			{
				m_Context.reset();
			}
			else
			{
				std::fprintf(stderr, "GlfwWindow context current failure during teardown\n");
				std::terminate();
			}
			if (glfwGetCurrentContext() == m_Window)
			{
				glfwMakeContextCurrent(nullptr);
			}
			glfwSetWindowUserPointer(m_Window, nullptr);
			glfwDestroyWindow(m_Window);
		}
		if (m_OnDestroy) m_OnDestroy();
		m_Window = nullptr;
	}

	void GlfwWindow::PollEvents()
	{
		if (m_OwnerThreadId != std::this_thread::get_id()) return;
		glfwPollEvents();
	}

	void GlfwWindow::OnUpdate()
	{
		if (m_OwnerThreadId != std::this_thread::get_id()) return;
		PollEvents();
		if (m_Context)
		{
			m_Context->SwapBuffers();
		}
	}

	bool GlfwWindow::ShouldClose() const
	{
		if (m_OwnerThreadId != std::this_thread::get_id()) return true;
		return m_Window ? glfwWindowShouldClose(m_Window) : true;
	}

	void GlfwWindow::SetShouldClose(bool close)
	{
		if (m_OwnerThreadId != std::this_thread::get_id()) return;
		if (m_Window) {
			glfwSetWindowShouldClose(m_Window, close ? GLFW_TRUE : GLFW_FALSE);
		}
	}

	int GlfwWindow::GetMonitorCount() const
	{
		int count = 0;
		GLFWmonitor** monitors = glfwGetMonitors(&count);
		(void)monitors;
		return count > 0 ? count : 0;
	}

	int GlfwWindow::GetPrimaryMonitorIndex() const
	{
		int count = 0;
		GLFWmonitor** monitors = glfwGetMonitors(&count);
		GLFWmonitor* primary = glfwGetPrimaryMonitor();
		if (!monitors || count <= 0) return 0;
		for (int i = 0; i < count; ++i) {
			if (monitors[i] == primary) return i;
		}
		return 0;
	}

	void GlfwWindow::SetFullscreen(bool fullscreen)
	{
		SetFullscreen(fullscreen, fullscreen ? GetPrimaryMonitorIndex() : 0);
	}

	void GlfwWindow::SetFullscreen(bool fullscreen, int monitorIndex)
	{
		if (m_OwnerThreadId != std::this_thread::get_id()) return;
		if (!m_Window) return;

		if (!fullscreen) {
			if (!m_Fullscreen) return;
			glfwSetWindowMonitor(m_Window, nullptr,
			                     m_WindowedX, m_WindowedY,
			                     m_WindowedWidth, m_WindowedHeight, 0);
			m_Fullscreen = false;
			m_FullscreenMonitorIndex = 0;
			return;
		}

		GLFWmonitor* monitor = nullptr;
		int resolvedIndex = 0;
		int count = 0;
		GLFWmonitor** monitors = glfwGetMonitors(&count);
		if (monitors && count > 0) {
			resolvedIndex = monitorIndex;
			if (resolvedIndex < 0 || resolvedIndex >= count) {
				resolvedIndex = GetPrimaryMonitorIndex();
			}
			if (resolvedIndex < 0 || resolvedIndex >= count) {
				resolvedIndex = 0;
			}
			monitor = monitors[resolvedIndex];
		} else {
			monitor = glfwGetPrimaryMonitor();
			resolvedIndex = 0;
		}
		if (!monitor) return;
		const GLFWvidmode* mode = glfwGetVideoMode(monitor);
		if (!mode) return;
		if (m_Fullscreen && m_FullscreenMonitorIndex == resolvedIndex &&
		    glfwGetWindowMonitor(m_Window) == monitor) {
			return;
		}

		if (!m_Fullscreen) {
			glfwGetWindowPos(m_Window, &m_WindowedX, &m_WindowedY);
			glfwGetWindowSize(m_Window, &m_WindowedWidth, &m_WindowedHeight);
			// 防止最小化时把 0 尺寸记成恢复矩形。
			if (m_WindowedWidth <= 0 || m_WindowedHeight <= 0) {
				m_WindowedWidth = 800;
				m_WindowedHeight = 600;
			}
		}
		glfwSetWindowMonitor(m_Window, monitor, 0, 0,
		                     mode->width, mode->height, mode->refreshRate);
		m_Fullscreen = true;
		m_FullscreenMonitorIndex = resolvedIndex;
	}

	void GlfwWindow::SetVSync(bool enable)
	{
		if (m_OwnerThreadId != std::this_thread::get_id()) return;
		if (!m_Window || enable == m_VSync) return;
		// glfwSwapInterval acts on the current context: borrow ours,
		// then restore the caller's current context untouched.
		GLFWwindow* prev = glfwGetCurrentContext();
		glfwMakeContextCurrent(m_Window);
		glfwSwapInterval(enable ? 1 : 0);
		glfwMakeContextCurrent(prev);
		m_VSync = enable;
	}

	void GlfwWindow::SetCursorVisible(bool visible)
	{
		if (m_OwnerThreadId != std::this_thread::get_id()) return;
		if (!m_Window || visible == m_CursorVisible) return;
		glfwSetInputMode(m_Window, GLFW_CURSOR,
		                 visible ? GLFW_CURSOR_NORMAL : GLFW_CURSOR_HIDDEN);
		m_CursorVisible = visible;
	}

	void GlfwWindow::SetWindowSize(int width, int height)
	{
		if (m_OwnerThreadId != std::this_thread::get_id()) return;
		if (!m_Window || width <= 0 || height <= 0) return;
		glfwSetWindowSize(m_Window, width, height);
	}

	//Register the GLFW Recall

	void GlfwWindow::OnMouseMove(double x, double y) {
		// 1. 喂给输入系统（轮询）— 当 ImGui 捕获鼠标时跳过
		if (!Input::IsMouseBlocked()) {
			if (auto* input = Input::Get())
				input->OnMouseMove(static_cast<float>(x), static_cast<float>(y));
		}

		// 2. 通过事件回调通知（事件驱动）
		if (m_EventCallback) {
			Event e{ EventType::MouseMove };
			e.mouseMove.x = x;
			e.mouseMove.y = y;
			m_EventCallback(e);
		}
	}

	void GlfwWindow::OnMouseButton(int button, int action, int mods) {
		if (!Input::IsMouseBlocked()) {
			if (auto* input = Input::Get())
				input->OnMouseButtonEvent(button, action);
		}

		if (m_EventCallback) {
			Event e{ EventType::MouseClick };
			e.mouseButton.button = button;
			e.mouseButton.action = action;
			e.mouseButton.mods = mods;
			m_EventCallback(e);
		}
	}

	void GlfwWindow::OnScroll(double xOffset, double yOffset) {
		if (!Input::IsMouseBlocked()) {
			if (auto* input = Input::Get())
				input->OnScroll(static_cast<float>(xOffset), static_cast<float>(yOffset));
		}

		if (m_EventCallback) {
			Event e{ EventType::MouseScroll };
			e.mouseScroll.xOffset = xOffset;
			e.mouseScroll.yOffset = yOffset;
			m_EventCallback(e);
		}
	}
}
