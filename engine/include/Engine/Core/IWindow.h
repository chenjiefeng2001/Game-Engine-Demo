#pragma once
#include <string>
#include <memory>
#include <functional>
#include "Engine/Types.h"

namespace Engine {
	class IRenderContext; // 前向声明
	enum class EventType {
		WindowResize, KeyPress, KeyRelease,
		MouseMove, MouseClick, WindowClose, MouseScroll,
		WindowFocusGained, WindowFocusLost,
	};
	struct Event {
		EventType type;
		union {
			struct { int32 width, height; } resize;
			struct { int32 key, scancode, action, mods; } key;
			struct { float64 x, y; } mouseMove;
			struct { int32 button, action, mods; } mouseButton;
			struct { float64 xOffset, yOffset; } mouseScroll;
		};
	};

	class IWindow {
	public:
		//Event Call
		using EventCallbackFn = std::function<void(Event&)>;

		//Deconstructor Func
		virtual ~IWindow() = default;

		virtual void OnUpdate() = 0;
		virtual void PollEvents() = 0;
		/// @brief 阻塞等待下一个事件（或超时后返回）
		/// @param timeoutSec 超时秒数，≤0 表示无限等待
		virtual void WaitEvents(double timeoutSec = 0.0) = 0;
		virtual bool ShouldClose() const = 0;
		/// @brief 设置窗口关闭标志（用于 Exit 菜单项等）
		virtual void SetShouldClose(bool close) = 0;

		// ── 窗口状态查询 ──
		/// @brief 窗口是否获得焦点（激活状态）
		virtual bool IsActive() const = 0;
		/// @brief 窗口是否最小化
		virtual bool IsMinimized() const = 0;
		/// @brief 窗口是否正在被用户拖动调整大小
		virtual bool IsResizing() const = 0;

		virtual IRenderContext* GetContext() = 0;
		/// @brief 当前显示器的内容缩放（1.0 = 96 DPI，1.5 = 150%）
		/// @note UI-DPI-1：UI 初始 scale 必须从窗口取，不得用后端默认值。
		virtual float GetContentScale() const { return 1.0f; }
		/// @brief 切换全屏；不支持的后端可以保持默认 no-op。
		virtual void SetFullscreen(bool fullscreen) { (void)fullscreen; }
		/// @brief 在指定显示器上切换全屏；默认退化为 SetFullscreen(bool)。
		virtual void SetFullscreen(bool fullscreen, int monitorIndex) {
			(void)monitorIndex;
			SetFullscreen(fullscreen);
		}
		/// @brief 当前是否处于全屏。
		virtual bool IsFullscreen() const { return false; }
		/// @brief 已连接显示器数量；无枚举能力的后端返回 1。
		virtual int GetMonitorCount() const { return 1; }
		/// @brief 主显示器索引；未知时返回 0。
		virtual int GetPrimaryMonitorIndex() const { return 0; }
		/// @brief 当前全屏显示器索引；窗口化时返回 0。
		virtual int GetFullscreenMonitorIndex() const { return 0; }
		/// @brief 开关垂直同步（交换间隔）；不支持的后端默认无操作。
		virtual void SetVSync(bool enable) { (void)enable; }
		/// @brief 当前 VSync 是否启用。
		virtual bool IsVSyncEnabled() const { return false; }
		/// Show/hide the OS mouse cursor (default: no-op, always visible).
		virtual void SetCursorVisible(bool visible) { (void)visible; }
		virtual bool IsCursorVisible() const { return true; }
		/// Resize the window (default: no-op).
		virtual void SetWindowSize(int32 width, int32 height) { (void)width; (void)height; }
		virtual void SetEventCallback(const EventCallbackFn& callback) = 0;
		virtual void* GetNativeHandle() const = 0;
	};
}