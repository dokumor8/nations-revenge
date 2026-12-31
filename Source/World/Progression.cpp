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
    bankedCredits_ = StartingCredits;
    carriedBuckets_.clear();
    activated_.fill(false);
    activated_[static_cast<size_t>(BlueprintId::TurretPulse)] = true;
    carriedBlueprints_.clear();
    selectedTurret_ = TurretKind::Pulse;
}

int Progression::GetCarriedCredits() const
{
    int sum = 0;
    for (const CreditBucket& bucket : carriedBuckets_)
        sum += bucket.amount_;
    return sum;
}

void Progression::AddBankedCredits(int amount)
{
    if (amount <= 0)
        return;
    bankedCredits_ += amount;
}

void Progression::AddCarriedCredits(int amount, int sourceOutpostIndex)
{
    if (amount <= 0)
        return;

    for (CreditBucket& bucket : carriedBuckets_)
    {
        if (bucket.sourceOutpostIndex_ == sourceOutpostIndex)
        {
            bucket.amount_ += amount;
            return;
        }
    }
    carriedBuckets_.push_back(CreditBucket{ sourceOutpostIndex, amount });
}

void Progression::AddCredits(int amount)
{
    AddCarriedCredits(amount, -1);
}

bool Progression::SpendCredits(int cost)
{
    if (cost < 0 || bankedCredits_ < cost)
        return false;
    bankedCredits_ -= cost;
    return true;
}

bool Progression::Unlock(BlueprintId id)
{
    const size_t idx = static_cast<size_t>(id);
    if (idx >= activated_.size())
        return false;

    for (unsigned i = 0; i < carriedBlueprints_.size();)
    {
        if (carriedBlueprints_[i].id_ == id)
        {
            carriedBlueprints_[i] = carriedBlueprints_.back();
            carriedBlueprints_.pop_back();
            continue;
        }
        ++i;
    }

    if (activated_[idx])
        return false;
    activated_[idx] = true;
    URHO3D_LOGINFO("Progression: unlocked blueprint '{}'", GetBlueprintName(id));
    return true;
}

bool Progression::IsUnlocked(BlueprintId id) const
{
    const size_t idx = static_cast<size_t>(id);
    return idx < activated_.size() && activated_[idx];
}

bool Progression::IsCarried(BlueprintId id) const
{
    for (const CarriedBlueprint& bp : carriedBlueprints_)
    {
        if (bp.id_ == id)
            return true;
    }
    return false;
}

int Progression::GetUnlockedCount() const
{
    int count = 0;
    for (bool flag : activated_)
    {
        if (flag)
            ++count;
    }
    return count;
}

bool Progression::PickCandidateForOutpost(RewardCategory category, int tier, unsigned seed,
    const ea::array<bool, Count>* excludedMask, BlueprintId& outChosen) const
{
    const auto isEligible = [this, excludedMask](BlueprintId id) -> bool
    {
        const size_t idx = static_cast<size_t>(id);
        if (idx >= Count || HasBlueprint(id))
            return false;
        if (excludedMask && (*excludedMask)[idx])
            return false;
        return true;
    };

    ea::vector<BlueprintId> pool;
    switch (category)
    {
    case RewardCategory::TurretBlueprint:
        if (tier <= 1)
        {
            if (isEligible(BlueprintId::TurretFlak))
                pool.push_back(BlueprintId::TurretFlak);
            else if (isEligible(BlueprintId::TurretRail))
                pool.push_back(BlueprintId::TurretRail);
        }
        else
        {
            if (isEligible(BlueprintId::TurretFlak))
                pool.push_back(BlueprintId::TurretFlak);
            if (isEligible(BlueprintId::TurretRail))
                pool.push_back(BlueprintId::TurretRail);
        }
        break;

    case RewardCategory::SupportModule:
        if (isEligible(BlueprintId::HealingBeacon))
            pool.push_back(BlueprintId::HealingBeacon);
        break;

    case RewardCategory::WeaponsVault:
        if (isEligible(BlueprintId::WeaponHeavySpinfusor))
            pool.push_back(BlueprintId::WeaponHeavySpinfusor);
        if (isEligible(BlueprintId::WeaponStormChaingun))
            pool.push_back(BlueprintId::WeaponStormChaingun);
        if (isEligible(BlueprintId::WeaponRailLaser))
            pool.push_back(BlueprintId::WeaponRailLaser);
        break;

    case RewardCategory::SuitLab:
        if (isEligible(BlueprintId::SuitEnergyCore))
            pool.push_back(BlueprintId::SuitEnergyCore);
        if (isEligible(BlueprintId::SuitReinforcedPlating))
            pool.push_back(BlueprintId::SuitReinforcedPlating);
        break;
    }

    if (pool.empty())
        return false;

    const unsigned mixed = seed != 0u ? MixSeed(seed) : static_cast<unsigned>(Rand());
    outChosen = pool[mixed % pool.size()];
    return true;
}

