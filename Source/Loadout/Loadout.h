//
// Loadouts: what the player carries, and the stations where they change it.
//
#pragma once

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Urho3D/Core/Object.h>
#include <Urho3D/Scene/LogicComponent.h>

#include "Combat/Weapon.h"

namespace Nr
{

using namespace Urho3D;

/// The three armour classes. Everything here is a multiplier or an absolute so that tuning stays
/// data: Pathfinder is fast and agile, Assault is balanced frontline, Engineer is armoured siege/repair.
enum class ArmorClass
{
    Pathfinder,
    Assault,
    Engineer,
};

/// The one support item the player carries, alongside two weapons.
enum class PackType
{
    None,
    /// Bigger tank and faster refill: the movement answer.
    Energy,
    /// Absorbs damage while it lasts by burning fuel: the assault answer.
    Shield,
    /// Repairs structures and yourself: the sustain answer.
    Repair,
};

struct ArmorStats
{
    ea::string name_;
    const char* roleTag_{};
    float maxHealth_{100.0f};
    float walkSpeedScale_{1.0f};
    float energyScale_{1.0f};
    float energyRegenScale_{1.0f};
    float repairRateScale_{1.0f};
};

/// The full choice made at a station.
struct Loadout
{
    ArmorClass armor_{ArmorClass::Assault};
    WeaponDesc primary_;
    WeaponDesc secondary_;
    PackType pack_{PackType::None};

    /// The stats for an armour class. Data lives in one table, not scattered through the code.
    static const ArmorStats& GetArmorStats(ArmorClass armor);

    /// Build one of the game's ready-made loadouts by name, for example "light-raider" or
    /// "heavy-assault". Returns false if the name is unknown.
    static bool FromPreset(const ea::string& name, Loadout& result);
    /// Names of every preset, for a menu or a debug listing.
    static ea::vector<ea::string> GetPresetNames();

    /// Every weapon in the game, in the order a station menu should offer them.
    ///
    /// The game's weapon roster is one table in Loadout.cpp, next to the presets. This is what a menu
    /// iterates, so a weapon added to CombatTuning.h is a row on the screen by being added to that
    /// table and nowhere else: nothing that displays a weapon names one.
    static ea::vector<WeaponDesc> GetAllWeapons();
    static ea::vector<WeaponDesc> GetWeaponRoster() { return GetAllWeapons(); }

    /// Returns the blueprint key required to unlock an upgraded weapon, or empty string for
    /// starting/base weapons.
    static ea::string GetBlueprintForWeapon(const ea::string& name);
};

/// A place in the level where a loadout can be taken. Physical by design: the player stands in it
/// and presses a key, which is why it is an object in the world rather than a menu.
class LoadoutStation : public LogicComponent
{
    URHO3D_OBJECT(LoadoutStation, LogicComponent);

public:
    explicit LoadoutStation(Context* context);
    static void RegisterObject(Context* context);

    void SetPresetName(const ea::string& name) { presetName_ = name; }
    const ea::string& GetPresetName() const { return presetName_; }

    /// Locked stations exist but cannot be used until something unlocks them, which is how a
    /// captured milestone turns into a save point and a new answer in one action.
    void SetLocked(bool locked) { locked_ = locked; }
    bool IsLocked() const { return locked_; }
    void SetRadius(float radius) { radius_ = radius; }

    /// True when the player is standing inside and the station is usable.
    bool IsPlayerInRange() const { return playerInRange_; }
    /// True if the given node is inside the radius.
    bool Contains(const Vector3& position) const;

    void Update(float timeStep) override;

protected:
    void OnSceneSet(Scene* previousScene, Scene* scene) override;

private:
    ea::string presetName_;
    bool locked_{};
    float radius_{3.5f};
    /// Set by Update() from the radius test against the player.
    bool playerInRange_{};
};

}
