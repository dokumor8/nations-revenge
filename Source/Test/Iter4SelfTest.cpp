#include "Test/Iter4SelfTest.h"

#include <cmath>
#include <cstdio>

#include <EASTL/vector.h>

#include <Urho3D/Core/Context.h>
#include <Urho3D/Core/Object.h>
#include <Urho3D/Graphics/Octree.h>
#include <Urho3D/Graphics/StaticModel.h>
#include <Urho3D/Graphics/Terrain.h>
#include <Urho3D/Input/Input.h>
#include <Urho3D/Input/InputEvents.h>
#include <Urho3D/Math/MathDefs.h>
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
#include "Movement/PlayerController.h"
#include "Ui/Minimap.h"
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
    EnsureRegistered<HealingBeacon>(context);
    EnsureRegistered<CreditPickup>(context);
    EnsureRegistered<CarriedLootDrop>(context);
    EnsureRegistered<Outpost>(context);

    if (!context->GetSubsystem<MaterialLibrary>())
        context->RegisterSubsystem(MakeShared<MaterialLibrary>(context));
    if (!context->GetSubsystem<SoundManager>())
        context->RegisterSubsystem(MakeShared<SoundManager>(context));
}

SharedPtr<Scene> CreateFlatScene(Context* context, float floorSize = 400.0f)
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

class FireCounter : public Object
{
    URHO3D_OBJECT(FireCounter, Object);

public:
    explicit FireCounter(Context* context, Node* watchedOwner)
        : Object(context)
        , watchedOwner_(watchedOwner)
    {
        SubscribeToEvent(E_WEAPON_FIRED, URHO3D_HANDLER(FireCounter, HandleWeaponFired));
    }

    int GetShots() const { return shots_; }

private:
    void HandleWeaponFired(StringHash eventType, VariantMap& eventData)
    {
        using namespace WeaponFired;
        Node* owner = static_cast<Node*>(eventData[P_NODE].GetPtr());
        if (owner == watchedOwner_.Get())
            ++shots_;
    }

