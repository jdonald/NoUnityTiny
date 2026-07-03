#pragma once
#include <string>

struct Input {
    bool keys[512] = {};        // GLFW key codes
    bool keysDown[512] = {};    // pressed this frame
    double mouseX = 0, mouseY = 0;
    bool mouseDown[3] = {}, mousePressed[3] = {};
    float axisH = 0, axisV = 0; // WASD/arrows
    bool quit = false;
};

class Platform {
public:
    bool initWindow(int w, int h, const std::string& title);
    bool initHeadless(int w, int h);
    void poll(Input& in);
    void swap();
    bool shouldClose();
    void shutdown();
    int width = 0, height = 0;
    bool headless = false;
    void* win = nullptr;      // GLFWwindow*
    unsigned fbo = 0, colorTex = 0, depthRB = 0; // headless target
};
