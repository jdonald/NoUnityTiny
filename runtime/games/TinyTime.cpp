// TinyTime sample systems, ported from Assets/Scripts (ThemeSystem,
// MoveSystem, DateTimeSystem). Day/night follows the local clock; SPACE
// toggles. Set NUT_TIME_DEMO=1 to cycle day/night every few seconds
// (used for the demo GIF).
#include "../src/game.h"
#include <ctime>
#include <cmath>
#include <cstdlib>
#include <GLFW/glfw3.h>

namespace {

vec4 jcolor(const json& j, vec4 d = {1,1,1,1}){
    if (!j.is_object()) return d;
    return { j.value("r",1.f), j.value("g",1.f), j.value("b",1.f), j.value("a",1.f) };
}
vec3 jv3(const json& j, vec3 d = {0,0,0}){
    if (!j.is_object()) return d;
    return { j.value("x",0.f), j.value("y",0.f), j.value("z",0.f) };
}

struct TimeState {
    bool init = false;
    bool night = false;
    bool applied = false;
    bool toggled = false;   // manual override active
    bool manualNight = false;
};
TimeState g;

void applyTheme(GameContext& ctx, bool night){
    Scene& s = *ctx.scene;
    // theme colors
    json theme;
    for (auto& sc : s.scripts) if (sc.cls == "ThemeAuthoring") theme = sc.props;
    if (theme.is_null()) return;
    vec4 bg = jcolor(theme[night ? "m_NightBackground" : "m_DaylightBackground"]);
    vec4 amb = jcolor(theme[night ? "m_NightAmbientColor" : "m_DaylightAmbientColor"]);
    vec4 ui = jcolor(theme[night ? "m_NightUIColor" : "m_DaylightUIColor"]);
    for (auto& cam : s.cameras) cam.bg = bg;
    s.rs.ambientSky = amb;
    for (auto& t : s.texts) t.color = ui;
    // dynamic objects (DOTS semantics: Disabled is per-entity, so plain
    // group parents must not hide re-enabled children)
    auto hasDynamic = [&](int idx){
        for (int si : s.entities[idx].scripts)
            if (s.scripts[si].cls == "DynamicObject") return true;
        return false;
    };
    for (size_t i = 0; i < s.entities.size(); i++){
        Entity& e = s.entities[i];
        for (int si : e.scripts){
            Script& sc = s.scripts[si];
            if (sc.cls == "DynamicObject"){
                int showOn = sc.props.value("ShowOn", 0); // 0 day 1 night
                e.active = (showOn == 1) == night;
                if (e.active){
                    int a = e.parent;
                    while (a >= 0){
                        if (!s.entities[a].active && !hasDynamic(a)) s.entities[a].active = true;
                        a = s.entities[a].parent;
                    }
                }
            } else if (sc.cls == "FireLight" && e.light >= 0){
                Light& l = s.lights[e.light];
                if (night){
                    if (l.intensity == 0) l.intensity = sc.props.value("Intensity", 1.0f);
                    if (l.intensity == 0) l.intensity = 1.0f;
                } else {
                    l.intensity = 0;
                }
            }
        }
    }
}

void tinyTimeSystem(GameContext& ctx){
    Scene& s = *ctx.scene;
    time_t now = time(nullptr);
    struct tm* lt = localtime(&now);
    bool night = lt->tm_hour < 6 || lt->tm_hour > 17;

    static bool demo = getenv("NUT_TIME_DEMO") != nullptr;
    if (demo){
        night = std::fmod(ctx.time, 8.0) >= 4.0;
    } else {
        if (ctx.input->keysDown[GLFW_KEY_SPACE]){
            g.toggled = true;
            g.manualNight = !(g.init ? g.night : night);
        }
        if (g.toggled) night = g.manualNight;
    }

    if (!g.init || night != g.night){
        g.night = night;
        g.init = true;
        applyTheme(ctx, night);
    }

    // clock text
    int hours12 = lt->tm_hour % 12;
    char buf[64];
    snprintf(buf, sizeof buf, "%02d:%02d", hours12, lt->tm_min);
    static const char* days[] = {"Sunday","Monday","Tuesday","Wednesday","Thursday","Friday","Saturday"};
    char datebuf[64];
    snprintf(datebuf, sizeof datebuf, "%s %02d/%02d", days[lt->tm_wday], lt->tm_mon+1, lt->tm_mday);
    int te = s.findByName("TimeText");
    int de = s.findByName("DateText");
    if (te >= 0 && s.entities[te].text >= 0) s.texts[s.entities[te].text].content = buf;
    if (de >= 0 && s.entities[de].text >= 0) s.texts[s.entities[de].text].content = datebuf;
}

// MoveSystem: lerp toward Destination; Loop resets, PingPong swaps.
void moveFn(GameContext& ctx, int ei, Script& sc){
    Entity& e = ctx.scene->entities[ei];
    if (!sc.started){
        sc.state["ix"] = e.pos.x; sc.state["iy"] = e.pos.y; sc.state["iz"] = e.pos.z;
        sc.state["dx"] = jv3(sc.props["Destination"]).x;
        sc.state["dy"] = jv3(sc.props["Destination"]).y;
        sc.state["dz"] = jv3(sc.props["Destination"]).z;
        sc.started = true;
    }
    float speed = sc.props.value("Speed", 1.0f);
    int loop = sc.props.value("Loop", 0); // 0 none 1 loop 2 pingpong
    vec3 dest{ sc.state.value("dx",0.f), sc.state.value("dy",0.f), sc.state.value("dz",0.f) };
    vec3 init{ sc.state.value("ix",0.f), sc.state.value("iy",0.f), sc.state.value("iz",0.f) };
    float u = ctx.dt * speed;
    e.pos = lerp(e.pos, dest, u);
    if (length(e.pos - dest) < 0.1f){
        if (loop == 1){
            e.pos = init;
        } else if (loop == 2){
            sc.state["dx"] = init.x; sc.state["dy"] = init.y; sc.state["dz"] = init.z;
            sc.state["ix"] = dest.x; sc.state["iy"] = dest.y; sc.state["iz"] = dest.z;
        }
    }
}

} // namespace

void registerTinyTime(){
    Registry::I().scenePer("TinyTime", tinyTimeSystem);
    Registry::I().script("Move", moveFn);
    Registry::I().script("DynamicObject", [](GameContext&, int, Script&){});
    Registry::I().script("FireLight", [](GameContext&, int, Script&){});
    Registry::I().script("TimeData", [](GameContext&, int, Script&){});
    Registry::I().script("ThemeAuthoring", [](GameContext&, int, Script&){});
}
