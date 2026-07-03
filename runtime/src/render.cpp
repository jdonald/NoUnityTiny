#include <epoxy/gl.h>
#include "render.h"
#include <cstdio>
#include <cstdlib>
#include <algorithm>

#define STB_IMAGE_IMPLEMENTATION
#include <stb/stb_image.h>

// ---------------------------------------------------------------- shaders

static const char* LIT_VS = R"GLSL(
#version 330 core
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNrm;
layout(location=2) in vec4 aTan;
layout(location=3) in vec2 aUV;
layout(location=4) in vec4 aCol;
layout(location=5) in vec4 aBoneW;
layout(location=6) in vec4 aBoneI;
uniform mat4 uModel, uVP, uLightVP;
uniform mat4 uBones[80];
uniform int uSkinned;
out vec3 vWorld; out vec3 vNrm; out vec2 vUV; out vec4 vCol; out vec4 vShadow;
void main(){
    mat4 M = uModel;
    if (uSkinned == 1){
        mat4 S = uBones[int(aBoneI.x)]*aBoneW.x + uBones[int(aBoneI.y)]*aBoneW.y
               + uBones[int(aBoneI.z)]*aBoneW.z + uBones[int(aBoneI.w)]*aBoneW.w;
        M = S;
    }
    vec4 wp = M * vec4(aPos,1.0);
    vWorld = wp.xyz;
    vNrm = normalize(mat3(M) * aNrm);
    vUV = aUV;
    vCol = aCol;
    vShadow = uLightVP * vec4(wp.xyz, 1.0);
    gl_Position = uVP * wp;
}
)GLSL";

static const char* LIT_FS = R"GLSL(
#version 330 core
in vec3 vWorld; in vec3 vNrm; in vec2 vUV; in vec4 vCol; in vec4 vShadow;
out vec4 frag;
uniform vec4 uBaseColor; uniform vec4 uST;
uniform sampler2D uBaseMap; uniform int uHasBaseMap;
uniform vec3 uEmission;
uniform float uMetallic, uSmoothness;
uniform int uUnlit, uAlphaClip; uniform float uCutoff;
uniform int uUseVertexColor;
// ambient
uniform int uAmbientMode; uniform vec3 uAmbSky, uAmbEq, uAmbGround; uniform float uAmbIntensity;
// main light
uniform vec3 uMainDir, uMainColor; uniform float uShadowStrength;
uniform sampler2DShadow uShadowMap; uniform int uHasShadow; uniform float uShadowTexel;
// additional lights
uniform int uNumLights;
uniform vec4 uLightPos[8];      // xyz pos, w: 1=point 2=spot
uniform vec4 uLightColor[8];    // rgb color*intensity, w: 1/range^2
uniform vec4 uLightDir[8];      // xyz dir, w unused
uniform vec4 uLightSpot[8];     // x cos(outer/2), y 1/(cosInner-cosOuter)
// fog
uniform int uFogMode; uniform vec3 uFogColor; uniform vec3 uFogParams; // density,start,end
uniform vec3 uCamPos;

uniform int uGammaPipe;
vec3 srgb2lin(vec3 c){ return uGammaPipe == 1 ? c : pow(c, vec3(2.2)); }

float shadowFactor(){
    if (uHasShadow == 0) return 1.0;
    vec3 p = vShadow.xyz / vShadow.w;
    p = p * 0.5 + 0.5;
    if (p.x < 0.0 || p.x > 1.0 || p.y < 0.0 || p.y > 1.0 || p.z > 1.0) return 1.0;
    float s = 0.0;
    for (int i = -1; i <= 1; i++)
      for (int j = -1; j <= 1; j++)
        s += texture(uShadowMap, vec3(p.xy + vec2(i,j)*uShadowTexel, p.z));
    s /= 9.0;
    return mix(1.0 - uShadowStrength, 1.0, s);
}

vec3 shade(vec3 albedo, vec3 N, vec3 V){
    vec3 amb;
    if (uAmbientMode == 1){ // trilight
        float u = N.y * 0.5 + 0.5;
        vec3 low = mix(uAmbGround, uAmbEq, clamp(u*2.0,0.0,1.0));
        amb = mix(low, uAmbSky, clamp(u*2.0-1.0,0.0,1.0));
    } else {
        amb = uAmbSky;
    }
    amb *= uAmbIntensity;
    float rough = 1.0 - uSmoothness;
    float a2 = max(rough*rough*rough*rough, 1e-4);
    vec3 spec0 = mix(vec3(0.04), albedo, uMetallic);
    vec3 diffAlbedo = albedo * (1.0 - uMetallic);
    vec3 col = amb * albedo;
    // main directional
    {
        vec3 L = -uMainDir;
        float nl = max(dot(N,L), 0.0);
        float sh = shadowFactor();
        vec3 H = normalize(L + V);
        float nh = max(dot(N,H), 0.0);
        float d = nh*nh*(a2-1.0)+1.0;
        float specD = a2 / (3.14159*d*d);
        vec3 direct = (diffAlbedo + spec0 * specD * 0.25) * uMainColor * nl * sh;
        col += direct;
    }
    for (int i = 0; i < uNumLights; i++){
        vec3 toL = uLightPos[i].xyz - vWorld;
        float dist2 = dot(toL,toL);
        vec3 L = toL * inversesqrt(max(dist2,1e-6));
        float lr2 = dist2 * uLightColor[i].w;            // (d/range)^2
        float fade = clamp(1.0 - lr2*lr2, 0.0, 1.0);
        float atten = fade * fade / (1.0 + 0.35 * dist2);
        if (uLightPos[i].w < 0.5){ // extra directional
            L = -uLightDir[i].xyz;
            atten = 1.0;
        } else if (uLightPos[i].w > 1.5){ // spot
            float cd = dot(-L, uLightDir[i].xyz);
            float t = clamp((cd - uLightSpot[i].x) * uLightSpot[i].y, 0.0, 1.0);
            atten *= t * t;
        }
        float nl = max(dot(N,L), 0.0);
        vec3 H = normalize(L + V);
        float nh = max(dot(N,H), 0.0);
        float d = nh*nh*(a2-1.0)+1.0;
        float specD = a2 / (3.14159*d*d);
        col += (diffAlbedo + spec0 * specD * 0.25) * uLightColor[i].rgb * nl * atten;
    }
    col += uEmission;
    return col;
}

