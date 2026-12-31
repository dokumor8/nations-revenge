#include "World/CreditPickup.h"

#include <Urho3D/Core/Context.h>
#include <Urho3D/Core/CoreEvents.h>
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
#include "Core/CollisionLayers.h"
#include "Core/MaterialLibrary.h"
#include "Core/Tuning.h"
#include "Movement/PlayerController.h"
#include "World/Progression.h"

namespace Nr
{

namespace
{

constexpr float PickupHover = 0.70f;
constexpr float PickupSize = 0.65f;
constexpr float SpinSpeedDegrees = 95.0f;
constexpr float SkimPickupRadius = 4.5f;
constexpr float TeleportGuardDistance = 25.0f;
constexpr float GroundProbeUp = 3.0f;
constexpr float GroundProbeDown = 60.0f;

Vector3 PlayerBodyCentre(const Node* playerNode)
{
    return playerNode->GetWorldPosition() + Vector3(0.0f, Tuning::PlayerHeight * 0.5f, 0.0f);
}

} // namespace

CreditPickup::CreditPickup(Context* context)
    : LogicComponent(context)
{
    SetUpdateEventMask(USE_UPDATE);
    SubscribeToEvent(E_ENDFRAME, URHO3D_HANDLER(CreditPickup, HandleEndFrame));
}

void CreditPickup::RegisterObject(Context* context)
{
    context->AddFactoryReflection<CreditPickup>("Component/Nr/CreditPickup");
}

void CreditPickup::SetPickup(int credits, Progression* progression, int sourceOutpostIndex)
{
    credits_ = Max(0, credits);
    progression_ = progression;
    sourceOutpostIndex_ = sourceOutpostIndex;
}

void CreditPickup::Start()
{
    Scene* scene = node_ ? node_->GetScene() : nullptr;
    if (!scene)
        return;

    ea::vector<Node*> players;
    scene->GetChildrenWithComponent(players, PlayerController::GetTypeStatic(), true);
    if (!players.empty())
    {
        player_ = players.front();
        prevPlayerPos_ = PlayerBodyCentre(player_);
        hasPrevPlayerPos_ = true;
    }
}

void CreditPickup::Update(float timeStep)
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

    node_->SetWorldRotation(Quaternion(age_ * SpinSpeedDegrees, Vector3::UP));

    if (!player_)
    {
        if (Scene* scene = node_->GetScene())
        {
            ea::vector<Node*> players;
            scene->GetChildrenWithComponent(players, PlayerController::GetTypeStatic(), true);
            if (!players.empty())
            {
                player_ = players.front();
                prevPlayerPos_ = PlayerBodyCentre(player_);
                hasPrevPlayerPos_ = true;
            }
        }
        if (!player_)
            return;
    }

    const Vector3 curPlayerCentre = PlayerBodyCentre(player_);
    if (!hasPrevPlayerPos_)
    {
        prevPlayerPos_ = curPlayerCentre;
        hasPrevPlayerPos_ = true;
    }

    const Vector3 pickupPos = node_->GetWorldPosition();
    Vector3 closest = curPlayerCentre;
    const Vector3 step = curPlayerCentre - prevPlayerPos_;
    const float stepLenSq = step.LengthSquared();
    // Teleport guard: a large single-frame jump (respawn / QA warp) tests only curPlayerCentre.
    if (stepLenSq > 1e-6f && stepLenSq <= TeleportGuardDistance * TeleportGuardDistance)
    {
        const float t = Clamp((pickupPos - prevPlayerPos_).DotProduct(step) / stepLenSq, 0.0f, 1.0f);
        closest = prevPlayerPos_ + step * t;
    }
    prevPlayerPos_ = curPlayerCentre;

    const Vector3 delta = closest - pickupPos;
    const float horizSq = delta.x_ * delta.x_ + delta.z_ * delta.z_;
    if (horizSq > SkimPickupRadius * SkimPickupRadius || Abs(delta.y_) > SkimPickupRadius)
        return;

    auto* health = player_->GetComponent<Health>();
    if (health && !health->IsAlive())
        return;

    if (progression_)
        progression_->AddCarriedCredits(credits_, sourceOutpostIndex_);

    if (auto* sounds = GetSubsystem<SoundManager>())
        sounds->Play2D("blueprint_unlock", 0.50f, 1.35f);

    URHO3D_LOGINFO("Collected +{} Cr (carried, outpost {})", credits_, sourceOutpostIndex_);

    using namespace CreditPickedUp;
    VariantMap& eventData = GetEventDataMap();
    eventData[P_AMOUNT] = credits_;
    SendEvent(E_CREDIT_PICKED_UP, eventData);

    done_ = true;
    node_->SetEnabled(false);
}

void CreditPickup::HandleEndFrame(StringHash eventType, VariantMap& eventData)
{
    if (done_ && node_)
        node_->Remove();
}

Node* SpawnCreditPickup(Scene* scene, const Vector3& position, int credits, Progression* progression,
    int sourceOutpostIndex)
{
    if (!scene || credits <= 0)
        return nullptr;

    Context* ctx = scene->GetContext();
    if (!ctx->IsReflected<CreditPickup>())
        CreditPickup::RegisterObject(ctx);

    Vector3 place = position;
    if (auto* physics = scene->GetComponent<PhysicsWorld>())
    {
        PhysicsRaycastResult result;
        physics->RaycastSingle(result, Ray(position + Vector3(0.0f, GroundProbeUp, 0.0f), Vector3::DOWN),
            GroundProbeDown, Layer::World);
        if (result.body_)
            place.y_ = result.position_.y_;
    }
    place.y_ += PickupHover;

    Node* node = scene->CreateChild("CreditPickup");
    node->SetWorldPosition(place);

    Node* visual = node->CreateChild("Visual");
    auto* model = visual->CreateComponent<StaticModel>();
    model->SetCastShadows(false);

    auto* cache = ctx->GetSubsystem<ResourceCache>();
    SharedPtr<Material> goldMat = MaterialLibrary::CreateSolid(ctx,
        Color(1.0f, 0.82f, 0.16f), 0.35f, 0.4f, Color(0.55f, 0.40f, 0.04f));

    Model* crateMesh = cache ? cache->GetResource<Model>("Models/crate.mdl") : nullptr;
    if (crateMesh)
    {
        visual->SetPosition(Vector3(0.0f, -0.30f, 0.0f));
        visual->SetScale(Vector3::ONE * PickupSize);
        model->SetModel(crateMesh);
        if (goldMat)
        {
            for (unsigned i = 0; i < model->GetNumGeometries(); ++i)
                model->SetMaterial(i, goldMat);
        }
    }
    else
    {
        visual->SetScale(Vector3::ONE * PickupSize);
        visual->SetRotation(Quaternion(45.0f, 45.0f, 0.0f));
        model->SetModel(cache ? cache->GetResource<Model>("Models/Box.mdl") : nullptr);
        if (goldMat)
            model->SetMaterial(goldMat);
    }

    auto* pickup = node->CreateComponent<CreditPickup>();
    pickup->SetPickup(credits, progression, sourceOutpostIndex);
    return node;
}

}