bool Progression::UnlockForOutpost(RewardCategory category, int tier, unsigned seed,
    BlueprintId* outUnlocked, ea::string* outLabel)
{
    BlueprintId chosen = BlueprintId::TurretPulse;
    if (!PickCandidateForOutpost(category, tier, seed, nullptr, chosen))
        return false;

    Unlock(chosen);
    if (outUnlocked)
        *outUnlocked = chosen;
    if (outLabel)
        *outLabel = GetBlueprintName(chosen);
    return true;
}

bool Progression::CarryBlueprint(BlueprintId id, int sourceOutpostIndex)
{
    const size_t idx = static_cast<size_t>(id);
    if (idx >= Count || HasBlueprint(id))
        return false;

    carriedBlueprints_.push_back(CarriedBlueprint{ id, sourceOutpostIndex });
    URHO3D_LOGINFO("Progression: carried blueprint '{}' (outpost {})", GetBlueprintName(id),
        sourceOutpostIndex);
    return true;
}

bool Progression::CarryBlueprintForOutpost(RewardCategory category, int tier, unsigned seed,
    int sourceOutpostIndex, const ea::array<bool, Count>* excludedMask,
    BlueprintId* outId, ea::string* outLabel)
{
    BlueprintId chosen = BlueprintId::TurretPulse;
    if (!PickCandidateForOutpost(category, tier, seed, excludedMask, chosen))
        return false;

    if (!CarryBlueprint(chosen, sourceOutpostIndex))
        return false;

    if (outId)
        *outId = chosen;
    if (outLabel)
        *outLabel = GetBlueprintName(chosen);
    return true;
}

bool Progression::UnlockNextLocked(BlueprintId* outUnlocked, ea::string* outLabel)
{
    for (size_t i = 0; i < activated_.size(); ++i)
    {
        if (!activated_[i])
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

void Progression::BankCarried(int* outCredits, ea::vector<BlueprintId>* outBlueprints)
{
    const int creditsBanked = GetCarriedCredits();
    if (creditsBanked > 0)
        bankedCredits_ += creditsBanked;
    carriedBuckets_.clear();

    if (outCredits)
        *outCredits = creditsBanked;

    if (outBlueprints)
        outBlueprints->clear();

    ea::vector<CarriedBlueprint> pending = ea::move(carriedBlueprints_);
    carriedBlueprints_.clear();
    for (const CarriedBlueprint& bp : pending)
    {
        if (Unlock(bp.id_) && outBlueprints)
            outBlueprints->push_back(bp.id_);
    }
}

void Progression::TakeCarriedLoot(ea::vector<CreditBucket>& outBuckets,
    ea::vector<CarriedBlueprint>& outBlueprints)
{
    outBuckets = ea::move(carriedBuckets_);
    carriedBuckets_.clear();
    outBlueprints = ea::move(carriedBlueprints_);
    carriedBlueprints_.clear();
}

void Progression::RestoreCarriedLoot(const ea::vector<CreditBucket>& buckets,
    const ea::vector<CarriedBlueprint>& blueprints)
{
    for (const CreditBucket& bucket : buckets)
        AddCarriedCredits(bucket.amount_, bucket.sourceOutpostIndex_);

    for (const CarriedBlueprint& bp : blueprints)
    {
        if (!HasBlueprint(bp.id_))
            CarryBlueprint(bp.id_, bp.sourceOutpostIndex_);
    }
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

int Progression::GetLaunchPadUpgradeCost(int currentTier)
{
    if (currentTier == 1)
        return 120;
    if (currentTier == 2)
        return 220;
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
