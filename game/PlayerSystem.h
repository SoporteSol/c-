#pragma once

#include "engine/audio/AudioEngine.h"
#include "engine/core/GraphicsConfig.h"
#include "engine/core/Input.h"
#include "engine/core/Math.h"
#include "engine/physics/CharacterPhysics.h"
#include "engine/renderer/Renderer.h"
#include "game/TrafficSystem.h"
#include "game/WorldCity.h"

namespace game {

enum class CameraMode {
    ChaseFar  = 0,
    ChaseClose = 1,
    HoodCam   = 2,
    FreeOrbit = 3
};

class PlayerSystem {
public:
    bool Init(eng::PhysicsWorld& physics, const eng::Vec3& charSpawnPos);
    void Shutdown(eng::PhysicsWorld& physics);

    void Update(
        eng::PhysicsWorld& physics,
        TrafficSystem& traffic,
        const AssetLibrary& assets,
        eng::AudioEngine& audio,
        const eng::Input& input,
        const eng::GraphicsConfig& cfg,
        bool menuOpen,
        float dt);

    void CheckVehiclePlayerCollision(
        eng::PhysicsWorld& physics,
        const TrafficSystem& traffic,
        eng::AudioEngine& audio,
        float dt);

    void SubmitPlayerToRenderer(eng::Renderer& renderer, const AssetLibrary& assets) const;
    void FastTravel(eng::PhysicsWorld& physics, TrafficSystem& traffic, const eng::Vec3& pos, float yaw);
    void SpawnOrSwapHeroVehicle(eng::PhysicsWorld& physics, TrafficSystem& traffic, const AssetLibrary& assets, int choiceIdx);
    void AddCollisionShake(float strength);

    bool                         InVehicle() const { return m_inVehicle; }
    int                          ActiveVehicleIdx() const { return m_activeVehicleIdx; }
    const eng::CharacterPhysics& Character() const { return m_charPhys; }
    eng::Vec3                    Position(eng::PhysicsWorld& physics, const TrafficSystem& traffic) const;
    float                        Yaw(eng::PhysicsWorld& physics, const TrafficSystem& traffic) const;
    const eng::CameraFrame&      CurrentCamera() const { return m_camera; }
    CameraMode                   GetCameraMode() const { return m_camMode; }
    const char*                  CameraModeName() const;

    int                          WantedStars() const { return m_wantedStars; }
    void                         AddWantedHeat(float heat);
    void                         ClearWanted() { m_wantedStars = 0; m_wantedTimer = 0.0f; m_wantedHeatAccum = 0.0f; }
    float                        CurrentThrottle() const { return m_lastThrottle; }
    bool                         NearEnterableVehicle() const { return m_nearbyVehicle >= 0 && !m_inVehicle; }

private:
    void UpdateCamera(
        eng::PhysicsWorld& physics,
        TrafficSystem& traffic,
        const eng::Input& input,
        const eng::GraphicsConfig& cfg,
        bool menuOpen,
        float dt);

    bool                  m_inVehicle        = true;
    int                   m_activeVehicleIdx = 0;
    int                   m_nearbyVehicle    = -1;

    eng::CharacterPhysics m_charPhys;
    float                 m_charYaw          = 0.0f;
    float                 m_charYawRate      = 0.0f;
    float                 m_walkBlend        = 0.0f;
    float                 m_runBlend         = 0.0f;
    float                 m_idleTime         = 0.0f;
    float                 m_walkTime         = 0.0f;
    float                 m_runTime          = 0.0f;
    float                 m_breathPhase      = 0.0f;
    float                 m_leanPitch        = 0.0f;
    float                 m_bankRoll         = 0.0f;
    float                 m_headYaw          = 0.0f;
    float                 m_headPitch        = 0.0f;
    float                 m_airborneAlpha    = 0.0f;
    float                 m_prevStepSin      = 0.0f;
    float                 m_hitCooldown      = 0.0f;
    float                 m_lastThrottle     = 0.0f;

    CameraMode            m_camMode          = CameraMode::ChaseFar;
    float                 m_camYaw           = 0.0f;
    float                 m_camPitch         = 0.22f;
    float                 m_camZoom          = 1.0f;
    float                 m_manualOrbitCooldown = 0.0f;
    float                 m_shakeAmp         = 0.0f;
    float                 m_currentFov       = 66.0f;
    eng::CameraFrame      m_camera;

    int                   m_wantedStars      = 0;
    float                 m_wantedTimer      = 0.0f;
    float                 m_wantedHeatAccum  = 0.0f;
};

const char* ModeDisplayName(CameraMode m);

} // namespace game