uniform int uDebugMode;
void main(){
    vec4 base = uBaseColor;
    if (uUseVertexColor == 1) base *= vCol;
    if (uHasBaseMap == 1){
        vec4 t = texture(uBaseMap, vUV * uST.xy + uST.zw);
        base *= vec4(srgb2lin(t.rgb), t.a);
    }
    if (uAlphaClip == 1 && base.a < uCutoff) discard;
    vec3 col;
    if (uUnlit == 1) col = base.rgb;
    else {
        vec3 N = normalize(vNrm);
        vec3 V = normalize(uCamPos - vWorld);
        if (!gl_FrontFacing) N = -N;
        col = shade(base.rgb, N, V);
    }
    if (uFogMode > 0){
        float dist = length(vWorld - uCamPos);
        float f = 1.0;
        if (uFogMode == 1) f = clamp((uFogParams.z - dist)/(uFogParams.z - uFogParams.y), 0.0, 1.0);
        else if (uFogMode == 2) f = exp(-uFogParams.x*dist);
        else if (uFogMode == 3) f = exp(-uFogParams.x*uFogParams.x*dist*dist);
        col = mix(uFogColor, col, clamp(f,0.0,1.0));
    }
    if (uGammaPipe == 0) col = pow(max(col, vec3(0.0)), vec3(1.0/2.2));
    if (uDebugMode == 1){
        vec3 N = normalize(vNrm);
        if (!gl_FrontFacing) N = -N;
        col = vec3(max(dot(N, -uMainDir), 0.0));
    } else if (uDebugMode == 2){
        col = normalize(vNrm) * 0.5 + 0.5;
    } else if (uDebugMode == 3){
        col = vec3(shadowFactor());
    }
    frag = vec4(col, base.a);
}
)GLSL";

static const char* SKY_VS = R"GLSL(
#version 330 core
layout(location=0) in vec2 aPos;
uniform mat4 uInvVP;
out vec3 vDir;
void main(){
    vec4 p = uInvVP * vec4(aPos, 1.0, 1.0);
    vDir = p.xyz / p.w;
    gl_Position = vec4(aPos, 0.999999, 1.0);
}
)GLSL";

static const char* SKY_FS = R"GLSL(
#version 330 core
in vec3 vDir; out vec4 frag;
uniform vec3 uSunDir; uniform vec3 uSkyTint, uGroundColor;
uniform float uExposure, uAtmosphere, uSunSize;
uniform int uGammaPipe;
uniform vec3 uCamPos;
void main(){
    vec3 d = normalize(vDir - uCamPos);
    float h = d.y;
    // crude approximation of Unity's procedural skybox
    vec3 zenith = uSkyTint * vec3(0.75, 0.95, 1.35);
    vec3 horizon = mix(vec3(1.0), uSkyTint * 1.4, 0.35);
    vec3 sky = mix(horizon, zenith, pow(clamp(h, 0.0, 1.0), 0.5 / max(uAtmosphere, 0.05)));
    vec3 col = h >= 0.0 ? sky : mix(horizon, uGroundColor, clamp(-h*6.0, 0.0, 1.0));
    float sd = max(dot(d, -uSunDir), 0.0);
    float sun = smoothstep(1.0 - uSunSize*uSunSize*8.0, 1.0 - uSunSize*uSunSize*2.0, sd);
    col += vec3(1.0, 0.96, 0.9) * sun * step(0.0, h);
    col *= uExposure;
    if (uGammaPipe == 0) col = pow(max(col, vec3(0.0)), vec3(1.0/2.2));
    frag = vec4(col, 1.0);
}
)GLSL";

static const char* SHADOW_VS = R"GLSL(
#version 330 core
layout(location=0) in vec3 aPos;
layout(location=5) in vec4 aBoneW;
layout(location=6) in vec4 aBoneI;
uniform mat4 uModel, uVP;
uniform mat4 uBones[80];
uniform int uSkinned;
void main(){
    mat4 M = uModel;
    if (uSkinned == 1){
        M = uBones[int(aBoneI.x)]*aBoneW.x + uBones[int(aBoneI.y)]*aBoneW.y
          + uBones[int(aBoneI.z)]*aBoneW.z + uBones[int(aBoneI.w)]*aBoneW.w;
    }
    gl_Position = uVP * (M * vec4(aPos,1.0));
}
)GLSL";

static const char* SHADOW_FS = R"GLSL(
#version 330 core
void main(){}
)GLSL";

// ---------------------------------------------------------------- helpers

static unsigned compile(const char* vs, const char* fs, const char* tag){
    auto sh = [&](GLenum ty, const char* src)->unsigned{
        unsigned s = glCreateShader(ty);
        glShaderSource(s, 1, &src, nullptr);
        glCompileShader(s);
        int ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok){ char log[2048]; glGetShaderInfoLog(s, 2048, nullptr, log);
            fprintf(stderr, "shader %s: %s\n", tag, log); }
        return s;
    };
    unsigned p = glCreateProgram();
    unsigned v = sh(GL_VERTEX_SHADER, vs), f = sh(GL_FRAGMENT_SHADER, fs);
    glAttachShader(p, v); glAttachShader(p, f);
    glLinkProgram(p);
    int ok; glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok){ char log[2048]; glGetProgramInfoLog(p, 2048, nullptr, log);
        fprintf(stderr, "link %s: %s\n", tag, log); }
    glDeleteShader(v); glDeleteShader(f);
    return p;
}

static void setM(unsigned p, const char* n, const mat4& m){ glUniformMatrix4fv(glGetUniformLocation(p,n),1,GL_FALSE,m.m); }
static void set3(unsigned p, const char* n, const vec3& v){ glUniform3f(glGetUniformLocation(p,n),v.x,v.y,v.z); }
static void set4(unsigned p, const char* n, const vec4& v){ glUniform4f(glGetUniformLocation(p,n),v.x,v.y,v.z,v.w); }
static void setI(unsigned p, const char* n, int v){ glUniform1i(glGetUniformLocation(p,n),v); }
static void setF(unsigned p, const char* n, float v){ glUniform1f(glGetUniformLocation(p,n),v); }
static bool gammaPipe(){ static int v = -1; if (v < 0) v = getenv("NUT_GAMMA") ? 1 : 0; return v == 1; }
static vec3 lin(const vec4& c){ if (gammaPipe()) return {c.x,c.y,c.z}; return {powf(c.x,2.2f), powf(c.y,2.2f), powf(c.z,2.2f)}; }
static vec3 lin3(const vec3& c){ if (gammaPipe()) return {c.x,c.y,c.z}; return {powf(c.x,2.2f), powf(c.y,2.2f), powf(c.z,2.2f)}; }

