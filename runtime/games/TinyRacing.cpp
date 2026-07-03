// TinyRacing sample systems, ported from Assets/Scripts/TinyRacing:
// MoveCar, UpdateCarAIInputs, UpdateCarLapProgress, UpdateCarRank,
// UpdateCameraFollow, ResetRace + the countdown/HUD flow of the UI systems.
// Player drives with arrows/WASD; the race starts automatically after the
// 3-2-1 countdown. NUT_TR_DEMO=1 lets the AI drive the player car (GIFs).
#include "../src/game.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <GLFW/glfw3.h>

namespace {

const float PI = 3.14159265358979f;

struct CarState {
    int ent = -1;
    bool player = false;
    float aiOffset = 0;
    float maxSpeed = 13.3f, rotSpeed = 1.5f;
    float speed = 0;
    float yaw = 0;
    int lap = 0;
    int curCP = -1;
    float cpProg = 0;
    float totalProgress = 0;
    float maxCPThisLap = 0;
    int rank = 1;
    float boostRemaining = 0, boostMult = 1;
};

struct TRState {
    bool init = false;
    std::vector<vec3> cps;
    std::vector<CarState> cars;
    int camEnt = -1;
    int raceState = 0;              // 0 not started, 1 in progress, 2 finished
    float countdown = 3, raceTimer = 0;
    int lapCount = 3;
    Scene* scene = nullptr;
};
TRState g;

vec3 splinePoint(const std::vector<vec3>& p, int first, float t){
    int n = (int)p.size();
    vec3 p0 = p[first % n], p1 = p[(first+1)%n], p2 = p[(first+2)%n], p3 = p[(first+3)%n];
    vec3 a = p1 * 2.f;
    vec3 b = p2 - p0;
    vec3 c = p0*2.f - p1*5.f + p2*4.f - p3;
    vec3 d = p1*3.f - p0 - p2*3.f + p3;
    return (a + b*t + c*(t*t) + d*(t*t*t)) * 0.5f;
}
vec3 splineTangent(const std::vector<vec3>& p, int first, float t){
    float t0 = t >= 1.f ? 0.99999f : t;
    return normalize(splinePoint(p, first, t0 + 0.00001f) - splinePoint(p, first, t0));
}

Script* findScript(Scene& s, int ent, const char* cls){
    for (int si : s.entities[ent].scripts)
        if (s.scripts[si].cls == cls) return &s.scripts[si];
    return nullptr;
}
int entWithScript(Scene& s, const char* cls){
    for (size_t i = 0; i < s.entities.size(); i++)
        if (findScript(s, (int)i, cls)) return (int)i;
    return -1;
}

void setTextByName(Scene& s, const char* name, const std::string& txt, bool active = true){
    int e = s.findByName(name);
    if (e < 0) return;
    s.entities[e].active = active;
    if (s.entities[e].text >= 0) s.texts[s.entities[e].text].content = txt;
}
void setActiveByName(Scene& s, const char* name, bool active){
    int e = s.findByName(name);
    if (e >= 0) s.entities[e].active = active;
}

float yawOf(const quat& q){
    vec3 f = qrot(q, {0,0,1});
    return std::atan2(f.x, f.z);
}

void initRace(GameContext& ctx){
    Scene& s = *ctx.scene;
    g = TRState();
    g.scene = &s;
    // load the race subscene (Unity loads it via SceneSystem on Play)
    int raceHost = entWithScript(s, "RaceScene");
    if (raceHost >= 0) s.entities[raceHost].active = true;
    int endHost = entWithScript(s, "EndingScene");
    if (endHost >= 0) s.entities[endHost].active = false;
    // control points: children of the ControlPointsAuthoring entity, sorted
    // by the number in their name (Point0..PointN)
    int cpe = entWithScript(s, "ControlPointsAuthoring");
    if (cpe >= 0){
        updateWorlds(s);
        std::vector<std::pair<int,int>> pts; // (number, entity)
        for (size_t i = 0; i < s.entities.size(); i++){
            if (s.entities[i].parent != cpe) continue;
            const std::string& n = s.entities[i].name;
            size_t d = n.find_first_of("0123456789");
            int num = d == std::string::npos ? 0 : atoi(n.c_str() + d);
            pts.push_back({num, (int)i});
        }
        std::sort(pts.begin(), pts.end());
        for (auto& [num, ei] : pts){
            mat4 w = entityWorld(s, ei);
            g.cps.push_back({w.m[12], w.m[13], w.m[14]});
        }
    }
    // cars (only those in the active race scene)
    for (size_t i = 0; i < s.entities.size(); i++){
        Script* car = findScript(s, (int)i, "Car");
        if (!car || !s.activeInHierarchy((int)i)) continue;
        CarState c;
        c.ent = (int)i;
        c.player = findScript(s, (int)i, "Player") != nullptr;
        Script* ai = findScript(s, (int)i, "AI");
        if (ai) c.aiOffset = ai->props.value("NormalDistanceFromTrack", 1.0f);
        c.maxSpeed = car->props.value("MaxSpeed", 13.3f);
        c.rotSpeed = car->props.value("RotationSpeed", 1.5f);
        c.yaw = yawOf(s.entities[i].rot);
        g.cars.push_back(c);
    }
    // race settings
    int re = entWithScript(s, "Race");
    if (re >= 0){
        Script* r = findScript(s, re, "Race");
        g.lapCount = r->props.value("LapCount", 3);
        g.countdown = r->props.value("CountdownTime", 3.0f);
    }
    g.camEnt = entWithScript(s, "MainCamera");
    // skip the main menu; race starts immediately with the countdown
    setActiveByName(s, "MainMenu", false);
    setActiveByName(s, "GameOverMenu", false);
    setActiveByName(s, "MainMenuCar", false);
    setActiveByName(s, "GameplayMenu", true);
    for (const char* b : {"ButtonLeft","ButtonRight","ButtonAccelerate","ButtonReverse"})
        setActiveByName(s, b, false);
    setActiveByName(s, "LabelFinish", false);
    g.raceState = 1;
    g.init = true;
    printf("[racing] %zu control points, %zu cars, %d laps\n",
           g.cps.size(), g.cars.size(), g.lapCount);
}

// UpdateCarLapProgress: closest segment on the control point loop
void updateLapProgress(Scene& s, CarState& c){
    if (g.cps.size() < 4) return;
    vec3 pos = s.entities[c.ent].pos;
    int n = (int)g.cps.size();
    float best = 1e30f; int bestSeg = 0; vec3 bestPt{};
    for (int i = 0; i < n; i++){
        vec3 a = g.cps[i], b = g.cps[(i+1)%n];
        vec3 ab = b - a;
        float t = clampf(dot(pos - a, ab) / std::max(dot(ab,ab), 1e-6f), 0, 1);
        vec3 p = a + ab*t;
        float d2 = dot(pos-p, pos-p);
        if (d2 < best){ best = d2; bestSeg = i; bestPt = p; }
    }
    vec3 a = g.cps[bestSeg], b = g.cps[(bestSeg+1)%n];
    float segProg = length(bestPt - a) / std::max(length(b - a), 1e-6f);
    float cpProgress = bestSeg + segProg;
    if (cpProgress < 1.f && c.curCP >= n - 1 && c.maxCPThisLap > n * 0.5f){
        c.lap++;
        c.maxCPThisLap = 0;
    }
    c.maxCPThisLap = std::max(c.maxCPThisLap, cpProgress);
    c.curCP = bestSeg;
    c.cpProg = segProg;
    c.totalProgress = c.lap * 1000.f + cpProgress;
}

void racingSystem(GameContext& ctx){
    Scene& s = *ctx.scene;
    if (!g.init || g.scene != &s) initRace(ctx);
    if (g.cps.size() < 4 || g.cars.empty()) return;
    static bool demo = getenv("NUT_TR_DEMO") != nullptr;

    // countdown / race timer
    bool started = false;
    if (g.raceState == 1){
        if (g.countdown > 0){
            g.countdown -= ctx.dt;
            int num = (int)std::ceil(g.countdown);
            setTextByName(s, "LabelCountdown", g.countdown <= 0 ? "GO!" : std::to_string(std::max(num,1)));
        } else {
            g.raceTimer += ctx.dt;
            started = true;
            if (g.raceTimer > 1.0f) setActiveByName(s, "LabelCountdown", false);
            else setTextByName(s, "LabelCountdown", "GO!");
        }
    }

    CarState* playerCar = nullptr;
    for (auto& c : g.cars) if (c.player) playerCar = &c;

    for (auto& c : g.cars){
        Entity& e = s.entities[c.ent];
        float accel = 0, horiz = 0;

        if (g.raceState == 2){ c.speed = 0; continue; }

        if (c.player && !demo){
            accel = ctx.input->axisV;
            horiz = ctx.input->axisH;
        } else {
            // UpdateCarAIInputs: steer toward a point ahead on the spline
            int n = (int)g.cps.size();
            int first = c.curCP <= 0 ? n - 1 : c.curCP - 1;
            vec3 closest = splinePoint(g.cps, first, c.cpProg);
            vec3 tangent = splineTangent(g.cps, first, c.cpProg);
            vec3 target = closest + tangent * 4.f +
                          cross(tangent, {0,1,0}) * (c.player ? 0.f : c.aiOffset);
            vec3 fwd = qrot(e.rot, {0,0,1});
            float angCur = std::atan2(fwd.z, fwd.x) * 180.f / PI;
            float angWanted = std::atan2(target.z - e.pos.z, target.x - e.pos.x) * 180.f / PI;
            float diff = angWanted - angCur;
            while (diff > 180.f) diff -= 360.f;
            while (diff < -180.f) diff += 360.f;
            horiz = diff > 0 ? -1.f : 1.f;
            accel = 1.f;
        }

        // MoveCar
        if (started){
            float target = c.maxSpeed * accel;
            c.speed = c.speed + (target - c.speed) * std::min(ctx.dt, 1.f);
            if (c.boostRemaining > 0){
                c.boostRemaining -= ctx.dt;
                c.speed = c.maxSpeed * c.boostMult;
            }
            float rotationSpeed = std::fabs(c.speed) > 0.2f ? horiz * c.rotSpeed : 0.f;
            if (accel < 0) rotationSpeed = -rotationSpeed;
            c.yaw += rotationSpeed * ctx.dt;
            e.rot = qaxis({0,1,0}, c.yaw);
            vec3 fwd = qrot(e.rot, {0,0,1});
            e.pos += fwd * (c.speed * ctx.dt);
            updateLapProgress(s, c);
            if (c.lap >= g.lapCount && c.player){
                g.raceState = 2;
                setTextByName(s, "LabelFinish", c.rank == 1 ? "You win!" : "Race over");
            }
        }
    }

    // ranks by total progress
    std::vector<CarState*> order;
    for (auto& c : g.cars) order.push_back(&c);
    std::sort(order.begin(), order.end(),
              [](CarState* a, CarState* b){ return a->totalProgress > b->totalProgress; });
    for (size_t r = 0; r < order.size(); r++) order[r]->rank = (int)r + 1;

    // HUD
    if (playerCar){
        setTextByName(s, "LabelLap", "LAP " + std::to_string(std::min(std::max(playerCar->lap,0)+1, g.lapCount)) +
                                     "/" + std::to_string(g.lapCount));
        setTextByName(s, "LabelRank", std::to_string(playerCar->rank));
        setTextByName(s, "LabelRankTotal", "/" + std::to_string((int)g.cars.size()));
        char tb[32];
        snprintf(tb, sizeof tb, "%d:%05.2f", (int)(g.raceTimer/60), std::fmod(g.raceTimer, 60.f));
        setTextByName(s, "LabelTime", tb);
        setActiveByName(s, "LabelTimeFromLeader", false);
    }

    // UpdateCameraFollow
    if (g.camEnt >= 0 && playerCar){
        Entity& cam = s.entities[g.camEnt];
        Entity& pe = s.entities[playerCar->ent];
        vec3 fwd = qrot(pe.rot, {0,0,1});
        vec3 targetPos = pe.pos + vec3{0, 1.75f, 0} - fwd * 5.5f;
        float u = clampf(ctx.dt * 7.f, 0, 1);
        static bool snapped = false;
        if (!snapped){ cam.pos = targetPos; cam.rot = pe.rot; snapped = true; }
        cam.pos = lerp(cam.pos, targetPos, u);
        quat lookRot = qmul(pe.rot, qaxis({1,0,0}, 0.12f));
        cam.rot = qslerp(cam.rot, lookRot, u);
    }

    // Rotator decorations
    for (size_t i = 0; i < s.entities.size(); i++){
        Script* rot = findScript(s, (int)i, "Rotator");
        if (!rot || !s.entities[i].active) continue;
        float sp = rot->props.value("RotateSpeed", 20.0f) * PI / 180.f;
        s.entities[i].rot = qnormalize(qmul(qaxis({0,1,0}, sp * ctx.dt), s.entities[i].rot));
    }
}

} // namespace

void registerTinyRacing(){
    Registry::I().scenePer("TinyRacing", racingSystem);
    for (const char* c : {"Car","Player","AI","Race","RaceScene","EndingScene",
                          "MainCamera","ControlPointsAuthoring","Rotator","BoostPad",
                          "UIObject","LapProgress","CarRank","CarInputs","SpeedMultiplier",
                          "Smoke","AudioAssets","PlayAudioOnce","CarAccelerometerSteering",
                          "EndingCameraPosition","StoreDefaultState","UIGameControls"})
        Registry::I().script(c, [](GameContext&, int, Script&){});
}
