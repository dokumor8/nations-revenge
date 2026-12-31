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
    Spinfusor,
    HeavyCannon,
    BossCannon,
    Shotgun,
};

/// Which body and behaviour an enemy uses. Chosen by data per group.
enum class EnemyKind
{
    /// A rookie: cheap, many, and it aims where the player was a moment ago, so a fast player
    /// outruns its lead.
    Rookie,
    /// An elite: same body, darker, carries a spinfusor and leads its shots properly - it can hit
    /// a player flying a predictable line.
    Elite,
    /// Slow walking tank: never stops, ignores the player until teased or hurt, then fires on the move.
    Heavy,
    /// Dreadnought Boss: towering 4.5 m mech with BossCannon, guards Stronghold B or marches on Doom Wave.
    Boss,
    /// Swarming close-range shotgun unit (Base waves only): fast approach, low HP, weak burst.
    Swarmer,
};

/// Everything that distinguishes one enemy from another.
struct EnemyDesc
{
    EnemyKind kind_{EnemyKind::Rookie};
    EnemyWeapon weapon_{EnemyWeapon::Chaingun};
    float health_{60.0f};
    /// Walking speed in metres per second. Slower than the player, on purpose.
    float speed_{5.5f};
    /// How far it can notice the player, line of sight permitting.
    float sightRange_{70.0f};
    /// Trooper: how long it stands and shoots at the player, then how long it ignores them and walks.
    float fireSeconds_{3.0f};
    float moveSeconds_{5.0f};
    /// Trooper: how fast and how far it shuffles sideways while firing, so it is not a standing
    /// target. Zero speed turns the shuffle off.
    float strafeSpeed_{2.2f};
    float strafeRange_{3.0f};
    /// How long a hit keeps an enemy's attention on the player.
    float alertSeconds_{6.0f};
    /// At the generator: how close the player has to stand before the enemy turns from the
    /// generator to them, without having been shot.
    float guardRange_{25.0f};
    /// How close counts as reaching a waypoint.
    float waypointRadius_{3.0f};
    /// Heavy only: seconds it keeps walking after first seeing the player before opening fire.
    float heavyPatience_{6.0f};
    /// Heavy only: seconds without line of sight before it drops aggro and re-arms patience.
    float heavyCalm_{5.0f};
    /// Garrison defender: holds its post/patrol instead of marching to the Home Base generator.
    bool guardOnly_{false};
};

class Enemy : public LogicComponent
{
    URHO3D_OBJECT(Enemy, LogicComponent);

public:
    explicit Enemy(Context* context);
    static void RegisterObject(Context* context);

    void Start() override;
    void FixedUpdate(float timeStep) override;

    /// The route is world points: start at the front, walk to the last point, then work on the
    /// primary objective (`generator`, e.g. Generator or Transmission Station).
    void Setup(const EnemyDesc& desc, const ea::vector<Vector3>& route, Node* generator);

    /// Fallback objective (central Generator) when primary objective is a Transmission Station that falls.
    /// Optional `fallbackRoute` supplies data-driven gate approach waypoints into the base.
    void SetFallbackGenerator(Node* fallback, const ea::vector<Vector3>& fallbackRoute = {})
    {
        fallbackGenerator_ = fallback;
        fallbackRoute_ = fallbackRoute;
    }

    /// Switch a garrison Boss (or enemy) onto a Doom Wave march route toward Home Base A.
    void SwitchToDoomMarch(const ea::vector<Vector3>& path, Node* generator = nullptr);

    EnemyKind GetKind() const { return desc_.kind_; }
    bool IsGuardOnly() const { return desc_.guardOnly_; }
    static int GetKillCredits(EnemyKind kind);

    Health* GetHealth() const;
    /// True once the enemy has walked its whole route and is shooting the objective.
    bool HasArrived() const { return inside_; }
    bool IsAlive() const;
    float GetHealthFraction() const;
    const Vector3& GetVelocity() const { return velocity_; }
    /// Seconds since the enemy last took damage, capped at the health-bar flash: > 0 means "recently
    /// hit", which is when a health bar is shown above its head.
    float GetDamageFlash() const { return damageFlash_; }
    /// Height of the body, so a health bar can be placed above its head.
    float GetHeight() const;

    /// Which alert ring the enemy is in: 0 outside, 1 the courtyard, 2 the building. The watcher
    /// updates this, so the memory lives with the enemy instead of in a side table that goes stale.
    int GetZone() const { return zone_; }
    void SetZone(int zone) { zone_ = zone; }

protected:
    void OnSceneSet(Scene* previousScene, Scene* scene) override;

private:
    enum class Phase
    {
        /// Moving; the player has not been noticed.
        Walking,
        /// Stopped and shooting at the player.
        Firing,
        /// Actively relocating around cover/lateral lanes before resuming fire.
        Repositioning,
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

