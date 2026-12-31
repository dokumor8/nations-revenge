//
// A damageable, repairable building.
//
// The generator is the first one: the thing the mission is about. Transmission Stations and the
// Enemy Stronghold Core share this component; Health lives on the same node, so anything that can
// damage a target can damage a structure; what this adds is the reaction (it darkens as it takes
// hits) and the identity (role, friendliness, critical lose-condition flag).
//
#pragma once

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Math/Vector3.h>
#include <Urho3D/Scene/LogicComponent.h>

namespace Urho3D
{
class Material;
class Node;
class Scene;
}

namespace Nr
{

using namespace Urho3D;

class MaterialLibrary;
class Health;

enum class StructureRole
{
    Generic = 0,
    Generator,
    TransmissionStation,
    StrongholdCore
};

class Structure : public LogicComponent
{
    URHO3D_OBJECT(Structure, LogicComponent);

public:
    explicit Structure(Context* context);
    static void RegisterObject(Context* context);

    void Start() override;
    void Update(float timeStep) override;

    /// The look it is built with. Clones it, so damage to one structure never tints another.
    void SetBaseMaterial(Material* material);

    /// The one whose destruction ends the mission. Exactly one structure should be critical.
    void SetCritical(bool critical) { critical_ = critical; }
    bool IsCritical() const { return critical_; }

    /// Friendly structures (Home Base generator & Transmission Stations) are healed by RepairPack
    /// and HealingBeacon; hostile structures (Enemy Stronghold Core) are not.
    void SetFriendly(bool friendly) { friendly_ = friendly; }
    bool IsFriendly() const { return friendly_; }

    void SetRole(StructureRole role) { role_ = role; }
    StructureRole GetRole() const { return role_; }

    Health* GetHealth() const;
    bool IsDestroyed() const { return destroyed_; }
    /// 0..1 of maximum health, or 0 when there is no Health component.
    float GetFraction() const;
    /// Seconds remaining for the overhead health bar flash after taking damage.
    float GetDamageFlash() const { return damageFlash_; }
    /// Vertical offset above node world position for floating overhead health bars.
    float GetBarHeightOffset() const;
    /// World aim point for enemies targeting this structure (centre of collision bounds).
    Vector3 GetAimPosition() const;

protected:
    void OnSceneSet(Scene* previousScene, Scene* scene) override;

private:
    void Paint(Material* material);

    SharedPtr<Material> healthyMaterial_;
    SharedPtr<Material> damagedMaterial_;
    SharedPtr<Material> wreckMaterial_;

    float lastFraction_{1.0f};
    float damageFlash_{0.0f};
    bool destroyed_{};
    bool critical_{};
    bool friendly_{true};
    StructureRole role_{StructureRole::Generic};
};

/// Build a generator: a box with hit points and the critical flag. Position is the centre, as a
/// level box's is.
Node* CreateGenerator(Scene* scene, const ea::string& name, const Vector3& position,
    const Vector3& size, float health, Material* material);

/// Build an outer Transmission Station spire on Layer::Player (no player friendly-fire; enemies can
/// target and destroy it; RepairPack & HealingBeacon heal it).
Node* CreateTransmissionStation(Scene* scene, const ea::string& name, const Vector3& position,
    float health, MaterialLibrary* materials);

/// Build the Enemy Stronghold Core (North Stronghold B): uses Models/outpost_vault_core.mdl
/// with multi-material slot 0 tinted, Layer::Enemy, and SetCritical(false) / SetFriendly(false).
Node* CreateStrongholdCore(Scene* scene, const ea::string& name, const Vector3& position,
    float health, MaterialLibrary* materials);

}