void RenderEngine::uploadMesh(SubMesh& m){
    if (m.vao && !m.dirty) return;
    if (!m.vao){
        glGenVertexArrays(1, &m.vao);
        glGenBuffers(1, &m.vbo);
        glGenBuffers(1, &m.ebo);
    }
    m.dirty = false;
    glBindVertexArray(m.vao);
    size_t nv = m.pos.size()/3;
    // interleave into one VBO: pos3 nrm3 tan4 uv2 col4 bw4 bi4  (24 floats)
    std::vector<float> v(nv * 24, 0.f);
    for (size_t i = 0; i < nv; i++){
        float* d = &v[i*24];
        d[0]=m.pos[i*3]; d[1]=m.pos[i*3+1]; d[2]=m.pos[i*3+2];
        if (!m.nrm.empty()){ d[3]=m.nrm[i*3]; d[4]=m.nrm[i*3+1]; d[5]=m.nrm[i*3+2]; }
        else d[4]=1;
        if (!m.tan.empty()){ d[6]=m.tan[i*4]; d[7]=m.tan[i*4+1]; d[8]=m.tan[i*4+2]; d[9]=m.tan[i*4+3]; }
        if (!m.uv0.empty()){ d[10]=m.uv0[i*2]; d[11]=m.uv0[i*2+1]; }
        if (!m.col.empty()){ d[12]=m.col[i*4]; d[13]=m.col[i*4+1]; d[14]=m.col[i*4+2]; d[15]=m.col[i*4+3]; }
        else { d[12]=d[13]=d[14]=d[15]=1; }
        if (!m.boneW.empty()){
            d[16]=m.boneW[i*4]; d[17]=m.boneW[i*4+1]; d[18]=m.boneW[i*4+2]; d[19]=m.boneW[i*4+3];
            d[20]=m.boneIdx[i*4]; d[21]=m.boneIdx[i*4+1]; d[22]=m.boneIdx[i*4+2]; d[23]=m.boneIdx[i*4+3];
        } else d[16]=1;
    }
    glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
    glBufferData(GL_ARRAY_BUFFER, v.size()*4, v.data(), GL_DYNAMIC_DRAW);
    const int stride = 24*4;
    glEnableVertexAttribArray(0); glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,stride,(void*)0);
    glEnableVertexAttribArray(1); glVertexAttribPointer(1,3,GL_FLOAT,GL_FALSE,stride,(void*)(3*4));
    glEnableVertexAttribArray(2); glVertexAttribPointer(2,4,GL_FLOAT,GL_FALSE,stride,(void*)(6*4));
    glEnableVertexAttribArray(3); glVertexAttribPointer(3,2,GL_FLOAT,GL_FALSE,stride,(void*)(10*4));
    glEnableVertexAttribArray(4); glVertexAttribPointer(4,4,GL_FLOAT,GL_FALSE,stride,(void*)(12*4));
    glEnableVertexAttribArray(5); glVertexAttribPointer(5,4,GL_FLOAT,GL_FALSE,stride,(void*)(16*4));
    glEnableVertexAttribArray(6); glVertexAttribPointer(6,4,GL_FLOAT,GL_FALSE,stride,(void*)(20*4));
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, m.idx.size()*4, m.idx.data(), GL_DYNAMIC_DRAW);
    glBindVertexArray(0);
}

unsigned RenderEngine::textureGL(int idx){
    if (idx < 0 || idx >= (int)app->textures.size()) return whiteTex;
    TextureAsset& t = app->textures[idx];
    if (t.gl) return t.gl;
    std::string path = app->dataDir + "/" + t.file;
    stbi_set_flip_vertically_on_load(1);
    int w, h, n;
    unsigned char* data = stbi_load(path.c_str(), &w, &h, &n, 4);
    if (!data){ fprintf(stderr, "texture load failed: %s\n", path.c_str()); t.gl = whiteTex; return whiteTex; }
    glGenTextures(1, &t.gl);
    glBindTexture(GL_TEXTURE_2D, t.gl);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, t.repeat?GL_REPEAT:GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, t.repeat?GL_REPEAT:GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, t.linear?GL_LINEAR_MIPMAP_LINEAR:GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, t.linear?GL_LINEAR:GL_NEAREST);
    stbi_image_free(data);
    t.w = w; t.h = h;
    return t.gl;
}

// ------------------------- builtin primitives (Unity dimensions) ---------

static void addQuadFace(SubMesh& m, vec3 o, vec3 du, vec3 dv, vec3 n, int su=1, int sv=1){
    for (int j = 0; j <= sv; j++) for (int i = 0; i <= su; i++){
        vec3 p = o + du*((float)i/su) + dv*((float)j/sv);
        m.pos.insert(m.pos.end(), {p.x,p.y,p.z});
        m.nrm.insert(m.nrm.end(), {n.x,n.y,n.z});
        m.uv0.insert(m.uv0.end(), {(float)i/su, (float)j/sv});
    }
    uint32_t base = (uint32_t)(m.pos.size()/3) - (su+1)*(sv+1);
    for (int j = 0; j < sv; j++) for (int i = 0; i < su; i++){
        uint32_t a = base + j*(su+1)+i, b = a+1, c = a+su+1, d = c+1;
        m.idx.insert(m.idx.end(), {a,c,b,  b,c,d});
    }
}

