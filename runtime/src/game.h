// Game system registry. The engine is generic; Unity project C# systems are
// ported as native systems registered against the MonoBehaviour/component
// class name found in the scene data. A project's systems live in
// runtime/games/<Project>.cpp, exactly as game code lives in the project in
// Unity.
#pragma once
#include "scene.h"
#include "platform.h"
#include <functional>

class RenderEngine;

struct GameContext {
    Scene* scene = nullptr;
    AppData* app = nullptr;
    RenderEngine* render = nullptr;
    Input* input = nullptr;
    float dt = 0;
    double time = 0;
    int frame = 0;
    int width = 0, height = 0;
    std::string pendingSceneLoad;  // set to switch scenes
};

// Per-script system: called each frame for each entity carrying the class.
using ScriptFn = std::function<void(GameContext&, int entityIdx, Script&)>;
// Scene-level system: called once per frame after entity scripts.
using SceneFn = std::function<void(GameContext&)>;

struct Registry {
    static Registry& I();
    std::map<std::string, ScriptFn> scripts;
    std::map<std::string, std::vector<SceneFn>> sceneSystems; // keyed by project name ("" = all)
    void script(const std::string& cls, ScriptFn fn){ scripts[cls] = fn; }
    void scenePer(const std::string& project, SceneFn fn){ sceneSystems[project].push_back(fn); }
};

// each game module defines a registration hook called from main
void registerCommonSystems();
void registerAnimationSystems();
void registerTiny3D();
void registerTinyTime();
void registerRuntimeGeometry3D();
void registerTinyFactory();
void registerTinyAquarium();
void registerTinyPhysics();
void registerTinyRacing();

void runSystems(GameContext& ctx);
void updateParticles(GameContext& ctx);
