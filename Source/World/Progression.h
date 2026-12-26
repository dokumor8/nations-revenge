//
// Run-scoped economy and tech progression: Credits (Gold) and Blueprint/Module unlocks.
//
// Credits alone cannot build locked turrets, deploy locked beacons, or equip locked weapons:
// Blueprints must be unlocked by raiding Outposts (or via QA F7) before Credits can spend on them.
//
#pragma once

#include <EASTL/array.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Urho3D/Core/Object.h>

#include "Combat/Weapon.h"
#include "World/LevelDesc.h"

namespace Nr
{

using namespace Urho3D;

enum class BlueprintId
{
    TurretPulse = 0,          ///< Unlocked at start.
    TurretFlak,               ///< Unlocked from TurretBlueprint outposts.
    TurretRail,               ///< Unlocked from Tier 2/3 TurretBlueprint outposts.
    HealingBeacon,            ///< Unlocked from SupportModule outposts.
    WeaponHeavySpinfusor,     ///< Unlocked from WeaponsVault outposts.
    WeaponStormChaingun,      ///< Unlocked from WeaponsVault outposts.
    WeaponRailLaser,          ///< Unlocked from WeaponsVault outposts.
    SuitEnergyCore,           ///< +20% jetpack energy & +15% regen (SuitLab).
    SuitReinforcedPlating,    ///< +50 max HP (SuitLab).
    Count
};

enum class TurretKind
{
    Pulse = 0,
    Flak,
    Rail
};

class Progression : public Object
{
    URHO3D_OBJECT(Progression, Object);

public:
    static constexpr int StartingCredits = 200;

    explicit Progression(Context* context);

    /// Reset to mission start: 200 Cr, TurretPulse unlocked, Pulse selected.
    void Reset();

    // ---- Credits -------------------------------------------------------------------------------

    int GetCredits() const { return credits_; }
    void AddCredits(int amount);
    bool CanAfford(int cost) const { return cost >= 0 && credits_ >= cost; }
    bool SpendCredits(int cost);

    // ---- Blueprints & Modules ------------------------------------------------------------------

    bool Unlock(BlueprintId id);
    bool IsUnlocked(BlueprintId id) const;
    int GetUnlockedCount() const;
    static constexpr int GetTotalCount() { return static_cast<int>(BlueprintId::Count); }

    /// Unlock a remaining locked blueprint matching `category` and `tier` with bounded randomness.
    /// Returns true if a new blueprint was unlocked; false if all candidates in the category were
    /// already unlocked.
    bool UnlockForOutpost(RewardCategory category, int tier, unsigned seed,
        BlueprintId* outUnlocked = nullptr, ea::string* outLabel = nullptr);

    /// Unlock the next locked blueprint in deterministic order (for QA F7).
    bool UnlockNextLocked(BlueprintId* outUnlocked = nullptr, ea::string* outLabel = nullptr);

    /// Check whether a weapon name from Loadout::GetAllWeapons() is usable in StationMenu.
    bool IsWeaponUnlocked(const ea::string& weaponName) const;

    // ---- Turret Selection & Costs --------------------------------------------------------------

    TurretKind GetSelectedTurret() const { return selectedTurret_; }
    bool SetSelectedTurret(TurretKind kind);
    /// Cycle among unlocked TurretKinds (Pulse -> Flak -> Rail -> Pulse).
    TurretKind CycleSelectedTurret();

    static BlueprintId BlueprintForTurret(TurretKind kind);
    static int GetTurretBuildCost(TurretKind kind);
    static int GetTurretUpgradeCost(int currentTier);
    static const char* GetTurretName(TurretKind kind);

    // ---- Passive Suit Module Bonuses -----------------------------------------------------------

    float GetEnergyMultiplier() const;
    float GetRegenMultiplier() const;
    float GetBonusMaxHealth() const;

    // ---- Metadata Helpers ----------------------------------------------------------------------

    static const char* GetBlueprintName(BlueprintId id);
    static RewardCategory GetBlueprintCategory(BlueprintId id);
    static bool GetWeaponDescForBlueprint(BlueprintId id, WeaponDesc& outDesc);

private:
    int credits_{StartingCredits};
    ea::array<bool, static_cast<size_t>(BlueprintId::Count)> unlocked_{};
    TurretKind selectedTurret_{TurretKind::Pulse};
};

}
