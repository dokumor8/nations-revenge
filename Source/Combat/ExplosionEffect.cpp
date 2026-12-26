#include "Combat/ExplosionEffect.h"

#include <Urho3D/Core/CoreEvents.h>
#include <Urho3D/Graphics/Material.h>
#include <Urho3D/Graphics/Model.h>
#include <Urho3D/Graphics/StaticModel.h>
#include <Urho3D/Graphics/Technique.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

#include "Audio/SoundManager.h"
#include "Core/MaterialLibrary.h"

namespace Nr
{

namespace
{

/// Presentation, not balance, so it lives here rather than in CombatTuning.h.
constexpr float EffectLifetime = 0.35f;
/// The shell starts at this fraction of the blast radius and reaches 1.0 exactly as it fades out.
constexpr float ShellStartFraction = 0.35f;
/// The hot core is gone this far into the effect. Also sizes it: the core starts at this fraction of
/// the blast radius, deliberately below the player's eye height so a disc jump does not put the
/// camera inside an opaque sphere.
constexpr float CoreFraction = 0.28f;

/// A material for the effect: a clone of the library's base with an unlit technique swapped in, so
/// a blast is the same colour from every angle and does not need a light to be visible. Alpha is
/// handled by the caller through MatDiffColor.
SharedPtr<Material> MakeEffectMaterial(Context* context, const ea::string& technique,
    const Color& color)
{
    auto* cache = context->GetSubsystem<ResourceCache>();
    if (!cache)
        return nullptr;

    // Built from the library's solid material so the clone starts with a technique slot to replace;
    // a Material created from scratch has none, and SetTechnique silently does nothing on it.
    SharedPtr<Material> material = MaterialLibrary::CreateSolid(context, color, 0.6f);
    if (!material)
        return nullptr;

    // The library's materials are PBR, and a clone carries that shader define with it. Left in
    // place it overrides the unlit technique and the sphere samples a missing albedo texture
    // instead of using MatDiffColor, which renders the engine's magenta "no texture" checker.
    material->SetVertexShaderDefines("");
    material->SetPixelShaderDefines("");

    if (Technique* loaded = cache->GetResource<Technique>(technique))
        material->SetTechnique(0, loaded);
    else
        URHO3D_LOGWARNING("Explosion effect technique '{}' is missing; using the default", technique.c_str());

    material->SetShaderParameter("MatDiffColor", color);
    return material;
}

}

ExplosionEffect::ExplosionEffect(Context* context)
    : LogicComponent(context)
{
    SetUpdateEventMask(USE_UPDATE);
    // The node is removed at the end of the frame, never from inside its own Update.
    SubscribeToEvent(E_ENDFRAME, URHO3D_HANDLER(ExplosionEffect, HandleEndFrame));
}

void ExplosionEffect::RegisterObject(Context* context)
{
    context->AddFactoryReflection<ExplosionEffect>("Component/Nr/ExplosionEffect");
}

void ExplosionEffect::Setup(float radius)
{
    radius_ = Max(radius, 0.2f);
    age_ = 0.0f;
    dead_ = false;

    auto* cache = GetSubsystem<ResourceCache>();
    Model* sphere = cache ? cache->GetResource<Model>("Models/Sphere.mdl") : nullptr;
    if (!sphere || !node_)
        return;

    // The shell: the blast radius itself, drawn as a translucent bubble that fades as it grows.
    Node* shellNode = node_->CreateChild("Shell");
    auto* shell = shellNode->CreateComponent<StaticModel>();
    shell->SetModel(sphere);
    shellMaterial_ = MakeEffectMaterial(context_, "Techniques/NoTextureUnlitAlpha.xml",
        Color(1.0f, 0.52f, 0.16f, 0.42f));
    if (!shellMaterial_)
    {
        URHO3D_LOGWARNING("Explosion shell has no material; the blast will be invisible");
    }
    shell->SetMaterial(shellMaterial_);
    shell_ = shell;

    // The core: a small, hot flash, opaque so it reads against the sky as well as against ground.
    Node* coreNode = node_->CreateChild("Core");
    auto* core = coreNode->CreateComponent<StaticModel>();
    core->SetModel(sphere);
    core->SetMaterial(MakeEffectMaterial(context_, "Techniques/NoTextureUnlit.xml",
        Color(1.0f, 0.94f, 0.72f)));
    core_ = core;

    shellNode->SetScale(Vector3::ONE * (radius_ * ShellStartFraction * 2.0f));
    coreNode->SetScale(Vector3::ONE * (radius_ * CoreFraction * 2.0f));
}

void ExplosionEffect::Update(float timeStep)
{
    if (dead_ || !node_)
        return;

    age_ += timeStep;
    const float t = age_ / EffectLifetime;
    if (t >= 1.0f)
    {
        dead_ = true;
        // Hidden this frame; deleted at the end of it, where removing a node is safe.
        node_->SetEnabledRecursive(false);
        return;
    }

    // Grow to exactly the blast radius: the sphere the eye ends on is the sphere the damage and
    // knockback used, which is the whole point of drawing it at all.
    if (StaticModel* shell = shell_)
    {
        const float shellRadius = radius_ * (ShellStartFraction + (1.0f - ShellStartFraction) * t);
        shell->GetNode()->SetScale(Vector3::ONE * (shellRadius * 2.0f));
        if (shellMaterial_)
        {
            shellMaterial_->SetShaderParameter("MatDiffColor",
                Color(1.0f, 0.52f, 0.16f, 0.42f * (1.0f - t)));
        }
    }

    if (StaticModel* core = core_)
    {
        const float coreT = Clamp(t / CoreFraction, 0.0f, 1.0f);
        const float coreRadius = Max(radius_ * CoreFraction * (1.0f - coreT), 0.001f);
        core->GetNode()->SetScale(Vector3::ONE * (coreRadius * 2.0f));
    }
}

void ExplosionEffect::HandleEndFrame(StringHash eventType, VariantMap& eventData)
{
    if (dead_ && node_)
        node_->Remove();
}

Node* SpawnExplosionEffect(Scene* scene, const Vector3& position, float radius)
{
    if (!scene)
        return nullptr;

    // Registered on first use, like the projectile body: the fixed weapon interface has nowhere to
    // declare an init step, and IsReflected keeps a second registration from being logged as an error.
    if (!scene->GetContext()->IsReflected<ExplosionEffect>())
        ExplosionEffect::RegisterObject(scene->GetContext());

    Node* node = scene->CreateChild("Explosion");
    node->SetPosition(position);

    auto* effect = node->CreateComponent<ExplosionEffect>();
    if (!effect)
    {
        URHO3D_LOGERROR("Could not create an explosion effect");
        node->Remove();
        return nullptr;
    }

    effect->Setup(radius);

    {
        using namespace Explosion;
        VariantMap& eventData = node->GetEventDataMap();
        eventData[P_POSITION] = position;
        eventData[P_RADIUS] = radius;
        node->SendEvent(E_EXPLOSION, eventData);
    }

    if (auto* sounds = scene->GetContext()->GetSubsystem<SoundManager>())
        sounds->Play3D("explosion", position, 0.90f, 1.0f, 12.0f, 220.0f);

    return node;
}

}

