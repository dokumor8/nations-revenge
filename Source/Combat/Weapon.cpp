#include "Combat/Weapon.h"

#include <Urho3D/Core/CoreEvents.h>
#include <Urho3D/Graphics/Material.h>
#include <Urho3D/Graphics/Model.h>
#include <Urho3D/Graphics/StaticModel.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Math/Ray.h>
#include <Urho3D/Math/Sphere.h>
#include <Urho3D/Physics/CollisionShape.h>
#include <Urho3D/Physics/PhysicsEvents.h>
#include <Urho3D/Physics/PhysicsWorld.h>
#include <Urho3D/Physics/RigidBody.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

#include "Audio/SoundManager.h"
#include "Combat/BeamEffect.h"
#include "Combat/CombatTuning.h"
#include "Combat/ExplosionEffect.h"
#include "Combat/Health.h"
#include "Combat/Knockback.h"
#include "Core/CollisionLayers.h"
#include "Core/MaterialLibrary.h"

namespace Nr
{

namespace
{

/// What a shot is allowed to hit. The player's own layer is deliberately absent: the shooter is the
/// one thing a shot must never touch, whatever the caller passes in.
unsigned ShotHitMask()
{
    return Layer::World | Layer::Enemy;
}

/// The layers a shot may hit, with an unset mask from the caller read as "the usual".
unsigned ResolveHitMask(unsigned requested)
{
    return requested != 0 ? requested : ShotHitMask();
}

/// A cone of the given half-angle, sampled uniformly over its disc. Used by the chaingun: without
/// it every burst is one hole in the wall, which reads as a laser rather than a gun.
Vector3 ApplySpread(const Vector3& direction, float spreadDegrees)
{
    if (spreadDegrees <= 0.0f)
        return direction;

    // A basis across the shot, so the cone is a cone around the aim rather than around a world axis.
    const Vector3 reference = Abs(direction.y_) < 0.9f ? Vector3::UP : Vector3::RIGHT;
    const Vector3 right = direction.CrossProduct(reference).Normalized();
    const Vector3 up = right.CrossProduct(direction).Normalized();

    // sqrt() on the radius is what makes the points land uniformly on the disc instead of piling up
    // in the middle, which is where a tight-looking spread quietly comes from.
    const float angle = spreadDegrees * M_DEGTORAD * sqrtf(Random());
    const float roll = Random() * 2.0f * M_PI;

    return (direction * cosf(angle) + (right * cosf(roll) + up * sinf(roll)) * sinf(angle)).Normalized();
}

/// The hit points of whatever was hit, searched up the parent chain: a body part is often a child of
/// the node that owns the hit points, and a shot should not care which of the two it struck.
Health* FindHealth(Node* node, unsigned maxDepth = 4)
{
    for (unsigned depth = 0; node && depth <= maxDepth; ++depth)
    {
        if (auto* health = node->GetComponent<Health>())
            return health;
        node = node->GetParent();
    }
    return nullptr;
}

/// Emit E_TARGET_HIT when an attack reduces a non-player target's Health.
void EmitTargetHit(Node* attacker, Node* target, bool killed)
{
    if (!target || target == attacker || target->GetName() == "Player")
        return;

    using namespace TargetHit;
    VariantMap& eventData = target->GetEventDataMap();
    eventData[P_ATTACKER] = attacker;
    eventData[P_TARGET] = target;
    eventData[P_KILLED] = killed;
    target->SendEvent(E_TARGET_HIT, eventData);
}

const char* SoundNameForWeapon(const WeaponDesc& desc)
{
    const ea::string& n = desc.name_;
    if (n.contains("Spinfusor"))
        return "spinfusor_fire";
    if (n.contains("Chaingun") || n.contains("Shotgun"))
        return "chaingun_fire";
    if (n.contains("Laser") || n.contains("Rail"))
        return "laser_fire";
    if (n.contains("Turret"))
        return "turret_fire";
    if (n.contains("Grenade") || n.contains("Cannon") || n.contains("Flak"))
        return "grenade_fire";
    return desc.projectileSpeed_ <= 0.0f ? "laser_fire" : "chaingun_fire";
}

void EmitWeaponFired(Object* sender, const WeaponDesc& desc, const Vector3& muzzlePos, Node* owner)
{
    Object* emitter = owner ? static_cast<Object*>(owner) : sender;
    if (emitter)
    {
        using namespace WeaponFired;
        VariantMap& eventData = emitter->GetEventDataMap();
        eventData[P_NODE] = owner;
        eventData[P_WEAPON] = desc.name_;
        eventData[P_POSITION] = muzzlePos;
        emitter->SendEvent(E_WEAPON_FIRED, eventData);
    }

    if (auto* sounds = sender ? sender->GetSubsystem<SoundManager>() : nullptr)
    {
        const char* sfx = SoundNameForWeapon(desc);
        const bool isPlayer = owner && owner->GetName() == "Player";
        const bool isChaingun = desc.name_.contains("Chaingun");
        const bool isShotgun = desc.name_.contains("Shotgun");
        if (isPlayer)
            sounds->Play2D(sfx, isChaingun ? 0.48f : 0.72f);
        else
            sounds->Play3D(sfx, muzzlePos, isShotgun ? 0.25f : (isChaingun ? 0.42f : 0.72f), 1.0f, 10.0f, 160.0f);
    }
}

/// Damage the given node if it carries hit points. Returns whether anything was hit at all, which is
/// the difference between "a wall took the shot" and "a target did".
bool DamageNode(Node* node, float amount, Node* source)
{
    Health* health = FindHealth(node);
    if (!health)
        return false;

    const float before = health->GetCurrent();
    if (before <= 0.0f || amount <= 0.0f)
        return true;

    const bool killed = health->ApplyDamage(amount, source);
    if (health->GetCurrent() < before)
        EmitTargetHit(source, health->GetNode(), killed);
    return true;
}

/// How far the blast centre is from a body, in metres, zero when it is inside it.
///
/// Measured against a body's shape rather than its origin: a dummy's origin is at its feet, and
/// measuring from there would make a grenade that lands on its chest do a quarter less damage than
/// the same grenade at its knees. A kinematic character has no collision shape component at all, so
/// its geometry comes from the receiver that also handles knockback; falling back to the node
/// origin would make a disc on the ground under a player count as a near miss.
float DistanceToBlast(Node* node, const Vector3& centre)
{
    if (!node)
        return 0.0f;

    if (auto* shape = node->GetComponent<CollisionShape>())
    {
        const BoundingBox box = shape->GetWorldBoundingBox();
        if (box.Defined())
            return box.DistanceToPoint(centre);
    }

    if (auto* receiver = node->GetComponent<KnockbackReceiver>())
    {
        const Vector3 target = node->GetWorldPosition() + receiver->GetCentreOffset();
        return Max(0.0f, (target - centre).Length() - receiver->GetBodyRadius());
    }

    return (node->GetWorldPosition() - centre).Length();
}

/// Splash: everything with hit points inside the radius takes damage that fades to nothing at the
/// edge. Linear falloff is the predictable choice — a grenade that still hurts at 3.9 m but not at
/// 4.1 m is a rule the player can learn, which matters more here than realism.
///
/// The blast reaches the same layers the shot itself could hit: an enemy's shell hurts the player
/// because the enemy's shot was aimed at the player layer in the first place.
void ApplySplash(PhysicsWorld* physics, const Vector3& centre, float radius, float damage, Node* source,
    unsigned mask)
{
    if (!physics || radius <= 0.0f || damage <= 0.0f)
        return;

    ea::vector<RigidBody*> bodies;
    physics->GetRigidBodies(bodies, Sphere(centre, radius), mask);

    // One target can be several rigid bodies (a torso, a leg). Collecting the hit points first is
    // what stops a single grenade from hitting the same thing twice.
    ea::vector<Health*> damaged;
    for (RigidBody* body : bodies)
    {
        Node* node = body ? body->GetNode() : nullptr;
        Health* health = node ? FindHealth(node) : nullptr;
        if (!health)
            continue;

        bool alreadyHit = false;
        for (Health* other : damaged)
            alreadyHit = alreadyHit || other == health;
        if (alreadyHit)
            continue;

        damaged.push_back(health);

        const float distance = DistanceToBlast(node, centre);
        const float dealt = damage * Clamp(1.0f - distance / radius, 0.0f, 1.0f);
        if (dealt <= 0.0f)
            continue;

        const float before = health->GetCurrent();
        const bool killed = health->ApplyDamage(dealt, source);
        if (before > 0.0f && health->GetCurrent() < before)
            EmitTargetHit(source, health->GetNode(), killed);
    }
}

/// The shooter's own blast, applied to the shooter.
///
/// Splash cannot reach a kinematic character, so this is the one path by which a disc jump costs
/// health. It is scaled by the weapon's selfDamageScale_ so that a deliberate movement tool can be
/// made cheaper than a mistake, and it uses the same linear falloff as everything else.
void ApplySelfDamage(Node* owner, const Vector3& centre, float radius, float damage, float scale)
{
    if (!owner || radius <= 0.0f || damage <= 0.0f || scale <= 0.0f)
        return;

    Health* health = FindHealth(owner);
    if (!health)
        return;

    const float distance = DistanceToBlast(owner, centre);
    const float falloff = Clamp(1.0f - distance / radius, 0.0f, 1.0f);
    health->ApplyDamage(damage * falloff * scale, owner);
}

/// The state of a shot in flight, carried by the shot's own node.
///
/// This class exists because the interface fixes ProjectileWeapon as stateless between shots: it is
/// a desc plus timers, with nowhere to keep a list of live projectiles. Putting the state on the
/// projectile node instead means a shot survives its weapon being swapped mid-flight, which is the
/// behaviour a player expects.
class ProjectileBody : public LogicComponent
{
    URHO3D_OBJECT(ProjectileBody, LogicComponent);

public:
    explicit ProjectileBody(Context* context)
        : LogicComponent(context)
    {
        // The shot is moved by Bullet, so it thinks on the fixed step too: tracing its own path once
        // per physics step is what makes the hit test match the motion.
        SetUpdateEventMask(USE_FIXEDUPDATE);
        // The node is deleted from end-of-frame, never from inside FixedUpdate: a component cannot
        // safely free itself while its own update call is still on the stack.
        SubscribeToEvent(E_ENDFRAME, URHO3D_HANDLER(ProjectileBody, HandleEndFrame));
    }

