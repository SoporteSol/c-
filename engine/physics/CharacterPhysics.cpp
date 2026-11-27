#include "engine/physics/CharacterPhysics.h"

#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>

#include <algorithm>
#include <cfloat>
#include <cmath>

namespace eng {

bool CharacterPhysics::Init(PhysicsWorld& world, const Vec3& spawnPos) {
    constexpr float kRadius        = 0.34f;
    constexpr float kStandHalfH    = 0.56f; // total height = 0.56*2 + 0.34*2 = 1.80m
    constexpr float kCrouchHalfH   = 0.26f; // total height = 0.26*2 + 0.34*2 = 1.20m

    auto buildShiftedCapsule = [](float halfH, float rad) -> JPH::RefConst<JPH::Shape> {
        JPH::Ref<JPH::ShapeSettings> cap = new JPH::CapsuleShapeSettings(halfH, rad);
        JPH::Ref<JPH::ShapeSettings> shifted = new JPH::RotatedTranslatedShapeSettings(
            JPH::Vec3(0.0f, halfH + rad, 0.0f),
            JPH::Quat::sIdentity(),
            cap
        );
        JPH::ShapeSettings::ShapeResult res = shifted->Create();
        return res.IsValid() ? res.Get() : nullptr;
    };

    m_standingShape  = buildShiftedCapsule(kStandHalfH, kRadius);
    m_crouchingShape = buildShiftedCapsule(kCrouchHalfH, kRadius);
    if (!m_standingShape || !m_crouchingShape) return false;

    JPH::CharacterVirtualSettings settings;
    settings.mUp = JPH::Vec3::sAxisY();
    settings.mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), -kRadius);
    settings.mMaxSlopeAngle = JPH::DegreesToRadians(48.0f);
    settings.mMass = 78.0f;
    settings.mMaxStrength = 220.0f;
    settings.mEnhancedInternalEdgeRemoval = true;
    settings.mShape = m_standingShape;
    settings.mInnerBodyShape = m_standingShape;
    settings.mInnerBodyLayer = Layers::CHARACTER;

    m_character = std::make_unique<JPH::CharacterVirtual>(
        &settings,
        ToJolt(spawnPos),
        JPH::Quat::sIdentity(),
        0,
        &world.System()
    );

    m_horizVel = m_horizAccel = {0.0f, 0.0f, 0.0f};
    m_verticalVel = m_coyoteTimer = m_jumpBufferTimer = 0.0f;
    m_stamina = 1.0f;
    m_crouchAlpha = m_landingDropY = m_landingVel = m_landingImpactToConsume = m_stumbleTimer = 0.0f;
    m_isCrouching = false;
    m_prevGrounded = true;
    m_prevVertVel = 0.0f;
    return true;
}

void CharacterPhysics::Shutdown(PhysicsWorld&) {
    m_character.reset();
    m_standingShape = nullptr;
    m_crouchingShape = nullptr;
}

void CharacterPhysics::ApplyKnockback(const Vec3& velImpulse, float stumbleDuration) {
    m_horizVel.x += velImpulse.x;
    m_horizVel.z += velImpulse.z;
    m_verticalVel = std::max(m_verticalVel, velImpulse.y);
    m_stumbleTimer = std::max(m_stumbleTimer, stumbleDuration);
    m_coyoteTimer = 0.0f;
}

float CharacterPhysics::ConsumeLandingImpact() {
    float v = m_landingImpactToConsume;
    m_landingImpactToConsume = 0.0f;
    return v;
}

