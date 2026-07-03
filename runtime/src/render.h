#pragma once
#include "scene.h"
#include "text.h"

struct DrawStats { int drawCalls = 0; };

class RenderEngine {
public:
    bool init(AppData& app);
    // renders scene from its main (highest-depth enabled) camera into the
    // currently bound framebuffer of size w x h
    void drawScene(Scene& s, int w, int h);
    void shutdown();

    AppData* app = nullptr;
    unsigned litProg = 0, skyProg = 0, shadowProg = 0, textProg = 0;
    unsigned shadowFBO = 0, shadowTex = 0;
    int shadowSize = 2048;
    unsigned whiteTex = 0, bumpTex = 0;
    std::map<std::string, SubMesh> builtins;
    DrawStats stats;
    float aspectOverride = 0;

    TextEngine text;
    SubMesh* builtinMesh(const std::string& name);
    void uploadMesh(SubMesh& m);
    unsigned textureGL(int idx);

private:
    void drawGeometry(Scene& s, const mat4& vp, unsigned prog, bool shadowPass,
                      const mat4* lightVP, const vec3& camPos);
    void bindMaterial(Scene& s, const Material& m, unsigned prog, const vec3& camPos);
    mat4 computeLightVP(Scene& s, int lightEnt, vec3& outDir);
};
