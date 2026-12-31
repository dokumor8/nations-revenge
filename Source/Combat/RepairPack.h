//
// The repair pack: the player's support ability.
//
// Always carried, not chosen. Pressing the key starts a ten second repair field around the player
// that heals every structure in range to full over its own duration, then the pack is down for ten
// seconds. Its numbers live here rather than in CombatTuning.h because nothing else uses them, and
// four constants do not need a table.
//
#pragma once

#include <Urho3D/Scene/LogicComponent.h>

namespace Nr
{

using namespace Urho3D;

class RepairPack : public LogicComponent
{
    URHO3D_OBJECT(RepairPack, LogicComponent);

public:
    explicit RepairPack(Context* context);
    static void RegisterObject(Context* context);

    void Update(float timeStep) override;

    /// Ask for the pack to run. Ignored while it is running or cooling down.
    void SetRequested(bool requested) { requested_ = requested; }
    /// Scale the repair healing rate (e.g. 1.5x for Engineer armour).
    void SetRepairMultiplier(float scale) { repairMultiplier_ = Max(0.1f, scale); }
    float GetRepairMultiplier() const { return repairMultiplier_; }

    bool IsActive() const { return activeTimer_ > 0.0f; }
    /// True when the pack can be started right now.
    bool IsReady() const { return activeTimer_ <= 0.0f && cooldownTimer_ <= 0.0f; }
    /// Seconds left in the current burn, for the HUD.
    float GetActiveRemaining() const { return activeTimer_; }
    /// Seconds left before the pack can run again.
    float GetCooldownRemaining() const { return cooldownTimer_; }
    /// Structures inside the field right now, whether or not they needed healing.
    int GetStructuresInRange() const { return structuresInRange_; }

    /// Seconds the field runs for, and heals 100% of a structure's maximum health across.
    static constexpr float Duration = 10.0f;
    /// Seconds before it can run again.
    static constexpr float Cooldown = 10.0f;
    /// Radius of the field in metres. Generous: standing in the hall should cover the generator.
    static constexpr float Radius = 22.0f;

private:
    void HealNearby(float timeStep);

    bool requested_{};
    float activeTimer_{};
    float cooldownTimer_{};
    float repairMultiplier_{1.0f};
    int structuresInRange_{};
};

}

