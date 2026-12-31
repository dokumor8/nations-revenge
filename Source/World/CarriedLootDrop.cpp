#include "World/CarriedLootDrop.h"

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
#include "World/Outpost.h"

namespace Nr
{

namespace
{

constexpr float DropHover = 0.75f;
constexpr float CrateScale = 0.90f;
constexpr float SpinSpeedDegrees = 65.0f;
constexpr float SkimPickupRadius = 4.5f;
constexpr float TeleportGuardDistance = 25.0f;
constexpr float GroundProbeUp = 3.0f;
constexpr float GroundProbeDown = 60.0f;
constexpr float SkyBeaconHeight = 65.0f;
constexpr float SkyBeaconRadius = 1.2f;

Vector3 PlayerBodyCentre(const Node* playerNode)
{
    return playerNode->GetWorldPosition() + Vector3(0.0f, Tuning::PlayerHeight * 0.5f, 0.0f);
}

void CollectUniqueSourceIndices(const ea::vector<CreditBucket>& buckets,
    const ea::vector<CarriedBlueprint>& blueprints, ea::vector<int>& outIndices)
{
    outIndices.clear();
    const auto addUnique = [&outIndices](int idx)
    {
        if (idx < 0)
            return;
        for (int existing : outIndices)
        {
            if (existing == idx)
                return;
        }
        outIndices.push_back(idx);
    };

    for (const CreditBucket& bucket : buckets)
        addUnique(bucket.sourceOutpostIndex_);
    for (const CarriedBlueprint& bp : blueprints)
        addUnique(bp.sourceOutpostIndex_);
}

} // namespace

CarriedLootDrop::CarriedLootDrop(Context* context)
    : LogicComponent(context)
{
    SetUpdateEventMask(USE_UPDATE);
    SubscribeToEvent(E_ENDFRAME, URHO3D_HANDLER(CarriedLootDrop, HandleEndFrame));
}

void CarriedLootDrop::RegisterObject(Context* context)
{
    context->AddFactoryReflection<CarriedLootDrop>("Component/Nr/CarriedLootDrop");
}

void CarriedLootDrop::SetLoot(const ea::vector<CreditBucket>& creditBuckets,
    const ea::vector<CarriedBlueprint>& blueprints, Progression* progression)
{
    creditBuckets_ = creditBuckets;
    blueprints_ = blueprints;
    progression_ = progression;
}

int CarriedLootDrop::GetTotalCredits() const
{
    int sum = 0;
    for (const CreditBucket& bucket : creditBuckets_)
        sum += Max(0, bucket.amount_);
    return sum;
}

void CarriedLootDrop::Start()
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

void CarriedLootDrop::EmitEvent(const char* action, const ea::string& outpostNames)
{
    using namespace CarriedLootEvent;
    VariantMap& eventData = GetEventDataMap();
    eventData[P_ACTION] = ea::string(action);
    eventData[P_CREDITS] = GetTotalCredits();
    eventData[P_BLUEPRINTS] = GetBlueprintCount();
    eventData[P_OUTPOST_NAMES] = outpostNames;
    SendEvent(E_CARRIED_LOOT_EVENT, eventData);
}

void CarriedLootDrop::Update(float timeStep)
{
    if (done_ || !node_)
        return;

    age_ += timeStep;

    // 5-minute expiry: restore any source Outposts to enemy control.
    if (age_ >= Tuning::CarriedLootLifetime)
    {
        ea::vector<int> sourceIndices;
        CollectUniqueSourceIndices(creditBuckets_, blueprints_, sourceIndices);

        ea::string restoredNames;
        if (!sourceIndices.empty())
        {
            if (Scene* scene = node_->GetScene())
            {
                ea::vector<Node*> outposts;
                scene->GetChildrenWithComponent(outposts, Outpost::GetTypeStatic(), true);
                for (Node* opNode : outposts)
                {
                    auto* outpost = opNode ? opNode->GetComponent<Outpost>() : nullptr;
                    if (!outpost)
                        continue;
                    const int opIdx = outpost->GetOutpostIndex();
                    bool match = false;
                    for (int idx : sourceIndices)
                    {
                        if (idx == opIdx)
                        {
                            match = true;
                            break;
                        }
                    }
                    if (!match)
                        continue;

                    outpost->RestoreFromExpiry();
                    if (!restoredNames.empty())
                        restoredNames += ", ";
                    restoredNames += outpost->GetDesc().name_;
                }
            }
        }

        URHO3D_LOGINFO("CarriedLootDrop expired ({} Cr, {} BP, restored: '{}')",
            GetTotalCredits(), GetBlueprintCount(), restoredNames.c_str());

        done_ = true;
        node_->SetEnabled(false);
        EmitEvent("expired", restoredNames);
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
    // Teleport guard: a large single-frame jump (respawn / recall / QA warp) tests only curPlayerCentre.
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
        progression_->RestoreCarriedLoot(creditBuckets_, blueprints_);

    if (auto* sounds = GetSubsystem<SoundManager>())
        sounds->Play2D("blueprint_unlock", 0.75f);

    URHO3D_LOGINFO("CarriedLootDrop recovered (+{} Cr, +{} BP)",
        GetTotalCredits(), GetBlueprintCount());

    done_ = true;
    node_->SetEnabled(false);
    EmitEvent("picked_up", ea::string());
}

void CarriedLootDrop::HandleEndFrame(StringHash eventType, VariantMap& eventData)
{
    if (done_ && node_)
        node_->Remove();
}

Node* SpawnCarriedLootDrop(Scene* scene, const Vector3& position,
    const ea::vector<CreditBucket>& creditBuckets,
    const ea::vector<CarriedBlueprint>& blueprints, Progression* progression)
{
    if (!scene)
        return nullptr;

    int totalCredits = 0;
    for (const CreditBucket& b : creditBuckets)
        totalCredits += Max(0, b.amount_);
    if (totalCredits <= 0 && blueprints.empty())
        return nullptr;

    Context* ctx = scene->GetContext();
    if (!ctx->IsReflected<CarriedLootDrop>())
        CarriedLootDrop::RegisterObject(ctx);

    Vector3 place = position;
    if (auto* physics = scene->GetComponent<PhysicsWorld>())
    {
        PhysicsRaycastResult result;
        physics->RaycastSingle(result, Ray(position + Vector3(0.0f, GroundProbeUp, 0.0f), Vector3::DOWN),
            GroundProbeDown, Layer::World);
        if (result.body_)
            place.y_ = result.position_.y_;
    }
    place.y_ += DropHover;

    Node* node = scene->CreateChild("CarriedLootDrop");
    node->SetWorldPosition(place);

    auto* cache = ctx->GetSubsystem<ResourceCache>();
    SharedPtr<Material> crateMat = MaterialLibrary::CreateSolid(ctx,
        Color(1.00f, 0.74f, 0.18f), 0.30f, 0.45f, Color(0.65f, 0.16f, 0.55f));

    Node* visual = node->CreateChild("Visual");
    auto* model = visual->CreateComponent<StaticModel>();
    model->SetCastShadows(false);
    Model* crateMesh = cache ? cache->GetResource<Model>("Models/crate.mdl") : nullptr;
    if (crateMesh)
    {
        visual->SetPosition(Vector3(0.0f, -0.35f, 0.0f));
        visual->SetScale(Vector3::ONE * CrateScale);
        model->SetModel(crateMesh);
        if (crateMat)
        {
            for (unsigned i = 0; i < model->GetNumGeometries(); ++i)
                model->SetMaterial(i, crateMat);
        }
    }
    else
    {
        visual->SetScale(Vector3::ONE * CrateScale);
        visual->SetRotation(Quaternion(45.0f, 45.0f, 0.0f));
        model->SetModel(cache ? cache->GetResource<Model>("Models/Box.mdl") : nullptr);
        if (crateMat)
            model->SetMaterial(crateMat);
    }

    // Tall translucent sky beacon (65 m high, 1.2 m radius) so dropped loot reads across hills.
    Node* beacon = node->CreateChild("SkyBeacon");
    beacon->SetPosition(Vector3(0.0f, SkyBeaconHeight * 0.5f - DropHover, 0.0f));
    beacon->SetScale(Vector3(SkyBeaconRadius * 2.0f, SkyBeaconHeight, SkyBeaconRadius * 2.0f));
    auto* beaconModel = beacon->CreateComponent<StaticModel>();
    beaconModel->SetModel(cache ? cache->GetResource<Model>("Models/Cylinder.mdl") : nullptr);
    beaconModel->SetCastShadows(false);
    if (SharedPtr<Material> beaconMat = MaterialLibrary::CreateUnlitAlpha(ctx, Color(1.00f, 0.45f, 0.85f, 0.34f)))
        beaconModel->SetMaterial(beaconMat);

    auto* drop = node->CreateComponent<CarriedLootDrop>();
    drop->SetLoot(creditBuckets, blueprints, progression);
    return node;
}

void CollectExcludedBlueprintMask(Scene* scene, ea::array<bool, Progression::Count>& outMask)
{
    outMask.fill(false);
    if (!scene)
        return;

    ea::vector<Node*> drops;
    scene->GetChildrenWithComponent(drops, CarriedLootDrop::GetTypeStatic(), true);
    for (Node* node : drops)
    {
        auto* drop = node ? node->GetComponent<CarriedLootDrop>() : nullptr;
        if (!drop || drop->IsDone() || !node->IsEnabled())
            continue;
        for (const CarriedBlueprint& bp : drop->GetBlueprints())
        {
            const size_t idx = static_cast<size_t>(bp.id_);
            if (idx < outMask.size())
                outMask[idx] = true;
        }
    }
}

}
