#include "Test/Iter5SelfTest.h"

#include <cmath>
#include <cstdio>
#include <type_traits>
#include <utility>

#include <EASTL/vector.h>

#include <Urho3D/Core/Context.h>
#include <Urho3D/Core/Object.h>
#include <Urho3D/Graphics/Octree.h>
#include <Urho3D/Graphics/Zone.h>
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
#include "Movement/PlayerController.h"
#include "Ui/PlayerHud.h"
#include "Ui/WeaponViewModel.h"
#include "World/AutoTurret.h"
#include "World/CarriedLootDrop.h"
#include "World/CreditPickup.h"
#include "World/Enemy.h"
#include "World/HealPack.h"
#include "World/HealingBeacon.h"
#include "World/LaunchPad.h"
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
struct HasSpreadBloomMember : std::false_type {};
template <typename T>
struct HasSpreadBloomMember<T, std::void_t<decltype(std::declval<T>().spreadBloom_)>> : std::true_type {};

template <typename T, typename = void>
struct HasBloomFractionMember : std::false_type {};
template <typename T>
struct HasBloomFractionMember<T, std::void_t<decltype(std::declval<T>().bloomFraction_)>> : std::true_type {};

template <typename T, typename = void>
struct HasCrosshairSpreadMember : std::false_type {};
template <typename T>
struct HasCrosshairSpreadMember<T, std::void_t<decltype(std::declval<T>().crosshairSpread_)>> : std::true_type {};

template <typename T, typename = void>
struct HasSpreadMember : std::false_type {};
template <typename T>
struct HasSpreadMember<T, std::void_t<decltype(std::declval<T>().spread_)>> : std::true_type {};

static_assert(!HasSpreadBloomMember<HudProgressionState>::value,
    "HudProgressionState must NOT expose a spreadBloom_ UI indicator");
static_assert(!HasBloomFractionMember<HudProgressionState>::value,
    "HudProgressionState must NOT expose a bloomFraction_ UI indicator");
static_assert(!HasCrosshairSpreadMember<HudProgressionState>::value,
    "HudProgressionState must NOT expose a crosshairSpread_ UI indicator");
static_assert(!HasSpreadMember<HudProgressionState>::value,
    "HudProgressionState must NOT expose a spread_ UI indicator");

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

class FireStampTracker : public Object
{
    URHO3D_OBJECT(FireStampTracker, Object);

public:
    explicit FireStampTracker(Context* context, Node* watchedOwner)
        : Object(context)
        , watchedOwner_(watchedOwner)
    {
        SubscribeToEvent(E_WEAPON_FIRED, URHO3D_HANDLER(FireStampTracker, HandleWeaponFired));
    }

    void SetTime(float t) { currentTime_ = t; }
    void Clear() { shotTimes_.clear(); }
    const ea::vector<float>& GetShotTimes() const { return shotTimes_; }

private:
    void HandleWeaponFired(StringHash, VariantMap& eventData)
    {
        using namespace WeaponFired;
        Node* owner = static_cast<Node*>(eventData[P_NODE].GetPtr());
        if (owner == watchedOwner_.Get())
            shotTimes_.push_back(currentTime_);
    }

