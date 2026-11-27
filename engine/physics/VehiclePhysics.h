#pragma once

#include "engine/core/Math.h"
#include "engine/physics/PhysicsWorld.h"

#include <Jolt/Jolt.h>
#include <Jolt/Physics/Vehicle/VehicleConstraint.h>
#include <Jolt/Physics/Vehicle/WheeledVehicleController.h>
#include <memory>

namespace eng {

enum class VehicleArchetype {
    Supercar,
    Concept,
    Coupe,
    Police,
    Truck
};

struct VehicleBuildParams {
    VehicleArchetype archetype      = VehicleArchetype::Supercar;
    Vec3             boundsSize     = {2.1f, 1.0f, 4.5f};
    Vec3             spawnPos       = {0.0f, 0.6f, 0.0f};
    float            spawnYaw       = 0.0f;
    bool             hasWheels      = false;
    Vec3             wheelPivots[4]{};
    float            wheelRadii[4]{0.35f, 0.35f, 0.35f, 0.35f};
    float            wheelWidths[4]{0.26f, 0.26f, 0.26f, 0.26f};
};

class VehiclePhysics {
public:
    bool Init(PhysicsWorld& world, const VehicleBuildParams& params);
    void Shutdown(PhysicsWorld& world);

    void UpdateControls(
        PhysicsWorld& world,
        float accelInput,
        float reverseBrakeInput,
        float steerRightInput,
        bool handbrake,
        bool nitro,
        float dt);

    void RecoverUpright(PhysicsWorld& world);
    void Teleport(PhysicsWorld& world, const Vec3& pos, float yaw);

    Mat4        ChassisWorldMat(PhysicsWorld& world) const;
    Mat4        WheelWorldMat(int idx) const;
    Vec3        Position(PhysicsWorld& world) const;
    Vec3        Forward(PhysicsWorld& world) const;
    float       Yaw(PhysicsWorld& world) const;
    JPH::BodyID BodyID() const { return m_bodyId; }

    float       SpeedKmh(PhysicsWorld& world) const;
    float       SignedForwardSpeedMs(PhysicsWorld& world) const;
    float       RPM() const;
    float       MinRPM() const { return m_minRpm; }
    float       MaxRPM() const { return m_maxRpm; }
    int         Gear() const;
    float       LateralSlip() const;
    int         GroundedWheels() const;
    float       NitroAmount() const { return m_nitroAmount; }
    bool        IsNitroActive() const { return m_nitroActive; }
    bool        IsBraking() const { return m_braking; }
    bool        GearShiftedThisFrame() const { return m_gearShifted; }

private:
    JPH::BodyID                     m_bodyId;
    JPH::Ref<JPH::VehicleConstraint> m_constraint;
    bool                             m_handbrake   = false;
    bool                             m_braking     = false;
    bool                             m_nitroActive = false;
    float                            m_nitroAmount = 1.0f;
    float                            m_minRpm      = 1000.0f;
    float                            m_maxRpm      = 8000.0f;
    int                              m_prevGear    = 0;
    bool                             m_gearShifted = false;
};

} // namespace eng
