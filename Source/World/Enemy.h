//
// An enemy: a capsule that walks a road to the base and shoots what it is told to.
//
// Deliberately not a character controller and not a skier. It follows a path at a fixed speed and
// snaps to the ground, which is all the defence mode needs from it and all that can be made stable
// cheaply. The interesting part is its firing cycle, not its feet.
//
#pragma once

#include <EASTL/vector.h>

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

class Health;
class WeaponHolder;

enum class EnemyWeapon
{
    Chaingun,
    GrenadeLauncher,
};

/// Everything that distinguishes one enemy from another. Three forms, expanded by data, as the
/// design asks.
struct EnemyDesc
{
    EnemyWeapon weapon_{EnemyWeapon::Chaingun};
    float health_{60.0f};
    /// Walking speed in metres per second. Slower than the player, on purpose.
    float speed_{5.5f};
    /// How far it can notice the player, line of sight permitting.
    float sightRange_{70.0f};
    /// How long it stands and shoots at the player, then how long it ignores them and moves.
    float fireSeconds_{3.0f};
    float moveSeconds_{7.0f};
    /// How close counts as reaching a waypoint.
    float waypointRadius_{3.0f};
};

class Enemy : public LogicComponent
{
    URHO3D_OBJECT(Enemy, LogicComponent);

public:
    explicit Enemy(Context* context);
    static void RegisterObject(Context* context);

    void Start() override;
    void FixedUpdate(float timeStep) override;

    /// The path is world points from the spawn to the last stop before the generator. The generator
    /// is shot once the path is exhausted.
    void Setup(const EnemyDesc& desc, const ea::vector<Vector3>& path, Node* generator);

    Health* GetHealth() const;
    /// True once the enemy has walked its whole path and is shooting the generator.
    bool HasArrived() const { return inside_; }
    bool IsAlive() const;

    /// Which alert ring the enemy is in: 0 outside, 1 the courtyard, 2 the building. The watcher
    /// updates this, so the memory lives with the enemy instead of in a side table that goes stale.
    int GetZone() const { return zone_; }
    void SetZone(int zone) { zone_ = zone; }

private:
    enum class Phase
    {
        /// Moving; the player has not been noticed.
        Walking,
        /// Stopped and shooting at the player.
        Firing,
        /// Moving and deliberately not reacting, the pause between bursts.
        Ignoring,
    };

    void HandleEndFrame(StringHash eventType, VariantMap& eventData);
    void Walk(float timeStep);
    /// Point the weapon at a world point and decide whether to fire. Returns the direction used.
    Vector3 AimAt(const Vector3& target);
    void ShootAt(Node* target);
    void HoldFire();
    bool CanSee(const Vector3& target) const;
    Vector3 OnGround(const Vector3& position) const;
    Vector3 Eye() const;
    Vector3 PlayerAimPoint() const;

    EnemyDesc desc_;
    ea::vector<Vector3> path_;
    unsigned waypoint_{};
    bool inside_{};
    Phase phase_{Phase::Walking};
    float phaseTimer_{};

    /// Set on death; the node is removed at the end of the frame it died in.
    bool dead_{};
    float deathTimer_{};
    /// The alert ring the watcher last saw this enemy in.
    int zone_{};

    WeakPtr<Health> health_;
    WeakPtr<WeaponHolder> holder_;
    WeakPtr<Node> player_;
    WeakPtr<Node> generator_;
    /// The weapon in hand, cached for its projectile speed when solving a grenade arc.
    float projectileSpeed_{};
    float gravityScale_{};
};

/// Build an enemy. The path is walked in order; the last point is where it stops.
Node* CreateEnemy(Scene* scene, const EnemyDesc& desc, const ea::vector<Vector3>& path,
    Node* generator, Material* material);

}

