#include "World/WeaponDrop.h"

#include <Urho3D/Core/CoreEvents.h>
#include <Urho3D/Graphics/Material.h>
#include <Urho3D/Graphics/Model.h>
#include <Urho3D/Graphics/StaticModel.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/Ray.h>
#include <Urho3D/Physics/PhysicsWorld.h>
#include <Urho3D/Resource/ResourceCache.h>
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

/// How high above the ground the box sits, in metres.
constexpr float BoxHover = 0.55f;
/// Edge length of the box, in metres.
constexpr float BoxSize = 0.55f;
/// Degrees per second the box turns about the vertical axis, so it reads as a pickup.
constexpr float BoxSpinSpeed = 70.0f;
/// Height of the player's body centre above their feet: pickups are measured to the body.
constexpr float PlayerCentreHeight = Tuning::PlayerHeight * 0.5f;
/// How far above the drop point the ground probe starts (see HealPack - must not reach a roof).
constexpr float GroundProbeUp = 3.0f;
constexpr float GroundProbeDown = 60.0f;
/// A box that is waiting to be armed arms once the player is this far beyond its pickup radius.
constexpr float ArmingMargin = 0.5f;

} // namespace

WeaponDrop::WeaponDrop(Context* context)
    : LogicComponent(context)
{
    SetUpdateEventMask(USE_UPDATE);
    SubscribeToEvent(E_ENDFRAME, URHO3D_HANDLER(WeaponDrop, HandleEndFrame));
}

void WeaponDrop::RegisterObject(Context* context)
{
    context->AddFactoryReflection<WeaponDrop>("Component/Nr/WeaponDrop");
}

void WeaponDrop::SetDrop(const WeaponDesc& weapon, int ammo, bool requireArming)
{
    desc_ = weapon;
    ammo_ = ammo;
    armed_ = !requireArming;
}

void WeaponDrop::Start()
{
    Scene* scene = node_ ? node_->GetScene() : nullptr;
    if (!scene)
        return;

    ea::vector<Node*> players;
    scene->GetChildrenWithComponent(players, PlayerController::GetTypeStatic(), true);
    if (!players.empty())
        player_ = players.front();
}

void WeaponDrop::Update(float timeStep)
{
    if (done_ || !node_)
        return;

    age_ += timeStep;
    if (age_ >= Tuning::WeaponDropLifetime)
    {
        done_ = true;
        node_->SetEnabled(false);
        return;
    }

    node_->SetWorldRotation(Quaternion(age_ * BoxSpinSpeed, Vector3::UP));

    if (!player_)
        return;

    const Vector3 body = player_->GetWorldPosition() + Vector3(0.0f, PlayerCentreHeight, 0.0f);
    const float distance = (body - node_->GetWorldPosition()).Length();

    if (!armed_)
    {
        if (distance > Tuning::WeaponDropPickupRadius + ArmingMargin)
            armed_ = true;
        return;
    }

    auto* holder = player_->GetComponent<WeaponHolder>();
    auto* health = player_->GetComponent<Health>();
    if (!holder || !health || !health->IsAlive())
        return;

    // A weapon the player already carries is refilled, not swapped - but only up close, so walking
    // past a box of your own gun does nothing while standing on it tops the pool up.
    for (unsigned slot = 0; slot < 2; ++slot)
    {
        Weapon* held = holder->GetWeapon(slot);
        if (!held || held->GetName() != desc_.name_)
            continue;
        if (distance > Tuning::WeaponDropRefillRadius)
            return;

        const int room = held->GetMaxAmmo() > 0 ? held->GetMaxAmmo() - held->GetAmmo() : 0;
        const int taken = Min(ammo_, room);
        if (taken <= 0)
            return;

        held->SetAmmo(held->GetAmmo() + taken);
        ammo_ -= taken;
        URHO3D_LOGINFO("Weapon box: refilled {} by {} ({} left in the box)", held->GetName().c_str(), taken, ammo_);
        if (ammo_ <= 0)
        {
            done_ = true;
            node_->SetEnabled(false);
        }
        return;
    }

    // A different weapon: swap it into the active slot and drop what was there, as a box that will
    // not arm until the player has stepped away from it.
    if (distance > Tuning::WeaponDropPickupRadius)
        return;
    if (ammo_ <= 0)
    {
        done_ = true;
        node_->SetEnabled(false);
        return;
    }

    const unsigned active = holder->GetActiveSlot();
    Weapon* current = holder->GetWeapon(active);
    if (Scene* scene = node_->GetScene())
        if (current)
            SpawnWeaponDrop(scene, player_->GetWorldPosition(), current->GetDesc(), current->GetAmmo(), true);

    holder->SetWeapon(active, desc_, ammo_);
    URHO3D_LOGINFO("Weapon box: swapped {} for {} ({} rounds)", current ? current->GetName().c_str() : "empty slot",
        desc_.name_.c_str(), ammo_);
    done_ = true;
    node_->SetEnabled(false);
}

void WeaponDrop::HandleEndFrame(StringHash eventType, VariantMap& eventData)
{
    if (done_ && node_)
        node_->Remove();
}

Node* SpawnWeaponDrop(Scene* scene, const Vector3& position, const WeaponDesc& weapon, int ammo,
    bool requireArming)
{
    // An empty box is litter that can only swap an empty gun into your hands.
    if (!scene || weapon.name_.empty() || ammo <= 0)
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
    place.y_ += BoxHover;

    Node* node = scene->CreateChild("WeaponDrop");
    node->SetWorldPosition(place);

    Node* visual = node->CreateChild("Visual");
    auto* model = visual->CreateComponent<StaticModel>();
    auto* cache = scene->GetContext()->GetSubsystem<ResourceCache>();
    auto* materials = scene->GetContext()->GetSubsystem<MaterialLibrary>();
    Material* tint = materials ? materials->Get(weapon.dropMaterial_.empty() ? "dropGray" : weapon.dropMaterial_) : nullptr;

    Model* crateMesh = cache ? cache->GetResource<Model>("Models/crate.mdl") : nullptr;
    if (crateMesh)
    {
        visual->SetPosition(Vector3(0.0f, -0.34f, 0.0f));
        visual->SetScale(Vector3::ONE * 0.72f);
        model->SetModel(crateMesh);
        if (tint)
            model->SetMaterial(0, tint);
        if (Material* m1 = cache->GetResource<Material>("Materials/crate_structure_Lit.xml"))
            model->SetMaterial(1, m1);
        if (Material* m2 = cache->GetResource<Material>("Materials/crate_accent_Lit.xml"))
            model->SetMaterial(2, m2);
    }
    else
    {
        visual->SetScale(Vector3::ONE * BoxSize);
        model->SetModel(cache ? cache->GetResource<Model>("Models/Box.mdl") : nullptr);
        if (tint)
            model->SetMaterial(tint);
    }

    auto* drop = node->CreateComponent<WeaponDrop>();
    drop->SetDrop(weapon, ammo, requireArming);
    return node;
}

}
