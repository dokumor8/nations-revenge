//
// Hit points for anything that can be shot.
//
#pragma once

#include <EASTL/functional.h>

#include <Urho3D/Core/Object.h>
#include <Urho3D/Scene/LogicComponent.h>

namespace Nr
{

using namespace Urho3D;

/// Raised when a Health reaches zero. Sender is the component; P_NODE is the dead node and
/// P_KILLER the node that landed the blow (may be null).
URHO3D_EVENT(E_HEALTH_DESTROYED, HealthDestroyed)
{
    URHO3D_PARAM(P_NODE, Node);       // Node*
    URHO3D_PARAM(P_KILLER, Killer);   // Node*
}

/// Attach to any node that can take damage. Damage is a plain number; what reduces it (a weapon, a
/// fall, a turret) does not matter here.
class Health : public LogicComponent
{
    URHO3D_OBJECT(Health, LogicComponent);

public:
    explicit Health(Context* context);
    static void RegisterObject(Context* context);

    void SetMax(float maximum, bool refill = true);
    void SetMaxHealth(float maximum, bool preserveFraction = false);
    float GetMax() const { return maximum_; }
    float GetCurrent() const { return current_; }
    float GetFraction() const { return maximum_ > 0.0f ? current_ / maximum_ : 0.0f; }
    bool IsAlive() const { return current_ > 0.0f; }

    void SetInvulnerable(bool invulnerable) { invulnerable_ = invulnerable; }
    bool IsInvulnerable() const { return invulnerable_; }
    void SetSpawnProtection(float seconds);
    float GetSpawnProtectionRemaining() const { return spawnProtectionRemaining_; }
    bool IsProtected() const { return invulnerable_ || spawnProtectionRemaining_ > 0.0f; }
    /// Healing still owed to this unit. AddHealing hands out healing cap; Update converts it into
    /// real health at Tuning::HealingPerSecond.
    float GetHealingPool() const { return healingPool_; }

    /// Apply damage. Returns true if this blow was the one that killed it, so callers can react
    /// exactly once.
    bool ApplyDamage(float amount, Node* source = nullptr);
    void Heal(float amount);
    /// Queue healing: adds up to `amount` healing cap, clamped so nothing is banked above full
    /// health. It is healed over time by Update, never instantly.
    void AddHealing(float amount);

    /// Called on death, in addition to the event. Handy for one-off wiring without a subscriber.
    void SetOnDeath(ea::function<void(Node* node, Node* killer)> callback) { onDeath_ = ea::move(callback); }

    void Update(float timeStep) override;

private:
    float maximum_{100.0f};
    float current_{100.0f};
    float healingPool_{};
    bool invulnerable_{};
    float spawnProtectionRemaining_{};
    ea::function<void(Node*, Node*)> onDeath_;
};

}
