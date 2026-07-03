#pragma once
#include <string>
#include <cstdio>

// reads current framebuffer and writes PNG (flipped to top-down)
bool savePNG(const std::string& path, int w, int h);

// streams raw frames into ffmpeg to produce a GIF or mp4
class VideoCapture {
public:
    bool start(const std::string& outPath, int w, int h, int fps);
    void addFrame();        // reads current framebuffer
    bool finish();
private:
    FILE* pipe_ = nullptr;
    int w_ = 0, h_ = 0;
    std::string out_;
};
