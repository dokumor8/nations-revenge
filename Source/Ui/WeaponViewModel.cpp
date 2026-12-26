#include "Ui/WeaponViewModel.h"

#include <Urho3D/Core/Context.h>
#include <Urho3D/Graphics/Material.h>
#include <Urho3D/Graphics/Model.h>
#include <Urho3D/Graphics/StaticModel.h>
#include <Urho3D/Graphics/Technique.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Math/Quaternion.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

#include "Combat/Weapon.h"
#include "Core/MaterialLibrary.h"
#include "Movement/PlayerController.h"

namespace Nr
{

namespace
{

constexpr float MuzzleFlashDuration = 0.06f;
constexpr float RecoilSpringRate = 14.0f;
constexpr float MaxRecoilZ = 0.11f;
constexpr float MaxRecoilPitch = 9.0f;

StaticModel* CreatePart(Node* parent, const ea::string& name, const char* modelPath,
    const Vector3& position, const Quaternion& rotation, const Vector3& scale,
    Material* material, Node** outNode = nullptr)
{
    if (!parent)
        return nullptr;

    auto* cache = parent->GetContext()->GetSubsystem<ResourceCache>();
    Model* model = cache ? cache->GetResource<Model>(modelPath) : nullptr;
    if (!model)
        return nullptr;

    Node* child = parent->CreateChild(name);
    child->SetPosition(position);
    child->SetRotation(rotation);
    child->SetScale(scale);

    auto* staticModel = child->CreateComponent<StaticModel>();
    staticModel->SetModel(model);
    if (material)
        staticModel->SetMaterial(material);
    staticModel->SetCastShadows(false);

    if (outNode)
        *outNode = child;
    return staticModel;
}

} // namespace

const Vector3 WeaponViewModel::RestPosition(0.28f, -0.24f, 0.52f);

WeaponViewModel::WeaponViewModel(Context* context)
    : LogicComponent(context)
{
    SetUpdateEventMask(USE_UPDATE);
    style_ = ResolveStyle(activeWeapon_);
}

WeaponViewModel::~WeaponViewModel() = default;

void WeaponViewModel::RegisterObject(Context* context)
{
    context->AddFactoryReflection<WeaponViewModel>("Component/Nr/WeaponViewModel");
}

void WeaponViewModel::Start()
{
    if (node_ && !playerNode_)
        playerNode_ = node_->GetParent();
    BuildHierarchy();
    SubscribeToEvent(E_WEAPON_FIRED, URHO3D_HANDLER(WeaponViewModel, HandleWeaponFired));
}

void WeaponViewModel::Stop()
{
    UnsubscribeFromEvent(E_WEAPON_FIRED);
    if (rootNode_)
    {
        rootNode_->Remove();
        rootNode_.Reset();
    }
    built_ = false;
}

void WeaponViewModel::SetVisible(bool visible)
{
    visible_ = visible;
    if (rootNode_)
        rootNode_->SetEnabledRecursive(visible_);
    if (flashNode_)
        flashNode_->SetEnabledRecursive(visible_ && flashTimer_ > 0.0f);
}

void WeaponViewModel::SetPlayerNode(Node* playerNode)
{
    playerNode_ = playerNode;
}

void WeaponViewModel::SetActiveWeapon(const ea::string& weaponName)
{
    if (weaponName.empty() || weaponName == activeWeapon_)
        return;

    activeWeapon_ = weaponName;
    style_ = ResolveStyle(activeWeapon_);
    ApplyWeaponStyle();
}

void WeaponViewModel::BuildHierarchy()
{
    if (built_ || !node_)
        return;

    auto* cache = GetSubsystem<ResourceCache>();
    if (!cache || !cache->GetResource<Model>("Models/Box.mdl"))
        return;

    auto* materials = GetSubsystem<MaterialLibrary>();
    if (materials && materials->Get("weaponBody"))
        bodyMaterial_ = materials->Get("weaponBody")->Clone();
    else
        bodyMaterial_ = MaterialLibrary::CreateSolid(context_, style_.bodyColor_, 0.42f, 0.55f);

    barrelMaterial_ = MaterialLibrary::CreateSolid(context_, style_.barrelColor_, 0.35f, 0.72f);
    accentMaterial_ = MaterialLibrary::CreateSolid(context_, style_.accentColor_, 0.30f, 0.20f,
        style_.accentColor_ * 0.75f);

    if (materials && materials->Get("muzzleFlash"))
        flashMaterial_ = materials->Get("muzzleFlash")->Clone();
    else
        flashMaterial_ = MaterialLibrary::CreateUnlitAlpha(context_, style_.flashColor_);

    if (flashMaterial_)
    {
        if (Technique* additive = cache->GetResource<Technique>("Techniques/NoTextureUnlitAdd.xml", false))
            flashMaterial_->SetTechnique(0, additive);
    }

    rootNode_ = node_->CreateChild("WeaponViewModel");
    rootNode_->SetPosition(RestPosition);

    Node* receiver = nullptr;
    CreatePart(rootNode_, "Receiver", "Models/Box.mdl",
        Vector3::ZERO, Quaternion::IDENTITY, style_.receiverScale_, bodyMaterial_, &receiver);
    receiverNode_ = receiver;

    Node* barrel = nullptr;
    CreatePart(rootNode_, "Barrel", "Models/Cylinder.mdl",
        style_.barrelPos_, Quaternion(90.0f, 0.0f, 0.0f),
        Vector3(style_.barrelDiameter_, style_.barrelLength_, style_.barrelDiameter_),
        barrelMaterial_, &barrel);
    barrelNode_ = barrel;

    Node* shroud = nullptr;
    CreatePart(rootNode_, "Shroud", "Models/Box.mdl",
        style_.shroudPos_, Quaternion::IDENTITY, style_.shroudScale_, bodyMaterial_, &shroud);
    shroudNode_ = shroud;

    Node* muzzleRing = nullptr;
    CreatePart(rootNode_, "MuzzleRing", "Models/Cylinder.mdl",
        Vector3(style_.barrelPos_.x_, style_.barrelPos_.y_, style_.muzzleZ_),
        Quaternion(90.0f, 0.0f, 0.0f),
        Vector3(style_.muzzleDiameter_, style_.muzzleLength_, style_.muzzleDiameter_),
        accentMaterial_, &muzzleRing);
    muzzleRingNode_ = muzzleRing;

    Node* grip = nullptr;
    CreatePart(rootNode_, "Grip", "Models/Box.mdl",
        Vector3(0.0f, -0.058f, -0.06f), Quaternion(18.0f, 0.0f, 0.0f),
        Vector3(0.044f, 0.095f, 0.052f), bodyMaterial_, &grip);
    gripNode_ = grip;

    Node* accent = nullptr;
    CreatePart(rootNode_, "AccentStrip", "Models/Box.mdl",
        style_.accentPos_, Quaternion::IDENTITY, style_.accentScale_, accentMaterial_, &accent);
    accentNode_ = accent;

    flashNode_ = rootNode_->CreateChild("MuzzleFlash");
    flashNode_->SetPosition(Vector3(style_.barrelPos_.x_, style_.barrelPos_.y_, style_.muzzleZ_ + 0.05f));

    CreatePart(flashNode_, "Core", "Models/Sphere.mdl",
        Vector3::ZERO, Quaternion::IDENTITY, Vector3::ONE * 0.085f, flashMaterial_);
    CreatePart(flashNode_, "CrossHorizontal", "Models/Box.mdl",
        Vector3::ZERO, Quaternion::IDENTITY, Vector3(0.22f, 0.022f, 0.022f), flashMaterial_);
    CreatePart(flashNode_, "CrossVertical", "Models/Box.mdl",
        Vector3::ZERO, Quaternion::IDENTITY, Vector3(0.022f, 0.22f, 0.022f), flashMaterial_);

    built_ = true;
    ApplyWeaponStyle();
    if (rootNode_)
        rootNode_->SetEnabledRecursive(visible_);
    if (flashNode_)
        flashNode_->SetEnabledRecursive(visible_ && flashTimer_ > 0.0f);
}

void WeaponViewModel::ApplyWeaponStyle()
{
    if (!built_)
        return;

    if (bodyMaterial_)
    {
        bodyMaterial_->SetShaderParameter("MatDiffColor", style_.bodyColor_);
        bodyMaterial_->SetShaderParameter("MatEmissiveColor", style_.bodyColor_ * 0.10f);
    }
    if (barrelMaterial_)
    {
        barrelMaterial_->SetShaderParameter("MatDiffColor", style_.barrelColor_);
        barrelMaterial_->SetShaderParameter("MatEmissiveColor", style_.barrelColor_ * 0.08f);
    }
    if (accentMaterial_)
    {
        accentMaterial_->SetShaderParameter("MatDiffColor", style_.accentColor_);
        accentMaterial_->SetShaderParameter("MatEmissiveColor", style_.accentColor_ * 0.85f);
    }
    if (flashMaterial_)
        flashMaterial_->SetShaderParameter("MatDiffColor", style_.flashColor_);

    if (receiverNode_)
        receiverNode_->SetScale(style_.receiverScale_);

    if (barrelNode_)
    {
        barrelNode_->SetPosition(style_.barrelPos_);
        barrelNode_->SetScale(Vector3(style_.barrelDiameter_, style_.barrelLength_, style_.barrelDiameter_));
    }

    if (shroudNode_)
    {
        shroudNode_->SetPosition(style_.shroudPos_);
        shroudNode_->SetScale(style_.shroudScale_);
    }

    if (muzzleRingNode_)
    {
        muzzleRingNode_->SetPosition(Vector3(style_.barrelPos_.x_, style_.barrelPos_.y_, style_.muzzleZ_));
        muzzleRingNode_->SetScale(Vector3(style_.muzzleDiameter_, style_.muzzleLength_, style_.muzzleDiameter_));
    }

    if (accentNode_)
    {
        accentNode_->SetPosition(style_.accentPos_);
        accentNode_->SetScale(style_.accentScale_);
    }

    if (flashNode_)
        flashNode_->SetPosition(Vector3(style_.barrelPos_.x_, style_.barrelPos_.y_, style_.muzzleZ_ + 0.055f));
}

WeaponViewModel::WeaponStyle WeaponViewModel::ResolveStyle(const ea::string& weaponName)
{
    WeaponStyle s;

    if (weaponName.contains("Chaingun"))
    {
        const bool storm = weaponName.contains("Storm");
        s.receiverScale_ = Vector3(0.076f, 0.082f, 0.24f);
        s.barrelPos_ = Vector3(0.0f, 0.012f, storm ? 0.26f : 0.24f);
        s.barrelDiameter_ = storm ? 0.068f : 0.062f;
        s.barrelLength_ = storm ? 0.36f : 0.32f;
        s.shroudPos_ = Vector3(0.0f, 0.022f, 0.12f);
        s.shroudScale_ = Vector3(0.074f, 0.048f, 0.18f);
        s.muzzleDiameter_ = storm ? 0.078f : 0.072f;
        s.muzzleLength_ = 0.034f;
        s.muzzleZ_ = s.barrelPos_.z_ + s.barrelLength_ * 0.5f - 0.01f;
        s.accentPos_ = Vector3(0.0f, 0.050f, 0.07f);
        s.accentScale_ = Vector3(0.024f, 0.014f, 0.18f);
        s.bodyColor_ = Color(0.28f, 0.30f, 0.34f);
        s.barrelColor_ = Color(0.46f, 0.49f, 0.54f);
        s.accentColor_ = storm ? Color(1.00f, 0.58f, 0.18f) : Color(0.92f, 0.72f, 0.24f);
        s.flashColor_ = Color(1.00f, 0.86f, 0.38f, 0.94f);
        s.recoilKickZ_ = 0.032f;
        s.recoilKickPitch_ = 1.8f;
        s.rotaryBarrel_ = true;
    }
    else if (weaponName.contains("Grenade"))
    {
        s.receiverScale_ = Vector3(0.090f, 0.092f, 0.25f);
        s.barrelPos_ = Vector3(0.0f, 0.016f, 0.18f);
        s.barrelDiameter_ = 0.088f;
        s.barrelLength_ = 0.24f;
        s.shroudPos_ = Vector3(0.0f, 0.034f, 0.11f);
        s.shroudScale_ = Vector3(0.072f, 0.038f, 0.20f);
        s.muzzleDiameter_ = 0.098f;
        s.muzzleLength_ = 0.042f;
        s.muzzleZ_ = 0.29f;
        s.accentPos_ = Vector3(0.0f, 0.056f, 0.10f);
        s.accentScale_ = Vector3(0.032f, 0.014f, 0.19f);
        s.bodyColor_ = Color(0.25f, 0.30f, 0.21f);
        s.barrelColor_ = Color(0.32f, 0.34f, 0.28f);
        s.accentColor_ = Color(1.00f, 0.42f, 0.14f);
        s.flashColor_ = Color(1.00f, 0.56f, 0.18f, 0.94f);
        s.recoilKickZ_ = 0.085f;
        s.recoilKickPitch_ = 6.5f;
    }
    else if (weaponName.contains("Laser") || weaponName.contains("Rail"))
    {
        const bool rail = weaponName.contains("Rail");
        s.receiverScale_ = Vector3(0.060f, 0.076f, 0.28f);
        s.barrelPos_ = Vector3(0.0f, 0.018f, rail ? 0.28f : 0.25f);
        s.barrelDiameter_ = rail ? 0.046f : 0.038f;
        s.barrelLength_ = rail ? 0.42f : 0.36f;
        s.shroudPos_ = Vector3(0.0f, 0.026f, 0.20f);
        s.shroudScale_ = Vector3(0.050f, 0.032f, rail ? 0.36f : 0.30f);
        s.muzzleDiameter_ = rail ? 0.064f : 0.054f;
        s.muzzleLength_ = 0.032f;
        s.muzzleZ_ = s.barrelPos_.z_ + s.barrelLength_ * 0.5f - 0.01f;
        s.accentPos_ = Vector3(0.0f, 0.046f, 0.18f);
        s.accentScale_ = Vector3(0.020f, 0.012f, rail ? 0.34f : 0.28f);
        s.bodyColor_ = Color(0.20f, 0.26f, 0.30f);
        s.barrelColor_ = Color(0.32f, 0.38f, 0.44f);
        s.accentColor_ = rail ? Color(0.26f, 0.92f, 1.00f) : Color(0.18f, 0.96f, 0.66f);
        s.flashColor_ = rail
            ? Color(0.45f, 0.94f, 1.00f, 0.96f)
            : Color(0.32f, 1.00f, 0.78f, 0.95f);
        s.recoilKickZ_ = 0.065f;
        s.recoilKickPitch_ = 4.5f;
    }
    else
    {
        // Spinfusor / Heavy Spinfusor (default cyan-blue disc launcher)
        const bool heavy = weaponName.contains("Heavy");
        const float bulk = heavy ? 1.12f : 1.0f;
        s.receiverScale_ = Vector3(0.082f * bulk, 0.084f, 0.30f);
        s.barrelPos_ = Vector3(0.0f, 0.018f, 0.22f);
        s.barrelDiameter_ = 0.056f * bulk;
        s.barrelLength_ = 0.28f;
        s.shroudPos_ = Vector3(0.0f, 0.024f, 0.16f);
        s.shroudScale_ = Vector3(0.094f * bulk, 0.044f, 0.24f);
        s.muzzleDiameter_ = 0.086f * bulk;
        s.muzzleLength_ = 0.036f;
        s.muzzleZ_ = 0.35f;
        s.accentPos_ = Vector3(0.0f, 0.050f, 0.14f);
        s.accentScale_ = Vector3(0.030f * bulk, 0.014f, 0.25f);
        s.bodyColor_ = Color(0.22f, 0.28f, 0.38f);
        s.barrelColor_ = Color(0.34f, 0.40f, 0.50f);
        s.accentColor_ = heavy ? Color(0.28f, 0.86f, 1.00f) : Color(0.18f, 0.68f, 1.00f);
        s.flashColor_ = Color(0.42f, 0.92f, 1.00f, 0.95f);
        s.recoilKickZ_ = heavy ? 0.082f : 0.070f;
        s.recoilKickPitch_ = heavy ? 5.8f : 5.0f;
    }

    return s;
}

void WeaponViewModel::HandleWeaponFired(StringHash eventType, VariantMap& eventData)
{
    using namespace WeaponFired;

    Node* shooter = static_cast<Node*>(eventData[P_NODE].GetPtr());
    if (!playerNode_ || shooter != playerNode_.Get())
        return;

    const ea::string& firedWeapon = eventData[P_WEAPON].GetString();
    if (!firedWeapon.empty() && firedWeapon != activeWeapon_)
        SetActiveWeapon(firedWeapon);

    recoilZ_ = Max(recoilZ_ - style_.recoilKickZ_, -MaxRecoilZ);
    recoilPitch_ = Max(recoilPitch_ - style_.recoilKickPitch_, -MaxRecoilPitch);

    if (style_.rotaryBarrel_ && barrelNode_)
    {
        barrelRoll_ = fmodf(barrelRoll_ + 36.0f, 360.0f);
        barrelNode_->SetRotation(Quaternion(90.0f, 0.0f, 0.0f) * Quaternion(0.0f, barrelRoll_, 0.0f));
    }

    flashTimer_ = MuzzleFlashDuration;
    if (flashNode_)
    {
        flashNode_->SetRotation(Quaternion(0.0f, 0.0f, Random(360.0f)));
        flashNode_->SetScale(Vector3::ONE * 1.15f);
        flashNode_->SetEnabledRecursive(visible_);
    }
}

void WeaponViewModel::Update(float timeStep)
{
    if (!built_ || timeStep <= 0.0f)
        return;

    // Keep synced automatically if the player's WeaponHolder switches slots.
    if (playerNode_)
    {
        if (auto* holder = playerNode_->GetComponent<WeaponHolder>())
        {
            if (Weapon* active = holder->GetWeapon(holder->GetActiveSlot()))
            {
                const ea::string& name = active->GetName();
                if (name != lastHolderWeapon_)
                {
                    lastHolderWeapon_ = name;
                    SetActiveWeapon(name);
                }
            }
        }
    }

    // Spring recoil smoothly back to zero.
    const float decay = expf(-RecoilSpringRate * timeStep);
    recoilZ_ *= decay;
    recoilPitch_ *= decay;
    if (Abs(recoilZ_) < 1e-4f)
        recoilZ_ = 0.0f;
    if (Abs(recoilPitch_) < 1e-3f)
        recoilPitch_ = 0.0f;

    // Muzzle flash timer (0.06 s).
    if (flashTimer_ > 0.0f)
    {
        flashTimer_ = Max(0.0f, flashTimer_ - timeStep);
        if (flashNode_)
        {
            const bool show = visible_ && flashTimer_ > 0.0f;
            flashNode_->SetEnabledRecursive(show);
            if (show)
            {
                const float t = flashTimer_ / MuzzleFlashDuration;
                flashNode_->SetScale(Vector3::ONE * (0.65f + 0.55f * t));
            }
        }
    }

    // Subtle velocity / walking bob sway.
    Vector3 targetBob = Vector3::ZERO;
    float targetRoll = 0.0f;
    if (playerNode_)
    {
        if (auto* player = playerNode_->GetComponent<PlayerController>())
        {
            const float speed = player->GetMeasuredHorizontalSpeed();
            if (player->IsOnGround() && !player->IsSkiing() && speed > 0.5f)
            {
                const float freq = Clamp(speed * 1.15f, 4.5f, 11.0f);
                bobPhase_ += timeStep * freq;
                const float amp = Clamp(speed / 7.5f, 0.2f, 1.0f);
                targetBob.x_ = cosf(bobPhase_) * 0.008f * amp;
                targetBob.y_ = sinf(bobPhase_ * 2.0f) * 0.006f * amp;
            }
            else if (speed > 2.0f)
            {
                const float speedFrac = Clamp((speed - 2.0f) / 36.0f, 0.0f, 1.0f);
                targetBob.z_ = -0.016f * speedFrac;
                targetBob.y_ = -0.005f * speedFrac;
                targetRoll = -2.2f * speedFrac;
            }
        }
    }

    const float bobLerp = 1.0f - expf(-10.0f * timeStep);
    bobOffset_ = bobOffset_.Lerp(targetBob, bobLerp);
    bobRoll_ = Lerp(bobRoll_, targetRoll, bobLerp);

    if (rootNode_)
    {
        rootNode_->SetPosition(RestPosition + bobOffset_ + Vector3(0.0f, 0.0f, recoilZ_));
        rootNode_->SetRotation(Quaternion(recoilPitch_, 0.0f, bobRoll_));
    }
}

}