    void FixedUpdateHeavy(float timeStep, bool tookDamage, bool visible, Node* target,
        const Vector3& targetAimPoint, bool targetIsPlayer);
    void FixedUpdateSwarmer(float timeStep, bool visible, Node* target,
        const Vector3& targetAimPoint, bool targetIsPlayer);
    void HandleEndFrame(StringHash eventType, VariantMap& eventData);
    void Walk(float timeStep);
    /// Trooper: a sideways shuffle around its firing spot, so a duel is not a standing target.
    void Strafe(float timeStep);
    void ChooseRepositionDirection(const Vector3& targetPos);
    bool IsMoveClear(const Vector3& dir, float dist) const;
    bool GetGeneratorBounds(Vector3& outMin, Vector3& outMax) const;
    bool IntersectsGeneratorPadded(const Vector3& from, const Vector3& to, float pad) const;
    void EnforceGeneratorSeparation();
    float GetBodyRadius() const;
    /// Point the weapon at a world point and decide whether to fire. Returns the direction used.
    Vector3 AimAt(const Vector3& target);
    /// At a friendly target (player, turret, healing beacon, transmission station) or at the generator.
    void ShootAt(Node* target, const Vector3& aimPoint, bool friendlyTarget, bool isPlayer);
    void HoldFire();
    float EyeHeight() const;
    bool HasClearWorldLOSFrom(const Vector3& basePos, const Vector3& target, float targetMargin = 0.6f) const;
    bool HasClearWorldLOS(const Vector3& target, float targetMargin = 0.6f) const;
    bool HasObjectiveClearWorldLOS();
    Vector3 SteerTowardObjective(const Vector3& pos, const Vector3& toGen, float horizDist,
        float step, bool wideAngles);
    bool CanSee(const Vector3& target, float targetMargin = 0.6f) const;
    Node* FindFriendlyTarget(bool& outIsPlayer, Vector3& outAimPoint) const;
    Vector3 AimPointForNode(Node* target, bool isPlayer) const;
    Vector3 OnGround(const Vector3& position) const;
    Vector3 Eye() const;
    Vector3 PlayerAimPoint() const;
    /// Where this enemy aims when it shoots at the player: a rookie aims at where the player was
    /// Tuning::RookieAimDelay seconds ago, an elite (and the heavy) leads the shot to where the
    /// player will be when it arrives.
    Vector3 AimPointFor(const Vector3& base) const;

    EnemyDesc desc_;
    ea::vector<Vector3> route_;
    unsigned waypoint_{};
    bool inside_{};
    Phase phase_{Phase::Walking};
    float phaseTimer_{};
    float repositionDuration_{};
    bool hopActive_{};
    float currentHopOffset_{};
    int failedMoveChecks_{};
    Vector3 repositionDir_{Vector3::ZERO};
    bool bloomCooling_{false};
    WeakPtr<Node> objectiveLosTarget_;
    Vector3 objectiveLosPos_{Vector3::ZERO};
    float objectiveLosTimer_{0.0f};
    bool objectiveLosValid_{false};
    bool objectiveLosClear_{false};
    Vector3 steerDir_{Vector3::ZERO};
    float steerProbeTimer_{0.0f};
    float backOffTimer_{0.0f};
    float groundSnapTimer_{0.0f};
    float strafeCheckTimer_{0.0f};
    bool strafeBlockedCached_{false};
    mutable WeakPtr<Node> genBoundsTarget_;
    mutable Vector3 genBoundsMin_{Vector3::ZERO};
    mutable Vector3 genBoundsMax_{Vector3::ZERO};
    mutable bool genBoundsValid_{false};
    /// Sideways shuffle: current offset from the firing spot and which way it is going.
    float strafeOffset_{};
    float strafeSign_{1.0f};
    /// Counts down from the health-bar flash after a hit; while it is above zero a hit is recent
    /// and the enemy is alerted to the player.
    float damageFlash_{};
    float alert_{};

    /// Heavy state and timers. Ignored by troopers.
    HeavyPhase heavyPhase_{HeavyPhase::Ignoring};
    float patienceTimer_{};
    float lostSightTimer_{};
    /// Last health reading seen, for detecting damage without a damaged event.
    float lastHealth_{-1.0f};

    /// Staggered 5 Hz friendly-target scan cache.
    float targetScanTimer_{0.0f};
    WeakPtr<Node> cachedTarget_;
    bool cachedIsPlayer_{false};

    /// Set on death; the node is removed at the end of the frame it died in.
    bool dead_{};
    float deathTimer_{};
    /// The alert ring the watcher last saw this enemy in.
    int zone_{};

    WeakPtr<Health> health_;
    WeakPtr<WeaponHolder> holder_;
    WeakPtr<Node> player_;
    /// The player's hit points, to notice when they are down: a dead player is not a target.
    WeakPtr<Health> playerHealth_;
    WeakPtr<Node> generator_;
    WeakPtr<Node> fallbackGenerator_;
    ea::vector<Vector3> fallbackRoute_;
    /// Tracked frame-to-frame world velocity so auto-turrets can lead moving enemies.
    Vector3 velocity_{Vector3::ZERO};
    Vector3 prevPosition_{Vector3::ZERO};
    bool hasPrevPosition_{};
    /// The weapon in hand, cached for its projectile speed when solving a grenade arc.
    float projectileSpeed_{};
    float gravityScale_{};
};

/// Build an enemy. The route is walked in order; the last point is where it stops.
Node* CreateEnemy(Scene* scene, const EnemyDesc& desc, const ea::vector<Vector3>& route,
    Node* generator, Material* material);

}
