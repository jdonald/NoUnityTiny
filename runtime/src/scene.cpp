#include "scene.h"
#include <cstdio>
#include <fstream>

static bool readAll(const std::string& p, std::vector<unsigned char>& out){
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    f.seekg(0, std::ios::end);
    out.resize((size_t)f.tellg());
    f.seekg(0);
    f.read((char*)out.data(), out.size());
    return true;
}

struct Rd {
    const unsigned char* p; size_t n, off = 0;
    bool ok = true;
    template<class T> T get(){
        T v{};
        if (off + sizeof(T) > n){ ok = false; return v; }
        memcpy(&v, p + off, sizeof(T)); off += sizeof(T);
        return v;
    }
    std::string str(){
        uint32_t l = get<uint32_t>();
        if (!ok || off + l > n){ ok = false; return {}; }
        std::string s((const char*)p + off, l); off += l;
        return s;
    }
    void floats(std::vector<float>& v, size_t count){
        v.resize(count);
        if (off + count*4 > n){ ok = false; return; }
        memcpy(v.data(), p + off, count*4); off += count*4;
    }
};

bool loadNMesh(const std::string& path, Model& out){
    std::vector<unsigned char> buf;
    if (!readAll(path, buf)) return false;
    Rd r{buf.data(), buf.size()};
    if (r.get<uint32_t>() != 0x31534D4E) return false; // 'NMS1'
    uint32_t nm = r.get<uint32_t>();
    out.meshes.resize(nm);
    for (uint32_t i = 0; i < nm && r.ok; i++){
        SubMesh& m = out.meshes[i];
        m.name = r.str();
        uint32_t nv = r.get<uint32_t>(), ni = r.get<uint32_t>();
        m.flags = r.get<uint32_t>();
        r.floats(m.pos, nv*3);
        if (m.flags & 1) r.floats(m.nrm, nv*3);
        if (m.flags & 2) r.floats(m.tan, nv*4);
        if (m.flags & 4) r.floats(m.uv0, nv*2);
        if (m.flags & 8) r.floats(m.uv1, nv*2);
        if (m.flags & 16) r.floats(m.col, nv*4);
        if (m.flags & 32){
            m.boneIdx.resize(nv*4);
            if (r.off + nv*8 <= r.n){ memcpy(m.boneIdx.data(), r.p+r.off, nv*8); r.off += nv*8; }
            r.floats(m.boneW, nv*4);
        }
        m.idx.resize(ni);
        if (r.off + ni*4 <= r.n){ memcpy(m.idx.data(), r.p+r.off, ni*4); r.off += ni*4; }
        uint32_t nb = r.get<uint32_t>();
        m.bones.resize(nb);
        for (uint32_t b = 0; b < nb && r.ok; b++){
            m.bones[b].node = r.str();
            for (int k = 0; k < 16; k++) m.bones[b].offset.m[k] = r.get<float>();
        }
        m.aabbMin = { 1e30f, 1e30f, 1e30f}; m.aabbMax = {-1e30f,-1e30f,-1e30f};
        for (uint32_t v = 0; v < nv; v++){
            float x=m.pos[v*3], y=m.pos[v*3+1], z=m.pos[v*3+2];
            m.aabbMin.x=std::min(m.aabbMin.x,x); m.aabbMin.y=std::min(m.aabbMin.y,y); m.aabbMin.z=std::min(m.aabbMin.z,z);
            m.aabbMax.x=std::max(m.aabbMax.x,x); m.aabbMax.y=std::max(m.aabbMax.y,y); m.aabbMax.z=std::max(m.aabbMax.z,z);
        }
    }
    uint32_t na = r.get<uint32_t>();
    out.clips.resize(r.ok ? na : 0);
    for (uint32_t a = 0; a < na && r.ok; a++){
        AnimClip& c = out.clips[a];
        c.name = r.str();
        c.duration = r.get<float>();
        uint32_t nc = r.get<uint32_t>();
        c.channels.resize(nc);
        for (uint32_t ch = 0; ch < nc && r.ok; ch++){
            AnimChannel& cc = c.channels[ch];
            cc.node = r.str();
            uint32_t np = r.get<uint32_t>();
            cc.pos.resize(np);
            for (auto& k : cc.pos){ k.t = r.get<float>(); k.v = {r.get<float>(), r.get<float>(), r.get<float>()}; }
            uint32_t nr = r.get<uint32_t>();
            cc.rot.resize(nr);
            for (auto& k : cc.rot){ k.t = r.get<float>(); k.q = {r.get<float>(), r.get<float>(), r.get<float>(), r.get<float>()}; }
            uint32_t ns = r.get<uint32_t>();
            cc.scl.resize(ns);
            for (auto& k : cc.scl){ k.t = r.get<float>(); k.v = {r.get<float>(), r.get<float>(), r.get<float>()}; }
        }
    }
    return r.ok;
}

