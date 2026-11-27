#include "engine/physics/PhysicsWorld.h"
#include "engine/core/Log.h"

#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyActivationListener.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/CastResult.h>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <thread>

namespace eng {

class PhysicsWorld::BPLayerInterfaceImpl final : public JPH::BroadPhaseLayerInterface {
public:
    BPLayerInterfaceImpl() {
        m_objectToBP[Layers::NON_MOVING]   = BroadPhaseLayers::NON_MOVING;
        m_objectToBP[Layers::VEHICLE]      = BroadPhaseLayers::MOVING;
        m_objectToBP[Layers::CHARACTER]    = BroadPhaseLayers::MOVING;
        m_objectToBP[Layers::DYNAMIC_PROP] = BroadPhaseLayers::MOVING;
    }

    JPH::uint GetNumBroadPhaseLayers() const override { return BroadPhaseLayers::NUM_LAYERS; }

    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer inLayer) const override {
        return (inLayer < Layers::NUM_LAYERS) ? m_objectToBP[inLayer] : BroadPhaseLayers::MOVING;
    }

#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer inLayer) const override {
        switch (static_cast<JPH::BroadPhaseLayer::Type>(inLayer)) {
            case 0: return "NON_MOVING";
            case 1: return "MOVING";
            default: return "UNKNOWN";
        }
    }
#endif

private:
    JPH::BroadPhaseLayer m_objectToBP[Layers::NUM_LAYERS]{};
};

class PhysicsWorld::ObjVsBpFilterImpl final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer inLayer1, JPH::BroadPhaseLayer inLayer2) const override {
        switch (inLayer1) {
            case Layers::NON_MOVING:   return inLayer2 == BroadPhaseLayers::MOVING;
            case Layers::VEHICLE:      return true;
            case Layers::CHARACTER:    return true;
            case Layers::DYNAMIC_PROP: return true;
            default:                   return false;
        }
    }
};

class PhysicsWorld::ObjLayerPairFilterImpl final : public JPH::ObjectLayerPairFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer inLayer1, JPH::ObjectLayer inLayer2) const override {
        switch (inLayer1) {
            case Layers::NON_MOVING:
                return inLayer2 != Layers::NON_MOVING;
            case Layers::VEHICLE:
            case Layers::CHARACTER:
            case Layers::DYNAMIC_PROP:
                return true;
            default:
                return false;
        }
    }
};

class PhysicsWorld::ImpactContactListener final : public JPH::ContactListener {
public:
    void OnContactAdded(
        const JPH::Body& inBody1,
        const JPH::Body& inBody2,
        const JPH::ContactManifold& inManifold,
        JPH::ContactSettings&) override
    {
        if (inBody1.IsStatic() && inBody2.IsStatic()) return;
        JPH::Vec3 vRel = inBody1.GetLinearVelocity() - inBody2.GetLinearVelocity();
        float impactSpeed = fabsf(vRel.Dot(inManifold.mWorldSpaceNormal));
        if (impactSpeed > 4.2f) {
            JPH::RVec3 p = (inManifold.mRelativeContactPointsOn1.empty())
                ? inBody1.GetPosition()
                : inManifold.GetWorldSpaceContactPointOn1(0);
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_impacts.size() < 32) {
                m_impacts.push_back({
                    FromJolt(p),
                    impactSpeed,
                    inBody1.GetID().GetIndexAndSequenceNumber(),
                    inBody2.GetID().GetIndexAndSequenceNumber()
                });
            }
        }
    }

    void Drain(std::vector<CollisionImpact>& out) {
        std::lock_guard<std::mutex> lock(m_mutex);
        out.insert(out.end(), m_impacts.begin(), m_impacts.end());
        m_impacts.clear();
    }

private:
    std::mutex                   m_mutex;
    std::vector<CollisionImpact> m_impacts;
};

PhysicsWorld::PhysicsWorld() = default;
PhysicsWorld::~PhysicsWorld() { Shutdown(); }

