#include "World/LaunchPad.h"

#include <cmath>

#include <Urho3D/Core/Context.h>
#include <Urho3D/Graphics/Graphics.h>
#include <Urho3D/Graphics/Material.h>
#include <Urho3D/Graphics/Model.h>
#include <Urho3D/Graphics/StaticModel.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Math/Quaternion.h>
#include <Urho3D/Math/Ray.h>
#include <Urho3D/Physics/PhysicsWorld.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

#include "Audio/SoundManager.h"
#include "Combat/Health.h"
#include "Combat/Knockback.h"
#include "Core/CollisionLayers.h"
#include "Core/MaterialLibrary.h"
#include "Movement/PlayerController.h"

namespace Nr
{

namespace
{

void TierColors(int tier, Color& outDiffuse, Color& outEmissive)
{
    if (tier <= 1)
    {
        outDiffuse = Color(0.18f, 0.78f, 1.00f);
        outEmissive = Color(0.08f, 0.45f, 0.85f);
    }
    else if (tier == 2)
    {
        outDiffuse = Color(0.20f, 0.96f, 0.65f);
        outEmissive = Color(0.10f, 0.65f, 0.40f);
    }
    else
    {
        outDiffuse = Color(1.00f, 0.82f, 0.22f);
        outEmissive = Color(0.75f, 0.48f, 0.06f);
    }
}

} // namespace

LaunchPad::LaunchPad(Context* context)
    : LogicComponent(context)
{
    SetUpdateEventMask(USE_FIXEDUPDATE | USE_UPDATE);
}

void LaunchPad::RegisterObject(Context* context)
{
    context->AddFactoryReflection<LaunchPad>("Component/Nr/LaunchPad");
}

float LaunchPad::SpeedMultiplierForTier(int tier)
{
    if (tier <= 1)
        return 1.00f;
    if (tier == 2)
        return 1.30f;
    return 1.65f;
}

void LaunchPad::Setup(const LaunchPadDesc& desc, MaterialLibrary* materials)
{
    padName_ = desc.name_.empty() ? "LaunchPad" : desc.name_;
    baseSpeed_ = Max(desc.speed_, 1.0f);
    tier_ = Clamp(desc.tier_, 1, MaxTier);
    radius_ = Max(desc.radius_, 0.5f);
    cooldown_ = 0.0f;
    pulsePhase_ = 0.0f;
    materials_ = materials;

    if (desc.direction_.LengthSquared() < 1e-6f)
        direction_ = Vector3(0.0f, 0.45f, 0.89f).Normalized();
    else
        direction_ = desc.direction_.Normalized();

    if (node_)
    {
        if (Scene* scene = node_->GetScene())
        {
            if (auto* physics = scene->GetComponent<PhysicsWorld>())
            {
                Vector3 pos = node_->GetWorldPosition();
                PhysicsRaycastResult res;
                physics->RaycastSingle(res, Ray(Vector3(pos.x_, pos.y_ + 6.0f, pos.z_), Vector3::DOWN),
                    10.0f, Layer::World);
                if (res.body_)
                {
                    pos.y_ = res.position_.y_;
                    node_->SetWorldPosition(pos);
                }
            }
        }
    }

    BuildVisuals();
    UpdateTierVisuals();
}

void LaunchPad::BuildVisuals()
{
    if (!node_)
        return;

    coreModels_.clear();
    chevronModels_.clear();
    tierPips_.clear();

    auto* cache = GetSubsystem<ResourceCache>();
    Model* boxModel = cache ? cache->GetResource<Model>("Models/Box.mdl") : nullptr;
    if (!boxModel)
        return;

    const float launchYaw = (direction_.x_ * direction_.x_ + direction_.z_ * direction_.z_ > 1e-6f)
        ? (atan2f(direction_.x_, direction_.z_) / M_DEGTORAD)
        : 0.0f;

    auto addBox = [&](Node* parent, const ea::string& name, const Vector3& pos, const Vector3& scale,
                      const Quaternion& rot, Material* mat) -> StaticModel*
    {
        Node* child = parent->CreateChild(name);
        child->SetPosition(pos);
        child->SetRotation(rot);
        child->SetScale(scale);
        auto* model = child->CreateComponent<StaticModel>();
        model->SetModel(boxModel);
        if (mat)
            model->SetMaterial(mat);
        return model;
    };

    // Non-solid frame & core plate so skiing players never catch an edge.
    Material* frameMat = materials_ ? materials_->Get("turretSocket") : nullptr;
    addBox(node_, "PadFrame", Vector3(0.0f, 0.11f, 0.0f),
        Vector3(radius_ * 1.9f, 0.22f, radius_ * 1.9f), Quaternion::IDENTITY, frameMat);

    StaticModel* core = addBox(node_, "PadCore", Vector3(0.0f, 0.14f, 0.0f),
        Vector3(radius_ * 1.5f, 0.12f, radius_ * 1.5f), Quaternion::IDENTITY, nullptr);
    if (core)
        coreModels_.push_back(WeakPtr<StaticModel>(core));

    Node* chevronsRoot = node_->CreateChild("Chevrons");
    chevronsRoot->SetRotation(Quaternion(launchYaw, Vector3::UP));

    // Side guide rails along the launch axis.
    const float railX = radius_ * 0.78f;
    const float railLen = radius_ * 1.45f;
    for (int side = -1; side <= 1; side += 2)
    {
        StaticModel* rail = addBox(chevronsRoot, side < 0 ? "RailL" : "RailR",
            Vector3(static_cast<float>(side) * railX, 0.24f, 0.0f),
            Vector3(0.16f, 0.16f, railLen), Quaternion::IDENTITY, nullptr);
        if (rail)
            coreModels_.push_back(WeakPtr<StaticModel>(rail));
    }

    // 3 glowing V-chevrons stacked along local +Z and pitched slightly upward.
    const float barLen = radius_ * 0.78f;
    const float angleRad = 38.0f * M_DEGTORAD;
    const float sinA = sinf(angleRad);
    const float cosA = cosf(angleRad);
    for (int i = 0; i < 3; ++i)
    {
        const float zPos = (static_cast<float>(i) - 0.75f) * (radius_ * 0.42f);
        Node* chevron = chevronsRoot->CreateChild(Format("Chevron{}", i));
        chevron->SetPosition(Vector3(0.0f, 0.23f + static_cast<float>(i) * 0.03f, zPos));
        chevron->SetRotation(Quaternion(-10.0f, Vector3::RIGHT));

        StaticModel* leftBar = addBox(chevron, "LeftBar",
            Vector3(-barLen * 0.5f * sinA, 0.0f, -barLen * 0.5f * cosA),
            Vector3(0.22f, 0.08f, barLen), Quaternion(38.0f, Vector3::UP), nullptr);
        StaticModel* rightBar = addBox(chevron, "RightBar",
            Vector3(barLen * 0.5f * sinA, 0.0f, -barLen * 0.5f * cosA),
            Vector3(0.22f, 0.08f, barLen), Quaternion(-38.0f, Vector3::UP), nullptr);

        if (leftBar)
            chevronModels_.push_back(WeakPtr<StaticModel>(leftBar));
        if (rightBar)
            chevronModels_.push_back(WeakPtr<StaticModel>(rightBar));
    }

    // Tier indicator pips (1/2/3 lit blocks per side).
    const float pipX = radius_ * 0.90f;
    for (int side = -1; side <= 1; side += 2)
    {
        for (int i = 0; i < MaxTier; ++i)
        {
            const float zPos = (static_cast<float>(i) - 1.0f) * (radius_ * 0.36f);
            StaticModel* pip = addBox(chevronsRoot, Format("Pip{}{}", side < 0 ? "L" : "R", i),
                Vector3(static_cast<float>(side) * pipX, 0.30f, zPos),
                Vector3(0.22f, 0.20f, 0.36f), Quaternion::IDENTITY, nullptr);
            if (pip)
            {
                chevronModels_.push_back(WeakPtr<StaticModel>(pip));
                tierPips_.push_back(WeakPtr<Node>(pip->GetNode()));
            }
        }
    }
}

void LaunchPad::UpdateTierVisuals()
{
    Color diffuse;
    Color emissive;
    TierColors(tier_, diffuse, emissive);

    baseCoreEmissive_ = emissive * 0.55f;
    baseChevronEmissive_ = emissive;

    coreMaterial_ = MaterialLibrary::CreateSolid(context_, diffuse * 0.65f, 0.38f, 0.20f, baseCoreEmissive_);
    chevronMaterial_ = MaterialLibrary::CreateSolid(context_, diffuse, 0.25f, 0.15f, baseChevronEmissive_);

    for (const WeakPtr<StaticModel>& model : coreModels_)
    {
        if (model && coreMaterial_)
            model->SetMaterial(coreMaterial_);
    }
    for (const WeakPtr<StaticModel>& model : chevronModels_)
    {
        if (model && chevronMaterial_)
            model->SetMaterial(chevronMaterial_);
    }

    // 2 sides x MaxTier pips = 6 pips total; pip index % MaxTier < tier_ enables active tier pips.
    for (unsigned i = 0; i < tierPips_.size(); ++i)
    {
        if (Node* pipNode = tierPips_[i])
        {
            const int pipTier = static_cast<int>(i % static_cast<unsigned>(MaxTier));
            pipNode->SetEnabled(pipTier < tier_);
        }
    }
}

void LaunchPad::Update(float timeStep)
{
    if (!GetSubsystem<Graphics>() || !chevronMaterial_)
        return;

    pulsePhase_ += timeStep;
    const float wave = 0.80f + 0.35f * (0.5f + 0.5f * sinf(pulsePhase_ * 4.5f));
    chevronMaterial_->SetShaderParameter("MatEmissiveColor", baseChevronEmissive_ * wave);
}

void LaunchPad::FixedUpdate(float timeStep)
{
    cooldown_ = Max(0.0f, cooldown_ - timeStep);
    if (cooldown_ > 0.0f || !node_)
        return;

    Scene* scene = node_->GetScene();
    if (!scene)
        return;

    if (!player_ || player_->GetScene() != scene)
    {
        ea::vector<Node*> players;
        scene->GetChildrenWithComponent(players, PlayerController::GetTypeStatic(), true);
        player_ = players.empty() ? nullptr : players.front();
    }

    if (!player_)
        return;

    auto* pc = player_->GetComponent<PlayerController>();
    if (!pc || pc->IsFrozen())
        return;

    if (auto* hp = player_->GetComponent<Health>(); hp && !hp->IsAlive())
        return;

    const Vector3 pPos = pc->GetPosition();
    const Vector3 padPos = node_->GetWorldPosition();
    const float horizDist = Vector2(pPos.x_ - padPos.x_, pPos.z_ - padPos.z_).Length();
    const float deltaY = pPos.y_ - padPos.y_;

    if (horizDist <= radius_ && deltaY >= -0.6f && deltaY <= 2.4f)
    {
        const Vector3 launchVel = GetLaunchVelocity();
        if (auto* kb = player_->GetComponent<KnockbackReceiver>())
            kb->AddImpulse(launchVel);

        cooldown_ = TriggerCooldownSeconds;

        if (auto* sounds = GetSubsystem<SoundManager>())
            sounds->Play2D("launchpad_boost", 0.80f, 1.0f + 0.10f * static_cast<float>(tier_ - 1));
    }
}

bool LaunchPad::InReach(const Vector3& eyePosition) const
{
    if (!node_)
        return false;

    const Vector3 anchor = node_->GetWorldPosition() + Vector3(0.0f, 0.5f, 0.0f);
    const Vector3 delta = eyePosition - anchor;
    const float horizontal = Vector2(delta.x_, delta.z_).Length();
    return horizontal <= InteractReachHorizontal && Abs(delta.y_) <= InteractReachVertical;
}

bool LaunchPad::IsLookedAt(const Vector3& eyePosition, const Vector3& eyeDirection) const
{
    if (!node_)
        return false;

    const Vector3 center = node_->GetWorldPosition() + Vector3(0.0f, 0.35f, 0.0f);
    const Vector3 toPad = center - eyePosition;
    const float distance = toPad.Length();
    if (distance < 0.05f)
        return true;

    const float cone = atan2f(LookRadius, Max(distance, 0.5f)) + LookMarginDegrees * M_DEGTORAD;
    return eyeDirection.Normalized().DotProduct(toPad / distance) >= cosf(cone);
}

ea::string LaunchPad::GetPromptText(const Progression& prog) const
{
    (void)prog;
    if (tier_ < MaxTier)
    {
        const int cost = Progression::GetLaunchPadUpgradeCost(tier_);
        return Format("Launch Pad T{}->T{} [E] ({} Cr)", tier_, tier_ + 1, cost);
    }
    return "Launch Pad T3 Max";
}

bool LaunchPad::TryInteract(Progression& prog, ea::string& outMsg)
{
    if (tier_ >= MaxTier)
    {
        outMsg = "Launch Pad is already at T3 Max";
        return false;
    }

    const int nextTier = tier_ + 1;
    const int cost = Progression::GetLaunchPadUpgradeCost(tier_);
    if (!prog.SpendCredits(cost))
    {
        outMsg = Format("Need {} Cr to upgrade Launch Pad to T{} (have {} Cr)",
            cost, nextTier, prog.GetBankedCredits());
        return false;
    }

    tier_ = nextTier;
    UpdateTierVisuals();

    if (auto* sounds = GetSubsystem<SoundManager>())
        sounds->Play2D("blueprint_unlock", 0.75f, 1.15f);

    outMsg = Format("Upgraded {} to T{} (-{} Cr)", padName_.c_str(), tier_, cost);
    URHO3D_LOGINFO("LaunchPad '{}': upgraded to T{} (speed {:.1f} m/s)",
        padName_.c_str(), tier_, GetEffectiveSpeed());
    return true;
}

Node* CreateLaunchPad(Scene* scene, const LaunchPadDesc& desc, MaterialLibrary* materials)
{
    if (!scene)
        return nullptr;

    Context* ctx = scene->GetContext();
    if (!ctx->IsReflected<LaunchPad>())
        LaunchPad::RegisterObject(ctx);

    Node* node = scene->CreateChild(desc.name_.empty() ? "LaunchPad" : desc.name_);
    node->SetWorldPosition(desc.position_);

    auto* pad = node->CreateComponent<LaunchPad>();
    if (pad)
        pad->Setup(desc, materials);

    return node;
}

}
