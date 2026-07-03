// TinyAquarium sample systems (PlayerSystem port): arrow keys/WASD swim the
// seahorse in the tank plane; it flips to face its travel direction.
#include "../src/game.h"
#include <cmath>

namespace {

void playerFn(GameContext& ctx, int ei, Script& sc){
    if (sc.cls != "Player") return;
    Entity& e = ctx.scene->entities[ei];
    float speed = sc.props.value("Speed", 0.05f);
    auto lim = [&](const char* k, float dx, float dy)->vec2{
        if (sc.props.contains(k) && sc.props[k].is_object())
            return { sc.props[k].value("x", dx), sc.props[k].value("y", dy) };
        return {dx, dy};
    };
    vec2 vlim = lim("VerticalLimit", 2.f, -2.f);    // x = max, y = min
    vec2 hlim = lim("HorizontalLimit", 4.f, -4.f);
    float ax = ctx.input->axisH, ay = ctx.input->axisV;
    // demo mode: swim a lazy figure for GIF capture
    if (getenv("NUT_AQ_DEMO")){
        ax = std::sin(ctx.time * 0.9);
        ay = std::cos(ctx.time * 0.55) * 0.6f;
    }
    vec3 old = e.pos;
    vec3 next = e.pos + vec3{0, ay * speed, -ax * speed};
    e.pos = { next.x, clampf(next.y, vlim.y, vlim.x), clampf(next.z, hlim.y, hlim.x) };
    float dz = old.z - e.pos.z;
    if (std::fabs(dz) > 1e-6f)
        e.rot = qaxis({0,1,0}, dz < 0 ? 0.f : 3.14159265f);
}

} // namespace

void registerTinyAquarium(){
    Registry::I().script("Player", playerFn);
    Registry::I().script("PlayerInput", [](GameContext&, int, Script&){});
}
