#include <epoxy/gl.h>
#include "platform.h"
#include <GLFW/glfw3.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cstdio>
#include <cstring>

#ifndef EGL_PLATFORM_SURFACELESS_MESA
#define EGL_PLATFORM_SURFACELESS_MESA 0x31DD
#endif

bool Platform::initWindow(int w, int h, const std::string& title){
    if (!glfwInit()){ fprintf(stderr, "glfw init failed\n"); return false; }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
    GLFWwindow* window = glfwCreateWindow(w, h, title.c_str(), nullptr, nullptr);
    if (!window){ fprintf(stderr, "window creation failed (no display?)\n"); return false; }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);
    win = window;
    width = w; height = h;
    headless = false;
    return true;
}

bool Platform::initHeadless(int w, int h){
    EGLDisplay dpy = EGL_NO_DISPLAY;
    auto getPlat = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    if (getPlat) dpy = getPlat(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
    if (dpy == EGL_NO_DISPLAY) dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (!eglInitialize(dpy, nullptr, nullptr)){ fprintf(stderr, "egl init failed\n"); return false; }
    eglBindAPI(EGL_OPENGL_API);
    EGLint cfgAttr[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_NONE};
    EGLConfig cfg; EGLint n = 0;
    eglChooseConfig(dpy, cfgAttr, &cfg, 1, &n);
    EGLint ctxAttr[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 3,
        EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
    EGLContext ctx = eglCreateContext(dpy, n ? cfg : nullptr, EGL_NO_CONTEXT, ctxAttr);
    if (ctx == EGL_NO_CONTEXT){ fprintf(stderr, "egl context failed\n"); return false; }
    if (!eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx)){
        fprintf(stderr, "egl makecurrent failed 0x%x\n", eglGetError());
        return false;
    }
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glGenTextures(1, &colorTex);
    glBindTexture(GL_TEXTURE_2D, colorTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colorTex, 0);
    glGenRenderbuffers(1, &depthRB);
    glBindRenderbuffer(GL_RENDERBUFFER, depthRB);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, w, h);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, depthRB);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE){
        fprintf(stderr, "headless fbo incomplete\n");
        return false;
    }
    width = w; height = h;
    headless = true;
    return true;
}

void Platform::poll(Input& in){
    memset(in.keysDown, 0, sizeof in.keysDown);
    memset(in.mousePressed, 0, sizeof in.mousePressed);
    if (headless){ return; }
    GLFWwindow* w = (GLFWwindow*)win;
    glfwPollEvents();
    for (int k = 32; k < 349; k++){
        bool now = glfwGetKey(w, k) == GLFW_PRESS;
        in.keysDown[k] = now && !in.keys[k];
        in.keys[k] = now;
    }
    for (int b = 0; b < 3; b++){
        bool now = glfwGetMouseButton(w, b) == GLFW_PRESS;
        in.mousePressed[b] = now && !in.mouseDown[b];
        in.mouseDown[b] = now;
    }
    glfwGetCursorPos(w, &in.mouseX, &in.mouseY);
    in.axisH = (in.keys[GLFW_KEY_D]||in.keys[GLFW_KEY_RIGHT] ? 1.f : 0.f)
             - (in.keys[GLFW_KEY_A]||in.keys[GLFW_KEY_LEFT] ? 1.f : 0.f);
    in.axisV = (in.keys[GLFW_KEY_W]||in.keys[GLFW_KEY_UP] ? 1.f : 0.f)
             - (in.keys[GLFW_KEY_S]||in.keys[GLFW_KEY_DOWN] ? 1.f : 0.f);
    if (glfwGetKey(w, GLFW_KEY_ESCAPE) == GLFW_PRESS) in.quit = true;
}

void Platform::swap(){
    if (!headless) glfwSwapBuffers((GLFWwindow*)win);
    else glFinish();
}

bool Platform::shouldClose(){
    if (headless) return false;
    return glfwWindowShouldClose((GLFWwindow*)win);
}

void Platform::shutdown(){
    if (!headless && win) glfwDestroyWindow((GLFWwindow*)win);
    if (!headless) glfwTerminate();
}
