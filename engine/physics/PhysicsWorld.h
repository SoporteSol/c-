#pragma once

#include "engine/core/Math.h"

#include <Jolt/Jolt.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Body/BodyID.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
#include <Jolt/Physics/Collision/ContactListener.h>

#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace eng {

namespace Layers {
static constexpr JPH::ObjectLayer NON_MOVING   = 0;
static constexpr JPH::ObjectLayer VEHICLE      = 1;
static constexpr JPH::ObjectLayer CHARACTER    = 2;
static constexpr JPH::ObjectLayer DYNAMIC_PROP = 3;
static constexpr JPH::uint        NUM_LAYERS   = 4;
} // namespace Layers

namespace BroadPhaseLayers {
static constexpr JPH::BroadPhaseLayer NON_MOVING(0);
static constexpr JPH::BroadPhaseLayer MOVING(1);
static constexpr JPH::uint            NUM_LAYERS(2);
} // namespace BroadPhaseLayers

struct CollisionImpact {
    Vec3     position = {0.0f, 0.0f, 0.0f};
    float    speed    = 0.0f;
    uint32_t bodyA    = 0;
    uint32_t bodyB    = 0;
};

inline Vec3 FromJolt(JPH::Vec3Arg v) { return {v.GetX(), v.GetY(), v.GetZ()}; }
inline JPH::Vec3 ToJolt(const Vec3& v) { return {v.x, v.y, v.z}; }

inline Mat4 JoltToMat4(JPH::RMat44Arg rm) {
    Mat4 out;
    for (int col = 0; col < 4; ++col) {
        JPH::Vec4 c = rm.GetColumn4(col);
        out.m[col][0] = c.GetX();
        out.m[col][1] = c.GetY();
        out.m[col][2] = c.GetZ();
        out.m[col][3] = c.GetW();
    }
    return out;
}

class PhysicsWorld {
public:
    PhysicsWorld();
    ~PhysicsWorld();

    bool Init();
    void Shutdown();
    void OptimizeBroadPhase();
    void Step(float dt);

    JPH::BodyID CreateStaticBox(const Vec3& center, const Vec3& halfExtents, float friction = 0.85f, float restitution = 0.05f);
    JPH::BodyID CreateStaticTriangleMesh(const std::vector<Vec3>& vertices, const std::vector<uint32_t>& indices, float friction = 0.90f);
    JPH::BodyID CreateDynamicBox(const Vec3& center, const Vec3& halfExtents, float massKg, float yaw = 0.0f, float friction = 0.65f);
    JPH::BodyID CreateKinematicBox(const Vec3& center, const Vec3& halfExtents, float yaw = 0.0f, JPH::ObjectLayer layer = Layers::VEHICLE);
    JPH::BodyID CreateKinematicCapsule(const Vec3& feetPos, float halfHeight, float radius, float yaw, JPH::ObjectLayer layer = Layers::CHARACTER);

    void SetBodyTransform(JPH::BodyID id, const Vec3& pos, float yaw, const Vec3& linVel = {0, 0, 0});
    void SetCapsuleMotionKinematic(JPH::BodyID id, const Vec3& feetPos, float halfHeight, float radius, float yaw);
    void MoveKinematic(JPH::BodyID id, const Vec3& targetPos, float yaw, float dt);
    void SetDynamicAndImpulse(JPH::BodyID id, const Vec3& linearVel, const Vec3& angularVel);
    void LaunchBodyRagdoll(JPH::BodyID id, const Vec3& linearVel, const Vec3& angularVel);
    Mat4 GetBodyTransform(JPH::BodyID id) const;
    Vec3 GetBodyPosition(JPH::BodyID id) const;
    Vec3 GetBodyVelocity(JPH::BodyID id) const;
    void DestroyBody(JPH::BodyID id);

    bool Raycast(
        const Vec3& origin,
        const Vec3& dirNormalized,
        float maxDist,
        JPH::BodyID ignoreBody,
        float& outHitDist,
        Vec3& outHitNormal) const;

    void DrainImpacts(std::vector<CollisionImpact>& out);

    JPH::PhysicsSystem&               System() { return *m_physics; }
    const JPH::PhysicsSystem&         System() const { return *m_physics; }
    JPH::TempAllocator&               TempAlloc() { return *m_tempAlloc; }
    const JPH::BroadPhaseLayerInterface& BPLayerInterface() const;
    const JPH::ObjectVsBroadPhaseLayerFilter& ObjVsBpFilter() const;
    const JPH::ObjectLayerPairFilter& ObjPairFilter() const;

    int BodyCount() const;
    float LastStepMs() const { return m_lastStepMs; }

private:
    class BPLayerInterfaceImpl;
    class ObjVsBpFilterImpl;
    class ObjLayerPairFilterImpl;
    class ImpactContactListener;

    std::unique_ptr<JPH::TempAllocatorImpl>      m_tempAlloc;
    std::unique_ptr<JPH::JobSystemThreadPool>    m_jobSystem;
    std::unique_ptr<BPLayerInterfaceImpl>        m_bpLayerInterface;
    std::unique_ptr<ObjVsBpFilterImpl>           m_objVsBpFilter;
    std::unique_ptr<ObjLayerPairFilterImpl>      m_objPairFilter;
    std::unique_ptr<ImpactContactListener>       m_contactListener;
    std::unique_ptr<JPH::PhysicsSystem>          m_physics;

    float m_accumulator = 0.0f;
    float m_lastStepMs  = 0.0f;
    bool  m_initialized = false;
};

} // namespace eng
