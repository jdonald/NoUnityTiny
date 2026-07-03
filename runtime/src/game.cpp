#include "game.h"
#include <set>
#include <cstdio>

Registry& Registry::I(){ static Registry r; return r; }

void runSystems(GameContext& ctx){
    Scene& s = *ctx.scene;
    static std::set<std::string> warned;
    for (size_t i = 0; i < s.entities.size(); i++){
        Entity& e = s.entities[i];
        if (!s.activeInHierarchy((int)i)) continue;
        for (int si : e.scripts){
            Script& sc = s.scripts[si];
            auto it = Registry::I().scripts.find(sc.cls);
            if (it == Registry::I().scripts.end()){
                if (warned.insert(sc.cls).second && sc.cls.rfind("guid:", 0) != 0)
                    fprintf(stderr, "[game] no system for script '%s'\n", sc.cls.c_str());
                continue;
            }
            it->second(ctx, (int)i, sc);
        }
    }
    auto& reg = Registry::I().sceneSystems;
    auto run = [&](const std::string& key){
        auto it = reg.find(key);
        if (it != reg.end()) for (auto& fn : it->second) fn(ctx);
    };
    run("");
    run(ctx.app->project);
}
