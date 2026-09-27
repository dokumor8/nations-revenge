#include "World/Enemy.h"

#include <Urho3D/Core/CoreEvents.h>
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
#include "Core/Tuning.h"
#include "Movement/PlayerController.h"

namespace Nr
{

namespace
{

/// How long a killed enemy takes to topple before it is removed.
constexpr float DeathDuration = 0.6f;
/// Where the enemy's eyes are, for sight and for the muzzle.
constexpr float EnemyEyeHeight = 1.5f;
/// How far above the head the ground probe starts. A step up a valley wall must not start inside it.
constexpr float GroundProbeUp = 6.0f;
/// How far the ground probe reaches.
constexpr float GroundProbeDown = 400.0f;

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

void Enemy::Setup(const EnemyDesc& desc, const ea::vector<Vector3>& path, Node* generator)
{
    desc_ = desc;
    path_ = path;
    generator_ = generator;
    waypoint_ = 0;
    inside_ = false;
    phase_ = Phase::Walking;
    phaseTimer_ = 0.0f;
    dead_ = false;
    deathTimer_ = 0.0f;
}

void Enemy::Start()
{
    health_ = node_->GetComponent<Health>();
    holder_ = node_->GetComponent<WeaponHolder>();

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
}

bool Enemy::IsAlive() const
{
    return health_ && health_->IsAlive();
}

Health* Enemy::GetHealth() const
{
    return health_;
}

Vector3 Enemy::Eye() const
{
    return node_->GetWorldPosition() + Vector3(0.0f, EnemyEyeHeight, 0.0f);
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

bool Enemy::CanSee(const Vector3& target) const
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
    physics->RaycastSingle(result, Ray(eye, toTarget / distance), Max(distance - 0.6f, 0.0f), Layer::World);
    return !result.body_;
}

void Enemy::Walk(float timeStep)
{
    if (waypoint_ >= path_.size())
    {
        inside_ = true;
        return;
    }

    const Vector3 position = node_->GetWorldPosition();
    Vector3 toTarget = path_[waypoint_] - position;
    toTarget.y_ = 0.0f;
    const float distance = toTarget.Length();

    if (distance <= desc_.waypointRadius_)
    {
        ++waypoint_;
        if (waypoint_ >= path_.size())
            inside_ = true;
        return;
    }

    const Vector3 direction = toTarget / distance;
    node_->SetWorldPosition(OnGround(position + direction * (desc_.speed_ * timeStep)));
    node_->SetRotation(Quaternion(atan2f(direction.x_, direction.z_) / M_DEGTORAD, Vector3::UP));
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

void Enemy::ShootAt(Node* target)
{
    if (!holder_ || !target)
        return;

    const bool atPlayer = target == player_.Get();
    const Vector3 targetPoint = atPlayer ? PlayerAimPoint() : target->GetWorldPosition();
    const Vector3 direction = AimAt(targetPoint);

    // The mask follows the target: the player is on the Player layer, the generator on Enemy. A
    // fixed mask would make one of the two invulnerable to this enemy, silently.
    holder_->SetHitMask(atPlayer ? (Layer::World | Layer::Player) : (Layer::World | Layer::Enemy));
    holder_->SetAim(Eye(), direction);
    holder_->SetTriggerHeld(true);

    Vector3 flat(direction.x_, 0.0f, direction.z_);
    if (flat.LengthSquared() > 1e-4f)
        node_->SetRotation(Quaternion(atan2f(flat.x_, flat.z_) / M_DEGTORAD, Vector3::UP));
}

void Enemy::HoldFire()
{
    if (holder_)
        holder_->SetTriggerHeld(false);
}

void Enemy::FixedUpdate(float timeStep)
{
    if (!node_ || timeStep <= 0.0f)
        return;

    if (dead_)
    {
        deathTimer_ = Max(0.0f, deathTimer_ - timeStep);
        return;
    }

    if (!IsAlive())
    {
        // Killed: stop shooting, stop blocking shots and movement, and topple. The node itself goes at
        // the end of the frame, where removing it is safe.
        dead_ = true;
        deathTimer_ = DeathDuration;
        HoldFire();
        if (auto* body = node_->GetComponent<RigidBody>())
            body->SetCollisionLayerAndMask(0, 0);
        const float yaw = node_->GetRotation().EulerAngles().y_;
        node_->SetRotation(Quaternion(yaw, Vector3::UP) * Quaternion(0.0f, 0.0f, -88.0f));
        return;
    }

    // Inside the base the player stops mattering: walk the last step, then work on the generator.
    if (inside_)
    {
        ShootAt(generator_);
        return;
    }

    const bool visible = player_ && CanSee(PlayerAimPoint());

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
        {
            Walk(timeStep);
        }
        break;

    case Phase::Firing:
        // Committed once started: breaking line of sight mid-burst does not cancel it.
        ShootAt(player_);
        phaseTimer_ -= timeStep;
        if (phaseTimer_ <= 0.0f)
        {
            if (visible)
            {
                phase_ = Phase::Ignoring;
                phaseTimer_ = desc_.moveSeconds_;
            }
            else
            {
                phase_ = Phase::Walking;
            }
        }
        break;

    case Phase::Ignoring:
        // Walking with the player deliberately ignored: this is the pause that lets them close in.
        HoldFire();
        Walk(timeStep);
        phaseTimer_ -= timeStep;
        if (phaseTimer_ <= 0.0f)
        {
            if (visible)
            {
                phase_ = Phase::Firing;
                phaseTimer_ = desc_.fireSeconds_;
            }
            else
            {
                phase_ = Phase::Walking;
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

Node* CreateEnemy(Scene* scene, const EnemyDesc& desc, const ea::vector<Vector3>& path,
    Node* generator, Material* material)
{
    auto* cache = scene->GetContext()->GetSubsystem<ResourceCache>();

    Node* node = scene->CreateChild("Enemy");

    // Placed on the ground at the head of its path. The first walking step would snap it anyway, but
    // until then it would stand at y = 0, which on a 130 m map is often inside a hill.
    Vector3 spawn = path.empty() ? Vector3::ZERO : path.front();
    if (auto* physics = scene->GetComponent<PhysicsWorld>())
    {
        PhysicsRaycastResult result;
        physics->RaycastSingle(result, Ray(spawn + Vector3(0.0f, 200.0f, 0.0f), Vector3::DOWN), 600.0f,
            Layer::World);
        if (result.body_)
            spawn.y_ = result.position_.y_;
    }
    node->SetWorldPosition(spawn);

    // The same capsule the player shows in third person, in the enemy's colour. A body the player can
    // see and hit without an authored asset.
    const float radius = Tuning::PlayerDiameter * 0.5f;
    const float cylinderHeight = Max(0.05f, Tuning::PlayerHeight - Tuning::PlayerDiameter);

    Node* body = node->CreateChild("Body");
    body->SetPosition(Vector3(0.0f, Tuning::PlayerHeight * 0.5f, 0.0f));

    Node* trunk = body->CreateChild("Trunk");
    auto* trunkModel = trunk->CreateComponent<StaticModel>();
    trunkModel->SetModel(cache->GetResource<Model>("Models/Cylinder.mdl"));
    trunkModel->SetMaterial(material);
    trunk->SetScale(Vector3(Tuning::PlayerDiameter, cylinderHeight, Tuning::PlayerDiameter));

    for (int i = 0; i < 2; ++i)
    {
        Node* cap = body->CreateChild("Cap");
        auto* capModel = cap->CreateComponent<StaticModel>();
        capModel->SetModel(cache->GetResource<Model>("Models/Sphere.mdl"));
        capModel->SetMaterial(material);
        cap->SetScale(Vector3(Tuning::PlayerDiameter, Tuning::PlayerDiameter, Tuning::PlayerDiameter));
        cap->SetPosition(Vector3(0.0f, (i == 0 ? -0.5f : 0.5f) * cylinderHeight, 0.0f));
    }

    // A head, so the silhouette reads as a person rather than a pill.
    Node* head = node->CreateChild("Head");
    auto* headModel = head->CreateComponent<StaticModel>();
    headModel->SetModel(cache->GetResource<Model>("Models/Sphere.mdl"));
    headModel->SetMaterial(material);
    head->SetScale(Vector3(radius * 1.6f, radius * 1.6f, radius * 1.6f));
    head->SetPosition(Vector3(0.0f, Tuning::PlayerHeight - radius, 0.0f));

    // Hit points before the Enemy component, whose Start() reads them.
    auto* hitPoints = node->CreateComponent<Health>();
    hitPoints->SetMax(desc.health_ > 0.0f ? desc.health_ : 1.0f, true);

    // Kinematic: moved by setting the node's position, hit by rays, and solid to the player.
    auto* rigidBody = node->CreateComponent<RigidBody>();
    rigidBody->SetKinematic(true);
    rigidBody->SetCollisionLayerAndMask(Layer::Enemy,
        Layer::World | Layer::Player | Layer::Enemy | Layer::Projectile);

    auto* shape = node->CreateComponent<CollisionShape>();
    shape->SetCapsule(Tuning::PlayerDiameter, Tuning::PlayerHeight,
        Vector3(0.0f, Tuning::PlayerHeight * 0.5f, 0.0f));

    auto* holder = node->CreateComponent<WeaponHolder>();
    WeaponDesc weapon = desc.weapon_ == EnemyWeapon::Chaingun ? CombatTuning::Chaingun()
                                                              : CombatTuning::GrenadeLauncher();
    // An enemy that blows itself up with its own grenade is funny once.
    weapon.selfDamageScale_ = 0.0f;
    if (desc.weapon_ == EnemyWeapon::GrenadeLauncher)
    {
        // One grenade per stop-and-throw, rather than one and a half.
        weapon.fireInterval_ = 1.0f;
    }
    holder->SetWeapon(0, weapon);
    holder->SelectSlot(0);
    // Shots hit the world and the player. Deliberately not Enemy: enemies do not shoot each other.
    holder->SetHitMask(Layer::World | Layer::Player);

    auto* enemy = node->CreateComponent<Enemy>();
    if (enemy)
        enemy->Setup(desc, path, generator);

    return node;
}

}