    WeakPtr<Node> watchedOwner_;
    int shots_{0};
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

void TestIter4OceanWaveTerrain(Context* context, int& failures)
{
    LevelDesc defLevel;
    const bool defLoaded = defLevel.Load(context, "Levels/defense_base.json");
    const bool schemaOk = defLoaded
        && !defLevel.terrains_.empty()
        && defLevel.terrains_[0].waveAmplitude_ > 0.0f
        && Abs(defLevel.terrains_[0].waveWavelength_ - 46.0f) < 1e-3f;
    Check(schemaOk, "Iter4_TerrainWaveSchema",
        "defense_base.json loads positive waveAmplitude and 46m waveWavelength", failures);

    if (defLoaded && !defLevel.terrains_.empty())
    {
        TerrainDesc waveDesc = defLevel.terrains_[0];
        TerrainDesc flatDesc = waveDesc;
        flatDesc.waveAmplitude_ = 0.0f;

        SharedPtr<Scene> waveScene = MakeShared<Scene>(context);
        waveScene->CreateComponent<Octree>();
        waveScene->CreateComponent<PhysicsWorld>();
        Node* waveNode = BuildTerrain(context, waveScene, waveDesc, nullptr);
        auto* waveTerrain = waveNode ? waveNode->GetComponent<Terrain>() : nullptr;

        SharedPtr<Scene> flatScene = MakeShared<Scene>(context);
        flatScene->CreateComponent<Octree>();
        flatScene->CreateComponent<PhysicsWorld>();
        Node* flatNode = BuildTerrain(context, flatScene, flatDesc, nullptr);
        auto* flatTerrain = flatNode ? flatNode->GetComponent<Terrain>() : nullptr;

        // Sample open terrain at (200, -50) +/- 40 m (outside all pads and roadbeds).
        float minDelta = 1e9f;
        float maxDelta = -1e9f;
        double sumDelta = 0.0;
        double sumDeltaSq = 0.0;
        int count = 0;
        if (waveTerrain && flatTerrain)
        {
            for (int iz = -2; iz <= 2; ++iz)
            {
                for (int ix = -2; ix <= 2; ++ix)
                {
                    const Vector3 p(200.0f + (float)ix * 15.0f, 0.0f, -50.0f + (float)iz * 15.0f);
                    const float d = waveTerrain->GetHeight(p) - flatTerrain->GetHeight(p);
                    minDelta = Min(minDelta, d);
                    maxDelta = Max(maxDelta, d);
                    sumDelta += d;
                    sumDeltaSq += (double)d * (double)d;
                    ++count;
                }
            }
        }
        const double mean = count > 0 ? sumDelta / count : 0.0;
        const double var = count > 0 ? (sumDeltaSq / count - mean * mean) : 0.0;
        Check(count == 25 && (maxDelta - minDelta) > 1.0f && var > 0.1,
            "Iter4_OceanWaveOpenTerrainVariance",
            "Ocean-wave terrain produces non-zero height variance in open non-pad/non-road terrain",
            failures);

        // Verify flat pad height inside every configured pad (including TX-SW, TX-SE, and 5 outposts).
        bool allPadsFlat = waveTerrain != nullptr && waveDesc.pads_.size() >= 9;
        for (const TerrainPadDesc& pad : waveDesc.pads_)
        {
            const float halfInnerX = Max(0.0f, pad.size_.x_ * 0.5f - 6.0f);
            const float halfInnerZ = Max(0.0f, pad.size_.y_ * 0.5f - 6.0f);
            const Vector2 offsets[5] = {
                Vector2::ZERO,
                Vector2(-halfInnerX * 0.6f, 0.0f),
                Vector2(halfInnerX * 0.6f, 0.0f),
                Vector2(0.0f, -halfInnerZ * 0.6f),
                Vector2(0.0f, halfInnerZ * 0.6f),
            };
            for (const Vector2& off : offsets)
            {
                const float h = waveTerrain->GetHeight(Vector3(pad.centre_.x_ + off.x_, 0.0f, pad.centre_.y_ + off.y_));
                if (Abs(h - pad.height_) > 0.05f)
                    allPadsFlat = false;
            }
        }
        Check(allPadsFlat, "Iter4_PadsStayFlat",
            "All pads (Home Base, Stronghold, TX-SW/TX-SE, and 5 elevated outpost pads) stay flat with 0 wave",
            failures);
    }

    LevelDesc sandbox;
    const bool sbLoaded = sandbox.Load(context, "Levels/_dev_sandbox.json");
    bool sbZeroWave = sbLoaded && !sandbox.terrains_.empty();
    for (const TerrainDesc& td : sandbox.terrains_)
    {
        if (td.waveAmplitude_ != 0.0f)
            sbZeroWave = false;
    }
    Check(sbZeroWave, "Iter4_SandboxZeroWave",
        "_dev_sandbox.json terrains keep waveAmplitude_ == 0.0f", failures);
}

void TestIter4ZoomAndChaingunSpread(Context* context, int& failures)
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
    const float zoomedYaw = pc->GetYaw();
    const float zoomedPitch = pc->GetPitch();

    const bool zoomScaleOk = unzoomedYaw > 1.0f && unzoomedPitch > 0.5f
        && Abs(zoomedYaw - unzoomedYaw * Tuning::ZoomSensitivityScale) < 1e-2f
        && Abs(zoomedPitch - unzoomedPitch * Tuning::ZoomSensitivityScale) < 1e-2f;
    Check(zoomScaleOk, "Iter4_ZoomSensitivityScale",
        "PlayerController::SetZoomed(true) scales look yaw/pitch by Tuning::ZoomSensitivityScale (0.42)",
        failures);

    // Chaingun (0.9 deg base -> 5.4 deg max bloom) vs Spinfusor (0.0 deg) directional spread in ProjectileWeapon.
    Node* shooter = scene->CreateChild("Shooter");
    shooter->SetWorldPosition(Vector3(0.0f, 2.0f, 0.0f));
    auto collectDirections = [&](const WeaponDesc& desc, int count) -> ea::vector<Vector3>
    {
        ea::vector<Vector3> dirs;
        auto wep = MakeShared<ProjectileWeapon>(context, desc);
        WeaponContext wctx;
        wctx.origin_ = Vector3(0.0f, 2.0f, 0.0f);
        wctx.direction_ = Vector3::FORWARD;
        wctx.hitMask_ = Layer::World | Layer::Enemy;
        wctx.owner_ = shooter;

        for (int i = 0; i < count; ++i)
        {
            wep->Update(desc.fireInterval_ + 0.05f);
            if (wep->TryFire(wctx))
            {
                ea::vector<Node*> projs;
                for (const SharedPtr<Node>& child : scene->GetChildren())
                {
                    if (child && child->GetName() == "Projectile")
                        projs.push_back(child.Get());
                }
                for (Node* pNode : projs)
                {
                    if (auto* rb = pNode ? pNode->GetComponent<RigidBody>() : nullptr)
                    {
                        const Vector3 v = rb->GetLinearVelocity();
                        if (v.LengthSquared() > 1e-4f)
                            dirs.push_back(v.Normalized());
                    }
                    pNode->Remove();
                }
            }
        }
        return dirs;
    };

