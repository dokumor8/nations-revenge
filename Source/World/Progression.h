//
// Run-scoped economy and tech progression: Credits (Gold) and Blueprint/Module unlocks.
//
// Credits and Blueprints are split into Banked/Activated (usable at Home Base stations and turret
// sockets) vs Carried (looted in the field, dropped on Recall/field-death, and auto-banked upon
// returning inside the Home Base banking zone).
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

struct CreditBucket
{
    int sourceOutpostIndex_{-1};
    int amount_{0};
};

struct CarriedBlueprint
{
    BlueprintId id_{BlueprintId::TurretPulse};
    int sourceOutpostIndex_{-1};
};

class Progression : public Object
{
    URHO3D_OBJECT(Progression, Object);

public:
    static constexpr int StartingCredits = 200;
    static constexpr size_t Count = static_cast<size_t>(BlueprintId::Count);

    explicit Progression(Context* context);

    /// Reset to mission start: 200 banked Cr, empty carried loot, TurretPulse activated, Pulse selected.
    void Reset();

    // ---- Credits -------------------------------------------------------------------------------

    /// Spendable banked credits (preserves existing spenders on banked funds).
    int GetCredits() const { return GetBankedCredits(); }
    int GetBankedCredits() const { return bankedCredits_; }
    int GetCarriedCredits() const;
    int GetTotalCredits() const { return GetBankedCredits() + GetCarriedCredits(); }

    void AddBankedCredits(int amount);
    void AddCarriedCredits(int amount, int sourceOutpostIndex = -1);
    /// Compatibility route: adds carried credits tagged with sourceOutpostIndex = -1.
    void AddCredits(int amount);

    bool CanAfford(int cost) const { return cost >= 0 && bankedCredits_ >= cost; }
    bool SpendCredits(int cost);

    // ---- Blueprints & Modules ------------------------------------------------------------------

    /// Immediately activate a blueprint (for QA F7, Home Base banking, and unit tests).
    bool Unlock(BlueprintId id);
    bool IsUnlocked(BlueprintId id) const;
    bool IsCarried(BlueprintId id) const;
    bool HasBlueprint(BlueprintId id) const { return IsUnlocked(id) || IsCarried(id); }

    int GetUnlockedCount() const;
    int GetCarriedBlueprintCount() const { return static_cast<int>(carriedBlueprints_.size()); }
    const ea::vector<CarriedBlueprint>& GetCarriedBlueprints() const { return carriedBlueprints_; }
    static constexpr int GetTotalCount() { return static_cast<int>(BlueprintId::Count); }

    /// Immediately unlock a remaining locked blueprint matching `category` and `tier`.
    bool UnlockForOutpost(RewardCategory category, int tier, unsigned seed,
        BlueprintId* outUnlocked = nullptr, ea::string* outLabel = nullptr);

    /// Carry a blueprint looted in the field (not active until banked at Home Base).
    bool CarryBlueprint(BlueprintId id, int sourceOutpostIndex = -1);

    /// Deterministically pick and carry a remaining blueprint matching `category` and `tier`,
    /// excluding any already owned/carried or marked in `excludedMask` (e.g. active ground drops).
    bool CarryBlueprintForOutpost(RewardCategory category, int tier, unsigned seed,
        int sourceOutpostIndex, const ea::array<bool, Count>* excludedMask,
        BlueprintId* outId = nullptr, ea::string* outLabel = nullptr);

    /// Unlock the next locked blueprint in deterministic order (for QA F7).
    bool UnlockNextLocked(BlueprintId* outUnlocked = nullptr, ea::string* outLabel = nullptr);

    /// Check whether a weapon name from Loadout::GetAllWeapons() is usable in StationMenu.
    bool IsWeaponUnlocked(const ea::string& weaponName) const;

    // ---- Carried Loot Risk / Banking -----------------------------------------------------------

    bool HasCarriedLoot() const { return GetCarriedCredits() > 0 || !carriedBlueprints_.empty(); }
    void BankCarried(int* outCredits = nullptr, ea::vector<BlueprintId>* outBlueprints = nullptr);
    void TakeCarriedLoot(ea::vector<CreditBucket>& outBuckets,
        ea::vector<CarriedBlueprint>& outBlueprints);
    void RestoreCarriedLoot(const ea::vector<CreditBucket>& buckets,
        const ea::vector<CarriedBlueprint>& blueprints);

    // ---- Turret Selection & Costs --------------------------------------------------------------

    TurretKind GetSelectedTurret() const { return selectedTurret_; }
    bool SetSelectedTurret(TurretKind kind);
    /// Cycle among unlocked TurretKinds (Pulse -> Flak -> Rail -> Pulse).
    TurretKind CycleSelectedTurret();

    static BlueprintId BlueprintForTurret(TurretKind kind);
    static int GetTurretBuildCost(TurretKind kind);
    static int GetTurretUpgradeCost(int currentTier);
    static int GetLaunchPadUpgradeCost(int currentTier);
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
    bool PickCandidateForOutpost(RewardCategory category, int tier, unsigned seed,
        const ea::array<bool, Count>* excludedMask, BlueprintId& outChosen) const;

    int bankedCredits_{StartingCredits};
    ea::vector<CreditBucket> carriedBuckets_;
    ea::array<bool, Count> activated_{};
    ea::vector<CarriedBlueprint> carriedBlueprints_;
    TurretKind selectedTurret_{TurretKind::Pulse};
};

}
