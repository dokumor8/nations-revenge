#include "World/Turret.h"

#include <Urho3D/Core/Context.h>
#include <Urho3D/Graphics/Camera.h>
#include <Urho3D/Graphics/Model.h>
#include <Urho3D/Graphics/StaticModel.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Math/Quaternion.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

#include "Combat/CombatTuning.h"
#include "Combat/Weapon.h"
#include "Core/CollisionLayers.h"
#include "Core/MaterialLibrary.h"

namespace Nr
{

namespace
{

/// How close the player's eye has to be to climb in.
constexpr float ReachHorizontal = 4.5f;
constexpr float ReachVertical = 3.0f;
/// Where the eye sits relative to the head: in front of the gun shield and above the barrel, so the
/// turret's own body is never in the way of the view.
const Vector3 EyeOffset(0.0f, 0.55f, 1.55f);
/// Field of view, resting and zoomed.
constexpr float BaseFov = 78.0f;
constexpr float ZoomFov = 32.0f;
/// The gun cannot be pointed straight up or into the floor of the platform.
constexpr float MinPitch = -70.0f;
constexpr float MaxPitch = 60.0f;

Node* AddBox(Node* parent, const ea::string& name, const Vector3& position, const Vector3& scale,
    Material* material)
{
    auto* cache = parent->GetScene()->GetContext()->GetSubsystem<ResourceCache>();

    Node* node = parent->CreateChild(name);
    node->SetPosition(position);
    node->SetScale(scale);

    auto* model = node->CreateComponent<StaticModel>();
    model->SetModel(cache->GetResource<Model>("Models/Box.mdl"));
    if (material)
        model->SetMaterial(material);
    return node;
}

}

Turret::Turret(Context* context)
    : LogicComponent(context)
{
    // The gun is its own WeaponHolder and ticks itself; the turret is driven from outside.
    SetUpdateEventMask(USE_NO_EVENT);
}

void Turret::RegisterObject(Context* context)
{
    context->AddFactoryReflection<Turret>("Component/Nr/Turret");
}

void Turret::Setup(const TurretDesc& desc, MaterialLibrary& materials)
{
    yaw_ = desc.yaw_;
    pitch_ = 0.0f;

    head_ = AddBox(node_, "Head", Vector3::ZERO, Vector3(2.4f, 1.6f, 2.4f), materials.Get("accent"));
    barrel_ = AddBox(head_, "Barrel", Vector3(0.0f, 0.0f, 1.9f), Vector3(0.35f, 0.35f, 3.0f),
        materials.Get("tower"));

    Node* cameraNode = node_->CreateChild("Camera");
    cameraNode->SetPosition(EyeOffset);
    camera_ = cameraNode->CreateComponent<Camera>();
    if (camera_)
    {
        camera_->SetFarClip(2500.0f);
        camera_->SetFov(BaseFov);
    }

    holder_ = node_->CreateComponent<WeaponHolder>();
    if (holder_)
    {
        holder_->SetWeapon(0, CombatTuning::TurretGun());
        holder_->SelectSlot(0);
        holder_->SetHitMask(Layer::World | Layer::Enemy);
    }

    UpdateAim();
}

bool Turret::InReach(const Vector3& eyePosition) const
{
    const Vector3 delta = eyePosition - GetEye();
    const float horizontal = Vector2(delta.x_, delta.z_).Length();
    return horizontal <= ReachHorizontal && Abs(delta.y_) <= ReachVertical;
}

Vector3 Turret::GetEye() const
{
    if (!node_)
        return Vector3::ZERO;

    return node_->GetWorldPosition() + node_->GetWorldRotation() * EyeOffset;
}

Vector3 Turret::GetDirection() const
{
    return node_ ? node_->GetWorldRotation() * Vector3::FORWARD : Vector3::FORWARD;
}

void Turret::UpdateAim()
{
    if (!node_)
        return;

    node_->SetRotation(Quaternion(pitch_, yaw_, 0.0f));

    if (holder_)
        holder_->SetAim(GetEye(), GetDirection());
}

void Turret::SetLook(float yaw, float pitch)
{
    yaw_ = yaw;
    pitch_ = Clamp(pitch, MinPitch, MaxPitch);
    UpdateAim();
}

void Turret::SetTrigger(bool held)
{
    if (!holder_)
        return;

    UpdateAim();
    holder_->SetTriggerHeld(held);
}

void Turret::SetZoom(bool zoomed)
{
    if (camera_)
        camera_->SetFov(zoomed ? ZoomFov : BaseFov);
}

}
