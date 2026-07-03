#include "physics.h"
#include <btBulletDynamicsCommon.h>
#include <map>
#include <cstdio>

namespace {

vec3 jv3(const json& j, vec3 d = {0,0,0}){
    if (!j.is_object()) return d;
    return { j.value("x",d.x), j.value("y",d.y), j.value("z",d.z) };
}

btVector3 bt(const vec3& v){ return {v.x, v.y, v.z}; }
vec3 fromBt(const btVector3& v){ return {v.x(), v.y(), v.z()}; }

struct BodyRec {
    btRigidBody* body = nullptr;
    int motionType = 2;            // 0 dyn 1 kin 2 static
    bool character = false;
    bool groundedFlag = false;
    vec3 initialAngVel{0,0,0};
};

} // namespace

struct PhysicsWorld::Impl {
    btDefaultCollisionConfiguration config;
    btCollisionDispatcher dispatcher{&config};
    btDbvtBroadphase broadphase;
    btSequentialImpulseConstraintSolver solver;
    btDiscreteDynamicsWorld world{&dispatcher, &broadphase, &solver, &config};
    std::map<int, BodyRec> bodies;
    std::vector<btCollisionShape*> shapes;
    std::vector<btTriangleMesh*> triMeshes;
    Scene* builtFor = nullptr;

    Impl(){ world.setGravity({0, -9.81f, 0}); }

    ~Impl(){ clear(); }

    void clear(){
        for (auto& [e, r] : bodies){
            world.removeRigidBody(r.body);
            delete r.body->getMotionState();
            delete r.body;
        }
        bodies.clear();
        for (auto* s : shapes) delete s;
        shapes.clear();
        for (auto* t : triMeshes) delete t;
        triMeshes.clear();
    }

    // collect render meshes of an entity subtree (in entity-local space)
    void collectMeshVerts(GameContext& ctx, int ei, std::vector<vec3>& out,
                          std::vector<int>* tris){
        Scene& s = *ctx.scene;
        mat4 rootInv = minverse(entityWorld(s, ei));
        for (size_t i = 0; i < s.entities.size(); i++){
            int c = (int)i;
            bool under = false;
            while (c >= 0){ if (c == ei){ under = true; break; } c = s.entities[c].parent; }
            if (!under || s.entities[i].renderer < 0) continue;
            Renderer& r = s.renderers[s.entities[i].renderer];
            std::vector<SubMesh*> meshes;
            if (r.dynamicMesh) meshes.push_back(r.dynamicMesh.get());
            else if (r.model >= 0)
                for (int mi : r.meshes)
                    if (mi >= 0 && mi < (int)ctx.app->models[r.model].meshes.size())
                        meshes.push_back(&ctx.app->models[r.model].meshes[mi]);
            mat4 toRoot = mmul(rootInv, entityWorld(s, (int)i));
            for (SubMesh* m : meshes){
                int base = (int)out.size();
                for (size_t v = 0; v*3+2 < m->pos.size(); v++)
                    out.push_back(mpoint(toRoot, {m->pos[v*3], m->pos[v*3+1], m->pos[v*3+2]}));
                if (tris)
                    for (size_t k = 0; k + 2 < m->idx.size(); k += 3){
                        tris->push_back(base + m->idx[k]);
                        tris->push_back(base + m->idx[k+1]);
                        tris->push_back(base + m->idx[k+2]);
                    }
            }
        }
    }

