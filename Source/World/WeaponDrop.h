//
// A dropped weapon: the box a dead enemy leaves, or the weapon the player just swapped away.
//
// The box carries a weapon and however much ammo is left in it (a third of a full pool when an
// enemy drops it), and it is spent: refilling from a box drains it. Walking over a box of a weapon
// you already carry automatically refills that slot; pressing [E] while looking at a box of a
// different weapon swaps it into your active slot and drops what you were holding.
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

    void Update(float timeStep) override;

    const WeaponDesc& GetWeapon() const { return desc_; }
    int GetAmmo() const { return ammo_; }
    /// What this box holds. Call right after creating the component.
    void SetDrop(const WeaponDesc& weapon, int ammo, bool requireArming = false);

    bool InReach(const Vector3& eyePosition) const;
    bool IsLookedAt(const Vector3& eyePosition, const Vector3& eyeDirection) const;
    ea::string GetPromptText(const WeaponHolder* holder) const;
    /// Automatically refill a matching held weapon when the player walks within WeaponDropRefillRadius.
    /// Leaves the drop unconsumed if the player's matching weapon is already at max ammo.
    bool TryAutoRefill(Node* playerNode, ea::string& outMsg);
    bool TryInteract(Node* playerNode, ea::string& outMsg);

protected:
    void OnSceneSet(Scene* previousScene, Scene* scene) override;

private:
    void HandleEndFrame(StringHash eventType, VariantMap& eventData);

    WeaponDesc desc_;
    int ammo_{};
    float age_{};
    bool done_{};
};

/// Drop a weapon box at a world position. `ammo` is the box's pool; empty `desc` is a no-op.
Node* SpawnWeaponDrop(Scene* scene, const Vector3& position, const WeaponDesc& weapon, int ammo,
    bool requireArming = false);

}
