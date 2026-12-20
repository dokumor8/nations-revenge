#include <Urho3D/Scene/LogicComponent.h>
#include <Urho3D/Scene/Node.h>

#include "Combat/Weapon.h"

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Core/Context.h>
#include <Urho3D/IO/Log.h>

namespace Nr
{

WeaponHolder::WeaponHolder(Context* context)
    : LogicComponent(context)
{
    SetUpdateEventMask(USE_UPDATE);
    // Two slots, always. The interface is "a primary and a secondary", and a fixed size means the
    // HUD can ask for slot 1 without a range check in the middle of a frame.
    slots_.resize(2);
}

void WeaponHolder::RegisterObject(Context* context)
{
    context->AddFactoryReflection<WeaponHolder>("Component/Nr/WeaponHolder");
}

void WeaponHolder::SetWeapon(unsigned slot, const WeaponDesc& desc)
{
    if (slot >= slots_.size())
    {
        URHO3D_LOGWARNING("WeaponHolder has no slot {}", slot);
        return;
    }

    // An empty name clears the slot, which is how a loadout with no secondary is expressed as data.
    if (desc.name_.empty())
    {
        slots_[slot] = nullptr;
        return;
    }

    // Which implementation a desc becomes is decided by its numbers, not by its name: a weapon whose
    // shot travels is a projectile, one whose shot does not is a ray. That is what keeps the roster
    // a table of numbers rather than a table of class names.
    if (desc.projectileSpeed_ > 0.0f)
        slots_[slot] = MakeShared<ProjectileWeapon>(context_, desc);
    else
        slots_[slot] = MakeShared<HitscanWeapon>(context_, desc);
}

void WeaponHolder::SetWeapon(unsigned slot, const WeaponDesc& desc, int ammo)
{
    SetWeapon(slot, desc);
    if (slot < slots_.size() && slots_[slot])
        slots_[slot]->SetAmmo(ammo);
}

void WeaponHolder::ClearWeapons()
{
    for (SharedPtr<Weapon>& weapon : slots_)
        weapon = nullptr;
}

void WeaponHolder::RefillAmmo()
{
    // Every slot, not just the one in hand: a resupply point should not depend on what the player
    // happened to be holding when they stood in it.
    for (const SharedPtr<Weapon>& weapon : slots_)
    {
        if (weapon)
            weapon->RefillAmmo();
    }
}

void WeaponHolder::SelectSlot(unsigned slot)
{
    // Switching to an empty slot is a no-op rather than a state the player can end up in with
    // nothing in their hands and no obvious way back.
    if (slot >= slots_.size() || !slots_[slot])
        return;

    activeSlot_ = slot;
}

Weapon* WeaponHolder::GetWeapon(unsigned slot) const
{
    return slot < slots_.size() ? slots_[slot].Get() : nullptr;
}

void WeaponHolder::Update(float timeStep)
{
    // Every weapon ticks, not just the one in hand: a cooldown that only ran while a weapon was
    // active would make switching a free reset.
    for (const SharedPtr<Weapon>& weapon : slots_)
    {
        if (weapon)
            weapon->Update(timeStep);
    }

    if (!triggerHeld_)
        return;

    Weapon* active = GetWeapon(activeSlot_);
    if (!active)
        return;

    WeaponContext context;
    context.origin_ = aimOrigin_;
    context.direction_ = aimDirection_;
    context.hitMask_ = hitMask_;
    context.owner_ = GetNode();

    // The weapon itself decides whether it is ready; the holder only says the trigger is down, which
    // is what makes a held trigger automatic fire and a slow weapon simply slow.
    active->TryFire(context);
}

}
