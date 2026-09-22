#include <Urho3D/Scene/LogicComponent.h>
#include <Urho3D/Scene/Node.h>

#include "Loadout/Loadout.h"

#include <Urho3D/Core/Context.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Scene/Scene.h>

#include "Combat/CombatTuning.h"
#include "Combat/Health.h"

namespace Nr
{

namespace
{

/// The armour table. One row per class, and the only place these numbers exist.
///
/// The two energy columns and the movement column are part of the armour decision and live here for
/// that reason, but M2 consumes none of them: applying them means reaching into the movement model,
/// which is frozen and tuned against the metrics harness. Health is the one that is wired up now,
/// because it is the one combat can act on today.
const ArmorStats armorTable[] = {
    { "light", 90.0f, 1.12f, 0.90f, 1.15f },
    { "medium", 120.0f, 1.00f, 1.00f, 1.00f },
    { "heavy", 175.0f, 0.90f, 1.15f, 0.85f },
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

/// The ready-made loadouts. Four of them, one per way to play across the three armour classes: a
/// fast disc-fighter, the default medium trooper with a disc and a chaingun, a mid-weight who picks
/// people off, and a heavy who can do both badly and survive doing it. The default carries the
/// spinfusor because it is the signature weapon and the one the movement is built around.
const PresetEntry presetTable[] = {
    { "light-raider", ArmorClass::Light, PackType::Energy, &CombatTuning::Spinfusor,
        &CombatTuning::Chaingun },
    { "medium-trooper", ArmorClass::Medium, PackType::Repair, &CombatTuning::Spinfusor,
        &CombatTuning::Chaingun },
    { "medium-marksman", ArmorClass::Medium, PackType::Energy, &CombatTuning::LaserRifle,
        &CombatTuning::Chaingun },
    { "heavy-assault", ArmorClass::Heavy, PackType::Shield, &CombatTuning::Spinfusor,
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
};

/// The player is whatever node carries a weapon holder: a station is level geometry and must not
/// need a callback from whoever spawned the player.
Node* FindPlayerNode(Scene* scene)
{
    if (!scene)
        return nullptr;

    ea::vector<Node*> holders;
    scene->GetChildrenWithComponent(holders, WeaponHolder::GetTypeStatic(), true);
    return holders.empty() ? nullptr : holders.front();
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

LoadoutStation::LoadoutStation(Context* context)
    : LogicComponent(context)
{
    SetUpdateEventMask(USE_UPDATE);
}

void LoadoutStation::RegisterObject(Context* context)
{
    context->AddFactoryReflection<LoadoutStation>("Component/Nr/LoadoutStation");
}

bool LoadoutStation::Contains(const Vector3& position) const
{
    if (!node_)
        return false;

    return (position - node_->GetWorldPosition()).LengthSquared() <= radius_ * radius_;
}

bool LoadoutStation::ApplyTo(WeaponHolder* holder, Node* playerNode) const
{
    // Range is deliberately not checked here: the caller knows whether the player is standing in the
    // station (IsPlayerInRange), and a station placed by a script or a test should be usable without
    // walking to it first.
    if (locked_ || !holder)
        return false;

    Loadout loadout;
    if (!Loadout::FromPreset(presetName_, loadout))
        return false;

    holder->SetWeapon(0, loadout.primary_);
    holder->SetWeapon(1, loadout.secondary_);
    holder->SelectSlot(0);

    // Fresh weapons make the station a resupply as well as a choice: a new weapon starts with a full
    // magazine, so standing in the station is never a downgrade.
    if (playerNode)
    {
        if (auto* health = playerNode->GetComponent<Health>())
            health->SetMax(Loadout::GetArmorStats(loadout.armor_).maxHealth_, true);
    }

    return true;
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
