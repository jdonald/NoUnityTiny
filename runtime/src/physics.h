#pragma once
#include "game.h"

// Bullet-backed physics world built from Unity.Physics authoring components
// (PhysicsShapeAuthoring / PhysicsBodyAuthoring) and classic colliders.
class PhysicsWorld {
public:
    void ensureBuilt(GameContext& ctx);   // (re)build when the scene changes
    void step(GameContext& ctx);          // fixed-step + write back transforms
    void applyImpulse(int entity, const vec3& imp);
    void setVelocity(int entity, const vec3& v);
    vec3 velocity(int entity);
    bool grounded(int entity);
    bool hasBody(int entity) const;
    void setKinematicTarget(int entity);  // push entity transform into body
    static PhysicsWorld& I();
private:
    struct Impl;
    Impl* impl = nullptr;
};

void registerPhysicsSystems();
