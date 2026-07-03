#include <epoxy/gl.h>
#include "capture.h"
#include <vector>
#include <cstring>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb/stb_image_write.h>

static void readFlipped(int w, int h, std::vector<unsigned char>& rgb){
    std::vector<unsigned char> raw(w * h * 3);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, raw.data());
    rgb.resize(w * h * 3);
    for (int y = 0; y < h; y++)
        memcpy(&rgb[y * w * 3], &raw[(h - 1 - y) * w * 3], w * 3);
}

bool savePNG(const std::string& path, int w, int h){
    std::vector<unsigned char> rgb;
    readFlipped(w, h, rgb);
    return stbi_write_png(path.c_str(), w, h, 3, rgb.data(), w * 3) != 0;
}

bool VideoCapture::start(const std::string& outPath, int w, int h, int fps){
    w_ = w; h_ = h; out_ = outPath;
    char cmd[1024];
    bool gif = outPath.size() > 4 && outPath.substr(outPath.size()-4) == ".gif";
    if (gif){
        snprintf(cmd, sizeof cmd,
            "ffmpeg -y -loglevel error -f rawvideo -pixel_format rgb24 -video_size %dx%d "
            "-framerate %d -i - -filter_complex '[0:v]split[a][b];[a]palettegen=stats_mode=diff[p];"
            "[b][p]paletteuse=dither=bayer:bayer_scale=4' '%s'",
            w, h, fps, outPath.c_str());
    } else {
        snprintf(cmd, sizeof cmd,
            "ffmpeg -y -loglevel error -f rawvideo -pixel_format rgb24 -video_size %dx%d "
            "-framerate %d -i - -c:v libx264 -pix_fmt yuv420p -crf 20 '%s'",
            w, h, fps, outPath.c_str());
    }
    pipe_ = popen(cmd, "w");
    return pipe_ != nullptr;
}

void VideoCapture::addFrame(){
    if (!pipe_) return;
    std::vector<unsigned char> rgb;
    readFlipped(w_, h_, rgb);
    fwrite(rgb.data(), 1, rgb.size(), pipe_);
}

bool VideoCapture::finish(){
    if (!pipe_) return false;
    int rc = pclose(pipe_);
    pipe_ = nullptr;
    return rc == 0;
}