    WeakPtr<Node> watchedOwner_;
    float currentTime_{0.0f};
    ea::vector<float> shotTimes_;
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

// 1. Enemy Generator Standoff + Blocked-LOS Approach
void TestIter5EnemyGeneratorStandoff(Context* context, int& failures)
{
    SharedPtr<Scene> scene = CreateFlatScene(context);
    auto* materials = context->GetSubsystem<MaterialLibrary>();

    Node* gen = CreateGenerator(scene, "Generator", Vector3(0.0f, 2.75f, 0.0f),
        Vector3(5.5f, 5.5f, 5.5f), 50000.0f, materials ? materials->Get("structure") : nullptr);
    const Vector3 genPos = gen->GetWorldPosition();
    const Vector3 genAim = gen->GetComponent<Structure>()->GetAimPosition();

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

    Node* rookieApproach = makeEnemy(EnemyKind::Rookie, EnemyWeapon::Chaingun, Vector3(0.0f, 0.0f, -45.0f), 5.5f);
    Node* eliteApproach = makeEnemy(EnemyKind::Elite, EnemyWeapon::Spinfusor, Vector3(-45.0f, 0.0f, 0.0f), 6.5f);
    Node* heavyApproach = makeEnemy(EnemyKind::Heavy, EnemyWeapon::HeavyCannon, Vector3(45.0f, 0.0f, 0.0f), 4.0f);
    Node* swarmerApproach = makeEnemy(EnemyKind::Swarmer, EnemyWeapon::Shotgun, Vector3(0.0f, 0.0f, 32.0f), 9.0f);

    // Enemies spawned too close (inside MinStandoff) must back up into the standoff ring.
    EnemyDesc closeRookieDesc;
    closeRookieDesc.kind_ = EnemyKind::Rookie;
    closeRookieDesc.weapon_ = EnemyWeapon::Chaingun;
    closeRookieDesc.speed_ = 5.5f;
    closeRookieDesc.sightRange_ = 0.0f;
    Node* rookieTooClose = CreateEnemy(scene, closeRookieDesc, { Vector3(0.0f, 0.0f, -10.0f) }, gen, nullptr);
    rookieTooClose->SetWorldPosition(Vector3(0.0f, 0.0f, -10.0f));

    EnemyDesc closeSwarmerDesc;
    closeSwarmerDesc.kind_ = EnemyKind::Swarmer;
    closeSwarmerDesc.weapon_ = EnemyWeapon::Shotgun;
    closeSwarmerDesc.speed_ = 9.0f;
    closeSwarmerDesc.sightRange_ = 0.0f;
    Node* swarmerTooClose = CreateEnemy(scene, closeSwarmerDesc, { Vector3(0.0f, 0.0f, 5.0f) }, gen, nullptr);
    swarmerTooClose->SetWorldPosition(Vector3(0.0f, 0.0f, 5.0f));

    StepScene(scene, 10.0f);

    auto checkRanged = [&](Node* n, EnemyKind kind) -> bool
    {
        if (!n)
            return false;
        const float dist = HorizontalDist(n->GetWorldPosition(), genPos);
        const auto* e = n->GetComponent<Enemy>();
        return e && e->HasArrived()
            && dist >= 17.5f && dist <= 26.0f
            && HasClearWorldLOS(scene, n->GetWorldPosition(), kind, genAim, 3.0f)
            && HasZeroClippingWithGenerator(n, gen);
    };

    auto checkSwarmer = [&](Node* n) -> bool
    {
        if (!n)
            return false;
        const float dist = HorizontalDist(n->GetWorldPosition(), genPos);
        const auto* e = n->GetComponent<Enemy>();
        return e && e->HasArrived()
            && dist >= 9.0f && dist <= 13.5f
            && dist < 16.0f
            && HasClearWorldLOS(scene, n->GetWorldPosition(), EnemyKind::Swarmer, genAim, 3.0f)
            && HasZeroClippingWithGenerator(n, gen);
    };

    const bool openRangedOk = checkRanged(rookieApproach, EnemyKind::Rookie)
        && checkRanged(eliteApproach, EnemyKind::Elite)
        && checkRanged(heavyApproach, EnemyKind::Heavy)
        && checkRanged(rookieTooClose, EnemyKind::Rookie);
    const bool openSwarmerOk = checkSwarmer(swarmerApproach) && checkSwarmer(swarmerTooClose);

    Check(openRangedOk && openSwarmerOk, "Iter5_EnemyGeneratorStandoff_OpenField",
        "Ranged enemies hold [17.5, 26.0] m and Swarmers hold [9.0, 13.5] m from Generator with clear LOS and zero clipping",
        failures);

    // Blocked-LOS approach behind a hall wall with a central doorway:
    // Enemy starts at (-12, 0, -19), which is 22.47 m (<= 24.5 m) from Generator but blocked by WestWall.
    // It must NOT stop behind the wall; it must walk through/to the doorway until world LOS is clear.
    SharedPtr<Scene> hallScene = CreateFlatScene(context);
    Node* hallGen = CreateGenerator(hallScene, "Generator", Vector3(0.0f, 2.75f, 0.0f),
        Vector3(5.5f, 5.5f, 5.5f), 50000.0f, materials ? materials->Get("structure") : nullptr);
    const Vector3 hallGenPos = hallGen->GetWorldPosition();
    const Vector3 hallGenAim = hallGen->GetComponent<Structure>()->GetAimPosition();

    CreateWorldBox(hallScene, "HallWallWest", Vector3(-17.0f, 5.0f, -16.0f), Vector3(24.0f, 10.0f, 2.0f));
    CreateWorldBox(hallScene, "HallWallEast", Vector3(17.0f, 5.0f, -16.0f), Vector3(24.0f, 10.0f, 2.0f));

    EnemyDesc wallRookieDesc;
    wallRookieDesc.kind_ = EnemyKind::Rookie;
    wallRookieDesc.weapon_ = EnemyWeapon::Chaingun;
    wallRookieDesc.speed_ = 5.5f;
    wallRookieDesc.sightRange_ = 0.0f;

    const Vector3 behindWallPos(-12.0f, 0.0f, -19.0f);
    ea::vector<Vector3> doorRoute = {
        behindWallPos,
        Vector3(0.0f, 0.0f, -20.0f),
        Vector3(0.0f, 0.0f, -12.0f),
        Vector3::ZERO
    };
    Node* wallRookie = CreateEnemy(hallScene, wallRookieDesc, doorRoute, hallGen, nullptr);
    wallRookie->SetWorldPosition(behindWallPos);

    const bool initiallyBlocked = HorizontalDist(behindWallPos, hallGenPos) <= 24.5f
        && !HasClearWorldLOS(hallScene, behindWallPos, EnemyKind::Rookie, hallGenAim, 3.0f);
    StepScene(hallScene, 0.25f);
    const bool didNotStopBehindWall = !wallRookie->GetComponent<Enemy>()->HasArrived();

    StepScene(hallScene, 8.0f);
    const float finalDist = HorizontalDist(wallRookie->GetWorldPosition(), hallGenPos);
    const bool doorwayClearedOk = initiallyBlocked
        && didNotStopBehindWall
        && wallRookie->GetComponent<Enemy>()->HasArrived()
        && finalDist >= 17.5f && finalDist <= 26.0f
        && HasClearWorldLOS(hallScene, wallRookie->GetWorldPosition(), EnemyKind::Rookie, hallGenAim, 3.0f)
        && HasZeroClippingWithGenerator(wallRookie, hallGen);

    Check(doorwayClearedOk, "Iter5_EnemyGeneratorStandoff_BlockedLOSDoorway",
        "Enemy within 24.5 m behind hall wall continues to doorway until Generator LOS is clear, then holds [17.5, 26.0] m",
        failures);
}

// 2. Chaingun Spread Bloom & Decay (+ no UI bloom indicator)
void TestIter5ChaingunSpreadBloomAndDecay(Context* context, int& failures)
{
    SharedPtr<Scene> scene = CreateFlatScene(context);
    Node* shooter = scene->CreateChild("Shooter");
    shooter->SetWorldPosition(Vector3(0.0f, 2.0f, 0.0f));

    auto testBloomCurve = [&](const WeaponDesc& desc) -> bool
    {
        auto wep = MakeShared<ProjectileWeapon>(context, desc);
        if (!wep->HasSpreadBloom())
            return false;
        if (Abs(wep->GetCurrentSpreadDegrees() - desc.spreadDegrees_) > 1e-4f)
            return false;
        if (Abs(wep->GetSpreadBloomFraction()) > 1e-4f)
            return false;

        WeaponContext wctx;
        wctx.origin_ = Vector3(0.0f, 2.0f, 0.0f);
        wctx.direction_ = Vector3::FORWARD;
        wctx.hitMask_ = Layer::World | Layer::Enemy;
        wctx.owner_ = shooter;

        float prevSpread = wep->GetCurrentSpreadDegrees();
        bool monotonicUp = true;
        for (int i = 0; i < 36; ++i)
        {
            wep->Update(desc.fireInterval_ + 0.005f);
            if (!wep->TryFire(wctx))
                return false;

            ea::vector<Node*> projs;
            for (const SharedPtr<Node>& child : scene->GetChildren())
            {
                if (child && child->GetName() == "Projectile")
                    projs.push_back(child.Get());
            }
            for (Node* p : projs)
                p->Remove();

            const float curSpread = wep->GetCurrentSpreadDegrees();
            if (curSpread + 1e-5f < prevSpread)
                monotonicUp = false;
            prevSpread = curSpread;
        }

        const bool reachedMax = Abs(wep->GetCurrentSpreadDegrees() - desc.maxSpreadDegrees_) < 1e-3f
            && Abs(wep->GetSpreadBloomFraction() - 1.0f) < 1e-3f;

        // Brief hold right after stopping fire (< Max(fireInterval * 1.35, 0.12)).
        wep->Update(0.05f);
        const bool heldBriefly = Abs(wep->GetCurrentSpreadDegrees() - desc.maxSpreadDegrees_) < 1e-3f;

        // Decay back toward baseline spreadDegrees_ when trigger stays released.
        float prevDecay = wep->GetCurrentSpreadDegrees();
        bool monotonicDown = true;
        for (int i = 0; i < 80; ++i)
        {
            wep->Update(0.05f);
            const float cur = wep->GetCurrentSpreadDegrees();
            if (cur > prevDecay + 1e-5f)
                monotonicDown = false;
            prevDecay = cur;
        }
        const bool decayedToBase = Abs(wep->GetCurrentSpreadDegrees() - desc.spreadDegrees_) < 1e-3f
            && Abs(wep->GetSpreadBloomFraction()) < 1e-4f;

        return monotonicUp && reachedMax && heldBriefly && monotonicDown && decayedToBase;
    };

    const bool cgOk = testBloomCurve(CombatTuning::Chaingun());
    const bool stormOk = testBloomCurve(CombatTuning::StormChaingun());
    const bool enemyCgOk = testBloomCurve(CombatTuning::EnemyChaingun());

    // Confirm no UI bloom element exists in UI root (if UI subsystem is present).
    bool noUiBloomElement = true;
    if (auto* ui = context->GetSubsystem<UI>())
    {
        if (UIElement* root = ui->GetRoot())
        {
            ea::vector<UIElement*> allElements;
            root->GetChildren(allElements, true);
            for (UIElement* el : allElements)
            {
                if (!el)
                    continue;
                ea::string name = el->GetName();
                name.make_lower();
                if (name.contains("bloom") || name.contains("spread"))
                    noUiBloomElement = false;
            }
        }
    }

    Check(cgOk && stormOk && enemyCgOk && noUiBloomElement, "Iter5_ChaingunSpreadBloomAndDecay",
        "Chaingun/StormChaingun/EnemyChaingun bloom monotonically to max, hold briefly, decay to baseline, with no UI bloom indicator",
        failures);
}

// 3. Enemy Chaingun Burst-Cooling vs Player/Turret vs Continuous Generator Fire
void TestIter5EnemyChaingunBurstVsGeneratorContinuous(Context* context, int& failures)
{
    // Part A: Enemy shooting at Player fires in bursts (pauses/repositions while bloom cools, then resumes).
    {
        SharedPtr<Scene> scene = CreateFlatScene(context);
        Node* player = CreateTestPlayer(scene, Vector3::ZERO);
        player->GetComponent<Health>()->SetInvulnerable(true);

        EnemyDesc eDesc;
        eDesc.kind_ = EnemyKind::Rookie;
        eDesc.weapon_ = EnemyWeapon::Chaingun;
        eDesc.health_ = 500.0f;
        eDesc.guardOnly_ = true;
        eDesc.sightRange_ = 80.0f;
        eDesc.fireSeconds_ = 12.0f; // prevent duel timer from masking bloom burst-cooling
        eDesc.moveSeconds_ = 1.0f;
        eDesc.strafeSpeed_ = 0.0f;
        Node* enemy = CreateEnemy(scene, eDesc, { Vector3(0.0f, 0.0f, 24.0f) }, nullptr, nullptr);
        enemy->SetWorldPosition(Vector3(0.0f, 0.0f, 24.0f));

        FireStampTracker tracker(context, enemy);
        const float dt = 1.0f / 60.0f;
        const int steps = RoundToInt(6.5f / dt);
        for (int i = 0; i < steps; ++i)
        {
            tracker.SetTime(static_cast<float>(i) * dt);
            scene->Update(dt);
        }

        const ea::vector<float>& times = tracker.GetShotTimes();
        float maxGap = 0.0f;
        unsigned maxGapIdx = 0;
        for (unsigned i = 1; i < times.size(); ++i)
        {
            const float gap = times[i] - times[i - 1];
            if (gap > maxGap)
            {
                maxGap = gap;
                maxGapIdx = i;
            }
        }
        const int burst1Shots = maxGap > 0.0f ? static_cast<int>(maxGapIdx) : 0;
        const int burst2Shots = maxGap > 0.0f ? static_cast<int>(times.size() - maxGapIdx) : 0;
        const bool playerBurstOk = times.size() >= 12 && maxGap >= 0.90f && burst1Shots >= 6 && burst2Shots >= 2;
        Check(playerBurstOk, "Iter5_EnemyChaingunBurstVsPlayer",
            "Enemy Chaingun fires burst vs player, pauses/repositions while bloom cools, then fires second burst",
            failures);
    }

    // Part B: Enemy shooting at friendly AutoTurret also burst-cools.
    {
        SharedPtr<Scene> scene = CreateFlatScene(context);
        auto* materials = context->GetSubsystem<MaterialLibrary>();
        auto prog = MakeShared<Progression>(context);
        prog->Reset();
        prog->AddBankedCredits(500);

        TurretSocketDesc sDesc;
        sDesc.name_ = "BurstTestSocket";
        sDesc.position_ = Vector3::ZERO;
        Node* sNode = CreateAutoTurretSocket(scene, sDesc, materials);
        auto* turret = sNode->GetComponent<AutoTurret>();
        ea::string msg;
        turret->TryInteract(*prog, msg);
        if (turret->GetHealth())
            turret->GetHealth()->SetInvulnerable(true);

        EnemyDesc eDesc;
        eDesc.kind_ = EnemyKind::Rookie;
        eDesc.weapon_ = EnemyWeapon::Chaingun;
        eDesc.health_ = 500.0f;
        eDesc.guardOnly_ = true;
        eDesc.sightRange_ = 80.0f;
        eDesc.fireSeconds_ = 12.0f;
        eDesc.moveSeconds_ = 1.0f;
        eDesc.strafeSpeed_ = 0.0f;
        Node* enemy = CreateEnemy(scene, eDesc, { Vector3(0.0f, 0.0f, 24.0f) }, nullptr, nullptr);
        enemy->SetWorldPosition(Vector3(0.0f, 0.0f, 24.0f));

        FireStampTracker tracker(context, enemy);
        const float dt = 1.0f / 60.0f;
        const int steps = RoundToInt(6.5f / dt);
        for (int i = 0; i < steps; ++i)
        {
            tracker.SetTime(static_cast<float>(i) * dt);
            scene->Update(dt);
        }

        const ea::vector<float>& times = tracker.GetShotTimes();
        float maxGap = 0.0f;
        unsigned maxGapIdx = 0;
        for (unsigned i = 1; i < times.size(); ++i)
        {
            const float gap = times[i] - times[i - 1];
            if (gap > maxGap)
            {
                maxGap = gap;
                maxGapIdx = i;
            }
        }
        const bool turretBurstOk = times.size() >= 12 && maxGap >= 0.90f
            && maxGapIdx >= 6 && (times.size() - maxGapIdx) >= 2;
        Check(turretBurstOk, "Iter5_EnemyChaingunBurstVsAutoTurret",
            "Enemy Chaingun also burst-cools when engaging a friendly AutoTurret",
            failures);
    }

    // Part C: Enemy shooting at Generator fires continuously without burst-pauses.
    {
        SharedPtr<Scene> scene = CreateFlatScene(context);
        auto* materials = context->GetSubsystem<MaterialLibrary>();
        Node* gen = CreateGenerator(scene, "Generator", Vector3(0.0f, 2.75f, 0.0f),
            Vector3(5.5f, 5.5f, 5.5f), 50000.0f, materials ? materials->Get("structure") : nullptr);

        EnemyDesc eDesc;
        eDesc.kind_ = EnemyKind::Rookie;
        eDesc.weapon_ = EnemyWeapon::Chaingun;
        eDesc.health_ = 500.0f;
        eDesc.sightRange_ = 0.0f;
        Node* enemy = CreateEnemy(scene, eDesc, { Vector3(0.0f, 0.0f, 21.0f), Vector3::ZERO }, gen, nullptr);
        enemy->SetWorldPosition(Vector3(0.0f, 0.0f, 21.0f));

        StepScene(scene, 0.30f);

        FireStampTracker tracker(context, enemy);
        const float dt = 1.0f / 60.0f;
        const int steps = RoundToInt(5.0f / dt);
        for (int i = 0; i < steps; ++i)
        {
            tracker.SetTime(static_cast<float>(i) * dt);
            scene->Update(dt);
        }

        const ea::vector<float>& times = tracker.GetShotTimes();
        float maxGap = 0.0f;
        for (unsigned i = 1; i < times.size(); ++i)
            maxGap = Max(maxGap, times[i] - times[i - 1]);

        const bool genContinuousOk = times.size() >= 20 && maxGap < 0.45f;
        Check(genContinuousOk, "Iter5_EnemyChaingunContinuousOnGenerator",
            "Enemy Chaingun fires continuously at Generator across 5.0 s without bloom burst-pauses",
            failures);
    }
}

// 4. LaunchPad Additive Momentum & [E] Upgrades
void TestIter5LaunchPadMomentumAndUpgrade(Context* context, int& failures)
{
    SharedPtr<Scene> scene = CreateFlatScene(context, 800.0f);
    auto* materials = context->GetSubsystem<MaterialLibrary>();

    Node* player = CreateTestPlayer(scene, Vector3(0.0f, 0.0f, 0.0f));
    auto* pc = player->GetComponent<PlayerController>();
    auto scripted = MakeShared<ScriptedInputSource>(context);
    pc->SetInputSource(scripted);

    const Vector3 launchDir = Vector3(0.0f, 0.45f, 0.89f).Normalized();
    const float baseSpeed = 30.0f;
    const Vector3 expectedBoost = launchDir * baseSpeed;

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

    // a) Walking additive boost
    makePad("PadWalk", Vector3(0.0f, 0.0f, 20.0f));
    pc->WarpTo(Vector3(0.0f, 0.0f, 15.0f), 0.0f);
    InputPhase walkPhase;
    walkPhase.duration_ = 5.0f;
    walkPhase.state_.moveForward_ = 1.0f;
    scripted->SetPhases({ walkPhase });
    StepScene(scene, 0.30f); // steady walk (~7 m/s) just before pad radius
    const float preWalkZ = pc->GetModelVelocity().z_;
    bool walkBoosted = false;
    for (int i = 0; i < 60; ++i)
    {
        StepScene(scene, 1.0f / 60.0f);
        if (pc->GetVerticalVelocity() > 5.0f)
        {
            const Vector3 postVel = pc->GetModelVelocity();
            walkBoosted = preWalkZ > 5.0f
                && postVel.z_ > preWalkZ + expectedBoost.z_ - 2.0f
                && pc->GetVerticalVelocity() > expectedBoost.y_ - 1.5f;
            break;
        }
    }

    // b) Skiing additive boost (preserves lateral + forward momentum)
    makePad("PadSki", Vector3(0.0f, 0.0f, 90.0f));
    scripted->SetPhases({});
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
            const Vector3 postVel = pc->GetModelVelocity();
            skiBoosted = postVel.x_ > 5.0f
                && postVel.z_ > 15.0f + expectedBoost.z_ - 2.0f
                && pc->GetVerticalVelocity() > expectedBoost.y_ - 1.5f;
            break;
        }
    }

    // c) Airborne additive boost (adds BOTH horizontal and vertical velocity)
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
            const Vector3 postVel = pc->GetModelVelocity();
            airBoosted = postVel.x_ < -3.0f
                && postVel.z_ > 12.0f + expectedBoost.z_ - 2.0f
                && postVy > expectedBoost.y_ + 1.0f;
            break;
        }
    }

    Check(walkBoosted && skiBoosted && airBoosted, "Iter5_LaunchPadAdditiveMomentum",
        "LaunchPad adds direction*effectiveSpeed onto walking, skiing, and airborne velocities (horizontal + vertical)",
        failures);

    // d) 0.50 s re-trigger cooldown
    makePad("PadCooldown", Vector3(0.0f, 0.0f, 230.0f));
    pc->WarpTo(Vector3(0.0f, 0.0f, 230.0f), 0.0f);
    StepScene(scene, 0.05f);
    const bool firstTriggered = pc->GetVerticalVelocity() > 8.0f && pc->GetModelSpeed() > 15.0f;

    pc->WarpTo(Vector3(0.0f, 0.0f, 230.0f), 0.0f);
    StepScene(scene, 0.25f); // total < 0.50 s since trigger
    const bool blockedDuringCooldown = pc->GetModelSpeed() < 1.0f && pc->GetVerticalVelocity() <= 0.5f;

    StepScene(scene, 0.40f); // cooldown (0.50 s) has elapsed
    const bool retriggeredAfterCooldown = pc->GetModelSpeed() > 15.0f && pc->GetVerticalVelocity() > 6.0f;

    Check(firstTriggered && blockedDuringCooldown && retriggeredAfterCooldown, "Iter5_LaunchPadCooldown500ms",
        "LaunchPad enforces 0.50 s re-trigger cooldown before firing again",
        failures);

    // e) [E] upgrade T1 -> T2 (120 Cr, 1.30x) -> T3 (220 Cr, 1.65x) -> T3 Max
    LaunchPad* upgradePad = makePad("PadUpgrade", Vector3(0.0f, 0.0f, -60.0f));
    auto prog = MakeShared<Progression>(context);
    prog->Reset();
    prog->SpendCredits(Progression::StartingCredits); // 0 banked Cr

    ea::string msg;
    const bool rejectPoorT1 = !upgradePad->TryInteract(*prog, msg) && upgradePad->GetTier() == 1;
    const bool promptT1Ok = upgradePad->GetPromptText(*prog) == "Launch Pad T1->T2 [E] (120 Cr)";

    prog->AddBankedCredits(120);
    const bool upgradeToT2 = upgradePad->TryInteract(*prog, msg)
        && upgradePad->GetTier() == 2
        && prog->GetBankedCredits() == 0
        && Abs(upgradePad->GetEffectiveSpeed() - baseSpeed * 1.30f) < 1e-3f;
    const bool promptT2Ok = upgradePad->GetPromptText(*prog) == "Launch Pad T2->T3 [E] (220 Cr)";

    prog->AddBankedCredits(219);
    const bool rejectPoorT2 = !upgradePad->TryInteract(*prog, msg) && upgradePad->GetTier() == 2;
    prog->AddBankedCredits(1);
    const bool upgradeToT3 = upgradePad->TryInteract(*prog, msg)
        && upgradePad->GetTier() == 3
        && prog->GetBankedCredits() == 0
        && Abs(upgradePad->GetEffectiveSpeed() - baseSpeed * 1.65f) < 1e-3f;

    prog->AddBankedCredits(500);
    const bool promptT3Max = upgradePad->GetPromptText(*prog) == "Launch Pad T3 Max";
    const bool rejectMax = !upgradePad->TryInteract(*prog, msg) && upgradePad->GetTier() == 3;

    Check(rejectPoorT1 && promptT1Ok && upgradeToT2 && promptT2Ok && rejectPoorT2 && upgradeToT3 && promptT3Max && rejectMax,
        "Iter5_LaunchPadUpgradeTiers",
        "LaunchPad [E] upgrades T1->T2 (120 Cr, 1.30x) -> T3 (220 Cr, 1.65x) -> T3 Max and rejects insufficient credits",
        failures);
}