static SubMesh makeCube(){
    SubMesh m; m.flags = 1|4;
    addQuadFace(m, {-0.5f,-0.5f,-0.5f}, {1,0,0}, {0,1,0}, {0,0,-1});
    addQuadFace(m, { 0.5f,-0.5f, 0.5f}, {-1,0,0}, {0,1,0}, {0,0,1});
    addQuadFace(m, {-0.5f,-0.5f, 0.5f}, {0,0,-1}, {0,1,0}, {-1,0,0});
    addQuadFace(m, { 0.5f,-0.5f,-0.5f}, {0,0,1}, {0,1,0}, {1,0,0});
    addQuadFace(m, {-0.5f, 0.5f,-0.5f}, {1,0,0}, {0,0,1}, {0,1,0});
    addQuadFace(m, {-0.5f,-0.5f, 0.5f}, {1,0,0}, {0,0,-1}, {0,-1,0});
    return m;
}
static SubMesh makeSphere(float r = 0.5f, int seg = 24, int rings = 16){
    SubMesh m; m.flags = 1|4;
    for (int j = 0; j <= rings; j++){
        float phi = 3.14159265f * j / rings;
        for (int i = 0; i <= seg; i++){
            float th = 2*3.14159265f * i / seg;
            vec3 n{ std::sin(phi)*std::cos(th), std::cos(phi), std::sin(phi)*std::sin(th) };
            m.pos.insert(m.pos.end(), {n.x*r, n.y*r, n.z*r});
            m.nrm.insert(m.nrm.end(), {n.x, n.y, n.z});
            m.uv0.insert(m.uv0.end(), {(float)i/seg, 1.f-(float)j/rings});
        }
    }
    for (int j = 0; j < rings; j++) for (int i = 0; i < seg; i++){
        uint32_t a = j*(seg+1)+i, b = a+1, c = a+seg+1, d = c+1;
        m.idx.insert(m.idx.end(), {a,b,c, b,d,c});
    }
    return m;
}
static SubMesh makeCapsule(){ // Unity capsule: radius .5, total height 2
    SubMesh m; m.flags = 1|4;
    int seg = 24, rings = 8;
    float r = 0.5f, half = 0.5f; // cylinder half-height
    // top hemisphere
    for (int j = 0; j <= rings; j++){
        float phi = 3.14159265f*0.5f * j / rings;
        for (int i = 0; i <= seg; i++){
            float th = 2*3.14159265f*i/seg;
            vec3 n{ std::sin(phi)*std::cos(th), std::cos(phi), std::sin(phi)*std::sin(th) };
            m.pos.insert(m.pos.end(), {n.x*r, n.y*r + half, n.z*r});
            m.nrm.insert(m.nrm.end(), {n.x,n.y,n.z});
            m.uv0.insert(m.uv0.end(), {(float)i/seg, 1.f});
        }
    }
    // bottom hemisphere
    for (int j = 0; j <= rings; j++){
        float phi = 3.14159265f*0.5f + 3.14159265f*0.5f * j / rings;
        for (int i = 0; i <= seg; i++){
            float th = 2*3.14159265f*i/seg;
            vec3 n{ std::sin(phi)*std::cos(th), std::cos(phi), std::sin(phi)*std::sin(th) };
            m.pos.insert(m.pos.end(), {n.x*r, n.y*r - half, n.z*r});
            m.nrm.insert(m.nrm.end(), {n.x,n.y,n.z});
            m.uv0.insert(m.uv0.end(), {(float)i/seg, 0.f});
        }
    }
    int rowsTotal = 2*(rings+1);
    for (int j = 0; j < rowsTotal-1; j++) for (int i = 0; i < seg; i++){
        uint32_t a = j*(seg+1)+i, b = a+1, c = a+seg+1, d = c+1;
        m.idx.insert(m.idx.end(), {a,b,c, b,d,c});
    }
    return m;
}
static SubMesh makeCylinder(){ // Unity: radius .5 height 2
    SubMesh m; m.flags = 1|4;
    int seg = 24;
    for (int cap = 0; cap < 2; cap++){
        float y = cap ? -1.f : 1.f;
        for (int i = 0; i <= seg; i++){
            float th = 2*3.14159265f*i/seg;
            float cx = std::cos(th)*0.5f, cz = std::sin(th)*0.5f;
            m.pos.insert(m.pos.end(), {cx, y, cz});
            m.nrm.insert(m.nrm.end(), {std::cos(th), 0, std::sin(th)});
            m.uv0.insert(m.uv0.end(), {(float)i/seg, cap?0.f:1.f});
        }
    }
    for (int i = 0; i < seg; i++){
        uint32_t a = i, b = i+1, c = i+seg+1, d = c+1;
        m.idx.insert(m.idx.end(), {a,b,c, b,d,c});
    }
    // caps
    for (int cap = 0; cap < 2; cap++){
        float y = cap ? -1.f : 1.f, ny = cap ? -1.f : 1.f;
        uint32_t center = (uint32_t)(m.pos.size()/3);
        m.pos.insert(m.pos.end(), {0,y,0}); m.nrm.insert(m.nrm.end(), {0,ny,0}); m.uv0.insert(m.uv0.end(), {0.5f,0.5f});
        uint32_t start = (uint32_t)(m.pos.size()/3);
        for (int i = 0; i <= seg; i++){
            float th = 2*3.14159265f*i/seg;
            m.pos.insert(m.pos.end(), {std::cos(th)*0.5f, y, std::sin(th)*0.5f});
            m.nrm.insert(m.nrm.end(), {0,ny,0});
            m.uv0.insert(m.uv0.end(), {0.5f+std::cos(th)*0.5f, 0.5f+std::sin(th)*0.5f});
        }
        for (int i = 0; i < seg; i++){
            if (cap) m.idx.insert(m.idx.end(), {center, start+(uint32_t)i, start+(uint32_t)i+1});
            else     m.idx.insert(m.idx.end(), {center, start+(uint32_t)i+1, start+(uint32_t)i});
        }
    }
    return m;
}
static SubMesh makePlane(){ // Unity plane 10x10 in XZ
    SubMesh m; m.flags = 1|4;
    addQuadFace(m, {-5,0,-5}, {10,0,0}, {0,0,10}, {0,1,0}, 10, 10);
    // fix winding for +Y normal (du x dv = (0,0,10)x(10,0,0)? recompute): flip
    for (size_t i = 0; i + 2 < m.idx.size(); i += 3) std::swap(m.idx[i+1], m.idx[i+2]);
    return m;
}
static SubMesh makeQuad(){ // Unity quad 1x1 in XY facing -Z
    SubMesh m; m.flags = 1|4;
    addQuadFace(m, {-0.5f,-0.5f,0}, {1,0,0}, {0,1,0}, {0,0,-1});
    return m;
}

