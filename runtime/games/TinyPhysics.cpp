// TinyPhysics sample systems, ported from Assets/Scripts/Systems:
// MoveWithKeyboardSystem, MovementSystem, JumpSystem, GroundedSystem,
// CharacterStateSystem, PlayerAnimationSystem. WASD/arrows move Billy,
// SPACE jumps. NUT_TP_DEMO=1 walks a scripted path for GIF capture.
#include "../src/game.h"
#include "../src/physics.h"
#include <cmath>
#include <cstdlib>
#include <GLFW/glfw3.h>

namespace {

struct TPState {
    bool inited = false;
};
TPState g;

vec3 demoDir(double t){
    // scripted stroll: onto the platform, around, then off and back
    double seg = std::fmod(t, 12.0);
    if (seg < 2.0) return {0,0,1};
    if (seg < 3.5) return {-1,0,0.2f};
    if (seg < 5.0) return {0,0,0};
    if (seg < 7.0) return {1,0,-0.2f};
    if (seg < 8.5) return {0.3f,0,-1};
    if (seg < 9.5) return {0,0,0};
    return {-0.6f,0,0.8f};
}

void tinyPhysicsSystem(GameContext& ctx){
    Scene& s = *ctx.scene;
    PhysicsWorld& pw = PhysicsWorld::I();
    pw.ensureBuilt(ctx);

    static bool demo = getenv("NUT_TP_DEMO") != nullptr;

    // ---- MoveWithKeyboardSystem: set move direction + jump trigger
    vec3 dir{0,0,0};
    dir.x = ctx.input->axisH;
    dir.z = ctx.input->axisV;
    bool jumpKey = ctx.input->keysDown[GLFW_KEY_SPACE];
    if (demo){
        dir = demoDir(ctx.time);
        double seg = std::fmod(ctx.time, 12.0);
        jumpKey = (seg > 4.4 && seg < 4.5) || (seg > 9.0 && seg < 9.1);
    }
    if (length(dir) > 1e-4f) dir = normalize(dir);

    for (size_t i = 0; i < s.entities.size(); i++){
        Entity& e = s.entities[i];
        Script *moveable = nullptr, *jumper = nullptr, *character = nullptr, *anim = nullptr;
        bool keyboard = false;
        for (int si : e.scripts){
            Script& sc = s.scripts[si];
            if (sc.cls == "Moveable") moveable = &sc;
            else if (sc.cls == "Jumper") jumper = &sc;
            else if (sc.cls == "Character") character = &sc;
            else if (sc.cls == "MoveWithKeyboard") keyboard = true;
            else if (sc.cls == "TinyAnimationAuthoring") anim = &sc;
        }
        if (!moveable || !keyboard || !pw.hasBody((int)i)) continue;

        float moveForce = moveable->props.value("moveForce", 20.0f);
        bool isGrounded = pw.grounded((int)i);

        // ---- MovementSystem: impulse + look rotation (speed-capped)
        if (length(dir) > 1e-4f){
            vec3 v = pw.velocity((int)i);
            float horiz = std::sqrt(v.x*v.x + v.z*v.z);
            if (horiz < 2.2f)
                pw.applyImpulse((int)i, dir * moveForce * ctx.dt);
            float yaw = std::atan2(dir.x, dir.z);
            e.rot = qaxis({0,1,0}, yaw);
        }
        // ---- JumpSystem
        float jumpImpulse = jumper ? jumper->props.value("jumpImpulse", 5.0f) : 5.0f;
        bool jumped = false;
        if (jumpKey && jumper && isGrounded){
            pw.applyImpulse((int)i, {0, jumpImpulse, 0});
            jumped = true;
        }
        // ---- CharacterStateSystem -> clip index: 0 idle, 1 run, 2 jump
        if (character && anim){
            vec3 v = pw.velocity((int)i);
            int state;
            if (!isGrounded || jumped) state = 2;
            else if (std::fabs(v.x) > 0.12f || std::fabs(v.z) > 0.12f) state = 1;
            else state = 0;
            int prev = anim->state.value("clipSel", 0);
            if (prev != state){
                anim->state["clipSel"] = state;
                anim->state["clipT0"] = ctx.time;
            }
        }
    }

    // ---- physics step
    pw.step(ctx);
    if (demo && getenv("NUT_TP_DBG") && (ctx.frame % 30 == 0)){
        int b = s.findByName("Billy");
        if (b >= 0) fprintf(stderr, "[tp] t=%.1f billy=(%.2f %.2f %.2f) grounded=%d\n",
            ctx.time, s.entities[b].pos.x, s.entities[b].pos.y, s.entities[b].pos.z,
            (int)pw.grounded(b));
    }
}

} // namespace

void registerTinyPhysics(){
    Registry::I().scenePer("TinyPhysics", tinyPhysicsSystem);
    for (const char* c : {"Moveable","Jumper","Character","MoveWithKeyboard",
                          "MoveWithVirtualJoystick","Collideable","Tappable",
                          "JumpWithTap","VirtualJoystick","Swipeable","Draggable",
                          "Proximity","Elevator","Button","PhysicsShapeAuthoring",
                          "PhysicsBodyAuthoring"})
        Registry::I().script(c, [](GameContext&, int, Script&){});
}