// 5. Distance Fog Tuning, Zone Wiring, --no-fog Override, and Sandbox Preservation
void TestIter5DistanceFogTuningAndZone(Context* context, int& failures)
{
    const bool tuningOk = Abs(Tuning::FogStart - 300.0f) < 1e-4f
        && Abs(Tuning::FogEnd - 900.0f) < 1e-4f;

    auto* materials = context->GetSubsystem<MaterialLibrary>();

    LevelDesc defLevel;
    const bool defLoaded = defLevel.Load(context, "Levels/defense_base.json");
    SharedPtr<Scene> defScene = MakeShared<Scene>(context);
    defScene->CreateComponent<Octree>();
    defScene->CreateComponent<PhysicsWorld>();
    if (defLoaded && materials)
        BuildLevel(context, defScene, defLevel, *materials);
    Node* defZoneNode = defScene->GetChild("Zone", false);
    auto* defZone = defZoneNode ? defZoneNode->GetComponent<Zone>() : nullptr;

    const bool defFogOk = defLoaded && defZone != nullptr
        && Abs(defLevel.fogStart_ - Tuning::FogStart) < 1e-3f
        && Abs(defLevel.fogEnd_ - Tuning::FogEnd) < 1e-3f
        && Abs(defZone->GetFogStart() - 300.0f) < 1e-3f
        && Abs(defZone->GetFogEnd() - 900.0f) < 1e-3f;

    LevelDesc sbLevel;
    const bool sbLoaded = sbLevel.Load(context, "Levels/_dev_sandbox.json");
    SharedPtr<Scene> sbScene = MakeShared<Scene>(context);
    sbScene->CreateComponent<Octree>();
    sbScene->CreateComponent<PhysicsWorld>();
    if (sbLoaded && materials)
        BuildLevel(context, sbScene, sbLevel, *materials);
    Node* sbZoneNode = sbScene->GetChild("Zone", false);
    auto* sbZone = sbZoneNode ? sbZoneNode->GetComponent<Zone>() : nullptr;

    const bool sbFogOk = sbLoaded && sbZone != nullptr
        && Abs(sbLevel.fogStart_ - 450.0f) < 1e-3f
        && Abs(sbLevel.fogEnd_ - 1800.0f) < 1e-3f
        && Abs(sbZone->GetFogStart() - 450.0f) < 1e-3f
        && Abs(sbZone->GetFogEnd() - 1800.0f) < 1e-3f;

    SceneNodeWatcher watcher(context);
    GameOptions opts;
    opts.level_ = "Levels/defense_base.json";
    opts.headless_ = true;
    opts.startInMenu_ = false;
    opts.noFog_ = true;
    SharedPtr<Game> game = MakeShared<Game>(context, opts);
    game->Start();

    Scene* gameScene = watcher.GetScene();
    Node* noFogZoneNode = gameScene ? gameScene->GetChild("Zone", false) : nullptr;
    auto* noFogZone = noFogZoneNode ? noFogZoneNode->GetComponent<Zone>() : nullptr;
    const bool noFogOk = noFogZone != nullptr
        && noFogZone->GetFogStart() >= 50000.0f
        && noFogZone->GetFogEnd() >= 100000.0f;

    Check(tuningOk && defFogOk && sbFogOk && noFogOk, "Iter5_DistanceFogTuningAndZone",
        "defense_base.json inherits Tuning::FogStart/End (300/900) into Zone, _dev_sandbox keeps 450/1800, --no-fog disables fog",
        failures);
}

} // namespace

int RunIter5SelfTests(Context* context)
{
    EnsureEnvironment(context);

    int failures = 0;
    TestIter5EnemyGeneratorStandoff(context, failures);
    TestIter5ChaingunSpreadBloomAndDecay(context, failures);
    TestIter5EnemyChaingunBurstVsGeneratorContinuous(context, failures);
    TestIter5LaunchPadMomentumAndUpgrade(context, failures);
    TestIter5DistanceFogTuningAndZone(context, failures);

    if (failures == 0)
        std::printf("[self-test] ALL ITERATION 5 SUITES PASSED\n");
    else
        std::printf("[self-test] ITERATION 5 FAILED (%d assertion(s) failed)\n", failures);

    return failures == 0 ? 0 : 1;
}

}
