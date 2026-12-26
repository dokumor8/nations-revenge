//
// Physical Home Base perimeter auto-turret socket.
//
// Starts as an empty armored pad (Models/turret_base.mdl). The player interacts with [E] to
// build an unlocked turret kit (Pulse / Flak / Rail) using Credits, or upgrade an existing turret
// from Tier 1 -> Tier 2 -> Tier 3. Built turrets autonomously acquire and fire at nearby enemies.
//
#pragma once

#include <EASTL/string.h>

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Math/Vector3.h>
#include <Urho3D/Scene/LogicComponent.h>

#include "Combat/Weapon.h"
#include "World/LevelDesc.h"
#include "World/Progression.h"

namespace Urho3D
{
class Node;
class Scene;
}

namespace Nr
{

using namespace Urho3D;

class Health;
class MaterialLibrary;

class AutoTurret : public LogicComponent
{
    URHO3D_OBJECT(AutoTurret, LogicComponent);

public:
    explicit AutoTurret(Context* context);
    static void RegisterObject(Context* context);

    void Setup(const TurretSocketDesc& desc, MaterialLibrary* materials);

    bool InReach(const Vector3& eyePosition) const;
    bool IsLookedAt(const Vector3& eyePosition, const Vector3& eyeDirection) const;

    bool TryInteract(Progression& prog, ea::string& outMsg);
    ea::string GetPromptText(const Progression& prog) const;

    bool IsBuilt() const;
    int GetTier() const { return tier_; }
    TurretKind GetKind() const { return kind_; }
    Health* GetHealth() const { return health_; }
    const ea::string& GetSocketName() const { return socketName_; }

    void FixedUpdate(float timeStep) override;

private:
    void BuildTurretHead(TurretKind kind);
    void ApplyTierStats();
    void ClearTurretHead();
    Node* FindTarget(Vector3& outAimPoint, Vector3& outTargetVelocity) const;
    bool HasLineOfSight(const Vector3& from, const Vector3& to, float targetRadius) const;

    ea::string socketName_;
    float restYaw_{0.0f};
    float currentYaw_{0.0f};

    int tier_{0};
    TurretKind kind_{TurretKind::Pulse};
    WeaponDesc baseWeaponDesc_;
    WeaponDesc activeWeaponDesc_;
    SharedPtr<Weapon> weapon_;

    WeakPtr<MaterialLibrary> materials_;
    WeakPtr<Node> swivelNode_;
    WeakPtr<Health> health_;
};

/// Create a physical auto-turret socket in the scene from a TurretSocketDesc.
Node* CreateAutoTurretSocket(Scene* scene, const TurretSocketDesc& desc, MaterialLibrary* materials);

}