    const WeaponDesc cgDesc = CombatTuning::Chaingun();
    const ea::vector<Vector3> cgDirs = collectDirections(cgDesc, 16);
    float maxCgSpread = 0.0f;
    for (unsigned i = 1; i < cgDirs.size(); ++i)
        maxCgSpread = Max(maxCgSpread, (cgDirs[i] - cgDirs[0]).Length());

    const WeaponDesc sfDesc = CombatTuning::Spinfusor();
    const ea::vector<Vector3> sfDirs = collectDirections(sfDesc, 6);
    float maxSfDev = 0.0f;
    for (const Vector3& d : sfDirs)
        maxSfDev = Max(maxSfDev, (d - Vector3::FORWARD).Length());

    const bool spreadOk = Abs(cgDesc.spreadDegrees_ - 0.9f) < 1e-4f
        && Abs(cgDesc.maxSpreadDegrees_ - 5.4f) < 1e-4f
        && sfDesc.spreadDegrees_ == 0.0f
        && cgDirs.size() >= 12
        && maxCgSpread > 0.01f
        && sfDirs.size() == 6
        && maxSfDev < 1e-4f;
    Check(spreadOk, "Iter4_ChaingunVsSpinfusorSpread",
        "ProjectileWeapon applies dynamic spread (0.9..5.4 deg) on Chaingun while keeping Spinfusor 0.0 deg",
        failures);
}

