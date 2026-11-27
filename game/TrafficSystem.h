#pragma once

#include "engine/core/Math.h"
#include "engine/physics/PhysicsWorld.h"
#include "engine/physics/VehiclePhysics.h"
#include "engine/renderer/Renderer.h"
#include "game/WorldCity.h"

#include <memory>
#include <vector>

namespace game {

struct WorldVehicle {
    const eng::GltfAsset*                 asset = nullptr;
    eng::VehicleArchetype                 archetype = eng::VehicleArchetype::Coupe;
    eng::Vec3                             paintColor = {0.85f, 0.12f, 0.14f};
    bool                                  isPolice = false;
    bool                                  useFullPhysics = false;

    std::unique_ptr<eng::VehiclePhysics>  phys;
    JPH::BodyID                           kinematicBody;

    eng::Vec3                             pos = {0.0f, 0.0f, 0.0f};
    float                                 yaw = 0.0f;
    float                                 speed = 11.0f;
    int                                   axisKind = 0;   // 0=N-S, 1=E-W, 2=parked, 3=police pursue
    float                                 laneCoord = 0.0f;
    float                                 spanCoord = 0.0f;
    float                                 dirSign = 1.0f;
    float                                 islandOffset = 0.0f;
    float                                 minSpan = -126.0f;
    float                                 maxSpan = 126.0f;
    float                                 wheelSpin = 0.0f;
};

enum class PedState {
    Walking = 0,
    IdlePause,
    Fleeing,
    Ragdoll,
    GettingUp
};

struct PedestrianActor {
    const eng::GltfAsset* asset = nullptr;
    JPH::BodyID           bodyId;
    PedState              state = PedState::Walking;

    eng::Vec3             pos = {0.0f, 0.0f, 0.0f};
    eng::Vec3             vel = {0.0f, 0.0f, 0.0f};
    float                 yaw = 0.0f;
    float                 baseSpeed = 1.6f;
    float                 stridePhase = 0.0f;
    float                 idleTimer = 0.0f;
    float                 stateTimer = 0.0f;
    float                 ragdollCalmTimer = 0.0f;
    float                 leanPitch = 0.0f;
    float                 bankRoll = 0.0f;
    float                 headYaw = 0.0f;
    float                 ragdollAlpha = 0.0f;
    eng::Mat4             renderWorld = eng::Mat4::Identity();

    float                 minS = -20.0f;
    float                 maxS = 20.0f;
    float                 fixedC = 0.0f;
    float                 homeY = 0.14f;
    float                 dirSign = 1.0f;
    bool                  alongZ = true;
    int                   clipIdx = -1;
};

class TrafficSystem {
public:
    void SpawnAll(eng::PhysicsWorld& physics, const AssetLibrary& assets);
    void Shutdown(eng::PhysicsWorld& physics);

    void Update(
        eng::PhysicsWorld& physics,
        const eng::Vec3& playerPos,
        int activeVehicleIdx,
        int wantedStars,
        float dt,
        float totalTimeSec);

    void SubmitToRenderer(
        eng::Renderer& renderer,
        eng::PhysicsWorld& physics,
        const AssetLibrary& assets,
        const eng::MeshBuffer& unitBox,
        float totalTimeSec) const;

    bool      EnsureFullPhysics(eng::PhysicsWorld& physics, int idx);
    int       FindNearestEnterableVehicle(eng::PhysicsWorld& physics, const eng::Vec3& pos, float maxDist = 5.5f) const;
    bool      FindNearestPoliceLight(eng::PhysicsWorld& physics, const eng::Vec3& refPos, eng::Vec3& outPos, float& outIntensity) const;
    eng::Vec3 GetVehiclePosition(eng::PhysicsWorld& physics, int idx) const;
    int       ConsumePedHitCount();

    std::vector<WorldVehicle>&       Vehicles() { return m_vehicles; }
    const std::vector<WorldVehicle>& Vehicles() const { return m_vehicles; }
    int                              PoliceCountActive(int wantedStars) const;

private:
    std::vector<WorldVehicle>    m_vehicles;
    std::vector<PedestrianActor> m_peds;
    int                          m_pedHitCount = 0;
};

} // namespace game