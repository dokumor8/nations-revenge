#include "World/Enemy.h"

#include <Urho3D/Core/CoreEvents.h>

#include "World/HealPack.h"
#include "World/WeaponDrop.h"
#include <Urho3D/Graphics/Material.h>
#include <Urho3D/Graphics/Model.h>
#include <Urho3D/Graphics/StaticModel.h>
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
#include "World/HealingBeacon.h"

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
    strafeOffset_ = 0.0f;
    strafeSign_ = 1.0f;
    damageFlash_ = 0.0f;
    alert_ = 0.0f;
    heavyPhase_ = HeavyPhase::Ignoring;
    patienceTimer_ = desc_.heavyPatience_;
    lostSightTimer_ = 0.0f;
    lastHealth_ = -1.0f;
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
    return desc_.kind_ == EnemyKind::Heavy ? HeavyHeight : Tuning::PlayerHeight;
}

Vector3 Enemy::Eye() const
{
    float h = EnemyEyeHeight;
    if (desc_.kind_ == EnemyKind::Boss)
        h = BossEyeHeight;
    else if (desc_.kind_ == EnemyKind::Heavy)
        h = HeavyEyeHeight;
    return node_->GetWorldPosition() + Vector3(0.0f, h, 0.0f);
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
    const Vector3 origin = position + Vector3(0.0f, GroundProbeUp, 0.0f);
    physics->RaycastSingle(result, Ray(origin, Vector3::DOWN), GroundProbeDown, Layer::World);
    if (result.body_)
        return Vector3(position.x_, result.position_.y_, position.z_);

    return position;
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
    physics->RaycastSingle(result, Ray(eye, toTarget / distance), Max(distance - targetMargin, 0.0f), Layer::World);
    return !result.body_;
}