void TestIter4TransmissionStationsAndGrid(Context* context, int& failures)
{
    SharedPtr<Scene> scene = CreateFlatScene(context);
    auto* materials = context->GetSubsystem<MaterialLibrary>();

    Node* centralGen = CreateGenerator(scene, "Generator", Vector3(20.0f, 2.75f, 0.0f),
        Vector3(5.5f, 5.5f, 5.5f), 3400.0f, materials ? materials->Get("structure") : nullptr);
    Node* txSW = CreateTransmissionStation(scene, "TX-SW", Vector3(-20.0f, 0.0f, 0.0f), 6000.0f, materials);
    auto* txStruct = txSW->GetComponent<Structure>();
    auto* txHealth = txSW->GetComponent<Health>();
    auto* txBody = txSW->GetComponent<RigidBody>();

    const bool txMetaOk = txStruct && txHealth && txBody
        && txStruct->GetRole() == StructureRole::TransmissionStation
        && !txStruct->IsCritical()
        && txStruct->IsFriendly()
        && txBody->GetCollisionLayer() == Layer::Player;
    Check(txMetaOk, "Iter4_TransmissionStationMetaAndLayer",
        "TransmissionStation uses Layer::Player, SetCritical(false), SetFriendly(true)",
        failures);

    // Verify player HitscanWeapon (Layer::World | Layer::Enemy) passes cleanly through TX-SW.
    Node* player = CreateTestPlayer(scene, Vector3(-20.0f, 0.0f, -15.0f));
    auto laser = MakeShared<HitscanWeapon>(context, CombatTuning::LaserRifle());
    WeaponContext pCtx;
    pCtx.origin_ = Vector3(-20.0f, 5.0f, -15.0f);
    pCtx.direction_ = (txStruct->GetAimPosition() - pCtx.origin_).Normalized();
    pCtx.hitMask_ = Layer::World | Layer::Enemy;
    pCtx.owner_ = player;
    laser->TryFire(pCtx);
    const bool noFriendlyFire = Abs(txHealth->GetCurrent() - 6000.0f) < 1e-3f;
    Check(noFriendlyFire, "Iter4_PlayerNoFriendlyFireTX",
        "Player shot on Layer::World|Layer::Enemy passes through TX-SW without damaging it",
        failures);

    // Enemy shoots TX-SW and retargets central Generator when TX-SW is destroyed.
    EnemyDesc eDesc;
    eDesc.kind_ = EnemyKind::Rookie;
    eDesc.weapon_ = EnemyWeapon::Chaingun;
    eDesc.sightRange_ = 0.0f; // focus purely on objective
    Node* attacker = CreateEnemy(scene, eDesc, { Vector3(-20.0f, 0.0f, 8.0f) }, txSW, nullptr);
    attacker->SetWorldPosition(Vector3(-20.0f, 0.0f, 14.0f));
    attacker->GetComponent<Enemy>()->SetFallbackGenerator(centralGen);

    StepScene(scene, 3.0f);
    const bool enemyHitTx = txHealth->GetCurrent() < 6000.0f;

    txHealth->ApplyDamage(10000.0f);
    StepScene(scene, 10.0f);
    auto* genHealth = centralGen->GetComponent<Health>();
    const bool retargetedGen = genHealth && genHealth->GetCurrent() < 3400.0f;
    Check(enemyHitTx && retargetedGen, "Iter4_EnemyDamagesTxAndRetargetsGenerator",
        "Enemy damages TX-SW and retargets fallbackGenerator_ after TX-SW is destroyed",
        failures);

    // Friendly AutoTurret grid rate multiplier (1.0 vs 0.75 vs 0.50).
    auto measureTurretShots = [&](float mult) -> int
    {
        AutoTurret::SetGridRateMultiplier(mult);
        SharedPtr<Scene> tScene = CreateFlatScene(context);
        auto tProg = MakeShared<Progression>(context);
        tProg->Reset();
        tProg->AddBankedCredits(500);

        TurretSocketDesc sDesc;
        sDesc.name_ = "GridTestSocket";
        sDesc.position_ = Vector3::ZERO;
        sDesc.yaw_ = 0.0f;
        Node* sNode = CreateAutoTurretSocket(tScene, sDesc, materials);
        auto* turret = sNode->GetComponent<AutoTurret>();
        ea::string msg;
        turret->TryInteract(*tProg, msg);

        EnemyDesc targetDesc;
        targetDesc.kind_ = EnemyKind::Heavy;
        targetDesc.health_ = 50000.0f;
        targetDesc.speed_ = 0.0f;
        targetDesc.sightRange_ = 0.0f;
        targetDesc.guardOnly_ = true;
        CreateEnemy(tScene, targetDesc, { Vector3(0.0f, 0.0f, 30.0f) }, nullptr, nullptr);

        FireCounter counter(context, turret->GetHealth() ? turret->GetHealth()->GetNode() : nullptr);
        StepScene(tScene, 2.2f);
        return counter.GetShots();
    };

    const int shotsFull = measureTurretShots(1.0f);
    AutoTurret::SetGridRateMultiplier(0.75f);
    const bool mult75Stored = Abs(AutoTurret::GetGridRateMultiplier() - 0.75f) < 1e-4f;
    const int shotsHalf = measureTurretShots(0.50f);
    AutoTurret::SetGridRateMultiplier(1.0f);

    Check(mult75Stored && shotsFull >= 8 && shotsHalf > 0 && shotsHalf < shotsFull,
        "Iter4_TurretGridRatePenalty",
        "AutoTurret::SetGridRateMultiplier(0.75/0.50) slows friendly turret cadence cleanly",
        failures);

    // Minimap radar range clamp (250 m) when 0/2 TX stations remain.
    auto minimap = MakeShared<Minimap>(context);
    minimap->Start(scene, Vector3::ZERO, 1200.0f);
    minimap->SetVisible(true);
    minimap->UpdateMarker(Vector3::ZERO, 0.0f);
    minimap->SetRadarLimited(true, Vector3::ZERO, 250.0f);

    ea::vector<EnemyMinimapDot> dots;
    dots.push_back(EnemyMinimapDot{ Vector3(100.0f, 0.0f, 0.0f), false });
    dots.push_back(EnemyMinimapDot{ Vector3(400.0f, 0.0f, 0.0f), false });
    minimap->UpdateEnemies(dots);

    int visDots = 0;
    for (const auto& w : minimap->GetEnemyDotWidgets())
    {
        if (w && w->IsVisible())
            ++visDots;
    }
    Check(minimap->IsRadarLimited() && visDots == 1, "Iter4_MinimapRadarClamp250m",
        "Minimap::SetRadarLimited(true, ..., 250m) hides enemy dots outside 250 m",
        failures);

    // Verify defense_base.json wave target split (tx_sw / tx_se) and 2 TX stations.
    LevelDesc defLevel;
    bool txLevelOk = defLevel.Load(context, "Levels/defense_base.json")
        && defLevel.transmissionStations_.size() == 2;
    bool hasTxSw = false;
    bool hasTxSe = false;
    for (const WaveDesc& w : defLevel.waves_.waves_)
    {
        for (const SmallWaveDesc& sw : w.smallWaves_)
        {
            if (sw.target_ == "tx_sw")
                hasTxSw = true;
            else if (sw.target_ == "tx_se")
                hasTxSe = true;
        }
    }
    Check(txLevelOk && hasTxSw && hasTxSe, "Iter4_DefenseBaseWaveTargetSplit",
        "defense_base.json defines 2 TX stations and dedicated tx_sw / tx_se wave squads",
        failures);
}

