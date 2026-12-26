#include "Combat/Health.h"

#include <Urho3D/Core/Context.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Scene/Node.h>

#include "Core/Tuning.h"

namespace Nr
{

Health::Health(Context* context)
    : LogicComponent(context)
{
    // Ticked every frame: the only per-frame work is turning a pending healing cap into health.
    SetUpdateEventMask(USE_UPDATE);
}

void Health::Update(float timeStep)
{
    if (timeStep > 0.0f && spawnProtectionRemaining_ > 0.0f)
        spawnProtectionRemaining_ = Max(0.0f, spawnProtectionRemaining_ - timeStep);

    if (!IsAlive() || healingPool_ <= 0.0f || current_ >= maximum_ || timeStep <= 0.0f)
        return;

    const float amount = Min(Min(healingPool_, maximum_ - current_), Tuning::HealingPerSecond * timeStep);
    current_ += amount;
    healingPool_ = Max(0.0f, healingPool_ - amount);
}

void Health::SetSpawnProtection(float seconds)
{
    spawnProtectionRemaining_ = Max(0.0f, seconds);
}

void Health::AddHealing(float amount)
{
    if (!IsAlive() || amount <= 0.0f)
        return;

    const float room = Max(0.0f, maximum_ - current_);
    const float added = Min(amount, room - healingPool_);
    if (added <= 0.0f)
        return;

    healingPool_ = Min(healingPool_ + amount, room);
    URHO3D_LOGINFO("Health: +{:.0f} healing cap ({:.0f} / {:.0f} hp, {:.0f} pending)", added, current_, maximum_,
        healingPool_);
}

void Health::RegisterObject(Context* context)
{
    context->AddFactoryReflection<Health>("Component/Nr/Health");
}

void Health::SetMax(float maximum, bool refill)
{
    maximum_ = Max(maximum, 0.0f);
    // Raising the ceiling above a wounded thing should not heal it, which is why refill is separate
    // from the value: a loadout station refills, a debuff does not.
    current_ = refill ? maximum_ : Min(current_, maximum_);
    // Never more healing owed than the room left under the (possibly new) ceiling.
    healingPool_ = refill ? 0.0f : Clamp(healingPool_, 0.0f, Max(0.0f, maximum_ - current_));
}

void Health::SetMaxHealth(float maximum, bool preserveFraction)
{
    const float prevMax = maximum_;
    maximum_ = Max(maximum, 0.0f);
    if (preserveFraction && prevMax > 0.0f)
        current_ = Clamp(current_ * (maximum_ / prevMax), 0.0f, maximum_);
    else
        current_ = Min(current_, maximum_);
    healingPool_ = Clamp(healingPool_, 0.0f, Max(0.0f, maximum_ - current_));
}

bool Health::ApplyDamage(float amount, Node* source)
{
    // Two things are deliberate here. Damage that is already dead does nothing at all, so a corpse
    // cannot be killed twice and a splash that catches it is a no-op. And the killing blow is the
    // only path to current_ == 0, so the event and the callback below can only ever run once.
    if (!IsAlive() || amount <= 0.0f || IsProtected())
        return false;

    current_ = Max(0.0f, current_ - amount);
    if (current_ > 0.0f)
        return false;

    healingPool_ = 0.0f;

    Node* node = GetNode();
    const ea::function<void(Node*, Node*)> callback = onDeath_;

    using namespace HealthDestroyed;
    VariantMap& eventData = GetEventDataMap();
    eventData[P_NODE] = node;
    eventData[P_KILLER] = source;
    SendEvent(E_HEALTH_DESTROYED, eventData);

    // The event is allowed to delete the node (an enemy that despawns on death, a wreck cleaned up
    // on the spot), so the callback only runs if the node outlived it. A weak pointer is what makes
    // that check possible without guessing at what a subscriber did.
    WeakPtr<Node> guard(node);
    if (callback && guard)
        callback(guard, source);

    return true;
}

void Health::Heal(float amount)
{
    // Healing a corpse is not resurrection: dead is dead, and a station that repaired a dead player
    // would be a bug wearing a feature's clothes.
    if (!IsAlive() || amount <= 0.0f)
        return;

    current_ = Min(maximum_, current_ + amount);
}

}
