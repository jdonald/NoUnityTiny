// Animation clip evaluation + the engine-level playback systems
// ("Animator" and "TinyAnimationAuthoring" script classes).
#include "game.h"
#include <cmath>

static vec3 evalV(const std::vector<AnimKeyV>& keys, float t, vec3 def){
    if (keys.empty()) return def;
    if (t <= keys.front().t) return keys.front().v;
    if (t >= keys.back().t) return keys.back().v;
    for (size_t i = 0; i + 1 < keys.size(); i++){
        if (t >= keys[i].t && t <= keys[i+1].t){
            float u = (t - keys[i].t) / std::max(1e-6f, keys[i+1].t - keys[i].t);
            return lerp(keys[i].v, keys[i+1].v, u);
        }
    }
    return keys.back().v;
}
static quat evalQ(const std::vector<AnimKeyQ>& keys, float t, quat def){
    if (keys.empty()) return def;
    if (t <= keys.front().t) return keys.front().q;
    if (t >= keys.back().t) return keys.back().q;
    for (size_t i = 0; i + 1 < keys.size(); i++){
        if (t >= keys[i].t && t <= keys[i+1].t){
            float u = (t - keys[i].t) / std::max(1e-6f, keys[i+1].t - keys[i].t);
            return qslerp(keys[i].q, keys[i+1].q, u);
        }
    }
    return keys.back().q;
}

// resolve an animation channel target under `root`: path segments by name,
// or (for model clips) any descendant whose name equals the channel node.
static int resolveTarget(Scene& s, int root, const std::string& path){
    if (path.empty()) return root;
    // try path walk
    int cur = root;
    size_t pos = 0;
    bool ok = true;
    while (pos < path.size() && ok){
        size_t slash = path.find('/', pos);
        std::string seg = path.substr(pos, slash == std::string::npos ? std::string::npos : slash - pos);
        int found = -1;
        for (size_t i = 0; i < s.entities.size(); i++){
            if (s.entities[i].parent == cur && s.entities[i].name == seg){ found = (int)i; break; }
        }
        if (found < 0){ ok = false; break; }
        cur = found;
        if (slash == std::string::npos) return cur;
        pos = slash + 1;
    }
    // fallback: match last segment among descendants of root
    std::string last = path;
    size_t sl = path.rfind('/');
    if (sl != std::string::npos) last = path.substr(sl + 1);
    for (size_t i = 0; i < s.entities.size(); i++){
        if (s.entities[i].name != last) continue;
        int c = (int)i;
        while (c >= 0){ if (c == root) return (int)i; c = s.entities[c].parent; }
    }
    return -1;
}

void applyClip(Scene& s, int rootEntity, const AnimClip& clip, float time,
               std::vector<int>* targetCache){
    float t = clip.loop && clip.duration > 0 ? std::fmod(time, clip.duration)
                                             : std::min(time, clip.duration);
    for (size_t c = 0; c < clip.channels.size(); c++){
        const AnimChannel& ch = clip.channels[c];
        int tgt;
        if (targetCache){
            if (targetCache->size() != clip.channels.size())
                targetCache->assign(clip.channels.size(), -2);
            tgt = (*targetCache)[c];
            if (tgt == -2){
                tgt = resolveTarget(s, rootEntity, ch.node);
                (*targetCache)[c] = tgt;
            }
        } else tgt = resolveTarget(s, rootEntity, ch.node);
        if (tgt < 0) continue;
        Entity& e = s.entities[tgt];
        if (!ch.pos.empty()) e.pos = evalV(ch.pos, t, e.pos);
        if (!ch.rot.empty()) e.rot = evalQ(ch.rot, t, e.rot);
        if (!ch.scl.empty()) e.scale = evalV(ch.scl, t, e.scale);
    }
}

// caches per script instance, keyed by script index (scene reload clears
// scripts, so stale entries are harmless but wasteful; fine for our scale)
static std::map<const Script*, std::vector<int>> gTargetCache;

static const AnimClip* clipForScript(GameContext& ctx, Script& sc, int entityIdx){
    // 1) explicit clip indices from the builder (Animator / TinyAnimation)
    auto tryIdx = [&](const json& v)->const AnimClip*{
        if (v.is_number_integer()){
            int i = v.get<int>();
            if (i >= 0 && i < (int)ctx.app->clips.size()) return &ctx.app->clips[i];
        }
        if (v.is_object() && v.contains("anim")){
            int i = v["anim"].get<int>();
            if (i >= 0 && i < (int)ctx.app->clips.size()) return &ctx.app->clips[i];
        }
        return nullptr;
    };
    if (sc.props.contains("clips"))
        for (auto& v : sc.props["clips"]){ if (auto* c = tryIdx(v)) return c; }
    if (sc.props.contains("animationClips"))
        for (auto& v : sc.props["animationClips"]){ if (auto* c = tryIdx(v)) return c; }
    // 2) model-embedded clips: find the model this entity descends from
    (void)entityIdx;
    return nullptr;
}

void registerAnimationSystems(){
    auto animFn = [](GameContext& ctx, int ei, Script& sc){
        const AnimClip* clip = clipForScript(ctx, sc, ei);
        if (!clip) return;
        applyClip(*ctx.scene, ei, *clip, (float)ctx.time, &gTargetCache[&sc]);
    };
    Registry::I().script("Animator", animFn);
    Registry::I().script("TinyAnimationAuthoring", animFn);
    Registry::I().script("TextMeshProUGUI", [](GameContext&, int, Script&){});
    Registry::I().script("TextMeshPro", [](GameContext&, int, Script&){});
}