    btCollisionShape* makeShape(GameContext& ctx, int ei, Script& sc, bool dynamic){
        auto& p = sc.props;
        int type = p.value("m_ShapeType", 0);
        Scene& s = *ctx.scene;
        // lossy scale approximation from world matrix columns
        mat4 w = entityWorld(s, ei);
        vec3 sx{w.m[0],w.m[1],w.m[2]}, sy{w.m[4],w.m[5],w.m[6]}, sz{w.m[8],w.m[9],w.m[10]};
        vec3 scale{length(sx), length(sy), length(sz)};
        btCollisionShape* shape = nullptr;
        if (type == 0){ // box
            vec3 size = jv3(p.value("m_PrimitiveSize", json::object()), {1,1,1});
            shape = new btBoxShape(bt({size.x*scale.x*0.5f, size.y*scale.y*0.5f, size.z*scale.z*0.5f}));
        } else if (type == 1){ // capsule
            auto cap = p.value("m_Capsule", json::object());
            float radius = cap.value("Radius", 0.5f);
            float height = cap.value("Height", 2.0f);
            int axis = cap.value("Axis", 2);
            float su = axis == 0 ? scale.y : scale.x;   // radial scale approx
            float sa = axis == 0 ? scale.x : (axis == 1 ? scale.y : scale.z);
            float cyl = std::max(0.f, height - 2*radius);
            if (axis == 0) shape = new btCapsuleShapeX(radius*su, cyl*sa);
            else if (axis == 1) shape = new btCapsuleShape(radius*su, cyl*sa);
            else shape = new btCapsuleShapeZ(radius*su, cyl*sa);
        } else if (type == 2){ // sphere
            float r = p.value("m_SphereRadius", 0.5f);
            shape = new btSphereShape(r * std::max({scale.x, scale.y, scale.z}));
        } else if (type == 3){ // cylinder
            auto cyl = p.value("m_Cylinder", json::object());
            float radius = cyl.value("Radius", 0.5f), height = cyl.value("Height", 2.0f);
            int axis = cyl.value("Axis", 2);
            if (axis == 1) shape = new btCylinderShape(bt({radius*scale.x, height*0.5f*scale.y, radius*scale.z}));
            else shape = new btCylinderShapeZ(bt({radius*scale.x, radius*scale.y, height*0.5f*scale.z}));
        } else if (type == 4){ // plane: thin slab matching Unity's 10x10 Plane
            shape = new btBoxShape(bt({5*scale.x, 0.02f, 5*scale.z}));
        } else { // convex hull / mesh from render geometry
            std::vector<vec3> verts;
            std::vector<int> tris;
            collectMeshVerts(ctx, ei, verts, type == 6 && !dynamic ? &tris : nullptr);
            if (verts.empty()) return nullptr;
            if (type == 6 && !dynamic){
                auto* tm = new btTriangleMesh();
                triMeshes.push_back(tm);
                for (size_t k = 0; k + 2 < tris.size(); k += 3)
                    tm->addTriangle(bt(verts[tris[k]]*scale), bt(verts[tris[k+1]]*scale), bt(verts[tris[k+2]]*scale));
                shape = new btBvhTriangleMeshShape(tm, true);
            } else {
                auto* hull = new btConvexHullShape();
                for (auto& v : verts) hull->addPoint(bt(v*scale), false);
                hull->recalcLocalAabb();
                hull->setMargin(0.02f);
                shape = hull;
            }
        }
        if (!shape) return nullptr;
        shapes.push_back(shape);
        // center/orientation offset -> compound
        vec3 center = jv3(p.value("m_PrimitiveCenter", json::object()));
        vec3 orient = type <= 3 ? jv3((p.value("m_PrimitiveOrientation", json::object())).value("Value", json::object())) : vec3{0,0,0};
        if (length(center) > 1e-6f || length(orient) > 1e-4f){
            auto* comp = new btCompoundShape();
            shapes.push_back(comp);
            quat q = qeuler(orient.x, orient.y, orient.z);
            btTransform t;
            t.setOrigin(bt(center*scale));
            t.setRotation({q.x, q.y, q.z, q.w});
            comp->addChildShape(t, shape);
            return comp;
        }
        return shape;
    }