    static void RegisterObject(Context* context)
    {
        context->AddFactoryReflection<ProjectileBody>("Component/Nr/Projectile");
    }

    void Setup(const WeaponDesc& desc, Node* owner, unsigned hitMask)
    {
        desc_ = desc;
        owner_ = owner;
        hitMask_ = ResolveHitMask(hitMask);
        age_ = 0.0f;
        travelled_ = 0.0f;
        previousPosition_ = node_ ? node_->GetWorldPosition() : Vector3::ZERO;

        // Subscribed to this node's own contacts, not the global event: a global subscription would
        // deliver every collision in the scene to every projectile.
        // The swept ray catches a shot that tunnelled, but a shot that grazes the ground at a shallow
        // angle is stopped and deflected by the solver before the ray ever sees it, so the solver's
        // answer has to count too.
        if (node_)
            SubscribeToEvent(node_, E_NODECOLLISION, URHO3D_HANDLER(ProjectileBody, HandleNodeCollision));
    }

    void FixedUpdate(float timeStep) override
    {
        // A contact the solver found is dealt with here, on the pre-step, rather than inside the
        // collision callback: the blast builds a scene node and queries the physics world.
        if (pendingHit_ && !dead_)
        {
            const WeakPtr<Node> hit = pendingHitNode_;
            pendingHit_ = false;
            pendingHitNode_ = nullptr;
            Detonate(hit, pendingPosition_);
            return;
        }

        if (dead_ || !node_ || timeStep <= 0.0f)
            return;

        age_ += timeStep;

        const Vector3 position = node_->GetWorldPosition();
        const Vector3 step = position - previousPosition_;
        const float distance = step.Length();
        // Kept before previousPosition_ moves: the ray has to start where the shot was, not where it
        // is. Tracing forward from the current position looks like a sweep but misses the segment
        // just flown, so a shot fast enough to reach inside the ground in one step sails through it.
        const Vector3 travelledFrom = previousPosition_;
        previousPosition_ = position;
        travelled_ += distance;

        // A swept ray rather than a collision callback: at speed a shot crosses most of a metre per
        // step, and contacts only report what the solver happened to stop against. Tracing the
        // segment actually flown is the same test the eye makes, and it cannot tunnel.
        PhysicsWorld* physics = node_->GetScene() ? node_->GetScene()->GetComponent<PhysicsWorld>() : nullptr;
        if (physics && distance > 1e-4f)
        {
            PhysicsRaycastResult result;
            physics->RaycastSingle(result, Ray(travelledFrom, step / distance),
                distance + desc_.projectileRadius_, hitMask_);
            if (result.body_)
            {
                Detonate(result.body_->GetNode(), result.position_);
                return;
            }
        }

        // Out of time, or out of the range the weapon claims: the shot dies where it is, quietly. A
        // shot that simply stopped existing in mid-air is the right outcome for a miss.
        const bool expired = desc_.lifetime_ > 0.0f && age_ >= desc_.lifetime_;
        if (expired || (desc_.range_ > 0.0f && travelled_ >= desc_.range_))
            Fizzle();
    }

private:
    void Detonate(Node* hitNode, const Vector3& position)
    {
        if (dead_)
            return;

        Node* shooter = owner_;

        // A direct hit is worth the full damage unless the weapon splashes, in which case the blast
        // is what does the work and the centre of it is exactly where the target is.
        if (desc_.splashRadius_ <= 0.0f)
            DamageNode(hitNode, desc_.damage_, shooter);

        if (desc_.splashRadius_ > 0.0f)
        {
            PhysicsWorld* physics = node_->GetScene() ? node_->GetScene()->GetComponent<PhysicsWorld>() : nullptr;
            ApplySplash(physics, position, desc_.splashRadius_, desc_.damage_, shooter, hitMask_);
            // Damage, displacement and self-damage are three answers to the same blast. Nothing here
            // filters the shooter out: a blast pushes and burns whoever is standing in it, including
            // the one who pulled the trigger, which is what makes a disc jump cost health.
            ApplyExplosionKnockback(node_->GetScene(), position, desc_.splashRadius_, desc_.knockback_);
            ApplySelfDamage(shooter, position, desc_.splashRadius_, desc_.damage_, desc_.selfDamageScale_);
            SpawnExplosionEffect(node_->GetScene(), position, desc_.splashRadius_);
        }

        Die();
    }