static vec4 jvec4(const json& j, vec4 d = {0,0,0,1}){
    if (!j.is_array()) return d;
    vec4 v = d;
    if (j.size() > 0) v.x = j[0].get<float>();
    if (j.size() > 1) v.y = j[1].get<float>();
    if (j.size() > 2) v.z = j[2].get<float>();
    if (j.size() > 3) v.w = j[3].get<float>();
    return v;
}
static vec3 jvec3(const json& j, vec3 d = {0,0,0}){
    vec4 v = jvec4(j, {d.x,d.y,d.z,0});
    return {v.x,v.y,v.z};
}

static void parseMaterial(const json& jm, Material& m){
    m.name = jm.value("name", "");
    m.id = jm.value("id", "");
    m.shader = jm.value("shader", "lit");
    m.baseColor = jvec4(jm.value("baseColor", json()), {1,1,1,1});
    if (jm.contains("baseMap")){
        m.baseMap = jm["baseMap"].value("tex", -1);
        m.baseST = jvec4(jm["baseMap"].value("st", json()), {1,1,0,0});
    }
    if (jm.contains("bumpMap")){
        m.bumpMap = jm["bumpMap"].value("tex", -1);
        m.bumpScale = jm.value("bumpScale", 1.0f);
    }
    if (jm.contains("emission")) m.emission = jvec3(jm["emission"]);
    if (jm.contains("emissionMap")) m.emissionMap = jm["emissionMap"].value("tex", -1);
    m.metallic = jm.value("metallic", 0.0f);
    m.smoothness = jm.value("smoothness", 0.5f);
    m.surface = jm.value("surface", 0);
    m.blend = jm.value("blend", 0);
    m.alphaClip = jm.value("alphaClip", 0);
    m.cutoff = jm.value("cutoff", 0.5f);
    m.cull = jm.value("cull", 2);
    m.queue = jm.value("queue", 2000);
    m.skyTint = jvec4(jm.value("skyTint", json()), {0.5f,0.5f,0.5f,1});
    m.groundColor = jvec4(jm.value("groundColor", json()), {0.369f,0.349f,0.341f,1});
    m.exposure = jm.value("exposure", 1.3f);
    m.atmosphereThickness = jm.value("atmosphereThickness", 1.0f);
    m.sunSize = jm.value("sunSize", 0.04f);
}

bool AppData::load(const std::string& dir){
    dataDir = dir;
    std::ifstream f(dir + "/app.json");
    if (!f){ fprintf(stderr, "cannot open %s/app.json\n", dir.c_str()); return false; }
    json j; f >> j;
    project = j.value("project", "");
    for (auto& s : j.value("scenes", json::array())) sceneNames.push_back(s.get<std::string>());
    for (auto& t : j.value("textures", json::array())){
        TextureAsset ta;
        ta.id = t.value("id", "");
        ta.file = t.value("file", "");
        ta.srgb = t.value("srgb", true);
        ta.normal = t.value("normal", false);
        ta.repeat = t.value("wrap", "repeat") == std::string("repeat");
        ta.linear = t.value("filter", "linear") == std::string("linear");
        ta.hdr = t.value("hdr", false);
        textures.push_back(ta);
    }
    for (auto& m : j.value("models", json::array())){
        Model mo;
        mo.id = m.value("id", "");
        if (!loadNMesh(dir + "/" + m.value("file", ""), mo)){
            fprintf(stderr, "failed to load model %s\n", mo.id.c_str());
        }
        modelByGuid[mo.id] = (int)models.size();
        models.push_back(std::move(mo));
    }
    for (auto& fo : j.value("fonts", json::array())){
        FontAsset fa;
        fa.id = fo.value("id", "");
        fa.file = fo.value("file", "");
        readAll(dir + "/" + fa.file, fa.data);
        fonts.push_back(std::move(fa));
    }
    for (auto& an : j.value("anims", json::array())){
        AnimClip c;
        std::ifstream cf(dir + "/" + an.value("file", ""));
        if (cf){
            json cj; cf >> cj;
            c.name = cj.value("name", "");
            c.duration = cj.value("duration", 1.0f);
            c.loop = cj.value("loop", true);
            for (auto& ch : cj.value("channels", json::array())){
                AnimChannel cc;
                cc.node = ch.value("path", "");
                for (auto& k : ch.value("pos", json::array()))
                    cc.pos.push_back({k[0].get<float>(), {k[1].get<float>(), k[2].get<float>(), k[3].get<float>()}});
                for (auto& k : ch.value("rot", json::array()))
                    cc.rot.push_back({k[0].get<float>(), {k[1].get<float>(), k[2].get<float>(), k[3].get<float>(), k[4].get<float>()}});
                for (auto& k : ch.value("scl", json::array()))
                    cc.scl.push_back({k[0].get<float>(), {k[1].get<float>(), k[2].get<float>(), k[3].get<float>()}});
                c.channels.push_back(std::move(cc));
            }
        }
        clips.push_back(std::move(c));
    }
    return true;
}

