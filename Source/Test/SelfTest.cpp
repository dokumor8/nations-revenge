#include "Test/SelfTest.h"

#include <cmath>
#include <cstdio>

#include <EASTL/vector.h>

#include <Urho3D/Core/Context.h>
#include <Urho3D/Core/Object.h>
#include <Urho3D/Graphics/Octree.h>
#include <Urho3D/Graphics/StaticModel.h>
#include <Urho3D/Graphics/Terrain.h>
#include <Urho3D/Graphics/Zone.h>
#include <Urho3D/IO/FileSystem.h>
#include <Urho3D/Input/InputConstants.h>
#include <Urho3D/Input/InputEvents.h>
#include <Urho3D/Math/BoundingBox.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Math/Ray.h>
#include <Urho3D/Math/Vector2.h>
#include <Urho3D/Math/Vector3.h>
#include <Urho3D/Physics/CollisionShape.h>
#include <Urho3D/Physics/KinematicCharacterController.h>
#include <Urho3D/Physics/PhysicsWorld.h>
#include <Urho3D/Physics/RigidBody.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>
#include <Urho3D/Scene/SceneEvents.h>
#include <Urho3D/UI/BorderImage.h>
#include <Urho3D/UI/UI.h>
#include <Urho3D/UI/UIElement.h>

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
#include "Game.h"
#include "Input/InputSource.h"
#include "Loadout/Loadout.h"
#include "Movement/MovementParams.h"
#include "Movement/PlayerController.h"
#include "Ui/Minimap.h"
#include "Ui/MovementTuner.h"
#include "Ui/PlayerHud.h"
#include "Ui/WeaponViewModel.h"
#include "World/AutoTurret.h"
#include "World/CarriedLootDrop.h"
#include "World/CreditPickup.h"
#include "World/Enemy.h"
#include "World/HealPack.h"
#include "World/HealingBeacon.h"
#include "World/LaunchPad.h"
#include "World/MovementLab.h"
#include "World/WaveDirector.h"
#include "World/LevelDesc.h"
#include "World/Outpost.h"
#include "World/Progression.h"
#include "World/Structure.h"
#include "World/TerrainBuilder.h"
#include "World/Turret.h"
#include "World/WeaponDrop.h"

namespace Nr
{

namespace
{

template <class T>
void EnsureRegistered(Context* context)
{
    if (!context->IsReflected<T>())
        T::RegisterObject(context);
}

void EnsureEnvironment(Context* context)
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
    EnsureRegistered<LaunchPad>(context);
    EnsureRegistered<HealingBeacon>(context);
    EnsureRegistered<CreditPickup>(context);
    EnsureRegistered<CarriedLootDrop>(context);
    EnsureRegistered<Outpost>(context);