bool PhysicsWorld::Init() {
    if (m_initialized) return true;

    JPH::RegisterDefaultAllocator();
    JPH::Factory::sInstance = new JPH::Factory();
    JPH::RegisterTypes();

    m_tempAlloc = std::make_unique<JPH::TempAllocatorImpl>(16 * 1024 * 1024);
    unsigned hw = std::thread::hardware_concurrency();
    int numThreads = static_cast<int>(std::clamp(hw > 1 ? hw - 1 : 2u, 1u, 4u));
    m_jobSystem = std::make_unique<JPH::JobSystemThreadPool>(JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, numThreads);

    m_bpLayerInterface = std::make_unique<BPLayerInterfaceImpl>();
    m_objVsBpFilter    = std::make_unique<ObjVsBpFilterImpl>();
    m_objPairFilter    = std::make_unique<ObjLayerPairFilterImpl>();
    m_contactListener  = std::make_unique<ImpactContactListener>();

    m_physics = std::make_unique<JPH::PhysicsSystem>();
    const JPH::uint cMaxBodies             = 8192;
    const JPH::uint cNumBodyMutexes        = 0;
    const JPH::uint cMaxBodyPairs          = 16384;
    const JPH::uint cMaxContactConstraints = 8192;
    m_physics->Init(
        cMaxBodies, cNumBodyMutexes, cMaxBodyPairs, cMaxContactConstraints,
        *m_bpLayerInterface, *m_objVsBpFilter, *m_objPairFilter
    );
    m_physics->SetGravity({0.0f, -15.5f, 0.0f});
    m_physics->SetContactListener(m_contactListener.get());

    m_initialized = true;
    Log::Info("Jolt Physics v5.7.0 initialized (%d worker threads)", numThreads);
    return true;
}

void PhysicsWorld::Shutdown() {
    if (!m_initialized) return;
    m_physics->SetContactListener(nullptr);
    m_physics.reset();
    m_contactListener.reset();
    m_objPairFilter.reset();
    m_objVsBpFilter.reset();
    m_bpLayerInterface.reset();
    m_jobSystem.reset();
    m_tempAlloc.reset();

    JPH::UnregisterTypes();
    delete JPH::Factory::sInstance;
    JPH::Factory::sInstance = nullptr;
    m_initialized = false;
    Log::Info("Jolt Physics shutdown cleanly.");
}

void PhysicsWorld::OptimizeBroadPhase() {
    if (m_physics) m_physics->OptimizeBroadPhase();
}

void PhysicsWorld::Step(float dt) {
    if (!m_physics) return;
    LARGE_INTEGER freq{}, t0{}, t1{};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);

    constexpr float kFixedDt = 1.0f / 60.0f;
    m_accumulator += Clamp(dt, 0.0f, 0.08f);
    int steps = 0;
    while (m_accumulator >= kFixedDt && steps < 3) {
        m_physics->Update(kFixedDt, 1, m_tempAlloc.get(), m_jobSystem.get());
        m_accumulator -= kFixedDt;
        ++steps;
    }

    QueryPerformanceCounter(&t1);
    if (freq.QuadPart > 0) {
        m_lastStepMs = static_cast<float>((t1.QuadPart - t0.QuadPart) * 1000.0 / static_cast<double>(freq.QuadPart));
    }
}

JPH::BodyID PhysicsWorld::CreateStaticBox(const Vec3& center, const Vec3& halfExtents, float friction, float restitution) {
    JPH::BoxShapeSettings shapeSettings({
        std::max(halfExtents.x, 0.05f),
        std::max(halfExtents.y, 0.05f),
        std::max(halfExtents.z, 0.05f)
    });
    JPH::ShapeSettings::ShapeResult res = shapeSettings.Create();
    if (!res.IsValid()) return JPH::BodyID();

    JPH::BodyCreationSettings bcs(
        res.Get(), ToJolt(center), JPH::Quat::sIdentity(),
        JPH::EMotionType::Static, Layers::NON_MOVING
    );
    bcs.mFriction = friction;
    bcs.mRestitution = restitution;
    return m_physics->GetBodyInterface().CreateAndAddBody(bcs, JPH::EActivation::DontActivate);
}

JPH::BodyID PhysicsWorld::CreateStaticTriangleMesh(const std::vector<Vec3>& vertices, const std::vector<uint32_t>& indices, float friction) {
    if (vertices.empty() || indices.size() < 3) return JPH::BodyID();
    JPH::VertexList jVerts;
    jVerts.reserve(vertices.size());
    for (const auto& v : vertices) jVerts.push_back(JPH::Float3(v.x, v.y, v.z));

    JPH::IndexedTriangleList jTris;
    jTris.reserve(indices.size() / 3);
    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
        jTris.push_back(JPH::IndexedTriangle(indices[i], indices[i + 1], indices[i + 2]));
    }

    JPH::MeshShapeSettings meshSettings(std::move(jVerts), std::move(jTris));
    JPH::ShapeSettings::ShapeResult res = meshSettings.Create();
    if (!res.IsValid()) return JPH::BodyID();

    JPH::BodyCreationSettings bcs(
        res.Get(), JPH::Vec3::sZero(), JPH::Quat::sIdentity(),
        JPH::EMotionType::Static, Layers::NON_MOVING
    );
    bcs.mFriction = friction;
    return m_physics->GetBodyInterface().CreateAndAddBody(bcs, JPH::EActivation::DontActivate);
}

