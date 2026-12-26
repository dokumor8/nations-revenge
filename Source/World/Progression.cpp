#include "World/Progression.h"

#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/MathDefs.h>

#include "Combat/CombatTuning.h"

namespace Nr
{

namespace
{

unsigned MixSeed(unsigned seed)
{
    unsigned x = seed ^ 0x9e3779b9u;
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

} // namespace

Progression::Progression(Context* context)
    : Object(context)
{
    Reset();
}

void Progression::Reset()
{
    credits_ = StartingCredits;
    unlocked_.fill(false);
    unlocked_[static_cast<size_t>(BlueprintId::TurretPulse)] = true;
    selectedTurret_ = TurretKind::Pulse;
}

void Progression::AddCredits(int amount)
{
    if (amount <= 0)
        return;
    credits_ += amount;
}

bool Progression::SpendCredits(int cost)
{
    if (cost < 0 || credits_ < cost)
        return false;
    credits_ -= cost;
    return true;
}

bool Progression::Unlock(BlueprintId id)
{
    const size_t idx = static_cast<size_t>(id);
    if (idx >= unlocked_.size())
        return false;
    if (unlocked_[idx])
        return false;
    unlocked_[idx] = true;
    URHO3D_LOGINFO("Progression: unlocked blueprint '{}'", GetBlueprintName(id));
    return true;
}

bool Progression::IsUnlocked(BlueprintId id) const
{
    const size_t idx = static_cast<size_t>(id);
    return idx < unlocked_.size() && unlocked_[idx];
}

int Progression::GetUnlockedCount() const
{
    int count = 0;
    for (bool flag : unlocked_)
    {
        if (flag)
            ++count;
    }
    return count;
}

bool Progression::UnlockForOutpost(RewardCategory category, int tier, unsigned seed,
    BlueprintId* outUnlocked, ea::string* outLabel)
{
    ea::vector<BlueprintId> pool;

    switch (category)
    {
    case RewardCategory::TurretBlueprint:
        if (tier <= 1)
        {
            if (!IsUnlocked(BlueprintId::TurretFlak))
                pool.push_back(BlueprintId::TurretFlak);
            else if (!IsUnlocked(BlueprintId::TurretRail))
                pool.push_back(BlueprintId::TurretRail);
        }
        else
        {
            if (!IsUnlocked(BlueprintId::TurretFlak))
                pool.push_back(BlueprintId::TurretFlak);
            if (!IsUnlocked(BlueprintId::TurretRail))
                pool.push_back(BlueprintId::TurretRail);
        }
        break;

    case RewardCategory::SupportModule:
        if (!IsUnlocked(BlueprintId::HealingBeacon))
            pool.push_back(BlueprintId::HealingBeacon);
        break;

    case RewardCategory::WeaponsVault:
        if (!IsUnlocked(BlueprintId::WeaponHeavySpinfusor))
            pool.push_back(BlueprintId::WeaponHeavySpinfusor);
        if (!IsUnlocked(BlueprintId::WeaponStormChaingun))
            pool.push_back(BlueprintId::WeaponStormChaingun);
        if (!IsUnlocked(BlueprintId::WeaponRailLaser))
            pool.push_back(BlueprintId::WeaponRailLaser);
        break;

    case RewardCategory::SuitLab:
        if (!IsUnlocked(BlueprintId::SuitEnergyCore))
            pool.push_back(BlueprintId::SuitEnergyCore);
        if (!IsUnlocked(BlueprintId::SuitReinforcedPlating))
            pool.push_back(BlueprintId::SuitReinforcedPlating);
        break;
    }

    if (pool.empty())
        return false;

    const unsigned mixed = seed != 0u ? MixSeed(seed) : static_cast<unsigned>(Rand());
    const BlueprintId chosen = pool[mixed % pool.size()];
    Unlock(chosen);
    if (outUnlocked)
        *outUnlocked = chosen;
    if (outLabel)
        *outLabel = GetBlueprintName(chosen);
    return true;
}

bool Progression::UnlockNextLocked(BlueprintId* outUnlocked, ea::string* outLabel)
{
    for (size_t i = 0; i < unlocked_.size(); ++i)
    {
        if (!unlocked_[i])
        {
            const auto id = static_cast<BlueprintId>(i);
            Unlock(id);
            if (outUnlocked)
                *outUnlocked = id;
            if (outLabel)
                *outLabel = GetBlueprintName(id);
            return true;
        }
    }
    return false;
}

bool Progression::IsWeaponUnlocked(const ea::string& weaponName) const
{
    if (weaponName == "Heavy Spinfusor")
        return IsUnlocked(BlueprintId::WeaponHeavySpinfusor);
    if (weaponName == "Storm Chaingun")
        return IsUnlocked(BlueprintId::WeaponStormChaingun);
    if (weaponName == "Rail Laser")
        return IsUnlocked(BlueprintId::WeaponRailLaser);
    return true;
}

bool Progression::SetSelectedTurret(TurretKind kind)
{
    if (!IsUnlocked(BlueprintForTurret(kind)))
        return false;
    selectedTurret_ = kind;
    return true;
}

TurretKind Progression::CycleSelectedTurret()
{
    const TurretKind order[3] = { TurretKind::Pulse, TurretKind::Flak, TurretKind::Rail };
    const int currentIdx = static_cast<int>(selectedTurret_);
    for (int step = 1; step <= 3; ++step)
    {
        const TurretKind candidate = order[(currentIdx + step) % 3];
        if (IsUnlocked(BlueprintForTurret(candidate)))
        {
            selectedTurret_ = candidate;
            return selectedTurret_;
        }
    }
    selectedTurret_ = TurretKind::Pulse;
    return selectedTurret_;
}

BlueprintId Progression::BlueprintForTurret(TurretKind kind)
{
    switch (kind)
    {
    case TurretKind::Pulse: return BlueprintId::TurretPulse;
    case TurretKind::Flak: return BlueprintId::TurretFlak;
    case TurretKind::Rail: return BlueprintId::TurretRail;
    }
    return BlueprintId::TurretPulse;
}

int Progression::GetTurretBuildCost(TurretKind kind)
{
    switch (kind)
    {
    case TurretKind::Pulse: return 150;
    case TurretKind::Flak: return 220;
    case TurretKind::Rail: return 260;
    }
    return 150;
}

int Progression::GetTurretUpgradeCost(int currentTier)
{
    if (currentTier == 1)
        return 200;
    if (currentTier == 2)
        return 350;
    return 0;
}

const char* Progression::GetTurretName(TurretKind kind)
{
    switch (kind)
    {
    case TurretKind::Pulse: return "Pulse";
    case TurretKind::Flak: return "Flak";
    case TurretKind::Rail: return "Rail";
    }
    return "Pulse";
}

float Progression::GetEnergyMultiplier() const
{
    return IsUnlocked(BlueprintId::SuitEnergyCore) ? 1.20f : 1.0f;
}

float Progression::GetRegenMultiplier() const
{
    return IsUnlocked(BlueprintId::SuitEnergyCore) ? 1.15f : 1.0f;
}

float Progression::GetBonusMaxHealth() const
{
    return IsUnlocked(BlueprintId::SuitReinforcedPlating) ? 50.0f : 0.0f;
}

const char* Progression::GetBlueprintName(BlueprintId id)
{
    switch (id)
    {
    case BlueprintId::TurretPulse: return "Pulse Auto-Turret";
    case BlueprintId::TurretFlak: return "Flak Auto-Turret";
    case BlueprintId::TurretRail: return "Rail Auto-Turret";
    case BlueprintId::HealingBeacon: return "Healing Beacon";
    case BlueprintId::WeaponHeavySpinfusor: return "Heavy Spinfusor";
    case BlueprintId::WeaponStormChaingun: return "Storm Chaingun";
    case BlueprintId::WeaponRailLaser: return "Rail Laser";
    case BlueprintId::SuitEnergyCore: return "Suit Energy Core";
    case BlueprintId::SuitReinforcedPlating: return "Suit Reinforced Plating";
    case BlueprintId::Count: break;
    }
    return "Unknown";
}

RewardCategory Progression::GetBlueprintCategory(BlueprintId id)
{
    switch (id)
    {
    case BlueprintId::TurretPulse:
    case BlueprintId::TurretFlak:
    case BlueprintId::TurretRail:
        return RewardCategory::TurretBlueprint;
    case BlueprintId::HealingBeacon:
        return RewardCategory::SupportModule;
    case BlueprintId::WeaponHeavySpinfusor:
    case BlueprintId::WeaponStormChaingun:
    case BlueprintId::WeaponRailLaser:
        return RewardCategory::WeaponsVault;
    case BlueprintId::SuitEnergyCore:
    case BlueprintId::SuitReinforcedPlating:
        return RewardCategory::SuitLab;
    case BlueprintId::Count:
        break;
    }
    return RewardCategory::TurretBlueprint;
}

bool Progression::GetWeaponDescForBlueprint(BlueprintId id, WeaponDesc& outDesc)
{
    switch (id)
    {
    case BlueprintId::WeaponHeavySpinfusor:
        outDesc = CombatTuning::HeavySpinfusor();
        return true;
    case BlueprintId::WeaponStormChaingun:
        outDesc = CombatTuning::StormChaingun();
        return true;
    case BlueprintId::WeaponRailLaser:
        outDesc = CombatTuning::RailLaser();
        return true;
    default:
        return false;
    }
}

}