    if (!context->GetSubsystem<MaterialLibrary>())
        context->RegisterSubsystem(MakeShared<MaterialLibrary>(context));
    if (!context->GetSubsystem<SoundManager>())
        context->RegisterSubsystem(MakeShared<SoundManager>(context));
}

SharedPtr<Scene> CreateFlatScene(Context* context, float floorSize = 500.0f)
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

Node* CreateWorldBox(Scene* scene, const ea::string& name, const Vector3& pos, const Vector3& size)
{
    Node* node = scene->CreateChild(name);
    node->SetPosition(pos);
    auto* body = node->CreateComponent<RigidBody>();
    body->SetMass(0.0f);
    body->SetCollisionLayerAndMask(Layer::World,
        Layer::World | Layer::Player | Layer::Enemy | Layer::Projectile);
    auto* shape = node->CreateComponent<CollisionShape>();
    shape->SetBox(size);
    return node;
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

    auto* knockback = node->CreateComponent<KnockbackReceiver>();
    knockback->SetCentreOffset(Vector3(0.0f, Tuning::PlayerHeight * 0.5f, 0.0f));
    knockback->SetBodyRadius(Tuning::PlayerDiameter * 0.5f);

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

void KillAllEnemies(Scene* scene)
{
    ea::vector<Node*> enemies;
    scene->GetChildrenWithComponent(enemies, Enemy::GetTypeStatic(), true);
    for (Node* e : enemies)
    {
        if (auto* hp = e ? e->GetComponent<Health>() : nullptr)
        {
            if (hp->IsAlive())
                hp->ApplyDamage(10000.0f);
        }
    }
}

class FireTracker : public Object
{
    URHO3D_OBJECT(FireTracker, Object);

public:
    FireTracker(Context* context, Node* watchedOwner)
        : Object(context)
        , watchedOwner_(watchedOwner)
    {
        SubscribeToEvent(E_WEAPON_FIRED, URHO3D_HANDLER(FireTracker, HandleWeaponFired));
    }

    int GetTotalShots() const { return static_cast<int>(shotTimes_.size()); }
    float GetLastShotTime() const { return shotTimes_.empty() ? -1000.0f : shotTimes_.back(); }
    const ea::vector<float>& GetShotTimes() const { return shotTimes_; }
    void SetTime(float t) { currentTime_ = t; }

private:
    void HandleWeaponFired(StringHash, VariantMap& eventData)
    {
        using namespace WeaponFired;
        if (static_cast<Node*>(eventData[P_NODE].GetPtr()) == watchedOwner_.Get())
            shotTimes_.push_back(currentTime_);
    }

    WeakPtr<Node> watchedOwner_;
    ea::vector<float> shotTimes_;
    float currentTime_{0.0f};
};

class SceneNodeWatcher : public Object
{
    URHO3D_OBJECT(SceneNodeWatcher, Object);

public:
    explicit SceneNodeWatcher(Context* context)
        : Object(context)
    {
        SubscribeToEvent(E_NODEADDED, URHO3D_HANDLER(SceneNodeWatcher, HandleNodeAdded));
    }

    Scene* GetScene() const { return scene_.Get(); }

private:
    void HandleNodeAdded(StringHash, VariantMap& eventData)
    {
        using namespace NodeAdded;
        if (auto* s = static_cast<Scene*>(eventData[P_SCENE].GetPtr()))
            scene_ = s;
    }

    WeakPtr<Scene> scene_;
};

struct TestStats
{
    int passed_{0};
    int failed_{0};
};

bool Check(bool cond, const char* name, const char* detail, TestStats& stats)
{
    if (cond)
    {
        ++stats.passed_;
        std::printf("[self-test] PASS %s: %s\n", name, detail);
        return true;
    }
    ++stats.failed_;
    std::printf("[self-test] FAIL %s: %s\n", name, detail);
    return false;
}

float HorizontalDist(const Vector3& a, const Vector3& b)
{
    return Vector2(a.x_ - b.x_, a.z_ - b.z_).Length();
}

float EyeHeightForKind(EnemyKind kind)
{
    switch (kind)
    {
    case EnemyKind::Boss: return 3.4f;
    case EnemyKind::Heavy: return 2.1f;
    case EnemyKind::Swarmer: return 1.05f;
    default: return 1.5f;
    }
}

bool HasClearWorldLOS(Scene* scene, const Vector3& basePos, EnemyKind kind, const Vector3& target,
    float targetMargin = 3.0f)
{
    auto* physics = scene ? scene->GetComponent<PhysicsWorld>() : nullptr;
    if (!physics)
        return true;

    const Vector3 eye = basePos + Vector3(0.0f, EyeHeightForKind(kind), 0.0f);
    const Vector3 delta = target - eye;
    const float dist = delta.Length();
    if (dist <= targetMargin + 0.05f)
        return true;

    PhysicsRaycastResult res;
    physics->RaycastSingle(res, Ray(eye, delta / dist), Max(dist - targetMargin, 0.0f), Layer::World);
    return res.body_ == nullptr;
}

bool HasZeroClippingWithGenerator(Node* enemyNode, Node* genNode)
{
    if (!enemyNode || !genNode)
        return false;
    auto* shape = genNode->GetComponent<CollisionShape>();
    if (!shape)
        return true;
    const BoundingBox box = shape->GetWorldBoundingBox();
    if (!box.Defined())
        return true;
    const Vector3 pos = enemyNode->GetWorldPosition();
    const BoundingBox flatGen(
        Vector3(box.min_.x_ - 0.1f, -10.0f, box.min_.z_ - 0.1f),
        Vector3(box.max_.x_ + 0.1f, 10.0f, box.max_.z_ + 0.1f));
    return flatGen.IsInside(Vector3(pos.x_, 0.0f, pos.z_)) == OUTSIDE;
}

// -----------------------------------------------------------------------------
// Domain: progression
// -----------------------------------------------------------------------------

void TestRecallAndCarriedLoot(Context* context, TestStats& stats)
{
    auto progression = MakeShared<Progression>(context);
    progression->Reset();
    progression->AddCarriedCredits(150, 0);
    const bool carriedAdded = progression->CarryBlueprint(BlueprintId::TurretFlak, 0);

    const bool splitOk = carriedAdded
        && progression->GetBankedCredits() == Progression::StartingCredits
        && progression->GetCarriedCredits() == 150
        && progression->IsCarried(BlueprintId::TurretFlak)
        && !progression->IsUnlocked(BlueprintId::TurretFlak)
        && !progression->SpendCredits(250);
    Check(splitOk, "Progression_CarriedVsBanked",
        "Carried credits/blueprints stay unspendable and inactive until banked", stats);

    int bankedCredits = 0;
    ea::vector<BlueprintId> bankedBps;
    progression->BankCarried(&bankedCredits, &bankedBps);
    const bool bankOk = bankedCredits == 150
        && bankedBps.size() == 1 && bankedBps[0] == BlueprintId::TurretFlak
        && progression->IsUnlocked(BlueprintId::TurretFlak)
        && progression->SpendCredits(250);
    Check(bankOk, "Progression_BankActivates",
        "BankCarried moves carried credits to banked and activates blueprints", stats);

    // Dropped carried loot swept-segment skim recovery.
    SharedPtr<Scene> scene = CreateFlatScene(context);
    auto* materials = context->GetSubsystem<MaterialLibrary>();
    progression->Reset();
    progression->AddCarriedCredits(120, 0);
    progression->CarryBlueprint(BlueprintId::WeaponHeavySpinfusor, 0);

    Node* player = CreateTestPlayer(scene, Vector3(0.0f, 0.0f, -30.0f));
    auto* pc = player->GetComponent<PlayerController>();

    ea::vector<CreditBucket> droppedBuckets;
    ea::vector<CarriedBlueprint> droppedBps;
    progression->TakeCarriedLoot(droppedBuckets, droppedBps);
    Node* dropNode = SpawnCarriedLootDrop(scene, Vector3::ZERO, droppedBuckets, droppedBps, progression.Get());
    auto* dropComp = dropNode ? dropNode->GetComponent<CarriedLootDrop>() : nullptr;
    StepScene(scene, 1.0f / 60.0f);

    pc->WarpTo(Vector3(0.0f, 0.0f, -8.0f), 0.0f);
    StepScene(scene, 1.0f / 60.0f);
    pc->WarpTo(Vector3(0.0f, 0.0f, 8.0f), 0.0f);
    StepScene(scene, 1.0f / 60.0f);

    const bool skimOk = dropComp && dropComp->IsDone()
        && progression->GetCarriedCredits() == 120
        && progression->IsCarried(BlueprintId::WeaponHeavySpinfusor);
    Check(skimOk, "Progression_CarriedLootSkim",
        "Swept-segment skim recovers dropped carried loot back into carried inventory", stats);

    // Expiry restores source outpost with defenders spawned below VaultRoof.
    SharedPtr<Scene> restoreScene = CreateFlatScene(context);
    auto restoreProg = MakeShared<Progression>(context);
    restoreProg->Reset();
    Node* rPlayer = CreateTestPlayer(restoreScene, Vector3(0.0f, 0.0f, -120.0f));
    rPlayer->GetComponent<Health>()->SetInvulnerable(true);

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

    if (Node* outerChild = opNode->GetChild("OutpostOuter", false))
    {
        if (auto* hp = outerChild->GetComponent<Health>())
            hp->ApplyDamage(500.0f);
    }
    StepScene(restoreScene, 0.05f);

    auto* rpc = rPlayer->GetComponent<PlayerController>();
    rpc->WarpTo(Vector3(0.0f, 0.0f, 64.0f), 0.0f);
    for (int i = 0; i < 27 * 60 && !outpost->IsInnerCleared(); ++i)
    {
        if (i % 20 == 0)
            KillAllEnemies(restoreScene);
        restoreScene->Update(1.0f / 60.0f);
    }
    KillAllEnemies(restoreScene);
    StepScene(restoreScene, 0.05f);
    rpc->WarpTo(Vector3(0.0f, 0.0f, -120.0f), 0.0f);

    ea::vector<CreditBucket> expBuckets;
    ea::vector<CarriedBlueprint> expBps;
    restoreProg->TakeCarriedLoot(expBuckets, expBps);
    Node* expDropNode = SpawnCarriedLootDrop(restoreScene, Vector3(0.0f, 0.0f, -60.0f),
        expBuckets, expBps, restoreProg.Get());
    auto* expDrop = expDropNode ? expDropNode->GetComponent<CarriedLootDrop>() : nullptr;

    const int expireSecs = static_cast<int>(ceilf(Tuning::CarriedLootLifetime)) + 1;
    for (int s = 0; s < expireSecs; ++s)
        restoreScene->Update(1.0f);

    ea::vector<Node*> restoredEnemies;
    restoreScene->GetChildrenWithComponent(restoredEnemies, Enemy::GetTypeStatic(), true);
    int liveInside = 0;
    bool anyOnRoof = false;
    const float floorY = outpost->GetInnerPosition().y_;
    for (Node* eNode : restoredEnemies)
    {
        auto* enemy = eNode ? eNode->GetComponent<Enemy>() : nullptr;
        if (!enemy || !enemy->IsAlive())
            continue;
        const float ey = eNode->GetWorldPosition().y_;
        if (ey >= floorY + 6.5f)
            anyOnRoof = true;
        else if (ey >= floorY - 1.0f && ey <= floorY + 2.5f)
            ++liveInside;
    }

    const bool restoredOk = expDrop && expDrop->IsDone()
        && !outpost->IsInnerCleared() && !outpost->IsOuterCleared()
        && Abs(outpost->GetCaptureProgress()) < 1e-3f
        && liveInside >= opDesc.defenderCount_ && !anyOnRoof;
    Check(restoredOk, "Progression_LootExpiryRestoresOutpost",
        "CarriedLootDrop expiry restores outpost and spawns defenders inside bunker below roof", stats);
}

void TestWeaponDropRefillAndSwap(Context* context, TestStats& stats)
{
    SharedPtr<Scene> scene = CreateFlatScene(context);
    Node* player = CreateTestPlayer(scene, Vector3::ZERO);
    auto* holder = player->GetComponent<WeaponHolder>();
    holder->SetWeapon(0, CombatTuning::Spinfusor());
    holder->SetWeapon(1, CombatTuning::Chaingun(), 200);
    holder->SelectSlot(0);

    Node* cgDropNode = SpawnWeaponDrop(scene, Vector3(0.0f, 0.0f, 1.0f), CombatTuning::Chaingun(), 150, false);
    auto* cgDrop = cgDropNode ? cgDropNode->GetComponent<WeaponDrop>() : nullptr;
    StepScene(scene, 1.0f / 60.0f);

    ea::string msg;
    const bool refilled = cgDrop && cgDrop->TryAutoRefill(player, msg);
    const bool consumedOk = refilled
        && holder->GetWeapon(1)->GetAmmo() == CombatTuning::Chaingun().maxAmmo_
        && cgDrop->GetAmmo() == 0
        && !cgDropNode->IsEnabled()
        && holder->GetActiveSlot() == 0;

    // A fresh matching drop while already at full ammo must be left untouched (no spam/waste).
    Node* fullDropNode = SpawnWeaponDrop(scene, Vector3(0.0f, 0.0f, 1.0f), CombatTuning::Chaingun(), 150, false);
    auto* fullDrop = fullDropNode ? fullDropNode->GetComponent<WeaponDrop>() : nullptr;
    const bool fullSkipped = fullDrop && !fullDrop->TryAutoRefill(player, msg)
        && !fullDrop->TryInteract(player, msg)
        && fullDropNode->IsEnabled();
    Check(consumedOk && fullSkipped, "Progression_WeaponDropAutoRefill",
        "Matching drop auto-refills up to max, consumes the whole crate once, and skips when full", stats);

    Node* glDropNode = SpawnWeaponDrop(scene, Vector3(0.0f, 0.0f, 1.0f), CombatTuning::GrenadeLauncher(), 6, false);
    auto* glDrop = glDropNode ? glDropNode->GetComponent<WeaponDrop>() : nullptr;
    const bool diffAuto = glDrop && glDrop->TryAutoRefill(player, msg);
    const bool diffInteract = glDrop && glDrop->TryInteract(player, msg);
    const bool swapOk = !diffAuto && diffInteract
        && holder->GetWeapon(0)->GetName() == "Grenade Launcher"
        && holder->GetWeapon(0)->GetAmmo() == 6;
    Check(swapOk, "Progression_WeaponDropExplicitSwap",
        "Different weapon skips auto-refill and swaps into active slot only on TryInteract", stats);
}

void TestArmorClassesAndRepair(Context* context, TestStats& stats)
{
    const ArmorStats& pf = Loadout::GetArmorStats(ArmorClass::Pathfinder);
    const ArmorStats& as = Loadout::GetArmorStats(ArmorClass::Assault);
    const ArmorStats& en = Loadout::GetArmorStats(ArmorClass::Engineer);

    Loadout lo;
    const bool statsOk = pf.name_ == "Pathfinder" && pf.walkSpeedScale_ > as.walkSpeedScale_
        && en.name_ == "Engineer" && en.maxHealth_ > as.maxHealth_ && en.repairRateScale_ > 1.25f
        && Loadout::FromPreset("pathfinder", lo) && lo.armor_ == ArmorClass::Pathfinder
        && Loadout::FromPreset("light-raider", lo) && lo.armor_ == ArmorClass::Pathfinder
        && Loadout::FromPreset("heavy-assault", lo) && lo.armor_ == ArmorClass::Engineer;

    auto measureRepair = [&](float mult) -> float
    {
        SharedPtr<Scene> rScene = CreateFlatScene(context);
        Node* player = CreateTestPlayer(rScene, Vector3::ZERO);
        auto* rp = player->CreateComponent<RepairPack>();
        rp->SetRepairMultiplier(mult);
        Node* gen = CreateGenerator(rScene, "RepairTarget", Vector3(0.0f, 2.75f, 6.0f),
            Vector3(4.0f, 4.0f, 4.0f), 1000.0f, nullptr);
        auto* hp = gen->GetComponent<Health>();
        hp->ApplyDamage(800.0f);
        const float before = hp->GetCurrent();
        rp->SetRequested(true);
        StepScene(rScene, 2.0f);
        return hp->GetCurrent() - before;
    };
    const float baseHeal = measureRepair(1.0f);
    const float engHeal = measureRepair(en.repairRateScale_);
    Check(statsOk && baseHeal > 100.0f && Abs(engHeal - baseHeal * en.repairRateScale_) < 5.0f,
        "Progression_ArmorAndRepairScale",
        "Armor classes, legacy presets, and Engineer RepairPack multiplier apply accurately", stats);
}

// -----------------------------------------------------------------------------
// Domain: combat
// -----------------------------------------------------------------------------

void TestZoomAndWeaponSpreadBloom(Context* context, TestStats& stats)
{
    SharedPtr<Scene> scene = CreateFlatScene(context);
    Node* player = CreateTestPlayer(scene, Vector3::ZERO);
    auto* pc = player->GetComponent<PlayerController>();
    auto scripted = MakeShared<ScriptedInputSource>(context);
    pc->SetInputSource(scripted);

    InputPhase lookPhase;
    lookPhase.duration_ = 1.0f;
    lookPhase.state_.lookYaw_ = 10.0f;
    lookPhase.state_.lookPitch_ = 5.0f;

    pc->SetLook(0.0f, 0.0f);
    pc->SetZoomed(false);
    scripted->SetPhases({ lookPhase });
    StepScene(scene, 0.25f);
    const float unzoomedYaw = pc->GetYaw();
    const float unzoomedPitch = pc->GetPitch();

    pc->SetLook(0.0f, 0.0f);
    pc->SetZoomed(true);
    scripted->SetPhases({ lookPhase });
    StepScene(scene, 0.25f);
    const bool zoomOk = unzoomedYaw > 1.0f && unzoomedPitch > 0.5f
        && Abs(pc->GetYaw() - unzoomedYaw * Tuning::ZoomSensitivityScale) < 1e-2f
        && Abs(pc->GetPitch() - unzoomedPitch * Tuning::ZoomSensitivityScale) < 1e-2f;
    Check(zoomOk, "Combat_ZoomSensitivityScale",
        "On-foot zoom scales yaw/pitch sensitivity by Tuning::ZoomSensitivityScale", stats);

    Node* shooter = scene->CreateChild("Shooter");
    shooter->SetWorldPosition(Vector3(0.0f, 2.0f, 0.0f));

    auto testBloom = [&](const WeaponDesc& desc) -> bool
    {
        auto wep = MakeShared<ProjectileWeapon>(context, desc);
        if (!wep->HasSpreadBloom() || Abs(wep->GetCurrentSpreadDegrees() - desc.spreadDegrees_) > 1e-4f)
            return false;

        WeaponContext wctx{ Vector3(0.0f, 2.0f, 0.0f), Vector3::FORWARD, Layer::World | Layer::Enemy, shooter };
        float prev = wep->GetCurrentSpreadDegrees();
        for (int i = 0; i < 36; ++i)
        {
            wep->Update(desc.fireInterval_ + 0.005f);
            if (!wep->TryFire(wctx))
                return false;
            for (const SharedPtr<Node>& child : scene->GetChildren())
            {
                if (child && child->GetName() == "Projectile")
                    child->Remove();
            }
            const float cur = wep->GetCurrentSpreadDegrees();
            if (cur + 1e-5f < prev)
                return false;
            prev = cur;
        }
        if (Abs(wep->GetCurrentSpreadDegrees() - desc.maxSpreadDegrees_) > 1e-3f)
            return false;

        for (int i = 0; i < 80; ++i)
            wep->Update(0.05f);
        return Abs(wep->GetCurrentSpreadDegrees() - desc.spreadDegrees_) < 1e-3f;
    };

    const bool bloomOk = testBloom(CombatTuning::Chaingun())
        && testBloom(CombatTuning::StormChaingun())
        && testBloom(CombatTuning::EnemyChaingun())
        && CombatTuning::Spinfusor().spreadDegrees_ == 0.0f;
    Check(bloomOk, "Combat_ChaingunBloomAndDecay",
        "Chaingun variants bloom monotonically to maxSpread and decay back to baseline", stats);
}

void TestEnemyRangedBehaviorAndBurst(Context* context, TestStats& stats)
{
    // 1. Rookie Firing -> Repositioning -> Firing cycle.
    {
        SharedPtr<Scene> scene = CreateFlatScene(context);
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
        FireTracker tracker(context, rookie);

        const float dt = 1.0f / 60.0f;
        float t = 0.0f;
        bool fired = false, enteredRepo = false;
        Vector3 repoStart = Vector3::ZERO;
        for (int i = 0; i < 390; ++i)
        {
            t += dt;
            tracker.SetTime(t);
            scene->Update(dt);
            if (tracker.GetTotalShots() >= 3)
                fired = true;
            if (fired && (t - tracker.GetLastShotTime()) > 0.50f)
            {
                enteredRepo = true;
                repoStart = rookie->GetWorldPosition();
                break;
            }
        }
        const int shotsBeforeRepo = tracker.GetTotalShots();
        for (int i = 0; i < 60; ++i)
        {
            t += dt;
            tracker.SetTime(t);
            scene->Update(dt);
        }
        const float disp = HorizontalDist(rookie->GetWorldPosition(), repoStart);
        const bool silent = tracker.GetTotalShots() == shotsBeforeRepo;
        bool resumed = false;
        for (int i = 0; i < 156; ++i)
        {
            t += dt;
            tracker.SetTime(t);
            scene->Update(dt);
            if (tracker.GetTotalShots() > shotsBeforeRepo)
            {
                resumed = true;
                break;
            }
        }
        Check(fired && enteredRepo && silent && disp > 2.5f && resumed, "Combat_RookieRepositionCycle",
            "Rookie alternates Firing and Repositioning (>2.5m move without firing), then resumes", stats);
    }

    // 2. Enemy Chaingun burst-cools vs player but fires continuously at Generator.
    auto runChaingunCadence = [&](bool atGenerator, float seconds) -> ea::vector<float>
    {
        SharedPtr<Scene> scene = CreateFlatScene(context);
        auto* materials = context->GetSubsystem<MaterialLibrary>();
        Node* gen = nullptr;
        if (atGenerator)
        {
            gen = CreateGenerator(scene, "Generator", Vector3(0.0f, 2.75f, 0.0f),
                Vector3(5.5f, 5.5f, 5.5f), 50000.0f, materials ? materials->Get("structure") : nullptr);
        }
        else
        {
            Node* player = CreateTestPlayer(scene, Vector3::ZERO);
            player->GetComponent<Health>()->SetInvulnerable(true);
        }

        EnemyDesc eDesc;
        eDesc.kind_ = EnemyKind::Rookie;
        eDesc.weapon_ = EnemyWeapon::Chaingun;
        eDesc.health_ = 500.0f;
        eDesc.guardOnly_ = !atGenerator;
        eDesc.sightRange_ = atGenerator ? 0.0f : 80.0f;
        eDesc.fireSeconds_ = 12.0f;
        eDesc.moveSeconds_ = 1.0f;
        eDesc.strafeSpeed_ = 0.0f;
        const Vector3 start = atGenerator ? Vector3(0.0f, 0.0f, 21.0f) : Vector3(0.0f, 0.0f, 24.0f);
        ea::vector<Vector3> route = atGenerator ? ea::vector<Vector3>{ start, Vector3::ZERO }
                                                : ea::vector<Vector3>{ start };
        Node* enemy = CreateEnemy(scene, eDesc, route, gen, nullptr);
        enemy->SetWorldPosition(start);
        if (atGenerator)
            StepScene(scene, 0.30f);

        FireTracker tracker(context, enemy);
        const float dt = 1.0f / 60.0f;
        const int steps = RoundToInt(seconds / dt);
        for (int i = 0; i < steps; ++i)
        {
            tracker.SetTime(static_cast<float>(i) * dt);
            scene->Update(dt);
        }
        return tracker.GetShotTimes();
    };

    const ea::vector<float> playerShots = runChaingunCadence(false, 6.5f);
    float maxPlayerGap = 0.0f;
    unsigned gapIdx = 0;
    for (unsigned i = 1; i < playerShots.size(); ++i)
    {
        const float g = playerShots[i] - playerShots[i - 1];
        if (g > maxPlayerGap) { maxPlayerGap = g; gapIdx = i; }
    }
    const ea::vector<float> genShots = runChaingunCadence(true, 5.0f);
    float maxGenGap = 0.0f;
    for (unsigned i = 1; i < genShots.size(); ++i)
        maxGenGap = Max(maxGenGap, genShots[i] - genShots[i - 1]);

    const bool burstOk = playerShots.size() >= 12 && maxPlayerGap >= 0.90f
        && gapIdx >= 6 && (playerShots.size() - gapIdx) >= 2
        && genShots.size() >= 20 && maxGenGap < 0.45f;
    Check(burstOk, "Combat_EnemyChaingunBurstVsGeneratorContinuous",
        "Enemy Chaingun burst-cools vs player (gap>=0.9s) and fires continuously at Generator (<0.45s)", stats);
}

void TestEnemyGeneratorStandoff(Context* context, TestStats& stats)
{
    SharedPtr<Scene> scene = CreateFlatScene(context);
    auto* materials = context->GetSubsystem<MaterialLibrary>();
    Node* gen = CreateGenerator(scene, "Generator", Vector3(0.0f, 2.75f, 0.0f),
        Vector3(5.5f, 5.5f, 5.5f), 50000.0f, materials ? materials->Get("structure") : nullptr);
    auto* genStruct = gen->GetComponent<Structure>();
    auto* genHealth = gen->GetComponent<Health>();

    // Generator damage flash check.
    StepScene(scene, 0.05f);
    genHealth->ApplyDamage(120.0f);
    StepScene(scene, 1.0f / 60.0f);
    const bool flashOn = genStruct->GetDamageFlash() > 0.0f;
    StepScene(scene, 3.0f);
    const bool flashOff = genStruct->GetDamageFlash() == 0.0f;
    Check(flashOn && flashOff, "Combat_GeneratorDamageFlash",
        "Generator damageFlash rises on hit and decays to 0", stats);

    auto makeEnemy = [&](EnemyKind kind, EnemyWeapon wep, const Vector3& start, float speed) -> Node*
    {
        EnemyDesc d;
        d.kind_ = kind;
        d.weapon_ = wep;
        d.health_ = 500.0f;
        d.speed_ = speed;
        d.sightRange_ = 0.0f;
        Node* n = CreateEnemy(scene, d, { start, Vector3::ZERO }, gen, nullptr);
        n->SetWorldPosition(start);
        return n;
    };

    Node* rookie = makeEnemy(EnemyKind::Rookie, EnemyWeapon::Chaingun, Vector3(0.0f, 0.0f, -45.0f), 5.5f);
    Node* elite = makeEnemy(EnemyKind::Elite, EnemyWeapon::Spinfusor, Vector3(-45.0f, 0.0f, 0.0f), 6.5f);
    Node* swarmer = makeEnemy(EnemyKind::Swarmer, EnemyWeapon::Shotgun, Vector3(0.0f, 0.0f, 32.0f), 9.0f);
    Node* tooClose = makeEnemy(EnemyKind::Rookie, EnemyWeapon::Chaingun, Vector3(0.0f, 0.0f, -10.0f), 5.5f);

    StepScene(scene, 10.0f);
    const Vector3 genPos = gen->GetWorldPosition();
    const Vector3 genAim = genStruct->GetAimPosition();

    auto checkBand = [&](Node* n, EnemyKind kind, float lo, float hi) -> bool
    {
        const float d = HorizontalDist(n->GetWorldPosition(), genPos);
        const auto* e = n->GetComponent<Enemy>();
        return e && e->HasArrived() && d >= lo && d <= hi
            && HasClearWorldLOS(scene, n->GetWorldPosition(), kind, genAim, 3.0f)
            && HasZeroClippingWithGenerator(n, gen);
    };
    const bool openOk = checkBand(rookie, EnemyKind::Rookie, 17.5f, 26.0f)
        && checkBand(elite, EnemyKind::Elite, 17.5f, 26.0f)
        && checkBand(tooClose, EnemyKind::Rookie, 17.5f, 26.0f)
        && checkBand(swarmer, EnemyKind::Swarmer, 9.0f, 13.5f);
    Check(openOk, "Combat_GeneratorStandoffOpenField",
        "Ranged enemies hold [17.5..26]m and Swarmers [9..13.5]m with clear LOS and zero clipping", stats);

    // Blocked-LOS behind hall wall: must continue through doorway before stopping to fire.
    SharedPtr<Scene> hallScene = CreateFlatScene(context);
    Node* hallGen = CreateGenerator(hallScene, "Generator", Vector3(0.0f, 2.75f, 0.0f),
        Vector3(5.5f, 5.5f, 5.5f), 50000.0f, materials ? materials->Get("structure") : nullptr);
    CreateWorldBox(hallScene, "HallWallWest", Vector3(-17.0f, 5.0f, -16.0f), Vector3(24.0f, 10.0f, 2.0f));
    CreateWorldBox(hallScene, "HallWallEast", Vector3(17.0f, 5.0f, -16.0f), Vector3(24.0f, 10.0f, 2.0f));

    EnemyDesc wd;
    wd.kind_ = EnemyKind::Rookie;
    wd.weapon_ = EnemyWeapon::Chaingun;
    wd.speed_ = 5.5f;
    wd.sightRange_ = 0.0f;
    const Vector3 startPos(-12.0f, 0.0f, -19.0f);
    Node* wallRookie = CreateEnemy(hallScene, wd,
        { startPos, Vector3(0.0f, 0.0f, -20.0f), Vector3(0.0f, 0.0f, -12.0f), Vector3::ZERO }, hallGen, nullptr);
    wallRookie->SetWorldPosition(startPos);

    StepScene(hallScene, 0.25f);
    const bool keptMoving = !wallRookie->GetComponent<Enemy>()->HasArrived();
    StepScene(hallScene, 8.0f);
    const float finalDist = HorizontalDist(wallRookie->GetWorldPosition(), hallGen->GetWorldPosition());
    const bool doorOk = keptMoving && wallRookie->GetComponent<Enemy>()->HasArrived()
        && finalDist >= 17.5f && finalDist <= 26.0f
        && HasClearWorldLOS(hallScene, wallRookie->GetWorldPosition(), EnemyKind::Rookie,
            hallGen->GetComponent<Structure>()->GetAimPosition(), 3.0f);
    Check(doorOk, "Combat_GeneratorStandoffDoorwayLOS",
        "Enemy blocked by hall wall continues to doorway until Generator LOS clears", stats);
}

void TestSwarmerUnit(Context* context, TestStats& stats)
{
    const WeaponDesc swGun = CombatTuning::SwarmerShotgun();
    const float dps = (static_cast<float>(swGun.pelletCount_) * swGun.damage_) / swGun.fireInterval_;
    const bool gunOk = swGun.pelletCount_ >= 4 && dps > 0.0f && dps <= 3.0f
        && swGun.projectileSpeed_ == 0.0f && Enemy::GetKillCredits(EnemyKind::Swarmer) > 0;

    SharedPtr<Scene> scene = CreateFlatScene(context);
    EnemyDesc d;
    d.kind_ = EnemyKind::Swarmer;
    d.weapon_ = EnemyWeapon::Shotgun;
    d.health_ = 20.0f;
    d.speed_ = 8.0f;
    Node* sw = CreateEnemy(scene, d, { Vector3::ZERO }, nullptr, nullptr);
    StepScene(scene, 1.0f / 60.0f);
    sw->GetComponent<Health>()->ApplyDamage(100.0f);
    StepScene(scene, 0.05f);

    ea::vector<Node*> heals, drops;
    scene->GetChildrenWithComponent(heals, HealPack::GetTypeStatic(), true);
    scene->GetChildrenWithComponent(drops, WeaponDrop::GetTypeStatic(), true);
    Check(gunOk && heals.empty() && drops.empty(), "Combat_SwarmerStatsAndZeroDrops",
        "Swarmer uses low-DPS hitscan shotgun and drops no HealPack or WeaponDrop on death", stats);
}

// -----------------------------------------------------------------------------
// Domain: world
// -----------------------------------------------------------------------------

void TestTransmissionGridAndRadar(Context* context, TestStats& stats)
{
    SharedPtr<Scene> scene = CreateFlatScene(context);
    auto* materials = context->GetSubsystem<MaterialLibrary>();

    Node* centralGen = CreateGenerator(scene, "Generator", Vector3(20.0f, 2.75f, 0.0f),
        Vector3(5.5f, 5.5f, 5.5f), 3400.0f, materials ? materials->Get("structure") : nullptr);
    Node* txSW = CreateTransmissionStation(scene, "TX-SW", Vector3(-20.0f, 0.0f, 0.0f), 6000.0f, materials);
    auto* txStruct = txSW->GetComponent<Structure>();
    auto* txHealth = txSW->GetComponent<Health>();

    // Player hitscan passes cleanly through friendly TX station.
    Node* player = CreateTestPlayer(scene, Vector3(-20.0f, 0.0f, -15.0f));
    auto laser = MakeShared<HitscanWeapon>(context, CombatTuning::LaserRifle());
    laser->TryFire(WeaponContext{
        Vector3(-20.0f, 5.0f, -15.0f),
        (txStruct->GetAimPosition() - Vector3(-20.0f, 5.0f, -15.0f)).Normalized(),
        Layer::World | Layer::Enemy, player
    });
    const bool noFF = txStruct->GetRole() == StructureRole::TransmissionStation
        && !txStruct->IsCritical() && txStruct->IsFriendly()
        && Abs(txHealth->GetCurrent() - 6000.0f) < 1e-3f;

    // Enemy damages TX station, then retargets central Generator upon destruction.
    EnemyDesc eDesc;
    eDesc.kind_ = EnemyKind::Rookie;
    eDesc.weapon_ = EnemyWeapon::Chaingun;
    eDesc.sightRange_ = 0.0f;
    Node* attacker = CreateEnemy(scene, eDesc, { Vector3(-20.0f, 0.0f, 8.0f) }, txSW, nullptr);
    attacker->SetWorldPosition(Vector3(-20.0f, 0.0f, 14.0f));
    attacker->GetComponent<Enemy>()->SetFallbackGenerator(centralGen);

    StepScene(scene, 3.0f);
    const bool hitTx = txHealth->GetCurrent() < 6000.0f;
    txHealth->ApplyDamage(10000.0f);
    StepScene(scene, 10.0f);
    const bool retargeted = centralGen->GetComponent<Health>()->GetCurrent() < 3400.0f;
    Check(noFF && hitTx && retargeted, "World_TransmissionStationAndRetarget",
        "TX station blocks player friendly fire, takes enemy fire, and enemies retarget Generator on loss", stats);

    // Friendly AutoTurret grid rate degradation + minimap 250 m radar clamp.
    auto measureTurretShots = [&](float mult) -> int
    {
        SharedPtr<Scene> tScene = CreateFlatScene(context);
        AutoTurret::SetGridRateMultiplier(tScene, mult);
        auto tProg = MakeShared<Progression>(context);
        tProg->Reset();
        tProg->AddBankedCredits(500);
        TurretSocketDesc sDesc;
        sDesc.name_ = "GridSocket";
        Node* sNode = CreateAutoTurretSocket(tScene, sDesc, materials);
        auto* turret = sNode->GetComponent<AutoTurret>();
        ea::string msg;
        turret->TryInteract(*tProg, msg);

        EnemyDesc td;
        td.kind_ = EnemyKind::Heavy;
        td.health_ = 50000.0f;
        td.speed_ = 0.0f;
        td.sightRange_ = 0.0f;
        td.guardOnly_ = true;
        CreateEnemy(tScene, td, { Vector3(0.0f, 0.0f, 30.0f) }, nullptr, nullptr);

        FireTracker tracker(context, turret->GetHealth() ? turret->GetHealth()->GetNode() : nullptr);
        StepScene(tScene, 2.2f);
        return tracker.GetTotalShots();
    };
    const int shotsFull = measureTurretShots(1.0f);
    const int shotsHalf = measureTurretShots(0.50f);

    auto minimap = MakeShared<Minimap>(context);
    minimap->Start(scene, Vector3::ZERO, 1200.0f);
    minimap->SetVisible(true);
    minimap->UpdateMarker(Vector3::ZERO, 0.0f);
    minimap->SetRadarLimited(true, Vector3::ZERO, 250.0f);
    minimap->UpdateEnemies({
        EnemyMinimapDot{ Vector3(100.0f, 0.0f, 0.0f), false },
        EnemyMinimapDot{ Vector3(400.0f, 0.0f, 0.0f), false }
    });
    int visDots = 0;
    for (const auto& w : minimap->GetEnemyDotWidgets())
        if (w && w->IsVisible()) ++visDots;

    Check(shotsFull >= 8 && shotsHalf > 0 && shotsHalf < shotsFull && minimap->IsRadarLimited() && visDots == 1,
        "World_GridRateAndRadarClamp",
        "TX grid loss slows friendly AutoTurret cadence and clamps minimap enemy dots to 250m", stats);
}

void TestOutpostTwoLayerAndTurrets(Context* context, TestStats& stats)
{
    SharedPtr<Scene> scene = CreateFlatScene(context);
    auto* materials = context->GetSubsystem<MaterialLibrary>();
    auto progression = MakeShared<Progression>(context);
    progression->Reset();
    progression->Unlock(BlueprintId::HealingBeacon);
    progression->AddBankedCredits(500);

    Node* player = CreateTestPlayer(scene, Vector3(0.0f, 0.0f, -80.0f));
    auto* pc = player->GetComponent<PlayerController>();
    player->GetComponent<Health>()->SetInvulnerable(true);
    auto* repair = player->CreateComponent<RepairPack>();

    OutpostDesc desc;
    desc.name_ = "TwoLayerTest";
    desc.tier_ = 3;
    desc.category_ = RewardCategory::TurretBlueprint;
    desc.center_ = Vector3(0.0f, 0.0f, 80.0f);
    desc.outerPos_ = Vector3::ZERO;
    desc.outerHealth_ = 180.0f;
    desc.outerCredits_ = 90;
    desc.innerPos_ = Vector3(0.0f, 0.0f, 80.0f);
    desc.innerCredits_ = 350;
    desc.defenderCount_ = 2;
    desc.turretCount_ = 2;
    desc.hasOuter_ = true;

    Node* opNode = CreateOutpost(scene, desc, progression.Get(), materials, 0);
    auto* outpost = opNode->GetComponent<Outpost>();
    StepScene(scene, 0.05f);

    // 1. Outer layer: proximity does NOT clear; shooting breaks & drops credits; swept skim collects.
    pc->WarpTo(outpost->GetOuterPosition(), 0.0f);
    StepScene(scene, 1.5f);
    const bool noProxCapture = !outpost->IsOuterCleared();

    pc->WarpTo(Vector3(0.0f, 0.0f, -50.0f), 0.0f);
    StepScene(scene, 1.0f / 60.0f);
    if (Node* outerChild = opNode->GetChild("OutpostOuter", false))
        outerChild->GetComponent<Health>()->ApplyDamage(500.0f);
    StepScene(scene, 1.0f / 60.0f);

    // Teleport (>25m) skips pickup; fast skim (<=25m) collects as carried.
    pc->WarpTo(Vector3(0.0f, 0.0f, 50.0f), 0.0f);
    StepScene(scene, 1.0f / 60.0f);
    const bool tpGuarded = progression->GetCarriedCredits() == 0;
    pc->WarpTo(Vector3(0.0f, 0.0f, -8.0f), 0.0f);
    StepScene(scene, 1.0f / 60.0f);
    pc->WarpTo(Vector3(0.0f, 0.0f, 8.0f), 0.0f);
    StepScene(scene, 1.0f / 60.0f);
    Check(noProxCapture && outpost->IsOuterCleared() && tpGuarded && progression->GetCarriedCredits() == 90,
        "World_OutpostOuterShootAndSkim",
        "Outer cache requires weapon damage, guards against teleports, and collects via swept skim", stats);

    // 2. Hostile outpost turrets: Layer::Enemy, ignored by RepairPack/HealingBeacon.
    KillAllEnemies(scene);
    StepScene(scene, 0.05f);
    ea::vector<Node*> tNodes;
    scene->GetChildrenWithComponent(tNodes, AutoTurret::GetTypeStatic(), true);
    ea::vector<AutoTurret*> enemyTurrets;
    for (Node* tn : tNodes)
    {
        auto* t = tn ? tn->GetComponent<AutoTurret>() : nullptr;
        if (t && t->GetFaction() == TurretFaction::Enemy)
            enemyTurrets.push_back(t);
    }
    bool turretFactionOk = enemyTurrets.size() == 2;
    if (!enemyTurrets.empty() && enemyTurrets[0]->GetHealth())
    {
        enemyTurrets[0]->GetHealth()->ApplyDamage(100.0f);
        const float dmgHp = enemyTurrets[0]->GetHealth()->GetCurrent();
        const Vector3 tp = enemyTurrets[0]->GetNode()->GetWorldPosition();
        pc->WarpTo(tp + Vector3(0.0f, 0.0f, 3.0f), 0.0f);
        ea::string msg;
        Node* beacon = HealingBeacon::Deploy(scene, tp + Vector3(2.0f, 0.0f, 0.0f), *progression, msg);
        repair->SetRequested(true);
        StepScene(scene, 1.0f);
        if (Abs(enemyTurrets[0]->GetHealth()->GetCurrent() - dmgHp) > 1e-3f)
            turretFactionOk = false;
        if (auto* b = beacon ? beacon->GetComponent<HealingBeacon>() : nullptr)
            b->ForceDespawn();
    }
    Check(turretFactionOk, "World_OutpostEnemyTurretsIsolation",
        "Tier 3 outpost mounts 2 hostile turrets ignored by friendly RepairPack/HealingBeacon", stats);

    // 3. Inner tug-of-war control point (+4/s gain, 0/s contested, -8/s enemy drain, 100% flip + turret disable/rebuild).
    pc->WarpTo(Vector3(0.0f, 0.0f, 84.0f), 0.0f);
    StepScene(scene, 2.0f);
    const float gain2s = outpost->GetCaptureProgress();
    StepScene(scene, 1.0f); // ~12%

    EnemyDesc gd;
    gd.kind_ = EnemyKind::Rookie;
    gd.weapon_ = EnemyWeapon::Chaingun;
    gd.guardOnly_ = true;
    gd.speed_ = 0.0f;
    gd.sightRange_ = 0.0f;
    Node* guard = CreateEnemy(scene, gd, { Vector3(0.0f, 0.0f, 76.0f) }, nullptr, nullptr);
    guard->SetWorldPosition(Vector3(0.0f, 0.0f, 76.0f));

    const float preContest = outpost->GetCaptureProgress();
    StepScene(scene, 1.5f);
    const bool contestedPaused = Abs(outpost->GetCaptureProgress() - preContest) <= 0.1f;

    pc->WarpTo(Vector3(0.0f, 0.0f, 95.0f), 0.0f);
    const float preDrain = outpost->GetCaptureProgress();
    StepScene(scene, 1.0f);
    const float drain1s = preDrain - outpost->GetCaptureProgress();

    guard->GetComponent<Health>()->ApplyDamage(10000.0f);
    StepScene(scene, 0.05f);
    pc->WarpTo(Vector3(0.0f, 0.0f, 84.0f), 0.0f);
    for (int i = 0; i < 27 * 60 && !outpost->IsInnerCleared(); ++i)
    {
        if (i % 25 == 0)
            KillAllEnemies(scene);
        scene->Update(1.0f / 60.0f);
    }

    bool turretsOff = outpost->IsInnerCleared();
    for (AutoTurret* t : enemyTurrets)
        if (t->IsBuilt()) turretsOff = false;

    outpost->RestoreFromExpiry();
    StepScene(scene, 0.05f);
    tNodes.clear();
    scene->GetChildrenWithComponent(tNodes, AutoTurret::GetTypeStatic(), true);
    int rebuilt = 0;
    for (Node* tn : tNodes)
    {
        auto* t = tn ? tn->GetComponent<AutoTurret>() : nullptr;
        if (t && t->GetFaction() == TurretFaction::Enemy && t->IsBuilt())
            ++rebuilt;
    }

    Check(Abs(gain2s - 8.0f) <= 0.6f && contestedPaused && Abs(drain1s - 8.0f) <= 0.6f
        && turretsOff && rebuilt == 2,
        "World_OutpostControlPointAndTurretLifecycle",
        "Control point tug-of-war (+4/0/-8), 100% capture deactivation, and restore rebuild work", stats);

    // 4. WaveDirector live enemy counter ignores guardOnly_ garrison enemies and counts wave attackers.
    {
        SharedPtr<Scene> wScene = CreateFlatScene(context);
        Node* gen = CreateGenerator(wScene, "WaveGen", Vector3::ZERO, Vector3(4.0f, 4.0f, 4.0f), 1000.0f, nullptr);

        EnemyDesc garrison;
        garrison.kind_ = EnemyKind::Rookie;
        garrison.guardOnly_ = true;
        garrison.sightRange_ = 0.0f;
        CreateEnemy(wScene, garrison, { Vector3(80.0f, 0.0f, 80.0f) }, gen, nullptr);
        CreateEnemy(wScene, garrison, { Vector3(-80.0f, 0.0f, 80.0f) }, gen, nullptr);

        EnemyDesc waveAttacker;
        waveAttacker.kind_ = EnemyKind::Rookie;
        waveAttacker.guardOnly_ = false;
        waveAttacker.sightRange_ = 0.0f;
        CreateEnemy(wScene, waveAttacker, { Vector3(0.0f, 0.0f, 40.0f) }, gen, nullptr);

        WaveSchedule sched;
        WaveDesc wd;
        wd.at_ = 999.0f;
        SmallWaveDesc sw;
        sw.count_ = 1;
        wd.smallWaves_.push_back(sw);
        sched.waves_.push_back(wd);
        EnemyPath path;
        path.direction_ = "north";
        path.spawnCentre_ = Vector3(0.0f, 0.0f, 60.0f);
        path.spawnForward_ = Vector3(0.0f, 0.0f, -1.0f);
        path.route_ = { Vector3(0.0f, 0.0f, 40.0f), Vector3::ZERO };

        auto director = MakeShared<WaveDirector>(context);
        director->Setup(wScene, gen, { path }, sched);
        director->Update(0.2f);
        Check(director->GetLiveEnemies() == 1, "World_WaveCountExcludesGarrisons",
            "WaveDirector live enemy count excludes guardOnly outpost/stronghold garrisons", stats);
    }

    // 5. Friendly AutoTurret dismantle refunds 50% of invested credits and clears socket for rebuild.
    {
        SharedPtr<Scene> dScene = CreateFlatScene(context);
        auto dProg = MakeShared<Progression>(context);
        dProg->Reset();
        dProg->Unlock(BlueprintId::TurretFlak);
        dProg->AddBankedCredits(500); // 700 Cr total

        TurretSocketDesc sDesc;
        sDesc.name_ = "DismantleSocket";
        Node* sNode = CreateAutoTurretSocket(dScene, sDesc, materials);
        auto* turret = sNode ? sNode->GetComponent<AutoTurret>() : nullptr;
        ea::string msg;
        const bool built = turret && turret->TryInteract(*dProg, msg);   // Pulse T1 (-150 -> 550)
        const bool upgraded = turret && turret->TryInteract(*dProg, msg); // Pulse T2 (-200 -> 350)
        const int expectedRefund = (150 + 200) / 2; // 175
        const bool dismantled = turret && turret->TryDismantle(*dProg, msg);
        const bool clearedAndRefunded = dismantled && !turret->IsBuilt()
            && dProg->GetBankedCredits() == (350 + expectedRefund);
        dProg->SetSelectedTurret(TurretKind::Flak);
        const bool rebuiltFlak = turret && turret->TryInteract(*dProg, msg)
            && turret->IsBuilt() && turret->GetKind() == TurretKind::Flak;
        Check(built && upgraded && clearedAndRefunded && rebuiltFlak, "World_AutoTurretDismantle",
            "AutoTurret dismantle refunds 50% invested credits, clears socket, and allows rebuilding", stats);
    }

    // 6. Enemies (ranged and Swarmers) target and damage built friendly AutoTurrets even >160 m from Generator.
    {
        SharedPtr<Scene> aScene = CreateFlatScene(context, 800.0f);
        Node* farGen = CreateGenerator(aScene, "FarGen", Vector3(0.0f, 2.5f, -250.0f),
            Vector3(5.0f, 5.0f, 5.0f), 3400.0f, nullptr);
        auto aProg = MakeShared<Progression>(context);
        aProg->Reset();
        aProg->AddBankedCredits(500);

        TurretSocketDesc sDesc;
        sDesc.name_ = "PerimeterSocket";
        sDesc.position_ = Vector3(0.0f, 0.0f, 0.0f);
        Node* sNode = CreateAutoTurretSocket(aScene, sDesc, materials);
        auto* turret = sNode ? sNode->GetComponent<AutoTurret>() : nullptr;
        ea::string msg;
        turret->TryInteract(*aProg, msg);
        const float initialHp = turret->GetHealth()->GetCurrent();

        // Elite (Spinfusor) at 38 m engages and damages the turret.
        EnemyDesc eliteDesc;
        eliteDesc.kind_ = EnemyKind::Elite;
        eliteDesc.weapon_ = EnemyWeapon::Spinfusor;
        eliteDesc.health_ = 5000.0f;
        eliteDesc.speed_ = 0.0f;
        eliteDesc.strafeSpeed_ = 0.0f;
        eliteDesc.sightRange_ = 80.0f;
        Node* eliteNode = CreateEnemy(aScene, eliteDesc, { Vector3(0.0f, 0.0f, 38.0f) }, farGen, nullptr);
        StepScene(aScene, 3.0f);
        const float afterEliteHp = turret->GetHealth() ? turret->GetHealth()->GetCurrent() : 0.0f;
        const bool eliteDamaged = afterEliteHp < initialHp - 20.0f;
        if (eliteNode)
            eliteNode->Remove();

        // Swarmer starting 36 m away rushes into shotgun range (<=16 m) and damages the turret.
        EnemyDesc swarmerDesc;
        swarmerDesc.kind_ = EnemyKind::Swarmer;
        swarmerDesc.weapon_ = EnemyWeapon::Shotgun;
        swarmerDesc.health_ = 5000.0f;
        swarmerDesc.speed_ = 8.0f;
        swarmerDesc.sightRange_ = 60.0f;
        Node* swarmerNode = CreateEnemy(aScene, swarmerDesc, { Vector3(0.0f, 0.0f, 36.0f) }, farGen, nullptr);
        StepScene(aScene, 5.0f);
        const float afterSwarmerHp = turret->GetHealth() ? turret->GetHealth()->GetCurrent() : 0.0f;
        const float swarmerDist = swarmerNode ? swarmerNode->GetWorldPosition().Length() : 999.0f;
        const bool swarmerRushedAndDamaged = swarmerDist < 18.0f && afterSwarmerHp < afterEliteHp - 1.5f;
        Check(eliteDamaged && swarmerRushedAndDamaged, "World_EnemiesAttackFriendlyAutoTurret",
            "Ranged enemies and Swarmers engage and damage built friendly AutoTurrets regardless of Generator distance", stats);
    }
}

void TestLaunchPads(Context* context, TestStats& stats)
{
    SharedPtr<Scene> scene = CreateFlatScene(context, 800.0f);
    auto* materials = context->GetSubsystem<MaterialLibrary>();
    Node* player = CreateTestPlayer(scene, Vector3::ZERO);
    auto* pc = player->GetComponent<PlayerController>();
    auto scripted = MakeShared<ScriptedInputSource>(context);
    pc->SetInputSource(scripted);

    const Vector3 launchDir = Vector3(0.0f, 0.45f, 0.89f).Normalized();
    const float baseSpeed = 30.0f;
    const Vector3 expected = launchDir * baseSpeed;

    auto makePad = [&](const char* name, const Vector3& pos) -> LaunchPad*
    {
        LaunchPadDesc d;
        d.name_ = name;
        d.position_ = pos;
        d.direction_ = launchDir;
        d.speed_ = baseSpeed;
        d.tier_ = 1;
        d.radius_ = 2.6f;
        Node* n = CreateLaunchPad(scene, d, materials);
        return n ? n->GetComponent<LaunchPad>() : nullptr;
    };

    // Additive boost while skiing (preserves lateral + forward velocity) & airborne (adds vy + horiz).
    makePad("PadSki", Vector3(0.0f, 0.0f, 90.0f));
    pc->WarpTo(Vector3(0.0f, 0.0f, 87.1f), 0.0f);
    StepScene(scene, 0.05f);
    InputPhase skiPhase;
    skiPhase.duration_ = 5.0f;
    skiPhase.state_.ski_ = true;
    scripted->SetPhases({ skiPhase });
    pc->SetTestVelocity(Vector3(6.0f, 0.0f, 15.0f));
    bool skiBoosted = false;
    for (int i = 0; i < 30; ++i)
    {
        StepScene(scene, 1.0f / 60.0f);
        if (pc->GetVerticalVelocity() > 5.0f)
        {
            const Vector3 v = pc->GetModelVelocity();
            skiBoosted = v.x_ > 5.0f && v.z_ > 15.0f + expected.z_ - 2.0f
                && pc->GetVerticalVelocity() > expected.y_ - 1.5f;
            break;
        }
    }

    makePad("PadAir", Vector3(0.0f, 0.0f, 160.0f));
    scripted->SetPhases({});
    pc->WarpTo(Vector3(0.0f, 1.1f, 157.1f), 0.0f);
    StepScene(scene, 1.0f / 60.0f);
    pc->SetTestVelocity(Vector3(-4.0f, 6.0f, 12.0f));
    bool airBoosted = false;
    for (int i = 0; i < 30; ++i)
    {
        const float preVy = pc->GetVerticalVelocity();
        StepScene(scene, 1.0f / 60.0f);
        const float postVy = pc->GetVerticalVelocity();
        if (postVy > preVy + 5.0f)
        {
            const Vector3 v = pc->GetModelVelocity();
            airBoosted = v.x_ < -3.0f && v.z_ > 12.0f + expected.z_ - 2.0f && postVy > expected.y_ + 1.0f;
            break;
        }
    }

    // 0.50 s cooldown.
    makePad("PadCooldown", Vector3(0.0f, 0.0f, 230.0f));
    pc->WarpTo(Vector3(0.0f, 0.0f, 230.0f), 0.0f);
    StepScene(scene, 0.05f);
    const bool firstHit = pc->GetVerticalVelocity() > 8.0f;
    pc->WarpTo(Vector3(0.0f, 0.0f, 230.0f), 0.0f);
    StepScene(scene, 0.25f);
    const bool blocked = pc->GetModelSpeed() < 1.0f;
    StepScene(scene, 0.40f);
    const bool refired = pc->GetModelSpeed() > 15.0f;

    // [E] upgrade T1 -> T2 -> T3 -> Max.
    LaunchPad* pad = makePad("PadUpgrade", Vector3(0.0f, 0.0f, -60.0f));
    auto prog = MakeShared<Progression>(context);
    prog->Reset();
    prog->SpendCredits(Progression::StartingCredits);
    ea::string msg;
    const bool poorBlocked = !pad->TryInteract(*prog, msg);
    prog->AddBankedCredits(340);
    const bool up2 = pad->TryInteract(*prog, msg) && pad->GetTier() == 2 && pad->GetEffectiveSpeed() > baseSpeed;
    const bool up3 = pad->TryInteract(*prog, msg) && pad->GetTier() == 3 && pad->GetEffectiveSpeed() > baseSpeed * 1.4f;
    prog->AddBankedCredits(500);
    const bool capMax = !pad->TryInteract(*prog, msg) && pad->GetTier() == 3;

    Check(skiBoosted && airBoosted && firstHit && blocked && refired && poorBlocked && up2 && up3 && capMax,
        "World_LaunchPadBoostCooldownUpgrade",
        "LaunchPad stacks ski/air momentum, enforces cooldown, and upgrades T1->T2->T3->Max", stats);
}

void TestTerrainWavesAndFog(Context* context, TestStats& stats)
{
    auto* materials = context->GetSubsystem<MaterialLibrary>();

    LevelDesc defLevel;
    const bool defLoaded = defLevel.Load(context, "Levels/defense_base.json");
    bool waveOk = false;
    bool padsFlat = false;
    if (defLoaded && !defLevel.terrains_.empty())
    {
        TerrainDesc waveDesc = defLevel.terrains_[0];
        TerrainDesc flatDesc = waveDesc;
        flatDesc.waveAmplitude_ = 0.0f;

        SharedPtr<Scene> wScene = MakeShared<Scene>(context);
        wScene->CreateComponent<Octree>();
        wScene->CreateComponent<PhysicsWorld>();
        Node* wNode = BuildTerrain(context, wScene, waveDesc, nullptr);
        auto* wTerrain = wNode ? wNode->GetComponent<Terrain>() : nullptr;

        SharedPtr<Scene> fScene = MakeShared<Scene>(context);
        fScene->CreateComponent<Octree>();
        fScene->CreateComponent<PhysicsWorld>();
        Node* fNode = BuildTerrain(context, fScene, flatDesc, nullptr);
        auto* fTerrain = fNode ? fNode->GetComponent<Terrain>() : nullptr;

        float minD = 1e9f, maxD = -1e9f;
        if (wTerrain && fTerrain)
        {
            for (int iz = -2; iz <= 2; ++iz)
                for (int ix = -2; ix <= 2; ++ix)
                {
                    const Vector3 p(200.0f + (float)ix * 15.0f, 0.0f, -50.0f + (float)iz * 15.0f);
                    const float d = wTerrain->GetHeight(p) - fTerrain->GetHeight(p);
                    minD = Min(minD, d);
                    maxD = Max(maxD, d);
                }
        }
        waveOk = waveDesc.waveAmplitude_ > 0.0f && (maxD - minD) > 1.0f;

        padsFlat = wTerrain != nullptr && !waveDesc.pads_.empty();
        for (const TerrainPadDesc& pad : waveDesc.pads_)
        {
            const float h = wTerrain->GetHeight(Vector3(pad.centre_.x_, 0.0f, pad.centre_.y_));
            if (Abs(h - pad.height_) > 0.05f)
                padsFlat = false;
        }
    }

    // Distance fog inheritance + --no-fog override.
    SharedPtr<Scene> defScene = MakeShared<Scene>(context);
    defScene->CreateComponent<Octree>();
    defScene->CreateComponent<PhysicsWorld>();
    if (defLoaded && materials)
        BuildLevel(context, defScene, defLevel, *materials);
    Node* zNode = defScene->GetChild("Zone", false);
    auto* zone = zNode ? zNode->GetComponent<Zone>() : nullptr;
    const bool fogInherited = zone != nullptr
        && Abs(zone->GetFogStart() - Tuning::FogStart) < 1e-2f
        && Abs(zone->GetFogEnd() - Tuning::FogEnd) < 1e-2f;

    SceneNodeWatcher watcher(context);
    GameOptions opts;
    opts.level_ = "Levels/defense_base.json";
    opts.headless_ = true;
    opts.startInMenu_ = false;
    opts.noFog_ = true;
    SharedPtr<Game> game = MakeShared<Game>(context, opts);
    game->Start();
    Node* nfZoneNode = watcher.GetScene() ? watcher.GetScene()->GetChild("Zone", false) : nullptr;
    auto* nfZone = nfZoneNode ? nfZoneNode->GetComponent<Zone>() : nullptr;
    const bool noFogOk = nfZone != nullptr && nfZone->GetFogStart() >= 50000.0f;

    Check(waveOk && padsFlat && fogInherited && noFogOk, "World_TerrainWavesPadsAndFog",
        "Ocean-wave terrain varies outside flat pads, Zone inherits Tuning::Fog*, and --no-fog disables fog",
        stats);
}

// -----------------------------------------------------------------------------
// Domain: ui
// -----------------------------------------------------------------------------

void TestThirdPersonToggle(Context* context, TestStats& stats)
{
    SceneNodeWatcher watcher(context);
    GameOptions opts;
    opts.level_ = "Levels/_dev_sandbox.json";
    opts.headless_ = true;
    opts.startInMenu_ = false;

    SharedPtr<Game> game = MakeShared<Game>(context, opts);
    game->Start();
    Scene* scene = watcher.GetScene();
    Node* playerNode = scene ? scene->GetChild("Player", false) : nullptr;
    if (scene)
        StepScene(scene, 0.05f);
    Node* camNode = playerNode ? playerNode->GetChild("Camera", false) : nullptr;
    if (!Check(scene && playerNode && camNode, "Ui_ThirdPersonSetup",
            "Headless Game::Start creates Scene, Player, and Camera", stats))
        return;

    auto bodyEnabled = [](Node* player, bool expectOn) -> bool
    {
        Node* body = player ? player->GetChild("Body", false) : nullptr;
        if (!body)
            return !expectOn;
        ea::vector<Node*> nodes;
        body->GetChildren(nodes, true);
        nodes.push_back(body);
        int models = 0;
        for (Node* n : nodes)
        {
            if (n->IsEnabled() != expectOn)
                return false;
            for (const SharedPtr<Component>& c : n->GetComponents())
            {
                if (c && c->GetType() == StaticModel::GetTypeStatic())
                {
                    ++models;
                    if (c->IsEnabledEffective() != expectOn)
                        return false;
                }
            }
        }
        return models == 3;
    };

    auto pressZ = [&]()
    {
        VariantMap kd;
        kd[KeyDown::P_KEY] = KEY_Z;
        kd[KeyDown::P_SCANCODE] = SCANCODE_Z;
        kd[KeyDown::P_REPEAT] = false;
        watcher.SendEvent(E_KEYDOWN, kd);
        StepScene(scene, 1.0f / 60.0f);
    };

    const bool initOk = bodyEnabled(playerNode, false) && Abs(camNode->GetPosition().y_ - Tuning::PlayerEyeHeight) < 0.01f;
    pressZ();
    const bool thirdOk = bodyEnabled(playerNode, true) && camNode->GetPosition().z_ < -0.5f;
    pressZ();
    const bool backToFirstOk = bodyEnabled(playerNode, false)
        && Abs(camNode->GetPosition().y_ - Tuning::PlayerEyeHeight) < 0.01f;
    Check(initOk && thirdOk && backToFirstOk, "Ui_ThirdPersonToggleRecursive",
        "Z toggles Body and all child StaticModels on/off cleanly without leaving 1st-person overlay", stats);
}

void TestMinimapEnemyDots(Context* context, TestStats& stats)
{
    SharedPtr<Scene> scene = CreateFlatScene(context);
    auto minimap = MakeShared<Minimap>(context);
    minimap->Start(scene, Vector3::ZERO, 1000.0f);
    minimap->SetVisible(true);
    minimap->UpdateEnemies({
        EnemyMinimapDot{ Vector3(20.0f, 0.0f, 40.0f), false },
        EnemyMinimapDot{ Vector3(-50.0f, 0.0f, 80.0f), false },
        EnemyMinimapDot{ Vector3(90.0f, 0.0f, -30.0f), true },
    });

    const auto& widgets = minimap->GetEnemyDotWidgets();
    const bool sizesOk = widgets.size() >= 3
        && widgets[0]->IsVisible() && widgets[0]->GetSize() == IntVector2(6, 6)
        && widgets[1]->IsVisible() && widgets[1]->GetSize() == IntVector2(6, 6)
        && widgets[2]->IsVisible() && widgets[2]->GetSize() == IntVector2(3, 3);
    minimap->SetVisible(false);
    bool allHidden = true;
    for (const auto& w : widgets)
        if (w && w->IsVisible()) allHidden = false;

    Check(sizesOk && allHidden, "Ui_MinimapEnemyDots",
        "Minimap draws 6x6 standard dots, 3x3 swarmer dots, and hides all when closed", stats);
}

void TestMovementLabAndTuning(Context* context, TestStats& stats)
{
    // 1. Live MovementParams save/load roundtrip + runtime physics sync.
    {
        SharedPtr<Scene> scene = CreateFlatScene(context);
        Node* player = CreateTestPlayer(scene, Vector3(0.0f, 1.0f, 0.0f));
        auto* pc = player->GetComponent<PlayerController>();
        StepScene(scene, 0.05f);

        MovementParams custom = MovementParams::Defaults();
        custom.gravity_ = 28.0f;
        custom.jetpackAscentAccel_ = 42.0f;
        custom.walkSpeed_ = 9.5f;
        pc->SetMovementParams(custom);

        const ea::string tmpPath = "Cache/test_movement_tuning.json";
        const bool saved = custom.SaveToFile(context, tmpPath);
        MovementParams reloaded = MovementParams::Defaults();
        const bool loaded = reloaded.LoadFromFile(context, tmpPath);
        if (auto* fs = context->GetSubsystem<FileSystem>())
            fs->Delete(ea::string(NR_PROJECT_ROOT) + "/" + tmpPath);

        auto* physics = scene->GetComponent<PhysicsWorld>();
        const bool gravSynced = physics && Abs(physics->GetGravity().y_ + 28.0f) < 0.05f;
        const bool valuesOk = saved && loaded
            && Abs(reloaded.gravity_ - 28.0f) < 0.01f
            && Abs(reloaded.jetpackAscentAccel_ - 42.0f) < 0.01f
            && Abs(reloaded.walkSpeed_ - 9.5f) < 0.01f
            && Abs(pc->GetWalkSpeed() - 9.5f) < 0.05f
            && gravSynced;

        // Verify RandomizeSteps mutates parameters within bounds and guarantees net jetpack lift >= +4.0 m/s^2.
        MovementParams randomized = MovementParams::Defaults();
        bool anyChanged = false;
        bool liftSafe = true;
        for (int iter = 0; iter < 5; ++iter)
        {
            randomized.RandomizeSteps(3);
            if (randomized.jetpackAscentAccel_ < randomized.gravity_ + 3.99f)
                liftSafe = false;
            for (const MovementParamSpec& spec : GetMovementParamSpecs())
            {
                const float v = randomized.*(spec.field_);
                if (v < spec.minValue_ - 1e-3f || v > spec.maxValue_ + 1e-3f)
                    liftSafe = false;
                if (Abs(v - spec.defaultValue_) > 1e-4f)
                    anyChanged = true;
            }
        }
        // Verify every spec has a tooltip and ComputeDerived() produces accurate physical estimates.
        bool tooltipsAndDerivedOk = true;
        for (const MovementParamSpec& spec : GetMovementParamSpecs())
        {
            if (!spec.tooltip_ || spec.tooltip_[0] == '\0')
                tooltipsAndDerivedOk = false;
        }
        const MovementDerivedStats defDerived = MovementParams::Defaults().ComputeDerived();
        if (defDerived.maxClimbHeight_ < 50.0f || defDerived.maxClimbHeight_ > 120.0f
            || Abs(defDerived.burnSeconds_ - 5.0f) > 0.05f
            || defDerived.refuelSeconds_ < 7.0f
            || defDerived.glideTerminalSpeed_ < 200.0f
            || defDerived.jetFlyTerminalSpeed_ <= defDerived.glideTerminalSpeed_
            || defDerived.groundBrake40Meters_ <= 0.5f || defDerived.groundBrake40Meters_ > 15.0f)
            tooltipsAndDerivedOk = false;

        MovementParams zeroDrag = MovementParams::Defaults();
        zeroDrag.airDrag_ = 0.0f;
        zeroDrag.skiFriction_ = 0.0f;
        const MovementDerivedStats zeroDerived = zeroDrag.ComputeDerived();
        if (zeroDerived.glideTerminalSpeed_ != 0.0f || zeroDerived.ski30TerminalSpeed_ != 0.0f)
            tooltipsAndDerivedOk = false;

        Check(valuesOk && anyChanged && liftSafe && tooltipsAndDerivedOk, "Movement_LiveParamsSaveLoadAndSync",
            "MovementParams saves/reloads JSON, syncs live to physics, random-walks safely, and computes derived/tooltips", stats);
    }

    // 2. Hot landing braking with WASD held + uphill skiing stays smoothly grounded.
    {
        SharedPtr<Scene> scene = CreateFlatScene(context, 600.0f);
        Node* player = CreateTestPlayer(scene, Vector3(0.0f, 0.1f, 0.0f));
        auto* pc = player->GetComponent<PlayerController>();
        auto scripted = MakeShared<ScriptedInputSource>(context);
        pc->SetInputSource(scripted);
        StepScene(scene, 0.1f);

        // Hold W while landing hot at 35 m/s with Ski OFF: should brake cleanly toward WalkSpeed.
        InputPhase brakePhase;
        brakePhase.duration_ = 0.5f;
        brakePhase.state_.moveForward_ = 1.0f;
        brakePhase.state_.ski_ = false;
        scripted->SetPhases({ brakePhase });
        pc->SetTestVelocity(Vector3(0.0f, 0.0f, 35.0f));
        StepScene(scene, 0.5f);
        const float speedAfterBrake = pc->GetMeasuredHorizontalSpeed();

        // Build a 15-degree smooth ascending ramp and ski up it at 22 m/s: should stay grounded without popping airborne.
        SharedPtr<Scene> rampScene = CreateFlatScene(context, 600.0f);
        auto* materials = context->GetSubsystem<MaterialLibrary>();
        LevelDesc rampLevel;
        TrackDesc rampTrack;
        rampTrack.axis_ = TrackDesc::Axis::AlongZ;
        rampTrack.width_ = 40.0f;
        rampTrack.thickness_ = 4.0f;
        rampTrack.profile_ = { Vector2(-20.0f, 0.0f), Vector2(0.0f, 0.0f), Vector2(80.0f, 21.4f) };
        rampLevel.tracks_.push_back(rampTrack);
        BuildLevel(context, rampScene, rampLevel, *materials);

        Node* skier = CreateTestPlayer(rampScene, Vector3(0.0f, 0.2f, -10.0f));
        auto* spc = skier->GetComponent<PlayerController>();
        auto skiScript = MakeShared<ScriptedInputSource>(context);
        spc->SetInputSource(skiScript);
        StepScene(rampScene, 0.1f);

        InputPhase uphillPhase;
        uphillPhase.duration_ = 1.5f;
        uphillPhase.state_.ski_ = true;
        skiScript->SetPhases({ uphillPhase });
        spc->SetTestVelocity(Vector3(0.0f, 0.0f, 22.0f));
        int groundedSteps = 0;
        int totalSteps = 0;
        for (int i = 0; i < 60; ++i)
        {
            rampScene->Update(1.0f / 60.0f);
            if (spc->GetPosition().z_ > 2.0f)
            {
                ++totalSteps;
                if (spc->IsOnGround())
                    ++groundedSteps;
            }
        }
        const float climbedY = spc->GetPosition().y_;
        const bool uphillSmooth = totalSteps >= 20 && climbedY > 2.0f
            && (static_cast<float>(groundedSteps) / static_cast<float>(totalSteps)) >= 0.85f;
        Check(speedAfterBrake < 12.0f && uphillSmooth, "Movement_LandingBrakeAndUphillSkiSmooth",
            "Hot landing with WASD brakes crisply and uphill skiing climbs smoothly without popping airborne", stats);
    }

    // 3. Movement Perfection Lab level loads all 5 zones & 5 trials and verifies stop-on-mark completion.
    {
        SharedPtr<Scene> labScene = MakeShared<Scene>(context);
        labScene->CreateComponent<Octree>();
        auto* physics = labScene->CreateComponent<PhysicsWorld>();
        physics->SetInterpolation(false);
        physics->SetGravity(Vector3(0.0f, -Tuning::Gravity, 0.0f));

        auto* materials = context->GetSubsystem<MaterialLibrary>();
        LevelDesc labLevel;
        const bool loaded = labLevel.Load(context, "Levels/_dev_movement_lab.json");
        if (loaded)
            BuildLevel(context, labScene, labLevel, *materials);

        Node* player = CreateTestPlayer(labScene, labLevel.spawnPosition_);
        auto* pc = player->GetComponent<PlayerController>();
        auto lab = MakeShared<MovementLab>(context);
        lab->Start(labScene, labLevel, materials, false);
        StepScene(labScene, 0.05f);

        const bool countsOk = loaded && lab->GetZoneCount() == 6 && lab->GetTrialCount() == 6;
        const bool warpedZone6 = lab->TeleportToZone(5, pc); // Colosseum C<->D
        const bool warpedZone2 = lab->TeleportToZone(1, pc); // CleanHills -> Trial 0 (Precision Drop A->B)
        StepScene(labScene, 0.1f);
        lab->Update(0.1f, pc);

        // Moving too fast through Target B must NOT complete a requireStop checkpoint.
        pc->WarpTo(Vector3(0.0f, 4.5f, 540.0f), 0.0f);
        StepScene(labScene, 0.05f);
        pc->SetTestVelocity(Vector3(0.0f, 0.0f, 20.0f));
        StepScene(labScene, 2.0f / 60.0f);
        lab->Update(2.0f / 60.0f, pc);
        const bool rejectedFast = lab->GetCompletedCount(0) == 0 && lab->GetActiveTrialIndex() == 0;

        // Stopping cleanly on Target B completes the trial and records best time.
        pc->WarpTo(Vector3(0.0f, 4.5f, 540.0f), 0.0f);
        StepScene(labScene, 0.45f);
        lab->Update(0.45f, pc);
        const bool finishedStopped = lab->GetCompletedCount(0) == 1 && lab->GetBestTime(0) > 0.0f;

        Check(countsOk && warpedZone6 && warpedZone2 && rejectedFast && finishedStopped, "Movement_PerfectionLabZonesAndTrials",
            "Movement Perfection Lab loads 6 zones/6 trials (incl. 4x Castle & Colosseum), rejects fast pass, completes on stop", stats);
    }
}

struct TestSuiteEntry
{
    const char* domain_;
    const char* name_;
    void (*fn_)(Context*, TestStats&);
};

const TestSuiteEntry kSuites[] = {
    { "progression", "RecallAndCarriedLoot",        &TestRecallAndCarriedLoot },
    { "progression", "WeaponDropRefillAndSwap",     &TestWeaponDropRefillAndSwap },
    { "progression", "ArmorClassesAndRepair",       &TestArmorClassesAndRepair },
    { "combat",      "ZoomAndWeaponSpreadBloom",    &TestZoomAndWeaponSpreadBloom },
    { "combat",      "EnemyRangedBehaviorAndBurst", &TestEnemyRangedBehaviorAndBurst },
    { "combat",      "EnemyGeneratorStandoff",      &TestEnemyGeneratorStandoff },
    { "combat",      "SwarmerUnit",                 &TestSwarmerUnit },
    { "world",       "TransmissionGridAndRadar",    &TestTransmissionGridAndRadar },
    { "world",       "OutpostTwoLayerAndTurrets",   &TestOutpostTwoLayerAndTurrets },
    { "world",       "LaunchPads",                  &TestLaunchPads },
    { "world",       "TerrainWavesAndFog",          &TestTerrainWavesAndFog },
    { "movement",    "MovementLabAndTuning",        &TestMovementLabAndTuning },
    { "ui",          "ThirdPersonToggle",           &TestThirdPersonToggle },
    { "ui",          "MinimapEnemyDots",            &TestMinimapEnemyDots },
};

} // namespace

int RunSelfTests(Context* context, const ea::string& filter)
{
    EnsureEnvironment(context);

    ea::string needle = filter;
    needle.make_lower();

    TestStats stats;
    int suitesRun = 0;
    for (const TestSuiteEntry& entry : kSuites)
    {
        if (!needle.empty())
        {
            ea::string dom(entry.domain_);
            ea::string name(entry.name_);
            dom.make_lower();
            name.make_lower();
            if (!dom.contains(needle) && !name.contains(needle))
                continue;
        }
        ++suitesRun;
        entry.fn_(context, stats);
    }

    if (suitesRun == 0)
    {
        std::printf("[self-test] FAIL: no test suites matched filter '%s'\n", filter.c_str());
        return 1;
    }

    if (stats.failed_ == 0)
    {
        std::printf("[self-test] PASSED %d/%d checks across %d suite(s)\n",
            stats.passed_, stats.passed_, suitesRun);
        return 0;
    }

    std::printf("[self-test] FAILED %d/%d checks across %d suite(s)\n",
        stats.failed_, stats.passed_ + stats.failed_, suitesRun);
    return 1;
}

}