Node* Enemy::FindFriendlyTarget(bool& outIsPlayer, Vector3& outAimPoint) const
{
    outIsPlayer = false;
    outAimPoint = Vector3::ZERO;

    Scene* scene = node_ ? node_->GetScene() : nullptr;
    if (!scene)
        return nullptr;

    const Vector3 eye = Eye();
    float bestDistSq = desc_.sightRange_ * desc_.sightRange_;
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

    ea::vector<Node*> turrets;
    scene->GetChildrenWithComponent(turrets, AutoTurret::GetTypeStatic(), true);
    for (Node* tNode : turrets)
    {
        auto* turret = tNode ? tNode->GetComponent<AutoTurret>() : nullptr;
        if (!turret || !turret->IsBuilt() || !turret->GetHealth())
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

    ea::vector<Node*> beacons;
    scene->GetChildrenWithComponent(beacons, HealingBeacon::GetTypeStatic(), true);
    for (Node* bNode : beacons)
    {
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
    if (waypoint_ >= route_.size())
    {
        if (!desc_.guardOnly_)
            inside_ = true;
        return;
    }

    const Vector3 position = node_->GetWorldPosition();
    Vector3 toTarget = route_[waypoint_] - position;
    toTarget.y_ = 0.0f;
    const float distance = toTarget.Length();

    if (distance <= desc_.waypointRadius_)
    {
        ++waypoint_;
        if (waypoint_ >= route_.size() && !desc_.guardOnly_)
            inside_ = true;
        return;
    }

    const Vector3 direction = toTarget / distance;
    node_->SetWorldPosition(OnGround(position + direction * (desc_.speed_ * timeStep)));
    node_->SetRotation(Quaternion(atan2f(direction.x_, direction.z_) / M_DEGTORAD, Vector3::UP));
}

void Enemy::Strafe(float timeStep)
{
    if (!node_ || desc_.strafeSpeed_ <= 0.0f)
        return;

    strafeOffset_ += strafeSign_ * desc_.strafeSpeed_ * timeStep;
    if (Abs(strafeOffset_) >= desc_.strafeRange_)
        strafeSign_ = -strafeSign_;

    // Sideways relative to where the enemy faces (ShootAt turns it to the player every step).
    const Vector3 forward = node_->GetWorldRotation() * Vector3::FORWARD;
    const Vector3 side = forward.CrossProduct(Vector3::UP).Normalized() * strafeSign_;

    // A wall right beside the firing spot flips the shuffle instead of being walked through.
    Scene* scene = node_->GetScene();
    auto* physics = scene ? scene->GetComponent<PhysicsWorld>() : nullptr;
    if (physics)
    {
        PhysicsRaycastResult result;
        const Vector3 chest = node_->GetWorldPosition() + Vector3(0.0f, EnemyEyeHeight, 0.0f);
        physics->RaycastSingle(result, Ray(chest, side), desc_.strafeSpeed_ * 0.6f + 0.6f, Layer::World);
        if (result.body_)
        {
            strafeSign_ = -strafeSign_;
            return;
        }
    }

    node_->SetWorldPosition(OnGround(node_->GetWorldPosition() + side * (desc_.strafeSpeed_ * timeStep)));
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
    const Vector3 direction = AimAt(targetPoint);

    // Friendly targets (player, AutoTurret heads, HealingBeacons) live on Layer::Player;
    // the Home Base generator lives on Layer::Enemy.
    holder_->SetHitMask(friendlyTarget ? (Layer::World | Layer::Player) : (Layer::World | Layer::Enemy));
    holder_->SetAim(Eye(), direction);
    holder_->SetTriggerHeld(true);

    Vector3 flat(direction.x_, 0.0f, direction.z_);
    if (flat.LengthSquared() > 1e-4f)
        node_->SetRotation(Quaternion(atan2f(flat.x_, flat.z_) / M_DEGTORAD, Vector3::UP));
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
        // Every dead enemy leaves a heal pack where it fell, and its gun as a box (the heavy's
        // cannon stays on the tank: it is not something the player carries).
        if (Scene* scene = node_->GetScene())
        {
            SpawnHealPack(scene, node_->GetWorldPosition());
            WeaponDesc dropped;
            if (DroppedWeaponFor(desc_.weapon_, dropped))
                SpawnWeaponDrop(scene, node_->GetWorldPosition(), dropped,
                    Max(1, (int)(dropped.maxAmmo_ * Tuning::WeaponDropFraction)));
        }
        return;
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
    }
    else
    {
        damageFlash_ = Max(0.0f, damageFlash_ - timeStep);
        alert_ = Max(0.0f, alert_ - timeStep);
    }

    bool targetIsPlayer = false;
    Vector3 targetAimPoint;
    Node* friendlyTarget = FindFriendlyTarget(targetIsPlayer, targetAimPoint);
    const bool visible = friendlyTarget != nullptr;

    // At the generator: shoot it, and turn on nearby friendly targets while hurt or close enough.
    if (inside_)
    {
        const bool inTheWay = visible && (alert_ > 0.0f || !targetIsPlayer ||
            (friendlyTarget->GetWorldPosition() - node_->GetWorldPosition()).Length() <= desc_.guardRange_);
        if (inTheWay)
            ShootAt(friendlyTarget, targetAimPoint, true, targetIsPlayer);
        else if (generator_)
            ShootAt(generator_, generator_->GetWorldPosition(), false, false);
        else
            HoldFire();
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
                phaseTimer_ = desc_.fireSeconds_;
            }
            else
                Walk(timeStep);
            break;

        case Phase::Firing:
            if (!visible)
            {
                // Lost the line of fire: back to the march rather than shooting at the wall.
                phase_ = Phase::Walking;
                HoldFire();
                break;
            }
            ShootAt(friendlyTarget, targetAimPoint, true, targetIsPlayer);
            Strafe(timeStep);
            phaseTimer_ -= timeStep;
            if (phaseTimer_ <= 0.0f)
            {
                phase_ = Phase::Ignoring;
                phaseTimer_ = desc_.moveSeconds_;
                HoldFire();
            }
            break;

        case Phase::Ignoring:
            // Walking with the player deliberately ignored: this is the pause that lets them close in,
            // unless the enemy is hit, which ends the pause on the spot.
            HoldFire();
            phaseTimer_ -= timeStep;
            if (tookDamage || phaseTimer_ <= 0.0f)
            {
                phase_ = visible ? Phase::Firing : Phase::Walking;
                phaseTimer_ = desc_.fireSeconds_;
                break;
            }
            Walk(timeStep);
            break;
        }
    }

    const Vector3 curPos = node_->GetWorldPosition();
    const Vector3 delta = curPos - prevPosition_;
    if (!hasPrevPosition_ || delta.Length() / timeStep > 40.0f)
        velocity_ = Vector3::ZERO;
    else
        velocity_ = delta / timeStep;
    prevPosition_ = curPos;
    hasPrevPosition_ = true;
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
    const float diameter = boss ? BossDiameter : (heavy ? HeavyDiameter : Tuning::PlayerDiameter);
    const float height = boss ? BossHeight : (heavy ? HeavyHeight : Tuning::PlayerHeight);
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
        auto* staticModel = visual->CreateComponent<StaticModel>();
        staticModel->SetModel(m3Model);
        if (slot0Material)
            staticModel->SetMaterial(0, slot0Material);
        else if (Material* m0 = cache->GetResource<Material>(Format("Materials/%s_body_Lit.xml", stem)))
            staticModel->SetMaterial(0, m0);
        if (Material* m1 = cache->GetResource<Material>(Format("Materials/%s_structure_Lit.xml", stem)))
            staticModel->SetMaterial(1, m1);
        if (Material* m2 = cache->GetResource<Material>(Format("Materials/%s_accent_Lit.xml", stem)))
            staticModel->SetMaterial(2, m2);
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

