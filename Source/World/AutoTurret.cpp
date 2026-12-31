#include "World/AutoTurret.h"

#include <Urho3D/Core/Context.h>
#include <Urho3D/Graphics/Material.h>
#include <Urho3D/Graphics/Model.h>
#include <Urho3D/Graphics/StaticModel.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Math/Quaternion.h>
#include <Urho3D/Math/Ray.h>
#include <Urho3D/Physics/CollisionShape.h>
#include <Urho3D/Physics/PhysicsWorld.h>
#include <Urho3D/Physics/RigidBody.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

#include "Combat/CombatTuning.h"
#include "Combat/Health.h"
#include "Core/CollisionLayers.h"
#include "Core/MaterialLibrary.h"
#include "Core/Tuning.h"
#include "Movement/PlayerController.h"
#include "Ui/DebugOverlay.h"
#include "World/Enemy.h"
#include "World/HealingBeacon.h"

namespace Nr
{

namespace
{

constexpr float SocketReachHorizontal = 4.6f;
constexpr float SocketReachVertical = 3.5f;
constexpr float SocketLookRadius = 1.4f;
constexpr float SocketLookMarginDegrees = 8.0f;
constexpr float SocketMountHeight = 0.55f;
constexpr float MuzzleHeight = 0.72f;
constexpr float MuzzleForwardOffset = 1.55f;
constexpr float EnemyTurretHealth = 320.0f;

float g_gridRateMultiplier = 1.0f;

float BaseHealthForKind(TurretKind kind)
{
    switch (kind)
    {
    case TurretKind::Pulse: return 520.0f;
    case TurretKind::Flak: return 680.0f;
    case TurretKind::Rail: return 580.0f;
    }
    return 520.0f;
}

WeaponDesc BaseWeaponForKind(TurretKind kind)
{
    switch (kind)
    {
    case TurretKind::Pulse: return CombatTuning::AutoTurretPulse();
    case TurretKind::Flak: return CombatTuning::AutoTurretFlak();
    case TurretKind::Rail: return CombatTuning::AutoTurretRail();
    }
    return CombatTuning::AutoTurretPulse();
}

const char* HeadStemForKind(TurretKind kind)
{
    switch (kind)
    {
    case TurretKind::Pulse: return "turret_pulse";
    case TurretKind::Flak: return "turret_flak";
    case TurretKind::Rail: return "turret_rail";
    }
    return "turret_pulse";
}

void ApplyThreeSlotMaterials(StaticModel* model, ResourceCache* cache, const ea::string& stem,
    Material* fallbackSlot0)
{
    if (!model || !cache)
        return;

    Material* m0 = cache->GetResource<Material>(Format("Materials/%s_body_Lit.xml", stem.c_str()));
    Material* m1 = cache->GetResource<Material>(Format("Materials/%s_structure_Lit.xml", stem.c_str()));
    Material* m2 = cache->GetResource<Material>(Format("Materials/%s_accent_Lit.xml", stem.c_str()));

    if (m0 || fallbackSlot0)
        model->SetMaterial(0, m0 ? m0 : fallbackSlot0);
    if (m1)
        model->SetMaterial(1, m1);
    if (m2)
        model->SetMaterial(2, m2);
}

void ApplyHostileMaterials(StaticModel* model, ResourceCache* cache, const ea::string& stem,
    Material* hostileMat)
{
    if (!model)
        return;

    Material* structMat = cache
        ? cache->GetResource<Material>(Format("Materials/%s_structure_Lit.xml", stem.c_str()))
        : nullptr;

    if (hostileMat)
        model->SetMaterial(0, hostileMat);
    if (model->GetNumGeometries() > 1 && structMat)
        model->SetMaterial(1, structMat);
    if (model->GetNumGeometries() > 2 && hostileMat)
        model->SetMaterial(2, hostileMat);
}

Vector3 BallisticAimDirection(const Vector3& origin, const Vector3& target, float speed, float gravity)
{
    const Vector3 delta = target - origin;
    if (delta.LengthSquared() < 1e-6f)
        return Vector3::FORWARD;

    const float horizontal = Vector2(delta.x_, delta.z_).Length();
    if (horizontal < 0.1f || speed <= 0.0f || gravity <= 0.0f)
        return delta.Normalized();

    const float v2 = speed * speed;
    const float root = v2 * v2 - gravity * (gravity * horizontal * horizontal + 2.0f * delta.y_ * v2);
    if (root < 0.0f)
        return delta.Normalized();

    const float angle = atanf((v2 - sqrtf(root)) / (gravity * horizontal));
    const Vector3 flat = Vector3(delta.x_, 0.0f, delta.z_) / horizontal;
    return (flat * cosf(angle) + Vector3::UP * sinf(angle)).Normalized();
}

Vector3 SolveLeadPosition(const Vector3& muzzle, const Vector3& targetPos, const Vector3& targetVel,
    float projectileSpeed, float maxRange)
{
    if (projectileSpeed <= 0.0f || targetVel.LengthSquared() < 1e-4f)
        return targetPos;

    const Vector3 r = targetPos - muzzle;
    if (r.LengthSquared() < 1e-6f)
        return targetPos;

    const float s = projectileSpeed;
    const float a = targetVel.DotProduct(targetVel) - s * s;
    const float b = 2.0f * r.DotProduct(targetVel);
    const float c = r.DotProduct(r);
    const float maxLeadTime = (maxRange > 0.0f ? (maxRange / s) : 5.0f) * 1.5f;

    float t = 0.0f;
    if (Abs(a) < 1e-4f)
    {
        t = (b < -1e-4f) ? (-c / b) : (r.Length() / s);
    }
    else
    {
        const float disc = b * b - 4.0f * a * c;
        if (disc < 0.0f)
            return targetPos;

        const float sqrtDisc = sqrtf(disc);
        const float t1 = (-b - sqrtDisc) / (2.0f * a);
        const float t2 = (-b + sqrtDisc) / (2.0f * a);
        if (t1 > 0.0f && t2 > 0.0f)
            t = Min(t1, t2);
        else if (t1 > 0.0f)
            t = t1;
        else if (t2 > 0.0f)
            t = t2;
        else
            return targetPos;
    }

    t = Clamp(t, 0.0f, maxLeadTime);
    return targetPos + targetVel * t;
}

} // namespace

AutoTurret::AutoTurret(Context* context)
    : LogicComponent(context)
{
    SetUpdateEventMask(USE_FIXEDUPDATE);
}

void AutoTurret::RegisterObject(Context* context)
{
    context->AddFactoryReflection<AutoTurret>("Component/Nr/AutoTurret");
}

void AutoTurret::SetGridRateMultiplier(float mult)
{
    g_gridRateMultiplier = Clamp(mult, 0.1f, 2.0f);
}

float AutoTurret::GetGridRateMultiplier()
{
    return g_gridRateMultiplier;
}

void AutoTurret::BuildSocketBase(bool hostile)
{
    if (!node_)
        return;

    auto* cache = GetSubsystem<ResourceCache>();
    Material* hostileMat = nullptr;
    if (hostile && materials_)
    {
        hostileMat = materials_->Get("outpostCore");
        if (!hostileMat)
            hostileMat = materials_->Get("goal");
    }

    // Socket base visual (Models/turret_base.mdl: 2.8 x 0.55 x 2.8 m, pivot at Y=0).
    Node* baseVisual = node_->CreateChild("SocketVisual");
    baseVisual->SetRotation(Quaternion(restYaw_, Vector3::UP));
    auto* baseModel = baseVisual->CreateComponent<StaticModel>();
    Model* baseMesh = cache ? cache->GetResource<Model>("Models/turret_base.mdl") : nullptr;
    if (baseMesh)
    {
        baseModel->SetModel(baseMesh);
        if (hostile)
            ApplyHostileMaterials(baseModel, cache, "turret_base", hostileMat);
        else
            ApplyThreeSlotMaterials(baseModel, cache, "turret_base",
                materials_ ? materials_->Get("turretSocket") : nullptr);
    }
    else
    {
        baseVisual->SetPosition(Vector3(0.0f, SocketMountHeight * 0.5f, 0.0f));
        baseVisual->SetScale(Vector3(2.8f, SocketMountHeight, 2.8f));
        baseModel->SetModel(cache ? cache->GetResource<Model>("Models/Box.mdl") : nullptr);
        if (hostile && hostileMat)
            baseModel->SetMaterial(hostileMat);
        else if (materials_)
            baseModel->SetMaterial(materials_->Get("turretSocket"));
    }

    // Socket collision on Layer::World (sibling of swivel head, with no Health ancestor so shots
    // hitting the concrete/steel socket pad cannot damage the turret).
    Node* baseCol = node_->CreateChild("SocketCollision");
    baseCol->SetRotation(Quaternion(restYaw_, Vector3::UP));
    auto* body = baseCol->CreateComponent<RigidBody>();
    body->SetMass(0.0f);
    body->SetCollisionLayerAndMask(Layer::World,
        Layer::World | Layer::Player | Layer::Enemy | Layer::Projectile);
    auto* shape = baseCol->CreateComponent<CollisionShape>();
    shape->SetBox(Vector3(2.8f, SocketMountHeight, 2.8f), Vector3(0.0f, SocketMountHeight * 0.5f, 0.0f));
}

void AutoTurret::Setup(const TurretSocketDesc& desc, MaterialLibrary* materials)
{
    faction_ = TurretFaction::Friendly;
    socketName_ = desc.name_.empty() ? "TurretSocket" : desc.name_;
    restYaw_ = desc.yaw_;
    currentYaw_ = desc.yaw_;
    materials_ = materials;
    tier_ = 0;
    cachedTarget_.Reset();
    targetScanTimer_ = 0.0f;
    targetLosTimer_ = 0.0f;
    cachedTargetLos_ = true;

    BuildSocketBase(false);
}

void AutoTurret::SetupEnemyTurret(const TurretSocketDesc& desc, int tier, MaterialLibrary* materials)
{
    faction_ = TurretFaction::Enemy;
    socketName_ = desc.name_.empty() ? "EnemyOutpostTurret" : desc.name_;
    restYaw_ = desc.yaw_;
    currentYaw_ = desc.yaw_;
    materials_ = materials;
    tier_ = Clamp(tier, 1, 3);
    kind_ = TurretKind::Pulse;

    if (!node_)
        return;

    if (!node_->GetChild("SocketVisual", false))
        BuildSocketBase(true);

    ClearTurretHead();
    tier_ = Clamp(tier, 1, 3);
    BuildEnemyTurretHead();
}

bool AutoTurret::IsBuilt() const
{
    return tier_ > 0 && health_ && health_->IsAlive();
}

bool AutoTurret::InReach(const Vector3& eyePosition) const
{
    if (!node_ || faction_ != TurretFaction::Friendly)
        return false;
    const Vector3 anchor = node_->GetWorldPosition() + Vector3(0.0f, 1.0f, 0.0f);
    const Vector3 delta = eyePosition - anchor;
    const float horizontal = Vector2(delta.x_, delta.z_).Length();
    return horizontal <= SocketReachHorizontal && Abs(delta.y_) <= SocketReachVertical;
}

bool AutoTurret::IsLookedAt(const Vector3& eyePosition, const Vector3& eyeDirection) const
{
    if (!node_)
        return false;

    const Vector3 center = node_->GetWorldPosition() + Vector3(0.0f, 0.9f, 0.0f);
    const Vector3 toSocket = center - eyePosition;
    const float distance = toSocket.Length();
    if (distance < 0.05f)
        return true;

    const float cone = atan2f(SocketLookRadius, Max(distance, 0.5f)) +
        SocketLookMarginDegrees * M_DEGTORAD;
    return eyeDirection.Normalized().DotProduct(toSocket / distance) >= cosf(cone);
}

ea::string AutoTurret::GetPromptText(const Progression& prog) const
{
    if (faction_ != TurretFaction::Friendly)
        return ea::string();

    if (!IsBuilt())
    {
        const TurretKind selected = prog.GetSelectedTurret();
        const char* name = Progression::GetTurretName(selected);
        const int cost = Progression::GetTurretBuildCost(selected);
        if (!prog.IsUnlocked(Progression::BlueprintForTurret(selected)))
            return Format("[Locked] %s Turret | [T] Switch", name);
        return Format("[E] Build %s Turret (%d Cr) | [T] Switch", name, cost);
    }

    const char* name = Progression::GetTurretName(kind_);
    if (tier_ < 3)
    {
        const int nextTier = tier_ + 1;
        const int cost = Progression::GetTurretUpgradeCost(tier_);
        return Format("[E] Upgrade %s T%d (%d Cr)", name, nextTier, cost);
    }

    return Format("[T3 Max] %s Turret", name);
}

bool AutoTurret::TryInteract(Progression& prog, ea::string& outMsg)
{
    if (faction_ != TurretFaction::Friendly)
        return false;

    if (!IsBuilt())
    {
        const TurretKind selected = prog.GetSelectedTurret();
        if (!prog.IsUnlocked(Progression::BlueprintForTurret(selected)))
        {
            outMsg = Format("%s Turret blueprint locked — raid Turret Outpost",
                Progression::GetTurretName(selected));
            return false;
        }

        const int cost = Progression::GetTurretBuildCost(selected);
        if (!prog.SpendCredits(cost))
        {
            outMsg = Format("Need %d Cr to build %s Turret (have %d Cr)",
                cost, Progression::GetTurretName(selected), prog.GetCredits());
            return false;
        }

        ClearTurretHead();
        kind_ = selected;
        tier_ = 1;
        BuildTurretHead(kind_);
        ApplyTierStats();

        outMsg = Format("Built %s Turret T1 (-%d Cr)", Progression::GetTurretName(kind_), cost);
        URHO3D_LOGINFO("AutoTurret '{}': built {} T1", socketName_.c_str(), Progression::GetTurretName(kind_));
        return true;
    }

    if (tier_ >= 3)
    {
        outMsg = Format("%s Turret is already at T3 Max", Progression::GetTurretName(kind_));
        return false;
    }

    const int cost = Progression::GetTurretUpgradeCost(tier_);
    if (!prog.SpendCredits(cost))
    {
        outMsg = Format("Need %d Cr to upgrade %s Turret to T%d (have %d Cr)",
            cost, Progression::GetTurretName(kind_), tier_ + 1, prog.GetCredits());
        return false;
    }

    ++tier_;
    ApplyTierStats();

    outMsg = Format("Upgraded %s Turret to T%d (-%d Cr)", Progression::GetTurretName(kind_), tier_, cost);
    URHO3D_LOGINFO("AutoTurret '{}': upgraded {} to T{}", socketName_.c_str(),
        Progression::GetTurretName(kind_), tier_);
    return true;
}

void AutoTurret::BuildTurretHead(TurretKind kind)
{
    if (!node_)
        return;

    auto* cache = GetSubsystem<ResourceCache>();
    const char* stem = HeadStemForKind(kind);
    currentYaw_ = restYaw_;

    Node* head = node_->CreateChild("TurretHead");
    head->SetPosition(Vector3(0.0f, SocketMountHeight, 0.0f));
    head->SetRotation(Quaternion(currentYaw_, Vector3::UP));
    swivelNode_ = head;

    Node* visual = head->CreateChild("Visual");
    auto* model = visual->CreateComponent<StaticModel>();
    Model* mesh = cache ? cache->GetResource<Model>(Format("Models/%s.mdl", stem)) : nullptr;
    if (mesh)
    {
        model->SetModel(mesh);
        ApplyThreeSlotMaterials(model, cache, stem,
            materials_ ? materials_->Get("accent") : nullptr);
    }
    else
    {
        visual->SetPosition(Vector3(0.0f, 0.65f, 0.0f));
        visual->SetScale(Vector3(1.4f, 1.1f, 1.6f));
        model->SetModel(cache ? cache->GetResource<Model>("Models/Box.mdl") : nullptr);
        if (materials_)
            model->SetMaterial(materials_->Get("accent"));
    }

    // Friendly turret head sits on Layer::Player so player shots (Layer::World|Layer::Enemy) and
    // turret shots never friendly-fire it, while enemy shots (Layer::World|Layer::Player) hit it!
    auto* body = head->CreateComponent<RigidBody>();
    body->SetKinematic(true);
    body->SetCollisionLayerAndMask(Layer::Player,
        Layer::World | Layer::Enemy | Layer::Projectile);

    auto* shape = head->CreateComponent<CollisionShape>();
    shape->SetBox(Vector3(1.5f, 1.4f, 1.6f), Vector3(0.0f, 0.7f, 0.0f));

    auto* hp = head->CreateComponent<Health>();
    hp->SetMax(BaseHealthForKind(kind), true);
    health_ = hp;

    baseWeaponDesc_ = BaseWeaponForKind(kind);
}

void AutoTurret::BuildEnemyTurretHead()
{
    if (!node_)
        return;

    auto* cache = GetSubsystem<ResourceCache>();
    currentYaw_ = restYaw_;

    Material* hostileMat = materials_ ? materials_->Get("outpostCore") : nullptr;
    if (!hostileMat && materials_)
        hostileMat = materials_->Get("goal");

    Node* head = node_->CreateChild("TurretHead");
    head->SetPosition(Vector3(0.0f, SocketMountHeight, 0.0f));
    head->SetRotation(Quaternion(currentYaw_, Vector3::UP));
    swivelNode_ = head;

    Node* visual = head->CreateChild("Visual");
    auto* model = visual->CreateComponent<StaticModel>();
    Model* mesh = cache ? cache->GetResource<Model>("Models/turret_pulse.mdl") : nullptr;
    if (mesh)
    {
        model->SetModel(mesh);
        ApplyHostileMaterials(model, cache, "turret_pulse", hostileMat);
    }
    else
    {
        visual->SetPosition(Vector3(0.0f, 0.65f, 0.0f));
        visual->SetScale(Vector3(1.4f, 1.1f, 1.6f));
        model->SetModel(cache ? cache->GetResource<Model>("Models/Box.mdl") : nullptr);
        if (hostileMat)
            model->SetMaterial(hostileMat);
    }

    // Enemy outpost turret head sits on Layer::Enemy so player shots damage/destroy it while
    // enemy shots pass through.
    auto* body = head->CreateComponent<RigidBody>();
    body->SetKinematic(true);
    body->SetCollisionLayerAndMask(Layer::Enemy,
        Layer::World | Layer::Player | Layer::Projectile);

    auto* shape = head->CreateComponent<CollisionShape>();
    shape->SetBox(Vector3(1.5f, 1.4f, 1.6f), Vector3(0.0f, 0.7f, 0.0f));

    auto* hp = head->CreateComponent<Health>();
    hp->SetMax(EnemyTurretHealth, true);
    health_ = hp;

    baseWeaponDesc_ = CombatTuning::EnemyOutpostTurret();
    activeWeaponDesc_ = baseWeaponDesc_;
    weapon_ = MakeShared<ProjectileWeapon>(context_, activeWeaponDesc_);
}

void AutoTurret::ApplyTierStats()
{
    if (tier_ <= 0)
        return;

    const float baseHp = BaseHealthForKind(kind_);
    float hpScale = 1.0f;
    float dmgScale = 1.0f;
    float rateScale = 1.0f;
    if (tier_ == 2)
    {
        hpScale = 1.50f;
        dmgScale = 1.40f;
        rateScale = 1.25f;
    }
    else if (tier_ >= 3)
    {
        hpScale = 2.25f;
        dmgScale = 1.40f * 1.45f;
        rateScale = 1.25f * 1.25f;
    }

    if (health_)
    {
        const float newMax = baseHp * hpScale;
        const float prevMax = health_->GetMax();
        const float gained = Max(0.0f, newMax - prevMax);
        health_->SetMaxHealth(newMax, false);
        if (gained > 0.0f)
            health_->Heal(gained);
    }

    activeWeaponDesc_ = baseWeaponDesc_;
    activeWeaponDesc_.damage_ = baseWeaponDesc_.damage_ * dmgScale;
    activeWeaponDesc_.fireInterval_ = baseWeaponDesc_.fireInterval_ / rateScale;

    if (activeWeaponDesc_.projectileSpeed_ <= 0.0f)
        weapon_ = MakeShared<HitscanWeapon>(context_, activeWeaponDesc_);
    else
        weapon_ = MakeShared<ProjectileWeapon>(context_, activeWeaponDesc_);

    if (swivelNode_)
    {
        // Subtle scale cue on Tier 2 / Tier 3 so upgrades read at a glance.
        const float s = tier_ == 1 ? 1.0f : (tier_ == 2 ? 1.08f : 1.16f);
        swivelNode_->SetScale(Vector3::ONE * s);
    }
}

void AutoTurret::ClearTurretHead()
{
    if (swivelNode_)
    {
        swivelNode_->Remove();
        swivelNode_.Reset();
    }
    health_.Reset();
    weapon_.Reset();
    cachedTarget_.Reset();
    targetScanTimer_ = 0.0f;
    targetLosTimer_ = 0.0f;
    cachedTargetLos_ = true;
    tier_ = 0;
}

bool AutoTurret::HasLineOfSight(const Vector3& from, const Vector3& to, float targetRadius) const
{
    Scene* scene = node_ ? node_->GetScene() : nullptr;
    auto* physics = scene ? scene->GetComponent<PhysicsWorld>() : nullptr;
    if (!physics)
        return true;

    const Vector3 delta = to - from;
    const float dist = delta.Length();
    if (dist <= 0.5f)
        return true;

    PhysicsRaycastResult result;
    physics->RaycastSingle(result, Ray(from, delta / dist), Max(0.0f, dist - targetRadius), Layer::World);
    return !result.body_;
}

Node* AutoTurret::FindTarget(Vector3& outAimPoint, Vector3& outTargetVelocity) const
{
    outTargetVelocity = Vector3::ZERO;
    Scene* scene = node_ ? node_->GetScene() : nullptr;
    if (!scene || !swivelNode_)
        return nullptr;

    const Vector3 muzzleOrigin = swivelNode_->GetWorldPosition() + Vector3(0.0f, MuzzleHeight, 0.0f);
    const float maxRange = activeWeaponDesc_.range_;
    float bestDistSq = maxRange * maxRange;
    Node* bestTarget = nullptr;

    if (faction_ == TurretFaction::Enemy)
    {
        ea::vector<Node*> players;
        scene->GetChildrenWithComponent(players, PlayerController::GetTypeStatic(), true);
        for (Node* pNode : players)
        {
            auto* pc = pNode ? pNode->GetComponent<PlayerController>() : nullptr;
            auto* hp = pNode ? pNode->GetComponent<Health>() : nullptr;
            if (!pc || (hp && !hp->IsAlive()))
                continue;

            const Vector3 aimPoint = pNode->GetWorldPosition() +
                Vector3(0.0f, Tuning::PlayerHeight * 0.55f, 0.0f);
            const float distSq = (aimPoint - muzzleOrigin).LengthSquared();
            if (distSq > bestDistSq)
                continue;

            if (!HasLineOfSight(muzzleOrigin, aimPoint, 0.5f))
                continue;

            bestDistSq = distSq;
            bestTarget = pNode;
            outAimPoint = aimPoint;
            outTargetVelocity = pc->GetMeasuredVelocity();
        }

        ea::vector<Node*> beacons;
        scene->GetChildrenWithComponent(beacons, HealingBeacon::GetTypeStatic(), true);
        for (Node* bNode : beacons)
        {
            auto* beacon = bNode ? bNode->GetComponent<HealingBeacon>() : nullptr;
            if (!beacon || !beacon->IsAlive())
                continue;

            const Vector3 aimPoint = bNode->GetWorldPosition() + Vector3(0.0f, 1.2f, 0.0f);
            const float distSq = (aimPoint - muzzleOrigin).LengthSquared();
            if (distSq > bestDistSq)
                continue;

            if (!HasLineOfSight(muzzleOrigin, aimPoint, 0.8f))
                continue;

            bestDistSq = distSq;
            bestTarget = bNode;
            outAimPoint = aimPoint;
            outTargetVelocity = Vector3::ZERO;
        }

        return bestTarget;
    }

    static WeakPtr<Scene> cachedTurretEnemyScene;
    static float cachedTurretEnemyTime = -1.0f;
    static ea::vector<WeakPtr<Node>> cachedTurretEnemies;

    const float sceneTime = scene->GetElapsedTime();
    if (cachedTurretEnemyScene.Get() != scene
        || sceneTime < cachedTurretEnemyTime || (sceneTime - cachedTurretEnemyTime) >= 0.10f)
    {
        cachedTurretEnemyScene = scene;
        cachedTurretEnemyTime = sceneTime;
        cachedTurretEnemies.clear();

        ea::vector<Node*> enemies;
        scene->GetChildrenWithComponent(enemies, Enemy::GetTypeStatic(), true);
        for (Node* eNode : enemies)
            cachedTurretEnemies.push_back(WeakPtr<Node>(eNode));
    }

    for (const WeakPtr<Node>& eWeak : cachedTurretEnemies)
    {
        Node* enemyNode = eWeak.Get();
        auto* enemy = enemyNode ? enemyNode->GetComponent<Enemy>() : nullptr;
        if (!enemy || !enemy->IsAlive())
            continue;

        const Vector3 aimPoint = enemyNode->GetWorldPosition() +
            Vector3(0.0f, enemy->GetHeight() * 0.55f, 0.0f);
        const float distSq = (aimPoint - muzzleOrigin).LengthSquared();
        if (distSq > bestDistSq)
            continue;

        if (!HasLineOfSight(muzzleOrigin, aimPoint, 0.8f))
            continue;

        bestDistSq = distSq;
        bestTarget = enemyNode;
        outAimPoint = aimPoint;
        outTargetVelocity = enemy->GetVelocity();
    }

    return bestTarget;
}

bool AutoTurret::ValidateCachedTarget(Vector3& outAimPoint, Vector3& outTargetVelocity)
{
    Node* tNode = cachedTarget_.Get();
    if (!tNode || !tNode->IsEnabled() || !swivelNode_)
        return false;

    const Vector3 muzzleOrigin = swivelNode_->GetWorldPosition() + Vector3(0.0f, MuzzleHeight, 0.0f);
    const float maxRange = activeWeaponDesc_.range_;

    if (faction_ == TurretFaction::Enemy)
    {
        if (auto* pc = tNode->GetComponent<PlayerController>())
        {
            auto* hp = tNode->GetComponent<Health>();
            if (hp && !hp->IsAlive())
                return false;
            outAimPoint = tNode->GetWorldPosition() + Vector3(0.0f, Tuning::PlayerHeight * 0.55f, 0.0f);
            outTargetVelocity = pc->GetMeasuredVelocity();
            if ((outAimPoint - muzzleOrigin).LengthSquared() > maxRange * maxRange)
                return false;
            if (targetLosTimer_ <= 0.0f)
            {
                cachedTargetLos_ = HasLineOfSight(muzzleOrigin, outAimPoint, 0.5f);
                targetLosTimer_ = 0.12f;
            }
            return cachedTargetLos_;
        }
        if (auto* beacon = tNode->GetComponent<HealingBeacon>())
        {
            if (!beacon->IsAlive())
                return false;
            outAimPoint = tNode->GetWorldPosition() + Vector3(0.0f, 1.2f, 0.0f);
            outTargetVelocity = Vector3::ZERO;
            if ((outAimPoint - muzzleOrigin).LengthSquared() > maxRange * maxRange)
                return false;
            if (targetLosTimer_ <= 0.0f)
            {
                cachedTargetLos_ = HasLineOfSight(muzzleOrigin, outAimPoint, 0.8f);
                targetLosTimer_ = 0.12f;
            }
            return cachedTargetLos_;
        }
        return false;
    }

    auto* enemy = tNode->GetComponent<Enemy>();
    if (!enemy || !enemy->IsAlive())
        return false;

    outAimPoint = tNode->GetWorldPosition() + Vector3(0.0f, enemy->GetHeight() * 0.55f, 0.0f);
    outTargetVelocity = enemy->GetVelocity();
    if ((outAimPoint - muzzleOrigin).LengthSquared() > maxRange * maxRange)
        return false;

    if (targetLosTimer_ <= 0.0f)
    {
        cachedTargetLos_ = HasLineOfSight(muzzleOrigin, outAimPoint, 0.8f);
        targetLosTimer_ = 0.12f;
    }
    return cachedTargetLos_;
}

void AutoTurret::FixedUpdate(float timeStep)
{
    if (tier_ <= 0 || timeStep <= 0.0f)
        return;

    if (!health_ || !health_->IsAlive() || !swivelNode_)
    {
        URHO3D_LOGINFO("AutoTurret '{}': destroyed — head cleared", socketName_.c_str());
        ClearTurretHead();
        return;
    }

    if (weapon_)
    {
        const float rateMult = (faction_ == TurretFaction::Friendly) ? g_gridRateMultiplier : 1.0f;
        weapon_->Update(timeStep * rateMult);
    }

    targetScanTimer_ = Max(0.0f, targetScanTimer_ - timeStep);
    targetLosTimer_ = Max(0.0f, targetLosTimer_ - timeStep);

    Vector3 targetAimPoint;
    Vector3 targetVelocity;
    Node* target = nullptr;
    if (cachedTarget_)
    {
        if (ValidateCachedTarget(targetAimPoint, targetVelocity))
            target = cachedTarget_.Get();
        else
            cachedTarget_.Reset();
    }

    if (targetScanTimer_ <= 0.0f)
    {
        // Periodically rescan for a closer target, or acquire a target when none is locked.
        targetScanTimer_ = 0.14f;
        Vector3 scanAim;
        Vector3 scanVel;
        Node* best = FindTarget(scanAim, scanVel);
        if (best)
        {
            target = best;
            targetAimPoint = scanAim;
            targetVelocity = scanVel;
            cachedTarget_ = best;
            cachedTargetLos_ = true;
            targetLosTimer_ = 0.12f;
        }
    }

    if (!target)
        return;

    const Vector3 headPos = swivelNode_->GetWorldPosition() + Vector3(0.0f, MuzzleHeight, 0.0f);
    Vector3 leadPoint = SolveLeadPosition(headPos, targetAimPoint, targetVelocity,
        activeWeaponDesc_.projectileSpeed_, activeWeaponDesc_.range_);
    const Vector3 flatDelta(leadPoint.x_ - headPos.x_, 0.0f, leadPoint.z_ - headPos.z_);
    if (flatDelta.LengthSquared() > 1e-4f)
    {
        const float desiredYaw = atan2f(flatDelta.x_, flatDelta.z_) / M_DEGTORAD;
        float diff = desiredYaw - currentYaw_;
        while (diff > 180.0f) diff -= 360.0f;
        while (diff < -180.0f) diff += 360.0f;
        const float maxTurn = 240.0f * timeStep;
        currentYaw_ += Clamp(diff, -maxTurn, maxTurn);
        swivelNode_->SetRotation(Quaternion(currentYaw_, Vector3::UP));
    }

    // Solve firing direction from muzzle outside the turret head collision volume.
    const Vector3 toLead = leadPoint - headPos;
    Vector3 aimDir = toLead.LengthSquared() > 1e-6f ? toLead.Normalized()
        : (swivelNode_->GetWorldRotation() * Vector3::FORWARD);
    const Vector3 muzzle = headPos + aimDir * MuzzleForwardOffset;
    leadPoint = SolveLeadPosition(muzzle, targetAimPoint, targetVelocity,
        activeWeaponDesc_.projectileSpeed_, activeWeaponDesc_.range_);

    if (activeWeaponDesc_.gravityScale_ > 0.0f && activeWeaponDesc_.projectileSpeed_ > 0.0f)
    {
        Scene* scene = node_->GetScene();
        auto* physics = scene ? scene->GetComponent<PhysicsWorld>() : nullptr;
        const float gravity = physics ? physics->GetGravity().Length() * activeWeaponDesc_.gravityScale_ : 0.0f;
        aimDir = BallisticAimDirection(muzzle, leadPoint, activeWeaponDesc_.projectileSpeed_, gravity);
        if (gravity > 0.0f && targetVelocity.LengthSquared() >= 1e-4f)
        {
            const float horizSpeed = activeWeaponDesc_.projectileSpeed_ * Vector2(aimDir.x_, aimDir.z_).Length();
            if (horizSpeed > 1e-3f)
            {
                const float horizDist = Vector2(leadPoint.x_ - muzzle.x_, leadPoint.z_ - muzzle.z_).Length();
                const float maxLeadTime = (activeWeaponDesc_.range_ > 0.0f
                    ? (activeWeaponDesc_.range_ / activeWeaponDesc_.projectileSpeed_) : 5.0f) * 1.5f;
                const float flightTime = Clamp(horizDist / horizSpeed, 0.0f, maxLeadTime);
                const Vector3 refinedLead = targetAimPoint + targetVelocity * flightTime;
                aimDir = BallisticAimDirection(muzzle, refinedLead, activeWeaponDesc_.projectileSpeed_, gravity);
            }
        }
    }
    else
    {
        const Vector3 muzzleToLead = leadPoint - muzzle;
        aimDir = muzzleToLead.LengthSquared() > 1e-6f ? muzzleToLead.Normalized() : aimDir;
    }

    // Fire when approximately facing the target.
    const Vector3 forward = swivelNode_->GetWorldRotation() * Vector3::FORWARD;
    const Vector3 flatAim = Vector3(aimDir.x_, 0.0f, aimDir.z_).Normalized();
    if (flatAim.LengthSquared() > 1e-4f && forward.DotProduct(flatAim) < 0.90f)
        return;

    if (weapon_)
    {
        WeaponContext ctx;
        ctx.origin_ = muzzle;
        ctx.direction_ = aimDir;
        ctx.hitMask_ = (faction_ == TurretFaction::Enemy)
            ? (Layer::World | Layer::Player)
            : (Layer::World | Layer::Enemy);
        ctx.owner_ = swivelNode_;
        // Weapon::TryFire handles projectile/hitscan, BeamEffect for Rail, and SoundManager::Play3D.
        weapon_->TryFire(ctx);
    }
}

Node* CreateAutoTurretSocket(Scene* scene, const TurretSocketDesc& desc, MaterialLibrary* materials)
{
    if (!scene)
        return nullptr;

    Context* ctx = scene->GetContext();
    if (!ctx->IsReflected<AutoTurret>())
        AutoTurret::RegisterObject(ctx);

    Node* node = scene->CreateChild(desc.name_.empty() ? "TurretSocket" : desc.name_);
    node->SetWorldPosition(desc.position_);

    auto* turret = node->CreateComponent<AutoTurret>();
    if (turret)
        turret->Setup(desc, materials);

    return node;
}

Node* CreateEnemyAutoTurret(Scene* scene, const TurretSocketDesc& desc, int tier,
    MaterialLibrary* materials)
{
    if (!scene)
        return nullptr;

    Context* ctx = scene->GetContext();
    if (!ctx->IsReflected<AutoTurret>())
        AutoTurret::RegisterObject(ctx);

    Node* node = scene->CreateChild(desc.name_.empty() ? "EnemyTurret" : desc.name_);
    node->SetWorldPosition(desc.position_);

    auto* turret = node->CreateComponent<AutoTurret>();
    if (turret)
        turret->SetupEnemyTurret(desc, tier, materials);

    return node;
}

}