SubMesh* RenderEngine::builtinMesh(const std::string& name){
    auto it = builtins.find(name);
    if (it != builtins.end()) return &it->second;
    SubMesh m;
    if (name == "Cube") m = makeCube();
    else if (name == "Sphere") m = makeSphere();
    else if (name == "Capsule") m = makeCapsule();
    else if (name == "Cylinder") m = makeCylinder();
    else if (name == "Plane") m = makePlane();
    else if (name == "Quad") m = makeQuad();
    else return nullptr;
    m.name = name;
    auto& slot = builtins[name] = std::move(m);
    uploadMesh(slot);
    return &slot;
}

// ---------------------------------------------------------------- init

bool RenderEngine::init(AppData& a){
    app = &a;
    litProg = compile(LIT_VS, LIT_FS, "lit");
    skyProg = compile(SKY_VS, SKY_FS, "sky");
    shadowProg = compile(SHADOW_VS, SHADOW_FS, "shadow");

    unsigned char white[4] = {255,255,255,255};
    glGenTextures(1, &whiteTex);
    glBindTexture(GL_TEXTURE_2D, whiteTex);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,white);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);

    glGenTextures(1, &shadowTex);
    glBindTexture(GL_TEXTURE_2D, shadowTex);
    glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT24,shadowSize,shadowSize,0,GL_DEPTH_COMPONENT,GL_FLOAT,nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glGenFramebuffers(1, &shadowFBO);
    glBindFramebuffer(GL_FRAMEBUFFER, shadowFBO);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, shadowTex, 0);
    glDrawBuffer(GL_NONE); glReadBuffer(GL_NONE);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    glEnable(GL_DEPTH_TEST);
    glFrontFace(GL_CW);   // Unity winding: clockwise = front face
    text.init(a);
    return true;
}

// ---------------------------------------------------------------- passes

struct DrawItem {
    int entity, submesh, material;
    SubMesh* mesh;
    float depth;
    bool transparent;
    bool hasXform = false;
    mat4 xform;
};

static void gatherItems(RenderEngine& R, Scene& s, const vec3& camPos, const vec3& camFwd,
                        std::vector<DrawItem>& opaque, std::vector<DrawItem>& transp){
    for (size_t i = 0; i < s.entities.size(); i++){
        Entity& e = s.entities[i];
        if (e.renderer < 0 || !s.activeInHierarchy((int)i)) continue;
        Renderer& r = s.renderers[e.renderer];
        if (!r.enabled) continue;
        std::vector<SubMesh*> meshes;
        if (r.dynamicMesh) meshes.push_back(r.dynamicMesh.get());
        else if (r.model >= 0){
            Model& mo = R.app->models[r.model];
            for (int mi : r.meshes) if (mi >= 0 && mi < (int)mo.meshes.size()) meshes.push_back(&mo.meshes[mi]);
        } else if (!r.builtin.empty()){
            SubMesh* b = R.builtinMesh(r.builtin);
            if (b) meshes.push_back(b);
        }
        vec3 wp = { e.world.m[12], e.world.m[13], e.world.m[14] };
        float depth = dot(wp - camPos, camFwd);
        for (size_t k = 0; k < meshes.size(); k++){
            int mat = -1;
            if (!r.materials.empty()) mat = r.materials[std::min(k, r.materials.size()-1)];
            DrawItem it{(int)i, (int)k, mat, meshes[k], depth, false};
            const Material* m = (mat >= 0 && mat < (int)s.materials.size()) ? &s.materials[mat] : nullptr;
            bool tr = m && (m->surface == 1 || m->queue >= 2900);
            it.transparent = tr;
            (tr ? transp : opaque).push_back(it);
        }
    }
    // particles (mesh mode): one item per particle in emitter-local space
    for (size_t i = 0; i < s.entities.size(); i++){
        Entity& e = s.entities[i];
        if (e.particles < 0 || !s.activeInHierarchy((int)i)) continue;
        ParticleComp& pc = s.particleSystems[e.particles];
        std::vector<SubMesh*> meshes;
        if (pc.model >= 0){
            Model& mo = R.app->models[pc.model];
            for (int mi : pc.meshes) if (mi >= 0 && mi < (int)mo.meshes.size()) meshes.push_back(&mo.meshes[mi]);
        } else {
            SubMesh* b = R.builtinMesh("Quad");
            if (b) meshes.push_back(b);
        }
        if (meshes.empty()) continue;
        for (auto& p : pc.alive){
            // orient along velocity
            vec3 d = normalize(p.vel);
            vec3 axis = cross({0,0,1}, d);
            float sl = length(axis), cl = dot({0,0,1}, d);
            quat rq = sl > 1e-5f ? qaxis(axis*(1.f/sl), std::atan2(sl,cl)) : quat{0,0,0,1};
            mat4 local = mtrs(p.pos, rq, {p.size,p.size,p.size});
            mat4 world = mmul(e.world, local);
            vec3 wp{world.m[12], world.m[13], world.m[14]};
            float depth = dot(wp - camPos, camFwd);
            for (size_t k = 0; k < meshes.size(); k++){
                int mat = -1;
                if (!pc.materials.empty()) mat = pc.materials[std::min(k, pc.materials.size()-1)];
                DrawItem it{(int)i, (int)k, mat, meshes[k], depth, false};
                it.hasXform = true;
                it.xform = world;
                const Material* m = (mat >= 0 && mat < (int)s.materials.size()) ? &s.materials[mat] : nullptr;
                it.transparent = m && (m->surface == 1 || m->queue >= 2900);
                (it.transparent ? transp : opaque).push_back(it);
            }
        }
    }
    std::sort(opaque.begin(), opaque.end(), [](const DrawItem&a, const DrawItem&b){ return a.material < b.material; });
    std::sort(transp.begin(), transp.end(), [&s](const DrawItem&a, const DrawItem&b){
        const Material* ma = a.material>=0? &s.materials[a.material]:nullptr;
        const Material* mb = b.material>=0? &s.materials[b.material]:nullptr;
        int qa = ma?ma->queue:3000, qb = mb?mb->queue:3000;
        if (qa != qb) return qa < qb;
        return a.depth > b.depth;
    });
}

