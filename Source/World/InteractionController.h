//
// Unified [E] interaction arbitration, StationMenu handoff, and manned Turret mounting.
// Keeps the 5-priority interaction chain and station input-capture transition out of Game.cpp.
//
#pragma once

#include <EASTL/functional.h>
#include <EASTL/string.h>

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Core/Object.h>
#include <Urho3D/Math/Vector3.h>

#include "Loadout/Loadout.h"

namespace Urho3D
{
class Scene;
class Viewport;
}

namespace Nr
{

using namespace Urho3D;

class Health;
class InputSource;
class PlayerController;
class Progression;
class StationMenu;
class Turret;
class WeaponHolder;
struct StationCandidate;

struct InteractionContext
{
    Scene* scene_{};
    InputSource* input_{};
    PlayerController* player_{};
    WeaponHolder* holder_{};
    Health* health_{};
    Progression* progression_{};
    Viewport* viewport_{};

    Vector3 eyePosition_;
    Vector3 eyeDirection_{Vector3::FORWARD};
    ArmorClass armor_{ArmorClass::Assault};
    bool playerDown_{};
    bool botMode_{};
    bool debugMenu_{};
    bool debugTurret_{};
};

class InteractionController : public Object
{
    URHO3D_OBJECT(InteractionController, Object);

public:
    explicit InteractionController(Context* context);

    /// Initialize StationMenu once at startup.
    void Start(Progression* progression);
    /// Ensure StationMenu UI widgets exist once a graphics viewport is ready.
    void EnsureMenuUi();
    /// Reset per-level state on level start or release.
    void Reset();

    void Update(float timeStep, const InteractionContext& ctx);
    bool HandleKeyDown(int key);

    void MountTurret(Turret* turret, PlayerController* player, WeaponHolder* holder, Viewport* viewport);
    void DismountTurret(PlayerController* player, Viewport* viewport, bool playerDown);
    void ForceCloseMenu();

    Turret* GetMountedTurret() const { return mountedTurret_.Get(); }
    bool IsTurretZoomed() const { return turretZoomed_; }
    bool IsMenuOpen() const;
    StationMenu* GetMenu() const { return menu_.Get(); }

    ea::function<void(const ea::string&)> onAlert;
    ea::function<void(const ea::string&)> onSetPrompt;
    ea::function<void(const Loadout&)> onApplyLoadout;
    ea::function<void(bool)> onSetMouseCaptured;
    ea::function<void()> onMenuOpened;
    ea::function<void()> onTurretMounted;
    ea::function<void()> onTurretDismounted;

private:
    void CollectStationCandidates(Scene* scene, ea::vector<StationCandidate>& candidates) const;
    void StationResupply(WeaponHolder* holder, Health* health, ArmorClass armor);

    SharedPtr<StationMenu> menu_;
    WeakPtr<Turret> mountedTurret_;
    bool turretZoomed_{};
    float zoomHold_{};
    bool previousUse_{};
    bool previousDismantle_{};
    bool menuOwnsInput_{};
    bool debugMenuOpened_{};
};

}
