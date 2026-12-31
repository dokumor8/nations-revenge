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
#include "Core/Tuning.h"
#include "Ui/Minimap.h"
#include "World/WorldQueries.h"
#include "World/WorldRegistry.h"

namespace Nr
{

namespace
{

/// Where the eye sits relative to the head: in front of the gun shield and above the barrel, so the
/// turret's own body is never in the way of the view.
const Vector3 EyeOffset(0.0f, 0.55f, 1.55f);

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

void Turret::OnSceneSet(Scene* previousScene, Scene* scene)
{
    LogicComponent::OnSceneSet(previousScene, scene);
    if (auto* reg = WorldRegistry::Get(previousScene))
        reg->UnregisterTurret(this);
    if (auto* reg = WorldRegistry::GetOrCreate(scene))
        reg->RegisterTurret(this);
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
        camera_->SetFov(Tuning::TurretBaseFov);
        camera_->SetViewMask(camera_->GetViewMask() & ~Minimap::MarkerViewBit);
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
    return IsInCylinderReach(eyePosition, GetEye(), Tuning::TurretReachHorizontal,
        Tuning::TurretReachVertical);
}

bool Turret::IsLookedAt(const Vector3& eyePosition, const Vector3& eyeDirection) const
{
    if (!node_)
        return false;

    // Aimed at the turret's body (the head box, not the eye offset above it), with a cone that is
    // wide enough to forgive a few degrees of wobble when the player is standing close to it.
    return IsInLookCone(eyePosition, eyeDirection, node_->GetWorldPosition() + Vector3(0.0f, 0.8f, 0.0f),
        Tuning::TurretLookRadius, Tuning::TurretLookMarginDegrees);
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
    pitch_ = Clamp(pitch, Tuning::TurretMinPitch, Tuning::TurretMaxPitch);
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
        camera_->SetFov(zoomed ? Tuning::TurretZoomFov : Tuning::TurretBaseFov);
}

}
