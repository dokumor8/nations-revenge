#include "World/HealingBeacon.h"

#include <EASTL/vector.h>

#include <Urho3D/Core/Context.h>
#include <Urho3D/Core/CoreEvents.h>
#include <Urho3D/Graphics/Material.h>
#include <Urho3D/Graphics/Model.h>
#include <Urho3D/Graphics/StaticModel.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/Ray.h>
#include <Urho3D/Physics/CollisionShape.h>
#include <Urho3D/Physics/PhysicsWorld.h>
#include <Urho3D/Physics/RigidBody.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

#include "Audio/SoundManager.h"
#include "Combat/Health.h"
#include "Core/CollisionLayers.h"
#include "Core/MaterialLibrary.h"
#include "Movement/PlayerController.h"
#include "Ui/DebugOverlay.h"
#include "World/AutoTurret.h"
#include "World/Progression.h"
#include "World/Structure.h"

namespace Nr
{

namespace
{

constexpr float PlayerHealPerSecond = 25.0f;
constexpr float TurretHealPerSecond = 40.0f;
constexpr float StructureHealPerSecond = 50.0f;

} // namespace

HealingBeacon::HealingBeacon(Context* context)
    : LogicComponent(context)
{
    SetUpdateEventMask(USE_UPDATE);
    SubscribeToEvent(E_ENDFRAME, URHO3D_HANDLER(HealingBeacon, HandleEndFrame));
}

void HealingBeacon::RegisterObject(Context* context)
{
    context->AddFactoryReflection<HealingBeacon>("Component/Nr/HealingBeacon");
}

void HealingBeacon::Start()
{
    health_ = node_ ? node_->GetComponent<Health>() : nullptr;
}

bool HealingBeacon::IsAlive() const
{
    return !done_ && health_ && health_->IsAlive();
}

void HealingBeacon::ForceDespawn()
{
    done_ = true;
    if (node_)
        node_->SetEnabled(false);
}

void HealingBeacon::Update(float timeStep)
{
    if (done_ || !node_ || timeStep <= 0.0f)
        return;

    age_ += timeStep;
    if (age_ >= Duration || !health_ || !health_->IsAlive())
    {
        ForceDespawn();
        return;
    }

    pulseTimer_ += timeStep;
    if (pulseTimer_ >= PulseInterval)
    {
        pulseTimer_ -= PulseInterval;
        PulseHeal();
    }
}

void HealingBeacon::PulseHeal()
{
    Scene* scene = node_ ? node_->GetScene() : nullptr;
    if (!scene)
        return;

    const Vector3 origin = node_->GetWorldPosition();
    const float radiusSq = Radius * Radius;
    bool healedAnything = false;

    // 1. Heal player via Health::AddHealing (25 hp/s -> 12.5 per 0.5 s pulse).
    ea::vector<Node*> players;
    scene->GetChildrenWithComponent(players, PlayerController::GetTypeStatic(), true);
    for (Node* playerNode : players)
    {
        if (!playerNode || (playerNode->GetWorldPosition() - origin).LengthSquared() > radiusSq)
            continue;
        if (auto* hp = playerNode->GetComponent<Health>())
        {
            if (hp->IsAlive() && hp->GetCurrent() + hp->GetHealingPool() < hp->GetMax() - 0.01f)
            {
                hp->AddHealing(PlayerHealPerSecond * PulseInterval);
                healedAnything = true;
            }
        }
    }

    // 2. Heal nearby friendly AutoTurrets (40 hp/s -> 20 per 0.5 s pulse).
    ea::vector<Node*> turrets;
    scene->GetChildrenWithComponent(turrets, AutoTurret::GetTypeStatic(), true);
    for (Node* turretNode : turrets)
    {
        auto* turret = turretNode ? turretNode->GetComponent<AutoTurret>() : nullptr;
        if (!turret || turret->GetFaction() != TurretFaction::Friendly || !turret->IsBuilt())
            continue;
        if ((turretNode->GetWorldPosition() - origin).LengthSquared() > radiusSq)
            continue;
        if (Health* hp = turret->GetHealth())
        {
            if (hp->IsAlive() && hp->GetCurrent() < hp->GetMax())
            {
                hp->Heal(TurretHealPerSecond * PulseInterval);
                healedAnything = true;
            }
        }
    }

    // 3. Heal nearby friendly Structure generator (50 hp/s -> 25 per 0.5 s pulse).
    ea::vector<Node*> structures;
    scene->GetChildrenWithComponent(structures, Structure::GetTypeStatic(), true);
    for (Node* structNode : structures)
    {
        auto* structure = structNode ? structNode->GetComponent<Structure>() : nullptr;
        if (!structure || !structure->IsFriendly())
            continue;
        if ((structNode->GetWorldPosition() - origin).LengthSquared() > radiusSq)
            continue;
        if (Health* hp = structure->GetHealth())
        {
            if (hp->IsAlive() && hp->GetCurrent() < hp->GetMax())
            {
                hp->Heal(StructureHealPerSecond * PulseInterval);
                healedAnything = true;
            }
        }
    }

    if (healedAnything)
    {
        if (auto* sounds = GetSubsystem<SoundManager>())
            sounds->Play3D("heal_pulse", origin, 0.45f, 1.0f, 8.0f, 48.0f);
    }
}

void HealingBeacon::HandleEndFrame(StringHash eventType, VariantMap& eventData)
{
    if (done_ && node_)
        node_->Remove();
}

Node* HealingBeacon::Deploy(Scene* scene, const Vector3& pos, Progression& prog, ea::string& outMsg,
    float* cooldownTimer)
{
    if (!scene)
        return nullptr;

    if (!prog.IsUnlocked(BlueprintId::HealingBeacon))
    {
        outMsg = "Healing Beacon LOCKED — raid Support Outpost";
        return nullptr;
    }

    if (cooldownTimer && *cooldownTimer > 0.0f)
    {
        outMsg = Format("Healing Beacon cooling down (%.1fs)", *cooldownTimer);
        return nullptr;
    }

    if (!prog.SpendCredits(Cost))
    {
        outMsg = Format("Need %d Cr to deploy Healing Beacon (have %d Cr)", Cost, prog.GetCredits());
        return nullptr;
    }

    Context* ctx = scene->GetContext();
    if (!ctx->IsReflected<HealingBeacon>())
        HealingBeacon::RegisterObject(ctx);

    // Enforce max 2 active beacons: despawn oldest if >= MaxActive.
    ea::vector<Node*> existing;
    scene->GetChildrenWithComponent(existing, HealingBeacon::GetTypeStatic(), true);
    ea::vector<HealingBeacon*> active;
    for (Node* n : existing)
    {
        if (auto* b = n ? n->GetComponent<HealingBeacon>() : nullptr)
        {
            if (b->IsAlive())
                active.push_back(b);
        }
    }
    while (static_cast<int>(active.size()) >= MaxActive)
    {
        unsigned oldestIdx = 0;
        for (unsigned i = 1; i < active.size(); ++i)
        {
            if (active[i]->GetAge() > active[oldestIdx]->GetAge())
                oldestIdx = i;
        }
        active[oldestIdx]->ForceDespawn();
        active.erase(active.begin() + oldestIdx);
    }

    // Snap placement onto ground.
    Vector3 place = pos;
    if (auto* physics = scene->GetComponent<PhysicsWorld>())
    {
        PhysicsRaycastResult result;
        physics->RaycastSingle(result, Ray(pos + Vector3(0.0f, 3.0f, 0.0f), Vector3::DOWN),
            60.0f, Layer::World);
        if (result.body_)
            place.y_ = result.position_.y_;
    }

    auto* cache = ctx->GetSubsystem<ResourceCache>();
    auto* materials = ctx->GetSubsystem<MaterialLibrary>();

    Node* node = scene->CreateChild("HealingBeacon");
    node->SetWorldPosition(place);

    Node* visual = node->CreateChild("Visual");
    auto* model = visual->CreateComponent<StaticModel>();
    Model* mesh = cache ? cache->GetResource<Model>("Models/healing_beacon.mdl") : nullptr;
    if (mesh)
    {
        model->SetModel(mesh);
        if (Material* m0 = cache->GetResource<Material>("Materials/healing_beacon_body_Lit.xml"))
            model->SetMaterial(0, m0);
        else if (materials)
            model->SetMaterial(0, materials->Get("heal"));
        if (Material* m1 = cache->GetResource<Material>("Materials/healing_beacon_structure_Lit.xml"))
            model->SetMaterial(1, m1);
        if (Material* m2 = cache->GetResource<Material>("Materials/healing_beacon_accent_Lit.xml"))
            model->SetMaterial(2, m2);
    }
    else
    {
        visual->SetPosition(Vector3(0.0f, 1.1f, 0.0f));
        visual->SetScale(Vector3(0.9f, 2.2f, 0.9f));
        model->SetModel(cache ? cache->GetResource<Model>("Models/Cylinder.mdl") : nullptr);
        if (materials)
            model->SetMaterial(materials->Get("heal"));
    }

    // Subtle translucent emerald radius ring (18 m radius).
    Node* ring = node->CreateChild("RadiusRing");
    ring->SetPosition(Vector3(0.0f, 0.06f, 0.0f));
    ring->SetScale(Vector3(Radius * 2.0f, 0.08f, Radius * 2.0f));
    auto* ringModel = ring->CreateComponent<StaticModel>();
    ringModel->SetModel(cache ? cache->GetResource<Model>("Models/Cylinder.mdl") : nullptr);
    ringModel->SetCastShadows(false);
    if (materials)
        ringModel->SetMaterial(materials->Get("healingField"));

    auto* hp = node->CreateComponent<Health>();
    hp->SetMax(MaxHealth, true);

    // Friendly target on Layer::Player so enemies can shoot it, player/turret shots pass through.
    auto* body = node->CreateComponent<RigidBody>();
    body->SetKinematic(true);
    body->SetCollisionLayerAndMask(Layer::Player,
        Layer::World | Layer::Enemy | Layer::Projectile);

    auto* shape = node->CreateComponent<CollisionShape>();
    shape->SetCylinder(1.4f, 2.4f, Vector3(0.0f, 1.2f, 0.0f));

    auto* beacon = node->CreateComponent<HealingBeacon>();
    beacon->Start();

    if (cooldownTimer)
        *cooldownTimer = CooldownSeconds;

    if (auto* sounds = ctx->GetSubsystem<SoundManager>())
        sounds->Play3D("heal_pulse", place, 0.70f, 1.0f, 10.0f, 60.0f);

    outMsg = Format("Healing Beacon deployed (-%d Cr, %.0fs)", Cost, Duration);
    URHO3D_LOGINFO("HealingBeacon deployed at ({:.1f}, {:.1f}, {:.1f})", place.x_, place.y_, place.z_);
    return node;
}

}