void CharacterPhysics::Update(PhysicsWorld& world, const CharacterMoveInput& input, float dt) {
    if (!m_character || dt <= 0.0f) return;

    JPH::DefaultBroadPhaseLayerFilter bpFilter(world.ObjVsBpFilter(), Layers::CHARACTER);
    JPH::DefaultObjectLayerFilter objFilter(world.ObjPairFilter(), Layers::CHARACTER);
    JPH::BodyFilter bodyFilter;
    JPH::ShapeFilter shapeFilter;

    // 1. Dynamic crouch / stand capsule switch with headroom verification
    if (input.wantCrouch && !m_isCrouching) {
        m_character->SetShape(m_crouchingShape, FLT_MAX, bpFilter, objFilter, bodyFilter, shapeFilter, world.TempAlloc());
        m_character->SetInnerBodyShape(m_crouchingShape);
        m_isCrouching = true;
    } else if (!input.wantCrouch && m_isCrouching) {
        if (m_character->SetShape(m_standingShape, 0.02f, bpFilter, objFilter, bodyFilter, shapeFilter, world.TempAlloc())) {
            m_character->SetInnerBodyShape(m_standingShape);
            m_isCrouching = false;
        }
    }
    m_crouchAlpha = Lerp(m_crouchAlpha, m_isCrouching ? 1.0f : 0.0f, std::min(1.0f, dt * 11.0f));

    // 2. Ground state, jump buffer, coyote time & landing spring impact
    m_character->UpdateGroundVelocity();
    auto gState = m_character->GetGroundState();
    bool onGround = (gState == JPH::CharacterBase::EGroundState::OnGround);
    bool onSteep  = (gState == JPH::CharacterBase::EGroundState::OnSteepGround);

    if (input.jumpPressed) {
        m_jumpBufferTimer = 0.14f;
    } else {
        m_jumpBufferTimer = std::max(0.0f, m_jumpBufferTimer - dt);
    }

    if (onGround) {
        if (!m_prevGrounded && m_prevVertVel < -2.1f) {
            float impact = -m_prevVertVel;
            m_landingVel -= impact * 0.055f;
            m_landingImpactToConsume = std::max(m_landingImpactToConsume, impact);
            if (impact > 8.5f) {
                m_horizVel *= 0.62f;
                m_stumbleTimer = std::max(m_stumbleTimer, 0.25f);
            }
        }
        m_coyoteTimer = 0.14f;
        if (m_verticalVel < 0.0f) m_verticalVel = 0.0f;
    } else {
        m_coyoteTimer = std::max(0.0f, m_coyoteTimer - dt);
        m_verticalVel -= 19.5f * dt;
        m_verticalVel = std::max(m_verticalVel, -42.0f);
    }

    if (m_jumpBufferTimer > 0.0f && m_coyoteTimer > 0.0f && !m_isCrouching) {
        m_verticalVel = 7.45f;
        m_coyoteTimer = 0.0f;
        m_jumpBufferTimer = 0.0f;
        onGround = false;
        m_landingVel += 0.35f; // push-off lift
    }

    // Damped spring for knee absorption on landing
    float springAccel = -95.0f * m_landingDropY - 13.5f * m_landingVel;
    m_landingVel += springAccel * dt;
    m_landingDropY = Clamp(m_landingDropY + m_landingVel * dt, -0.26f, 0.05f);

    // 3. Stamina & target human speed with slope compensation
    bool wantsMove = (input.wishMagnitude > 0.05f);
    bool sprinting = wantsMove && input.wantSprint && !m_isCrouching && !input.wantWalkSlow && (m_stamina > 0.05f);
    if (sprinting) {
        m_stamina = std::max(0.0f, m_stamina - dt * 0.13f);
    } else {
        float recRate = wantsMove ? 0.11f : 0.24f;
        m_stamina = std::min(1.0f, m_stamina + dt * recRate);
    }

    float maxSpd = 4.35f; // realistic jog
    if (m_isCrouching)           maxSpd = 2.15f;
    else if (input.wantWalkSlow) maxSpd = 1.85f;
    else if (sprinting)          maxSpd = Lerp(4.75f, 7.95f, Clamp(m_stamina * 3.0f, 0.0f, 1.0f));

    Vec3 gNorm = FromJolt(m_character->GetGroundNormal());
    if (onGround && wantsMove) {
        // Dot(wishDir, horizNormal) < 0 means walking uphill
        float uphillDot = Dot({input.wishDir.x, 0.0f, input.wishDir.z}, {gNorm.x, 0.0f, gNorm.z});
        maxSpd *= (1.0f + Clamp(uphillDot, -0.35f, 0.20f) * 0.65f);
    }

    Vec3 prevH = m_horizVel;
    m_stumbleTimer = std::max(0.0f, m_stumbleTimer - dt);
    float controlMul = (m_stumbleTimer > 0.0f) ? 0.28f : 1.0f;

    if (onGround) {
        Vec3 targetVel = wantsMove ? (input.wishDir * (maxSpd * Clamp(input.wishMagnitude, 0.0f, 1.0f))) : Vec3{0.0f, 0.0f, 0.0f};
        Vec3 diff = targetVel - m_horizVel;
        float diffLen = Length(diff);
        float align = (wantsMove && LengthSq(m_horizVel) > 0.2f)
            ? Dot(Normalize(m_horizVel), input.wishDir)
            : 1.0f;
        float accelRate = wantsMove ? ((align < -0.2f) ? 22.0f : (sprinting ? 9.5f : 13.5f)) : 16.5f;
        accelRate *= controlMul;
        float step = accelRate * dt;
        if (diffLen <= step) {
            m_horizVel = targetVel;
        } else {
            m_horizVel += diff * (step / diffLen);
        }
    } else {
        // Ballistic momentum in air: weak steering + realistic drag
        if (wantsMove) {
            Vec3 airWish = input.wishDir * maxSpd;
            Vec3 diff = airWish - m_horizVel;
            float diffLen = Length(diff);
            float step = 3.2f * controlMul * dt;
            if (diffLen > 1e-4f) {
                m_horizVel += diff * std::min(1.0f, step / diffLen);
            }
        }
        if (onSteep) {
            Vec3 slideDir = Normalize({gNorm.x, 0.0f, gNorm.z});
            m_horizVel += slideDir * (14.5f * dt);
        }
        m_horizVel *= std::max(0.0f, 1.0f - 0.15f * dt);
    }

    Vec3 instAccel = (m_horizVel - prevH) / std::max(dt, 1e-4f);
    m_horizAccel = Lerp(m_horizAccel, instAccel, std::min(1.0f, dt * 10.0f));

    JPH::Vec3 groundVel = onGround ? m_character->GetGroundVelocity() : JPH::Vec3::sZero();
    JPH::Vec3 newVel(
        groundVel.GetX() + m_horizVel.x,
        m_verticalVel,
        groundVel.GetZ() + m_horizVel.z
    );
    if (!onGround) {
        newVel = m_character->CancelVelocityTowardsSteepSlopes(newVel);
    }
    m_character->SetLinearVelocity(newVel);

    JPH::CharacterVirtual::ExtendedUpdateSettings updSettings;
    updSettings.mStickToFloorStepDown = (m_verticalVel > 0.1f) ? JPH::Vec3::sZero() : JPH::Vec3(0.0f, -0.45f, 0.0f);
    updSettings.mWalkStairsStepUp = JPH::Vec3(0.0f, 0.42f, 0.0f);

    m_prevGrounded = onGround;
    m_prevVertVel  = m_verticalVel;

    m_character->ExtendedUpdate(
        dt,
        world.System().GetGravity(),
        updSettings,
        bpFilter,
        objFilter,
        bodyFilter,
        shapeFilter,
        world.TempAlloc()
    );

    // Sync clamped horizontal speed after wall collisions so character stops cleanly against walls
    JPH::Vec3 postVel = m_character->GetLinearVelocity() - groundVel;
    m_horizVel = {postVel.GetX(), 0.0f, postVel.GetZ()};
    m_verticalVel = postVel.GetY();
}

