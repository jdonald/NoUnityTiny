// Systems shared across samples (Unity.Tiny-style helpers).
#include "../src/game.h"

static float jf(const json& j, const char* k, float d = 0){
    if (!j.contains(k)) return d;
    const auto& v = j[k];
    if (v.is_number()) return v.get<float>();
    return d;
}

void registerCommonSystems(){
    // Tiny3D/general: Rotate { speedX, speedY, speedZ } - continuous rotation
    Registry::I().script("Rotate", [](GameContext& ctx, int ei, Script& sc){
        float t = (float)ctx.time;
        float sx = jf(sc.props, "speedX"), sy = jf(sc.props, "speedY"), sz = jf(sc.props, "speedZ");
        Entity& e = ctx.scene->entities[ei];
        quat qx = qaxis({1,0,0}, t * sx);
        quat qy = qaxis({0,1,0}, t * sy);
        quat qz = qaxis({0,0,1}, t * sz);
        if (!sc.started){
            sc.state["rot0"] = {e.rot.x, e.rot.y, e.rot.z, e.rot.w};
            sc.started = true;
        }
        e.rot = qnormalize(qmul(qz, qmul(qy, qx)));
    });
}
