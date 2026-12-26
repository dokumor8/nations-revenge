#include "Combat/BeamEffect.h"

#include <Urho3D/Core/CoreEvents.h>
#include <Urho3D/Graphics/Material.h>
#include <Urho3D/Graphics/Model.h>
#include <Urho3D/Graphics/StaticModel.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Math/Quaternion.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

#include "Core/MaterialLibrary.h"

namespace Nr
{

namespace
{

constexpr float BeamLifetime = 0.14f;
constexpr float BeamRadius = 0.045f;
constexpr float CoreRadius = 0.020f;
constexpr float ImpactStartDiameter = 0.48f;

}

BeamEffect::BeamEffect(Context* context)
    : LogicComponent(context)
{
    SetUpdateEventMask(USE_UPDATE);
    SubscribeToEvent(E_ENDFRAME, URHO3D_HANDLER(BeamEffect, HandleEndFrame));
}

void BeamEffect::RegisterObject(Context* context)
{
    context->AddFactoryReflection<BeamEffect>("Component/Nr/BeamEffect");
}

void BeamEffect::Setup(const Vector3& start, const Vector3& end, const Color& color, bool hasImpact)
{
    age_ = 0.0f;
    dead_ = false;
    beamColor_ = color;
    coreColor_ = Color(
        Lerp(color.r_, 1.0f, 0.72f),
        Lerp(color.g_, 1.0f, 0.72f),
        Lerp(color.b_, 1.0f, 0.72f),
        Min(1.0f, color.a_ + 0.06f));
    impactColor_ = Color(coreColor_.r_, coreColor_.g_, coreColor_.b_, 0.92f);

    if (!node_)
        return;

    const Vector3 delta = end - start;
    length_ = delta.Length();
    if (length_ < 0.05f)
    {
        dead_ = true;
        node_->SetEnabledRecursive(false);
        return;
    }

    auto* cache = GetSubsystem<ResourceCache>();
    Model* cylinder = cache ? cache->GetResource<Model>("Models/Cylinder.mdl") : nullptr;
    Model* sphere = cache ? cache->GetResource<Model>("Models/Sphere.mdl") : nullptr;
    if (!cylinder)
        return;

    const Vector3 dir = delta / length_;
    const Vector3 midpoint = (start + end) * 0.5f;
    const Quaternion rot(Vector3::UP, dir);

    Node* beamNode = node_->CreateChild("Beam");
    beamNode->SetWorldPosition(midpoint);
    beamNode->SetWorldRotation(rot);
    beamNode->SetScale(Vector3(BeamRadius * 2.0f, length_, BeamRadius * 2.0f));
    auto* beamModel = beamNode->CreateComponent<StaticModel>();
    beamModel->SetModel(cylinder);
    beamMaterial_ = MaterialLibrary::CreateUnlitAlpha(context_, beamColor_);
    if (beamMaterial_)
        beamModel->SetMaterial(beamMaterial_);
    beam_ = beamModel;

    Node* coreNode = node_->CreateChild("Core");
    coreNode->SetWorldPosition(midpoint);
    coreNode->SetWorldRotation(rot);
    coreNode->SetScale(Vector3(CoreRadius * 2.0f, length_, CoreRadius * 2.0f));
    auto* coreModel = coreNode->CreateComponent<StaticModel>();
    coreModel->SetModel(cylinder);
    coreMaterial_ = MaterialLibrary::CreateUnlitAlpha(context_, coreColor_);
    if (coreMaterial_)
        coreModel->SetMaterial(coreMaterial_);
    core_ = coreModel;

    if (hasImpact && sphere)
    {
        Node* impactNode = node_->CreateChild("Impact");
        impactNode->SetWorldPosition(end);
        impactNode->SetScale(Vector3::ONE * ImpactStartDiameter);
        auto* impactModel = impactNode->CreateComponent<StaticModel>();
        impactModel->SetModel(sphere);
        impactMaterial_ = MaterialLibrary::CreateUnlitAlpha(context_, impactColor_);
        if (impactMaterial_)
            impactModel->SetMaterial(impactMaterial_);
        impact_ = impactModel;
    }
}

void BeamEffect::Update(float timeStep)
{
    if (dead_ || !node_)
        return;

    age_ += timeStep;
    const float t = age_ / BeamLifetime;
    if (t >= 1.0f)
    {
        dead_ = true;
        node_->SetEnabledRecursive(false);
        return;
    }

    const float fade = 1.0f - t;
    const float diameterScale = 1.0f - 0.55f * t;

    if (StaticModel* beam = beam_)
    {
        beam->GetNode()->SetScale(Vector3(BeamRadius * 2.0f * diameterScale, length_,
            BeamRadius * 2.0f * diameterScale));
        if (beamMaterial_)
        {
            beamMaterial_->SetShaderParameter("MatDiffColor",
                Color(beamColor_.r_, beamColor_.g_, beamColor_.b_, beamColor_.a_ * fade));
        }
    }

    if (StaticModel* core = core_)
    {
        core->GetNode()->SetScale(Vector3(CoreRadius * 2.0f * diameterScale, length_,
            CoreRadius * 2.0f * diameterScale));
        if (coreMaterial_)
        {
            coreMaterial_->SetShaderParameter("MatDiffColor",
                Color(coreColor_.r_, coreColor_.g_, coreColor_.b_, coreColor_.a_ * fade * fade));
        }
    }

    if (StaticModel* impact = impact_)
    {
        const float impactDiam = ImpactStartDiameter * (1.0f + 0.65f * t);
        impact->GetNode()->SetScale(Vector3::ONE * impactDiam);
        if (impactMaterial_)
        {
            impactMaterial_->SetShaderParameter("MatDiffColor",
                Color(impactColor_.r_, impactColor_.g_, impactColor_.b_, impactColor_.a_ * fade));
        }
    }
}

void BeamEffect::HandleEndFrame(StringHash eventType, VariantMap& eventData)
{
    if (dead_ && node_)
        node_->Remove();
}

Node* SpawnBeamEffect(Scene* scene, const Vector3& start, const Vector3& end, const Color& color,
    bool hasImpact)
{
    if (!scene)
        return nullptr;

    if (!scene->GetContext()->IsReflected<BeamEffect>())
        BeamEffect::RegisterObject(scene->GetContext());

    Node* node = scene->CreateChild("BeamTracer");
    node->SetWorldPosition((start + end) * 0.5f);

    auto* effect = node->CreateComponent<BeamEffect>();
    if (!effect)
    {
        URHO3D_LOGERROR("Could not create a beam effect");
        node->Remove();
        return nullptr;
    }

    effect->Setup(start, end, color, hasImpact);
    return node;
}

}
