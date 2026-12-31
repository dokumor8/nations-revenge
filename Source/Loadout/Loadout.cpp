#include "Loadout/Loadout.h"

#include <Urho3D/Core/Context.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

#include "Combat/CombatTuning.h"
#include "Combat/Health.h"
#include "Movement/PlayerController.h"
#include "World/WorldRegistry.h"

namespace Nr
{

namespace
{

/// The armour table. One row per class, and the only place these numbers exist.
const ArmorStats armorTable[] = {
    { "Pathfinder", "Scout", 160.0f, 1.15f, 1.15f, 1.20f, 1.00f },
    { "Assault", "Frontline", 200.0f, 1.00f, 1.00f, 1.00f, 1.00f },
    { "Engineer", "Siege/Repair", 300.0f, 0.92f, 1.05f, 0.90f, 1.50f },
};

struct PresetEntry
{
    const char* name_;
    ArmorClass armor_;
    PackType pack_;
    /// Functions rather than values: a WeaponDesc holds strings, which would make this table a
    /// static-initialisation problem for no gain over calling for one when it is needed.
    WeaponDesc (*primary_)();
    WeaponDesc (*secondary_)();
};

/// The ready-made loadouts, including the three named class presets ("pathfinder", "assault",
/// "engineer") and legacy aliases ("light-raider", "medium-trooper", "medium-marksman",
/// "heavy-assault") used by level JSONs.
const PresetEntry presetTable[] = {
    { "pathfinder", ArmorClass::Pathfinder, PackType::Energy, &CombatTuning::Spinfusor,
        &CombatTuning::Chaingun },
    { "assault", ArmorClass::Assault, PackType::Repair, &CombatTuning::Spinfusor,
        &CombatTuning::Chaingun },
    { "engineer", ArmorClass::Engineer, PackType::Shield, &CombatTuning::Spinfusor,
        &CombatTuning::GrenadeLauncher },
    { "light-raider", ArmorClass::Pathfinder, PackType::Energy, &CombatTuning::Spinfusor,
        &CombatTuning::Chaingun },
    { "medium-trooper", ArmorClass::Assault, PackType::Repair, &CombatTuning::Spinfusor,
        &CombatTuning::Chaingun },
    { "medium-marksman", ArmorClass::Assault, PackType::Energy, &CombatTuning::LaserRifle,
        &CombatTuning::Chaingun },
    { "heavy-assault", ArmorClass::Engineer, PackType::Shield, &CombatTuning::Spinfusor,
        &CombatTuning::GrenadeLauncher },
};

/// Every weapon in the game, in menu order. The one list of them: the roster is what a loadout menu
/// iterates, so a weapon added to CombatTuning.h becomes a row on that screen by being added here,
/// and every caller keeps working untouched.
WeaponDesc (*const weaponRoster[])() = {
    &CombatTuning::Spinfusor,
    &CombatTuning::Chaingun,
    &CombatTuning::GrenadeLauncher,
    &CombatTuning::LaserRifle,
    &CombatTuning::HeavySpinfusor,
    &CombatTuning::StormChaingun,
    &CombatTuning::RailLaser,
};

/// The player is the one node carrying a PlayerController: a station is level geometry and must not
/// need a callback from whoever spawned the player.
Node* FindPlayerNode(Scene* scene)
{
    return WorldRegistry::FindPlayerNode(scene);
}

}

const ArmorStats& Loadout::GetArmorStats(ArmorClass armor)
{
    // Clamped rather than indexed with whatever the enum holds: this value comes from a level file or
    // a menu eventually, and reading past the end of a table is not a failure mode worth leaving in.
    const unsigned index = Min(static_cast<unsigned>(armor), 2u);
    return armorTable[index];
}

bool Loadout::FromPreset(const ea::string& name, Loadout& result)
{
    for (const PresetEntry& entry : presetTable)
    {
        if (name != entry.name_)
            continue;

        result.armor_ = entry.armor_;
        result.pack_ = entry.pack_;
        result.primary_ = entry.primary_();
        result.secondary_ = entry.secondary_();
        return true;
    }

    URHO3D_LOGWARNING("Unknown loadout preset '{}'", name.c_str());
    return false;
}

ea::vector<ea::string> Loadout::GetPresetNames()
{
    ea::vector<ea::string> names;
    for (const PresetEntry& entry : presetTable)
        names.push_back(entry.name_);
    return names;
}

ea::vector<WeaponDesc> Loadout::GetAllWeapons()
{
    ea::vector<WeaponDesc> weapons;
    weapons.reserve(sizeof(weaponRoster) / sizeof(weaponRoster[0]));

    // Built by calling each weapon's factory rather than by copying static values: a WeaponDesc holds
    // strings, and a static table of them is the initialisation order problem this file already
    // avoids for the presets.
    for (WeaponDesc (*factory)() : weaponRoster)
        weapons.push_back(factory());

    return weapons;
}

ea::string Loadout::GetBlueprintForWeapon(const ea::string& name)
{
    if (name == "Heavy Spinfusor")
        return "WeaponHeavySpinfusor";
    if (name == "Storm Chaingun")
        return "WeaponStormChaingun";
    if (name == "Rail Laser")
        return "WeaponRailLaser";
    return {};
}

LoadoutStation::LoadoutStation(Context* context)
    : LogicComponent(context)
{
    SetUpdateEventMask(USE_UPDATE);
}

void LoadoutStation::RegisterObject(Context* context)
{
    context->AddFactoryReflection<LoadoutStation>("Component/Nr/LoadoutStation");
}

void LoadoutStation::OnSceneSet(Scene* previousScene, Scene* scene)
{
    LogicComponent::OnSceneSet(previousScene, scene);
    if (auto* reg = WorldRegistry::Get(previousScene))
        reg->UnregisterLoadoutStation(this);
    if (auto* reg = WorldRegistry::GetOrCreate(scene))
        reg->RegisterLoadoutStation(this);
}

bool LoadoutStation::Contains(const Vector3& position) const
{
    if (!node_)
        return false;

    return (position - node_->GetWorldPosition()).LengthSquared() <= radius_ * radius_;
}

void LoadoutStation::Update(float timeStep)
{
    // The player is looked up every frame rather than cached, because the interface gives this
    // component nowhere to keep a pointer and a scan over one scene's nodes is nothing next to a
    // physics step.
    Node* player = FindPlayerNode(node_ ? node_->GetScene() : nullptr);
    playerInRange_ = player && Contains(player->GetWorldPosition());
}

}
