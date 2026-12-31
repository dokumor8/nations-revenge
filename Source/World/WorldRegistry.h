//
// Per-scene entity index. Gameplay components self-register on scene attachment and unregister on
// removal, replacing repeated recursive scene-tree scans (`GetChildrenWithComponent`) and raw
// pointer arrays with O(k) typed WeakPtr lookups.
//
#pragma once

#include <EASTL/vector.h>

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Scene/Component.h>

namespace Urho3D
{
class Node;
class Scene;
}

namespace Nr
{

using namespace Urho3D;

class AutoTurret;
class CarriedLootDrop;
class Enemy;
class HealingBeacon;
class LaunchPad;
class LoadoutStation;
class Outpost;
class PlayerController;
class Structure;
class Turret;
class WeaponDrop;

class WorldRegistry : public Component
{
    URHO3D_OBJECT(WorldRegistry, Component);

public:
    explicit WorldRegistry(Context* context);
    static void RegisterObject(Context* context);

    /// Return the scene's WorldRegistry if present, without creating one.
    static WorldRegistry* Get(Scene* scene);
    /// Return the scene's WorldRegistry, creating and attaching it on demand.
    static WorldRegistry* GetOrCreate(Scene* scene);
    /// Convenience lookup for the active player node in `scene` (returns nullptr if none).
    static Node* FindPlayerNode(Scene* scene);

    void RegisterPlayer(PlayerController* item);
    void UnregisterPlayer(PlayerController* item);
    void RegisterEnemy(Enemy* item);
    void UnregisterEnemy(Enemy* item);
    void RegisterAutoTurret(AutoTurret* item);
    void UnregisterAutoTurret(AutoTurret* item);
    void RegisterTurret(Turret* item);
    void UnregisterTurret(Turret* item);
    void RegisterLaunchPad(LaunchPad* item);
    void UnregisterLaunchPad(LaunchPad* item);
    void RegisterHealingBeacon(HealingBeacon* item);
    void UnregisterHealingBeacon(HealingBeacon* item);
    void RegisterOutpost(Outpost* item);
    void UnregisterOutpost(Outpost* item);
    void RegisterStructure(Structure* item);
    void UnregisterStructure(Structure* item);
    void RegisterLoadoutStation(LoadoutStation* item);
    void UnregisterLoadoutStation(LoadoutStation* item);
    void RegisterWeaponDrop(WeaponDrop* item);
    void UnregisterWeaponDrop(WeaponDrop* item);
    void RegisterCarriedLootDrop(CarriedLootDrop* item);
    void UnregisterCarriedLootDrop(CarriedLootDrop* item);

    /// Active player controller in this scene (pruning expired entries).
    PlayerController* GetPlayer();
    /// Live snapshots (pruning expired entries; safe against mutations during iteration).
    ea::vector<PlayerController*> GetPlayers();
    ea::vector<Enemy*> GetEnemies();
    ea::vector<AutoTurret*> GetAutoTurrets();
    ea::vector<Turret*> GetTurrets();
    ea::vector<LaunchPad*> GetLaunchPads();
    ea::vector<HealingBeacon*> GetHealingBeacons();
    ea::vector<Outpost*> GetOutposts();
    ea::vector<Structure*> GetStructures();
    ea::vector<LoadoutStation*> GetLoadoutStations();
    ea::vector<WeaponDrop*> GetWeaponDrops();
    ea::vector<CarriedLootDrop*> GetCarriedLootDrops();

    /// Per-scene Transmission Station grid fire-rate multiplier applied to friendly AutoTurrets.
    void SetGridRateMultiplier(float mult);
    float GetGridRateMultiplier() const { return gridRateMultiplier_; }

private:
    ea::vector<WeakPtr<PlayerController>> players_;
    ea::vector<WeakPtr<Enemy>> enemies_;
    ea::vector<WeakPtr<AutoTurret>> autoTurrets_;
    ea::vector<WeakPtr<Turret>> turrets_;
    ea::vector<WeakPtr<LaunchPad>> launchPads_;
    ea::vector<WeakPtr<HealingBeacon>> healingBeacons_;
    ea::vector<WeakPtr<Outpost>> outposts_;
    ea::vector<WeakPtr<Structure>> structures_;
    ea::vector<WeakPtr<LoadoutStation>> loadoutStations_;
    ea::vector<WeakPtr<WeaponDrop>> weaponDrops_;
    ea::vector<WeakPtr<CarriedLootDrop>> carriedLootDrops_;

    float gridRateMultiplier_{1.0f};
};

}