void TestIter4OutpostTurretsAndFactions(Context* context, int& failures)
{
    SharedPtr<Scene> scene = CreateFlatScene(context);
    auto* materials = context->GetSubsystem<MaterialLibrary>();
    auto progression = MakeShared<Progression>(context);
    progression->Reset();
    progression->Unlock(BlueprintId::HealingBeacon);
    progression->AddBankedCredits(500);

    Node* player = CreateTestPlayer(scene, Vector3(0.0f, 0.0f, -80.0f));
    player->GetComponent<Health>()->SetInvulnerable(true);
    auto* repair = player->CreateComponent<RepairPack>();
    repair->SetRepairMultiplier(1.0f);

    OutpostDesc desc;
    desc.name_ = "TurretOutpost";
    desc.tier_ = 3;
    desc.category_ = RewardCategory::TurretBlueprint;
    desc.center_ = Vector3::ZERO;
    desc.outerPos_ = Vector3(0.0f, 0.0f, -45.0f);
    desc.innerPos_ = Vector3::ZERO;
    desc.innerCredits_ = 550;
    desc.defenderCount_ = 1;
    desc.turretCount_ = 2;
    desc.hasOuter_ = false;

    Node* opNode = CreateOutpost(scene, desc, progression.Get(), materials, 0);
    auto* outpost = opNode->GetComponent<Outpost>();
    StepScene(scene, 0.05f);

    ea::vector<Node*> turretNodes;
    scene->GetChildrenWithComponent(turretNodes, AutoTurret::GetTypeStatic(), true);
    ea::vector<AutoTurret*> enemyTurrets;
    bool allEnemyLayer = true;
    for (Node* tn : turretNodes)
    {
        auto* t = tn ? tn->GetComponent<AutoTurret>() : nullptr;
        if (!t)
            continue;
        if (t->GetFaction() == TurretFaction::Enemy)
        {
            enemyTurrets.push_back(t);
            Node* headNode = t->GetHealth() ? t->GetHealth()->GetNode() : nullptr;
            auto* rb = headNode ? headNode->GetComponent<RigidBody>() : nullptr;
            if (!t->IsBuilt() || !rb || rb->GetCollisionLayer() != Layer::Enemy)
                allEnemyLayer = false;
        }
    }

    ea::string interactMsg;
    const bool spawnOk = enemyTurrets.size() == 2 && allEnemyLayer
        && !enemyTurrets[0]->TryInteract(*progression, interactMsg)
        && enemyTurrets[0]->GetPromptText(*progression).empty();
    Check(spawnOk, "Iter4_OutpostEnemyTurretsSpawnAndLayer",
        "Outpost with turretCount=2 spawns 2 built TurretFaction::Enemy turrets on Layer::Enemy",
        failures);

    // Clear outpost defenders and spawn a test Rookie near enemy turret #0 to verify Enemy::FindFriendlyTarget
    // ignores enemy turrets, and RepairPack / HealingBeacon do NOT heal damaged enemy turrets.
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

    AutoTurret* targetTurret = enemyTurrets.empty() ? nullptr : enemyTurrets[0];
    if (targetTurret && targetTurret->GetHealth())
        targetTurret->GetHealth()->ApplyDamage(100.0f);
    const float damagedHp = targetTurret && targetTurret->GetHealth() ? targetTurret->GetHealth()->GetCurrent() : 0.0f;

    const Vector3 tPos = targetTurret ? targetTurret->GetNode()->GetWorldPosition() : Vector3::ZERO;
    EnemyDesc observerDesc;
    observerDesc.kind_ = EnemyKind::Rookie;
    observerDesc.weapon_ = EnemyWeapon::Chaingun;
    observerDesc.guardOnly_ = true;
    observerDesc.sightRange_ = 60.0f;
    Node* observer = CreateEnemy(scene, observerDesc, { tPos + Vector3(0.0f, 0.0f, 20.0f) }, nullptr, nullptr);
    FireCounter observerCounter(context, observer);

    // Player is far away (-150 m) so only the enemy turret is inside observer's sightRange_.
    player->GetComponent<PlayerController>()->WarpTo(Vector3(0.0f, 0.0f, -150.0f), 0.0f);
    StepScene(scene, 1.2f);
    const bool enemyIgnoredEnemyTurret = observerCounter.GetShots() == 0;

    // Kill observer, then deploy HealingBeacon + trigger RepairPack right beside damaged enemy turret.
    observer->GetComponent<Health>()->ApplyDamage(10000.0f);
    StepScene(scene, 0.05f);

    player->GetComponent<PlayerController>()->WarpTo(tPos + Vector3(0.0f, 0.0f, 3.0f), 0.0f);
    ea::string beaconMsg;
    Node* beaconNode = HealingBeacon::Deploy(scene, tPos + Vector3(2.0f, 0.0f, 0.0f), *progression, beaconMsg);
    repair->SetRequested(true);
    StepScene(scene, 1.5f);
    const float hpAfterHeal = targetTurret && targetTurret->GetHealth() ? targetTurret->GetHealth()->GetCurrent() : -1.0f;
    const bool notHealed = beaconNode != nullptr && Abs(hpAfterHeal - damagedHp) < 1e-3f;
    if (auto* beacon = beaconNode ? beaconNode->GetComponent<HealingBeacon>() : nullptr)
        beacon->ForceDespawn();

    Check(enemyIgnoredEnemyTurret && notHealed, "Iter4_EnemyTurretFactionIsolation",
        "Enemy::FindFriendlyTarget, RepairPack, and HealingBeacon all ignore TurretFaction::Enemy turrets",
        failures);

    // Capture outpost to 100% -> enemy turrets deactivate.
    player->GetComponent<PlayerController>()->WarpTo(Vector3(0.0f, 0.0f, 4.0f), 0.0f);
    for (int i = 0; i < 27 * 60 && !outpost->IsInnerCleared(); ++i)
    {
        if (i % 20 == 0)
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
        scene->Update(1.0f / 60.0f);
    }

    bool allDeactivated = outpost->IsInnerCleared();
    for (AutoTurret* t : enemyTurrets)
    {
        if (t->IsBuilt())
            allDeactivated = false;
    }
    Check(allDeactivated, "Iter4_OutpostTurretsDeactivateOnCapture",
        "Completing inner outpost capture deactivates surviving enemy outpost turrets",
        failures);

    // RestoreFromExpiry rebuilds enemy turrets at full HP.
    outpost->RestoreFromExpiry();
    StepScene(scene, 0.05f);

    turretNodes.clear();
    scene->GetChildrenWithComponent(turretNodes, AutoTurret::GetTypeStatic(), true);
    int rebuiltBuiltCount = 0;
    for (Node* tn : turretNodes)
    {
        auto* t = tn ? tn->GetComponent<AutoTurret>() : nullptr;
        if (t && t->GetFaction() == TurretFaction::Enemy && t->IsBuilt()
            && t->GetHealth() && t->GetHealth()->GetFraction() >= 0.999f)
        {
            ++rebuiltBuiltCount;
        }
    }
    Check(rebuiltBuiltCount == 2, "Iter4_OutpostTurretsRebuiltOnRestore",
        "Outpost::RestoreFromExpiry() rebuilds enemy outpost turrets at full HP",
        failures);
}