bool AppData::loadScene(const std::string& name, Scene& s){
    std::ifstream f(dataDir + "/scenes/" + name + ".json");
    if (!f){ fprintf(stderr, "no scene %s\n", name.c_str()); return false; }
    json j; f >> j;
    s.raw = j;
    s.name = j.value("name", name);
    if (j.contains("renderSettings")){
        auto& r = j["renderSettings"];
        s.rs.ambientMode = r.value("ambientMode", 0);
        s.rs.ambientSky = jvec4(r.value("ambientSky", json()));
        s.rs.ambientEquator = jvec4(r.value("ambientEquator", json()));
        s.rs.ambientGround = jvec4(r.value("ambientGround", json()));
        s.rs.ambientIntensity = r.value("ambientIntensity", 1.0f);
        s.rs.fog = r.value("fog", false);
        s.rs.fogColor = jvec4(r.value("fogColor", json()));
        s.rs.fogMode = r.value("fogMode", 3);
        s.rs.fogDensity = r.value("fogDensity", 0.01f);
        s.rs.fogStart = r.value("fogStart", 0.0f);
        s.rs.fogEnd = r.value("fogEnd", 300.0f);
        if (r.contains("skybox")){
            s.rs.hasSkybox = true;
            parseMaterial(r["skybox"], s.rs.skybox);
            s.rs.skybox.shader = "skybox";
        }
    }
    for (auto& jm : j.value("materials", json::array())){
        Material m; parseMaterial(jm, m);
        s.materials.push_back(m);
    }
    for (auto& je : j.value("entities", json::array())){
        Entity e;
        e.name = je.value("name", "");
        e.tag = je.value("tag", "");
        e.layer = je.value("layer", 0);
        e.parent = je.value("parent", -1);
        e.active = je.value("active", true);
        e.pos = jvec3(je.value("pos", json()));
        vec4 r4 = jvec4(je.value("rot", json()), {0,0,0,1});
        e.rot = {r4.x, r4.y, r4.z, r4.w};
        e.scale = jvec3(je.value("scale", json()), {1,1,1});
        if (je.contains("renderer")){
            auto& jr = je["renderer"];
            Renderer r;
            r.model = jr.value("model", -1);
            r.builtin = jr.value("builtin", "");
            if (jr.contains("meshes")) for (auto& mi : jr["meshes"]) r.meshes.push_back(mi.get<int>());
            if (jr.contains("materials")) for (auto& mi : jr["materials"]) r.materials.push_back(mi.get<int>());
            r.castShadows = jr.value("castShadows", true);
            r.enabled = jr.value("enabled", true);
            r.skinned = jr.value("skinned", false);
            e.renderer = (int)s.renderers.size();
            s.renderers.push_back(r);
        }
        if (je.contains("light")){
            auto& jl = je["light"];
            Light l;
            l.type = jl.value("type", 1);
            l.color = jvec3(jl.value("color", json()), {1,1,1});
            l.intensity = jl.value("intensity", 1.0f);
            l.range = jl.value("range", 10.0f);
            l.spotAngle = jl.value("spotAngle", 30.0f);
            l.innerSpotAngle = jl.value("innerSpotAngle", 21.8f);
            l.shadows = jl.value("shadows", 0);
            l.shadowStrength = jl.value("shadowStrength", 1.0f);
            l.shadowBias = jl.value("shadowBias", 0.05f);
            l.shadowNormalBias = jl.value("shadowNormalBias", 0.4f);
            l.enabled = jl.value("enabled", true);
            e.light = (int)s.lights.size();
            s.lights.push_back(l);
        }
        if (je.contains("camera")){
            auto& jc = je["camera"];
            Camera c;
            c.fov = jc.value("fov", 60.0f);
            c.nearZ = jc.value("near", 0.3f);
            c.farZ = jc.value("far", 1000.0f);
            c.clearFlags = jc.value("clearFlags", 1);
            c.bg = jvec4(jc.value("bg", json()));
            c.ortho = jc.value("ortho", false);
            c.orthoSize = jc.value("orthoSize", 5.0f);
            c.enabled = jc.value("enabled", true);
            c.depth = jc.value("depth", 0.0f);
            e.camera = (int)s.cameras.size();
            s.cameras.push_back(c);
        }
        if (je.contains("particles")){
            auto& jp = je["particles"];
            ParticleComp pc;
            pc.duration = jp.value("duration", 5.0f);
            pc.looping = jp.value("looping", true);
            pc.prewarm = jp.value("prewarm", false);
            pc.maxParticles = jp.value("maxParticles", 100);
            auto pair = [&](const char* k, float* dst, float dflt){
                if (jp.contains(k) && jp[k].is_array() && jp[k].size() >= 2){
                    dst[0] = jp[k][0].get<float>(); dst[1] = jp[k][1].get<float>();
                } else { dst[0] = dst[1] = dflt; }
            };
            pair("lifetime", pc.lifetime, 5);
            pair("speed", pc.speed, 1);
            pair("size", pc.size, 1);
            pc.rate = jp.value("rate", 0.0f);
            pc.coneAngle = jp.value("coneAngle", 25.0f);
            pc.radius = jp.value("radius", 0.1f);
            pc.renderMode = jp.value("renderMode", 0);
            pc.model = jp.value("mesh", json::object()).value("model", -1);
            if (jp.contains("mesh") && jp["mesh"].contains("meshes"))
                for (auto& mi : jp["mesh"]["meshes"]) pc.meshes.push_back(mi.get<int>());
            if (jp.contains("materials"))
                for (auto& mi : jp["materials"]) pc.materials.push_back(mi.get<int>());
            e.particles = (int)s.particleSystems.size();
            s.particleSystems.push_back(pc);
        }
        if (je.contains("scripts")){
            for (auto& js : je["scripts"]){
                Script sc;
                sc.cls = js.value("cls", "");
                sc.props = js.value("props", json::object());
                if (sc.cls == "TextMeshProUGUI" || sc.cls == "TextMeshPro"){
                    TextComp tc;
                    auto& pr = sc.props;
                    if (pr.contains("m_text")){
                        auto& t = pr["m_text"];
                        tc.content = t.is_string() ? t.get<std::string>() : t.dump();
                    }
                    tc.screenSize = pr.value("m_fontSize", 36.0f);
                    if (pr.contains("m_fontColor")){
                        auto& c = pr["m_fontColor"];
                        tc.color = {c.value("r",1.f), c.value("g",1.f), c.value("b",1.f), c.value("a",1.f)};
                    }
                    tc.align = pr.value("m_HorizontalAlignment", 2);
                    if (tc.align == 1) tc.align = 0;        // TMP: 1 left
                    else if (tc.align == 2) tc.align = 2;   // center
                    else if (tc.align == 4) tc.align = 4;   // right
                    if (pr.contains("m_fontAsset") && pr["m_fontAsset"].is_object())
                        tc.font = pr["m_fontAsset"].value("font", 0);
                    tc.screenSpace = (sc.cls == "TextMeshProUGUI");
                    if (je.contains("rect")){
                        auto& r = je["rect"];
                        auto ap = r.value("anchoredPos", json::array({0,0}));
                        tc.screenPos = { ap[0].get<float>(), ap[1].get<float>() };
                        auto amin = r.value("anchorMin", json::array({0,0}));
                        auto amax = r.value("anchorMax", json::array({0,0}));
                        tc.anchorFrac = { (amin[0].get<float>()+amax[0].get<float>())*0.5f,
                                          (amin[1].get<float>()+amax[1].get<float>())*0.5f };
                    }
                    e.text = (int)s.texts.size();
                    s.texts.push_back(tc);
                }
                e.scripts.push_back((int)s.scripts.size());
                s.scripts.push_back(sc);
            }
        }
        s.entities.push_back(e);
    }
    return true;
}

mat4 entityWorld(Scene& s, int i){
    Entity& e = s.entities[i];
    if (e.worldValid) return e.world;
    mat4 local = mtrs(e.pos, e.rot, e.scale);
    e.world = (e.parent >= 0) ? mmul(entityWorld(s, e.parent), local) : local;
    e.worldValid = true;
    return e.world;
}

void updateWorlds(Scene& s){
    for (auto& e : s.entities) e.worldValid = false;
    for (size_t i = 0; i < s.entities.size(); i++) entityWorld(s, (int)i);
}
