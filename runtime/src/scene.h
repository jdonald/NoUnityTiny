#pragma once
#include "mathx.h"
#include <nlohmann/json.hpp>
#include <string>
#include <vector>
#include <map>
#include <memory>
#include <algorithm>

using json = nlohmann::json;

// ---------------- mesh data ----------------
struct SubMesh {
    std::string name;
    uint32_t flags = 0;                 // 1 nrm 2 tan 4 uv0 8 uv1 16 col 32 bones
    std::vector<float> pos, nrm, tan, uv0, uv1, col;
    std::vector<uint16_t> boneIdx;      // 4 per vertex
    std::vector<float> boneW;           // 4 per vertex
    std::vector<uint32_t> idx;
    struct Bone { std::string node; mat4 offset; };
    std::vector<Bone> bones;
    // GL
    unsigned vao = 0, vbo = 0, ebo = 0;
    bool dirty = false;
    vec3 aabbMin, aabbMax;
    void computeAABB(){
        aabbMin = { 1e30f, 1e30f, 1e30f}; aabbMax = {-1e30f,-1e30f,-1e30f};
        for (size_t v = 0; v*3+2 < pos.size(); v++){
            float x=pos[v*3], y=pos[v*3+1], z=pos[v*3+2];
            aabbMin.x=std::min(aabbMin.x,x); aabbMin.y=std::min(aabbMin.y,y); aabbMin.z=std::min(aabbMin.z,z);
            aabbMax.x=std::max(aabbMax.x,x); aabbMax.y=std::max(aabbMax.y,y); aabbMax.z=std::max(aabbMax.z,z);
        }
    }
};

struct AnimKeyV { float t; vec3 v; };
struct AnimKeyQ { float t; quat q; };
struct AnimChannel {
    std::string node;
    std::vector<AnimKeyV> pos, scl;
    std::vector<AnimKeyQ> rot;
};
struct AnimClip {
    std::string name;
    float duration = 0;
    bool loop = true;
    std::vector<AnimChannel> channels;
};

struct Model {
    std::string id;
    std::vector<SubMesh> meshes;
    std::vector<AnimClip> clips;
};

// ---------------- scene ----------------
struct Material {
    std::string name, id;
    std::string shader = "lit";        // lit/unlit/skybox/particle/sprite
    vec4 baseColor{1,1,1,1};
    int baseMap = -1; vec4 baseST{1,1,0,0};
    int bumpMap = -1; float bumpScale = 1;
    vec3 emission{0,0,0}; int emissionMap = -1;
    float metallic = 0, smoothness = 0.5f;
    int surface = 0, blend = 0, alphaClip = 0, cull = 2;
    float cutoff = 0.5f;
    int queue = 2000;
    // skybox
    vec4 skyTint{0.5f,0.5f,0.5f,1}, groundColor{0.369f,0.349f,0.341f,1};
    float exposure = 1.3f, atmosphereThickness = 1.0f, sunSize = 0.04f;
};

struct Renderer {
    int model = -1;                     // index into App::models, -1 => builtin
    std::string builtin;                // Cube/Sphere/...
    std::vector<int> meshes;            // submesh indices in model
    std::vector<int> materials;         // scene material indices
    bool castShadows = true, enabled = true, skinned = false;
    // dynamic procedural mesh owned by game code
    std::shared_ptr<SubMesh> dynamicMesh;
    // skinning
    std::vector<int> boneEntity;        // resolved entity per bone (per mesh0)
};

struct Light {
    int type = 1;                       // 0 spot 1 dir 2 point
    vec3 color{1,1,1};
    float intensity = 1, range = 10, spotAngle = 30, innerSpotAngle = 21.8f;
    int shadows = 0; float shadowStrength = 1, shadowBias = 0.05f, shadowNormalBias = 0.4f;
    bool enabled = true;
};

