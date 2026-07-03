// RuntimeGeometry3D sample, ported from GeometryMainSystem.cs.
// Programmatic scene: light gray background, three colored directional
// lights, a spinning super torus knot, and mouse-drawn extruded tube
// strokes (click-drag to draw, C cycles color, V cycles size).
// NUT_RG_DEMO=1 draws scripted strokes for GIF capture.
#include "../src/game.h"
#include <cmath>
#include <cstdlib>
#include <GLFW/glfw3.h>

namespace {

const float PI = 3.14159265358979f;

// superellipse helper: signed power of trig terms
static float spow(float v, float e){
    return (v < 0 ? -1.f : 1.f) * std::pow(std::fabs(v), e);
}

std::shared_ptr<SubMesh> makeSuperTorusKnot(float innerR, int innerN, float outerR,
                                            int outerN, int p, int q,
                                            float innerE, float outerE){
    auto m = std::make_shared<SubMesh>();
    m->flags = 1 | 16;
    // (p,q) torus knot center curve on torus of major radius outerR
    auto curve = [&](float t)->vec3{
        float r = outerR * (1.f + 0.5f * spow(std::cos(q * t), outerE));
        return { r * spow(std::cos(p * t), 1.f),
                 0.5f * outerR * spow(std::sin(q * t), outerE),
                 r * spow(std::sin(p * t), 1.f) };
    };
    for (int i = 0; i <= outerN; i++){
        float t = 2 * PI * i / outerN;
        vec3 c = curve(t);
        vec3 c2 = curve(t + 0.01f);
        vec3 T = normalize(c2 - c);
        vec3 up = std::fabs(T.y) > 0.9f ? vec3{1,0,0} : vec3{0,1,0};
        vec3 N = normalize(cross(up, T));
        vec3 B = cross(T, N);
        for (int j = 0; j <= innerN; j++){
            float a = 2 * PI * j / innerN;
            float ca = spow(std::cos(a), innerE), sa = spow(std::sin(a), innerE);
            vec3 n = N * ca + B * sa;
            vec3 v = c + n * innerR;
            m->pos.insert(m->pos.end(), {v.x, v.y, v.z});
            vec3 nn = normalize(n);
            m->nrm.insert(m->nrm.end(), {nn.x, nn.y, nn.z});
            m->col.insert(m->col.end(), {1,1,1,1});
        }
    }
    for (int i = 0; i < outerN; i++)
        for (int j = 0; j < innerN; j++){
            uint32_t a = i*(innerN+1)+j, b = a+1, c = a+innerN+1, d = c+1;
            m->idx.insert(m->idx.end(), {a,b,c, b,d,c});
        }
    m->computeAABB();
    m->dirty = true;
    return m;
}

// extruded tube along a point list (FillExtrudedLineCircle equivalent)
void fillTube(SubMesh& m, const std::vector<vec3>& pts, float radius, int segs,
              const vec3& color){
    m.pos.clear(); m.nrm.clear(); m.col.clear(); m.idx.clear();
    m.flags = 1 | 16;
    if (pts.size() < 2) return;
    // parallel transport frame
    vec3 T = normalize(pts[1] - pts[0]);
    vec3 up = std::fabs(T.y) > 0.9f ? vec3{1,0,0} : vec3{0,1,0};
    vec3 N = normalize(cross(up, T)), B = cross(T, N);
    for (size_t i = 0; i < pts.size(); i++){
        if (i > 0){
            vec3 T2 = normalize(pts[std::min(i+1, pts.size()-1)] - pts[i-1]);
            vec3 axis = cross(T, T2);
            float s = length(axis), c = dot(T, T2);
            if (s > 1e-5f){
                quat r = qaxis(axis * (1.f/s), std::atan2(s, c));
                N = qrot(r, N); B = qrot(r, B);
            }
            T = T2;
        }
        float taper = 1.0f;
        if (i == 0 || i == pts.size()-1) taper = 0.05f;  // pinch ends
        else if (i == 1 || i == pts.size()-2) taper = 0.7f;
        for (int j = 0; j <= segs; j++){
            float a = 2 * PI * j / segs;
            vec3 n = N * std::cos(a) + B * std::sin(a);
            vec3 v = pts[i] + n * (radius * taper);
            m.pos.insert(m.pos.end(), {v.x, v.y, v.z});
            m.nrm.insert(m.nrm.end(), {n.x, n.y, n.z});
            m.col.insert(m.col.end(), {color.x, color.y, color.z, 1});
        }
    }
    int ring = segs + 1;
    for (size_t i = 0; i + 1 < pts.size(); i++)
        for (int j = 0; j < segs; j++){
            uint32_t a = (uint32_t)(i*ring+j), b = a+1, c = a+ring, d = c+1;
            m.idx.insert(m.idx.end(), {a,b,c, b,d,c});
        }
    m.computeAABB();
    m.dirty = true;
}

// catmull-rom resample at fixed spacing
std::vector<vec3> resample(const std::vector<vec3>& pts, float spacing){
    std::vector<vec3> out;
    if (pts.size() < 2) return pts;
    auto cr = [&](int i0, float u)->vec3{
        int n = (int)pts.size();
        auto P = [&](int i){ return pts[clampf((float)i, 0, (float)(n-1))]; };
        vec3 p0=P(i0-1), p1=P(i0), p2=P(i0+1), p3=P(i0+2);
        float u2=u*u, u3=u2*u;
        return (p1*2.f + (p2-p0)*u + (p0*2.f - p1*5.f + p2*4.f - p3)*u2
                + (p1*3.f - p0 - p2*3.f + p3)*u3) * 0.5f;
    };
    out.push_back(pts[0]);
    vec3 last = pts[0];
    for (size_t i = 0; i + 1 < pts.size(); i++){
        for (int k = 1; k <= 8; k++){
            vec3 v = cr((int)i, k/8.f);
            if (length(v - last) >= spacing){
                out.push_back(v);
                last = v;
            }
        }
    }
    return out;
}

void smooth(std::vector<vec3>& pts){
    if (pts.size() < 3) return;
    std::vector<vec3> c = pts;
    for (size_t i = 1; i + 1 < pts.size(); i++)
        pts[i] = (c[i-1] + c[i]*2.f + c[i+1]) * 0.25f;
}

struct RGState {
    bool created = false;
    int knotEntity = -1;
    int curStroke = -1;              // entity being drawn
    std::vector<vec3> drawPts;
    int colorIdx = 0, sizeIdx = 1;
    bool wasDown = false;
    double demoT0 = 0;
    int demoStroke = 0;
};
RGState g;

const vec3 palette[] = {{1,1,1},{1,.2f,.2f},{.2f,1,.2f},{.2f,.2f,1},{1,1,.2f},{.2f,1,1},{1,.2f,1}};
const float sizes[] = {.025f,.05f,.1f,.2f,.4f};

int newEntity(Scene& s, const std::string& name){
    Entity e;
    e.name = name;
    s.entities.push_back(e);
    return (int)s.entities.size() - 1;
}

vec3 screenToWorld(GameContext& ctx, float mx, float my, float depth){
    // camera at (0,0,-4) identity rotation, fov 60, unproject at plane z-dist
    float aspect = (float)ctx.width / ctx.height;
    float ty = std::tan(60.f * PI / 360.f);
    float ndcx = (mx / ctx.width) * 2 - 1;
    float ndcy = 1 - (my / ctx.height) * 2;
    return { ndcx * ty * aspect * depth, ndcy * ty * depth, -4.f + depth };
}

void createScene(GameContext& ctx){
    Scene& s = *ctx.scene;
    // neutralize converted scene lights & camera settings
    for (auto& l : s.lights) l.enabled = false;
    s.rs.ambientMode = 3;
    s.rs.ambientSky = {0.35f, 0.35f, 0.35f, 1};  // pre-encoded (engine converts to linear)
    s.rs.hasSkybox = false;
    bool haveCam = false;
    for (auto& e : s.entities){
        if (e.camera >= 0){
            haveCam = true;
            e.pos = {0,0,-4}; e.rot = {0,0,0,1};
            Camera& c = s.cameras[e.camera];
            c.fov = 60; c.nearZ = 0.1f; c.farZ = 50; c.clearFlags = 2;
            c.bg = {1.0f, 1.0f, 1.0f, 1};
        }
    }
    if (!haveCam){
        int ce = newEntity(s, "camera");
        s.entities[ce].pos = {0,0,-4};
        s.entities[ce].camera = (int)s.cameras.size();
        Camera c; c.fov = 60; c.nearZ = 0.1f; c.farZ = 50; c.clearFlags = 2;
        c.bg = {1.0f,1.0f,1.0f,1};
        s.cameras.push_back(c);
    }
    // three colored directionals (dirs from the C# source)
    vec3 cols[3] = {{1,.3f,.2f},{.1f,1,.2f},{.1f,.2f,1}};
    vec3 dirs[3] = {{-1,-1,1},{1,1,1},{0,1,1}};
    for (int i = 0; i < 3; i++){
        int le = newEntity(s, "dirlight");
        vec3 d = normalize(dirs[i]);
        // orient +z toward d
        vec3 axis = cross({0,0,1}, d);
        float sl = length(axis), cl = dot({0,0,1}, d);
        quat r = sl > 1e-5f ? qaxis(axis*(1.f/sl), std::atan2(sl, cl)) : quat{0,0,0,1};
        s.entities[le].rot = r;
        s.entities[le].light = (int)s.lights.size();
        Light l; l.type = 1;
        // colors here are linear (authored in code); pre-encode so the
        // engine's sRGB->linear conversion recovers them
        l.color = { powf(cols[i].x, 1/2.2f), powf(cols[i].y, 1/2.2f), powf(cols[i].z, 1/2.2f) };
        l.intensity = 0.62f; l.shadows = 0;
        s.lights.push_back(l);
    }
    // knot
    int ke = newEntity(s, "knot");
    Entity& k = s.entities[ke];
    k.renderer = (int)s.renderers.size();
    Renderer r;
    r.dynamicMesh = makeSuperTorusKnot(.1f, 48, .65f, 96, 3, 2, .9f, .8f);
    r.materials = { (int)s.materials.size() };
    s.renderers.push_back(r);
    Material mat;
    mat.name = "plain"; mat.shader = "lit";
    mat.baseColor = {1,1,1,1}; mat.metallic = 0; mat.smoothness = .18f;
    s.materials.push_back(mat);
    g.knotEntity = ke;
    g.created = true;
}

void spinKnot(GameContext& ctx){
    if (g.knotEntity < 0) return;
    Entity& e = ctx.scene->entities[g.knotEntity];
    quat spin = qnormalize({0, .2f, .1f, 1});
    quat step = qslerp({0,0,0,1}, spin, ctx.dt * 2.0f);
    e.rot = qnormalize(qmul(step, e.rot));
}

void beginStroke(GameContext& ctx, vec3 pos){
    Scene& s = *ctx.scene;
    int se = newEntity(s, "stroke");
    Entity& e = s.entities[se];
    e.renderer = (int)s.renderers.size();
    Renderer r;
    r.dynamicMesh = std::make_shared<SubMesh>();
    r.materials = { 0 };
    for (size_t i = 0; i < s.materials.size(); i++)
        if (s.materials[i].name == "plain") r.materials = { (int)i };
    s.renderers.push_back(r);
    g.curStroke = se;
    g.drawPts.clear();
    g.drawPts.push_back(pos);
    // seed with a small blob so a click shows something
    std::vector<vec3> seed = {pos, pos + vec3{0.01f,0,0}};
    fillTube(*r.dynamicMesh, seed, sizes[g.sizeIdx], 9, palette[g.colorIdx]);
}

void continueStroke(GameContext& ctx, vec3 pos){
    if (g.curStroke < 0) return;
    Scene& s = *ctx.scene;
    if (!g.drawPts.empty() && length(pos - g.drawPts.back()) < 0.01f) return;
    g.drawPts.push_back(pos);
    auto pts = resample(g.drawPts, .075f);
    if (pts.size() >= 3){
        smooth(pts); smooth(pts);
        Renderer& r = s.renderers[s.entities[g.curStroke].renderer];
        fillTube(*r.dynamicMesh, pts, sizes[g.sizeIdx], 9, palette[g.colorIdx]);
    }
}

void rgSystem(GameContext& ctx){
    if (!g.created) createScene(ctx);
    spinKnot(ctx);
    Scene& s = *ctx.scene;
    Input& in = *ctx.input;

    static bool demo = getenv("NUT_RG_DEMO") != nullptr;
    if (demo){
        // scripted strokes: spiral around the knot, one every 3 seconds
        double t = ctx.time;
        int stroke = (int)(t / 3.0);
        double u = std::fmod(t, 3.0) / 3.0 * 2 * PI * 2.5;
        if (stroke < 4){
            if (stroke != g.demoStroke || g.curStroke < 0){
                g.demoStroke = stroke;
                g.colorIdx = (stroke * 2 + 1) % 7;
                float ang0 = stroke * PI / 2;
                vec3 p{std::cos(ang0) * 1.3f, std::sin(ang0) * 1.0f, 0};
                beginStroke(ctx, p);
            } else {
                float ang0 = stroke * PI / 2;
                float rr = 1.1f + 0.25f * std::sin(u * 1.7);
                vec3 p{ std::cos(ang0 + (float)u * 0.35f) * rr,
                        std::sin(ang0 + (float)u * 0.30f) * rr * 0.8f,
                        0.4f * std::sin(u) };
                continueStroke(ctx, p);
            }
        }
        return;
    }

    if (in.keysDown[GLFW_KEY_C]) g.colorIdx = (g.colorIdx + 1) % 7;
    if (in.keysDown[GLFW_KEY_V]) g.sizeIdx = (g.sizeIdx + 1) % 5;
    bool down = in.mouseDown[0];
    if (down && !g.wasDown) beginStroke(ctx, screenToWorld(ctx, (float)in.mouseX, (float)in.mouseY, 4.f));
    else if (down) continueStroke(ctx, screenToWorld(ctx, (float)in.mouseX, (float)in.mouseY, 4.f));
    else if (g.wasDown) g.curStroke = -1;
    g.wasDown = down;
    (void)s;
}

} // namespace

void registerRuntimeGeometry3D(){
    Registry::I().scenePer("RuntimeGeometry3D", rgSystem);
}
