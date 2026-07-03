// Minimal Unity-ParticleSystem-compatible simulation: cone-shaped mesh/
// billboard emitters with constant rate, lifetime, speed and size ranges.
// Simulation runs in emitter-local space (Unity default).
#include "game.h"
#include <cmath>

static float frand(){ return (float)rand() / RAND_MAX; }

void updateParticles(GameContext& ctx){
    Scene& s = *ctx.scene;
    for (size_t i = 0; i < s.entities.size(); i++){
        Entity& e = s.entities[i];
        if (e.particles < 0) continue;
        ParticleComp& pc = s.particleSystems[e.particles];
        bool active = s.activeInHierarchy((int)i);
        if (!active){ pc.alive.clear(); pc.emitAcc = 0; continue; }

        auto step = [&](float dt){
            // emit
            pc.emitAcc += pc.rate * dt;
            while (pc.emitAcc >= 1.f && (int)pc.alive.size() < pc.maxParticles){
                pc.emitAcc -= 1.f;
                ParticleComp::P p;
                float ang = pc.coneAngle * 3.14159265f / 180.f;
                float az = frand() * 2 * 3.14159265f;
                float r = std::sqrt(frand()) * pc.radius;
                p.pos = { std::cos(az) * r, std::sin(az) * r, 0 };
                float tilt = frand() * ang;
                float taz = frand() * 2 * 3.14159265f;
                vec3 dir{ std::sin(tilt) * std::cos(taz), std::sin(tilt) * std::sin(taz), std::cos(tilt) };
                float spd = pc.speed[0] + frand() * (pc.speed[1] - pc.speed[0]);
                p.vel = dir * spd;
                p.life = pc.lifetime[0] + frand() * (pc.lifetime[1] - pc.lifetime[0]);
                p.size = pc.size[0] + frand() * (pc.size[1] - pc.size[0]);
                p.age = 0;
                pc.alive.push_back(p);
            }
            // integrate
            for (auto& p : pc.alive){
                p.age += dt;
                p.pos += p.vel * dt;
            }
            pc.alive.erase(std::remove_if(pc.alive.begin(), pc.alive.end(),
                [](const ParticleComp::P& p){ return p.age >= p.life; }), pc.alive.end());
        };

        if (!pc.started){
            pc.started = true;
            if (pc.prewarm){
                float total = std::max(pc.duration, pc.lifetime[1]);
                for (float t = 0; t < total; t += 0.1f) step(0.1f);
            }
        }
        step(ctx.dt);
    }
}
