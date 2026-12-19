//
// An enemy: a capsule that walks a road to the base and shoots what it is told to.
//
// Deliberately not a character controller and not a skier. It follows a path at a fixed speed and
// snaps to the ground, which is all the defence mode needs from it and all that can be made stable
// cheaply. The interesting part is its firing cycle, not its feet.
//
// Two forms share that body: a trooper stops to duel the player and then pauses to walk on, while a
// heavy is a slow tank that never stops walking the road, even while it fires.
// The heavy's state machine is separate so the trooper's duel cycle stays exactly as it was.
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
    HeavyCannon,
};

/// Which body and behaviour an enemy uses. Chosen by data per wave.
enum class EnemyKind
{
    /// Stops to duel the player, then ignores them for a while as it walks on.
    Trooper,
    /// Slow walking tank: never stops, ignores the player until teased or hurt, then fires on the move.
    Heavy,
};

/// Everything that distinguishes one enemy from another. Three forms, expanded by data, as the
/// design asks.
struct EnemyDesc
{
    EnemyKind kind_{EnemyKind::Trooper};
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
    /// Heavy only: seconds it keeps walking after first seeing the player before opening fire.
    float heavyPatience_{6.0f};
    /// Heavy only: seconds without line of sight before it drops aggro and re-arms patience.
    float heavyCalm_{5.0f};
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

    /// The heavy's own state machine. It stays in these while walking; arriving hands it over to the
    /// generator, and it never stops walking the road to hold a firing position.
    enum class HeavyPhase
    {
        /// Walking and ignoring the player; patience counts down only while the player is in sight.
        Ignoring,
        /// Shooting the player while still walking the path.
        Engaging,
        /// Lost sight of the player; walking while the calm timer runs out before aggro drops.
        Cooling,
    };

    void FixedUpdateHeavy(float timeStep, bool tookDamage);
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

    /// Heavy state and timers. Ignored by troopers.
    HeavyPhase heavyPhase_{HeavyPhase::Ignoring};
    float patienceTimer_{};
    float lostSightTimer_{};
    /// Last health reading seen, for detecting damage without a damaged event.
    float lastHealth_{-1.0f};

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

