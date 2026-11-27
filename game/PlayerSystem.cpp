#include "game/PlayerSystem.h"

#include <algorithm>
#include <cmath>

namespace game {

const char* ModeDisplayName(CameraMode m) {
    switch (m) {
        case CameraMode::ChaseFar:   return "Persecucion Lejana";
        case CameraMode::ChaseClose: return "Persecucion Cercana";
        case CameraMode::HoodCam:    return "Capo / Primera Persona";
        case CameraMode::FreeOrbit:  return "Orbita Libre";
    }
    return "Persecucion";
}

const char* PlayerSystem::CameraModeName() const {
    return ModeDisplayName(m_camMode);
}

bool PlayerSystem::Init(eng::PhysicsWorld& physics, const eng::Vec3& charSpawnPos) {
    m_inVehicle = true;
    m_activeVehicleIdx = 0;
    m_camYaw = 0.0f;
    m_camPitch = 0.20f;
    return m_charPhys.Init(physics, charSpawnPos);
}

void PlayerSystem::Shutdown(eng::PhysicsWorld& physics) {
    m_charPhys.Shutdown(physics);
}

void PlayerSystem::AddCollisionShake(float strength) {
    m_shakeAmp = std::max(m_shakeAmp, eng::Clamp(strength, 0.0f, 0.65f));
}

void PlayerSystem::AddWantedHeat(float heat) {
    m_wantedHeatAccum += heat;
    m_wantedTimer = 28.0f;
    int target = static_cast<int>(m_wantedHeatAccum);
    if (target > m_wantedStars) {
        m_wantedStars = std::min(5, target);
    }
}

eng::Vec3 PlayerSystem::Position(eng::PhysicsWorld& physics, const TrafficSystem& traffic) const {
    if (m_inVehicle && m_activeVehicleIdx >= 0 && m_activeVehicleIdx < static_cast<int>(traffic.Vehicles().size())) {
        return traffic.GetVehiclePosition(physics, m_activeVehicleIdx);
    }
    return m_charPhys.Position();
}

float PlayerSystem::Yaw(eng::PhysicsWorld& physics, const TrafficSystem& traffic) const {
    if (m_inVehicle && m_activeVehicleIdx >= 0 && m_activeVehicleIdx < static_cast<int>(traffic.Vehicles().size())) {
        const auto& v = traffic.Vehicles()[m_activeVehicleIdx];
        if (v.useFullPhysics && v.phys) return v.phys->Yaw(physics);
        return v.yaw;
    }
    return m_charYaw;
}

void PlayerSystem::FastTravel(eng::PhysicsWorld& physics, TrafficSystem& traffic, const eng::Vec3& pos, float yaw) {
    if (m_inVehicle && traffic.EnsureFullPhysics(physics, m_activeVehicleIdx)) {
        traffic.Vehicles()[m_activeVehicleIdx].phys->Teleport(physics, {pos.x, pos.y + 0.5f, pos.z}, yaw);
    } else {
        m_charPhys.Teleport(physics, {pos.x, pos.y + 0.5f, pos.z});
        m_charYaw = yaw;
    }
    m_camYaw = yaw;
}

void PlayerSystem::SpawnOrSwapHeroVehicle(
    eng::PhysicsWorld& physics,
    TrafficSystem& traffic,
    const AssetLibrary& assets,
    int choiceIdx)
{
    const eng::GltfAsset* chosen = &assets.aventador;
    eng::VehicleArchetype arch = eng::VehicleArchetype::Supercar;
    eng::Vec3 col{0.88f, 0.10f, 0.14f};
    bool police = false;

    if (choiceIdx == 1 && assets.carConcept.loaded) {
        chosen = &assets.carConcept; arch = eng::VehicleArchetype::Concept; col = {0.10f, 0.48f, 0.96f};
    } else if (choiceIdx == 2 && assets.sportCoupe.loaded) {
        chosen = &assets.sportCoupe; arch = eng::VehicleArchetype::Coupe; col = {0.96f, 0.65f, 0.08f};
    } else if (choiceIdx == 3 && assets.sportCoupe.loaded) {
        chosen = &assets.sportCoupe; arch = eng::VehicleArchetype::Police; col = {0.10f, 0.12f, 0.18f}; police = true;
    } else if (choiceIdx == 4 && assets.milkTruck.loaded) {
        chosen = &assets.milkTruck; arch = eng::VehicleArchetype::Truck; col = {1.0f, 1.0f, 1.0f};
    }

    eng::Vec3 curPos = Position(physics, traffic);
    float curYaw = Yaw(physics, traffic);

    if (m_activeVehicleIdx >= 0 && m_activeVehicleIdx < static_cast<int>(traffic.Vehicles().size())) {
        WorldVehicle& wv = traffic.Vehicles()[m_activeVehicleIdx];
        if (wv.phys) wv.phys->Shutdown(physics);
        wv.asset = chosen;
        wv.archetype = arch;
        wv.paintColor = col;
        wv.isPolice = police;
        wv.useFullPhysics = true;

        eng::VehicleBuildParams bp;
        bp.archetype = arch;
        bp.boundsSize = chosen->boundsSize;
        bp.spawnPos = {curPos.x, std::max(curPos.y + 0.4f, 0.35f), curPos.z};
        bp.spawnYaw = curYaw;
        bp.hasWheels = (chosen->wheelCount == 4);
        for (int i = 0; i < 4; ++i) {
            bp.wheelPivots[i] = chosen->wheels[i].pivot;
            bp.wheelRadii[i]  = chosen->wheels[i].radius;
            bp.wheelWidths[i] = chosen->wheels[i].width;
        }
        wv.phys = std::make_unique<eng::VehiclePhysics>();
        wv.phys->Init(physics, bp);
    }
    m_inVehicle = true;
}

void PlayerSystem::Update(
    eng::PhysicsWorld& physics,
    TrafficSystem& traffic,
    const AssetLibrary& assets,
    eng::AudioEngine& audio,
    const eng::Input& input,
    const eng::GraphicsConfig& cfg,
    bool menuOpen,
    float dt)
{
    m_breathPhase += dt;
    m_hitCooldown = std::max(0.0f, m_hitCooldown - dt);

    if (!menuOpen && input.IsKeyPressed('C')) {
        m_camMode = static_cast<CameraMode>((static_cast<int>(m_camMode) + 1) % 4);
    }

    // Enter / exit nearest vehicle with real bailout momentum preservation
    if (!menuOpen && input.IsKeyPressed('E')) {
        if (m_inVehicle) {
            eng::Vec3 vp = Position(physics, traffic);
            float vy = Yaw(physics, traffic);
            eng::Vec3 bailVel{0.0f, 0.0f, 0.0f};
            if (m_activeVehicleIdx >= 0 && m_activeVehicleIdx < static_cast<int>(traffic.Vehicles().size())) {
                auto& wv = traffic.Vehicles()[m_activeVehicleIdx];
                if (wv.phys) {
                    bailVel = physics.GetBodyVelocity(wv.phys->BodyID());
                    wv.phys->UpdateControls(physics, 0.0f, 0.3f, 0.0f, true, false, dt);
                }
            }
            eng::Vec3 exitPos = vp + eng::RotateY({-2.3f, 0.35f, 0.0f}, vy);
            m_charPhys.Teleport(physics, exitPos);
            float spd = eng::Length({bailVel.x, 0.0f, bailVel.z});
            if (spd > 3.5f) {
                m_charPhys.ApplyKnockback({bailVel.x * 0.45f, 2.2f, bailVel.z * 0.45f}, 0.55f);
            }
            m_charYaw = vy;
            m_inVehicle = false;
        } else {
            int nearIdx = traffic.FindNearestEnterableVehicle(physics, m_charPhys.Position(), 5.8f);
            if (nearIdx >= 0 && traffic.EnsureFullPhysics(physics, nearIdx)) {
                m_activeVehicleIdx = nearIdx;
                m_inVehicle = true;
                m_camYaw = traffic.Vehicles()[nearIdx].phys->Yaw(physics);
            }
        }
    }

    if (m_wantedStars > 0) {
        m_wantedTimer -= dt;
        if (m_wantedTimer <= 0.0f) {
            m_wantedStars = std::max(0, m_wantedStars - 1);
            m_wantedHeatAccum = static_cast<float>(m_wantedStars);
            m_wantedTimer = 22.0f;
        }
    }

    if (m_inVehicle && m_activeVehicleIdx >= 0 && m_activeVehicleIdx < static_cast<int>(traffic.Vehicles().size())) {
        WorldVehicle& car = traffic.Vehicles()[m_activeVehicleIdx];
        float accel = 0.0f, revBrake = 0.0f, steer = 0.0f;
        bool handbrake = false, nitro = false;
        if (!menuOpen) {
            if (input.IsKeyDown('W') || input.IsKeyDown(VK_UP))    accel = 1.0f;
            if (input.IsKeyDown('S') || input.IsKeyDown(VK_DOWN))  revBrake = 1.0f;
            if (input.IsKeyDown('D') || input.IsKeyDown(VK_RIGHT)) steer += 1.0f;
            if (input.IsKeyDown('A') || input.IsKeyDown(VK_LEFT))  steer -= 1.0f;
            handbrake = input.IsKeyDown(VK_SPACE);
            nitro     = input.IsKeyDown(VK_SHIFT);
            if (input.IsKeyPressed('R') && car.phys) {
                car.phys->RecoverUpright(physics);
            }
        }
        m_lastThrottle = accel;
        if (car.phys) {
            car.phys->UpdateControls(physics, accel, revBrake, steer, handbrake, nitro, dt);
            eng::Vec3 p = car.phys->Position(physics);
            if (WorldCity::IsWaterBelow(p)) {
                car.phys->Teleport(physics, {0.0f, 1.2f, 34.0f}, 0.0f);
            }
            if (car.phys->GearShiftedThisFrame()) {
                audio.TriggerGearShift();
            }
        }
    } else {
        m_nearbyVehicle = traffic.FindNearestEnterableVehicle(physics, m_charPhys.Position(), 5.8f);
        float forwardIn = menuOpen ? 0.0f : input.GetAxis('W', 'S');
        float strafeIn  = menuOpen ? 0.0f : input.GetAxis('D', 'A');

        eng::Vec3 camFwdH   = eng::Normalize({sinf(m_camYaw), 0.0f, cosf(m_camYaw)});
        eng::Vec3 camRightH = {cosf(m_camYaw), 0.0f, -sinf(m_camYaw)};
        eng::Vec3 rawDir    = camFwdH * forwardIn + camRightH * strafeIn;
        float rawLen = eng::Length(rawDir);

        eng::CharacterMoveInput moveIn;
        if (rawLen > 0.05f) {
            moveIn.wishDir = rawDir / rawLen;
            moveIn.wishMagnitude = std::min(1.0f, rawLen);
        }
        moveIn.wantSprint   = (!menuOpen && input.IsKeyDown(VK_SHIFT));
        moveIn.wantWalkSlow = (!menuOpen && input.IsKeyDown(VK_MENU));
        moveIn.wantCrouch   = (!menuOpen && input.IsKeyDown(VK_CONTROL));
        moveIn.jumpPressed  = (!menuOpen && input.IsKeyPressed(VK_SPACE));

        m_charPhys.Update(physics, moveIn, dt);

        eng::Vec3 p = m_charPhys.Position();
        if (WorldCity::IsWaterBelow(p)) {
            m_charPhys.Teleport(physics, {0.0f, 1.2f, 34.0f});
        }

        // Body orientation smoothly follows velocity (or wishDir) with realistic angular rate
        float prevYaw = m_charYaw;
        eng::Vec3 hVel = m_charPhys.HorizontalVelocity();
        float horizSpd = m_charPhys.HorizontalSpeed();
        if (!m_charPhys.IsStumbling() && rawLen > 0.08f) {
            eng::Vec3 orientVec = (horizSpd > 0.6f) ? eng::Lerp(moveIn.wishDir, eng::Normalize(hVel), 0.5f) : moveIn.wishDir;
            float targetYaw = atan2f(orientVec.x, orientVec.z);
            float diff = eng::WrapAngle(targetYaw - m_charYaw);
            float turnSpeed = eng::Lerp(11.0f, 7.0f, eng::Clamp(horizSpd / 7.5f, 0.0f, 1.0f));
            m_charYaw = eng::WrapAngle(m_charYaw + eng::Clamp(diff, -turnSpeed * dt, turnSpeed * dt));
        }
        float instYawRate = eng::WrapAngle(m_charYaw - prevYaw) / std::max(dt, 1e-4f);
        m_charYawRate = eng::Lerp(m_charYawRate, instYawRate, std::min(1.0f, dt * 9.0f));

        // Biomechanical upper-body lean, corner banking & head look-tracking
        eng::Vec3 bodyFwd{sinf(m_charYaw), 0.0f, cosf(m_charYaw)};
        float fwdAccel = eng::Dot(m_charPhys.HorizontalAcceleration(), bodyFwd);
        float targetLean = eng::Clamp(horizSpd * 0.025f + fwdAccel * 0.015f, -0.18f, 0.24f);
        float targetBank = eng::Clamp(m_charYawRate * horizSpd * 0.018f, -0.22f, 0.22f);
        float relCamYaw = eng::Clamp(eng::WrapAngle(m_camYaw - m_charYaw), -0.85f, 0.85f);
        float relCamPitch = eng::Clamp(m_camPitch - 0.16f, -0.40f, 0.42f);

        m_leanPitch     = eng::Lerp(m_leanPitch, targetLean, std::min(1.0f, dt * 8.0f));
        m_bankRoll      = eng::Lerp(m_bankRoll, targetBank, std::min(1.0f, dt * 8.0f));
        m_headYaw       = eng::Lerp(m_headYaw, relCamYaw, std::min(1.0f, dt * 9.0f));
        m_headPitch     = eng::Lerp(m_headPitch, relCamPitch, std::min(1.0f, dt * 9.0f));
        m_airborneAlpha = eng::Lerp(m_airborneAlpha, m_charPhys.IsGrounded() ? 0.0f : 1.0f, std::min(1.0f, dt * 10.0f));

        // Ground-speed matched stride cycle (eliminates foot sliding)
        m_idleTime += dt;
        m_walkTime += dt * eng::Clamp(horizSpd / 1.75f, 0.35f, 2.2f);
        m_runTime  += dt * eng::Clamp(horizSpd / 4.80f, 0.55f, 1.8f);

        float tWalk = eng::Smoothstep(0.18f, 1.40f, horizSpd) * (1.0f - eng::Smoothstep(4.20f, 6.00f, horizSpd));
        float tRun  = eng::Smoothstep(4.20f, 6.00f, horizSpd);
        m_walkBlend = eng::Lerp(m_walkBlend, tWalk, std::min(1.0f, dt * 10.0f));
        m_runBlend  = eng::Lerp(m_runBlend,  tRun,  std::min(1.0f, dt * 10.0f));
        m_lastThrottle = 0.0f;

        // Synchronized footsteps + landing thud
        float landImp = m_charPhys.ConsumeLandingImpact();
        if (landImp > 2.4f) {
            audio.TriggerFootstep(eng::Clamp(landImp / 11.0f, 0.45f, 1.0f));
        }
        if (horizSpd > 0.85f && m_charPhys.IsGrounded()) {
            float stepFreq = (horizSpd > 5.0f) ? 8.6f : 5.6f;
            float s = sinf(m_walkTime * stepFreq);
            if (m_prevStepSin <= 0.0f && s > 0.0f) {
                audio.TriggerFootstep(eng::Clamp(horizSpd / 8.0f, 0.30f, 0.78f));
            }
            m_prevStepSin = s;
        } else {
            m_prevStepSin = 0.0f;
        }
    }

    UpdateCamera(physics, traffic, input, cfg, menuOpen, dt);

    eng::AudioFrameState afs;
    afs.masterVolume = cfg.masterVolume;
    afs.inVehicle = m_inVehicle;
    if (m_inVehicle && m_activeVehicleIdx >= 0 && m_activeVehicleIdx < static_cast<int>(traffic.Vehicles().size())) {
        const auto& car = traffic.Vehicles()[m_activeVehicleIdx];
        if (car.phys) {
            float rpm = car.phys->RPM();
            afs.engineRpmNorm = eng::Clamp((rpm - car.phys->MinRPM()) / std::max(1.0f, car.phys->MaxRPM() - car.phys->MinRPM()), 0.0f, 1.0f);
            afs.throttle = m_lastThrottle;
            afs.nitroActive = car.phys->IsNitroActive();
            afs.tireSlip = eng::Clamp((car.phys->LateralSlip() - 0.12f) * 1.4f, 0.0f, 1.0f);
            afs.speedNorm = eng::Clamp(car.phys->SpeedKmh(physics) / 220.0f, 0.0f, 1.0f);
        }
    } else {
        afs.speedNorm = eng::Clamp(m_charPhys.HorizontalSpeed() / 12.0f, 0.0f, 1.0f);
    }
    afs.sirenIntensity = (m_wantedStars > 0) ? eng::Clamp(0.45f + m_wantedStars * 0.12f, 0.0f, 1.0f) : 0.0f;
    audio.Update(afs);

    (void)assets;
}

void PlayerSystem::CheckVehiclePlayerCollision(
    eng::PhysicsWorld& physics,
    const TrafficSystem& traffic,
    eng::AudioEngine& audio,
    float)
{
    if (m_inVehicle || m_hitCooldown > 0.0f) return;

    eng::Vec3 pPos = m_charPhys.Position();
    const auto& vehs = traffic.Vehicles();
    for (const auto& v : vehs) {
        if (v.useFullPhysics) continue; // full-physics cars interact directly with inner body
        eng::Vec3 vPos = v.pos;
        float dx = pPos.x - vPos.x;
        float dz = pPos.z - vPos.z;
        float dy = fabsf(pPos.y - vPos.y);
        if (dy < 1.8f && (dx * dx + dz * dz) < 5.2f) {
            eng::Vec3 carFwd = {sinf(v.yaw), 0.0f, cosf(v.yaw)};
            eng::Vec3 away = eng::Normalize({dx, 0.0f, dz});
            eng::Vec3 imp = carFwd * (v.speed * 0.85f) + away * 4.5f;
            imp.y = 4.8f;
            m_charPhys.ApplyKnockback(imp, 0.85f);
            audio.TriggerImpact(0.65f);
            AddCollisionShake(0.42f);
            m_hitCooldown = 0.75f;
            break;
        }
    }
}

void PlayerSystem::UpdateCamera(
    eng::PhysicsWorld& physics,
    TrafficSystem& traffic,
    const eng::Input& input,
    const eng::GraphicsConfig& cfg,
    bool menuOpen,
    float dt)
{
    if (!menuOpen && (input.IsCursorLocked() || input.IsMouseDown(1))) {
        float dx = input.MouseDeltaX();
        float dy = input.MouseDeltaY();
        if (fabsf(dx) > 0.1f || fabsf(dy) > 0.1f) {
            m_camYaw = eng::WrapAngle(m_camYaw + dx * 0.0028f);
            m_camPitch = eng::Clamp(m_camPitch + dy * 0.0024f, -0.35f, 1.15f);
            m_manualOrbitCooldown = 1.6f;
        }
    }
    if (!menuOpen && fabsf(input.WheelDelta()) > 0.01f) {
        m_camZoom = eng::Clamp(m_camZoom - input.WheelDelta() * 0.10f, 0.55f, 1.85f);
    }
    m_manualOrbitCooldown = std::max(0.0f, m_manualOrbitCooldown - dt);
    m_shakeAmp = std::max(0.0f, m_shakeAmp - dt * 2.1f);

    eng::Vec3 targetPos = Position(physics, traffic);
    float targetYaw = Yaw(physics, traffic);
    float speedKmh = 0.0f;
    bool nitro = false;
    JPH::BodyID ignoreId = m_charPhys.InnerBodyID();

    if (m_inVehicle && m_activeVehicleIdx >= 0 && m_activeVehicleIdx < static_cast<int>(traffic.Vehicles().size())) {
        const auto& car = traffic.Vehicles()[m_activeVehicleIdx];
        if (car.phys) {
            speedKmh = car.phys->SpeedKmh(physics);
            nitro = car.phys->IsNitroActive();
            ignoreId = car.phys->BodyID();
        }
    } else {
        speedKmh = m_charPhys.HorizontalSpeed() * 3.6f;
    }

    if (m_inVehicle && m_camMode != CameraMode::FreeOrbit && m_manualOrbitCooldown <= 0.0f && speedKmh > 6.0f) {
        float diff = eng::WrapAngle(targetYaw - m_camYaw);
        m_camYaw = eng::WrapAngle(m_camYaw + diff * std::min(1.0f, dt * 3.8f));
        m_camPitch = eng::Lerp(m_camPitch, 0.18f, std::min(1.0f, dt * 3.0f));
    }

    float baseDist = m_inVehicle ? 6.8f : 3.45f;
    float baseHeight = m_inVehicle ? 1.55f : (1.52f - m_charPhys.CrouchAlpha() * 0.44f + m_charPhys.LandingDropY() * 0.65f);
    if (m_camMode == CameraMode::ChaseClose) baseDist = m_inVehicle ? 4.8f : 2.35f;
    else if (m_camMode == CameraMode::FreeOrbit) baseDist *= 1.25f;
    baseDist *= m_camZoom;

    eng::Vec3 pivot = {targetPos.x, targetPos.y + baseHeight, targetPos.z};
    eng::Vec3 eye, fwd;

    if (m_camMode == CameraMode::HoodCam) {
        if (m_inVehicle) {
            eng::Vec3 carFwd = eng::RotateY({0.0f, 0.0f, 1.0f}, targetYaw);
            eye = targetPos + eng::Vec3{0.0f, 1.25f, 0.0f} + carFwd * 0.65f;
            fwd = eng::Normalize(carFwd + eng::Vec3{0.0f, -0.04f, 0.0f});
        } else {
            eye = targetPos + eng::Vec3{0.0f, 1.62f - m_charPhys.CrouchAlpha() * 0.45f + m_charPhys.LandingDropY(), 0.0f};
            fwd = eng::Normalize({
                sinf(m_camYaw) * cosf(m_camPitch),
                -sinf(m_camPitch),
                cosf(m_camYaw) * cosf(m_camPitch)
            });
        }
    } else {
        eng::Vec3 camOffsetDir = eng::Normalize({
            -sinf(m_camYaw) * cosf(m_camPitch),
             sinf(m_camPitch) + 0.08f,
            -cosf(m_camYaw) * cosf(m_camPitch)
        });

        float hitDist = baseDist;
        eng::Vec3 hitN;
        if (physics.Raycast(pivot, camOffsetDir, baseDist, ignoreId, hitDist, hitN)) {
            hitDist = std::max(0.85f, hitDist - 0.35f);
        }
        eye = pivot + camOffsetDir * hitDist;
        eye.y = std::max(eye.y, 0.45f);
        fwd = eng::Normalize((pivot + eng::Vec3{0.0f, 0.20f, 0.0f}) - eye);
    }

    if (m_shakeAmp > 0.002f) {
        float t = m_idleTime * 37.0f;
        eye.x += sinf(t * 1.3f) * m_shakeAmp * 0.16f;
        eye.y += cosf(t * 2.1f) * m_shakeAmp * 0.12f;
    }

    float targetFov = cfg.fovDegrees + eng::Clamp(speedKmh / 240.0f, 0.0f, 1.0f) * 11.0f + (nitro ? 6.5f : 0.0f);
    m_currentFov = eng::Lerp(m_currentFov, targetFov, std::min(1.0f, dt * 6.5f));

    m_camera.eye = eye;
    m_camera.fwd = fwd;
    m_camera.fovRad = eng::DegToRad(m_currentFov);
    m_camera.nearZ = 0.28f;
    m_camera.farZ = std::max(cfg.drawDistance + 250.0f, 900.0f);
}

void PlayerSystem::SubmitPlayerToRenderer(eng::Renderer& renderer, const AssetLibrary& assets) const {
    if (m_inVehicle || !assets.soldier.loaded) return;

    eng::Vec3 pos = m_charPhys.Position();
    float visualDrop = m_charPhys.LandingDropY() - m_charPhys.CrouchAlpha() * 0.22f;
    eng::Mat4 world = eng::Mat4::RotationY(m_charYaw) * eng::Mat4::Translation({pos.x, pos.y + visualDrop, pos.z});

    eng::HumanPoseOverlay ov;
    ov.leanPitch       = m_leanPitch;
    ov.bankRoll        = m_bankRoll;
    ov.headYaw         = m_headYaw;
    ov.headPitch       = m_headPitch;
    ov.crouchFactor    = m_charPhys.CrouchAlpha();
    ov.airborneFactor  = m_airborneAlpha;
    ov.verticalVel     = m_charPhys.VerticalVelocity();
    ov.ragdollFactor   = m_charPhys.IsStumbling() ? 0.45f : 0.0f;
    ov.ragdollPhase    = m_idleTime * 4.0f;
    ov.breathPhase     = m_breathPhase;
    ov.procSpeed       = m_charPhys.HorizontalSpeed();
    ov.procStridePhase = m_walkTime * 6.0f;

    eng::Mat4 bones[96];
    assets.soldier.EvaluateHumanSkin(
        assets.soldierIdleClip, m_idleTime,
        assets.soldierWalkClip, m_walkTime,
        assets.soldierRunClip,  m_runTime,
        m_walkBlend, m_runBlend,
        ov, bones
    );
    renderer.SubmitSkinnedGltf(assets.soldier, world, bones, {pos.x, pos.y + 0.9f, pos.z}, 1.5f, true);
}

} // namespace game