void RenderEngine::bindMaterial(Scene& s, const Material& m, unsigned prog, const vec3&){
    vec3 bc = lin(m.baseColor);
    set4(prog, "uBaseColor", {bc.x, bc.y, bc.z, m.baseColor.w});
    set4(prog, "uST", m.baseST);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m.baseMap >= 0 ? textureGL(m.baseMap) : whiteTex);
    setI(prog, "uBaseMap", 0);
    setI(prog, "uHasBaseMap", m.baseMap >= 0 ? 1 : 0);
    set3(prog, "uEmission", lin3(m.emission));
    setF(prog, "uMetallic", m.metallic);
    setF(prog, "uSmoothness", m.smoothness);
    setI(prog, "uUnlit", m.shader == "unlit" ? 1 : 0);
    setI(prog, "uAlphaClip", m.alphaClip);
    setF(prog, "uCutoff", m.cutoff);
    if (m.cull == 0) glDisable(GL_CULL_FACE);
    else { glEnable(GL_CULL_FACE); glCullFace(m.cull == 1 ? GL_FRONT : GL_BACK); }
}

static void bindBones(RenderEngine& R, Scene& s, Entity& e, Renderer& r, SubMesh* mesh, unsigned prog){
    if (!r.skinned || mesh->bones.empty()){ setI(prog, "uSkinned", 0); return; }
    // resolve bone entities by node name (search whole scene, cached)
    if (r.boneEntity.size() != mesh->bones.size()){
        r.boneEntity.assign(mesh->bones.size(), -1);
        // find subtree root: topmost ancestor of e
        int root = -1;
        { int c = (int)(&e - s.entities.data()); while (c >= 0){ root = c; c = s.entities[c].parent; } }
        auto inSubtree = [&](int idx){
            int c = idx; while (c >= 0){ if (c == root) return true; c = s.entities[c].parent; } return false;
        };
        for (size_t b = 0; b < mesh->bones.size(); b++){
            for (size_t i = 0; i < s.entities.size(); i++){
                if (s.entities[i].name == mesh->bones[b].node && inSubtree((int)i)){
                    r.boneEntity[b] = (int)i; break;
                }
            }
            if (r.boneEntity[b] < 0){
                int f = s.findByName(mesh->bones[b].node);
                r.boneEntity[b] = f;
            }
        }
    }
    static std::vector<float> mats;
    mats.resize(mesh->bones.size()*16);
    for (size_t b = 0; b < mesh->bones.size() && b < 80; b++){
        mat4 bm;
        if (r.boneEntity[b] >= 0) bm = mmul(s.entities[r.boneEntity[b]].world, mesh->bones[b].offset);
        memcpy(&mats[b*16], bm.m, 64);
    }
    glUniformMatrix4fv(glGetUniformLocation(prog, "uBones"), (int)std::min<size_t>(mesh->bones.size(),80), GL_FALSE, mats.data());
    setI(prog, "uSkinned", 1);
}

void RenderEngine::drawGeometry(Scene&, const mat4&, unsigned, bool, const mat4*, const vec3&){}

mat4 RenderEngine::computeLightVP(Scene& s, int lightEnt, vec3& outDir){
    Entity& le = s.entities[lightEnt];
    outDir = normalize(mvector(le.world, {0,0,1}));
    // scene AABB of shadow casters
    vec3 mn{1e30f,1e30f,1e30f}, mx{-1e30f,-1e30f,-1e30f};
    for (size_t i = 0; i < s.entities.size(); i++){
        Entity& e = s.entities[i];
        if (e.renderer < 0 || !s.activeInHierarchy((int)i)) continue;
        Renderer& r = s.renderers[e.renderer];
        if (!r.enabled || !r.castShadows) continue;
        std::vector<SubMesh*> meshes;
        if (r.dynamicMesh) meshes.push_back(r.dynamicMesh.get());
        else if (r.model >= 0){ for (int mi : r.meshes) if (mi>=0&&mi<(int)app->models[r.model].meshes.size()) meshes.push_back(&app->models[r.model].meshes[mi]); }
        else if (!r.builtin.empty()){ SubMesh* b = builtinMesh(r.builtin); if (b) meshes.push_back(b); }
        for (SubMesh* m : meshes){
            for (int cx = 0; cx < 2; cx++) for (int cy = 0; cy < 2; cy++) for (int cz = 0; cz < 2; cz++){
                vec3 c{ cx? m->aabbMax.x : m->aabbMin.x, cy? m->aabbMax.y : m->aabbMin.y, cz? m->aabbMax.z : m->aabbMin.z };
                vec3 w = mpoint(e.world, c);
                mn.x=std::min(mn.x,w.x); mn.y=std::min(mn.y,w.y); mn.z=std::min(mn.z,w.z);
                mx.x=std::max(mx.x,w.x); mx.y=std::max(mx.y,w.y); mx.z=std::max(mx.z,w.z);
            }
        }
    }
    if (mn.x > mx.x){ mn = {-5,-5,-5}; mx = {5,5,5}; }
    vec3 center = (mn + mx) * 0.5f;
    float radius = length(mx - mn) * 0.5f + 0.1f;
    vec3 eye = center - outDir * (radius * 2.f);
    // build light view (LH basis looking along outDir)
    vec3 up = std::fabs(outDir.y) > 0.95f ? vec3{1,0,0} : vec3{0,1,0};
    vec3 zaxis = outDir, xaxis = normalize(cross(up, zaxis)), yaxis = cross(zaxis, xaxis);
    mat4 lw; // light world matrix (columns = basis)
    lw.m[0]=xaxis.x; lw.m[1]=xaxis.y; lw.m[2]=xaxis.z;
    lw.m[4]=yaxis.x; lw.m[5]=yaxis.y; lw.m[6]=yaxis.z;
    lw.m[8]=zaxis.x; lw.m[9]=zaxis.y; lw.m[10]=zaxis.z;
    lw.m[12]=eye.x; lw.m[13]=eye.y; lw.m[14]=eye.z;
    mat4 view = mview(lw);
    mat4 proj = mortho(-radius, radius, -radius, radius, 0.05f, radius*4.f);
    return mmul(proj, view);
}

