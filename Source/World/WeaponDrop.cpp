#include "World/WeaponDrop.h"

#include <Urho3D/Core/Context.h>
#include <Urho3D/Core/CoreEvents.h>
#include <Urho3D/Core/StringUtils.h>
#include <Urho3D/Graphics/Material.h>
#include <Urho3D/Graphics/Model.h>
#include <Urho3D/Graphics/StaticModel.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Math/Quaternion.h>
#include <Urho3D/Math/Ray.h>
#include <Urho3D/Math/Vector2.h>
#include <Urho3D/Physics/PhysicsWorld.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

#include "Combat/Health.h"
#include "Core/CollisionLayers.h"
#include "Core/MaterialLibrary.h"
#include "Core/Tuning.h"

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
/// How far above the drop point the ground probe starts (see HealPack - must not reach a roof).
constexpr float GroundProbeUp = 3.0f;
constexpr float GroundProbeDown = 60.0f;
/// Explicit [E] pickup reach and look-cone parameters.
constexpr float DropReachHorizontal = 3.6f;
constexpr float DropReachVertical = 3.0f;
constexpr float DropRefillVertical = 2.4f;
constexpr float DropLookRadius = 1.15f;
constexpr float DropLookMarginDegrees = 10.0f;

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
    (void)requireArming;
    desc_ = weapon;
    ammo_ = ammo;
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
}

bool WeaponDrop::InReach(const Vector3& eyePosition) const
{
    if (done_ || !node_ || !node_->IsEnabled() || ammo_ <= 0)
        return false;

    const Vector3 delta = eyePosition - node_->GetWorldPosition();
    const float horizontal = Vector2(delta.x_, delta.z_).Length();
    return horizontal <= DropReachHorizontal && Abs(delta.y_) <= DropReachVertical;
}

bool WeaponDrop::IsLookedAt(const Vector3& eyePosition, const Vector3& eyeDirection) const
{
    if (done_ || !node_ || !node_->IsEnabled() || ammo_ <= 0)
        return false;

    const Vector3 toBox = node_->GetWorldPosition() - eyePosition;
    const float distance = toBox.Length();
    if (distance < 0.05f)
        return true;
    if (eyeDirection.LengthSquared() < 1e-6f)
        return false;

    const float cone = atan2f(DropLookRadius, Max(distance, 0.5f)) +
        DropLookMarginDegrees * M_DEGTORAD;
    return eyeDirection.Normalized().DotProduct(toBox / distance) >= cosf(cone);
}

ea::string WeaponDrop::GetPromptText(const WeaponHolder* holder) const
{
    if (holder)
    {
        for (unsigned slot = 0; slot < 2; ++slot)
        {
            Weapon* held = holder->GetWeapon(slot);
            if (!held || held->GetName() != desc_.name_)
                continue;

            const int maxAmmo = held->GetMaxAmmo();
            if (maxAmmo > 0 && held->GetAmmo() < maxAmmo)
            {
                const int amount = Min(ammo_, maxAmmo - held->GetAmmo());
                if (amount > 0)
                    return Format("Auto-refill {} (+{})", desc_.name_.c_str(), amount);
            }
            return Format("{} (ammo full)", desc_.name_.c_str());
        }
    }

    return Format("[E] Pick up {} ({} ammo)", desc_.name_.c_str(), ammo_);
}