    void Fizzle()
    {
        if (!dead_)
            Die();
    }

    void Die()
    {
        dead_ = true;
        // Hidden immediately so the last frame of a spent shot is not a bolt sitting in mid-air;
        // the node itself goes at the end of the frame, where deleting it is safe.
        if (node_)
            node_->SetEnabledRecursive(false);
    }

    void HandleEndFrame(StringHash eventType, VariantMap& eventData)
    {
        if (dead_ && node_)
            node_->Remove();
    }

    void HandleNodeCollision(StringHash eventType, VariantMap& eventData)
    {
        if (dead_ || pendingHit_)
            return;

        using namespace NodeCollision;
        auto* other = static_cast<RigidBody*>(eventData[P_OTHERBODY].GetPtr());
        if (!other || (other->GetCollisionLayer() & hitMask_) == 0)
            return;

        // Recorded, not detonated: this runs inside the physics step, and building an explosion
        // (a scene node, a material, a splash query) there is not safe. The next pre-step does it.
        pendingHit_ = true;
        pendingHitNode_ = other->GetNode();
        pendingPosition_ = node_ ? node_->GetWorldPosition() : Vector3::ZERO;

        // Stop dead so the blast is at the contact rather than a step further along.
        if (node_)
        {
            if (auto* body = node_->GetComponent<RigidBody>())
                body->SetLinearVelocity(Vector3::ZERO);
        }
    }