void RenderEngine::drawScene(Scene& s, int w, int h){
    stats.drawCalls = 0;
    GLint prevFBO = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevFBO);
    updateWorlds(s);

    // pick camera: enabled, highest depth
    int camEnt = -1; float bestDepth = -1e9f;
    for (size_t i = 0; i < s.entities.size(); i++){
        Entity& e = s.entities[i];
        if (e.camera < 0 || !s.activeInHierarchy((int)i)) continue;
        Camera& c = s.cameras[e.camera];
        if (!c.enabled) continue;
        if (camEnt < 0 || c.depth > bestDepth){ camEnt = (int)i; bestDepth = c.depth; }
    }
    if (camEnt < 0) return;
    Entity& ce = s.entities[camEnt];
    Camera& cam = s.cameras[ce.camera];
    mat4 view = mview(ce.world);
    float aspect = aspectOverride > 0 ? aspectOverride : (float)w / (float)h;
    mat4 proj = cam.ortho
        ? mortho(-cam.orthoSize*aspect, cam.orthoSize*aspect, -cam.orthoSize, cam.orthoSize, cam.nearZ, cam.farZ)
        : mperspective(cam.fov, aspect, cam.nearZ, cam.farZ);
    mat4 vp = mmul(proj, view);
    vec3 camPos{ce.world.m[12], ce.world.m[13], ce.world.m[14]};
    vec3 camFwd = normalize(mvector(ce.world, {0,0,1}));

    // main directional light + additional lights
    int mainLight = -1; float bestI = -1;
    std::vector<int> extraLights;
    for (size_t i = 0; i < s.entities.size(); i++){
        Entity& e = s.entities[i];
        if (e.light < 0 || !s.activeInHierarchy((int)i)) continue;
        Light& l = s.lights[e.light];
        if (!l.enabled) continue;
        if (l.type == 1){ if (l.intensity > bestI){ if (mainLight>=0) extraLights.push_back(mainLight); bestI = l.intensity; mainLight = (int)i; } else extraLights.push_back((int)i); }
        else extraLights.push_back((int)i);
    }

    // ---- shadow pass
    mat4 lightVP; bool hasShadow = false; vec3 mainDir{0.3f,-0.8f,0.5f};
    if (mainLight >= 0){
        Light& ml = s.lights[s.entities[mainLight].light];
        lightVP = computeLightVP(s, mainLight, mainDir);
        if (getenv("NUT_DEBUG")) fprintf(stderr, "[dbg] mainLight=%s dir=(%.2f %.2f %.2f) int=%.2f shadows=%d\n",
            s.entities[mainLight].name.c_str(), mainDir.x, mainDir.y, mainDir.z, ml.intensity, ml.shadows);
        if (ml.shadows > 0 && !getenv("NUT_NOSHADOW")){
            hasShadow = true;
            glBindFramebuffer(GL_FRAMEBUFFER, shadowFBO);
            glViewport(0, 0, shadowSize, shadowSize);
            glClear(GL_DEPTH_BUFFER_BIT);
            glUseProgram(shadowProg);
            glEnable(GL_DEPTH_TEST);
            glEnable(GL_CULL_FACE); glCullFace(GL_FRONT); // reduce acne
            glEnable(GL_POLYGON_OFFSET_FILL);
            glPolygonOffset(2.0f, 4.0f);
            std::vector<DrawItem> op, tr;
            gatherItems(*this, s, camPos, camFwd, op, tr);
            for (auto& it : op){
                Entity& e = s.entities[it.entity];
                if (!it.hasXform && e.renderer < 0) continue;
                if (!it.hasXform && !s.renderers[e.renderer].castShadows) continue;
                uploadMesh(*it.mesh);
                setM(shadowProg, "uModel", it.hasXform ? it.xform : e.world);
                setM(shadowProg, "uVP", lightVP);
                if (!it.hasXform) bindBones(*this, s, e, s.renderers[e.renderer], it.mesh, shadowProg);
                else setI(shadowProg, "uSkinned", 0);
                glBindVertexArray(it.mesh->vao);
                glDrawElements(GL_TRIANGLES, (int)it.mesh->idx.size(), GL_UNSIGNED_INT, 0);
                stats.drawCalls++;
            }
            glDisable(GL_POLYGON_OFFSET_FILL);
            glCullFace(GL_BACK);
            glBindFramebuffer(GL_FRAMEBUFFER, prevFBO);
        }
    }

    // ---- main pass
    glViewport(0, 0, w, h);
    vec3 bg = lin(cam.bg);
    // clear with gamma-encoded color since we gamma at shader end
    glClearColor(cam.bg.x, cam.bg.y, cam.bg.z, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    glUseProgram(litProg);
    setM(litProg, "uVP", vp);
    setM(litProg, "uLightVP", lightVP);
    set3(litProg, "uCamPos", camPos);
    setI(litProg, "uAmbientMode", s.rs.ambientMode == 1 ? 1 : 0);
    float ai = s.rs.ambientIntensity;
    set3(litProg, "uAmbSky", lin(s.rs.ambientSky));
    set3(litProg, "uAmbEq", lin(s.rs.ambientEquator));
    set3(litProg, "uAmbGround", lin(s.rs.ambientGround));
    setF(litProg, "uAmbIntensity", ai);
    if (mainLight >= 0){
        Light& ml = s.lights[s.entities[mainLight].light];
        vec3 c = lin3(ml.color) * ml.intensity;
        set3(litProg, "uMainDir", mainDir);
        set3(litProg, "uMainColor", c);
        setF(litProg, "uShadowStrength", ml.shadowStrength);
    } else {
        set3(litProg, "uMainColor", {0,0,0});
        set3(litProg, "uMainDir", {0,-1,0});
        setF(litProg, "uShadowStrength", 0);
    }
    setI(litProg, "uGammaPipe", gammaPipe() ? 1 : 0);
    { const char* d = getenv("NUT_DEBUG"); setI(litProg, "uDebugMode", d ? atoi(d) : 0); }
    setI(litProg, "uHasShadow", hasShadow ? 1 : 0);
    setF(litProg, "uShadowTexel", 1.f/shadowSize);
    glActiveTexture(GL_TEXTURE7);
    glBindTexture(GL_TEXTURE_2D, shadowTex);
    setI(litProg, "uShadowMap", 7);

    int nl = 0;
    float lpos[8*4], lcol[8*4], ldir[8*4], lspot[8*4];
    for (int ei : extraLights){
        if (nl >= 8 || getenv("NUT_NOEXTRA")) break;
        Entity& e = s.entities[ei];
        Light& l = s.lights[e.light];
        vec3 p{e.world.m[12], e.world.m[13], e.world.m[14]};
        vec3 d = normalize(mvector(e.world, {0,0,1}));
        vec3 c = lin3(l.color) * l.intensity;
        float wcode = l.type==0 ? 2.f : (l.type==1 ? 0.f : 1.f);
        lpos[nl*4]=p.x; lpos[nl*4+1]=p.y; lpos[nl*4+2]=p.z; lpos[nl*4+3]= wcode;
        lcol[nl*4]=c.x; lcol[nl*4+1]=c.y; lcol[nl*4+2]=c.z; lcol[nl*4+3]= 1.f/std::max(l.range*l.range,1e-4f);
        ldir[nl*4]=d.x; ldir[nl*4+1]=d.y; ldir[nl*4+2]=d.z; ldir[nl*4+3]=0;
        float co = std::cos(l.spotAngle*3.14159265f/360.f);
        float ci = std::cos(l.innerSpotAngle*3.14159265f/360.f);
        lspot[nl*4]=co; lspot[nl*4+1]= 1.f/std::max(ci-co, 1e-4f); lspot[nl*4+2]=0; lspot[nl*4+3]=0;
        nl++;
    }
    setI(litProg, "uNumLights", nl);
    glUniform4fv(glGetUniformLocation(litProg,"uLightPos"), 8, lpos);
    glUniform4fv(glGetUniformLocation(litProg,"uLightColor"), 8, lcol);
    glUniform4fv(glGetUniformLocation(litProg,"uLightDir"), 8, ldir);
    glUniform4fv(glGetUniformLocation(litProg,"uLightSpot"), 8, lspot);

    int fogMode = 0;
    if (s.rs.fog) fogMode = s.rs.fogMode == 1 ? 1 : (s.rs.fogMode == 2 ? 2 : 3);
    setI(litProg, "uFogMode", fogMode);
    set3(litProg, "uFogColor", lin(s.rs.fogColor));
    set3(litProg, "uFogParams", {s.rs.fogDensity, s.rs.fogStart, s.rs.fogEnd});

    std::vector<DrawItem> opaque, transp;
    gatherItems(*this, s, camPos, camFwd, opaque, transp);

    auto drawItem = [&](DrawItem& it){
        Entity& e = s.entities[it.entity];
        uploadMesh(*it.mesh);
        // negative-determinant transforms (mirrored instances) flip winding
        const mat4& M = it.hasXform ? it.xform : e.world;
        vec3 c0{M.m[0],M.m[1],M.m[2]}, c1{M.m[4],M.m[5],M.m[6]}, c2{M.m[8],M.m[9],M.m[10]};
        glFrontFace(dot(c0, cross(c1,c2)) < 0 ? GL_CCW : GL_CW);
        static Material defMat;
        Material& m = (it.material >= 0 && it.material < (int)s.materials.size()) ? s.materials[it.material] : defMat;
        bindMaterial(s, m, litProg, camPos);
        setI(litProg, "uUseVertexColor", (it.mesh->flags & 16) ? 1 : 0);
        setM(litProg, "uModel", it.hasXform ? it.xform : e.world);
        if (!it.hasXform && e.renderer >= 0) bindBones(*this, s, e, s.renderers[e.renderer], it.mesh, litProg);
        else setI(litProg, "uSkinned", 0);
        glBindVertexArray(it.mesh->vao);
        glDrawElements(GL_TRIANGLES, (int)it.mesh->idx.size(), GL_UNSIGNED_INT, 0);
        stats.drawCalls++;
    };

    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    for (auto& it : opaque) drawItem(it);

    // skybox
    if (cam.clearFlags == 1 && s.rs.hasSkybox){
        static unsigned skyVAO = 0, skyVBO = 0;
        if (!skyVAO){
            float verts[] = {-1,-1, 3,-1, -1,3};
            glGenVertexArrays(1,&skyVAO); glBindVertexArray(skyVAO);
            glGenBuffers(1,&skyVBO); glBindBuffer(GL_ARRAY_BUFFER, skyVBO);
            glBufferData(GL_ARRAY_BUFFER, sizeof verts, verts, GL_STATIC_DRAW);
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,0);
        }
        glUseProgram(skyProg);
        mat4 invVP = minverse(vp);
        setM(skyProg, "uInvVP", invVP);
        set3(skyProg, "uCamPos", camPos);
        set3(skyProg, "uSunDir", mainDir);
        set3(skyProg, "uSkyTint", lin(s.rs.skybox.skyTint));
        set3(skyProg, "uGroundColor", lin(s.rs.skybox.groundColor));
        setF(skyProg, "uExposure", s.rs.skybox.exposure);
        setF(skyProg, "uAtmosphere", s.rs.skybox.atmosphereThickness);
        setF(skyProg, "uSunSize", s.rs.skybox.sunSize);
        setI(skyProg, "uGammaPipe", gammaPipe() ? 1 : 0);
        glDepthFunc(GL_LEQUAL);
        glDisable(GL_CULL_FACE);
        glBindVertexArray(skyVAO);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glDepthFunc(GL_LESS);
        glUseProgram(litProg);
        stats.drawCalls++;
    }

    // transparent
    glEnable(GL_BLEND);
    glDepthMask(GL_FALSE);
    for (auto& it : transp){
        const Material* m = (it.material >= 0) ? &s.materials[it.material] : nullptr;
        if (m && m->blend == 2) glBlendFunc(GL_SRC_ALPHA, GL_ONE);          // additive
        else glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        drawItem(it);
    }
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glBindVertexArray(0);
    glFrontFace(GL_CW);

    // screen-space text overlay
    text.draw(s, w, h, &vp);
    glEnable(GL_CULL_FACE);
    glFrontFace(GL_CW);
}

void RenderEngine::shutdown(){}
