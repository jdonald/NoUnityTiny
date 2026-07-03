#include <epoxy/gl.h>
#include "text.h"
#include <cstdio>

#define STB_TRUETYPE_IMPLEMENTATION
#include <stb/stb_truetype.h>

static const char* TXT_VS = R"GLSL(
#version 330 core
layout(location=0) in vec4 aPosUV;   // xy pos, zw uv
uniform mat4 uMVP;
out vec2 vUV;
void main(){ vUV = aPosUV.zw; gl_Position = uMVP * vec4(aPosUV.xy, 0.0, 1.0); }
)GLSL";

static const char* TXT_FS = R"GLSL(
#version 330 core
in vec2 vUV; out vec4 frag;
uniform sampler2D uAtlas; uniform vec4 uColor;
void main(){
    float a = texture(uAtlas, vUV).r;
    frag = vec4(uColor.rgb, uColor.a * a);
}
)GLSL";

static unsigned compileProg(const char* vs, const char* fs){
    auto sh = [&](GLenum ty, const char* src){
        unsigned s = glCreateShader(ty);
        glShaderSource(s,1,&src,nullptr); glCompileShader(s);
        int ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok){ char log[1024]; glGetShaderInfoLog(s,1024,nullptr,log); fprintf(stderr,"text shader: %s\n",log); }
        return s;
    };
    unsigned p = glCreateProgram();
    unsigned v = sh(GL_VERTEX_SHADER,vs), f = sh(GL_FRAGMENT_SHADER,fs);
    glAttachShader(p,v); glAttachShader(p,f); glLinkProgram(p);
    glDeleteShader(v); glDeleteShader(f);
    return p;
}

void TextEngine::init(AppData& a){
    app = &a;
    fonts.resize(a.fonts.size());
    prog = compileProg(TXT_VS, TXT_FS);
    glGenVertexArrays(1,&vao); glBindVertexArray(vao);
    glGenBuffers(1,&vbo); glBindBuffer(GL_ARRAY_BUFFER,vbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0,4,GL_FLOAT,GL_FALSE,0,0);
    glBindVertexArray(0);
}

TextEngine::Font* TextEngine::font(int idx){
    if (idx < 0 || idx >= (int)fonts.size()) return fonts.empty()? nullptr : &fonts[0];
    Font& f = fonts[idx];
    if (f.ready) return &f;
    FontAsset& fa = app->fonts[idx];
    if (fa.data.empty()) return nullptr;
    const int W = 1024, H = 1024;
    std::vector<unsigned char> bitmap(W*H, 0);
    stbtt_bakedchar baked[96];
    stbtt_BakeFontBitmap(fa.data.data(), 0, f.bakePx, bitmap.data(), W, H, 32, 96, baked);
    stbtt_fontinfo info;
    stbtt_InitFont(&info, fa.data.data(), 0);
    int asc, desc, gap;
    stbtt_GetFontVMetrics(&info, &asc, &desc, &gap);
    f.ascent = asc * stbtt_ScaleForPixelHeight(&info, f.bakePx);
    for (int i = 0; i < 96; i++){
        stbtt_bakedchar& b = baked[i];
        Glyph& g = f.glyphs[i];
        g.x0 = b.xoff; g.y0 = b.yoff;
        g.x1 = b.xoff + (b.x1-b.x0); g.y1 = b.yoff + (b.y1-b.y0);
        g.u0 = b.x0/(float)W; g.v0 = b.y0/(float)H;
        g.u1 = b.x1/(float)W; g.v1 = b.y1/(float)H;
        g.adv = b.xadvance;
    }
    glGenTextures(1, &f.tex);
    glBindTexture(GL_TEXTURE_2D, f.tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, W, H, 0, GL_RED, GL_UNSIGNED_BYTE, bitmap.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    f.ready = true;
    return &f;
}

void TextEngine::draw(Scene& s, int w, int h, const mat4* worldVP){
    if (s.texts.empty()) return;
    glUseProgram(prog);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glBindVertexArray(vao);
    float canvasScale = h / 1080.0f;  // matches how the sample GIFs were captured

    for (size_t ei = 0; ei < s.entities.size(); ei++){
        Entity& e = s.entities[ei];
        if (e.text < 0 || !s.activeInHierarchy((int)ei)) continue;
        TextComp& tc = s.texts[e.text];
        Font* f = font(tc.font);
        if (!f || tc.content.empty()) continue;

        float px = tc.screenSize * canvasScale * 0.75f; // TMP font size -> px (approx)
        float scale = px / f->bakePx;
        // measure
        float width = 0;
        for (char c : tc.content){
            if (c < 32 || c > 126) continue;
            width += f->glyphs[c-32].adv * scale;
        }
        float x0;
        float sx = tc.anchorFrac.x * w + tc.screenPos.x * canvasScale;
        float sy = tc.anchorFrac.y * h + tc.screenPos.y * canvasScale;
        if (tc.align == 2) x0 = sx - width/2;
        else if (tc.align == 4) x0 = sx - width;
        else x0 = sx;
        float baseline = sy - px*0.35f; // roughly vertical center

        std::vector<float> verts;
        float x = x0;
        for (char c : tc.content){
            if (c < 32 || c > 126) continue;
            Glyph& g = f->glyphs[c-32];
            float gx0 = x + g.x0*scale, gy0 = baseline - g.y0*scale;
            float gx1 = x + g.x1*scale, gy1 = baseline - g.y1*scale;
            float q[6][4] = {
                {gx0,gy0,g.u0,g.v0},{gx1,gy0,g.u1,g.v0},{gx0,gy1,g.u0,g.v1},
                {gx1,gy0,g.u1,g.v0},{gx1,gy1,g.u1,g.v1},{gx0,gy1,g.u0,g.v1}};
            for (auto& vq : q) verts.insert(verts.end(), vq, vq+4);
            x += g.adv*scale;
        }
        if (verts.empty()) continue;
        mat4 mvp = mortho(0, (float)w, 0, (float)h, -1, 1);
        glUniformMatrix4fv(glGetUniformLocation(prog,"uMVP"),1,GL_FALSE,mvp.m);
        glUniform4f(glGetUniformLocation(prog,"uColor"), tc.color.x, tc.color.y, tc.color.z, tc.color.w);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, f->tex);
        glUniform1i(glGetUniformLocation(prog,"uAtlas"),0);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferData(GL_ARRAY_BUFFER, verts.size()*4, verts.data(), GL_DYNAMIC_DRAW);
        glDrawArrays(GL_TRIANGLES, 0, (int)verts.size()/4);
    }
    glBindVertexArray(0);
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    (void)worldVP;
}
