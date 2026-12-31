//
// Physical Home Base perimeter auto-turret socket & Enemy Outpost defensive auto-turret.
//
// Friendly sockets start as an empty armored pad (Models/turret_base.mdl). The player interacts
// with [E] to build an unlocked turret kit (Pulse / Flak / Rail) using banked Credits, or upgrade
// an existing turret from Tier 1 -> Tier 2 -> Tier 3. Built friendly turrets target nearby enemies
// and are rate-scaled by the Home Base Transmission Station grid multiplier.
//
// Enemy Outpost turrets spawn pre-built on Tier 2-3 Outpost approaches on Layer::Enemy with
// hostile tinting, targeting alive Players and friendly HealingBeacons within 110 m.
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

enum class TurretFaction
{
    Friendly = 0,
    Enemy
};

class AutoTurret : public LogicComponent
{
    URHO3D_OBJECT(AutoTurret, LogicComponent);

public:
    explicit AutoTurret(Context* context);
    static void RegisterObject(Context* context);

    void Setup(const TurretSocketDesc& desc, MaterialLibrary* materials);
    void SetupEnemyTurret(const TurretSocketDesc& desc, int tier, MaterialLibrary* materials);

    TurretFaction GetFaction() const { return faction_; }

    /// Transmission Station grid multiplier applied to friendly AutoTurret fire rates (1.0 / 0.75 / 0.50).
    static void SetGridRateMultiplier(Scene* scene, float mult);
    static float GetGridRateMultiplier(Scene* scene);

    bool InReach(const Vector3& eyePosition) const;
    bool IsLookedAt(const Vector3& eyePosition, const Vector3& eyeDirection) const;

    bool TryInteract(Progression& prog, ea::string& outMsg);
    bool TryDismantle(Progression& prog, ea::string& outMsg);
    int GetDismantleRefund() const;
    ea::string GetPromptText(const Progression& prog) const;

    bool IsBuilt() const;
    int GetTier() const { return tier_; }
    TurretKind GetKind() const { return kind_; }
    Health* GetHealth() const { return health_; }
    float GetDamageFlash() const { return damageFlash_; }
    const ea::string& GetSocketName() const { return socketName_; }

    void ClearTurretHead();

    void FixedUpdate(float timeStep) override;

protected:
    void OnSceneSet(Scene* previousScene, Scene* scene) override;

private:
    void BuildSocketBase(bool hostile);
    void BuildTurretHead(TurretKind kind);
    void BuildEnemyTurretHead();
    void ApplyTierStats();
    Node* FindTarget(Vector3& outAimPoint, Vector3& outTargetVelocity) const;
    bool ValidateCachedTarget(Vector3& outAimPoint, Vector3& outTargetVelocity);
    bool HasLineOfSight(const Vector3& from, const Vector3& to, float targetRadius) const;

    TurretFaction faction_{TurretFaction::Friendly};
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
    WeakPtr<Node> cachedTarget_;
    float targetScanTimer_{0.0f};
    float targetLosTimer_{0.0f};
    bool cachedTargetLos_{true};
    float lastHealth_{-1.0f};
    float damageFlash_{0.0f};
};

/// Create a physical friendly auto-turret socket in the scene from a TurretSocketDesc.
Node* CreateAutoTurretSocket(Scene* scene, const TurretSocketDesc& desc, MaterialLibrary* materials);

/// Create a pre-built hostile enemy auto-turret in the scene guarding an Outpost.
Node* CreateEnemyAutoTurret(Scene* scene, const TurretSocketDesc& desc, int tier,
    MaterialLibrary* materials);

}
