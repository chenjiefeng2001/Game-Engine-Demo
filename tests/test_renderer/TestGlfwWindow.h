#pragma once

#include <GLFW/glfw3.h>

namespace Engine {
namespace Test {

/// Owns a GLFW window and terminates GLFW after all later-declared locals
/// (factory, render context, shader, renderer, mesh caches) have been
/// destroyed. Destroying the window first leaves GL object destructors
/// calling into a torn-down context, which crashes inside the Mesa dispatch
/// table on Linux.
struct ScopedGlfwWindow {
    GLFWwindow* window;

    explicit ScopedGlfwWindow(GLFWwindow* w) : window(w) {}

    ~ScopedGlfwWindow() {
        if (window) {
            if (glfwGetCurrentContext() == window) {
                glfwMakeContextCurrent(nullptr);
            }
            glfwDestroyWindow(window);
            window = nullptr;
        }
        glfwTerminate();
    }

    ScopedGlfwWindow(const ScopedGlfwWindow&) = delete;
    ScopedGlfwWindow& operator=(const ScopedGlfwWindow&) = delete;
};

} // namespace Test
} // namespace Engine
