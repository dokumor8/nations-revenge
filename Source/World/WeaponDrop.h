//
// A dropped weapon: the box a dead enemy leaves, or the weapon the player just swapped away.
//
// The box carries a weapon and however much ammo is left in it (a third of a full pool when an
// enemy drops it), and it is spent: refilling from a box drains it. Walking over a box of a weapon
// you do not carry swaps it into your active slot and drops what you were holding; walking very
// close to a box of a weapon you already have refills that slot from the box's pool.
//
#pragma once

#include <EASTL/string.h>

#include <Urho3D/Math/Vector3.h>
#include <Urho3D/Scene/LogicComponent.h>

#include "Combat/Weapon.h"

namespace Urho3D
{
class Node;
class Scene;
}

namespace Nr
{

using namespace Urho3D;

class WeaponDrop : public LogicComponent
{
    URHO3D_OBJECT(WeaponDrop, LogicComponent);

public:
    explicit WeaponDrop(Context* context);
    static void RegisterObject(Context* context);

    void Start() override;
    void Update(float timeStep) override;

    const WeaponDesc& GetWeapon() const { return desc_; }
    int GetAmmo() const { return ammo_; }
    /// What this box holds. Call right after creating the component.
    void SetDrop(const WeaponDesc& weapon, int ammo, bool requireArming);

private:
    void HandleEndFrame(StringHash eventType, VariantMap& eventData);

    WeaponDesc desc_;
    int ammo_{};
    WeakPtr<Node> player_;
    float age_{};
    /// Boxes the player dropped from their own hands arm only once the player has stepped away, so a
    /// swap does not immediately swap back.
    bool armed_{true};
    bool done_{};
};

/// Drop a weapon box at a world position. `ammo` is the box's pool; empty `desc` is a no-op.
/// A box with requireArming set waits for the player to leave its radius before it can be taken.
Node* SpawnWeaponDrop(Scene* scene, const Vector3& position, const WeaponDesc& weapon, int ammo,
    bool requireArming = false);

}
