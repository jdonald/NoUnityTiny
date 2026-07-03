#pragma once
#include "scene.h"

// stb_truetype-based text rendering. Fonts are baked into a GL atlas on
// first use; text is drawn as textured quads either in a screen-space
// overlay (TextMeshProUGUI) or as world-space quads (TextMeshPro 3D).
class TextEngine {
public:
    void init(AppData& app);
    // draws all active text components; screen-space uses a canvas scaled
    // from the 800x600 reference to the actual framebuffer size.
    void draw(Scene& s, int w, int h, const mat4* worldVP);
    struct Glyph { float x0,y0,x1,y1, u0,v0,u1,v1, adv; };
private:
    struct Font {
        unsigned tex = 0;
        float bakePx = 64;
        Glyph glyphs[96]; // ascii 32..127
        bool ready = false;
        float ascent = 0;
    };
    std::vector<Font> fonts;
    AppData* app = nullptr;
    unsigned prog = 0, vao = 0, vbo = 0;
    Font* font(int idx);
};