void TestIter4ArmorClasses(Context* context, int& failures)
{
    const ArmorStats& pf = Loadout::GetArmorStats(ArmorClass::Pathfinder);
    const ArmorStats& as = Loadout::GetArmorStats(ArmorClass::Assault);
    const ArmorStats& en = Loadout::GetArmorStats(ArmorClass::Engineer);

    const bool statsOk = pf.name_ == "Pathfinder" && Abs(pf.maxHealth_ - 160.0f) < 1e-3f
        && Abs(pf.walkSpeedScale_ - 1.15f) < 1e-3f && Abs(pf.energyScale_ - 1.15f) < 1e-3f
        && Abs(pf.energyRegenScale_ - 1.20f) < 1e-3f && Abs(pf.repairRateScale_ - 1.00f) < 1e-3f
        && as.name_ == "Assault" && Abs(as.maxHealth_ - 200.0f) < 1e-3f
        && Abs(as.walkSpeedScale_ - 1.00f) < 1e-3f && Abs(as.energyScale_ - 1.00f) < 1e-3f
        && Abs(as.energyRegenScale_ - 1.00f) < 1e-3f && Abs(as.repairRateScale_ - 1.00f) < 1e-3f
        && en.name_ == "Engineer" && Abs(en.maxHealth_ - 300.0f) < 1e-3f
        && Abs(en.walkSpeedScale_ - 0.92f) < 1e-3f && Abs(en.energyScale_ - 1.05f) < 1e-3f
        && Abs(en.energyRegenScale_ - 0.90f) < 1e-3f && Abs(en.repairRateScale_ - 1.50f) < 1e-3f;

    Loadout lo;
    const bool presetsOk = Loadout::FromPreset("pathfinder", lo) && lo.armor_ == ArmorClass::Pathfinder
        && Loadout::FromPreset("assault", lo) && lo.armor_ == ArmorClass::Assault
        && Loadout::FromPreset("engineer", lo) && lo.armor_ == ArmorClass::Engineer
        && Loadout::FromPreset("light-raider", lo) && lo.armor_ == ArmorClass::Pathfinder
        && Loadout::FromPreset("medium-trooper", lo) && lo.armor_ == ArmorClass::Assault
        && Loadout::FromPreset("medium-marksman", lo) && lo.armor_ == ArmorClass::Assault
        && Loadout::FromPreset("heavy-assault", lo) && lo.armor_ == ArmorClass::Engineer;

    Check(statsOk && presetsOk, "Iter4_ArmorStatsAndLegacyPresets",
        "Pathfinder/Assault/Engineer stats and legacy preset aliases resolve accurately",
        failures);

    // RepairPack::SetRepairMultiplier(1.5f) heals 1.5x faster than 1.0f.
    auto measureRepairDelta = [&](float mult) -> float
    {
        SharedPtr<Scene> rScene = CreateFlatScene(context);
        Node* player = CreateTestPlayer(rScene, Vector3::ZERO);
        auto* rp = player->CreateComponent<RepairPack>();
        rp->SetRepairMultiplier(mult);

        Node* gen = CreateGenerator(rScene, "RepairTarget", Vector3(0.0f, 2.75f, 6.0f),
            Vector3(4.0f, 4.0f, 4.0f), 1000.0f, nullptr);
        auto* hp = gen->GetComponent<Health>();
        hp->ApplyDamage(800.0f); // down to 200.0f
        const float before = hp->GetCurrent();

        rp->SetRequested(true);
        StepScene(rScene, 2.0f);
        return hp->GetCurrent() - before;
    };

    const float healedBase = measureRepairDelta(1.0f);
    const float healedEng = measureRepairDelta(1.5f);
    const bool repairScaleOk = healedBase > 150.0f
        && Abs(healedEng - healedBase * 1.5f) < 5.0f;
    Check(repairScaleOk, "Iter4_RepairPackMultiplier150",
        "RepairPack::SetRepairMultiplier(1.5f) heals friendly structures 1.5x faster",
        failures);
}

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