bool WeaponDrop::TryAutoRefill(Node* playerNode, ea::string& outMsg)
{
    outMsg.clear();
    if (!playerNode || done_ || !node_ || !node_->IsEnabled() || ammo_ <= 0)
        return false;

    auto* holder = playerNode->GetComponent<WeaponHolder>();
    auto* health = playerNode->GetComponent<Health>();
    if (!holder || (health && !health->IsAlive()))
        return false;

    const Vector3 bodyCentre = playerNode->GetWorldPosition() + Vector3(0.0f, Tuning::PlayerHeight * 0.5f, 0.0f);
    const Vector3 delta = bodyCentre - node_->GetWorldPosition();
    const float horizontal = Vector2(delta.x_, delta.z_).Length();
    if (horizontal > Tuning::WeaponDropRefillRadius || Abs(delta.y_) > DropRefillVertical)
        return false;

    for (unsigned slot = 0; slot < 2; ++slot)
    {
        Weapon* held = holder->GetWeapon(slot);
        if (!held || held->GetName() != desc_.name_)
            continue;

        const int maxAmmo = held->GetMaxAmmo();
        if (maxAmmo > 0 && held->GetAmmo() < maxAmmo)
        {
            const int taken = Min(ammo_, maxAmmo - held->GetAmmo());
            if (taken > 0)
            {
                held->SetAmmo(held->GetAmmo() + taken);
                ammo_ -= taken;
                outMsg = Format("Refilled {} (+{})", desc_.name_.c_str(), taken);
                URHO3D_LOGINFO("Weapon box: auto-refilled {} by {} ({} left in the box)",
                    held->GetName().c_str(), taken, ammo_);
                if (ammo_ <= 0)
                {
                    done_ = true;
                    node_->SetEnabled(false);
                }
                return true;
            }
        }
        return false;
    }

    return false;
}

bool WeaponDrop::TryInteract(Node* playerNode, ea::string& outMsg)
{
    outMsg.clear();
    if (!playerNode || done_ || !node_ || !node_->IsEnabled() || ammo_ <= 0)
        return false;

    const Vector3 eyePos = playerNode->GetWorldPosition() + Vector3(0.0f, Tuning::PlayerEyeHeight, 0.0f);
    if (!InReach(eyePos))
    {
        Node* cameraNode = playerNode->GetChild("Camera", false);
        if (!cameraNode || !InReach(cameraNode->GetWorldPosition()))
            return false;
    }

    auto* holder = playerNode->GetComponent<WeaponHolder>();
    auto* health = playerNode->GetComponent<Health>();
    if (!holder || (health && !health->IsAlive()))
        return false;

    // A weapon the player already carries is refilled from the crate pool, never swapped.
    for (unsigned slot = 0; slot < 2; ++slot)
    {
        Weapon* held = holder->GetWeapon(slot);
        if (!held || held->GetName() != desc_.name_)
            continue;

        const int maxAmmo = held->GetMaxAmmo();
        const int room = maxAmmo > 0 ? maxAmmo - held->GetAmmo() : 0;
        const int taken = Min(ammo_, room);
        if (taken <= 0)
        {
            outMsg = Format("{} ammo already full", desc_.name_.c_str());
            return false;
        }

        held->SetAmmo(held->GetAmmo() + taken);
        ammo_ -= taken;
        outMsg = Format("Refilled {} (+{})", desc_.name_.c_str(), taken);
        URHO3D_LOGINFO("Weapon box: refilled {} by {} ({} left in the box)", held->GetName().c_str(), taken, ammo_);
        if (ammo_ <= 0)
        {
            done_ = true;
            node_->SetEnabled(false);
        }
        return true;
    }

    // A different weapon: swap it into the active slot and drop what was there.
    const unsigned active = holder->GetActiveSlot();
    Weapon* current = holder->GetWeapon(active);
    if (Scene* scene = node_->GetScene())
        if (current)
            SpawnWeaponDrop(scene, playerNode->GetWorldPosition(), current->GetDesc(), current->GetAmmo(), false);

    holder->SetWeapon(active, desc_, ammo_);
    outMsg = Format("Equipped {} ({} ammo)", desc_.name_.c_str(), ammo_);
    URHO3D_LOGINFO("Weapon box: swapped {} for {} ({} rounds)",
        current ? current->GetName().c_str() : "empty slot", desc_.name_.c_str(), ammo_);
    done_ = true;
    node_->SetEnabled(false);
    return true;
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
