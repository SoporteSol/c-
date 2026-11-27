#include "engine/physics/VehiclePhysics.h"

#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/OffsetCenterOfMassShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Vehicle/VehicleCollisionTester.h>

#include <algorithm>
#include <cmath>

namespace eng {

bool VehiclePhysics::Init(PhysicsWorld& world, const VehicleBuildParams& params) {
    float massKg = 1480.0f;
    float maxTorque = 900.0f;
    float minRpm = 1000.0f;
    float maxRpm = 8200.0f;
    float shiftUp = 6900.0f;
    float shiftDown = 2600.0f;
    bool awd = true;
    float maxPitchRoll = 42.0f;

    switch (params.archetype) {
        case VehicleArchetype::Supercar:
            massKg = 1480.0f; maxTorque = 980.0f; maxRpm = 8400.0f; shiftUp = 7200.0f; awd = true; break;
        case VehicleArchetype::Concept:
            massKg = 1390.0f; maxTorque = 920.0f; maxRpm = 8000.0f; shiftUp = 6900.0f; awd = true; break;
        case VehicleArchetype::Coupe:
            massKg = 1340.0f; maxTorque = 690.0f; maxRpm = 7400.0f; shiftUp = 6200.0f; awd = false; break;
        case VehicleArchetype::Police:
            massKg = 1650.0f; maxTorque = 840.0f; maxRpm = 7600.0f; shiftUp = 6500.0f; awd = true; break;
        case VehicleArchetype::Truck:
            massKg = 3200.0f; maxTorque = 1350.0f; maxRpm = 5200.0f; shiftUp = 4300.0f; shiftDown = 1700.0f; awd = false; maxPitchRoll = 36.0f; break;
    }
    m_minRpm = minRpm;
    m_maxRpm = maxRpm;

    float hx = std::max(0.75f, params.boundsSize.x * 0.45f);
    float hy = std::max(0.24f, params.boundsSize.y * 0.32f);
    float hz = std::max(1.50f, params.boundsSize.z * 0.46f);
    float boxCenterY = std::max(hy + 0.16f, params.boundsSize.y * 0.48f);

    // Align Jolt body origin with model bottom-center (Y=0 at rest), while dropping COM low for crisp cornering
    JPH::Ref<JPH::ShapeSettings> boxShape = new JPH::BoxShapeSettings({hx, hy, hz});
    JPH::Ref<JPH::ShapeSettings> liftBox = new JPH::RotatedTranslatedShapeSettings(
        JPH::Vec3(0.0f, boxCenterY, 0.0f),
        JPH::Quat::sIdentity(),
        boxShape
    );
    JPH::Ref<JPH::ShapeSettings> comBox = new JPH::OffsetCenterOfMassShapeSettings(
        JPH::Vec3(0.0f, -std::max(0.22f, boxCenterY * 0.55f), 0.0f),
        liftBox
    );
    JPH::ShapeSettings::ShapeResult shapeRes = comBox->Create();
    if (!shapeRes.IsValid()) return false;

    JPH::Quat initRot = JPH::Quat::sRotation(JPH::Vec3::sAxisY(), params.spawnYaw);
    JPH::BodyCreationSettings bcs(
        shapeRes.Get(), ToJolt(params.spawnPos), initRot,
        JPH::EMotionType::Dynamic, Layers::VEHICLE
    );
    bcs.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
    bcs.mMassPropertiesOverride.mMass = massKg;
    bcs.mLinearDamping = 0.04f;
    bcs.mAngularDamping = 0.08f;

    JPH::Body* body = world.System().GetBodyInterface().CreateBody(bcs);
    if (!body) return false;
    m_bodyId = body->GetID();
    world.System().GetBodyInterface().AddBody(m_bodyId, JPH::EActivation::Activate);

    JPH::VehicleConstraintSettings vSettings;
    vSettings.mUp = JPH::Vec3(0.0f, 1.0f, 0.0f);
    vSettings.mForward = JPH::Vec3(0.0f, 0.0f, 1.0f);
    vSettings.mMaxPitchRollAngle = JPH::DegreesToRadians(maxPitchRoll);

    const Vec3 fallbackPos[4] = {
        {-hx * 0.88f, 0.36f,  hz * 0.66f},
        { hx * 0.88f, 0.36f,  hz * 0.66f},
        {-hx * 0.88f, 0.36f, -hz * 0.66f},
        { hx * 0.88f, 0.36f, -hz * 0.66f}
    };

    for (int i = 0; i < 4; ++i) {
        auto* ws = new JPH::WheelSettingsWV();
        Vec3 wp = params.hasWheels ? params.wheelPivots[i] : fallbackPos[i];
        float wr = params.hasWheels ? std::max(0.24f, params.wheelRadii[i]) : 0.36f;
        float ww = params.hasWheels ? std::max(0.20f, params.wheelWidths[i]) : 0.28f;

        ws->mPosition = JPH::Vec3(wp.x, wp.y + 0.13f, wp.z);
        ws->mSuspensionForcePoint = JPH::Vec3(wp.x, wp.y, wp.z);
        ws->mEnableSuspensionForcePoint = true;
        ws->mSuspensionDirection = JPH::Vec3(0.0f, -1.0f, 0.0f);
        ws->mSteeringAxis = JPH::Vec3(0.0f, 1.0f, 0.0f);
        ws->mWheelUp = JPH::Vec3(0.0f, 1.0f, 0.0f);
        ws->mWheelForward = JPH::Vec3(0.0f, 0.0f, 1.0f);
        ws->mSuspensionMinLength = 0.02f;
        ws->mSuspensionMaxLength = 0.205f;
        ws->mSuspensionPreloadLength = 0.0f;
        ws->mSuspensionSpring = {JPH::ESpringMode::FrequencyAndDamping, 2.30f, 0.65f};
        ws->mRadius = wr;
        ws->mWidth = ww;
        ws->mInertia = 1.0f;
        ws->mAngularDamping = 0.12f;
        ws->mMaxSteerAngle = (i < 2) ? JPH::DegreesToRadians(34.0f) : 0.0f;
        ws->mMaxBrakeTorque = (i < 2) ? 2600.0f : 2100.0f;
        ws->mMaxHandBrakeTorque = (i >= 2) ? 5400.0f : 0.0f;

        ws->mLongitudinalFriction.Clear();
        ws->mLongitudinalFriction.AddPoint(0.0f, 0.0f);
        ws->mLongitudinalFriction.AddPoint(0.06f, 1.35f);
        ws->mLongitudinalFriction.AddPoint(0.22f, 1.15f);

        ws->mLateralFriction.Clear();
        ws->mLateralFriction.AddPoint(0.0f, 0.0f);
        ws->mLateralFriction.AddPoint(3.5f, 1.35f);
        ws->mLateralFriction.AddPoint(18.0f, 1.08f);

        vSettings.mWheels.push_back(ws);
    }

    // Anti-roll bars reduce body roll when throwing cars into corners at 200+ km/h
    JPH::VehicleAntiRollBar frontArb;
    frontArb.mLeftWheel = 0; frontArb.mRightWheel = 1; frontArb.mStiffness = 1400.0f;
    JPH::VehicleAntiRollBar rearArb;
    rearArb.mLeftWheel = 2; rearArb.mRightWheel = 3; rearArb.mStiffness = 1600.0f;
    vSettings.mAntiRollBars.push_back(frontArb);
    vSettings.mAntiRollBars.push_back(rearArb);

    auto* ctrl = new JPH::WheeledVehicleControllerSettings();
    ctrl->mEngine.mMaxTorque = maxTorque;
    ctrl->mEngine.mMinRPM = minRpm;
    ctrl->mEngine.mMaxRPM = maxRpm;
    ctrl->mEngine.mInertia = 0.45f;
    ctrl->mEngine.mAngularDamping = 0.18f;

    ctrl->mTransmission.mMode = JPH::ETransmissionMode::Auto;
    ctrl->mTransmission.mGearRatios = {3.25f, 2.25f, 1.62f, 1.24f, 0.96f, 0.77f};
    ctrl->mTransmission.mReverseGearRatios = {-2.85f};
    ctrl->mTransmission.mShiftUpRPM = shiftUp;
    ctrl->mTransmission.mShiftDownRPM = shiftDown;
    ctrl->mTransmission.mSwitchTime = 0.14f;
    ctrl->mTransmission.mClutchReleaseTime = 0.10f;
    ctrl->mTransmission.mSwitchLatency = 0.16f;
    ctrl->mTransmission.mClutchStrength = 14.0f;

    if (awd) {
        JPH::VehicleDifferentialSettings frontDiff;
        frontDiff.mLeftWheel = 0; frontDiff.mRightWheel = 1;
        frontDiff.mDifferentialRatio = 3.62f;
        frontDiff.mEngineTorqueRatio = 0.42f;
        JPH::VehicleDifferentialSettings rearDiff;
        rearDiff.mLeftWheel = 2; rearDiff.mRightWheel = 3;
        rearDiff.mDifferentialRatio = 3.62f;
        rearDiff.mEngineTorqueRatio = 0.58f;
        ctrl->mDifferentials.push_back(frontDiff);
        ctrl->mDifferentials.push_back(rearDiff);
    } else {
        JPH::VehicleDifferentialSettings rearDiff;
        rearDiff.mLeftWheel = 2; rearDiff.mRightWheel = 3;
        rearDiff.mDifferentialRatio = 3.70f;
        rearDiff.mEngineTorqueRatio = 1.0f;
        ctrl->mDifferentials.push_back(rearDiff);
    }

    vSettings.mController = ctrl;

    m_constraint = new JPH::VehicleConstraint(*body, vSettings);
    float testRad = params.hasWheels ? std::max(0.22f, params.wheelWidths[0] * 0.5f) : 0.16f;
    JPH::Ref<JPH::VehicleCollisionTester> tester = new JPH::VehicleCollisionTesterCastSphere(Layers::VEHICLE, testRad);
    m_constraint->SetVehicleCollisionTester(tester);

    // Lower rear lateral grip while handbrake is pulled for crisp drifting
    m_constraint->SetCombineFriction([this](JPH::uint wheelIdx, float& longFric, float& latFric, const JPH::Body& b2, const JPH::SubShapeID&) {
        float bf = b2.GetFriction();
        longFric = sqrtf(std::max(0.0f, longFric * bf));
        latFric  = sqrtf(std::max(0.0f, latFric * bf));
        if (m_handbrake && wheelIdx >= 2) {
            latFric *= 0.46f;
        }
    });

    world.System().AddConstraint(m_constraint);
    world.System().AddStepListener(m_constraint);
    m_prevGear = 0;
    return true;
}

void VehiclePhysics::Shutdown(PhysicsWorld& world) {
    if (m_constraint) {
        world.System().RemoveStepListener(m_constraint);
        world.System().RemoveConstraint(m_constraint);
        m_constraint = nullptr;
    }
    if (!m_bodyId.IsInvalid()) {
        world.DestroyBody(m_bodyId);
        m_bodyId = JPH::BodyID();
    }
}

void VehiclePhysics::UpdateControls(
    PhysicsWorld& world,
    float accelInput,
    float reverseBrakeInput,
    float steerRightInput,
    bool handbrake,
    bool nitro,
    float dt)
{
    if (!m_constraint || m_bodyId.IsInvalid()) return;
    auto* ctrl = static_cast<JPH::WheeledVehicleController*>(m_constraint->GetController());

    float fwdSpeed = SignedForwardSpeedMs(world);
    float forwardCmd = 0.0f;
    float brakeCmd = 0.0f;
    m_braking = false;

    if (accelInput > 0.05f) {
        if (fwdSpeed < -2.0f) {
            brakeCmd = accelInput;
            m_braking = true;
        } else {
            forwardCmd = accelInput;
        }
    } else if (reverseBrakeInput > 0.05f) {
        if (fwdSpeed > 2.2f) {
            brakeCmd = reverseBrakeInput;
            m_braking = true;
        } else {
            forwardCmd = -reverseBrakeInput * 0.85f;
        }
    }

    // Speed-sensitive steering curve so 200+ km/h highway runs feel rock-solid
    float speedFactor = Clamp(fabsf(fwdSpeed) / 52.0f, 0.0f, 1.0f);
    float steerScale = Lerp(1.0f, 0.44f, speedFactor);
    float scaledSteerRight = Clamp(steerRightInput * steerScale, -1.0f, 1.0f);

    m_handbrake = handbrake;
    if (handbrake) m_braking = true;

    bool hasInput = (fabsf(forwardCmd) > 0.01f || brakeCmd > 0.01f || fabsf(scaledSteerRight) > 0.01f || handbrake);
    if (hasInput || nitro) {
        world.System().GetBodyInterface().ActivateBody(m_bodyId);
    }

    // Negate right input so +1 steers toward +X in DX11 LH
    ctrl->SetDriverInput(forwardCmd, -scaledSteerRight, brakeCmd, handbrake ? 1.0f : 0.0f);

    // Nitro boost with real forward impulse when grounded
    m_nitroActive = false;
    if (nitro && m_nitroAmount > 0.04f && (accelInput > 0.1f || fwdSpeed > 3.0f)) {
        m_nitroActive = true;
        m_nitroAmount = std::max(0.0f, m_nitroAmount - dt * 0.24f);
        if (GroundedWheels() >= 2 && fabsf(fwdSpeed) < 76.0f) {
            Vec3 fwd = Forward(world);
            auto& bi = world.System().GetBodyInterface();
            float mass = 1.0f / std::max(1e-5f, bi.GetShape(m_bodyId)->GetMassProperties().mMass);
            (void)mass;
            bi.AddForce(m_bodyId, ToJolt(fwd * 15500.0f));
        }
    } else {
        m_nitroAmount = std::min(1.0f, m_nitroAmount + dt * 0.085f);
    }

    int curGear = Gear();
    m_gearShifted = (curGear != m_prevGear && curGear > 0 && m_prevGear > 0);
    m_prevGear = curGear;
}

void VehiclePhysics::RecoverUpright(PhysicsWorld& world) {
    if (m_bodyId.IsInvalid()) return;
    Vec3 pos = Position(world);
    float yaw = Yaw(world);
    Teleport(world, {pos.x, pos.y + 1.2f, pos.z}, yaw);
}

void VehiclePhysics::Teleport(PhysicsWorld& world, const Vec3& pos, float yaw) {
    if (m_bodyId.IsInvalid()) return;
    world.SetBodyTransform(m_bodyId, pos, yaw, {0.0f, 0.0f, 0.0f});
}

Mat4 VehiclePhysics::ChassisWorldMat(PhysicsWorld& world) const {
    return world.GetBodyTransform(m_bodyId);
}

Mat4 VehiclePhysics::WheelWorldMat(int idx) const {
    if (!m_constraint || idx < 0 || idx >= 4) return Mat4::Identity();
    // Wheel meshes in DX11 LH sit with +X right and +Y up; pass (-1,0,0) as RH-matched right axis so identity aligns cleanly
    JPH::RMat44 wm = m_constraint->GetWheelWorldTransform(
        static_cast<JPH::uint>(idx),
        JPH::Vec3(-1.0f, 0.0f, 0.0f),
        JPH::Vec3(0.0f, 1.0f, 0.0f)
    );
    return JoltToMat4(wm);
}

Vec3 VehiclePhysics::Position(PhysicsWorld& world) const {
    return world.GetBodyPosition(m_bodyId);
}

Vec3 VehiclePhysics::Forward(PhysicsWorld& world) const {
    if (m_bodyId.IsInvalid()) return {0.0f, 0.0f, 1.0f};
    JPH::RMat44 rm = world.System().GetBodyInterface().GetWorldTransform(m_bodyId);
    return Normalize(FromJolt(rm.GetAxisZ()));
}

float VehiclePhysics::Yaw(PhysicsWorld& world) const {
    Vec3 f = Forward(world);
    return atan2f(f.x, f.z);
}

float VehiclePhysics::SpeedKmh(PhysicsWorld& world) const {
    return Length(world.GetBodyVelocity(m_bodyId)) * 3.6f;
}

float VehiclePhysics::SignedForwardSpeedMs(PhysicsWorld& world) const {
    Vec3 v = world.GetBodyVelocity(m_bodyId);
    Vec3 f = Forward(world);
    return Dot(v, f);
}

float VehiclePhysics::RPM() const {
    if (!m_constraint) return 1000.0f;
    const auto* ctrl = static_cast<const JPH::WheeledVehicleController*>(m_constraint->GetController());
    return ctrl->GetEngine().GetCurrentRPM();
}

int VehiclePhysics::Gear() const {
    if (!m_constraint) return 0;
    const auto* ctrl = static_cast<const JPH::WheeledVehicleController*>(m_constraint->GetController());
    return ctrl->GetTransmission().GetCurrentGear();
}

float VehiclePhysics::LateralSlip() const {
    if (!m_constraint) return 0.0f;
    float maxSlip = 0.0f;
    for (const auto* wbase : m_constraint->GetWheels()) {
        const auto* w = static_cast<const JPH::WheelWV*>(wbase);
        if (w->HasContact()) {
            maxSlip = std::max(maxSlip, fabsf(w->mLateralSlip));
        }
    }
    return maxSlip;
}

int VehiclePhysics::GroundedWheels() const {
    if (!m_constraint) return 0;
    int count = 0;
    for (const auto* w : m_constraint->GetWheels()) {
        if (w->HasContact()) ++count;
    }
    return count;
}

} // namespace eng
