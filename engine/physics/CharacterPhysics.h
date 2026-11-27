#pragma once

#include "engine/core/Math.h"
#include "engine/physics/PhysicsWorld.h"

#include <Jolt/Jolt.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <memory>

namespace eng {

struct CharacterMoveInput {
    Vec3  wishDir       = {0.0f, 0.0f, 0.0f};
    float wishMagnitude = 0.0f;
    bool  wantSprint    = false;
    bool  wantWalkSlow  = false;
    bool  wantCrouch    = false;
    bool  jumpPressed   = false;
};

class CharacterPhysics {
public:
    bool Init(PhysicsWorld& world, const Vec3& spawnPos);
    void Shutdown(PhysicsWorld& world);

    void Update(PhysicsWorld& world, const CharacterMoveInput& input, float dt);
    void ApplyKnockback(const Vec3& velImpulse, float stumbleDuration = 0.55f);
    void Teleport(PhysicsWorld& world, const Vec3& pos);

    Vec3  Position() const;
    Vec3  Velocity() const;
    Vec3  HorizontalVelocity() const { return m_horizVel; }
    Vec3  HorizontalAcceleration() const { return m_horizAccel; }
    float HorizontalSpeed() const;
    float VerticalVelocity() const { return m_verticalVel; }
    bool  IsGrounded() const;
    Vec3  GroundNormal() const;
    bool  IsCrouching() const { return m_isCrouching; }
    float CrouchAlpha() const { return m_crouchAlpha; }
    float Stamina() const { return m_stamina; }
    float LandingDropY() const { return m_landingDropY; }
    float ConsumeLandingImpact();
    bool  IsStumbling() const { return m_stumbleTimer > 0.01f; }
    JPH::BodyID InnerBodyID() const;

private:
    std::unique_ptr<JPH::CharacterVirtual> m_character;
    JPH::RefConst<JPH::Shape>              m_standingShape;
    JPH::RefConst<JPH::Shape>              m_crouchingShape;

    Vec3  m_horizVel            = {0.0f, 0.0f, 0.0f};
    Vec3  m_horizAccel          = {0.0f, 0.0f, 0.0f};
    float m_verticalVel         = 0.0f;
    float m_coyoteTimer         = 0.0f;
    float m_jumpBufferTimer     = 0.0f;
    float m_stamina             = 1.0f;
    float m_crouchAlpha         = 0.0f;
    float m_landingDropY        = 0.0f;
    float m_landingVel          = 0.0f;
    float m_landingImpactToConsume = 0.0f;
    float m_stumbleTimer        = 0.0f;
    float m_prevVertVel         = 0.0f;
    bool  m_isCrouching         = false;
    bool  m_prevGrounded        = true;
};

} // namespace eng