void CharacterPhysics::Teleport(PhysicsWorld& world, const Vec3& pos) {
    if (!m_character) return;
    m_character->SetPosition(ToJolt(pos));
    m_character->SetLinearVelocity(JPH::Vec3::sZero());
    m_horizVel = m_horizAccel = {0.0f, 0.0f, 0.0f};
    m_verticalVel = m_stumbleTimer = 0.0f;

    JPH::DefaultBroadPhaseLayerFilter bpFilter(world.ObjVsBpFilter(), Layers::CHARACTER);
    JPH::DefaultObjectLayerFilter objFilter(world.ObjPairFilter(), Layers::CHARACTER);
    m_character->RefreshContacts(bpFilter, objFilter, JPH::BodyFilter(), JPH::ShapeFilter(), world.TempAlloc());
}

Vec3 CharacterPhysics::Position() const {
    return m_character ? FromJolt(m_character->GetPosition()) : Vec3{0.0f, 0.0f, 0.0f};
}

Vec3 CharacterPhysics::Velocity() const {
    return m_character ? FromJolt(m_character->GetLinearVelocity()) : Vec3{0.0f, 0.0f, 0.0f};
}

float CharacterPhysics::HorizontalSpeed() const {
    return sqrtf(m_horizVel.x * m_horizVel.x + m_horizVel.z * m_horizVel.z);
}

bool CharacterPhysics::IsGrounded() const {
    return m_character && m_character->GetGroundState() == JPH::CharacterBase::EGroundState::OnGround;
}

Vec3 CharacterPhysics::GroundNormal() const {
    return m_character ? FromJolt(m_character->GetGroundNormal()) : Vec3{0.0f, 1.0f, 0.0f};
}

JPH::BodyID CharacterPhysics::InnerBodyID() const {
    return m_character ? m_character->GetInnerBodyID() : JPH::BodyID();
}

} // namespace eng
