#include "World/Enemy.h"
#include "World/EnemyInternal.h"

#include <Urho3D/Core/CoreEvents.h>
#include <Urho3D/Math/BoundingBox.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Math/Ray.h>
#include <Urho3D/Physics/PhysicsWorld.h>
#include <Urho3D/Physics/RigidBody.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

#include "Combat/CombatTuning.h"
#include "Combat/Health.h"
#include "Combat/Weapon.h"
#include "Core/CollisionLayers.h"
#include "Core/Tuning.h"
#include "Movement/PlayerController.h"
#include "World/AutoTurret.h"
#include "World/HealPack.h"
#include "World/HealingBeacon.h"
#include "World/Structure.h"
#include "World/WeaponDrop.h"
#include "World/WorldQueries.h"
#include "World/WorldRegistry.h"

namespace Nr
{

using namespace EnemyDetail;

namespace
{

/// The player's copy of the gun a dead enemy leaves behind. A heavy's cannon has no player row and
/// is left on the tank; the three hand weapons drop as the player's own versions of themselves.
bool DroppedWeaponFor(EnemyWeapon weapon, WeaponDesc& out)
{
    switch (weapon)
    {
    case EnemyWeapon::Chaingun:
        out = CombatTuning::Chaingun();
        return true;
    case EnemyWeapon::GrenadeLauncher:
        out = CombatTuning::GrenadeLauncher();
        return true;
    case EnemyWeapon::Spinfusor:
        out = CombatTuning::Spinfusor();
        return true;
    default:
        return false;
    }
}

}

Enemy::Enemy(Context* context)
    : LogicComponent(context)
{
    // Fixed step: an enemy that moved once per frame would move further on a slow frame, and the
    // headless wave test runs the physics far faster than the renderer.
    SetUpdateEventMask(USE_FIXEDUPDATE);
    SubscribeToEvent(E_ENDFRAME, URHO3D_HANDLER(Enemy, HandleEndFrame));
}

void Enemy::RegisterObject(Context* context)
{
    context->AddFactoryReflection<Enemy>("Component/Nr/Enemy");
}

void Enemy::OnSceneSet(Scene* previousScene, Scene* scene)
{
    LogicComponent::OnSceneSet(previousScene, scene);
    if (auto* reg = WorldRegistry::Get(previousScene))
        reg->UnregisterEnemy(this);
    if (auto* reg = WorldRegistry::GetOrCreate(scene))
        reg->RegisterEnemy(this);
}

void Enemy::Setup(const EnemyDesc& desc, const ea::vector<Vector3>& route, Node* generator)
{
    desc_ = desc;
    route_ = route;
    generator_ = generator;
    waypoint_ = 0;
    inside_ = false;
    phase_ = Phase::Walking;
    phaseTimer_ = 0.0f;
    repositionDuration_ = 0.0f;
    hopActive_ = false;
    currentHopOffset_ = 0.0f;
    failedMoveChecks_ = 0;
    repositionDir_ = Vector3::ZERO;
    bloomCooling_ = false;
    objectiveLosTarget_.Reset();
    objectiveLosPos_ = Vector3::ZERO;
    objectiveLosTimer_ = 0.0f;
    objectiveLosValid_ = false;
    objectiveLosClear_ = false;
    steerDir_ = Vector3::ZERO;
    steerProbeTimer_ = 0.0f;
    backOffTimer_ = 0.0f;
    groundSnapTimer_ = 0.0f;
    strafeCheckTimer_ = 0.0f;
    strafeBlockedCached_ = false;
    genBoundsTarget_.Reset();
    genBoundsValid_ = false;
    strafeOffset_ = 0.0f;
    strafeSign_ = 1.0f;
    damageFlash_ = 0.0f;
    alert_ = 0.0f;
    heavyPhase_ = HeavyPhase::Ignoring;
    patienceTimer_ = desc_.heavyPatience_;
    lostSightTimer_ = 0.0f;
    lastHealth_ = -1.0f;
    targetScanTimer_ = Random(TargetScanInterval);
    cachedTarget_.Reset();
    cachedIsPlayer_ = false;
    dead_ = false;
    deathTimer_ = 0.0f;
    velocity_ = Vector3::ZERO;
    prevPosition_ = Vector3::ZERO;
    hasPrevPosition_ = false;
}

int Enemy::GetKillCredits(EnemyKind kind)
{
    switch (kind)
    {
    case EnemyKind::Rookie: return 25;
    case EnemyKind::Elite: return 55;
    case EnemyKind::Heavy: return 110;
    case EnemyKind::Boss: return 1000;
    case EnemyKind::Swarmer: return 4;
    }
    return 25;
}

void Enemy::SwitchToDoomMarch(const ea::vector<Vector3>& path, Node* generator)
{
    route_ = path;
    waypoint_ = 0;
    inside_ = false;
    desc_.guardOnly_ = false;
    if (generator)
        generator_ = generator;
    phase_ = Phase::Walking;
    hopActive_ = false;
    currentHopOffset_ = 0.0f;
    failedMoveChecks_ = 0;
    bloomCooling_ = false;
    objectiveLosTarget_.Reset();
    objectiveLosTimer_ = 0.0f;
    objectiveLosValid_ = false;
    steerDir_ = Vector3::ZERO;
    steerProbeTimer_ = 0.0f;
    backOffTimer_ = 0.0f;
    groundSnapTimer_ = 0.0f;
    strafeCheckTimer_ = 0.0f;
    strafeBlockedCached_ = false;
    genBoundsTarget_.Reset();
    genBoundsValid_ = false;
    heavyPhase_ = HeavyPhase::Engaging;
    patienceTimer_ = 0.0f;
}

void Enemy::Start()
{
    health_ = node_->GetComponent<Health>();
    holder_ = node_->GetComponent<WeaponHolder>();
    lastHealth_ = health_ ? health_->GetCurrent() : -1.0f;

    if (holder_)
    {
        if (Weapon* weapon = holder_->GetWeapon(0))
        {
            projectileSpeed_ = weapon->GetDesc().projectileSpeed_;
            gravityScale_ = weapon->GetDesc().gravityScale_;
        }
    }

    // The player is the one node carrying a movement controller. Found once; enemies are not players.
    player_ = WorldRegistry::FindPlayerNode(node_->GetScene());
    playerHealth_ = player_ ? player_->GetComponent<Health>() : nullptr;
}

bool Enemy::IsAlive() const
{
    return health_ && health_->IsAlive();
}

Health* Enemy::GetHealth() const
{
    return health_;
}

float Enemy::GetHealthFraction() const
{
    return health_ ? health_->GetFraction() : 0.0f;
}

float Enemy::GetHeight() const
{
    if (desc_.kind_ == EnemyKind::Boss)
        return BossHeight;
    if (desc_.kind_ == EnemyKind::Heavy)
        return HeavyHeight;
    if (desc_.kind_ == EnemyKind::Swarmer)
        return SwarmerHeight;
    return Tuning::PlayerHeight;
}

float Enemy::GetBodyRadius() const
{
    if (desc_.kind_ == EnemyKind::Boss)
        return BossDiameter * 0.5f;
    if (desc_.kind_ == EnemyKind::Heavy)
        return HeavyDiameter * 0.5f;
    if (desc_.kind_ == EnemyKind::Swarmer)
        return SwarmerDiameter * 0.5f;
    return Tuning::PlayerDiameter * 0.5f;
}

float Enemy::EyeHeight() const
{
    if (desc_.kind_ == EnemyKind::Boss)
        return BossEyeHeight;
    if (desc_.kind_ == EnemyKind::Heavy)
        return HeavyEyeHeight;
    if (desc_.kind_ == EnemyKind::Swarmer)
        return SwarmerEyeHeight;
    return EnemyEyeHeight;
}

Vector3 Enemy::Eye() const
{
    return node_->GetWorldPosition() + Vector3(0.0f, EyeHeight(), 0.0f);
}

Vector3 Enemy::PlayerAimPoint() const
{
    return player_ ? player_->GetWorldPosition() + Vector3(0.0f, 1.2f, 0.0f) : Vector3::ZERO;
}

bool Enemy::CanSee(const Vector3& target, float targetMargin) const
{
    const Vector3 eye = Eye();
    const Vector3 toTarget = target - eye;
    const float distance = toTarget.Length();
    if (distance > desc_.sightRange_ || distance < 0.05f)
        return distance <= desc_.sightRange_;

    Scene* scene = node_->GetScene();
    auto* physics = scene ? scene->GetComponent<PhysicsWorld>() : nullptr;
    if (!physics)
        return true;

    // Stopped just short of the target: the target is on another layer, so a clear ray means a clear
    // line of sight. A wall between them ends the ray early, which is the whole test.
    PhysicsRaycastResult result;
    const Vector3 dir = toTarget / distance;
    physics->RaycastSingle(result, Ray(eye, dir), Max(distance - targetMargin, 0.0f), Layer::World);
    if (result.body_)
        return false;

    Vector3 genMin, genMax;
    if (GetGeneratorBounds(genMin, genMax))
    {
        const BoundingBox genBox(genMin, genMax);
        if (genBox.IsInside(target) != INSIDE)
        {
            const float hitDist = Ray(eye, dir).HitDistance(genBox);
            if (hitDist < distance - targetMargin)
                return false;
        }
    }

    return true;
}

Vector3 Enemy::AimPointForNode(Node* target, bool isPlayer) const
{
    if (!target)
        return Vector3::ZERO;
    if (isPlayer)
        return PlayerAimPoint();
    if (target->GetComponent<HealingBeacon>())
        return target->GetWorldPosition() + Vector3(0.0f, 1.2f, 0.0f);
    return target->GetWorldPosition() + Vector3(0.0f, 0.75f, 0.0f);
}

Node* Enemy::FindFriendlyTarget(bool& outIsPlayer, Vector3& outAimPoint) const
{
    outIsPlayer = false;
    outAimPoint = Vector3::ZERO;

    Scene* scene = node_ ? node_->GetScene() : nullptr;
    if (!scene)
        return nullptr;

    const Vector3 eye = Eye();
    const float playerSight = (desc_.kind_ == EnemyKind::Swarmer)
        ? Min(desc_.sightRange_, SwarmerRange + 2.0f)
        : desc_.sightRange_;
    float bestDistSq = desc_.sightRange_ * desc_.sightRange_;
    Node* best = nullptr;

    if (player_ && playerHealth_ && playerHealth_->IsAlive())
    {
        const Vector3 pAim = PlayerAimPoint();
        const float dSq = (pAim - eye).LengthSquared();
        if (dSq <= playerSight * playerSight && dSq <= bestDistSq && CanSee(pAim, 0.6f))
        {
            bestDistSq = dSq;
            best = player_.Get();
            outIsPlayer = true;
            outAimPoint = pAim;
        }
    }

    auto* registry = WorldRegistry::Get(scene);
    if (!registry)
        return best;

    for (AutoTurret* turret : registry->GetAutoTurrets())
    {
        if (!turret || turret->GetFaction() != TurretFaction::Friendly
            || !turret->IsBuilt() || !turret->GetHealth())
            continue;

        Node* headNode = turret->GetHealth()->GetNode();
        if (!headNode)
            continue;

        const Vector3 tAim = headNode->GetWorldPosition() + Vector3(0.0f, 0.75f, 0.0f);
        const float dSq = (tAim - eye).LengthSquared();
        if (dSq < bestDistSq && CanSee(tAim, 2.1f))
        {
            bestDistSq = dSq;
            best = headNode;
            outIsPlayer = false;
            outAimPoint = tAim;
        }
    }

    for (HealingBeacon* beacon : registry->GetHealingBeacons())
    {
        Node* bNode = beacon ? beacon->GetNode() : nullptr;
        if (!bNode || !beacon->IsAlive())
            continue;

        const Vector3 bAim = bNode->GetWorldPosition() + Vector3(0.0f, 1.2f, 0.0f);
        const float dSq = (bAim - eye).LengthSquared();
        if (dSq < bestDistSq && CanSee(bAim, 1.0f))
        {
            bestDistSq = dSq;
            best = bNode;
            outIsPlayer = false;
            outAimPoint = bAim;
        }
    }

    return best;
}

Vector3 Enemy::AimAt(const Vector3& target)
{
    const Vector3 eye = Eye();
    const Vector3 delta = target - eye;

    if (gravityScale_ <= 0.0f || projectileSpeed_ <= 0.0f)
        return delta.Normalized();

    Scene* scene = node_->GetScene();
    auto* physics = scene ? scene->GetComponent<PhysicsWorld>() : nullptr;
    const float gravity = physics ? physics->GetGravity().Length() * gravityScale_ : 0.0f;
    return SolveBallisticAim(eye, target, projectileSpeed_, gravity);
}

void Enemy::ShootAt(Node* target, const Vector3& aimPoint, bool friendlyTarget, bool isPlayer)
{
    if (!holder_ || !target)
        return;

    const Vector3 targetPoint = isPlayer ? AimPointFor(aimPoint) : aimPoint;

    if (friendlyTarget && target != generator_)
    {
        Vector3 genMin, genMax;
        if (GetGeneratorBounds(genMin, genMax))
        {
            const Vector3 eye = Eye();
            const Vector3 toTarget = targetPoint - eye;
            const float targetDist = toTarget.Length();
            if (targetDist > 0.05f)
            {
                const BoundingBox genBox(genMin, genMax);
                if (genBox.IsInside(targetPoint) != INSIDE)
                {
                    const float hitDist = Ray(eye, toTarget / targetDist).HitDistance(genBox);
                    if (hitDist < targetDist - 0.5f)
                    {
                        HoldFire();
                        return;
                    }
                }
            }
        }
    }

    const Vector3 direction = AimAt(targetPoint);

    Vector3 flat(direction.x_, 0.0f, direction.z_);
    if (flat.LengthSquared() > 1e-4f)
    {
        const Quaternion targetRot(atan2f(flat.x_, flat.z_) / M_DEGTORAD, Vector3::UP);
        if (Abs(node_->GetRotation().DotProduct(targetRot)) < 0.99998f)
            node_->SetRotation(targetRot);
    }

    const bool isStationaryObjective = (target == generator_)
        || (target->GetComponent<Structure>() != nullptr);
    Weapon* weapon = holder_->GetWeapon(0);
    if (isStationaryObjective)
    {
        bloomCooling_ = false;
    }
    else if (weapon && weapon->HasSpreadBloom())
    {
        const float bloomFrac = weapon->GetSpreadBloomFraction();
        if (bloomCooling_)
        {
            if (bloomFrac <= 0.15f)
            {
                bloomCooling_ = false;
            }
            else
            {
                HoldFire();
                return;
            }
        }
        else if (bloomFrac >= 0.85f)
        {
            bloomCooling_ = true;
            HoldFire();
            if (!inside_ && phase_ == Phase::Firing)
            {
                phase_ = Phase::Repositioning;
                repositionDuration_ = Random(1.5f, 2.2f);
                phaseTimer_ = repositionDuration_;
                failedMoveChecks_ = 0;
                hopActive_ = false;
                ChooseRepositionDirection(targetPoint);

                if (!desc_.guardOnly_
                    && (desc_.kind_ == EnemyKind::Rookie || desc_.kind_ == EnemyKind::Elite))
                {
                    Scene* scene = node_->GetScene();
                    auto* physics = scene ? scene->GetComponent<PhysicsWorld>() : nullptr;
                    if (!physics)
                    {
                        hopActive_ = true;
                    }
                    else
                    {
                        PhysicsRaycastResult upHit;
                        physics->RaycastSingle(upHit,
                            Ray(node_->GetWorldPosition() + Vector3(0.0f, 0.5f, 0.0f), Vector3::UP),
                            RepositionUpCheckDist, Layer::World);
                        if (!upHit.body_)
                            hopActive_ = true;
                    }
                }
            }
            return;
        }
    }

    // Friendly targets (player, AutoTurret heads, HealingBeacons, TransmissionStations) live on
    // Layer::Player; the Home Base generator lives on Layer::Enemy.
    holder_->SetHitMask(friendlyTarget ? (Layer::World | Layer::Player) : (Layer::World | Layer::Enemy));
    holder_->SetAim(Eye(), direction);
    holder_->SetTriggerHeld(true);
}

Vector3 Enemy::AimPointFor(const Vector3& base) const
{
    auto* controller = player_ ? player_->GetComponent<PlayerController>() : nullptr;
    if (!controller || projectileSpeed_ <= 0.0f)
        return base;

    const Vector3 velocity = controller->GetMeasuredVelocity();
    if (desc_.kind_ == EnemyKind::Rookie)
        // A rookie aims at where the player was when it first acquired them and does not re-aim as
        // they move faster than its hand: minus the reaction lag, so a fast player outruns the shot.
        return base - velocity * Tuning::RookieAimDelay;

    // An elite (and the heavy) leads the shot to where the player will be when it arrives: a player
    // holding one line through the air is exactly what that is good at.
    const float flight = (base - Eye()).Length() / projectileSpeed_;
    return base + velocity * flight;
}

void Enemy::HoldFire()
{
    if (holder_)
        holder_->SetTriggerHeld(false);
}

void Enemy::FixedUpdate(float timeStep)
{
    if (!node_ || timeStep <= 0.0f)
    {
        velocity_ = Vector3::ZERO;
        return;
    }

    if (dead_)
    {
        velocity_ = Vector3::ZERO;
        deathTimer_ = Max(0.0f, deathTimer_ - timeStep);
        return;
    }

    if (!IsAlive())
    {
        // Killed: stop shooting, stop blocking shots and movement, and topple. The node itself goes at
        // the end of the frame, where removing it is safe.
        velocity_ = Vector3::ZERO;
        dead_ = true;
        deathTimer_ = DeathDuration;
        HoldFire();
        if (auto* body = node_->GetComponent<RigidBody>())
            body->SetCollisionLayerAndMask(0, 0);
        const float yaw = node_->GetRotation().EulerAngles().y_;
        node_->SetRotation(Quaternion(yaw, Vector3::UP) * Quaternion(0.0f, 0.0f, -88.0f));
        // Every dead enemy (except Swarmers) leaves a heal pack where it fell, and its gun as a box
        // (the heavy's cannon stays on the tank: it is not something the player carries).
        if (desc_.kind_ != EnemyKind::Swarmer)
        {
            if (Scene* scene = node_->GetScene())
            {
                SpawnHealPack(scene, node_->GetWorldPosition());
                WeaponDesc dropped;
                if (DroppedWeaponFor(desc_.weapon_, dropped))
                    SpawnWeaponDrop(scene, node_->GetWorldPosition(), dropped,
                        Max(1, (int)(dropped.maxAmmo_ * Tuning::WeaponDropFraction)));
            }
        }
        return;
    }

    // If primary objective (e.g. a Transmission Station) has been destroyed, retarget to the
    // central Generator via an East/West gate-routed fallback path so units never wedge against
    // the solid South courtyard wall.
    if (generator_)
    {
        auto* objHealth = generator_->GetComponent<Health>();
        if (objHealth && !objHealth->IsAlive() && fallbackGenerator_ && fallbackGenerator_ != generator_)
        {
            generator_ = fallbackGenerator_;
            inside_ = false;
            phase_ = Phase::Walking;
            hopActive_ = false;
            bloomCooling_ = false;
            objectiveLosTarget_.Reset();
            objectiveLosValid_ = false;
            objectiveLosTimer_ = 0.0f;
            steerDir_ = Vector3::ZERO;
            steerProbeTimer_ = 0.0f;
            backOffTimer_ = 0.0f;
            groundSnapTimer_ = 0.0f;
            strafeCheckTimer_ = 0.0f;
            strafeBlockedCached_ = false;
            genBoundsTarget_.Reset();
            genBoundsValid_ = false;
            HoldFire();

            if (!fallbackRoute_.empty())
            {
                route_ = fallbackRoute_;
            }
            else
            {
                route_.clear();
                route_.push_back(fallbackGenerator_->GetWorldPosition());
            }
            waypoint_ = 0;
            if (desc_.kind_ == EnemyKind::Heavy || desc_.kind_ == EnemyKind::Boss)
                heavyPhase_ = HeavyPhase::Ignoring;
        }
    }

    // Health has no damaged event, so damage is noticed by watching the bar drop between fixed
    // steps. A dead enemy is caught by IsAlive() above, so any drop here is real.
    bool tookDamage = false;
    if (health_)
    {
        const float current = health_->GetCurrent();
        if (lastHealth_ >= 0.0f && current < lastHealth_)
            tookDamage = true;
        lastHealth_ = current;
    }

    if (tookDamage)
    {
        damageFlash_ = DamageFlashSeconds;
        alert_ = desc_.alertSeconds_;
        if (!cachedTarget_)
            targetScanTimer_ = 0.0f;
    }
    else
    {
        damageFlash_ = Max(0.0f, damageFlash_ - timeStep);
        alert_ = Max(0.0f, alert_ - timeStep);
    }

    // Staggered ~5 Hz target scan, recomputing live aimPoint every fixed step for cached targets.
    objectiveLosTimer_ = Max(0.0f, objectiveLosTimer_ - timeStep);
    steerProbeTimer_ = Max(0.0f, steerProbeTimer_ - timeStep);
    backOffTimer_ = Max(0.0f, backOffTimer_ - timeStep);
    groundSnapTimer_ = Max(0.0f, groundSnapTimer_ - timeStep);
    strafeCheckTimer_ = Max(0.0f, strafeCheckTimer_ - timeStep);
    targetScanTimer_ -= timeStep;
    bool targetIsPlayer = false;
    Vector3 targetAimPoint;
    Node* friendlyTarget = nullptr;

    if (targetScanTimer_ <= 0.0f)
    {
        targetScanTimer_ = TargetScanInterval;
        friendlyTarget = FindFriendlyTarget(targetIsPlayer, targetAimPoint);
        cachedTarget_ = friendlyTarget;
        cachedIsPlayer_ = targetIsPlayer;
    }
    else if (cachedTarget_)
    {
        Node* candidate = cachedTarget_.Get();
        Health* candidateHealth = candidate->GetComponent<Health>();
        if (candidate->IsEnabled() && candidateHealth && candidateHealth->IsAlive())
        {
            const Vector3 aim = AimPointForNode(candidate, cachedIsPlayer_);
            const float effectiveSight = (desc_.kind_ == EnemyKind::Swarmer && cachedIsPlayer_)
                ? Min(desc_.sightRange_, SwarmerRange + 2.0f)
                : desc_.sightRange_;
            if ((aim - Eye()).LengthSquared() <= effectiveSight * effectiveSight)
            {
                friendlyTarget = candidate;
                targetIsPlayer = cachedIsPlayer_;
                targetAimPoint = aim;
            }
            else
            {
                cachedTarget_.Reset();
            }
        }
        else
        {
            cachedTarget_.Reset();
            targetScanTimer_ = 0.0f;
        }
    }

    const bool visible = friendlyTarget != nullptr;

    // Smoothly decay residual hop offset whenever not actively in a parabolic Repositioning hop.
    const bool decayingResidualHop = (phase_ != Phase::Repositioning && currentHopOffset_ > 0.0f);
    if (decayingResidualHop)
        currentHopOffset_ = Max(0.0f, currentHopOffset_ - HopDecayRate * timeStep);

    if (desc_.kind_ == EnemyKind::Swarmer)
    {
        FixedUpdateSwarmer(timeStep, visible, friendlyTarget, targetAimPoint, targetIsPlayer);
    }
    else if (inside_)
    {
        // At the objective: shoot it, and turn on nearby friendly targets while hurt or close enough.
        const bool inTheWay = visible && (alert_ > 0.0f || !targetIsPlayer ||
            (friendlyTarget->GetWorldPosition() - node_->GetWorldPosition()).Length() <= desc_.guardRange_);
        if (inTheWay)
            ShootAt(friendlyTarget, targetAimPoint, true, targetIsPlayer);
        else if (generator_)
        {
            Health* objHealth = generator_->GetComponent<Health>();
            if (objHealth && !objHealth->IsAlive())
            {
                HoldFire();
            }
            else
            {
                const Vector3 pos = node_->GetWorldPosition();
                const Vector3 genPos = generator_->GetWorldPosition();
                Vector3 toGen = genPos - pos;
                toGen.y_ = 0.0f;
                const float dist = toGen.Length();
                const Vector3 aimPoint = ObjectiveAimPoint(generator_);
                const bool clearLos = HasObjectiveClearWorldLOS();

                if (dist < MinStandoff && dist > 1e-4f)
                {
                    if (backOffTimer_ <= 0.0f)
                    {
                        const Vector3 backDir = -toGen / dist;
                        const float step = Min(desc_.speed_ * timeStep, MinStandoff - dist);
                        bool moved = false;
                        if (step > 1e-4f && IsMoveClear(backDir, step + 0.5f))
                        {
                            const Vector3 nextPos = OnGround(pos + backDir * step);
                            if (HasClearWorldLOSFrom(nextPos, aimPoint, ObjectiveLosMargin))
                            {
                                node_->SetWorldPosition(nextPos + Vector3(0.0f, currentHopOffset_, 0.0f));
                                moved = true;
                            }
                        }
                        if (!moved)
                            backOffTimer_ = 0.25f;
                    }
                    if (clearLos)
                    {
                        ShootAt(generator_, aimPoint, IsObjectivePlayerLayer(generator_), false);
                    }
                    else
                    {
                        HoldFire();
                        SetYawIfChanged(node_, toGen / dist);
                    }
                }
                else if (dist > MaxStandoff || !clearLos)
                {
                    HoldFire();
                    if (dist > 1e-4f)
                    {
                        const Vector3 baseDir = toGen / dist;
                        const float step = desc_.speed_ * timeStep;
                        const Vector3 moveDir = SteerTowardObjective(pos, toGen, dist, step, false);
                        if (moveDir.LengthSquared() > 1e-4f)
                        {
                            const Vector3 nextPos = pos + moveDir * step;
                            Vector3 groundedPos = nextPos;
                            if (groundSnapTimer_ <= 0.0f || currentHopOffset_ > 0.0f)
                            {
                                groundedPos = OnGround(nextPos);
                                groundSnapTimer_ = 0.15f;
                            }
                            node_->SetWorldPosition(groundedPos + Vector3(0.0f, currentHopOffset_, 0.0f));
                            SetYawIfChanged(node_, moveDir);
                        }
                        else
                        {
                            SetYawIfChanged(node_, baseDir);
                        }
                    }
                }
                else
                {
                    ShootAt(generator_, aimPoint, IsObjectivePlayerLayer(generator_), false);
                }
            }
        }
        else
            HoldFire();

        if (decayingResidualHop)
            node_->SetWorldPosition(OnGround(node_->GetWorldPosition()) + Vector3(0.0f, currentHopOffset_, 0.0f));
    }
    else if (desc_.kind_ == EnemyKind::Heavy || desc_.kind_ == EnemyKind::Boss)
    {
        FixedUpdateHeavy(timeStep, tookDamage, visible, friendlyTarget, targetAimPoint, targetIsPlayer);
    }
    else
    {
        switch (phase_)
        {
        case Phase::Walking:
            HoldFire();
            if (visible)
            {
                phase_ = Phase::Firing;
                phaseTimer_ = Random(3.5f, 5.0f);
            }
            else
                Walk(timeStep);
            if (decayingResidualHop)
                node_->SetWorldPosition(OnGround(node_->GetWorldPosition()) + Vector3(0.0f, currentHopOffset_, 0.0f));
            break;

        case Phase::Firing:
            if (!visible)
            {
                // Lost the line of fire: back to the march rather than shooting at the wall.
                phase_ = Phase::Walking;
                HoldFire();
                if (decayingResidualHop)
                    node_->SetWorldPosition(OnGround(node_->GetWorldPosition()) + Vector3(0.0f, currentHopOffset_, 0.0f));
                break;
            }
            ShootAt(friendlyTarget, targetAimPoint, true, targetIsPlayer);
            if (phase_ != Phase::Firing)
                break;
            Strafe(timeStep);
            if (decayingResidualHop && desc_.strafeSpeed_ <= 0.0f)
                node_->SetWorldPosition(OnGround(node_->GetWorldPosition()) + Vector3(0.0f, currentHopOffset_, 0.0f));
            phaseTimer_ -= timeStep;
            if (phaseTimer_ <= 0.0f)
            {
                phase_ = Phase::Repositioning;
                repositionDuration_ = Random(1.5f, 2.5f);
                phaseTimer_ = repositionDuration_;
                failedMoveChecks_ = 0;
                hopActive_ = false;
                HoldFire();
                ChooseRepositionDirection(targetAimPoint);

                // Bounded parabolic jetpack hop for open-field Rookies and Elites when headroom is clear.
                if (!desc_.guardOnly_
                    && (desc_.kind_ == EnemyKind::Rookie || desc_.kind_ == EnemyKind::Elite))
                {
                    Scene* scene = node_->GetScene();
                    auto* physics = scene ? scene->GetComponent<PhysicsWorld>() : nullptr;
                    if (!physics)
                    {
                        hopActive_ = true;
                    }
                    else
                    {
                        PhysicsRaycastResult upHit;
                        physics->RaycastSingle(upHit,
                            Ray(node_->GetWorldPosition() + Vector3(0.0f, 0.5f, 0.0f), Vector3::UP),
                            RepositionUpCheckDist, Layer::World);
                        if (!upHit.body_)
                            hopActive_ = true;
                    }
                }
            }
            break;

        case Phase::Repositioning:
            // Active tactical relocation at full speed, uninterrupted by chip damage.
            HoldFire();
            phaseTimer_ -= timeStep;
            if (hopActive_ && repositionDuration_ > 0.05f && phaseTimer_ > 0.0f)
            {
                const float progress = Clamp(1.0f - (phaseTimer_ / repositionDuration_), 0.0f, 1.0f);
                currentHopOffset_ = RepositionHopHeight * 4.0f * progress * (1.0f - progress);
            }
            else
            {
                currentHopOffset_ = Max(0.0f, currentHopOffset_ - HopDecayRate * timeStep);
            }

            if (phaseTimer_ <= 0.0f)
            {
                hopActive_ = false;
                phase_ = visible ? Phase::Firing : Phase::Walking;
                phaseTimer_ = Random(3.5f, 5.0f);
                node_->SetWorldPosition(OnGround(node_->GetWorldPosition()) + Vector3(0.0f, currentHopOffset_, 0.0f));
                break;
            }
            {
                const float stepDist = desc_.speed_ * timeStep;
                bool moveClear = IsMoveClear(repositionDir_, stepDist + 0.7f);
                if (!moveClear)
                {
                    const Vector3 fallbackTarget = visible ? targetAimPoint
                        : (node_->GetWorldPosition() + repositionDir_);
                    ChooseRepositionDirection(fallbackTarget);
                    moveClear = IsMoveClear(repositionDir_, stepDist + 0.4f);
                }
                if (moveClear)
                {
                    failedMoveChecks_ = 0;
                    const Vector3 nextPos = node_->GetWorldPosition() + repositionDir_ * stepDist;
                    Vector3 groundedPos = nextPos;
                    if (groundSnapTimer_ <= 0.0f || currentHopOffset_ > 0.0f)
                    {
                        groundedPos = OnGround(nextPos);
                        groundSnapTimer_ = 0.15f;
                    }
                    node_->SetWorldPosition(groundedPos + Vector3(0.0f, currentHopOffset_, 0.0f));
                    SetYawIfChanged(node_, repositionDir_);
                }
                else
                {
                    ++failedMoveChecks_;
                    if (failedMoveChecks_ >= 2)
                    {
                        hopActive_ = false;
                        phase_ = visible ? Phase::Firing : Phase::Walking;
                        phaseTimer_ = Random(2.0f, 3.5f);
                    }
                    node_->SetWorldPosition(OnGround(node_->GetWorldPosition())
                        + Vector3(0.0f, currentHopOffset_, 0.0f));
                }
            }
            break;
        }
    }

    EnforceGeneratorSeparation();

    const Vector3 curPos = node_->GetWorldPosition();
    const Vector3 delta = curPos - prevPosition_;
    if (!hasPrevPosition_ || delta.Length() / timeStep > 40.0f)
        velocity_ = Vector3::ZERO;
    else
        velocity_ = delta / timeStep;
    prevPosition_ = curPos;
    hasPrevPosition_ = true;
}

void Enemy::FixedUpdateSwarmer(float timeStep, bool visible, Node* target,
    const Vector3& targetAimPoint, bool targetIsPlayer)
{
    if (visible && target)
    {
        const float distToAim = (targetAimPoint - Eye()).Length();
        if (distToAim <= SwarmerRange)
        {
            ShootAt(target, targetAimPoint, true, targetIsPlayer);

            const Vector3 pos = node_->GetWorldPosition();
            Vector3 toTarget = target->GetWorldPosition() - pos;
            toTarget.y_ = 0.0f;
            const float horiz = toTarget.Length();
            if (horiz > SwarmerStandoff && backOffTimer_ <= 0.0f)
            {
                const Vector3 dir = toTarget / horiz;
                const float step = Min(desc_.speed_ * timeStep, horiz - SwarmerStandoff);
                if (step > 1e-4f)
                {
                    bool chaseClear = true;
                    if (steerProbeTimer_ <= 0.0f)
                    {
                        chaseClear = IsMoveClear(dir, Max(step + 0.4f, desc_.speed_ * 0.14f + 0.35f));
                        steerProbeTimer_ = chaseClear ? 0.12f : 0.25f;
                    }
                    if (chaseClear)
                    {
                        const Vector3 nextPos = pos + dir * step;
                        Vector3 groundedPos = nextPos;
                        if (groundSnapTimer_ <= 0.0f)
                        {
                            groundedPos = OnGround(nextPos);
                            groundSnapTimer_ = 0.15f;
                        }
                        node_->SetWorldPosition(groundedPos);
                    }
                    else
                        backOffTimer_ = 0.25f;
                }
            }
            return;
        }
        else if (!targetIsPlayer)
        {
            // Rush friendly base turrets/beacons within sight range so Swarmers close into shotgun range.
            HoldFire();
            const Vector3 pos = node_->GetWorldPosition();
            Vector3 toTarget = target->GetWorldPosition() - pos;
            toTarget.y_ = 0.0f;
            const float horiz = toTarget.Length();
            if (horiz > SwarmerStandoff)
            {
                const float step = Min(desc_.speed_ * timeStep, horiz - SwarmerStandoff);
                const Vector3 moveDir = SteerTowardObjective(pos, toTarget, horiz, step, false);
                if (moveDir.LengthSquared() > 1e-4f)
                {
                    const Vector3 nextPos = pos + moveDir * step;
                    Vector3 groundedPos = nextPos;
                    if (groundSnapTimer_ <= 0.0f)
                    {
                        groundedPos = OnGround(nextPos);
                        groundSnapTimer_ = 0.15f;
                    }
                    node_->SetWorldPosition(groundedPos);
                    SetYawIfChanged(node_, moveDir);
                    return;
                }
            }
        }
    }

    if (!inside_)
    {
        HoldFire();
        Walk(timeStep);
        return;
    }

    if (generator_)
    {
        Health* objHealth = generator_->GetComponent<Health>();
        if (objHealth && !objHealth->IsAlive())
        {
            HoldFire();
            return;
        }

        const Vector3 pos = node_->GetWorldPosition();
        const Vector3 genPos = generator_->GetWorldPosition();
        Vector3 toGen = genPos - pos;
        toGen.y_ = 0.0f;
        const float horiz = toGen.Length();
        const Vector3 aimPoint = ObjectiveAimPoint(generator_);
        const bool clearLos = HasObjectiveClearWorldLOS();

        if (horiz < SwarmerGenMinStandoff && horiz > 1e-4f)
        {
            if (backOffTimer_ <= 0.0f)
            {
                const Vector3 backDir = -toGen / horiz;
                const float step = Min(desc_.speed_ * timeStep, SwarmerGenMinStandoff - horiz);
                bool moved = false;
                if (step > 1e-4f && IsMoveClear(backDir, step + 0.5f))
                {
                    const Vector3 nextPos = OnGround(pos + backDir * step);
                    if (HasClearWorldLOSFrom(nextPos, aimPoint, ObjectiveLosMargin))
                    {
                        node_->SetWorldPosition(nextPos);
                        moved = true;
                    }
                }
                if (!moved)
                    backOffTimer_ = 0.25f;
            }
            if (clearLos)
            {
                ShootAt(generator_, aimPoint, IsObjectivePlayerLayer(generator_), false);
            }
            else
            {
                HoldFire();
                SetYawIfChanged(node_, toGen / horiz);
            }
        }
        else if (horiz > SwarmerGenMaxStandoff || !clearLos)
        {
            HoldFire();
            if (horiz > 1e-4f)
            {
                const Vector3 baseDir = toGen / horiz;
                const float step = desc_.speed_ * timeStep;
                const Vector3 moveDir = SteerTowardObjective(pos, toGen, horiz, step, false);
                if (moveDir.LengthSquared() > 1e-4f)
                {
                    const Vector3 nextPos = pos + moveDir * step;
                    Vector3 groundedPos = nextPos;
                    if (groundSnapTimer_ <= 0.0f)
                    {
                        groundedPos = OnGround(nextPos);
                        groundSnapTimer_ = 0.15f;
                    }
                    node_->SetWorldPosition(groundedPos);
                    SetYawIfChanged(node_, moveDir);
                }
                else
                {
                    SetYawIfChanged(node_, baseDir);
                }
            }
        }
        else
        {
            ShootAt(generator_, aimPoint, IsObjectivePlayerLayer(generator_), false);
        }
    }
    else
    {
        HoldFire();
    }
}

void Enemy::FixedUpdateHeavy(float timeStep, bool tookDamage, bool visible, Node* target,
    const Vector3& targetAimPoint, bool targetIsPlayer)
{
    switch (heavyPhase_)
    {
    case HeavyPhase::Ignoring:
        // Normal march: targets are scenery until the patience timer runs out or the tank is hurt.
        HoldFire();
        Walk(timeStep);
        if (tookDamage || (visible && target && !targetIsPlayer))
        {
            // Super-aggro: damage or spotting a friendly base turret/beacon skips the patience wait.
            heavyPhase_ = HeavyPhase::Engaging;
            lostSightTimer_ = 0.0f;
        }
        else if (visible)
        {
            patienceTimer_ -= timeStep;
            if (patienceTimer_ <= 0.0f)
            {
                heavyPhase_ = HeavyPhase::Engaging;
                lostSightTimer_ = 0.0f;
            }
        }
        else
        {
            // Lost sight before patience elapsed: re-arm and stay unaware.
            patienceTimer_ = desc_.heavyPatience_;
        }
        break;

    case HeavyPhase::Engaging:
        // It never stops to duel: keep walking the road while shooting.
        Walk(timeStep);
        if (tookDamage)
            lostSightTimer_ = 0.0f;
        if (visible && target)
        {
            ShootAt(target, targetAimPoint, true, targetIsPlayer);
            lostSightTimer_ = 0.0f;
        }
        else
        {
            HoldFire();
            heavyPhase_ = HeavyPhase::Cooling;
            lostSightTimer_ = 0.0f;
        }
        break;

    case HeavyPhase::Cooling:
        // Keep walking; aggro only drops after heavyCalm seconds without a line of sight.
        Walk(timeStep);
        HoldFire();
        if (tookDamage)
            lostSightTimer_ = 0.0f;
        if (visible && target)
        {
            heavyPhase_ = HeavyPhase::Engaging;
            lostSightTimer_ = 0.0f;
            ShootAt(target, targetAimPoint, true, targetIsPlayer);
        }
        else
        {
            lostSightTimer_ += timeStep;
            if (lostSightTimer_ >= desc_.heavyCalm_)
            {
                heavyPhase_ = HeavyPhase::Ignoring;
                patienceTimer_ = desc_.heavyPatience_;
            }
        }
        break;
    }
}

void Enemy::HandleEndFrame(StringHash eventType, VariantMap& eventData)
{
    if (dead_ && deathTimer_ <= 0.0f && node_)
        node_->Remove();
}

}
