#include "game/TrafficSystem.h"
#include "engine/core/Log.h"

#include <algorithm>
#include <cmath>

namespace game {

namespace {

constexpr float kPedHalfHeight = 0.56f;
constexpr float kPedRadius     = 0.34f;
constexpr float kPedComHeight  = kPedHalfHeight + kPedRadius; // 0.90m COM above feet

const eng::Vec3 kCarColors[] = {
    {0.88f, 0.10f, 0.14f}, // Crimson Red
    {0.08f, 0.42f, 0.92f}, // Electric Blue
    {0.96f, 0.72f, 0.08f}, // Giallo Orion
    {0.92f, 0.94f, 0.97f}, // Pearl White
    {0.10f, 0.75f, 0.56f}, // Emerald
    {0.62f, 0.16f, 0.88f}, // Midnight Violet
    {0.94f, 0.36f, 0.06f}, // Sunset Orange
    {0.14f, 0.16f, 0.20f}, // Carbon Black
};

} // namespace

void TrafficSystem::SpawnAll(eng::PhysicsWorld& physics, const AssetLibrary& assets) {
    Shutdown(physics);

    auto addFullPhysCar = [&](const eng::GltfAsset& asset, eng::VehicleArchetype arch,
                              const eng::Vec3& pos, float yaw, const eng::Vec3& col, bool police = false) {
        if (!asset.loaded) return;
        WorldVehicle wv;
        wv.asset = &asset;
        wv.archetype = arch;
        wv.paintColor = col;
        wv.isPolice = police;
        wv.useFullPhysics = true;
        wv.pos = pos;
        wv.yaw = yaw;
        wv.axisKind = 2;

        eng::VehicleBuildParams bp;
        bp.archetype = arch;
        bp.boundsSize = asset.boundsSize;
        bp.spawnPos = pos;
        bp.spawnYaw = yaw;
        bp.hasWheels = (asset.wheelCount == 4);
        for (int i = 0; i < 4; ++i) {
            bp.wheelPivots[i] = asset.wheels[i].pivot;
            bp.wheelRadii[i]  = asset.wheels[i].radius;
            bp.wheelWidths[i] = asset.wheels[i].width;
        }
        wv.phys = std::make_unique<eng::VehiclePhysics>();
        if (wv.phys->Init(physics, bp)) {
            m_vehicles.push_back(std::move(wv));
        }
    };

    auto addParkedKinematicCar = [&](const eng::GltfAsset& asset, eng::VehicleArchetype arch,
                                     const eng::Vec3& pos, float yaw, const eng::Vec3& col, bool police = false) {
        if (!asset.loaded) return;
        WorldVehicle wv;
        wv.asset = &asset;
        wv.archetype = arch;
        wv.paintColor = col;
        wv.isPolice = police;
        wv.useFullPhysics = false;
        wv.axisKind = 2;
        wv.pos = pos;
        wv.yaw = yaw;
        wv.speed = 0.0f;
        eng::Vec3 he = {asset.boundsSize.x * 0.45f, asset.boundsSize.y * 0.45f, asset.boundsSize.z * 0.45f};
        wv.kinematicBody = physics.CreateKinematicBox({pos.x, he.y + 0.1f, pos.z}, he, yaw, eng::Layers::VEHICLE);
        m_vehicles.push_back(std::move(wv));
    };

    auto addLaneCar = [&](const eng::GltfAsset& asset, eng::VehicleArchetype arch, const eng::Vec3& col,
                          int axisKind, float laneCoord, float startSpan, float islandOff, float minS, float maxS,
                          float dirSign, float speed, bool police = false) {
        if (!asset.loaded) return;
        WorldVehicle wv;
        wv.asset = &asset;
        wv.archetype = arch;
        wv.paintColor = col;
        wv.isPolice = police;
        wv.useFullPhysics = false;
        wv.axisKind = axisKind;
        wv.laneCoord = laneCoord;
        wv.spanCoord = startSpan;
        wv.islandOffset = islandOff;
        wv.minSpan = minS;
        wv.maxSpan = maxS;
        wv.dirSign = dirSign;
        wv.speed = speed;
        wv.pos = (axisKind == 0) ? eng::Vec3{laneCoord, 0.0f, startSpan} : eng::Vec3{startSpan, 0.0f, laneCoord};
        wv.yaw = (axisKind == 0) ? ((dirSign > 0) ? 0.0f : eng::kPi) : ((dirSign > 0) ? eng::kHalfPi : -eng::kHalfPi);

        eng::Vec3 he = {asset.boundsSize.x * 0.45f, asset.boundsSize.y * 0.45f, asset.boundsSize.z * 0.45f};
        wv.kinematicBody = physics.CreateKinematicBox({wv.pos.x, he.y + 0.1f, wv.pos.z}, he, wv.yaw, eng::Layers::VEHICLE);
        m_vehicles.push_back(std::move(wv));
    };

    // Index 0: Hero Lamborghini Aventador facing North on Sunset Bay
    addFullPhysCar(assets.aventador, eng::VehicleArchetype::Supercar, {0.0f, 0.25f, 34.0f}, 0.0f, kCarColors[0], false);

    // Extra full-physics drivable exotics across cities (4)
    addFullPhysCar(assets.carConcept, eng::VehicleArchetype::Concept, {6.5f, 0.25f, 18.0f}, 0.0f, kCarColors[1], false);
    addFullPhysCar(assets.sportCoupe, eng::VehicleArchetype::Police,  {-18.0f, 0.25f, -4.5f}, eng::kHalfPi, kCarColors[7], true);
    addFullPhysCar(assets.aventador,  eng::VehicleArchetype::Supercar,{0.0f, 0.25f, kIslandStride + 10.0f}, eng::kPi, kCarColors[2], false);
    addFullPhysCar(assets.carConcept, eng::VehicleArchetype::Concept, {-kIslandStride + 12.0f, 0.25f, 4.0f}, -eng::kHalfPi, kCarColors[4], false);

    // Stylish curbside parked vehicles lining Sunset Bay & Downtown storefronts (4)
    addParkedKinematicCar(assets.sportCoupe, eng::VehicleArchetype::Coupe,   {-4.5f, 0.0f, 12.0f},   0.0f,         kCarColors[4], false);
    addParkedKinematicCar(assets.carConcept, eng::VehicleArchetype::Concept, { 4.5f, 0.0f, -14.0f},  eng::kPi,     kCarColors[6], false);
    addParkedKinematicCar(assets.sportCoupe, eng::VehicleArchetype::Police,  {18.0f, 0.0f, -4.4f},   eng::kHalfPi, kCarColors[7], true);
    addParkedKinematicCar(assets.sportCoupe, eng::VehicleArchetype::Coupe,   {-4.5f, 0.0f, kIslandStride - 18.0f}, 0.0f, kCarColors[3], false);

    // Cross-bridge, inter-city & boulevard AI traffic + Police Cruisers (17)
    addLaneCar(assets.sportCoupe, eng::VehicleArchetype::Coupe,   kCarColors[3], 0, -2.5f,  210.0f, 0.0f, -120.0f, kIslandStride + 120.0f, -1.0f, 14.0f);
    addLaneCar(assets.sportCoupe, eng::VehicleArchetype::Coupe,   kCarColors[6], 0,  2.5f,  150.0f, 0.0f, -120.0f, kIslandStride + 120.0f,  1.0f, 15.0f);
    addLaneCar(assets.sportCoupe, eng::VehicleArchetype::Police,  kCarColors[7], 1,  2.5f, -180.0f, 0.0f, -kIslandStride - 120.0f, 120.0f, 1.0f, 13.5f, true);
    addLaneCar(assets.milkTruck,  eng::VehicleArchetype::Truck,   {1, 1, 1},     1, -2.5f, -210.0f, 0.0f, -kIslandStride - 120.0f, 120.0f, -1.0f, 10.5f);
    addLaneCar(assets.sportCoupe, eng::VehicleArchetype::Coupe,   kCarColors[5], 0, -kIslandStride + 2.5f, 200.0f, 0.0f, -120.0f, kIslandStride + 120.0f, 1.0f, 14.5f);
    addLaneCar(assets.sportCoupe, eng::VehicleArchetype::Police,  kCarColors[7], 1, kIslandStride - 2.5f, -195.0f, 0.0f, -kIslandStride - 120.0f, 120.0f, -1.0f, 13.0f, true);

    addLaneCar(assets.sportCoupe, eng::VehicleArchetype::Coupe,   kCarColors[1], 0,  42.0f + 2.5f, -60.0f, 0.0f, -120.0f, 120.0f,  1.0f, 13.0f);
    addLaneCar(assets.sportCoupe, eng::VehicleArchetype::Police,  kCarColors[7], 1, -42.0f - 2.5f,  40.0f, 0.0f, -120.0f, 120.0f, -1.0f, 14.0f, true);
    addLaneCar(assets.carConcept, eng::VehicleArchetype::Concept, kCarColors[2], 0,  42.0f - 2.5f, kIslandStride - 40.0f, kIslandStride, kIslandStride - 120.0f, kIslandStride + 120.0f, -1.0f, 15.5f);
    addLaneCar(assets.sportCoupe, eng::VehicleArchetype::Coupe,   kCarColors[4], 1, kIslandStride + 42.0f, -35.0f, 0.0f, -120.0f, 120.0f, 1.0f, 12.8f);
    addLaneCar(assets.milkTruck,  eng::VehicleArchetype::Truck,   {1, 1, 1},     0, -kIslandStride - 42.0f, 30.0f, 0.0f, -120.0f, 120.0f, 1.0f, 10.2f);
    addLaneCar(assets.sportCoupe, eng::VehicleArchetype::Coupe,   kCarColors[0], 1, -42.0f + 2.5f, -kIslandStride, 0.0f, -kIslandStride - 120.0f, -kIslandStride + 120.0f, 1.0f, 13.2f);

    addLaneCar(assets.carConcept, eng::VehicleArchetype::Concept, kCarColors[1], 1,  42.0f + 2.5f, -30.0f, 0.0f, -120.0f, 120.0f,  1.0f, 14.2f);
    addLaneCar(assets.sportCoupe, eng::VehicleArchetype::Coupe,   kCarColors[2], 0,  84.0f - 2.5f,  45.0f, 0.0f, -120.0f, 120.0f, -1.0f, 13.8f);
    addLaneCar(assets.sportCoupe, eng::VehicleArchetype::Police,  kCarColors[7], 1, kIslandStride - 42.0f - 2.5f, 30.0f, 0.0f, -120.0f, 120.0f, -1.0f, 14.5f, true);
    addLaneCar(assets.milkTruck,  eng::VehicleArchetype::Truck,   {1, 1, 1},     0,  84.0f + 2.5f, kIslandStride + 25.0f, kIslandStride, kIslandStride - 120.0f, kIslandStride + 120.0f, 1.0f, 10.8f);
    addLaneCar(assets.carConcept, eng::VehicleArchetype::Concept, kCarColors[5], 1, -42.0f - 2.5f, -kIslandStride + 50.0f, 0.0f, -kIslandStride - 120.0f, -kIslandStride + 120.0f, -1.0f, 14.0f);

    // Physical pedestrians backed by Jolt capsules + human inertia + ragdoll launch (42 total)
    auto addPed = [&](const eng::GltfAsset& asset, float fixedC, float minS, float maxS, bool alongZ, float spd, float phase, float homeY = 0.14f) {
        if (!asset.loaded) return;
        PedestrianActor p;
        p.asset = &asset;
        p.fixedC = fixedC;
        p.minS = minS;
        p.maxS = maxS;
        p.homeY = homeY;
        p.alongZ = alongZ;
        p.baseSpeed = spd;
        p.stridePhase = phase;
        p.dirSign = ((static_cast<int>(phase) & 1) == 0) ? 1.0f : -1.0f;
        float midS = (minS + maxS) * 0.5f;
        p.pos = alongZ ? eng::Vec3{fixedC, homeY, midS} : eng::Vec3{midS, homeY, fixedC};
        p.yaw = alongZ ? (p.dirSign > 0 ? 0.0f : eng::kPi) : (p.dirSign > 0 ? eng::kHalfPi : -eng::kHalfPi);
        eng::Vec3 initDir = {sinf(p.yaw), 0.0f, cosf(p.yaw)};
        p.vel = initDir * spd;
        p.clipIdx = asset.hasSkin ? std::max(0, asset.FindClip("walk")) : -1;
        p.renderWorld = eng::Mat4::RotationY(p.yaw) * eng::Mat4::Translation(p.pos);
        p.bodyId = physics.CreateKinematicCapsule(p.pos, kPedHalfHeight, kPedRadius, p.yaw, eng::Layers::CHARACTER);
        m_peds.push_back(p);
    };

    for (int i = 0; i < 4; ++i) {
        float ox = kIslands[i].ox, oz = kIslands[i].oz;
        addPed(assets.cesiumMan,   ox + 8.5f,  oz - 60.0f, oz + 70.0f, true,  1.55f, 0.4f + i);
        addPed(assets.cesiumMan,   ox - 8.5f,  oz - 70.0f, oz + 55.0f, true,  1.65f, 1.7f + i);
        addPed(assets.civilianRpm, ox + 34.0f, oz - 50.0f, oz + 50.0f, true,  1.50f, 2.3f + i);
        addPed(assets.soldier,     oz + 8.5f,  ox - 65.0f, ox + 65.0f, false, 1.78f, 3.1f + i);
        addPed(assets.cesiumMan,   oz - 8.5f,  ox - 55.0f, ox + 70.0f, false, 1.50f, 4.2f + i);
        addPed(assets.civilianRpm, ox - 34.0f, oz - 45.0f, oz + 65.0f, true,  1.55f, 5.0f + i);

        // Extra lively sidewalk crowds per island
        addPed(assets.civilianRpm, ox + 7.2f,  oz - 35.0f, oz + 45.0f, true,  1.45f, 6.2f + i);
        addPed(assets.soldier,     ox - 7.2f,  oz - 40.0f, oz + 40.0f, true,  1.68f, 7.1f + i);
        if (i < 2) {
            addPed(assets.cesiumMan,   oz + 7.4f, ox - 38.0f, ox + 38.0f, false, 1.52f, 8.3f + i);
            addPed(assets.civilianRpm, oz - 7.4f, ox - 32.0f, ox + 36.0f, false, 1.48f, 9.4f + i);
        }
    }

    // Sunset Bay Golden Beachfront Promenade & Ocean Boardwalk Pier Crowds (6)
    addPed(assets.civilianRpm, 130.5f, -72.0f,  68.0f, true,  1.45f, 10.2f, 0.04f);
    addPed(assets.cesiumMan,   131.8f, -55.0f,  75.0f, true,  1.58f, 11.1f, 0.04f);
    addPed(assets.civilianRpm, 135.0f, -64.0f,  60.0f, true,  1.40f, 12.4f, 0.02f);
    addPed(assets.soldier,     132.2f, -45.0f,  45.0f, true,  1.65f, 13.7f, 0.04f);
    addPed(assets.civilianRpm,  -2.2f, 150.0f, 196.0f, false, 1.45f, 14.0f, 0.72f);
    addPed(assets.cesiumMan,    2.2f,  152.0f, 198.0f, false, 1.52f, 15.1f, 0.72f);

    eng::Log::Info("TrafficSystem spawned %zu vehicles and %zu physical pedestrians across 4 cities.",
                   m_vehicles.size(), m_peds.size());
}

void TrafficSystem::Shutdown(eng::PhysicsWorld& physics) {
    for (auto& v : m_vehicles) {
        if (v.phys) {
            v.phys->Shutdown(physics);
            v.phys.reset();
        }
        if (!v.kinematicBody.IsInvalid()) {
            physics.DestroyBody(v.kinematicBody);
            v.kinematicBody = JPH::BodyID();
        }
    }
    m_vehicles.clear();

    for (auto& p : m_peds) {
        if (!p.bodyId.IsInvalid()) {
            physics.DestroyBody(p.bodyId);
            p.bodyId = JPH::BodyID();
        }
    }
    m_peds.clear();
}

int TrafficSystem::ConsumePedHitCount() {
    int c = m_pedHitCount;
    m_pedHitCount = 0;
    return c;
}

bool TrafficSystem::EnsureFullPhysics(eng::PhysicsWorld& physics, int idx) {
    if (idx < 0 || idx >= static_cast<int>(m_vehicles.size())) return false;
    WorldVehicle& v = m_vehicles[idx];
    if (v.useFullPhysics && v.phys) return true;

    eng::Vec3 curPos = GetVehiclePosition(physics, idx);
    float curYaw = v.yaw;
    if (!v.kinematicBody.IsInvalid()) {
        physics.DestroyBody(v.kinematicBody);
        v.kinematicBody = JPH::BodyID();
    }

    eng::VehicleBuildParams bp;
    bp.archetype = v.archetype;
    bp.boundsSize = v.asset ? v.asset->boundsSize : eng::Vec3{2.1f, 1.3f, 4.4f};
    bp.spawnPos = {curPos.x, std::max(curPos.y, 0.25f), curPos.z};
    bp.spawnYaw = curYaw;
    bp.hasWheels = (v.asset && v.asset->wheelCount == 4);
    if (v.asset) {
        for (int i = 0; i < 4; ++i) {
            bp.wheelPivots[i] = v.asset->wheels[i].pivot;
            bp.wheelRadii[i]  = v.asset->wheels[i].radius;
            bp.wheelWidths[i] = v.asset->wheels[i].width;
        }
    }

    v.phys = std::make_unique<eng::VehiclePhysics>();
    if (!v.phys->Init(physics, bp)) {
        v.phys.reset();
        return false;
    }
    v.useFullPhysics = true;
    v.axisKind = 2;
    return true;
}

int TrafficSystem::FindNearestEnterableVehicle(eng::PhysicsWorld& physics, const eng::Vec3& pos, float maxDist) const {
    int best = -1;
    float bestD2 = maxDist * maxDist;
    for (int i = 0; i < static_cast<int>(m_vehicles.size()); ++i) {
        eng::Vec3 vp = GetVehiclePosition(physics, i);
        eng::Vec3 d = vp - pos;
        float d2 = d.x * d.x + d.y * d.y + d.z * d.z;
        if (d2 < bestD2) {
            bestD2 = d2;
            best = i;
        }
    }
    return best;
}

bool TrafficSystem::FindNearestPoliceLight(
    eng::PhysicsWorld& physics,
    const eng::Vec3& refPos,
    eng::Vec3& outPos,
    float& outIntensity) const
{
    float bestD2 = 90.0f * 90.0f;
    bool found = false;
    for (size_t i = 0; i < m_vehicles.size(); ++i) {
        const auto& v = m_vehicles[i];
        if (!v.isPolice) continue;
        eng::Vec3 vp = GetVehiclePosition(physics, static_cast<int>(i));
        float dx = vp.x - refPos.x;
        float dz = vp.z - refPos.z;
        float d2 = dx * dx + dz * dz;
        if (d2 < bestD2) {
            bestD2 = d2;
            float roofY = v.asset ? (v.asset->boundsSize.y + 0.14f) : 1.55f;
            outPos = {vp.x, vp.y + roofY, vp.z};
            outIntensity = 1.0f;
            found = true;
        }
    }
    if (!found) outIntensity = 0.0f;
    return found;
}

eng::Vec3 TrafficSystem::GetVehiclePosition(eng::PhysicsWorld& physics, int idx) const {
    if (idx < 0 || idx >= static_cast<int>(m_vehicles.size())) return {0.0f, 0.0f, 0.0f};
    const auto& v = m_vehicles[idx];
    if (v.useFullPhysics && v.phys) return v.phys->Position(physics);
    return v.pos;
}

int TrafficSystem::PoliceCountActive(int wantedStars) const {
    if (wantedStars <= 0) return 0;
    int c = 0;
    for (const auto& v : m_vehicles) {
        if (v.isPolice) ++c;
    }
    return c;
}

void TrafficSystem::Update(
    eng::PhysicsWorld& physics,
    const eng::Vec3& playerPos,
    int activeVehicleIdx,
    int wantedStars,
    float dt,
    float totalTimeSec)
{
    // 1. Update vehicles
    for (int i = 0; i < static_cast<int>(m_vehicles.size()); ++i) {
        WorldVehicle& v = m_vehicles[i];
        if (v.useFullPhysics) {
            if (v.phys) {
                v.pos = v.phys->Position(physics);
                v.yaw = v.phys->Yaw(physics);
                if (i != activeVehicleIdx) {
                    v.phys->UpdateControls(physics, 0.0f, 0.4f, 0.0f, true, false, dt);
                }
            }
            continue;
        }

        if (v.isPolice && wantedStars > 0 && v.axisKind != 2) {
            eng::Vec3 toPlayer = {playerPos.x - v.pos.x, 0.0f, playerPos.z - v.pos.z};
            float dist = eng::Length(toPlayer);
            if (dist > 6.5f && dist < 420.0f) {
                float targetYaw = atan2f(toPlayer.x, toPlayer.z);
                float diff = eng::WrapAngle(targetYaw - v.yaw);
                v.yaw = eng::WrapAngle(v.yaw + eng::Clamp(diff, -2.1f * dt, 2.1f * dt));
                float chaseSpeed = 14.0f + wantedStars * 2.8f;
                v.pos.x += sinf(v.yaw) * chaseSpeed * dt;
                v.pos.z += cosf(v.yaw) * chaseSpeed * dt;
                v.wheelSpin += (chaseSpeed / 0.36f) * dt;
            }
        } else if (v.axisKind == 0 || v.axisKind == 1) {
            v.spanCoord += v.dirSign * v.speed * dt;
            if (v.spanCoord > v.maxSpan) {
                v.spanCoord = v.maxSpan;
                v.dirSign = -1.0f;
                v.laneCoord -= 5.0f * (v.axisKind == 0 ? 1.0f : -1.0f);
            } else if (v.spanCoord < v.minSpan) {
                v.spanCoord = v.minSpan;
                v.dirSign = 1.0f;
                v.laneCoord += 5.0f * (v.axisKind == 0 ? 1.0f : -1.0f);
            }
            v.pos = (v.axisKind == 0) ? eng::Vec3{v.laneCoord, 0.0f, v.spanCoord} : eng::Vec3{v.spanCoord, 0.0f, v.laneCoord};
            v.yaw = (v.axisKind == 0) ? ((v.dirSign > 0) ? 0.0f : eng::kPi) : ((v.dirSign > 0) ? eng::kHalfPi : -eng::kHalfPi);
            v.wheelSpin += (v.speed / 0.36f) * dt;
        }

        if (!v.kinematicBody.IsInvalid() && v.asset) {
            float hy = v.asset->boundsSize.y * 0.45f + 0.1f;
            physics.MoveKinematic(v.kinematicBody, {v.pos.x, hy, v.pos.z}, v.yaw, std::max(dt, 1.0f / 60.0f));
        }
    }

    // Cache vehicle velocities for pedestrian threat evasion & ragdoll hit checks
    struct VehSample { eng::Vec3 pos; eng::Vec3 vel; float spd; };
    std::vector<VehSample> vehSamples;
    vehSamples.reserve(m_vehicles.size());
    for (const auto& v : m_vehicles) {
        eng::Vec3 vel{0.0f, 0.0f, 0.0f};
        if (v.useFullPhysics && v.phys) {
            vel = physics.GetBodyVelocity(v.phys->BodyID());
        } else if (v.axisKind != 2) {
            vel = eng::Vec3{sinf(v.yaw), 0.0f, cosf(v.yaw)} * v.speed;
        }
        vehSamples.push_back({v.pos, vel, eng::Length({vel.x, 0.0f, vel.z})});
    }

    // 2. Update all 42 physical pedestrians (human inertia, pauses, flee avoidance, Jolt ragdoll knockback)
    for (size_t pi = 0; pi < m_peds.size(); ++pi) {
        PedestrianActor& p = m_peds[pi];
        p.stateTimer += dt;

        if (p.state == PedState::Ragdoll) {
            eng::Mat4 bodyMat = physics.GetBodyTransform(p.bodyId);
            p.pos = {bodyMat.m[3][0], bodyMat.m[3][1] - kPedComHeight, bodyMat.m[3][2]};
            p.renderWorld = eng::Mat4::Translation({0.0f, -kPedComHeight, 0.0f}) * bodyMat;
            p.ragdollAlpha = eng::Lerp(p.ragdollAlpha, 1.0f, std::min(1.0f, dt * 14.0f));
            p.stridePhase += dt * 4.5f;

            eng::Vec3 bv = physics.GetBodyVelocity(p.bodyId);
            if (eng::Length(bv) < 0.45f) p.ragdollCalmTimer += dt;
            else p.ragdollCalmTimer = 0.0f;

            if (p.ragdollCalmTimer > 2.8f || p.stateTimer > 6.8f || WorldCity::IsWaterBelow(p.pos)) {
                p.pos.y = p.homeY;
                p.vel = {0.0f, 0.0f, 0.0f};
                physics.SetCapsuleMotionKinematic(p.bodyId, p.pos, kPedHalfHeight, kPedRadius, p.yaw);
                p.state = PedState::GettingUp;
                p.stateTimer = 0.0f;
            }
            continue;
        }

        if (p.state == PedState::GettingUp) {
            p.ragdollAlpha = eng::Lerp(p.ragdollAlpha, 0.0f, std::min(1.0f, dt * 4.0f));
            p.renderWorld = eng::Mat4::RotationY(p.yaw) * eng::Mat4::Translation(p.pos);
            if (p.stateTimer > 0.9f) {
                p.state = PedState::Walking;
                p.stateTimer = 0.0f;
                p.ragdollAlpha = 0.0f;
            }
            continue;
        }

        // Check fast approaching vehicles -> knock into Jolt Ragdoll OR panic flee
        eng::Vec3 fleeDir{0.0f, 0.0f, 0.0f};
        bool threatNear = false;
        bool knocked = false;

        for (const auto& vs : vehSamples) {
            if (vs.spd < 3.6f) continue;
            eng::Vec3 d = p.pos - vs.pos;
            float d2 = d.x * d.x + d.z * d.z;
            if (fabsf(d.y - p.homeY) < 2.2f && d2 < 5.3f && vs.spd > 4.2f) {
                eng::Vec3 away = (d2 > 0.01f) ? eng::Normalize({d.x, 0.0f, d.z}) : eng::Vec3{1.0f, 0.0f, 0.0f};
                eng::Vec3 launch = vs.vel * 1.15f + away * 3.8f;
                launch.y = eng::Clamp(vs.spd * 0.36f, 3.0f, 7.6f);
                float spinSign = ((pi & 1u) == 0u) ? 1.0f : -1.0f;
                eng::Vec3 angVel = {away.z * 4.5f * spinSign, 5.2f * spinSign, -away.x * 4.5f};

                physics.LaunchBodyRagdoll(p.bodyId, launch, angVel);
                p.state = PedState::Ragdoll;
                p.stateTimer = 0.0f;
                p.ragdollCalmTimer = 0.0f;
                ++m_pedHitCount;
                knocked = true;
                break;
            }
            if (vs.spd > 7.5f && d2 < 169.0f) {
                eng::Vec3 carDir = eng::Normalize({vs.vel.x, 0.0f, vs.vel.z});
                eng::Vec3 toPed  = (d2 > 0.01f) ? eng::Normalize({d.x, 0.0f, d.z}) : eng::Vec3{1.0f, 0.0f, 0.0f};
                if (eng::Dot(carDir, toPed) > 0.45f) {
                    eng::Vec3 side{-carDir.z, 0.0f, carDir.x};
                    if (eng::Dot(side, toPed) < 0.0f) side = -side;
                    fleeDir = eng::Normalize(side * 0.8f + toPed * 0.4f);
                    threatNear = true;
                }
            }
        }
        if (knocked) continue;

        if (threatNear) {
            p.state = PedState::Fleeing;
            p.stateTimer = 0.0f;
        } else if (p.state == PedState::Fleeing && p.stateTimer > 3.6f) {
            p.state = PedState::Walking;
            p.stateTimer = 0.0f;
        }

        eng::Vec3 targetVel{0.0f, 0.0f, 0.0f};
        if (p.state == PedState::Fleeing) {
            if (eng::LengthSq(fleeDir) < 0.1f) fleeDir = {sinf(p.yaw), 0.0f, cosf(p.yaw)};
            targetVel = fleeDir * 5.2f;
        } else if (p.state == PedState::IdlePause) {
            p.idleTimer -= dt;
            p.headYaw = sinf(totalTimeSec * 1.4f + static_cast<float>(pi)) * 0.48f;
            if (p.idleTimer <= 0.0f) {
                p.state = PedState::Walking;
                p.stateTimer = 0.0f;
            }
        } else {
            p.headYaw = eng::Lerp(p.headYaw, 0.0f, std::min(1.0f, dt * 4.0f));
            float s = p.alongZ ? p.pos.z : p.pos.x;
            if (s > p.maxS) p.dirSign = -1.0f;
            else if (s < p.minS) p.dirSign = 1.0f;
            eng::Vec3 laneDir = p.alongZ ? eng::Vec3{0.0f, 0.0f, p.dirSign} : eng::Vec3{p.dirSign, 0.0f, 0.0f};
            float lateralErr = (p.alongZ ? p.pos.x : p.pos.z) - p.fixedC;
            if (fabsf(lateralErr) > 0.6f) {
                if (p.alongZ) laneDir.x = eng::Clamp(-lateralErr * 0.25f, -0.5f, 0.5f);
                else          laneDir.z = eng::Clamp(-lateralErr * 0.25f, -0.5f, 0.5f);
                laneDir = eng::Normalize(laneDir);
            }
            targetVel = laneDir * p.baseSpeed;

            if (p.stateTimer > 11.0f + static_cast<float>(pi % 5) * 2.5f) {
                p.state = PedState::IdlePause;
                p.idleTimer = 2.2f + static_cast<float>(pi % 3) * 0.8f;
                p.stateTimer = 0.0f;
            }
        }

        eng::Vec3 prevVel = p.vel;
        eng::Vec3 diff = targetVel - p.vel;
        float diffLen = eng::Length(diff);
        float maxStep = ((p.state == PedState::Fleeing) ? 14.0f : 9.0f) * dt;
        if (diffLen <= maxStep) p.vel = targetVel;
        else p.vel += diff * (maxStep / diffLen);

        p.pos += p.vel * dt;
        p.pos.y = p.homeY;

        float spd = eng::Length({p.vel.x, 0.0f, p.vel.z});
        float prevYaw = p.yaw;
        if (spd > 0.25f) {
            float wantYaw = atan2f(p.vel.x, p.vel.z);
            float yd = eng::WrapAngle(wantYaw - p.yaw);
            p.yaw = eng::WrapAngle(p.yaw + eng::Clamp(yd, -7.5f * dt, 7.5f * dt));
        }
        float yawRate = eng::WrapAngle(p.yaw - prevYaw) / std::max(dt, 1e-4f);
        eng::Vec3 accel = (p.vel - prevVel) / std::max(dt, 1e-4f);
        eng::Vec3 fwd{sinf(p.yaw), 0.0f, cosf(p.yaw)};

        p.leanPitch = eng::Lerp(p.leanPitch, eng::Clamp(spd * 0.028f + eng::Dot(accel, fwd) * 0.015f, -0.15f, 0.22f), std::min(1.0f, dt * 8.0f));
        p.bankRoll  = eng::Lerp(p.bankRoll,  eng::Clamp(yawRate * spd * 0.016f, -0.18f, 0.18f), std::min(1.0f, dt * 8.0f));
        p.stridePhase += dt * std::max(0.25f, spd / 1.55f);

        p.renderWorld = eng::Mat4::RotationY(p.yaw) * eng::Mat4::Translation(p.pos);
        physics.MoveKinematic(p.bodyId, {p.pos.x, p.pos.y + kPedComHeight, p.pos.z}, p.yaw, std::max(dt, 1.0f / 60.0f));
    }
}

void TrafficSystem::SubmitToRenderer(
    eng::Renderer& renderer,
    eng::PhysicsWorld& physics,
    const AssetLibrary& assets,
    const eng::MeshBuffer& unitBox,
    float totalTimeSec) const
{
    const float flash = sinf(totalTimeSec * 18.0f);
    eng::PbrMaterial neonMat = renderer.Textures().MakeProceduralMaterial(eng::ProcMatId::NeonTrim);
    eng::PbrMaterial baseBarMat = renderer.Textures().MakeProceduralMaterial(eng::ProcMatId::BridgeSteel);
    baseBarMat.baseColor = {0.14f, 0.16f, 0.20f, 1.0f};

    for (const auto& v : m_vehicles) {
        if (!v.asset || !v.asset->loaded) continue;

        eng::Mat4 cw = eng::Mat4::Identity();
        if (v.useFullPhysics && v.phys) {
            cw = v.phys->ChassisWorldMat(physics);
            eng::Vec3 wp{cw.m[3][0], cw.m[3][1], cw.m[3][2]};
            renderer.SubmitGltf(*v.asset, cw, v.paintColor, wp, 3.6f, true);

            for (int w = 0; w < 4; ++w) {
                if (!v.asset->wheels[w].valid) continue;
                eng::Mat4 wm = v.phys->WheelWorldMat(w);
                eng::Vec3 wPos{wm.m[3][0], wm.m[3][1], wm.m[3][2]};
                renderer.SubmitGltfWheel(*v.asset, w, wm, wPos, 0.9f, true);
            }
        } else {
            cw = eng::Mat4::RotationY(v.yaw) * eng::Mat4::Translation(v.pos);
            renderer.SubmitGltf(*v.asset, cw, v.paintColor, {v.pos.x, v.pos.y + 0.8f, v.pos.z}, 3.6f, true);

            for (int w = 0; w < 4; ++w) {
                if (!v.asset->wheels[w].valid) continue;
                eng::Mat4 wm = eng::Mat4::RotationX(v.wheelSpin)
                             * eng::Mat4::Translation(v.asset->wheels[w].pivot)
                             * cw;
                eng::Vec3 wPos{wm.m[3][0], wm.m[3][1], wm.m[3][2]};
                renderer.SubmitGltfWheel(*v.asset, w, wm, wPos, 0.9f, false);
            }
        }

        // Flashing Red/Blue Police Cruiser Lightbars
        if (v.isPolice && unitBox.vb) {
            float roofY = v.asset->boundsSize.y + 0.04f;
            eng::Mat4 centerMat = eng::Mat4::Scaling(0.14f, 0.09f, 0.22f)
                                * eng::Mat4::Translation({0.0f, roofY, -0.18f}) * cw;
            eng::Vec3 cp{centerMat.m[3][0], centerMat.m[3][1], centerMat.m[3][2]};
            renderer.SubmitSubMesh(unitBox, 0, unitBox.indexCount, baseBarMat, centerMat, cp, 1.2f, false);

            eng::PbrMaterial redMat = neonMat;
            redMat.baseColor = {1.0f, 0.14f, 0.10f, 1.0f};
            redMat.emissiveBoost = (flash >= 0.0f) ? 3.2f : 0.45f;
            eng::Mat4 leftMat = eng::Mat4::Scaling(0.46f, 0.11f, 0.24f)
                              * eng::Mat4::Translation({-0.26f, roofY + 0.01f, -0.18f}) * cw;
            eng::Vec3 lp{leftMat.m[3][0], leftMat.m[3][1], leftMat.m[3][2]};
            renderer.SubmitSubMesh(unitBox, 0, unitBox.indexCount, redMat, leftMat, lp, 1.2f, false);

            eng::PbrMaterial blueMat = neonMat;
            blueMat.baseColor = {0.14f, 0.46f, 1.0f, 1.0f};
            blueMat.emissiveBoost = (flash < 0.0f) ? 3.2f : 0.45f;
            eng::Mat4 rightMat = eng::Mat4::Scaling(0.46f, 0.11f, 0.24f)
                               * eng::Mat4::Translation({0.26f, roofY + 0.01f, -0.18f}) * cw;
            eng::Vec3 rp{rightMat.m[3][0], rightMat.m[3][1], rightMat.m[3][2]};
            renderer.SubmitSubMesh(unitBox, 0, unitBox.indexCount, blueMat, rightMat, rp, 1.2f, false);
        }
    }

    eng::Mat4 bones[96];
    for (const auto& p : m_peds) {
        if (!p.asset || !p.asset->loaded) continue;

        float spd = eng::Length({p.vel.x, 0.0f, p.vel.z});
        float wWalk = eng::Smoothstep(0.18f, 1.35f, spd) * (1.0f - eng::Smoothstep(3.6f, 5.0f, spd));
        float wRun  = eng::Smoothstep(3.6f, 5.0f, spd);

        eng::HumanPoseOverlay ov;
        ov.leanPitch       = p.leanPitch;
        ov.bankRoll        = p.bankRoll;
        ov.headYaw         = p.headYaw;
        ov.ragdollFactor   = p.ragdollAlpha;
        ov.ragdollPhase    = p.stridePhase * 2.2f;
        ov.breathPhase     = totalTimeSec + p.fixedC * 0.1f;
        ov.procSpeed       = spd;
        ov.procStridePhase = p.stridePhase * 5.2f;

        p.asset->EvaluateHumanSkin(
            -1, totalTimeSec,
            p.clipIdx, p.stridePhase,
            -1, p.stridePhase,
            wWalk, wRun,
            ov, bones
        );
        renderer.SubmitSkinnedGltf(*p.asset, p.renderWorld, bones, {p.pos.x, p.pos.y + 0.9f, p.pos.z}, 1.6f, true);
    }

    (void)assets;
}

} // namespace game