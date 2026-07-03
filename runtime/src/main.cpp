// NoUnityTiny player: loads a bundle produced by builder/build.py and plays
// it in a window, or renders headless for screenshots / GIF capture.
#include <epoxy/gl.h>
#include "scene.h"
#include "render.h"
#include "platform.h"
#include "game.h"
#include "capture.h"
#include <cstring>
#include <cstdio>
#include <chrono>
#include <thread>

static void usage(){
    printf("nutplayer --data <dir> [options]\n"
           "  --scene NAME       scene to load (default: first)\n"
           "  --size WxH         window/render size (default 960x540)\n"
           "  --headless         render offscreen (EGL, no window)\n"
           "  --screenshot FILE  save PNG then exit (with --at)\n"
           "  --at SECONDS       time to simulate before screenshot (default 0)\n"
           "  --record FILE      record .gif or .mp4 (with --seconds/--fps)\n"
           "  --seconds S        capture length (default 6)\n"
           "  --fps N            capture framerate (default 20)\n"
           "  --speed X          time scale for capture (default 1)\n");
}

int main(int argc, char** argv){
    std::string dataDir, sceneName, shot, record;
    int W = 960, H = 540, fps = 20;
    float atTime = 0, seconds = 6, speed = 1;
    bool headless = false;
    for (int i = 1; i < argc; i++){
        std::string a = argv[i];
        auto next = [&]{ return (i+1 < argc) ? std::string(argv[++i]) : std::string(); };
        if (a == "--data") dataDir = next();
        else if (a == "--scene") sceneName = next();
        else if (a == "--size"){ std::string s = next(); sscanf(s.c_str(), "%dx%d", &W, &H); }
        else if (a == "--headless") headless = true;
        else if (a == "--screenshot"){ shot = next(); headless = true; }
        else if (a == "--at") atTime = atof(next().c_str());
        else if (a == "--record"){ record = next(); headless = true; }
        else if (a == "--seconds") seconds = atof(next().c_str());
        else if (a == "--fps") fps = atoi(next().c_str());
        else if (a == "--speed") speed = atof(next().c_str());
        else if (a == "--window") headless = false;
        else { usage(); return a == "--help" ? 0 : 1; }
    }
    if (dataDir.empty()){ usage(); return 1; }

    AppData app;
    if (!app.load(dataDir)) return 1;
    if (sceneName.empty() && !app.sceneNames.empty()) sceneName = app.sceneNames[0];

    Platform plat;
    if (headless){
        if (!plat.initHeadless(W, H)) return 1;
    } else {
        if (!plat.initWindow(W, H, "NoUnityTiny - " + app.project)){
            fprintf(stderr, "falling back to headless\n");
            if (!plat.initHeadless(W, H)) return 1;
            headless = true;
        }
    }

    RenderEngine render;
    if (!render.init(app)) return 1;

    registerCommonSystems();
    registerAnimationSystems();
    registerTiny3D();
    registerTinyTime();
    registerRuntimeGeometry3D();
    registerTinyFactory();
    registerTinyAquarium();
    registerTinyPhysics();
    registerTinyRacing();

    Scene scene;
    if (!app.loadScene(sceneName, scene)) return 1;
    printf("[player] scene '%s': %zu entities\n", sceneName.c_str(), scene.entities.size());

    Input input;
    GameContext ctx;
    ctx.scene = &scene; ctx.app = &app; ctx.render = &render; ctx.input = &input;

    auto stepAndDraw = [&](float dt, bool draw){
        ctx.dt = dt;
        ctx.width = plat.width; ctx.height = plat.height;
        runSystems(ctx);
        updateParticles(ctx);
        ctx.time += dt;
        ctx.frame++;
        if (!ctx.pendingSceneLoad.empty()){
            Scene fresh;
            if (app.loadScene(ctx.pendingSceneLoad, fresh)){
                scene = std::move(fresh);
            }
            ctx.pendingSceneLoad.clear();
        }
        if (draw){
            if (plat.headless) glBindFramebuffer(GL_FRAMEBUFFER, plat.fbo);
            render.drawScene(scene, plat.width, plat.height);
        }
    };

    if (!shot.empty()){
        const float dt = 1.f/60.f;
        float t = 0;
        while (t + dt <= atTime){ stepAndDraw(dt, false); t += dt; }
        stepAndDraw(dt, true);
        glFinish();
        if (!savePNG(shot, plat.width, plat.height)){ fprintf(stderr, "png save failed\n"); return 1; }
        printf("[player] wrote %s\n", shot.c_str());
        return 0;
    }

    if (!record.empty()){
        VideoCapture cap;
        if (!cap.start(record, plat.width, plat.height, fps)){ fprintf(stderr, "ffmpeg pipe failed\n"); return 1; }
        int frames = (int)(seconds * fps);
        float dt = speed / fps;
        for (int f = 0; f < frames; f++){
            stepAndDraw(dt, true);
            glFinish();
            cap.addFrame();
        }
        if (!cap.finish()){ fprintf(stderr, "ffmpeg failed\n"); return 1; }
        printf("[player] wrote %s (%d frames @ %d fps)\n", record.c_str(), frames, fps);
        return 0;
    }

    // interactive loop
    auto last = std::chrono::steady_clock::now();
    while (!plat.shouldClose() && !input.quit){
        plat.poll(input);
        auto now = std::chrono::steady_clock::now();
        float dt = std::chrono::duration<float>(now - last).count();
        last = now;
        if (dt > 0.1f) dt = 0.1f;
        stepAndDraw(dt, true);
        plat.swap();
        if (plat.headless) std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    plat.shutdown();
    return 0;
}
