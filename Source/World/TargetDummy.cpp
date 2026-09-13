#include "World/TargetDummy.h"

#include <Urho3D/Graphics/Material.h>
#include <Urho3D/Graphics/Model.h>
#include <Urho3D/Graphics/StaticModel.h>
#include <Urho3D/Physics/CollisionShape.h>
#include <Urho3D/Physics/RigidBody.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

#include "Combat/Health.h"
#include "Core/CollisionLayers.h"

namespace Nr
{

namespace
{

/// Presentation, not balance: these are how long the two reactions read for, and they live here
/// rather than in CombatTuning.h because nothing about them is a weapon number.
constexpr float FlashDuration = 0.14f;
constexpr float HitLeanDegrees = 7.0f;
constexpr float ToppleDuration = 0.55f;
constexpr float ToppleDegrees = 88.0f;

/// A clone of a material with one shader parameter changed. The clone is the point: the level's
/// materials are shared by every prop that uses them, so tinting one in place would light up the
/// whole range.
SharedPtr<Material> TintedClone(Material* source, const ea::string& parameter, const Color& color)
{
    if (!source)
        return nullptr;

    SharedPtr<Material> clone = source->Clone();
    clone->SetShaderParameter(parameter, color);
    return clone;
}

}

TargetDummy::TargetDummy(Context* context)
    : LogicComponent(context)
{
    SetUpdateEventMask(USE_UPDATE);
}

void TargetDummy::RegisterObject(Context* context)
{
    context->AddFactoryReflection<TargetDummy>("Component/Nr/TargetDummy");
}

Health* TargetDummy::GetHealth() const
{
    return node_ ? node_->GetComponent<Health>() : nullptr;
}

void TargetDummy::Start()
{
    if (Health* health = GetHealth())
        lastFraction_ = health->GetFraction();

    // Kept so the lean and the topple happen on this dummy's own axes rather than on the world's.
    if (node_)
        yaw_ = node_->GetRotation().EulerAngles().y_;
}

void TargetDummy::SetBaseMaterial(Material* material)
{
    bodyMaterial_ = material ? material->Clone() : nullptr;
    // The plate is the aiming reference, so it is the one piece allowed to glow: at range that is
    // what tells the player what they are shooting at.
    plateMaterial_ = TintedClone(material, "MatEmissiveColor", Color(1.00f, 0.30f, 0.10f));
    flashMaterial_ = TintedClone(material, "MatEmissiveColor", Color(1.00f, 0.85f, 0.55f));
    wreckMaterial_ = TintedClone(material, "MatDiffColor", Color(0.10f, 0.10f, 0.12f));

    PaintDefault();
}

void TargetDummy::PaintAll(Material* material)
{
    if (!node_)
        return;

    for (Node* piece : node_->GetChildren())
    {
        if (auto* model = piece->GetComponent<StaticModel>())
            model->SetMaterial(material);
    }
}

void TargetDummy::PaintDefault()
{
    if (!node_)
        return;

    for (Node* piece : node_->GetChildren())
    {
        auto* model = piece->GetComponent<StaticModel>();
        if (!model)
            continue;

        model->SetMaterial(model == plate_.Get() ? plateMaterial_.Get() : bodyMaterial_.Get());
    }
}

void TargetDummy::Update(float timeStep)
{
    Health* health = GetHealth();
    if (!health)
        return;

    const float fraction = health->GetFraction();
    const bool tookDamage = fraction < lastFraction_ - 1e-4f;
    lastFraction_ = fraction;

    if (tookDamage && !destroyed_)
    {
        flashTimer_ = FlashDuration;
        PaintAll(flashMaterial_.Get());
    }

    if (!destroyed_ && !health->IsAlive())
    {
        destroyed_ = true;
        flashTimer_ = 0.0f;
        PaintAll(wreckMaterial_.Get());
        toppleTimer_ = ToppleDuration;

        // A wreck must stop blocking: it should not absorb shots aimed past it, stop the player, nor
        // keep taking damage. Its Health already refuses the last of those.
        if (auto* body = node_->GetComponent<RigidBody>())
            body->SetCollisionLayerAndMask(0, 0);
    }

    if (flashTimer_ > 0.0f)
    {
        flashTimer_ = Max(0.0f, flashTimer_ - timeStep);
        // Motion reads at a distance where a colour change alone does not, so a hit also leans the
        // dummy back and lets it settle.
        const float lean = HitLeanDegrees * (flashTimer_ / FlashDuration);
        node_->SetRotation(Quaternion(yaw_, Vector3::UP) * Quaternion(0.0f, 0.0f, lean));

        if (flashTimer_ <= 0.0f)
        {
            PaintDefault();
            node_->SetRotation(Quaternion(yaw_, Vector3::UP));
        }
    }

    if (toppleTimer_ > 0.0f)
    {
        toppleTimer_ = Max(0.0f, toppleTimer_ - timeStep);
        const float fall = 1.0f - toppleTimer_ / ToppleDuration;
        node_->SetRotation(Quaternion(yaw_, Vector3::UP) * Quaternion(0.0f, 0.0f, -ToppleDegrees * fall));
    }
}

Node* CreateTargetDummy(Scene* scene, const ea::string& name, const Vector3& position,
    const Vector3& size, float health, Material* material, float yawDegrees)
{
    // Boxes on purpose: this is programmer art standing in for a person, and a stack of boxes has
    // obvious parts to aim at (a head, a torso, a plate) without any assets existing yet.
    const float width = Max(size.x_, 0.4f);
    const float height = Max(size.y_, 0.4f);
    const float depth = Max(size.z_, 0.4f);

    auto* cache = scene->GetContext()->GetSubsystem<ResourceCache>();
    Model* boxModel = cache->GetResource<Model>("Models/Box.mdl");

    Node* node = scene->CreateChild(name.empty() ? "TargetDummy" : name);
    node->SetPosition(position - Vector3(0.0f, height * 0.5f, 0.0f));
    node->SetRotation(Quaternion(yawDegrees, Vector3::UP));

    const auto addPiece = [&](const ea::string& pieceName, const Vector3& centre, const Vector3& pieceSize)
    {
        Node* piece = node->CreateChild(pieceName);
        piece->SetPosition(centre);
        piece->SetScale(pieceSize);
        auto* model = piece->CreateComponent<StaticModel>();
        model->SetModel(boxModel);
        return piece;
    };

    addPiece("Feet", Vector3(0.0f, height * 0.05f, 0.0f), Vector3(width * 0.9f, height * 0.1f, depth * 0.7f));
    addPiece("Torso", Vector3(0.0f, height * 0.38f, 0.0f), Vector3(width * 0.62f, height * 0.52f, depth * 0.45f));
    addPiece("Shoulders", Vector3(0.0f, height * 0.66f, 0.0f), Vector3(width, height * 0.12f, depth * 0.35f));
    addPiece("Head", Vector3(0.0f, height * 0.82f, 0.0f), Vector3(width * 0.34f, height * 0.16f, depth * 0.34f));
    // Stuck out of the front face so it is a plate rather than a stripe on the torso.
    Node* plate = addPiece("Aim", Vector3(0.0f, height * 0.40f, depth * 0.25f),
        Vector3(width * 0.4f, height * 0.22f, depth * 0.06f));

    // Health goes on before the dummy component: a LogicComponent runs Start() the moment it is
    // attached, and Start() reads the health it is going to watch.
    auto* hitPoints = node->CreateComponent<Health>();
    hitPoints->SetMax(health > 0.0f ? health : 1.0f, true);

    auto* body = node->CreateComponent<RigidBody>();
    body->SetMass(0.0f);
    body->SetCollisionLayerAndMask(Layer::Enemy,
        Layer::World | Layer::Player | Layer::Enemy | Layer::Projectile);

    auto* shape = node->CreateComponent<CollisionShape>();
    shape->SetBox(Vector3(width * 0.75f, height, depth * 0.6f), Vector3(0.0f, height * 0.5f, 0.0f));

    auto* dummy = node->CreateComponent<TargetDummy>();
    if (dummy)
    {
        dummy->SetAimPlate(plate->GetComponent<StaticModel>());
        dummy->SetBaseMaterial(material);
    }

    return node;
}

}
