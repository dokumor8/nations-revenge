#include "World/WorldRegistry.h"

#include <Urho3D/Core/Context.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

#include "Loadout/Loadout.h"
#include "Movement/PlayerController.h"
#include "World/AutoTurret.h"
#include "World/CarriedLootDrop.h"
#include "World/Enemy.h"
#include "World/HealingBeacon.h"
#include "World/LaunchPad.h"
#include "World/Outpost.h"
#include "World/Structure.h"
#include "World/Turret.h"
#include "World/WeaponDrop.h"

namespace Nr
{

namespace
{

template <class T>
void AddUnique(ea::vector<WeakPtr<T>>& list, T* item)
{
    if (!item)
        return;
    for (const WeakPtr<T>& entry : list)
    {
        if (entry.Get() == item)
            return;
    }
    list.push_back(WeakPtr<T>(item));
}

template <class T>
void RemoveItem(ea::vector<WeakPtr<T>>& list, T* item)
{
    if (!item)
        return;
    for (unsigned i = 0; i < list.size();)
    {
        T* ptr = list[i].Get();
        if (!ptr || ptr == item)
        {
            list[i] = list.back();
            list.pop_back();
        }
        else
        {
            ++i;
        }
    }
}

template <class T>
ea::vector<T*> SnapshotLive(ea::vector<WeakPtr<T>>& list)
{
    ea::vector<T*> out;
    out.reserve(list.size());
    for (unsigned i = 0; i < list.size();)
    {
        T* ptr = list[i].Get();
        if (!ptr)
        {
            list[i] = list.back();
            list.pop_back();
        }
        else
        {
            out.push_back(ptr);
            ++i;
        }
    }
    return out;
}

} // namespace

WorldRegistry::WorldRegistry(Context* context)
    : Component(context)
{
}

void WorldRegistry::RegisterObject(Context* context)
{
    context->AddFactoryReflection<WorldRegistry>("Component/Nr/WorldRegistry");
}

WorldRegistry* WorldRegistry::Get(Scene* scene)
{
    return scene ? scene->GetComponent<WorldRegistry>() : nullptr;
}

WorldRegistry* WorldRegistry::GetOrCreate(Scene* scene)
{
    if (!scene)
        return nullptr;

    if (auto* existing = scene->GetComponent<WorldRegistry>())
        return existing;

    Context* ctx = scene->GetContext();
    if (ctx && !ctx->IsReflected<WorldRegistry>())
        RegisterObject(ctx);

    return scene->CreateComponent<WorldRegistry>();
}

Node* WorldRegistry::FindPlayerNode(Scene* scene)
{
    if (auto* reg = Get(scene))
    {
        if (PlayerController* pc = reg->GetPlayer())
            return pc->GetNode();
    }
    return nullptr;
}

void WorldRegistry::RegisterPlayer(PlayerController* item) { AddUnique(players_, item); }
void WorldRegistry::UnregisterPlayer(PlayerController* item) { RemoveItem(players_, item); }
void WorldRegistry::RegisterEnemy(Enemy* item) { AddUnique(enemies_, item); }
void WorldRegistry::UnregisterEnemy(Enemy* item) { RemoveItem(enemies_, item); }
void WorldRegistry::RegisterAutoTurret(AutoTurret* item) { AddUnique(autoTurrets_, item); }
void WorldRegistry::UnregisterAutoTurret(AutoTurret* item) { RemoveItem(autoTurrets_, item); }
void WorldRegistry::RegisterTurret(Turret* item) { AddUnique(turrets_, item); }
void WorldRegistry::UnregisterTurret(Turret* item) { RemoveItem(turrets_, item); }
void WorldRegistry::RegisterLaunchPad(LaunchPad* item) { AddUnique(launchPads_, item); }
void WorldRegistry::UnregisterLaunchPad(LaunchPad* item) { RemoveItem(launchPads_, item); }
void WorldRegistry::RegisterHealingBeacon(HealingBeacon* item) { AddUnique(healingBeacons_, item); }
void WorldRegistry::UnregisterHealingBeacon(HealingBeacon* item) { RemoveItem(healingBeacons_, item); }
void WorldRegistry::RegisterOutpost(Outpost* item) { AddUnique(outposts_, item); }
void WorldRegistry::UnregisterOutpost(Outpost* item) { RemoveItem(outposts_, item); }
void WorldRegistry::RegisterStructure(Structure* item) { AddUnique(structures_, item); }
void WorldRegistry::UnregisterStructure(Structure* item) { RemoveItem(structures_, item); }
void WorldRegistry::RegisterLoadoutStation(LoadoutStation* item) { AddUnique(loadoutStations_, item); }
void WorldRegistry::UnregisterLoadoutStation(LoadoutStation* item) { RemoveItem(loadoutStations_, item); }
void WorldRegistry::RegisterWeaponDrop(WeaponDrop* item) { AddUnique(weaponDrops_, item); }
void WorldRegistry::UnregisterWeaponDrop(WeaponDrop* item) { RemoveItem(weaponDrops_, item); }
void WorldRegistry::RegisterCarriedLootDrop(CarriedLootDrop* item) { AddUnique(carriedLootDrops_, item); }
void WorldRegistry::UnregisterCarriedLootDrop(CarriedLootDrop* item) { RemoveItem(carriedLootDrops_, item); }

PlayerController* WorldRegistry::GetPlayer()
{
    for (unsigned i = 0; i < players_.size();)
    {
        if (PlayerController* pc = players_[i].Get())
            return pc;
        players_[i] = players_.back();
        players_.pop_back();
    }
    return nullptr;
}

ea::vector<PlayerController*> WorldRegistry::GetPlayers() { return SnapshotLive(players_); }
ea::vector<Enemy*> WorldRegistry::GetEnemies() { return SnapshotLive(enemies_); }
ea::vector<AutoTurret*> WorldRegistry::GetAutoTurrets() { return SnapshotLive(autoTurrets_); }
ea::vector<Turret*> WorldRegistry::GetTurrets() { return SnapshotLive(turrets_); }
ea::vector<LaunchPad*> WorldRegistry::GetLaunchPads() { return SnapshotLive(launchPads_); }
ea::vector<HealingBeacon*> WorldRegistry::GetHealingBeacons() { return SnapshotLive(healingBeacons_); }
ea::vector<Outpost*> WorldRegistry::GetOutposts() { return SnapshotLive(outposts_); }
ea::vector<Structure*> WorldRegistry::GetStructures() { return SnapshotLive(structures_); }
ea::vector<LoadoutStation*> WorldRegistry::GetLoadoutStations() { return SnapshotLive(loadoutStations_); }
ea::vector<WeaponDrop*> WorldRegistry::GetWeaponDrops() { return SnapshotLive(weaponDrops_); }
ea::vector<CarriedLootDrop*> WorldRegistry::GetCarriedLootDrops() { return SnapshotLive(carriedLootDrops_); }

void WorldRegistry::SetGridRateMultiplier(float mult)
{
    gridRateMultiplier_ = Clamp(mult, 0.1f, 2.0f);
}

}
