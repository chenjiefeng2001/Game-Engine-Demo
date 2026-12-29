// GlfwWindow VSync toggle: SetVSync must apply glfwSwapInterval on
// its own context and restore the caller's current context untouched.

#include <gtest/gtest.h>

#include <GLFW/glfw3.h>

#include <memory>

#include "Engine/Core/IWindow.h"
#include "Engine/Platform/GlfwWindow.h"

using namespace Engine;

namespace {

struct GlfwGuard {
    bool init = false;
    GlfwGuard() {
        init = glfwInit() != 0;
        if (init) {
            glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
            glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
            glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
            glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        }
    }
    ~GlfwGuard() {
        if (init) glfwTerminate();
    }
};

} // namespace

TEST(WindowVSync, ToggleAppliesAndRestoresCurrentContext) {
    GlfwGuard guard;
    if (!guard.init) GTEST_SKIP() << "glfwInit failed; window test skipped";
    GLFWwindow* win = glfwCreateWindow(1, 1, "vsync-a", nullptr, nullptr);
    GLFWwindow* other = glfwCreateWindow(1, 1, "vsync-b", nullptr, nullptr);
    if (!win || !other) {
        if (win) glfwDestroyWindow(win);
        if (other) glfwDestroyWindow(other);
        GTEST_SKIP() << "hidden windows unavailable";
    }

    {
        GlfwWindow window(win, nullptr);
        // GLFW initializes every new context with swap interval 1 (vsync on);
        // reporting false here would also make SetVSync(false) a no-op.
        EXPECT_TRUE(window.IsVSyncEnabled());
        glfwMakeContextCurrent(other);
        window.SetVSync(false);
        EXPECT_FALSE(window.IsVSyncEnabled());
        // Caller's current context must be untouched by the toggle.
        EXPECT_EQ(glfwGetCurrentContext(), other);
        window.SetVSync(true);
        EXPECT_TRUE(window.IsVSyncEnabled());
        EXPECT_EQ(glfwGetCurrentContext(), other);
        glfwMakeContextCurrent(nullptr);
    } // GlfwWindow dtor destroys the native window

    glfwDestroyWindow(other);
}

TEST(WindowCursor, ToggleAppliesToGlfwInputMode) {
    GlfwGuard guard;
    if (!guard.init) GTEST_SKIP() << "glfwInit failed; window test skipped";
    GLFWwindow* win = glfwCreateWindow(1, 1, "cursor-a", nullptr, nullptr);
    if (!win) {
        glfwTerminate();
        GTEST_SKIP() << "hidden windows unavailable";
    }
    {
        GlfwWindow window(win, nullptr);
        EXPECT_TRUE(window.IsCursorVisible());
        window.SetCursorVisible(false);
        EXPECT_FALSE(window.IsCursorVisible());
        EXPECT_EQ(glfwGetInputMode(win, GLFW_CURSOR), GLFW_CURSOR_HIDDEN);
        window.SetCursorVisible(true);
        EXPECT_TRUE(window.IsCursorVisible());
        EXPECT_EQ(glfwGetInputMode(win, GLFW_CURSOR), GLFW_CURSOR_NORMAL);
    } // GlfwWindow dtor destroys the native window
}

TEST(WindowSize, SetWindowSizeAppliesToGlfwWindow) {
    GlfwGuard guard;
    if (!guard.init) GTEST_SKIP() << "glfwInit failed; window test skipped";
    GLFWwindow* win = glfwCreateWindow(1, 1, "size-a", nullptr, nullptr);
    if (!win) {
        glfwTerminate();
        GTEST_SKIP() << "hidden windows unavailable";
    }
    {
        GlfwWindow window(win, nullptr);
        window.SetWindowSize(320, 240);
        int w = 0, h = 0;
        glfwGetWindowSize(win, &w, &h);
        EXPECT_EQ(w, 320);
        EXPECT_EQ(h, 240);
        // Non-positive sizes are ignored.
        window.SetWindowSize(0, 100);
        glfwGetWindowSize(win, &w, &h);
        EXPECT_EQ(w, 320);
        EXPECT_EQ(h, 240);
    } // GlfwWindow dtor destroys the native window
}