void TestIter4ThirdPersonToggle(Context* context, int& failures)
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
    const bool readyOk = scene != nullptr && playerNode != nullptr && camNode != nullptr;
    Check(readyOk, "Iter4_ThirdPersonSetup",
        "Game::Start() in active headless gameplay creates Scene, Player, and Camera",
        failures);
    if (!readyOk)
        return;

    auto isFirstPersonEye = [](const Vector3& pos)
    {
        return Abs(pos.x_) < 0.01f
            && Abs(pos.z_) < 0.01f
            && Abs(pos.y_ - Tuning::PlayerEyeHeight) < 0.01f;
    };

    auto verifyBodyState = [](Node* player, bool expectEnabled)
    {
        Node* body = player ? player->GetChild("Body", false) : nullptr;
        if (!body)
            return !expectEnabled;

        ea::vector<Node*> nodes;
        body->GetChildren(nodes, true);
        nodes.push_back(body);

        int trunkCount = 0;
        int capCount = 0;
        int staticModelCount = 0;

        for (Node* n : nodes)
        {
            if (!n)
                return false;
            if (n->GetName() == "BodyTrunk")
                ++trunkCount;
            else if (n->GetName() == "BodyCap")
                ++capCount;

            if (expectEnabled)
            {
                if (!n->IsEnabled())
                    return false;
            }
            else
            {
                if (n->IsEnabled())
                    return false;
            }

            for (const SharedPtr<Component>& comp : n->GetComponents())
            {
                if (comp && comp->GetType() == StaticModel::GetTypeStatic())
                {
                    ++staticModelCount;
                    if (expectEnabled)
                    {
                        if (!comp->IsEnabled() || !comp->IsEnabledEffective())
                            return false;
                    }
                    else
                    {
                        if (comp->IsEnabledEffective())
                            return false;
                    }
                }
            }
        }

        return trunkCount == 1 && capCount == 2 && staticModelCount == 3;
    };

    auto pressZ = [&]()
    {
        VariantMap keyData;
        keyData[KeyDown::P_KEY] = KEY_Z;
        keyData[KeyDown::P_SCANCODE] = SCANCODE_Z;
        keyData[KeyDown::P_BUTTONS] = 0;
        keyData[KeyDown::P_QUALIFIERS] = 0;
        keyData[KeyDown::P_REPEAT] = false;
        watcher.SendEvent(E_KEYDOWN, keyData);
        StepScene(scene, 1.0f / 60.0f);
    };

    // a) Initial 1st-person state: Body absent or fully disabled, camera at eye position.
    const bool initOk = verifyBodyState(playerNode, false) && isFirstPersonEye(camNode->GetPosition());
    Check(initOk, "Iter4_ThirdPersonInitialFirstPerson",
        "Initially in 1st person: Body absent/disabled and Camera at 1st-person eye",
        failures);

    // b) Press Z once -> 3rd person: Body + Trunk + both Caps + StaticModels enabled, camera behind player.
    pressZ();
    const bool third1Ok = playerNode->GetChild("Body", false) != nullptr
        && verifyBodyState(playerNode, true)
        && camNode->GetPosition().z_ < -0.5f;
    Check(third1Ok, "Iter4_ThirdPersonToggleOn",
        "Pressing Z enables Body, BodyTrunk, both BodyCaps, all StaticModels, and moves Camera behind player",
        failures);

    // c) Press Z second time -> 1st person: Body + children + StaticModels disabled, camera restored to eye.
    pressZ();
    const bool first1Ok = playerNode->GetChild("Body", false) != nullptr
        && verifyBodyState(playerNode, false)
        && isFirstPersonEye(camNode->GetPosition());
    Check(first1Ok, "Iter4_ThirdPersonToggleOff",
        "Pressing Z again disables Body, all child nodes, all StaticModels (IsEnabledEffective false), and restores Camera",
        failures);

    // d) Press Z twice more (3rd -> 1st second cycle) to confirm repeated toggles stay clean.
    pressZ();
    const bool third2Ok = verifyBodyState(playerNode, true)
        && camNode->GetPosition().z_ < -0.5f;
    pressZ();
    const bool first2Ok = verifyBodyState(playerNode, false)
        && isFirstPersonEye(camNode->GetPosition());
    Check(third2Ok && first2Ok, "Iter4_ThirdPersonRepeatedToggle",
        "Second Z toggle cycle (3rd -> 1st) keeps Body, StaticModels, and Camera consistent",
        failures);
}

} // namespace

int RunIter4SelfTests(Context* context)
{
    EnsureEnvironment(context);

    int failures = 0;
    TestIter4OceanWaveTerrain(context, failures);
    TestIter4ZoomAndChaingunSpread(context, failures);
    TestIter4TransmissionStationsAndGrid(context, failures);
    TestIter4OutpostTurretsAndFactions(context, failures);
    TestIter4ArmorClasses(context, failures);
    TestIter4ThirdPersonToggle(context, failures);

    if (failures == 0)
        std::printf("[self-test] ALL ITERATION 4 SUITES PASSED\n");
    else
        std::printf("[self-test] ITERATION 4 FAILED (%d assertion(s) failed)\n", failures);

    return failures == 0 ? 0 : 1;
}

}
