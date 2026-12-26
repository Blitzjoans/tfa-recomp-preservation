// There is no GLFW on Android: SDL3 makes the window and reads the input (ps2_platform.h). What the desktop's code names of
// it - the GS's OpenGL renderer, the input taps of GLFW's window, the pads' names - never runs under SDL3's window; these
// stand for it at the link and answer "none".
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

extern "C"
{
    GLFWwindow *glfwCreateWindow(int, int, const char *, GLFWmonitor *, GLFWwindow *) { return nullptr; }
    void glfwDestroyWindow(GLFWwindow *) {}
    void glfwDefaultWindowHints(void) {}
    void glfwWindowHint(int, int) {}
    GLFWwindow *glfwGetCurrentContext(void) { return nullptr; }
    void glfwMakeContextCurrent(GLFWwindow *) {}
    int glfwExtensionSupported(const char *) { return GLFW_FALSE; }
    GLFWglproc glfwGetProcAddress(const char *) { return nullptr; }
    int glfwGetWindowAttrib(GLFWwindow *, int) { return 0; }
    int glfwGetInputMode(GLFWwindow *, int) { return 0; }
    void glfwSetInputMode(GLFWwindow *, int, int) {}
    const char *glfwGetGamepadName(int) { return nullptr; }
    const char *glfwGetJoystickGUID(int) { return nullptr; }
    GLFWcharfun glfwSetCharCallback(GLFWwindow *, GLFWcharfun) { return nullptr; }
    GLFWkeyfun glfwSetKeyCallback(GLFWwindow *, GLFWkeyfun) { return nullptr; }
    GLFWscrollfun glfwSetScrollCallback(GLFWwindow *, GLFWscrollfun) { return nullptr; }
    GLFWmousebuttonfun glfwSetMouseButtonCallback(GLFWwindow *, GLFWmousebuttonfun) { return nullptr; }
    GLFWcursorposfun glfwSetCursorPosCallback(GLFWwindow *, GLFWcursorposfun) { return nullptr; }
    GLFWwindowfocusfun glfwSetWindowFocusCallback(GLFWwindow *, GLFWwindowfocusfun) { return nullptr; }
    GLFWwindowiconifyfun glfwSetWindowIconifyCallback(GLFWwindow *, GLFWwindowiconifyfun) { return nullptr; }
}
