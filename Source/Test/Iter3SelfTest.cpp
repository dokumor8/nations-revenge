#include "Test/Iter3SelfTest.h"

#include <cmath>
#include <cstdio>
#include <type_traits>
#include <utility>

#include <EASTL/vector.h>

#include <Urho3D/Core/Context.h>
#include <Urho3D/Core/Object.h>
#include <Urho3D/Graphics/Octree.h>
#include <Urho3D/Math/BoundingBox.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Math/Vector2.h>
#include <Urho3D/Math/Vector3.h>
#include <Urho3D/Physics/CollisionShape.h>
#include <Urho3D/Physics/KinematicCharacterController.h>
#include <Urho3D/Physics/PhysicsWorld.h>
#include <Urho3D/Physics/RigidBody.h>
#include <Urho3D/Resource/JSONFile.h>
#include <Urho3D/Resource/JSONValue.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>
#include <Urho3D/UI/BorderImage.h>

#include "Audio/SoundManager.h"
#include "Combat/BeamEffect.h"
#include "Combat/CombatTuning.h"
#include "Combat/Health.h"
#include "Combat/Knockback.h"
#include "Combat/RepairPack.h"
#include "Combat/Weapon.h"
#include "Core/CollisionLayers.h"
#include "Core/MaterialLibrary.h"
#include "Core/Tuning.h"
#include "Input/InputSource.h"
#include "Movement/PlayerController.h"
#include "Ui/Minimap.h"
#include "Ui/PlayerHud.h"
#include "Ui/WeaponViewModel.h"
#include "World/AutoTurret.h"
#include "World/CarriedLootDrop.h"
#include "World/CreditPickup.h"
#include "World/Enemy.h"
#include "World/HealPack.h"
#include "World/HealingBeacon.h"
#include "World/LevelDesc.h"
#include "World/Outpost.h"
#include "World/Progression.h"
#include "World/Structure.h"
#include "World/Turret.h"
#include "World/WeaponDrop.h"

namespace Nr
{

namespace
{

template <typename T, typename = void>
struct HasRecallMember : std::false_type {};
template <typename T>
struct HasRecallMember<T, std::void_t<decltype(std::declval<T>().recall_)>> : std::true_type {};

template <typename T, typename = void>
struct HasZoomMember : std::false_type {};
template <typename T>
struct HasZoomMember<T, std::void_t<decltype(std::declval<T>().zoom_)>> : std::true_type {};

template <typename T, typename = void>
struct HasRecallActiveMember : std::false_type {};
template <typename T>
struct HasRecallActiveMember<T, std::void_t<decltype(std::declval<T>().recallActive_)>> : std::true_type {};

static_assert(HasRecallMember<InputState>::value, "InputState must contain recall_");
static_assert(HasZoomMember<InputState>::value, "InputState must contain zoom_");
static_assert(HasRecallActiveMember<HudProgressionState>::value,
    "HudProgressionState must contain recallActive_");

template <class T>
void EnsureRegistered(Context* context)
{
    if (!context->IsReflected<T>())
        T::RegisterObject(context);
}

void EnsureGameEnvironment(Context* context)
{
    EnsureRegistered<PlayerController>(context);
    EnsureRegistered<Health>(context);
    EnsureRegistered<KnockbackReceiver>(context);
    EnsureRegistered<RepairPack>(context);
    EnsureRegistered<Structure>(context);
    EnsureRegistered<Enemy>(context);
    EnsureRegistered<HealPack>(context);
    EnsureRegistered<WeaponDrop>(context);
    EnsureRegistered<WeaponHolder>(context);
    EnsureRegistered<Turret>(context);
    EnsureRegistered<BeamEffect>(context);
    EnsureRegistered<WeaponViewModel>(context);
    EnsureRegistered<AutoTurret>(context);
    EnsureRegistered<HealingBeacon>(context);
    EnsureRegistered<CreditPickup>(context);
    EnsureRegistered<CarriedLootDrop>(context);
    EnsureRegistered<Outpost>(context);

    if (!context->GetSubsystem<MaterialLibrary>())
        context->RegisterSubsystem(MakeShared<MaterialLibrary>(context));
    if (!context->GetSubsystem<SoundManager>())
        context->RegisterSubsystem(MakeShared<SoundManager>(context));
}

SharedPtr<Scene> CreateFlatTestScene(Context* context, float floorSize = 400.0f)
{
    SharedPtr<Scene> scene = MakeShared<Scene>(context);
    scene->CreateComponent<Octree>();
    auto* physics = scene->CreateComponent<PhysicsWorld>();
    physics->SetInterpolation(false);
    physics->SetGravity(Vector3(0.0f, -Tuning::Gravity, 0.0f));

    Node* floorNode = scene->CreateChild("Floor");
    floorNode->SetPosition(Vector3(0.0f, -2.0f, 0.0f));
    auto* body = floorNode->CreateComponent<RigidBody>();
    body->SetMass(0.0f);
    body->SetCollisionLayerAndMask(Layer::World,
        Layer::World | Layer::Player | Layer::Enemy | Layer::Projectile | Layer::Trigger);
    auto* shape = floorNode->CreateComponent<CollisionShape>();
    shape->SetBox(Vector3(floorSize, 4.0f, floorSize));
    return scene;
}

Node* CreateTestPlayer(Scene* scene, const Vector3& pos)
{
    Node* node = scene->CreateChild("Player");
    node->SetWorldPosition(pos);
    node->CreateComponent<KinematicCharacterController>();
    auto* pc = node->CreateComponent<PlayerController>();
    pc->WarpTo(pos, 0.0f);

    auto* body = node->CreateComponent<RigidBody>();
    body->SetKinematic(true);
    body->SetCollisionLayerAndMask(Layer::Player, Layer::World | Layer::Enemy | Layer::Projectile);
    auto* shape = node->CreateComponent<CollisionShape>();
    shape->SetCapsule(Tuning::PlayerDiameter, Tuning::PlayerHeight,
        Vector3(0.0f, Tuning::PlayerHeight * 0.5f, 0.0f));

    auto* health = node->CreateComponent<Health>();
    health->SetMax(200.0f, true);

    auto* holder = node->CreateComponent<WeaponHolder>();
    holder->SetHitMask(Layer::World | Layer::Enemy);
    return node;
}

void StepScene(Scene* scene, float seconds, float dt = 1.0f / 60.0f)
{
    const int steps = Max(1, RoundToInt(seconds / dt));
    for (int i = 0; i < steps; ++i)
        scene->Update(dt);
}

class WeaponFireTracker : public Object
{
    URHO3D_OBJECT(WeaponFireTracker, Object);

public:
    explicit WeaponFireTracker(Context* context, Node* watchedOwner)
        : Object(context)
        , watchedOwner_(watchedOwner)
    {
        SubscribeToEvent(E_WEAPON_FIRED, URHO3D_HANDLER(WeaponFireTracker, HandleWeaponFired));
    }