    WeaponDesc desc_;
    WeakPtr<Node> owner_;
    unsigned hitMask_{};
    float age_{};
    float travelled_{};
    Vector3 previousPosition_;
    bool dead_{};

    /// A contact the solver found last step, waiting for a safe moment to explode.
    bool pendingHit_{};
    WeakPtr<Node> pendingHitNode_;
    Vector3 pendingPosition_;
};

/// Build the projectile node: something to look at, something to collide with, and the component
/// that carries its state. Returns null when the context cannot support one.
Node* SpawnProjectile(const WeaponContext& context, const WeaponDesc& desc, unsigned hitMask)
{
    Node* owner = context.owner_;
    Scene* scene = owner ? owner->GetScene() : nullptr;
    if (!scene)
    {
        URHO3D_LOGWARNING("{} fired outside a scene: the shot has nowhere to go", desc.name_.c_str());
        return nullptr;
    }

    auto* physics = scene->GetComponent<PhysicsWorld>();
    if (!physics)
    {
        URHO3D_LOGWARNING("{} fired in a scene with no PhysicsWorld", desc.name_.c_str());
        return nullptr;
    }

    Node* node = scene->CreateChild("Projectile");
    // Born just in front of the eye, so a shot taken while touching a wall does not detonate against
    // it. The shooter's own layer is excluded from the collision mask as well; the offset is what
    // keeps the shot from starting inside something else the shooter is leaning on.
    node->SetPosition(context.origin_ + context.direction_ * CombatTuning::ProjectileSpawnOffset);

    auto* cache = scene->GetContext()->GetSubsystem<ResourceCache>();
    Node* visual = node->CreateChild("Visual");
    visual->SetScale(Vector3::ONE * (desc.projectileRadius_ * 2.0f));
    auto* model = visual->CreateComponent<StaticModel>();
    model->SetModel(cache->GetResource<Model>("Models/Sphere.mdl"));
    // Resolved through the level's material library, so a shot is made of the same stuff as the
    // level it flies through rather than of a material the weapon invents.
    auto* library = scene->GetContext()->GetSubsystem<MaterialLibrary>();
    if (library)
        model->SetMaterial(library->Get(desc.projectileMaterial_));
    else
        URHO3D_LOGWARNING("No material library registered: {}'s shot will be invisible", desc.name_.c_str());

    auto* body = node->CreateComponent<RigidBody>();
    body->SetMass(1.0f);
    // SetGravityOverride treats ZERO as "no override, use the world's gravity" — it is a sentinel,
    // not a value. So a weapon that flies straight has to switch gravity off rather than ask for
    // zero of it; asking for zero is precisely what made the spinfusor disc drop.
    if (desc.gravityScale_ <= 0.0f)
        body->SetUseGravity(false);
    else
        body->SetGravityOverride(physics->GetGravity() * desc.gravityScale_);
    body->SetLinearVelocity(context.direction_ * desc.projectileSpeed_);
    body->SetAngularFactor(Vector3::ZERO);
    // The projectile collides with whatever the shooter's shots are allowed to hit. That is what
    // keeps an enemy's grenade from bouncing off the enemies it was fired over, and the player's
    // disc from stopping on the player's own layer.
    const unsigned resolvedMask = ResolveHitMask(hitMask);
    body->SetCollisionLayerAndMask(Layer::Projectile, resolvedMask);

    auto* shape = node->CreateComponent<CollisionShape>();
    shape->SetSphere(desc.projectileRadius_ * 2.0f);

    // The type is registered on first use rather than from a RegisterObject() the fixed interface
    // does not declare. IsReflected keeps a second registration (which the engine logs as an error)
    // from happening when a process holds more than one context.
    if (!scene->GetContext()->IsReflected<ProjectileBody>())
        ProjectileBody::RegisterObject(scene->GetContext());

    auto* projectile = node->CreateComponent<ProjectileBody>();
    if (!projectile)
    {
        URHO3D_LOGERROR("Could not create a projectile component for {}", desc.name_.c_str());
        node->Remove();
        return nullptr;
    }

    projectile->Setup(desc, owner, hitMask);
    return node;
}

}

Weapon::Weapon(Context* context, const WeaponDesc& desc)
    : Object(context)
    , desc_(desc)
    , ammo_(Max(desc.maxAmmo_, 0))
{
}

bool Weapon::ConsumeRound()
{
    // A pool of 0 means unlimited, which is how a test weapon or a future energy weapon is written.
    // Otherwise an empty weapon simply does not fire; there is nothing to reload.
    if (desc_.maxAmmo_ > 0)
    {
        if (ammo_ <= 0)
            return false;

        --ammo_;
    }

    cooldown_ = desc_.fireInterval_;
    return true;
}

float Weapon::GetCurrentSpreadDegrees() const
{
    return HasSpreadBloom()
        ? Clamp(desc_.spreadDegrees_ + currentSpreadBloom_, desc_.spreadDegrees_, desc_.maxSpreadDegrees_)
        : desc_.spreadDegrees_;
}

float Weapon::GetSpreadBloomFraction() const
{
    if (!HasSpreadBloom())
        return 0.0f;
    const float span = desc_.maxSpreadDegrees_ - desc_.spreadDegrees_;
    return span > 0.0f ? Clamp(currentSpreadBloom_ / span, 0.0f, 1.0f) : 0.0f;
}

void Weapon::UpdateSpreadBloom(float timeStep)
{
    if (timeStep <= 0.0f)
        return;

    if (spreadHoldTimer_ > 0.0f)
    {
        spreadHoldTimer_ = Max(0.0f, spreadHoldTimer_ - timeStep);
        return;
    }

    if (desc_.spreadDecayPerSecond_ > 0.0f && currentSpreadBloom_ > 0.0f)
        currentSpreadBloom_ = Max(0.0f, currentSpreadBloom_ - desc_.spreadDecayPerSecond_ * timeStep);
}

void Weapon::OnShotFiredBloom()
{
    if (!HasSpreadBloom())
        return;

    const float maxBloom = Max(0.0f, desc_.maxSpreadDegrees_ - desc_.spreadDegrees_);
    currentSpreadBloom_ = Min(maxBloom, currentSpreadBloom_ + desc_.spreadBloomPerShot_);
    spreadHoldTimer_ = Max(desc_.fireInterval_ * 1.35f, 0.12f);
}

HitscanWeapon::HitscanWeapon(Context* context, const WeaponDesc& desc)
    : Weapon(context, desc)
{
}

void HitscanWeapon::Update(float timeStep)
{
    cooldown_ = Max(0.0f, cooldown_ - timeStep);
    UpdateSpreadBloom(timeStep);
}

bool HitscanWeapon::TryFire(const WeaponContext& context)
{
    if (cooldown_ > 0.0f)
        return false;

    // An empty weapon is a dry click, not a prompt to reload: resupply happens at a station.
    if (desc_.maxAmmo_ > 0 && ammo_ <= 0)
        return false;

    Scene* scene = context.owner_ ? context.owner_->GetScene() : nullptr;
    auto* physics = scene ? scene->GetComponent<PhysicsWorld>() : nullptr;
    if (!physics)
    {
        URHO3D_LOGWARNING("{} fired in a scene with no PhysicsWorld", desc_.name_.c_str());
        return false;
    }

    if (!ConsumeRound())
        return false;

    const float spreadDeg = GetCurrentSpreadDegrees();
    const unsigned mask = ResolveHitMask(context.hitMask_);
    const int pellets = Max(1, desc_.pelletCount_);
    const bool drawBeam = spreadDeg <= 0.15f && pellets <= 1;

    Vector3 beamDirection = context.direction_;
    PhysicsRaycastResult beamResult;
    for (int i = 0; i < pellets; ++i)
    {
        const Vector3 direction = ApplySpread(context.direction_, spreadDeg);
        PhysicsRaycastResult result;
        physics->RaycastSingle(result, Ray(context.origin_, direction), desc_.range_, mask);
        if (result.body_)
            DamageNode(result.body_->GetNode(), desc_.damage_, context.owner_);
        if (i == 0)
        {
            beamDirection = direction;
            beamResult = result;
        }
    }

    const Vector3 reference = Abs(beamDirection.y_) < 0.9f ? Vector3::UP : Vector3::RIGHT;
    const Vector3 right = reference.CrossProduct(beamDirection).Normalized();
    const Vector3 up = beamDirection.CrossProduct(right).Normalized();
    const Vector3 muzzle = context.origin_ + right * 0.22f - up * 0.18f + beamDirection * 0.60f;

    if (drawBeam)
    {
        const bool hit = beamResult.body_ != nullptr;
        const Vector3 endPoint = hit ? beamResult.position_ : (context.origin_ + beamDirection * desc_.range_);
        const Color beamColor = desc_.name_.contains("Rail")
            ? Color(0.55f, 0.78f, 1.00f, 0.95f)
            : Color(0.30f, 0.92f, 1.00f, 0.92f);
        SpawnBeamEffect(scene, muzzle, endPoint, beamColor, hit);
    }

    OnShotFiredBloom();
    EmitWeaponFired(this, desc_, muzzle, context.owner_);
    return true;
}

ProjectileWeapon::ProjectileWeapon(Context* context, const WeaponDesc& desc)
    : Weapon(context, desc)
{
}

void ProjectileWeapon::Update(float timeStep)
{
    cooldown_ = Max(0.0f, cooldown_ - timeStep);
    UpdateSpreadBloom(timeStep);
}

bool ProjectileWeapon::TryFire(const WeaponContext& context)
{
    if (cooldown_ > 0.0f)
        return false;

    // Checked before the shot is built: an empty weapon should not leave a projectile behind, and a
    // weapon that minted free shots would be worse than one wasted frame.
    if (desc_.maxAmmo_ > 0 && ammo_ <= 0)
        return false;

    const float spreadDeg = GetCurrentSpreadDegrees();
    WeaponContext spreadContext = context;
    if (spreadDeg > 0.0f)
        spreadContext.direction_ = ApplySpread(context.direction_, spreadDeg);

    Node* node = SpawnProjectile(spreadContext, desc_, context.hitMask_);
    if (!node)
        return false;

    if (!ConsumeRound())
    {
        node->Remove();
        return false;
    }

    OnShotFiredBloom();
    EmitWeaponFired(this, desc_, node->GetWorldPosition(), context.owner_);
    return true;
}

}
