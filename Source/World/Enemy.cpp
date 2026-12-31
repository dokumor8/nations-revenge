#include "World/Enemy.h"

#include <Urho3D/Core/CoreEvents.h>
#include <Urho3D/Graphics/Material.h>
#include <Urho3D/Graphics/Model.h>
#include <Urho3D/Graphics/StaticModel.h>
#include <Urho3D/Math/BoundingBox.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Math/Ray.h>
#include <Urho3D/Physics/CollisionShape.h>
#include <Urho3D/Physics/PhysicsWorld.h>
#include <Urho3D/Physics/RigidBody.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

#include "Combat/CombatTuning.h"
#include "Combat/Health.h"
#include "Combat/Weapon.h"
#include "Core/CollisionLayers.h"
#include "Core/MaterialLibrary.h"
#include "Core/Tuning.h"
#include "Movement/PlayerController.h"
#include "Ui/DebugOverlay.h"
#include "World/AutoTurret.h"
#include "World/HealPack.h"
#include "World/HealingBeacon.h"
#include "World/Structure.h"
#include "World/WeaponDrop.h"

namespace Nr
{

namespace
{

/// How long a killed enemy takes to topple before it is removed.
constexpr float DeathDuration = 0.6f;
/// How long a health bar stays up above an enemy after it was hit.
constexpr float DamageFlashSeconds = 2.0f;
/// Where the enemy's eyes are, for sight and for the muzzle.
constexpr float EnemyEyeHeight = 1.5f;
constexpr float HeavyEyeHeight = 2.1f;
constexpr float BossEyeHeight = 3.4f;
constexpr float SwarmerEyeHeight = 1.05f;
/// How far above the head the ground probe starts. A step up a valley wall must not start inside it.
constexpr float GroundProbeUp = 6.0f;
/// How far the ground probe reaches.
constexpr float GroundProbeDown = 400.0f;
/// A heavy is a walking tank, so its body and collision capsule are deliberately larger than a
/// trooper's. Both dimensions are diameters/heights in metres, matching CollisionShape::SetCapsule.
constexpr float HeavyDiameter = 1.1f;
constexpr float HeavyHeight = 2.5f;
constexpr float BossDiameter = 2.2f;
constexpr float BossHeight = 4.5f;
constexpr float SwarmerDiameter = 0.35f;
constexpr float SwarmerHeight = 1.35f;
constexpr float SwarmerVisualScale = 0.72f;
constexpr float SwarmerRange = 16.0f;
constexpr float SwarmerStandoff = 2.5f;
constexpr float MinStandoff = 18.0f;
constexpr float MaxStandoff = 24.5f;
constexpr float SwarmerGenMinStandoff = 9.5f;
constexpr float SwarmerGenMaxStandoff = 13.0f;
constexpr float ObjectiveLosMargin = 3.0f;
constexpr float TargetScanInterval = 0.30f;
constexpr float BaseStructureQueryRadiusSq = 160.0f * 160.0f;
constexpr float RepositionHopHeight = 3.2f;
constexpr float RepositionUpCheckDist = 5.0f;
constexpr float HopDecayRate = 16.0f;

float MinGeneratorStandoff(EnemyKind kind)
{
    return kind == EnemyKind::Swarmer ? SwarmerGenMinStandoff : MinStandoff;
}

float MaxGeneratorStandoff(EnemyKind kind)
{
    return kind == EnemyKind::Swarmer ? SwarmerGenMaxStandoff : MaxStandoff;
}

void SetYawIfChanged(Node* node, const Vector3& dir)
{
    if (!node)
        return;
    const Quaternion targetRot(atan2f(dir.x_, dir.z_) / M_DEGTORAD, Vector3::UP);
    if (Abs(node->GetRotation().DotProduct(targetRot)) < 0.99998f)
        node->SetRotation(targetRot);
}

float HorizontalDistance(const Vector3& a, const Vector3& b)
{
    return Vector3(b.x_ - a.x_, 0.0f, b.z_ - a.z_).Length();
}

/// The launch direction that lands a projectile of this speed on a target, at this gravity.
///
/// A grenade enemy that aims straight at a player forty metres away lands the shot at their feet
/// every time, which reads as broken rather than as a lob. The low-angle solution is used; when the
/// target is out of reach the shot is aimed straight and simply falls short, which looks right.
Vector3 BallisticDirection(const Vector3& origin, const Vector3& target, float speed, float gravity)
{
    const Vector3 delta = target - origin;
    const float horizontal = Vector3(delta.x_, 0.0f, delta.z_).Length();
    if (horizontal < 0.1f || speed <= 0.0f || gravity <= 0.0f)
        return delta.Normalized();

    const float v2 = speed * speed;
    const float root = v2 * v2 - gravity * (gravity * horizontal * horizontal + 2.0f * delta.y_ * v2);
    if (root < 0.0f)
        return delta.Normalized();

    const float angle = atanf((v2 - sqrtf(root)) / (gravity * horizontal));
    const Vector3 flat = Vector3(delta.x_, 0.0f, delta.z_) / horizontal;
    return (flat * cosf(angle) + Vector3::UP * sinf(angle)).Normalized();
}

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

Vector3 ObjectiveAimPoint(Node* objective)
{
    if (!objective)
        return Vector3::ZERO;
    if (auto* structure = objective->GetComponent<Structure>())
        return structure->GetAimPosition();
    return objective->GetWorldPosition();
}

bool IsObjectivePlayerLayer(Node* objective)
{
    if (!objective)
        return false;
    if (auto* body = objective->GetComponent<RigidBody>())
        return (body->GetCollisionLayer() & Layer::Player) != 0;
    if (auto* structure = objective->GetComponent<Structure>())
        return structure->GetRole() == StructureRole::TransmissionStation;
    return false;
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
    Scene* scene = node_->GetScene();
    if (scene)
    {
        ea::vector<Node*> players;
        scene->GetChildrenWithComponent(players, PlayerController::GetTypeStatic(), true);
        if (!players.empty())
            player_ = players.front();
    }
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

bool Enemy::GetGeneratorBounds(Vector3& outMin, Vector3& outMax) const
{
    if (!generator_)
        return false;

    if (genBoundsValid_ && genBoundsTarget_ == generator_)
    {
        outMin = genBoundsMin_;
        outMax = genBoundsMax_;
        return true;
    }

    if (auto* shape = generator_->GetComponent<CollisionShape>())
    {
        const BoundingBox box = shape->GetWorldBoundingBox();
        if (box.Defined())
        {
            genBoundsTarget_ = generator_;
            genBoundsMin_ = box.min_;
            genBoundsMax_ = box.max_;
            genBoundsValid_ = true;
            outMin = genBoundsMin_;
            outMax = genBoundsMax_;
            return true;
        }
    }

    const Vector3 pos = generator_->GetWorldPosition();
    const Vector3 half(2.75f, 2.75f, 2.75f);
    genBoundsTarget_ = generator_;
    genBoundsMin_ = pos - half;
    genBoundsMax_ = pos + half;
    genBoundsValid_ = true;
    outMin = genBoundsMin_;
    outMax = genBoundsMax_;
    return true;
}

bool Enemy::IntersectsGeneratorPadded(const Vector3& from, const Vector3& to, float pad) const
{
    if (!node_ || !generator_)
        return false;

    const Vector3 genPos = generator_->GetWorldPosition();
    if (Abs(from.x_ - genPos.x_) > 18.0f && Abs(to.x_ - genPos.x_) > 18.0f)
        return false;
    if (Abs(from.z_ - genPos.z_) > 18.0f && Abs(to.z_ - genPos.z_) > 18.0f)
        return false;

    Vector3 genMin, genMax;
    if (!GetGeneratorBounds(genMin, genMax))
        return false;

    const float myMinY = Min(from.y_, to.y_);
    const float myMaxY = Max(from.y_, to.y_) + GetHeight();
    if (myMaxY < genMin.y_ - 0.5f || myMinY > genMax.y_ + 0.5f)
        return false;

    const BoundingBox flatGen(
        Vector3(genMin.x_ - pad, -1.0f, genMin.z_ - pad),
        Vector3(genMax.x_ + pad, 1.0f, genMax.z_ + pad));
    const Vector3 fromFlat(from.x_, 0.0f, from.z_);
    const Vector3 toFlat(to.x_, 0.0f, to.z_);
    if (flatGen.IsInside(fromFlat) != OUTSIDE || flatGen.IsInside(toFlat) != OUTSIDE)
        return true;

    const Vector3 delta = toFlat - fromFlat;
    const float dist = delta.Length();
    if (dist < 1e-4f)
        return false;

    return Ray(fromFlat, delta / dist).HitDistance(flatGen) <= dist;
}

void Enemy::EnforceGeneratorSeparation()
{
    if (!node_ || !generator_ || !IsAlive())
        return;

    const Vector3 curPos = node_->GetWorldPosition();
    const Vector3 genPos = generator_->GetWorldPosition();
    if (Abs(curPos.x_ - genPos.x_) > 16.0f || Abs(curPos.z_ - genPos.z_) > 16.0f)
        return;

    Vector3 genMin, genMax;
    if (!GetGeneratorBounds(genMin, genMax))
        return;

    Vector3 pos = curPos;
    if (pos.y_ + GetHeight() < genMin.y_ - 0.5f || pos.y_ > genMax.y_ + 0.5f)
        return;

    const float pad = GetBodyRadius() + 0.45f;
    const float minX = genMin.x_ - pad;
    const float maxX = genMax.x_ + pad;
    const float minZ = genMin.z_ - pad;
    const float maxZ = genMax.z_ + pad;

    if (pos.x_ <= minX || pos.x_ >= maxX || pos.z_ <= minZ || pos.z_ >= maxZ)
        return;

    const float dLeft = pos.x_ - minX;
    const float dRight = maxX - pos.x_;
    const float dBack = pos.z_ - minZ;
    const float dFront = maxZ - pos.z_;

    float minPen = dLeft;
    int edge = 0;
    if (dRight < minPen) { minPen = dRight; edge = 1; }
    if (dBack < minPen) { minPen = dBack; edge = 2; }
    if (dFront < minPen) { edge = 3; }

    if (edge == 0) pos.x_ = minX;
    else if (edge == 1) pos.x_ = maxX;
    else if (edge == 2) pos.z_ = minZ;
    else pos.z_ = maxZ;

    node_->SetWorldPosition(OnGround(pos) + Vector3(0.0f, currentHopOffset_, 0.0f));
}

Vector3 Enemy::PlayerAimPoint() const
{
    return player_ ? player_->GetWorldPosition() + Vector3(0.0f, 1.2f, 0.0f) : Vector3::ZERO;
}

Vector3 Enemy::OnGround(const Vector3& position) const
{
    Scene* scene = node_->GetScene();
    auto* physics = scene ? scene->GetComponent<PhysicsWorld>() : nullptr;
    if (!physics)
        return position;

    PhysicsRaycastResult result;
    const Vector3 origin(position.x_, position.y_ - currentHopOffset_ + GroundProbeUp, position.z_);
    // Short probe first to limit Bullet BVH traversal on normal ground; fall back to full 400 m drop only on cliffs.
    physics->RaycastSingle(result, Ray(origin, Vector3::DOWN), GroundProbeUp + 18.0f, Layer::World);
    if (!result.body_)
        physics->RaycastSingle(result, Ray(origin, Vector3::DOWN), GroundProbeDown, Layer::World);
    if (result.body_)
        return Vector3(position.x_, result.position_.y_, position.z_);

    return position;
}

bool Enemy::HasClearWorldLOSFrom(const Vector3& basePos, const Vector3& target, float targetMargin) const
{
    const Vector3 eye = basePos + Vector3(0.0f, EyeHeight(), 0.0f);
    const Vector3 toTarget = target - eye;
    const float distance = toTarget.Length();
    if (distance < 0.05f)
        return true;

    Scene* scene = node_ ? node_->GetScene() : nullptr;
    auto* physics = scene ? scene->GetComponent<PhysicsWorld>() : nullptr;
    if (!physics)
        return true;

    const float rayDist = Max(distance - targetMargin, 0.0f);
    if (rayDist <= 1e-4f)
        return true;

    PhysicsRaycastResult result;
    physics->RaycastSingle(result, Ray(eye, toTarget / distance), rayDist, Layer::World);
    return result.body_ == nullptr;
}

bool Enemy::HasClearWorldLOS(const Vector3& target, float targetMargin) const
{
    return node_ ? HasClearWorldLOSFrom(node_->GetWorldPosition(), target, targetMargin) : false;
}

bool Enemy::HasObjectiveClearWorldLOS()
{
    if (!node_ || !generator_)
        return false;

    const Vector3 pos = node_->GetWorldPosition();
    if (objectiveLosValid_ && objectiveLosTarget_ == generator_)
    {
        // Layer::World is static. Refresh at ~3.3 Hz when stationary, and cap moving refreshes at ~5.5 Hz.
        const float movedSq = (pos - objectiveLosPos_).LengthSquared();
        const float elapsed = 0.30f - objectiveLosTimer_;
        if (objectiveLosTimer_ > 0.0f && (elapsed < 0.18f || movedSq <= 1.0f))
            return objectiveLosClear_;
    }

    objectiveLosClear_ = HasClearWorldLOS(ObjectiveAimPoint(generator_), ObjectiveLosMargin);
    objectiveLosTarget_ = generator_;
    objectiveLosPos_ = pos;
    objectiveLosTimer_ = 0.30f;
    objectiveLosValid_ = true;
    return objectiveLosClear_;
}

Vector3 Enemy::SteerTowardObjective(const Vector3& pos, const Vector3& toGen, float horizDist,
    float step, bool wideAngles)
{
    if (horizDist <= 1e-4f)
        return Vector3::ZERO;

    const Vector3 baseDir = toGen / horizDist;
    if (steerProbeTimer_ <= 0.0f)
    {
        const float probeDist = Max(step + 0.5f, desc_.speed_ * 0.15f + 0.45f);
        const float angles5[5] = { 0.0f, 45.0f, -45.0f, 80.0f, -80.0f };
        const float angles3[3] = { 0.0f, 45.0f, -45.0f };
        const float* angles = wideAngles ? angles5 : angles3;
        const int count = wideAngles ? 5 : 3;

        Vector3 chosen = Vector3::ZERO;
        for (int i = 0; i < count; ++i)
        {
            const float angle = angles[i];
            const Vector3 cand = angle == 0.0f ? baseDir : (Quaternion(angle, Vector3::UP) * baseDir);
            if (IsMoveClear(cand, probeDist))
            {
                chosen = cand;
                break;
            }
        }

        steerDir_ = chosen;
        steerProbeTimer_ = (chosen.LengthSquared() > 1e-4f) ? 0.18f : 0.40f;
    }

    if (steerDir_.LengthSquared() <= 1e-4f)
        return Vector3::ZERO;

    const Vector3 nextPos = pos + steerDir_ * step;
    if (IntersectsGeneratorPadded(pos, nextPos, GetBodyRadius() + 0.55f))
    {
        steerDir_ = Vector3::ZERO;
        steerProbeTimer_ = 0.0f;
        return Vector3::ZERO;
    }
    if (!desc_.guardOnly_ && generator_)
    {
        Health* objHealth = generator_->GetComponent<Health>();
        if (!objHealth || objHealth->IsAlive())
        {
            const Vector3 genPos = generator_->GetWorldPosition();
            const float curDist = HorizontalDistance(pos, genPos);
            const float nextDist = HorizontalDistance(nextPos, genPos);
            const float minAllowed = Min(curDist, MinGeneratorStandoff(desc_.kind_));
            if (nextDist < minAllowed - 1e-3f)
            {
                steerDir_ = Vector3::ZERO;
                steerProbeTimer_ = 0.0f;
                return Vector3::ZERO;
            }
        }
    }

    return steerDir_;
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
    const float effectiveSight = (desc_.kind_ == EnemyKind::Swarmer)
        ? Min(desc_.sightRange_, SwarmerRange + 2.0f)
        : desc_.sightRange_;
    float bestDistSq = effectiveSight * effectiveSight;
    Node* best = nullptr;

    if (player_ && playerHealth_ && playerHealth_->IsAlive())
    {
        const Vector3 pAim = PlayerAimPoint();
        const float dSq = (pAim - eye).LengthSquared();
        if (dSq <= bestDistSq && CanSee(pAim, 0.6f))
        {
            bestDistSq = dSq;
            best = player_.Get();
            outIsPlayer = true;
            outAimPoint = pAim;
        }
    }

    if (generator_ && node_)
    {
        const float genDistSq = (node_->GetWorldPosition() - generator_->GetWorldPosition()).LengthSquared();
        if (genDistSq > BaseStructureQueryRadiusSq)
            return best;
    }

    static WeakPtr<Scene> cachedScanScene;
    static float cachedScanTime = -1.0f;
    static unsigned cachedChildCount = 0;
    static ea::vector<WeakPtr<Node>> cachedTurrets;
    static ea::vector<WeakPtr<Node>> cachedBeacons;

    const float sceneTime = scene->GetElapsedTime();
    const unsigned childCount = scene->GetNumChildren(false);
    if (cachedScanScene.Get() != scene || cachedChildCount != childCount
        || sceneTime < cachedScanTime || (sceneTime - cachedScanTime) >= 0.10f)
    {
        cachedScanScene = scene;
        cachedScanTime = sceneTime;
        cachedChildCount = childCount;
        cachedTurrets.clear();
        cachedBeacons.clear();

        ea::vector<Node*> turrets;
        scene->GetChildrenWithComponent(turrets, AutoTurret::GetTypeStatic(), false);
        for (Node* tNode : turrets)
            cachedTurrets.push_back(WeakPtr<Node>(tNode));

        ea::vector<Node*> beacons;
        scene->GetChildrenWithComponent(beacons, HealingBeacon::GetTypeStatic(), false);
        for (Node* bNode : beacons)
            cachedBeacons.push_back(WeakPtr<Node>(bNode));
    }

    for (const WeakPtr<Node>& tWeak : cachedTurrets)
    {
        Node* tNode = tWeak.Get();
        auto* turret = tNode ? tNode->GetComponent<AutoTurret>() : nullptr;
        if (!turret || turret->GetFaction() != TurretFaction::Friendly
            || !turret->IsBuilt() || !turret->GetHealth())
            continue;

        Node* headNode = turret->GetHealth()->GetNode();
        if (!headNode)
            continue;

        const Vector3 tAim = headNode->GetWorldPosition() + Vector3(0.0f, 0.75f, 0.0f);
        const float dSq = (tAim - eye).LengthSquared();
        if (dSq < bestDistSq && CanSee(tAim, 1.8f))
        {
            bestDistSq = dSq;
            best = headNode;
            outIsPlayer = false;
            outAimPoint = tAim;
        }
    }

    for (const WeakPtr<Node>& bWeak : cachedBeacons)
    {
        Node* bNode = bWeak.Get();
        auto* beacon = bNode ? bNode->GetComponent<HealingBeacon>() : nullptr;
        if (!beacon || !beacon->IsAlive())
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

void Enemy::Walk(float timeStep)
{
    if (!node_)
        return;

    const Vector3 position = node_->GetWorldPosition();

    if (!desc_.guardOnly_ && generator_)
    {
        Health* objHealth = generator_->GetComponent<Health>();
        if (!objHealth || objHealth->IsAlive())
        {
            const float maxStandoff = MaxGeneratorStandoff(desc_.kind_);
            const Vector3 genPos = generator_->GetWorldPosition();
            Vector3 toGen = genPos - position;
            toGen.y_ = 0.0f;
            const float genDist = toGen.Length();
            if (genDist <= maxStandoff && HasObjectiveClearWorldLOS())
            {
                inside_ = true;
                if (genDist > 1e-4f)
                {
                    const Vector3 dir = toGen / genDist;
                    node_->SetRotation(Quaternion(atan2f(dir.x_, dir.z_) / M_DEGTORAD, Vector3::UP));
                }
                EnforceGeneratorSeparation();
                return;
            }
        }
    }

    if (waypoint_ >= route_.size())
    {
        if (desc_.guardOnly_)
        {
            if (!route_.empty())
            {
                Vector3 toPost = route_.back() - position;
                toPost.y_ = 0.0f;
                const float dist = toPost.Length();
                if (dist > desc_.waypointRadius_ * 2.0f)
                {
                    const Vector3 direction = toPost / dist;
                    const Vector3 nextPos = position + direction * (desc_.speed_ * timeStep);
                    Vector3 groundedPos = nextPos;
                    if (groundSnapTimer_ <= 0.0f || currentHopOffset_ > 0.0f)
                    {
                        groundedPos = OnGround(nextPos);
                        groundSnapTimer_ = 0.15f;
                    }
                    node_->SetWorldPosition(groundedPos + Vector3(0.0f, currentHopOffset_, 0.0f));
                    SetYawIfChanged(node_, direction);
                    EnforceGeneratorSeparation();
                }
            }
        }
        else if (generator_)
        {
            Health* objHealth = generator_->GetComponent<Health>();
            if (objHealth && !objHealth->IsAlive())
            {
                inside_ = true;
                EnforceGeneratorSeparation();
                return;
            }

            inside_ = false;
            const Vector3 genPos = generator_->GetWorldPosition();
            Vector3 toGen = genPos - position;
            toGen.y_ = 0.0f;
            const float dist = toGen.Length();
            if (dist > 1e-4f)
            {
                const float step = desc_.speed_ * timeStep;
                const Vector3 moveDir = SteerTowardObjective(position, toGen, dist, step, true);
                if (moveDir.LengthSquared() > 1e-4f)
                {
                    const Vector3 nextPos = position + moveDir * step;
                    Vector3 groundedPos = nextPos;
                    if (groundSnapTimer_ <= 0.0f || currentHopOffset_ > 0.0f)
                    {
                        groundedPos = OnGround(nextPos);
                        groundSnapTimer_ = 0.15f;
                    }
                    node_->SetWorldPosition(groundedPos + Vector3(0.0f, currentHopOffset_, 0.0f));
                    SetYawIfChanged(node_, moveDir);
                    EnforceGeneratorSeparation();

                    const Vector3 movedPos = node_->GetWorldPosition();
                    const float newDist = HorizontalDistance(movedPos, genPos);
                    if (newDist <= MaxGeneratorStandoff(desc_.kind_) && HasObjectiveClearWorldLOS())
                    {
                        inside_ = true;
                        Vector3 faceGen = genPos - movedPos;
                        faceGen.y_ = 0.0f;
                        if (faceGen.LengthSquared() > 1e-4f)
                        {
                            faceGen.Normalize();
                            node_->SetRotation(Quaternion(atan2f(faceGen.x_, faceGen.z_) / M_DEGTORAD, Vector3::UP));
                        }
                    }
                }
            }
        }
        else
        {
            inside_ = true;
            EnforceGeneratorSeparation();
        }
        return;
    }

    Vector3 toTarget = route_[waypoint_] - position;
    toTarget.y_ = 0.0f;
    const float distance = toTarget.Length();

    if (distance <= desc_.waypointRadius_)
    {
        ++waypoint_;
        steerDir_ = Vector3::ZERO;
        steerProbeTimer_ = 0.0f;
        if (waypoint_ >= route_.size() && !desc_.guardOnly_)
        {
            if (!generator_)
            {
                inside_ = true;
            }
            else
            {
                Health* objHealth = generator_->GetComponent<Health>();
                const float dist = HorizontalDistance(position, generator_->GetWorldPosition());
                if ((objHealth && !objHealth->IsAlive())
                    || (dist <= MaxGeneratorStandoff(desc_.kind_) && HasObjectiveClearWorldLOS()))
                    inside_ = true;
            }
        }
        return;
    }

    const Vector3 direction = toTarget / distance;
    const Vector3 nextPos = position + direction * (desc_.speed_ * timeStep);

    Vector3 groundedPos = nextPos;
    if (groundSnapTimer_ <= 0.0f || currentHopOffset_ > 0.0f)
    {
        groundedPos = OnGround(nextPos);
        groundSnapTimer_ = 0.15f;
    }
    node_->SetWorldPosition(groundedPos + Vector3(0.0f, currentHopOffset_, 0.0f));
    SetYawIfChanged(node_, direction);
    EnforceGeneratorSeparation();

    if (!desc_.guardOnly_ && generator_)
    {
        Health* objHealth = generator_->GetComponent<Health>();
        if (!objHealth || objHealth->IsAlive())
        {
            const Vector3 movedPos = node_->GetWorldPosition();
            const Vector3 genPos = generator_->GetWorldPosition();
            const float newDist = HorizontalDistance(movedPos, genPos);
            if (newDist <= MaxGeneratorStandoff(desc_.kind_) && HasObjectiveClearWorldLOS())
            {
                inside_ = true;
                Vector3 faceGen = genPos - movedPos;
                faceGen.y_ = 0.0f;
                if (faceGen.LengthSquared() > 1e-4f)
                {
                    faceGen.Normalize();
                    node_->SetRotation(Quaternion(atan2f(faceGen.x_, faceGen.z_) / M_DEGTORAD, Vector3::UP));
                }
            }
        }
    }
}

bool Enemy::IsMoveClear(const Vector3& dir, float dist) const
{
    if (!node_ || dist <= 0.0f)
        return false;

    const Vector3 pos = node_->GetWorldPosition();
    const Vector3 nextPos = pos + dir * dist;
    if (IntersectsGeneratorPadded(pos, nextPos, GetBodyRadius() + 0.55f))
        return false;

    if (!desc_.guardOnly_ && generator_)
    {
        Health* objHealth = generator_->GetComponent<Health>();
        if (!objHealth || objHealth->IsAlive())
        {
            const Vector3 genPos = generator_->GetWorldPosition();
            const float curDist = HorizontalDistance(pos, genPos);
            const float nextDist = HorizontalDistance(nextPos, genPos);
            const float minAllowed = Min(curDist, MinGeneratorStandoff(desc_.kind_));
            if (nextDist < minAllowed - 1e-3f)
                return false;
        }
    }

    Scene* scene = node_->GetScene();
    auto* physics = scene ? scene->GetComponent<PhysicsWorld>() : nullptr;
    if (!physics)
        return true;

    const float eyeH = EyeHeight();
    PhysicsRaycastResult wallHit;
    physics->RaycastSingle(wallHit, Ray(pos + Vector3(0.0f, eyeH, 0.0f), dir), dist, Layer::World);
    if (wallHit.body_)
        return false;

    const Vector3 probe = pos + dir * Min(dist, 2.0f);
    PhysicsRaycastResult groundHit;
    physics->RaycastSingle(groundHit, Ray(probe + Vector3(0.0f, GroundProbeUp, 0.0f), Vector3::DOWN),
        GroundProbeUp + 6.0f + currentHopOffset_, Layer::World);
    if (!groundHit.body_ || Abs(groundHit.position_.y_ - (pos.y_ - currentHopOffset_)) > 2.5f)
        return false;

    return true;
}

void Enemy::ChooseRepositionDirection(const Vector3& targetPos)
{
    if (!node_)
        return;

    const Vector3 pos = node_->GetWorldPosition();
    Vector3 toTarget = targetPos - pos;
    toTarget.y_ = 0.0f;
    if (toTarget.LengthSquared() < 1e-4f)
        toTarget = node_->GetWorldRotation() * Vector3::FORWARD;
    else
        toTarget.Normalize();

    const Vector3 lateral = Vector3(-toTarget.z_, 0.0f, toTarget.x_).Normalized() * strafeSign_;
    const Vector3 candidates[6] = {
        lateral,
        -lateral,
        (lateral + toTarget).Normalized(),
        (-lateral + toTarget).Normalized(),
        (lateral - toTarget).Normalized(),
        (-lateral - toTarget).Normalized(),
    };

    for (const Vector3& cand : candidates)
    {
        if (IsMoveClear(cand, 3.5f))
        {
            repositionDir_ = cand;
            strafeSign_ = -strafeSign_;
            return;
        }
    }

    for (const Vector3& cand : candidates)
    {
        if (IsMoveClear(cand, 1.8f))
        {
            repositionDir_ = cand;
            strafeSign_ = -strafeSign_;
            return;
        }
    }

    repositionDir_ = lateral;
    strafeSign_ = -strafeSign_;
}

void Enemy::Strafe(float timeStep)
{
    if (!node_ || desc_.strafeSpeed_ <= 0.0f)
        return;

    const float prevSign = strafeSign_;
    strafeOffset_ += strafeSign_ * desc_.strafeSpeed_ * timeStep;
    if (Abs(strafeOffset_) >= desc_.strafeRange_)
        strafeSign_ = -strafeSign_;

    // Sideways relative to where the enemy faces (ShootAt turns it to the player every step).
    const Vector3 forward = node_->GetWorldRotation() * Vector3::FORWARD;
    const Vector3 side = forward.CrossProduct(Vector3::UP).Normalized() * strafeSign_;
    const float checkDist = desc_.strafeSpeed_ * 0.6f + 0.6f;
    const Vector3 pos = node_->GetWorldPosition();

    if (IntersectsGeneratorPadded(pos, pos + side * checkDist, GetBodyRadius() + 0.55f))
    {
        strafeSign_ = -strafeSign_;
        strafeCheckTimer_ = 0.0f;
        return;
    }

    if (!desc_.guardOnly_ && generator_)
    {
        Health* objHealth = generator_->GetComponent<Health>();
        if (!objHealth || objHealth->IsAlive())
        {
            const Vector3 genPos = generator_->GetWorldPosition();
            const float curDist = HorizontalDistance(pos, genPos);
            const float nextDist = HorizontalDistance(pos + side * checkDist, genPos);
            const float minAllowed = Min(curDist, MinGeneratorStandoff(desc_.kind_));
            if (nextDist < minAllowed - 1e-3f)
            {
                strafeSign_ = -strafeSign_;
                strafeCheckTimer_ = 0.0f;
                return;
            }
        }
    }

    // A wall right beside the firing spot flips the shuffle instead of being walked through.
    if (strafeCheckTimer_ <= 0.0f || strafeSign_ != prevSign)
    {
        strafeCheckTimer_ = 0.10f;
        strafeBlockedCached_ = false;
        Scene* scene = node_->GetScene();
        auto* physics = scene ? scene->GetComponent<PhysicsWorld>() : nullptr;
        if (physics)
        {
            PhysicsRaycastResult result;
            const Vector3 chest = pos + Vector3(0.0f, EyeHeight(), 0.0f);
            physics->RaycastSingle(result, Ray(chest, side), checkDist, Layer::World);
            if (result.body_)
                strafeBlockedCached_ = true;
        }
    }
    if (strafeBlockedCached_)
    {
        strafeSign_ = -strafeSign_;
        strafeCheckTimer_ = 0.0f;
        return;
    }

    const Vector3 nextPos = pos + side * (desc_.strafeSpeed_ * timeStep);
    Vector3 groundedPos = nextPos;
    if (groundSnapTimer_ <= 0.0f || currentHopOffset_ > 0.0f)
    {
        groundedPos = OnGround(nextPos);
        groundSnapTimer_ = 0.15f;
    }
    node_->SetWorldPosition(groundedPos + Vector3(0.0f, currentHopOffset_, 0.0f));
    EnforceGeneratorSeparation();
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
    return BallisticDirection(eye, target, projectileSpeed_, gravity);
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

    const bool isStationaryObjective = (target == generator_) || (target->GetComponent<Structure>() != nullptr);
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

            const Vector3 fbPos = fallbackGenerator_->GetWorldPosition();
            route_.clear();
            if (Abs(fbPos.z_ + 870.0f) < 35.0f)
            {
                const float gateSign = (node_->GetWorldPosition().x_ < 0.0f) ? -1.0f : 1.0f;
                route_.push_back(Vector3(gateSign * 110.0f, 1.0f, -880.0f));
                route_.push_back(Vector3(gateSign * 45.0f, 1.0f, -880.0f));
                route_.push_back(Vector3(0.0f, 1.0f, -870.0f));
            }
            else
            {
                route_.push_back(fbPos);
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
            const float effectiveSight = (desc_.kind_ == EnemyKind::Swarmer)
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
        if (tookDamage)
        {
            // Super-aggro: damage skips the patience wait entirely.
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

Node* CreateEnemy(Scene* scene, const EnemyDesc& desc, const ea::vector<Vector3>& route,
    Node* generator, Material* material)
{
    auto* cache = scene->GetContext()->GetSubsystem<ResourceCache>();

    Node* node = scene->CreateChild("Enemy");

    // Placed on the ground at the head of its route. The first walking step would snap it anyway,
    // but until then it would stand at y = 0, which on a 130 m map is often inside a hill.
    Vector3 spawn = route.empty() ? Vector3::ZERO : route.front();
    if (auto* physics = scene->GetComponent<PhysicsWorld>())
    {
        PhysicsRaycastResult result;
        physics->RaycastSingle(result, Ray(spawn + Vector3(0.0f, 200.0f, 0.0f), Vector3::DOWN), 600.0f,
            Layer::World);
        if (result.body_)
            spawn.y_ = result.position_.y_;
    }
    node->SetWorldPosition(spawn);

    const bool heavy = desc.kind_ == EnemyKind::Heavy;
    const bool boss = desc.kind_ == EnemyKind::Boss;
    const bool swarmer = desc.kind_ == EnemyKind::Swarmer;
    const float diameter = boss ? BossDiameter : (heavy ? HeavyDiameter : (swarmer ? SwarmerDiameter : Tuning::PlayerDiameter));
    const float height = boss ? BossHeight : (heavy ? HeavyHeight : (swarmer ? SwarmerHeight : Tuning::PlayerHeight));
    const float radius = diameter * 0.5f;
    const float cylinderHeight = Max(0.05f, height - diameter);

    auto* materials = scene->GetContext()->GetSubsystem<MaterialLibrary>();
    Material* slot0Material = material;
    if (boss && materials)
        slot0Material = materials->Get("boss");

    const char* modelPath = boss ? "Models/boss.mdl" : (heavy ? "Models/mech.mdl" : "Models/trooper.mdl");
    const char* stem = boss ? "boss" : (heavy ? "mech" : "trooper");
    Model* m3Model = cache ? cache->GetResource<Model>(modelPath) : nullptr;

    if (m3Model)
    {
        Node* visual = node->CreateChild("Visual");
        if (swarmer)
            visual->SetScale(Vector3::ONE * SwarmerVisualScale);
        auto* staticModel = visual->CreateComponent<StaticModel>();
        staticModel->SetModel(m3Model);
        if (swarmer)
            staticModel->SetCastShadows(false);
        if (slot0Material)
            staticModel->SetMaterial(0, slot0Material);
        else if (Material* m0 = cache->GetResource<Material>(Format("Materials/%s_body_Lit.xml", stem)))
            staticModel->SetMaterial(0, m0);
        if (Material* m1 = cache->GetResource<Material>(Format("Materials/%s_structure_Lit.xml", stem)))
            staticModel->SetMaterial(1, m1);
        if (Material* m2 = cache->GetResource<Material>(Format("Materials/%s_accent_Lit.xml", stem)))
            staticModel->SetMaterial(2, m2);
    }
    else if (swarmer)
    {
        Node* visual = node->CreateChild("Visual");
        visual->SetPosition(Vector3(0.0f, height * 0.5f, 0.0f));
        visual->SetScale(Vector3(diameter * 1.4f, height, diameter * 1.4f));
        auto* staticModel = visual->CreateComponent<StaticModel>();
        staticModel->SetModel(cache ? cache->GetResource<Model>("Models/Box.mdl") : nullptr);
        staticModel->SetMaterial(slot0Material);
        staticModel->SetCastShadows(false);
    }
    else
    {
        Node* body = node->CreateChild("Body");
        body->SetPosition(Vector3(0.0f, height * 0.5f, 0.0f));

        Node* trunk = body->CreateChild("Trunk");
        auto* trunkModel = trunk->CreateComponent<StaticModel>();
        trunkModel->SetModel(cache->GetResource<Model>("Models/Cylinder.mdl"));
        trunkModel->SetMaterial(slot0Material);
        trunk->SetScale(Vector3(diameter, cylinderHeight, diameter));

        for (int i = 0; i < 2; ++i)
        {
            Node* cap = body->CreateChild("Cap");
            auto* capModel = cap->CreateComponent<StaticModel>();
            capModel->SetModel(cache->GetResource<Model>("Models/Sphere.mdl"));
            capModel->SetMaterial(slot0Material);
            cap->SetScale(Vector3(diameter, diameter, diameter));
            cap->SetPosition(Vector3(0.0f, (i == 0 ? -0.5f : 0.5f) * cylinderHeight, 0.0f));
        }

        if (heavy || boss)
        {
            Material* armorMaterial = materials ? materials->Get("structure") : slot0Material;
            Model* boxModel = cache->GetResource<Model>("Models/Box.mdl");
            for (int side = -1; side <= 1; side += 2)
            {
                Node* plate = body->CreateChild("ArmorPlate");
                auto* plateModel = plate->CreateComponent<StaticModel>();
                plateModel->SetModel(boxModel);
                plateModel->SetMaterial(armorMaterial);
                plate->SetScale(Vector3(diameter * 0.5f, cylinderHeight * 0.6f, diameter * 1.45f));
                plate->SetPosition(Vector3((float)side * (diameter * 0.5f + diameter * 0.12f), 0.0f, 0.0f));
            }
        }

        Node* head = node->CreateChild("Head");
        auto* headModel = head->CreateComponent<StaticModel>();
        headModel->SetModel(cache->GetResource<Model>("Models/Sphere.mdl"));
        headModel->SetMaterial(slot0Material);
        head->SetScale(Vector3(radius * 1.6f, radius * 1.6f, radius * 1.6f));
        head->SetPosition(Vector3(0.0f, height - radius, 0.0f));
    }

    // Hit points before the Enemy component, whose Start() reads them.
    auto* hitPoints = node->CreateComponent<Health>();
    hitPoints->SetMax(desc.health_ > 0.0f ? desc.health_ : 1.0f, true);

    // Kinematic: moved by setting the node's position, hit by rays, and solid to the player.
    auto* rigidBody = node->CreateComponent<RigidBody>();
    rigidBody->SetKinematic(true);
    rigidBody->SetCollisionLayerAndMask(Layer::Enemy,
        Layer::World | Layer::Player | Layer::Enemy | Layer::Projectile);

    auto* shape = node->CreateComponent<CollisionShape>();
    shape->SetCapsule(diameter, height, Vector3(0.0f, height * 0.5f, 0.0f));

    auto* holder = node->CreateComponent<WeaponHolder>();
    // The enemy carries its own weapon rows (CombatTuning::EnemyChaingun / EnemyGrenadeLauncher /
    // HeavyCannon / BossCannon): weaker, slower and wider than the player's copy of the same shape.
    WeaponDesc weapon = CombatTuning::EnemyChaingun();
    if (desc.weapon_ == EnemyWeapon::GrenadeLauncher)
        weapon = CombatTuning::EnemyGrenadeLauncher();
    else if (desc.weapon_ == EnemyWeapon::Spinfusor)
        weapon = CombatTuning::EnemySpinfusor();
    else if (desc.weapon_ == EnemyWeapon::HeavyCannon)
        weapon = CombatTuning::HeavyCannon();
    else if (desc.weapon_ == EnemyWeapon::BossCannon)
        weapon = CombatTuning::BossCannon();
    else if (desc.weapon_ == EnemyWeapon::Shotgun)
        weapon = CombatTuning::SwarmerShotgun();
    holder->SetWeapon(0, weapon);
    holder->SelectSlot(0);
    // Shots hit the world and the player. Deliberately not Enemy: enemies do not shoot each other.
    holder->SetHitMask(Layer::World | Layer::Player);

    auto* enemy = node->CreateComponent<Enemy>();
    if (enemy)
        enemy->Setup(desc, route, generator);

    return node;
}

}