    int GetTotalShots() const { return totalShots_; }
    float GetLastShotTime() const { return lastShotTime_; }
    void SetCurrentTime(float t) { currentTime_ = t; }

private:
    void HandleWeaponFired(StringHash eventType, VariantMap& eventData)
    {
        using namespace WeaponFired;
        Node* owner = static_cast<Node*>(eventData[P_NODE].GetPtr());
        if (owner == watchedOwner_.Get())
        {
            ++totalShots_;
            lastShotTime_ = currentTime_;
        }
    }

    WeakPtr<Node> watchedOwner_;
    int totalShots_{0};
    float currentTime_{0.0f};
    float lastShotTime_{-1000.0f};
};

bool Check(bool cond, const char* name, const char* detail, int& failures)
{
    if (cond)
    {
        std::printf("[self-test] PASS %s: %s\n", name, detail);
        return true;
    }
    std::printf("[self-test] FAIL %s: %s\n", name, detail);
    ++failures;
    return false;
}

void TestReq1RecallCarriedLootAndRestore(Context* context, int& failures)
{
    auto localInput = MakeShared<LocalInputSource>(context);
    const InputState sampled = localInput->Sample(1.0f / 60.0f);
    const bool tuningOk = Abs(Tuning::RecallChannelSeconds - 2.8f) < 1e-4f
        && Abs(Tuning::RecallCooldownSeconds - 20.0f) < 1e-4f
        && Abs(Tuning::CarriedLootLifetime - 300.0f) < 1e-4f
        && !sampled.recall_ && !sampled.zoom_ && !sampled.fire_;
    Check(tuningOk, "Req1a_RecallInputAndTuning",
        "InputState has recall_/zoom_, HudProgressionState has recallActive_, and Recall constants match spec",
        failures);

    // 1. Carried vs Banked split in Progression.
    auto progression = MakeShared<Progression>(context);
    progression->Reset(); // 200 banked Cr, 0 carried
    progression->AddCarriedCredits(150, 0);
    const bool carriedBpAdded = progression->CarryBlueprint(BlueprintId::TurretFlak, 0);

    const bool splitBeforeBank = carriedBpAdded
        && progression->GetBankedCredits() == Progression::StartingCredits
        && progression->GetCredits() == Progression::StartingCredits
        && progression->GetCarriedCredits() == 150
        && progression->GetTotalCredits() == Progression::StartingCredits + 150
        && progression->GetCarriedBlueprintCount() == 1
        && progression->IsCarried(BlueprintId::TurretFlak)
        && progression->HasBlueprint(BlueprintId::TurretFlak)
        && !progression->IsUnlocked(BlueprintId::TurretFlak)
        && !progression->SpendCredits(250);
    Check(splitBeforeBank, "Req1b_CarriedCannotBeSpentOrActivated",
        "Carried credits and blueprints are unspendable/inactive until banked at Home Base",
        failures);

    int bankedCredits = 0;
    ea::vector<BlueprintId> bankedBps;
    progression->BankCarried(&bankedCredits, &bankedBps);
    const bool afterBankOk = bankedCredits == 150
        && bankedBps.size() == 1 && bankedBps[0] == BlueprintId::TurretFlak
        && progression->GetBankedCredits() == Progression::StartingCredits + 150
        && progression->GetCarriedCredits() == 0
        && progression->GetCarriedBlueprintCount() == 0
        && progression->IsUnlocked(BlueprintId::TurretFlak)
        && progression->SpendCredits(250)
        && progression->GetBankedCredits() == Progression::StartingCredits + 150 - 250;
    Check(afterBankOk, "Req1c_BankCarriedActivatesAndFunds",
        "BankCarried moves carried credits to banked and activates carried blueprints",
        failures);

    // 2. TakeCarriedLoot + SpawnCarriedLootDrop + swept-segment skim recovery.
    SharedPtr<Scene> scene = CreateFlatTestScene(context);
    auto* materials = context->GetSubsystem<MaterialLibrary>();
    progression->Reset();
    progression->AddCarriedCredits(120, 0);
    progression->CarryBlueprint(BlueprintId::WeaponHeavySpinfusor, 0);

    Node* player = CreateTestPlayer(scene, Vector3(0.0f, 0.0f, -30.0f));
    auto* pc = player->GetComponent<PlayerController>();

    ea::vector<CreditBucket> droppedBuckets;
    ea::vector<CarriedBlueprint> droppedBps;
    progression->TakeCarriedLoot(droppedBuckets, droppedBps);
    const bool takenEmpty = !progression->HasCarriedLoot()
        && progression->GetCarriedCredits() == 0
        && progression->GetCarriedBlueprintCount() == 0;

    Node* dropNode = SpawnCarriedLootDrop(scene, Vector3(0.0f, 0.0f, 0.0f),
        droppedBuckets, droppedBps, progression.Get());
    auto* dropComp = dropNode ? dropNode->GetComponent<CarriedLootDrop>() : nullptr;
    StepScene(scene, 1.0f / 60.0f);

    // Swept skim across drop (<= 25 m single step, passing through origin).
    pc->WarpTo(Vector3(0.0f, 0.0f, -8.0f), 0.0f);
    StepScene(scene, 1.0f / 60.0f);
    pc->WarpTo(Vector3(0.0f, 0.0f, 8.0f), 0.0f);
    StepScene(scene, 1.0f / 60.0f);

    const bool skimRecovered = takenEmpty
        && dropComp && dropComp->IsDone()
        && progression->GetCarriedCredits() == 120
        && progression->GetCarriedBlueprintCount() == 1
        && progression->IsCarried(BlueprintId::WeaponHeavySpinfusor)
        && !progression->IsUnlocked(BlueprintId::WeaponHeavySpinfusor);
    Check(skimRecovered, "Req1d_CarriedLootDropSkimRecovery",
        "TakeCarriedLoot + SpawnCarriedLootDrop recovers carried loot via swept-segment skim",
        failures);

    // 3. 300.0s expiry triggers Outpost::RestoreFromExpiry() and spawns defenders BELOW VaultRoof.
    SharedPtr<Scene> restoreScene = CreateFlatTestScene(context);
    auto restoreProg = MakeShared<Progression>(context);
    restoreProg->Reset();
    Node* restorePlayer = CreateTestPlayer(restoreScene, Vector3(0.0f, 0.0f, -120.0f));
    restorePlayer->GetComponent<Health>()->SetInvulnerable(true);

    OutpostDesc opDesc;
    opDesc.name_ = "RestoreTestOutpost";
    opDesc.tier_ = 2;
    opDesc.category_ = RewardCategory::WeaponsVault;
    opDesc.center_ = Vector3(0.0f, 0.0f, 60.0f);
    opDesc.outerPos_ = Vector3(0.0f, 0.0f, 20.0f);
    opDesc.outerHealth_ = 120.0f;
    opDesc.outerCredits_ = 90;
    opDesc.innerPos_ = Vector3(0.0f, 0.0f, 60.0f);
    opDesc.innerCredits_ = 300;
    opDesc.defenderCount_ = 3;
    opDesc.hasOuter_ = true;

    Node* opNode = CreateOutpost(restoreScene, opDesc, restoreProg.Get(), materials, 0);
    auto* outpost = opNode->GetComponent<Outpost>();
    StepScene(restoreScene, 0.05f);

    // Destroy outer relay.
    if (Node* outerChild = opNode->GetChild("OutpostOuter", false))
    {
        if (auto* hp = outerChild->GetComponent<Health>())
            hp->ApplyDamage(500.0f);
    }
    StepScene(restoreScene, 0.05f);

    // Clear defenders and capture inner point to 100%.
    auto* rpc = restorePlayer->GetComponent<PlayerController>();
    rpc->WarpTo(Vector3(0.0f, 0.0f, 64.0f), 0.0f);
    for (int i = 0; i < 27 * 60 && !outpost->IsInnerCleared(); ++i)
    {
        if (i % 20 == 0)
        {
            ea::vector<Node*> enemies;
            restoreScene->GetChildrenWithComponent(enemies, Enemy::GetTypeStatic(), true);
            for (Node* e : enemies)
            {
                if (auto* hp = e ? e->GetComponent<Health>() : nullptr)
                {
                    if (hp->IsAlive())
                        hp->ApplyDamage(10000.0f);
                }
            }
        }
        restoreScene->Update(1.0f / 60.0f);
    }
    // Clear any remaining live defenders and move player out of the capture zone.
    {
        ea::vector<Node*> enemies;
        restoreScene->GetChildrenWithComponent(enemies, Enemy::GetTypeStatic(), true);
        for (Node* e : enemies)
        {
            if (auto* hp = e ? e->GetComponent<Health>() : nullptr)
            {
                if (hp->IsAlive())
                    hp->ApplyDamage(10000.0f);
            }
        }
        StepScene(restoreScene, 0.05f);
    }
    rpc->WarpTo(Vector3(0.0f, 0.0f, -120.0f), 0.0f);

    const bool capturedBeforeExpiry = outpost->IsOuterCleared()
        && outpost->IsInnerCleared()
        && outpost->GetCaptureProgress() >= 99.9f
        && restoreProg->HasCarriedLoot();

    // Drop carried loot (tagged with outpostIndex 0) and let 300.0 s elapse.
    ea::vector<CreditBucket> expBuckets;
    ea::vector<CarriedBlueprint> expBps;
    restoreProg->TakeCarriedLoot(expBuckets, expBps);
    Node* expDropNode = SpawnCarriedLootDrop(restoreScene, Vector3(0.0f, 0.0f, -60.0f),
        expBuckets, expBps, restoreProg.Get());
    auto* expDrop = expDropNode ? expDropNode->GetComponent<CarriedLootDrop>() : nullptr;

    // Step 301 seconds in 1.0 s increments so age_ passes Tuning::CarriedLootLifetime (300.0 s).
    for (int s = 0; s < 301; ++s)
        restoreScene->Update(1.0f);

    ea::vector<Node*> restoredEnemies;
    restoreScene->GetChildrenWithComponent(restoredEnemies, Enemy::GetTypeStatic(), true);
    int liveInsideBunker = 0;
    bool anyOnRoof = false;
    const float bunkerFloorY = outpost->GetInnerPosition().y_;
    for (Node* eNode : restoredEnemies)
    {
        auto* enemy = eNode ? eNode->GetComponent<Enemy>() : nullptr;
        if (!enemy || !enemy->IsAlive())
            continue;
        const float ey = eNode->GetWorldPosition().y_;
        if (ey >= bunkerFloorY + 6.5f)
            anyOnRoof = true;
        else if (ey >= bunkerFloorY - 1.0f && ey <= bunkerFloorY + 2.5f)
            ++liveInsideBunker;
    }

    const bool restoredOk = capturedBeforeExpiry
        && expDrop && expDrop->IsDone()
        && !outpost->IsInnerCleared()
        && !outpost->IsOuterCleared()
        && Abs(outpost->GetCaptureProgress()) < 1e-3f
        && liveInsideBunker >= opDesc.defenderCount_
        && !anyOnRoof;
    Check(restoredOk, "Req1e_ExpiryRestoresOutpostBelowRoof",
        "300s CarriedLootDrop expiry restores Outpost (outer/inner/0% progress) with defenders inside bunker below VaultRoof",
        failures);
}

void TestReq2WeaponDropAutoRefill(Context* context, int& failures)
{
    SharedPtr<Scene> scene = CreateFlatTestScene(context);
    Node* player = CreateTestPlayer(scene, Vector3::ZERO);
    auto* holder = player->GetComponent<WeaponHolder>();
    holder->SetWeapon(0, CombatTuning::Spinfusor());
    holder->SetWeapon(1, CombatTuning::Chaingun(), 200);
    holder->SelectSlot(0);

    Node* cgDropNode = SpawnWeaponDrop(scene, Vector3(0.0f, 0.0f, 1.0f),
        CombatTuning::Chaingun(), 150, false);
    auto* cgDrop = cgDropNode ? cgDropNode->GetComponent<WeaponDrop>() : nullptr;
    StepScene(scene, 1.0f / 60.0f);

    ea::string msg;
    const ea::string cgPrompt = cgDrop ? cgDrop->GetPromptText(holder) : ea::string();
    const bool refilled = cgDrop && cgDrop->TryAutoRefill(player, msg);
    const bool refillFmtClean = !cgPrompt.empty() && cgPrompt.find('%') == ea::string::npos
        && !msg.empty() && msg.find('%') == ea::string::npos;
    Weapon* slot0 = holder->GetWeapon(0);
    Weapon* slot1 = holder->GetWeapon(1);
    const bool a1Ok = refilled && refillFmtClean
        && slot1 && slot1->GetName() == "Chaingun" && slot1->GetAmmo() == 300
        && cgDrop->GetAmmo() == 50
        && holder->GetActiveSlot() == 0
        && slot0 && slot0->GetName() == "Spinfusor";
    Check(a1Ok, "Req2a_AutoRefillPartial",
        "Same weapon auto-refills up to max without swapping slots", failures);

    const bool fullRefill = cgDrop && cgDrop->TryAutoRefill(player, msg);
    const bool fullInteract = cgDrop && cgDrop->TryInteract(player, msg);
    const bool a2Ok = !fullRefill && !fullInteract
        && cgDrop && cgDrop->GetAmmo() == 50
        && cgDropNode && cgDropNode->IsEnabled();
    Check(a2Ok, "Req2a_FullAmmoLeavesDrop",
        "Full ammo returns false and leaves matching drop unconsumed", failures);

    Node* glDropNode = SpawnWeaponDrop(scene, Vector3(0.0f, 0.0f, 1.0f),
        CombatTuning::GrenadeLauncher(), 6, false);
    auto* glDrop = glDropNode ? glDropNode->GetComponent<WeaponDrop>() : nullptr;
    const ea::string glPrompt = glDrop ? glDrop->GetPromptText(holder) : ea::string();
    const bool diffAuto = glDrop && glDrop->TryAutoRefill(player, msg);
    const bool beforeInteractSlot0 = holder->GetWeapon(0) && holder->GetWeapon(0)->GetName() == "Spinfusor";
    const bool diffInteract = glDrop && glDrop->TryInteract(player, msg);
    const bool swapFmtClean = !glPrompt.empty() && glPrompt.find('%') == ea::string::npos
        && !msg.empty() && msg.find('%') == ea::string::npos;

    ea::vector<Node*> drops;
    scene->GetChildrenWithComponent(drops, WeaponDrop::GetTypeStatic(), true);
    bool foundDroppedSpinfusor = false;
    for (Node* d : drops)
    {
        auto* wd = d ? d->GetComponent<WeaponDrop>() : nullptr;
        if (wd && d->IsEnabled() && wd->GetWeapon().name_ == "Spinfusor")
            foundDroppedSpinfusor = true;
    }

    const bool bOk = !diffAuto && beforeInteractSlot0 && diffInteract && swapFmtClean
        && holder->GetActiveSlot() == 0
        && holder->GetWeapon(0) && holder->GetWeapon(0)->GetName() == "Grenade Launcher"
        && holder->GetWeapon(0)->GetAmmo() == 6
        && foundDroppedSpinfusor;
    Check(bOk, "Req2b_DifferentWeaponRequiresE",
        "Different weapon skips auto-refill and swaps only on TryInteract", failures);
}

void TestReq3GeneratorAndCollision(Context* context, int& failures)
{
    LevelDesc level;
    const bool loaded = level.Load(context, "Levels/defense_base.json");
    const bool hpInRange = loaded && level.hasGenerator_
        && level.generator_.health_ >= 3200.0f && level.generator_.health_ <= 3500.0f;
    Check(hpInRange, "Req3_GeneratorHpRange",
        "defense_base.json generator health is in [3200, 3500]", failures);

    SharedPtr<Scene> scene = CreateFlatTestScene(context);
    auto* materials = context->GetSubsystem<MaterialLibrary>();
    Node* genNode = CreateGenerator(scene, "Generator", Vector3(0.0f, 2.75f, 20.0f),
        Vector3(5.5f, 5.5f, 5.5f), 3400.0f, materials ? materials->Get("structure") : nullptr);
    auto* genStruct = genNode->GetComponent<Structure>();
    auto* genHealth = genNode->GetComponent<Health>();

    StepScene(scene, 0.05f);
    genHealth->ApplyDamage(120.0f);
    StepScene(scene, 0.016f);
    const bool flashOn = genStruct->GetDamageFlash() > 0.0f;
    StepScene(scene, 3.0f);
    const bool flashOff = genStruct->GetDamageFlash() == 0.0f;
    Check(flashOn && flashOff, "Req3_GeneratorDamageFlash",
        "Structure damageFlash_ rises > 0 on damage and decays to 0 after 3.0s", failures);

    // Spawn Rookie and Swarmer overlapping Generator centre (0, 0, 20) and verify separation.
    EnemyDesc rookieDesc;
    rookieDesc.kind_ = EnemyKind::Rookie;
    rookieDesc.weapon_ = EnemyWeapon::Chaingun;
    rookieDesc.guardOnly_ = true;
    rookieDesc.sightRange_ = 0.0f;
    Node* rookie = CreateEnemy(scene, rookieDesc, { Vector3(0.0f, 0.0f, 20.0f) }, genNode, nullptr);
    rookie->SetWorldPosition(Vector3(0.0f, 0.0f, 20.0f));

    EnemyDesc swarmerDesc;
    swarmerDesc.kind_ = EnemyKind::Swarmer;
    swarmerDesc.weapon_ = EnemyWeapon::Shotgun;
    swarmerDesc.health_ = 20.0f;
    swarmerDesc.speed_ = 8.0f;
    swarmerDesc.sightRange_ = 0.0f;
    swarmerDesc.strafeSpeed_ = 0.0f;
    Node* swarmer = CreateEnemy(scene, swarmerDesc, { Vector3(0.0f, 0.0f, 20.0f) }, genNode, nullptr);
    swarmer->SetWorldPosition(Vector3(0.2f, 0.0f, 20.2f));

    StepScene(scene, 0.2f);
    const BoundingBox genBox = genNode->GetComponent<CollisionShape>()->GetWorldBoundingBox();
    const auto outsidePadded = [&genBox](const Vector3& p, float bodyRadius)
    {
        const float pad = bodyRadius + 0.45f - 0.01f;
        return p.x_ <= genBox.min_.x_ - pad || p.x_ >= genBox.max_.x_ + pad
            || p.z_ <= genBox.min_.z_ - pad || p.z_ >= genBox.max_.z_ + pad;
    };
    const bool separated = outsidePadded(rookie->GetWorldPosition(), Tuning::PlayerDiameter * 0.5f)
        && outsidePadded(swarmer->GetWorldPosition(), 0.175f);
    Check(separated, "Req3_GeneratorSeparation",
        "Rookie and Swarmer placed inside Generator are pushed outside padded AABB", failures);

    // Occlusion / CanSee across Generator: player on far side (0,0,30), shooter on near side (0,0,10).
    Node* player = CreateTestPlayer(scene, Vector3(0.0f, 0.0f, 30.0f));
    auto* playerHealth = player->GetComponent<Health>();

    EnemyDesc shooterDesc;
    shooterDesc.kind_ = EnemyKind::Rookie;
    shooterDesc.weapon_ = EnemyWeapon::Chaingun;
    shooterDesc.guardOnly_ = true;
    shooterDesc.sightRange_ = 70.0f;
    Node* shooter = CreateEnemy(scene, shooterDesc, { Vector3(0.0f, 0.0f, 10.0f) }, genNode, nullptr);
    WeaponFireTracker tracker(context, shooter);

    StepScene(scene, 1.5f);
    const bool occluded = tracker.GetTotalShots() == 0 && playerHealth->GetCurrent() == 200.0f;

    // Move player off to the side with clear LOS to confirm shooter DOES fire when unoccluded.
    player->GetComponent<PlayerController>()->WarpTo(Vector3(12.0f, 0.0f, 10.0f), 0.0f);
    StepScene(scene, 1.5f);
    const bool seesWhenClear = tracker.GetTotalShots() > 0;
    Check(occluded && seesWhenClear, "Req3_GeneratorBlocksSightAndFire",
        "Enemy cannot see or shoot across Generator, but engages when line of sight is clear", failures);
}

void TestReq4OutpostOuterSkimAndZoom(Context* context, int& failures)
{
    SharedPtr<Scene> scene = CreateFlatTestScene(context);
    auto* materials = context->GetSubsystem<MaterialLibrary>();
    auto progression = MakeShared<Progression>(context);
    progression->Reset(); // 200 Cr

    Node* player = CreateTestPlayer(scene, Vector3(0.0f, 0.0f, -50.0f));
    auto* pc = player->GetComponent<PlayerController>();

    OutpostDesc desc;
    desc.name_ = "TestOuter";
    desc.tier_ = 1;
    desc.category_ = RewardCategory::TurretBlueprint;
    desc.center_ = Vector3(0.0f, 0.0f, 80.0f);
    desc.outerPos_ = Vector3(0.0f, 0.0f, 0.0f);
    desc.outerHealth_ = 180.0f;
    desc.outerCredits_ = 90;
    desc.innerPos_ = Vector3(0.0f, 0.0f, 80.0f);
    desc.innerCredits_ = 300;
    desc.defenderCount_ = 1;
    desc.hasOuter_ = true;

    Node* opNode = CreateOutpost(scene, desc, progression.Get(), materials);
    auto* outpost = opNode->GetComponent<Outpost>();
    ea::string clearedMsg;
    outpost->onCleared = [&clearedMsg](const ea::string& message, bool)
    {
        clearedMsg = message;
    };
    StepScene(scene, 1.0f / 60.0f);

    // 1. Proximity does NOT auto-capture outer relay.
    pc->WarpTo(outpost->GetOuterPosition(), 0.0f);
    StepScene(scene, 2.0f);
    Check(!outpost->IsOuterCleared(), "Req4_NoProximityOuterCapture",
        "Standing on outer outpost for 2.0s without shooting leaves it intact", failures);

    // 2. Move away, destroy outerNode_ via Health damage -> CreditPickups spawned totaling 90 Cr,
    //    player credits still 200 before pickup.
    pc->WarpTo(Vector3(0.0f, 0.0f, -50.0f), 0.0f);
    StepScene(scene, 1.0f / 60.0f);
    Node* outerChild = opNode->GetChild("OutpostOuter", false);
    Health* outerHp = outerChild ? outerChild->GetComponent<Health>() : nullptr;
    if (outerHp)
        outerHp->ApplyDamage(500.0f);
    StepScene(scene, 1.0f / 60.0f);

    ea::vector<Node*> creditNodes;
    scene->GetChildrenWithComponent(creditNodes, CreditPickup::GetTypeStatic(), true);
    int droppedSum = 0;
    for (Node* cn : creditNodes)
    {
        if (auto* cp = cn ? cn->GetComponent<CreditPickup>() : nullptr)
            droppedSum += cp->GetCredits();
    }
    const bool brokenAndDropped = outpost->IsOuterCleared()
        && droppedSum == 90
        && progression->GetBankedCredits() == Progression::StartingCredits
        && progression->GetCarriedCredits() == 0;
    Check(brokenAndDropped, "Req4_DestroyDropsCreditPickups",
        "Destroying outer box spawns CreditPickups totaling 90 Cr without auto-awarding", failures);

    // 3. Teleport guard: > 25 m jump across origin must NOT falsely collect pickups at z = 0.
    pc->WarpTo(Vector3(0.0f, 0.0f, 50.0f), 0.0f);
    StepScene(scene, 1.0f / 60.0f);
    Check(progression->GetCarriedCredits() == 0
        && progression->GetBankedCredits() == Progression::StartingCredits,
        "Req4_TeleportGuard",
        "100m teleport jump across pickups does not falsely collect Credits", failures);

    // 4. High-speed skim (> 50 m/s simulated step, <= 25 m) DOES collect CreditPickups as carried.
    pc->WarpTo(Vector3(0.0f, 0.0f, -8.0f), 0.0f);
    StepScene(scene, 1.0f / 60.0f);
    // Single-frame step across (-8 -> +8 = 16 m in 1/60s = 960 m/s, <= 25 m guard).
    pc->WarpTo(Vector3(0.0f, 0.0f, 8.0f), 0.0f);
    StepScene(scene, 1.0f / 60.0f);
    const bool skimCarried = progression->GetCarriedCredits() == 90
        && progression->GetBankedCredits() == Progression::StartingCredits;
    progression->BankCarried();
    Check(skimCarried && progression->GetBankedCredits() == Progression::StartingCredits + 90,
        "Req4_HighSpeedSkimPickup",
        "High-speed swept skim (> 50 m/s) collects dropped CreditPickups into carried (+90 Cr) and BankCarried banks them",
        failures);
}

void TestReq5OutpostControlPoint(Context* context, int& failures)
{
    SharedPtr<Scene> scene = CreateFlatTestScene(context);
    auto* materials = context->GetSubsystem<MaterialLibrary>();
    auto progression = MakeShared<Progression>(context);
    progression->Reset(); // 200 Cr, 1 blueprint

    Node* player = CreateTestPlayer(scene, Vector3(0.0f, 0.0f, -80.0f));
    auto* pc = player->GetComponent<PlayerController>();
    player->GetComponent<Health>()->SetInvulnerable(true);

    OutpostDesc desc;
    desc.name_ = "TestCP";
    desc.tier_ = 2;
    desc.category_ = RewardCategory::TurretBlueprint;
    desc.center_ = Vector3::ZERO;
    desc.outerPos_ = Vector3(0.0f, 0.0f, -45.0f);
    desc.innerPos_ = Vector3::ZERO;
    desc.innerCredits_ = 350;
    desc.defenderCount_ = 3;
    desc.hasOuter_ = false;

    Node* opNode = CreateOutpost(scene, desc, progression.Get(), materials);
    auto* outpost = opNode->GetComponent<Outpost>();
    ea::string clearedMsg;
    outpost->onCleared = [&clearedMsg](const ea::string& message, bool)
    {
        clearedMsg = message;
    };
    StepScene(scene, 1.0f / 60.0f);

    // Clear initial defenders.
    {
        ea::vector<Node*> enemies;
        scene->GetChildrenWithComponent(enemies, Enemy::GetTypeStatic(), true);
        for (Node* e : enemies)
        {
            if (auto* hp = e ? e->GetComponent<Health>() : nullptr)
                hp->ApplyDamage(10000.0f);
        }
        StepScene(scene, 0.05f);
    }

    // 1. Player inside 11.5 m zone with 0 enemies for 2.0 s (+4/s -> ~8.0).
    pc->WarpTo(Vector3(0.0f, 0.0f, 5.0f), 0.0f);
    StepScene(scene, 2.0f);
    const float prog2s = outpost->GetCaptureProgress();
    bool inZone = false, contested = false, losing = false;
    float hudProg = 0.0f;
    int hudDef = 0;
    ea::string hudName;
    const bool hudVis1 = outpost->GetCaptureHudInfo(pc->GetPosition(),
        inZone, hudProg, contested, losing, hudDef, hudName);
    Check(Abs(prog2s - 8.0f) <= 0.5f && hudVis1 && inZone && !contested && !losing,
        "Req5_CaptureGainRate",
        "2.0s uncontested in zone gains ~8.0% (+4/s) with inZone=true, contested=false, losing=false",
        failures);

    // Build to ~12.0% so decay of -8/s for 1.0s leaves > 0% for losing=true check.
    StepScene(scene, 1.0f);

    // 2. Place enemy inside 11.5 m zone alongside player for 2.0 s -> 0/s contested.
    EnemyDesc guardDesc;
    guardDesc.kind_ = EnemyKind::Rookie;
    guardDesc.weapon_ = EnemyWeapon::Chaingun;
    guardDesc.guardOnly_ = true;
    guardDesc.speed_ = 0.0f;
    guardDesc.sightRange_ = 0.0f;
    Node* guard = CreateEnemy(scene, guardDesc, { Vector3(0.0f, 0.0f, -5.0f) }, nullptr, nullptr);
    guard->SetWorldPosition(Vector3(0.0f, 0.0f, -5.0f));

    const float progBeforeContest = outpost->GetCaptureProgress();
    StepScene(scene, 2.0f);
    const float progAfterContest = outpost->GetCaptureProgress();
    const bool hudVis2 = outpost->GetCaptureHudInfo(pc->GetPosition(),
        inZone, hudProg, contested, losing, hudDef, hudName);
    Check(Abs(progAfterContest - progBeforeContest) <= 0.1f && hudVis2 && inZone && contested,
        "Req5_ContestedPauses",
        "Enemy + player in zone holds capture progress steady (0/s) with contested=true", failures);

    // 3. Move player out (15 m, within HUD near radius 19.5 m) while enemy stays inside for 1.0 s -> -8/s.
    pc->WarpTo(Vector3(0.0f, 0.0f, 15.0f), 0.0f);
    const float progBeforeDecay = outpost->GetCaptureProgress();
    StepScene(scene, 1.0f);
    const float decayDelta = progBeforeDecay - outpost->GetCaptureProgress();
    const bool hudVis3 = outpost->GetCaptureHudInfo(pc->GetPosition(),
        inZone, hudProg, contested, losing, hudDef, hudName);
    Check(Abs(decayDelta - 8.0f) <= 0.5f && hudVis3 && !inZone && losing,
        "Req5_EnemyDecayRate",
        "Enemy alone in zone decays capture progress by ~8.0 (-8/s) with losing=true", failures);

    // 4. Move enemy out too for 1.0 s -> holds steady.
    guard->SetWorldPosition(Vector3(0.0f, 0.0f, -30.0f));
    const float progBeforeHold = outpost->GetCaptureProgress();
    StepScene(scene, 1.0f);
    Check(Abs(outpost->GetCaptureProgress() - progBeforeHold) <= 0.1f,
        "Req5_EmptyZoneHoldsSteady",
        "Zero combatants in zone holds capture progress steady (0/s)", failures);

    // Remove the manual guard so only Outpost 10s reinforcements remain.
    guard->GetComponent<Health>()->ApplyDamage(10000.0f);
    StepScene(scene, 0.05f);

    // 5. 10s defender reinforcement spawn + alive cap <= Max(4, defenderCount_ + 2) and zero Swarmers.
    pc->WarpTo(Vector3(0.0f, 0.0f, 22.0f), 0.0f); // engaged (<= 40m), outside zone
    StepScene(scene, 32.0f);

    ea::vector<Node*> enemiesAfterReinforce;
    scene->GetChildrenWithComponent(enemiesAfterReinforce, Enemy::GetTypeStatic(), true);
    int liveCount = 0;
    int swarmerCount = 0;
    for (Node* eNode : enemiesAfterReinforce)
    {
        auto* enemy = eNode ? eNode->GetComponent<Enemy>() : nullptr;
        if (!enemy || !enemy->IsAlive())
            continue;
        ++liveCount;
        if (enemy->GetKind() == EnemyKind::Swarmer)
            ++swarmerCount;
    }
    const int cap = Max(4, desc.defenderCount_ + 2);
    Check(liveCount >= 1 && liveCount <= cap && swarmerCount == 0,
        "Req5_DefenderReinforcementsAndCap",
        "10s reinforcement waves spawn non-Swarmer defenders within alive cap", failures);

    // 6. Kill defenders and complete capture to 100%.
    for (Node* eNode : enemiesAfterReinforce)
    {
        if (auto* hp = eNode ? eNode->GetComponent<Health>() : nullptr)
            hp->ApplyDamage(10000.0f);
    }
    StepScene(scene, 0.05f);

    pc->WarpTo(Vector3(0.0f, 0.0f, 5.0f), 0.0f);
    const int creditsBeforeCap = progression->GetCredits();
    const int blueprintsBeforeCap = progression->GetUnlockedCount();
    for (int i = 0; i < 27 * 60 && !outpost->IsInnerCleared(); ++i)
    {
        // Keep the zone clear of any mid-capture reinforcement waves so capture completes deterministically.
        if (i % 30 == 0)
        {
            ea::vector<Node*> midEnemies;
            scene->GetChildrenWithComponent(midEnemies, Enemy::GetTypeStatic(), true);
            for (Node* eNode : midEnemies)
            {
                if (auto* hp = eNode ? eNode->GetComponent<Health>() : nullptr)
                {
                    if (hp->IsAlive())
                        hp->ApplyDamage(10000.0f);
                }
            }
        }
        scene->Update(1.0f / 60.0f);
    }

    // Clear any enemy that spawned on the exact frame capture completed, then step 12s (> 10s interval)
    // to verify no further defender spawns occur once innerCleared_ is true.
    {
        ea::vector<Node*> cleanup;
        scene->GetChildrenWithComponent(cleanup, Enemy::GetTypeStatic(), true);
        for (Node* eNode : cleanup)
        {
            if (auto* hp = eNode ? eNode->GetComponent<Health>() : nullptr)
            {
                if (hp->IsAlive())
                    hp->ApplyDamage(10000.0f);
            }
        }
    }

    const MinimapMarker marker = outpost->GetMinimapMarker();
    const bool blueMarker = marker.cleared_ && marker.color_.b_ > marker.color_.r_ && marker.color_.b_ > 0.8f;
    const bool labelFmtClean = !marker.label_.empty() && marker.label_.find('%') == ea::string::npos
        && !clearedMsg.empty() && clearedMsg.find('%') == ea::string::npos;

    // Step 12s after capture to verify no further defender spawns occur.
    StepScene(scene, 12.0f);
    ea::vector<Node*> postCapEnemies;
    scene->GetChildrenWithComponent(postCapEnemies, Enemy::GetTypeStatic(), true);
    int postCapLive = 0;
    for (Node* eNode : postCapEnemies)
    {
        auto* enemy = eNode ? eNode->GetComponent<Enemy>() : nullptr;
        if (enemy && enemy->IsAlive())
            ++postCapLive;
    }

    const bool carriedBeforeBank = outpost->IsInnerCleared()
        && outpost->GetCaptureProgress() >= 99.9f
        && blueMarker
        && labelFmtClean
        && progression->GetCarriedCredits() >= desc.innerCredits_
        && progression->GetCarriedBlueprintCount() > 0
        && progression->GetBankedCredits() == creditsBeforeCap
        && progression->GetUnlockedCount() == blueprintsBeforeCap
        && postCapLive == 0;
    progression->BankCarried();
    const bool capOk = carriedBeforeBank
        && progression->GetBankedCredits() >= creditsBeforeCap + desc.innerCredits_
        && progression->GetUnlockedCount() > blueprintsBeforeCap;
    Check(capOk, "Req5_CaptureCompletionAndRewards",
        "100% capture turns marker blue, grants carried credits & blueprint, banks at base, and stops spawns",
        failures);
}

void TestReq6EnemyRepositioning(Context* context, int& failures)
{
    SharedPtr<Scene> scene = CreateFlatTestScene(context);
    Node* player = CreateTestPlayer(scene, Vector3(0.0f, 0.0f, 25.0f));
    player->GetComponent<Health>()->SetInvulnerable(true);

    EnemyDesc desc;
    desc.kind_ = EnemyKind::Rookie;
    desc.weapon_ = EnemyWeapon::Chaingun;
    desc.guardOnly_ = true;
    desc.speed_ = 5.5f;
    desc.sightRange_ = 70.0f;
    desc.strafeSpeed_ = 2.2f;

    Node* rookie = CreateEnemy(scene, desc, { Vector3::ZERO }, nullptr, nullptr);
    WeaponFireTracker tracker(context, rookie);

    const float dt = 1.0f / 60.0f;
    float t = 0.0f;
    bool firedInitially = false;
    bool enteredRepo = false;
    Vector3 repoStartPos = Vector3::ZERO;

    // Step up to 6.5 s to observe Firing -> Repositioning transition (Firing lasts 3.5..5.0s).
    for (int i = 0; i < 390; ++i)
    {
        t += dt;
        tracker.SetCurrentTime(t);
        scene->Update(dt);

        if (tracker.GetTotalShots() >= 3)
            firedInitially = true;
        if (firedInitially && (t - tracker.GetLastShotTime()) > 0.50f)
        {
            enteredRepo = true;
            repoStartPos = rookie->GetWorldPosition();
            break;
        }
    }

    // Step 1.0 s inside Repositioning (lasts 1.5..2.5s): must move > 2.5 m horizontally and not fire.
    const int shotsAtRepoStart = tracker.GetTotalShots();
    for (int i = 0; i < 60; ++i)
    {
        t += dt;
        tracker.SetCurrentTime(t);
        scene->Update(dt);
    }
    const float repoDisp = Vector2(
        rookie->GetWorldPosition().x_ - repoStartPos.x_,
        rookie->GetWorldPosition().z_ - repoStartPos.z_).Length();
    const bool silentDuringRepo = (tracker.GetTotalShots() == shotsAtRepoStart);

    // Step up to 2.6 s more and verify Firing resumes.
    bool resumedFiring = false;
    for (int i = 0; i < 156; ++i)
    {
        t += dt;
        tracker.SetCurrentTime(t);
        scene->Update(dt);
        if (tracker.GetTotalShots() > shotsAtRepoStart)
        {
            resumedFiring = true;
            break;
        }
    }

    Check(firedInitially && enteredRepo && silentDuringRepo && repoDisp > 2.5f && resumedFiring,
        "Req6_RookieFireRepositionCycle",
        "Rookie fires, enters Repositioning (moves > 2.5m in 1.0s without firing), and resumes Firing",
        failures);
}

void TestReq7SwarmerUnitAndWaves(Context* context, int& failures)
{
    const WeaponDesc swGun = CombatTuning::SwarmerShotgun();
    const float dps = (static_cast<float>(swGun.pelletCount_) * swGun.damage_) / swGun.fireInterval_;
    const bool weaponOk = swGun.pelletCount_ == 4
        && Abs(dps - 2.0f) < 1e-4f
        && Abs(swGun.range_ - 16.0f) < 1e-4f
        && swGun.projectileSpeed_ == 0.0f
        && Enemy::GetKillCredits(EnemyKind::Swarmer) == 4;
    Check(weaponOk, "Req7_SwarmerWeaponAndCredits",
        "SwarmerShotgun has 2.0 DPS (4*0.6/1.2), 16m range, hitscan, 4 kill credits", failures);

    SharedPtr<Scene> scene = CreateFlatTestScene(context);
    EnemyDesc swDesc;
    swDesc.kind_ = EnemyKind::Swarmer;
    swDesc.weapon_ = EnemyWeapon::Shotgun;
    swDesc.health_ = 20.0f;
    swDesc.speed_ = 8.0f;
    swDesc.sightRange_ = 48.0f;
    swDesc.guardRange_ = 16.0f;
    swDesc.strafeSpeed_ = 0.0f;

    Node* swNode = CreateEnemy(scene, swDesc, { Vector3::ZERO }, nullptr, nullptr);
    auto* swEnemy = swNode->GetComponent<Enemy>();
    StepScene(scene, 1.0f / 60.0f);
    const bool maxHpOk = swEnemy->GetHealth() && Abs(swEnemy->GetHealth()->GetMax() - 20.0f) < 1e-4f;

    swEnemy->GetHealth()->ApplyDamage(100.0f);
    StepScene(scene, 0.05f);

    ea::vector<Node*> healNodes, dropNodes;
    scene->GetChildrenWithComponent(healNodes, HealPack::GetTypeStatic(), true);
    scene->GetChildrenWithComponent(dropNodes, WeaponDrop::GetTypeStatic(), true);
    Check(maxHpOk && healNodes.empty() && dropNodes.empty(), "Req7_SwarmerHpAndZeroDrops",
        "Swarmer has 20 HP and drops neither HealPack nor WeaponDrop on death", failures);

    auto* cache = context->GetSubsystem<ResourceCache>();
    auto* jsonFile = cache ? cache->GetResource<JSONFile>("Levels/defense_base.json") : nullptr;
    bool jsonOk = false;
    if (jsonFile)
    {
        const JSONValue& root = jsonFile->GetRoot();
        const JSONArray& waves = root.Get("waves").GetArray();
        int swarmerCount = 0;
        int standardCount = 0;
        for (const JSONValue& w : waves)
        {
            const JSONArray& smalls = w.Get("smallWaves").GetArray();
            for (const JSONValue& sw : smalls)
            {
                const int cnt = sw.Get("count").GetInt();
                const ea::string typ = sw.Get("type").GetString();
                if (typ == "swarmer")
                    swarmerCount += cnt;
                else
                    standardCount += cnt;
            }
        }
        const auto jsonContainsString = [](const auto& self, const JSONValue& val, const char* needle) -> bool
        {
            if (val.IsString())
                return val.GetString().find(needle) != ea::string::npos;
            if (val.IsArray())
            {
                for (const JSONValue& item : val.GetArray())
                {
                    if (self(self, item, needle))
                        return true;
                }
            }
            if (val.IsObject())
            {
                for (const auto& kv : val.GetObject())
                {
                    if (kv.first.find(needle) != ea::string::npos || self(self, kv.second, needle))
                        return true;
                }
            }
            return false;
        };
        const bool baseOnly = !jsonContainsString(jsonContainsString, root.Get("outposts"), "swarmer")
            && !jsonContainsString(jsonContainsString, root.Get("stronghold"), "swarmer");
        jsonOk = baseOnly && swarmerCount > 0 && standardCount > 0
            && swarmerCount >= standardCount * 6;
    }
    Check(jsonOk, "Req7_DefenseBaseSwarmerWaves",
        "defense_base.json spawns ~10x swarmer waves only in Base waves (never outposts/stronghold)",
        failures);
}

void TestReq8MinimapEnemyDots(Context* context, int& failures)
{
    SharedPtr<Scene> scene = CreateFlatTestScene(context);
    auto minimap = MakeShared<Minimap>(context);
    minimap->Start(scene, Vector3::ZERO, 1000.0f);
    minimap->SetVisible(true);

    ea::vector<EnemyMinimapDot> dots;
    dots.push_back(EnemyMinimapDot{ Vector3(20.0f, 0.0f, 40.0f), false });   // Rookie
    dots.push_back(EnemyMinimapDot{ Vector3(-50.0f, 0.0f, 80.0f), false });  // Heavy
    dots.push_back(EnemyMinimapDot{ Vector3(90.0f, 0.0f, -30.0f), true });   // Swarmer
    minimap->UpdateEnemies(dots);

    const auto& widgets = minimap->GetEnemyDotWidgets();
    int visibleCount = 0;
    for (const auto& w : widgets)
    {
        if (w && w->IsVisible())
            ++visibleCount;
    }

    const bool sizesOk = visibleCount == 3
        && widgets.size() >= 3
        && widgets[0]->GetSize() == IntVector2(6, 6)
        && widgets[1]->GetSize() == IntVector2(6, 6)
        && widgets[2]->GetSize() == IntVector2(3, 3);

    minimap->SetVisible(false);
    bool allHidden = true;
    for (const auto& w : widgets)
    {
        if (w && w->IsVisible())
            allHidden = false;
    }

    Check(sizesOk && allHidden, "Req8_MinimapEnemyDots",
        "Minimap shows 3 dots (6x6 Rookie/Heavy, 3x3 Swarmer) and hides all when hidden",
        failures);
}

} // namespace

int RunIter3SelfTests(Context* context)
{
    EnsureGameEnvironment(context);

    int failures = 0;
    TestReq1RecallCarriedLootAndRestore(context, failures);
    TestReq2WeaponDropAutoRefill(context, failures);
    TestReq3GeneratorAndCollision(context, failures);
    TestReq4OutpostOuterSkimAndZoom(context, failures);
    TestReq5OutpostControlPoint(context, failures);
    TestReq6EnemyRepositioning(context, failures);
    TestReq7SwarmerUnitAndWaves(context, failures);
    TestReq8MinimapEnemyDots(context, failures);

    if (failures == 0)
        std::printf("[self-test] ALL 8 REQUIREMENT SUITES PASSED\n");
    else
        std::printf("[self-test] FAILED (%d assertion(s) failed)\n", failures);

    return failures == 0 ? 0 : 1;
}

}