    void build(GameContext& ctx){
        clear();
        Scene& s = *ctx.scene;
        builtFor = &s;
        updateWorlds(s);
        for (size_t i = 0; i < s.entities.size(); i++){
            Entity& e = s.entities[i];
            Script* shapeSc = nullptr; Script* bodySc = nullptr;
            bool isCharacter = false;
            for (int si : e.scripts){
                Script& sc = s.scripts[si];
                if (sc.cls == "PhysicsShapeAuthoring") shapeSc = &sc;
                else if (sc.cls == "PhysicsBodyAuthoring") bodySc = &sc;
                else if (sc.cls == "Character") isCharacter = true;
            }
            if (!shapeSc) continue;
            int motion = bodySc ? bodySc->props.value("m_MotionType", 0) : 2;
            float mass = (motion == 0 && bodySc) ? bodySc->props.value("m_Mass", 1.0f) : 0.f;
            btCollisionShape* shape = makeShape(ctx, (int)i, *shapeSc, motion == 0);
            if (!shape) continue;
            btVector3 inertia(0,0,0);
            if (mass > 0) shape->calculateLocalInertia(mass, inertia);
            mat4 w = entityWorld(s, (int)i);
            btTransform t;
            // orthonormalize rotation from world matrix
            vec3 c0 = normalize({w.m[0],w.m[1],w.m[2]});
            vec3 c1 = normalize({w.m[4],w.m[5],w.m[6]});
            vec3 c2 = normalize({w.m[8],w.m[9],w.m[10]});
            btMatrix3x3 rot(c0.x,c1.x,c2.x, c0.y,c1.y,c2.y, c0.z,c1.z,c2.z);
            t.setBasis(rot);
            t.setOrigin({w.m[12], w.m[13], w.m[14]});
            auto* ms = new btDefaultMotionState(t);
            btRigidBody::btRigidBodyConstructionInfo ci(mass, ms, shape, inertia);
            if (bodySc){
                ci.m_linearDamping = bodySc->props.value("m_LinearDamping", 0.f);
                ci.m_angularDamping = bodySc->props.value("m_AngularDamping", 0.f);
            }
            ci.m_friction = 0.7f;
            ci.m_restitution = 0.05f;
            ci.m_rollingFriction = 0.08f;
            auto* body = new btRigidBody(ci);
            if (motion == 1){
                body->setCollisionFlags(body->getCollisionFlags() | btCollisionObject::CF_KINEMATIC_OBJECT);
                body->setActivationState(DISABLE_DEACTIVATION);
            }
            if (motion == 0){
                body->setActivationState(DISABLE_DEACTIVATION);
                if (bodySc){
                    float gf = bodySc->props.value("m_GravityFactor", 1.0f);
                    body->setGravity(btVector3(0, -9.81f * gf, 0));
                    vec3 lv = jv3(bodySc->props.value("m_InitialLinearVelocity", json::object()));
                    vec3 av = jv3(bodySc->props.value("m_InitialAngularVelocity", json::object()));
                    body->setLinearVelocity(bt(lv));
                    body->setAngularVelocity(bt(av));
                }
                if (isCharacter){
                    body->setAngularFactor({0,0,0});
                    body->setFriction(0.9f);
                }
            }
            world.addRigidBody(body);
            BodyRec rec;
            rec.body = body;
            rec.motionType = motion;
            rec.character = isCharacter;
            if (bodySc && motion == 1)
                rec.initialAngVel = jv3(bodySc->props.value("m_InitialAngularVelocity", json::object()));
            bodies[(int)i] = rec;
        }
        printf("[physics] %zu bodies\n", bodies.size());
    }

