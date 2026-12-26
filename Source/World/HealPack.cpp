#include "World/HealPack.h"

#include <Urho3D/Core/CoreEvents.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/Ray.h>
#include <Urho3D/Physics/PhysicsWorld.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/Graphics/Material.h>
#include <Urho3D/Graphics/Model.h>
#include <Urho3D/Graphics/StaticModel.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

#include "Combat/Health.h"
#include "Core/CollisionLayers.h"
#include "Core/MaterialLibrary.h"
#include "Core/Tuning.h"
#include "Movement/PlayerController.h"

namespace Nr
{

namespace
{

/// How high above the ground the pack floats, in metres.
constexpr float PackHover = 0.8f;
/// Size of the orb, in metres.
constexpr float PackSize = 0.55f;
/// Height of the player's body centre above their feet: pickups are measured to the body, not the
/// feet, so a pack on the ground is in reach of a player standing on it.
constexpr float PlayerCentreHeight = Tuning::PlayerHeight * 0.5f;
/// How far above the drop point the ground probe starts. Small on purpose: a pack dropped inside
/// the base must settle onto the floor, not onto the roof twenty metres above it.
constexpr float GroundProbeUp = 3.0f;
constexpr float GroundProbeDown = 60.0f;

} // namespace

HealPack::HealPack(Context* context)
    : LogicComponent(context)
{
    SetUpdateEventMask(USE_UPDATE);
    SubscribeToEvent(E_ENDFRAME, URHO3D_HANDLER(HealPack, HandleEndFrame));
}

void HealPack::RegisterObject(Context* context)
{
    context->AddFactoryReflection<HealPack>("Component/Nr/HealPack");
}

void HealPack::Start()
{
    Scene* scene = node_ ? node_->GetScene() : nullptr;
    if (!scene)
        return;

    ea::vector<Node*> players;
    scene->GetChildrenWithComponent(players, PlayerController::GetTypeStatic(), true);
    if (!players.empty())
        player_ = players.front();
}

void HealPack::Update(float timeStep)
{
    if (done_ || !node_)
        return;

    age_ += timeStep;
    if (age_ >= Tuning::HealPackLifetime)
    {
        done_ = true;
        node_->SetEnabled(false);
        return;
    }

    if (!player_)
        return;

    const Vector3 body = player_->GetWorldPosition() + Vector3(0.0f, PlayerCentreHeight, 0.0f);
    if ((body - node_->GetWorldPosition()).LengthSquared() > Tuning::HealPackPickupRadius * Tuning::HealPackPickupRadius)
        return;

    auto* health = player_->GetComponent<Health>();
    // A pack is only taken by someone who can use it: walking over it at full health, or while
    // already owed enough healing to fill the bar, leaves it for later rather than burning it.
    if (!health || !health->IsAlive() ||
        health->GetCurrent() + health->GetHealingPool() >= health->GetMax() - 0.01f)
        return;

    health->AddHealing(Tuning::HealPackFraction * health->GetMax());
    URHO3D_LOGINFO("Heal pack taken: {:.0f} hp of healing cap queued", Tuning::HealPackFraction * health->GetMax());
    done_ = true;
    node_->SetEnabled(false);
}

void HealPack::HandleEndFrame(StringHash eventType, VariantMap& eventData)
{
    if (done_ && node_)
        node_->Remove();
}

Node* SpawnHealPack(Scene* scene, const Vector3& position)
{
    if (!scene)
        return nullptr;

    Vector3 place = position;
    if (auto* physics = scene->GetComponent<PhysicsWorld>())
    {
        PhysicsRaycastResult result;
        physics->RaycastSingle(result, Ray(position + Vector3(0.0f, GroundProbeUp, 0.0f), Vector3::DOWN),
            GroundProbeDown, Layer::World);
        if (result.body_)
            place.y_ = result.position_.y_;
    }
    place.y_ += PackHover;

    Node* node = scene->CreateChild("HealPack");
    node->SetWorldPosition(place);

    Node* visual = node->CreateChild("Visual");
    auto* model = visual->CreateComponent<StaticModel>();
    auto* cache = scene->GetContext()->GetSubsystem<ResourceCache>();
    auto* materials = scene->GetContext()->GetSubsystem<MaterialLibrary>();
    Model* crateMesh = cache ? cache->GetResource<Model>("Models/crate.mdl") : nullptr;
    if (crateMesh)
    {
        visual->SetPosition(Vector3(0.0f, -0.35f, 0.0f));
        visual->SetScale(Vector3::ONE * 0.62f);
        model->SetModel(crateMesh);
        if (materials)
            model->SetMaterial(0, materials->Get("heal"));
        if (Material* m1 = cache->GetResource<Material>("Materials/crate_structure_Lit.xml"))
            model->SetMaterial(1, m1);
        if (Material* m2 = cache->GetResource<Material>("Materials/crate_accent_Lit.xml"))
            model->SetMaterial(2, m2);
    }
    else
    {
        visual->SetScale(Vector3(PackSize, PackSize, PackSize));
        model->SetModel(cache ? cache->GetResource<Model>("Models/Sphere.mdl") : nullptr);
        if (materials)
            model->SetMaterial(materials->Get("heal"));
    }

    node->CreateComponent<HealPack>();
    return node;
}

}