JPH::BodyID PhysicsWorld::CreateDynamicBox(const Vec3& center, const Vec3& halfExtents, float massKg, float yaw, float friction) {
    JPH::BoxShapeSettings shapeSettings({
        std::max(halfExtents.x, 0.05f),
        std::max(halfExtents.y, 0.05f),
        std::max(halfExtents.z, 0.05f)
    });
    JPH::ShapeSettings::ShapeResult res = shapeSettings.Create();
    if (!res.IsValid()) return JPH::BodyID();

    JPH::Quat rot = JPH::Quat::sRotation(JPH::Vec3::sAxisY(), yaw);
    JPH::BodyCreationSettings bcs(
        res.Get(), ToJolt(center), rot,
        JPH::EMotionType::Dynamic, Layers::DYNAMIC_PROP
    );
    bcs.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
    bcs.mMassPropertiesOverride.mMass = massKg;
    bcs.mFriction = friction;
    bcs.mRestitution = 0.22f;
    bcs.mLinearDamping = 0.08f;
    bcs.mAngularDamping = 0.15f;
    return m_physics->GetBodyInterface().CreateAndAddBody(bcs, JPH::EActivation::DontActivate);
}

JPH::BodyID PhysicsWorld::CreateKinematicBox(const Vec3& center, const Vec3& halfExtents, float yaw, JPH::ObjectLayer layer) {
    JPH::BoxShapeSettings shapeSettings({
        std::max(halfExtents.x, 0.1f),
        std::max(halfExtents.y, 0.1f),
        std::max(halfExtents.z, 0.1f)
    });
    JPH::ShapeSettings::ShapeResult res = shapeSettings.Create();
    if (!res.IsValid()) return JPH::BodyID();

    JPH::Quat rot = JPH::Quat::sRotation(JPH::Vec3::sAxisY(), yaw);
    JPH::BodyCreationSettings bcs(
        res.Get(), ToJolt(center), rot,
        JPH::EMotionType::Kinematic, layer
    );
    return m_physics->GetBodyInterface().CreateAndAddBody(bcs, JPH::EActivation::Activate);
}

JPH::BodyID PhysicsWorld::CreateKinematicCapsule(const Vec3& feetPos, float halfHeight, float radius, float yaw, JPH::ObjectLayer layer) {
    JPH::CapsuleShapeSettings capSettings(std::max(halfHeight, 0.15f), std::max(radius, 0.15f));
    JPH::ShapeSettings::ShapeResult res = capSettings.Create();
    if (!res.IsValid()) return JPH::BodyID();

    Vec3 center = {feetPos.x, feetPos.y + halfHeight + radius, feetPos.z};
    JPH::Quat rot = JPH::Quat::sRotation(JPH::Vec3::sAxisY(), yaw);
    JPH::BodyCreationSettings bcs(
        res.Get(), ToJolt(center), rot,
        JPH::EMotionType::Kinematic, layer
    );
    bcs.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
    bcs.mMassPropertiesOverride.mMass = 75.0f;
    bcs.mFriction = 0.72f;
    bcs.mRestitution = 0.25f;
    bcs.mLinearDamping = 0.16f;
    bcs.mAngularDamping = 0.22f;
    return m_physics->GetBodyInterface().CreateAndAddBody(bcs, JPH::EActivation::Activate);
}

void PhysicsWorld::SetBodyTransform(JPH::BodyID id, const Vec3& pos, float yaw, const Vec3& linVel) {
    if (id.IsInvalid()) return;
    auto& bi = m_physics->GetBodyInterface();
    JPH::Quat rot = JPH::Quat::sRotation(JPH::Vec3::sAxisY(), yaw);
    bi.SetPositionAndRotation(id, ToJolt(pos), rot, JPH::EActivation::Activate);
    bi.SetLinearAndAngularVelocity(id, ToJolt(linVel), JPH::Vec3::sZero());
}

void PhysicsWorld::SetCapsuleMotionKinematic(JPH::BodyID id, const Vec3& feetPos, float halfHeight, float radius, float yaw) {
    if (id.IsInvalid()) return;
    auto& bi = m_physics->GetBodyInterface();
    bi.SetMotionType(id, JPH::EMotionType::Kinematic, JPH::EActivation::Activate);
    Vec3 center = {feetPos.x, feetPos.y + halfHeight + radius, feetPos.z};
    JPH::Quat rot = JPH::Quat::sRotation(JPH::Vec3::sAxisY(), yaw);
    bi.SetPositionAndRotation(id, ToJolt(center), rot, JPH::EActivation::Activate);
    bi.SetLinearAndAngularVelocity(id, JPH::Vec3::sZero(), JPH::Vec3::sZero());
}