struct Camera {
    float fov = 60, nearZ = 0.3f, farZ = 1000;
    int clearFlags = 1;                 // 1 skybox 2 solid
    vec4 bg{0,0,0,1};
    bool ortho = false; float orthoSize = 5;
    bool enabled = true;
    float depth = 0;
};

struct Script {
    std::string cls;
    json props = json::object();
    json state = json::object();         // runtime scratch for systems
    bool started = false;
};

struct Entity {
    std::string name, tag;
    int parent = -1;
    bool active = true;
    vec3 pos{0,0,0}; quat rot; vec3 scale{1,1,1};
    mat4 world; bool worldValid = false;
    int renderer = -1, light = -1, camera = -1, text = -1, particles = -1;
    std::vector<int> scripts;            // indices into Scene::scripts
    int layer = 0;
};

struct ParticleComp {
    float duration = 5;
    bool looping = true, prewarm = false;
    int maxParticles = 100;
    float lifetime[2] = {5,5}, speed[2] = {1,1}, size[2] = {1,1};
    float rate = 0, coneAngle = 25, radius = 0.1f;
    int renderMode = 0;              // 0 billboard, 4 mesh
    int model = -1;
    std::vector<int> meshes, materials;
    // sim state
    struct P { vec3 pos, vel; float age, life, size; };
    std::vector<P> alive;
    float emitAcc = 0;
    bool started = false;

    ParticleComp() {}
};

struct TextComp {
    std::string content;
    int font = 0;
    float size = 1;                      // world units per em (3D text)
    vec4 color{1,1,1,1};
    int align = 1;                       // 0 left 1 center 2 right
    bool screenSpace = false;
    vec2 screenPos{0,0};                 // anchoredPosition (canvas px)
    vec2 anchorFrac{0,0};                // (anchorMin+anchorMax)/2 as screen fraction
    float screenSize = 32;               // px
};

struct RenderSettings {
    int ambientMode = 0;
    vec4 ambientSky{0.212f,0.227f,0.259f,1}, ambientEquator{0.114f,0.125f,0.133f,1},
         ambientGround{0.047f,0.043f,0.035f,1};
    float ambientIntensity = 1;
    bool fog = false; vec4 fogColor{0.5f,0.5f,0.5f,1};
    int fogMode = 3; float fogDensity = 0.01f, fogStart = 0, fogEnd = 300;
    bool hasSkybox = false; Material skybox;
};

struct Scene {
    std::string name;
    RenderSettings rs;
    std::vector<Entity> entities;
    std::vector<Material> materials;
    std::vector<Renderer> renderers;
    std::vector<Light> lights;
    std::vector<Camera> cameras;
    std::vector<Script> scripts;
    std::vector<TextComp> texts;
    std::vector<ParticleComp> particleSystems;
    json raw;                            // original scene json (for game code)

    int findByName(const std::string& n) const {
        for (size_t i=0;i<entities.size();i++) if (entities[i].name==n) return (int)i;
        return -1;
    }
    bool activeInHierarchy(int i) const {
        while (i >= 0){ if (!entities[i].active) return false; i = entities[i].parent; }
        return true;
    }
};

struct TextureAsset {
    std::string id, file;
    bool srgb = true, normal = false, repeat = true, linear = true, hdr = false;
    unsigned gl = 0;
    int w = 0, h = 0;
};

struct FontAsset {
    std::string id, file;
    std::vector<unsigned char> data;
};

struct AppData {
    std::string dataDir, project;
    std::vector<std::string> sceneNames;
    std::vector<TextureAsset> textures;
    std::vector<Model> models;
    std::vector<FontAsset> fonts;
    std::vector<AnimClip> clips;          // baked .anim clips
    std::map<std::string, int> modelByGuid;

    bool load(const std::string& dir);
    bool loadScene(const std::string& name, Scene& out);
};

bool loadNMesh(const std::string& path, Model& out);
void updateWorlds(Scene& s);
mat4 entityWorld(Scene& s, int i);