    void step(GameContext& ctx){
        Scene& s = *ctx.scene;
        // kinematic: entity -> body (also spin kinematics with initial angvel)
        for (auto& [ei, r] : bodies){
            if (r.motionType != 1) continue;
            Entity& e = s.entities[ei];
            if (length(r.initialAngVel) > 1e-6f){
                vec3 av = r.initialAngVel;
                float ang = length(av) * ctx.dt;
                e.rot = qnormalize(qmul(qaxis(normalize(av), ang), e.rot));
                e.worldValid = false;
            }
            mat4 w = entityWorld(s, ei);
            btTransform t;
            vec3 c0 = normalize({w.m[0],w.m[1],w.m[2]});
            vec3 c1 = normalize({w.m[4],w.m[5],w.m[6]});
            vec3 c2 = normalize({w.m[8],w.m[9],w.m[10]});
            t.setBasis({c0.x,c1.x,c2.x, c0.y,c1.y,c2.y, c0.z,c1.z,c2.z});
            t.setOrigin({w.m[12], w.m[13], w.m[14]});
            r.body->getMotionState()->setWorldTransform(t);
            r.body->setWorldTransform(t);
        }
        // characters: keep upright, sync game-set rotation into body
        for (auto& [ei, r] : bodies){
            if (!r.character || r.motionType != 0) continue;
            Entity& e = s.entities[ei];
            btTransform t = r.body->getWorldTransform();
            t.setRotation({e.rot.x, e.rot.y, e.rot.z, e.rot.w});
            r.body->setWorldTransform(t);
        }

        world.stepSimulation(ctx.dt, 4, 1.f/120.f);

        // grounded flags: any near-vertical contact below the body center
        for (auto& [ei, r] : bodies) r.groundedFlag = false;
        int nm = dispatcher.getNumManifolds();
        for (int i = 0; i < nm; i++){
            auto* man = dispatcher.getManifoldByIndexInternal(i);
            for (auto& [ei, r] : bodies){
                if (r.motionType != 0) continue;
                bool a = man->getBody0() == r.body, b = man->getBody1() == r.body;
                if (!a && !b) continue;
                for (int c = 0; c < man->getNumContacts(); c++){
                    // m_normalWorldOnB points from B toward A
                    float ny = man->getContactPoint(c).m_normalWorldOnB.y();
                    if ((a && ny > 0.5f) || (b && ny < -0.5f))
                        r.groundedFlag = true;
                }
            }
        }

        // write back dynamics
        for (auto& [ei, r] : bodies){
            if (r.motionType != 0) continue;
            Entity& e = s.entities[ei];
            btTransform t;
            r.body->getMotionState()->getWorldTransform(t);
            btVector3 o = t.getOrigin();
            btQuaternion q = t.getRotation();
            if (e.parent < 0){
                e.pos = {o.x(), o.y(), o.z()};
                e.rot = {q.x(), q.y(), q.z(), q.w()};
            } else {
                mat4 pw = entityWorld(s, e.parent);
                mat4 pwInv = minverse(pw);
                vec3 lp = mpoint(pwInv, {o.x(), o.y(), o.z()});
                e.pos = lp;
                // rotation: parentInvRot * q  (assume parent rot ~ known via quaternion from matrix; skip for now)
                e.rot = {q.x(), q.y(), q.z(), q.w()};
            }
            e.worldValid = false;
        }
    }
};

PhysicsWorld& PhysicsWorld::I(){ static PhysicsWorld w; return w; }

void PhysicsWorld::ensureBuilt(GameContext& ctx){
    if (!impl) impl = new Impl();
    if (impl->builtFor != ctx.scene) impl->build(ctx);
}
void PhysicsWorld::step(GameContext& ctx){
    if (!impl || impl->builtFor != ctx.scene) ensureBuilt(ctx);
    impl->step(ctx);
}
bool PhysicsWorld::hasBody(int e) const { return impl && impl->bodies.count(e); }
void PhysicsWorld::applyImpulse(int e, const vec3& imp){
    if (!hasBody(e)) return;
    impl->bodies[e].body->applyCentralImpulse(bt(imp));
}
void PhysicsWorld::setVelocity(int e, const vec3& v){
    if (!hasBody(e)) return;
    impl->bodies[e].body->setLinearVelocity(bt(v));
}
vec3 PhysicsWorld::velocity(int e){
    if (!hasBody(e)) return {};
    return fromBt(impl->bodies[e].body->getLinearVelocity());
}
bool PhysicsWorld::grounded(int e){
    if (!hasBody(e)) return false;
    return impl->bodies[e].groundedFlag;
}
void PhysicsWorld::setKinematicTarget(int){}

void registerPhysicsSystems(){}
