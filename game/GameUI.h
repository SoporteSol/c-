#pragma once

#include "engine/core/GraphicsConfig.h"
#include "engine/physics/PhysicsWorld.h"
#include "engine/renderer/Renderer.h"
#include "game/PlayerSystem.h"
#include "game/TrafficSystem.h"
#include "game/WorldCity.h"

namespace game {

class GameUI {
public:
    void RenderHUDAndMenus(
        eng::Renderer& renderer,
        eng::PhysicsWorld& physics,
        const WorldCity& world,
        const AssetLibrary& assets,
        TrafficSystem& traffic,
        PlayerSystem& player,
        eng::GraphicsConfig& cfg,
        bool& menuOpen,
        bool& showProfiler,
        float fps,
        float frameMs,
        int playerMoney);
};

} // namespace game