void PhysicsWorld::MoveKinematic(JPH::BodyID id, const Vec3& targetPos, float yaw, float dt) {
    if (id.IsInvalid() || dt <= 1e-5f) return;
    JPH::Quat rot = JPH::Quat::sRotation(JPH::Vec3::sAxisY(), yaw);
    m_physics->GetBodyInterface().MoveKinematic(id, ToJolt(targetPos), rot, dt);
}

void PhysicsWorld::SetDynamicAndImpulse(JPH::BodyID id, const Vec3& linearVel, const Vec3& angularVel) {
    if (id.IsInvalid()) return;
    auto& bi = m_physics->GetBodyInterface();
    bi.SetMotionType(id, JPH::EMotionType::Dynamic, JPH::EActivation::Activate);
    bi.SetLinearAndAngularVelocity(id, ToJolt(linearVel), ToJolt(angularVel));
}

void PhysicsWorld::LaunchBodyRagdoll(JPH::BodyID id, const Vec3& linearVel, const Vec3& angularVel) {
    SetDynamicAndImpulse(id, linearVel, angularVel);
}

Mat4 PhysicsWorld::GetBodyTransform(JPH::BodyID id) const {
    if (id.IsInvalid()) return Mat4::Identity();
    return JoltToMat4(m_physics->GetBodyInterface().GetWorldTransform(id));
}

Vec3 PhysicsWorld::GetBodyPosition(JPH::BodyID id) const {
    if (id.IsInvalid()) return {0.0f, 0.0f, 0.0f};
    return FromJolt(m_physics->GetBodyInterface().GetPosition(id));
}

Vec3 PhysicsWorld::GetBodyVelocity(JPH::BodyID id) const {
    if (id.IsInvalid()) return {0.0f, 0.0f, 0.0f};
    return FromJolt(m_physics->GetBodyInterface().GetLinearVelocity(id));
}

void PhysicsWorld::DestroyBody(JPH::BodyID id) {
    if (id.IsInvalid() || !m_physics) return;
    auto& bi = m_physics->GetBodyInterface();
    bi.RemoveBody(id);
    bi.DestroyBody(id);
}

bool PhysicsWorld::Raycast(
    const Vec3& origin,
    const Vec3& dirNormalized,
    float maxDist,
    JPH::BodyID ignoreBody,
    float& outHitDist,
    Vec3& outHitNormal) const
{
    if (!m_physics || maxDist <= 0.01f) return false;
    JPH::RRayCast ray{ToJolt(origin), ToJolt(dirNormalized * maxDist)};
    JPH::RayCastResult hit;

    JPH::IgnoreSingleBodyFilter bodyFilter(ignoreBody);
    const JPH::BroadPhaseLayerFilter bpFilter;
    const JPH::ObjectLayerFilter objFilter;

    if (!m_physics->GetNarrowPhaseQuery().CastRay(ray, hit, bpFilter, objFilter, bodyFilter)) {
        outHitDist = maxDist;
        return false;
    }

    outHitDist = hit.mFraction * maxDist;
    JPH::BodyLockRead lock(m_physics->GetBodyLockInterface(), hit.mBodyID);
    if (lock.Succeeded()) {
        const JPH::Body& b = lock.GetBody();
        JPH::RVec3 hitPos = ray.GetPointOnRay(hit.mFraction);
        outHitNormal = FromJolt(b.GetWorldSpaceSurfaceNormal(hit.mSubShapeID2, hitPos));
    } else {
        outHitNormal = {0.0f, 1.0f, 0.0f};
    }
    return true;
}

void PhysicsWorld::DrainImpacts(std::vector<CollisionImpact>& out) {
    if (m_contactListener) m_contactListener->Drain(out);
}

int PhysicsWorld::BodyCount() const {
    return m_physics ? static_cast<int>(m_physics->GetNumBodies()) : 0;
}

const JPH::BroadPhaseLayerInterface& PhysicsWorld::BPLayerInterface() const {
    return *m_bpLayerInterface;
}

const JPH::ObjectVsBroadPhaseLayerFilter& PhysicsWorld::ObjVsBpFilter() const {
    return *m_objVsBpFilter;
}

const JPH::ObjectLayerPairFilter& PhysicsWorld::ObjPairFilter() const {
    return *m_objPairFilter;
}

} // namespace eng
