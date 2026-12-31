#include "World/Outpost.h"

#include <EASTL/array.h>

#include <Urho3D/Core/Context.h>
#include <Urho3D/Core/StringUtils.h>
#include <Urho3D/Graphics/Material.h>
#include <Urho3D/Graphics/Model.h>
#include <Urho3D/Graphics/StaticModel.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Math/Quaternion.h>
#include <Urho3D/Math/Ray.h>
#include <Urho3D/Math/Vector2.h>
#include <Urho3D/Physics/CollisionShape.h>
#include <Urho3D/Physics/PhysicsWorld.h>
#include <Urho3D/Physics/RigidBody.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

#include "Audio/SoundManager.h"
#include "Combat/CombatTuning.h"
#include "Combat/Health.h"
#include "Core/CollisionLayers.h"
#include "Core/MaterialLibrary.h"
#include "Movement/PlayerController.h"
#include "World/AutoTurret.h"
#include "World/CarriedLootDrop.h"
#include "World/CreditPickup.h"
#include "World/Enemy.h"
#include "World/HealPack.h"
#include "World/Progression.h"
#include "World/WeaponDrop.h"

namespace Nr
{

namespace
{

constexpr float BeaconHeight = 160.0f;
constexpr float BeaconClearedHeight = 34.0f;
constexpr float BunkerSize = 24.0f;
constexpr float BunkerHeight = 8.0f;
constexpr float BunkerFoundation = 10.0f;
constexpr float BunkerWallThickness = 1.5f;
constexpr float BunkerDoorWidth = 10.0f;

constexpr float CaptureGainRate = 4.0f;
constexpr float CaptureDecayRate = 8.0f;
constexpr float DefenderSpawnInterval = 10.0f;
constexpr int MaxOrangeTethers = 16;

const Color EnemyBeaconColor(1.00f, 0.36f, 0.12f);
const Color EnemyBeaconEmissive(0.65f, 0.18f, 0.04f);
const Color FriendlyBeaconColor(0.20f, 0.72f, 1.00f);
const Color FriendlyBeaconEmissive(0.08f, 0.38f, 0.75f);
const Color EnemyRingColor(1.00f, 0.42f, 0.12f, 0.24f);
const Color FriendlyRingColor(0.20f, 0.72f, 1.00f, 0.24f);

const char* BeaconMaterialName(RewardCategory category)
{
    switch (category)
    {
    case RewardCategory::TurretBlueprint: return "beaconTurret";
    case RewardCategory::SupportModule: return "beaconSupport";
    case RewardCategory::WeaponsVault: return "beaconWeapons";
    case RewardCategory::SuitLab: return "beaconSuit";
    }
    return "beaconTurret";
}

void AddBunkerBox(Node* parent, const ea::string& name, const Vector3& localPos,
    const Vector3& size, Material* material, ResourceCache* cache)
{
    Node* box = parent->CreateChild(name);
    box->SetPosition(localPos);

    Node* visual = box->CreateChild("Visual");
    visual->SetScale(size);
    auto* model = visual->CreateComponent<StaticModel>();
    model->SetModel(cache ? cache->GetResource<Model>("Models/Box.mdl") : nullptr);
    if (material)
        model->SetMaterial(material);

    auto* body = box->CreateComponent<RigidBody>();
    body->SetMass(0.0f);
    body->SetCollisionLayerAndMask(Layer::World,
        Layer::World | Layer::Player | Layer::Enemy | Layer::Projectile);

    auto* shape = box->CreateComponent<CollisionShape>();
    shape->SetBox(size);
}

void PlaceTether(Node* tether, const Vector3& from, const Vector3& to)
{
    if (!tether)
        return;

    const Vector3 delta = to - from;
    const float len = delta.Length();
    if (len < 0.05f)
    {
        tether->SetEnabled(false);
        return;
    }

    tether->SetWorldPosition((from + to) * 0.5f);
    tether->SetWorldRotation(Quaternion(Vector3::UP, delta / len));
    tether->SetScale(Vector3(0.09f, len, 0.09f));
    tether->SetEnabled(true);
}

} // namespace

Outpost::Outpost(Context* context)
    : LogicComponent(context)
{
    SetUpdateEventMask(USE_UPDATE);
}

void Outpost::RegisterObject(Context* context)
{
    context->AddFactoryReflection<Outpost>("Component/Nr/Outpost");
}

Color Outpost::ColorForCategory(RewardCategory category)
{
    switch (category)
    {
    case RewardCategory::TurretBlueprint: return Color(0.20f, 0.72f, 1.00f);
    case RewardCategory::SupportModule: return Color(0.20f, 0.92f, 0.48f);
    case RewardCategory::WeaponsVault: return Color(1.00f, 0.76f, 0.18f);
    case RewardCategory::SuitLab: return Color(0.85f, 0.28f, 0.96f);
    }
    return Color(0.20f, 0.72f, 1.00f);
}

const char* Outpost::CategoryLabel(RewardCategory category)
{
    switch (category)
    {
    case RewardCategory::TurretBlueprint: return "Tur";
    case RewardCategory::SupportModule: return "Med";
    case RewardCategory::WeaponsVault: return "Wpn";
    case RewardCategory::SuitLab: return "Suit";
    }
    return "Outpost";
}

Vector3 Outpost::SnapToTerrain(const Vector3& pos) const
{
    Scene* scene = node_ ? node_->GetScene() : nullptr;
    auto* physics = scene ? scene->GetComponent<PhysicsWorld>() : nullptr;
    if (!physics)
        return pos;

    PhysicsRaycastResult result;
    physics->RaycastSingle(result, Ray(Vector3(pos.x_, 500.0f, pos.z_), Vector3::DOWN),
        1000.0f, Layer::World);
    if (result.body_)
        return Vector3(pos.x_, result.position_.y_, pos.z_);
    return pos;
}

Vector3 Outpost::SnapToFloorInside(const Vector3& pos, float maxProbeY) const
{
    Scene* scene = node_ ? node_->GetScene() : nullptr;
    auto* physics = scene ? scene->GetComponent<PhysicsWorld>() : nullptr;
    if (!physics)
        return pos;

    PhysicsRaycastResult result;
    physics->RaycastSingle(result, Ray(Vector3(pos.x_, maxProbeY, pos.z_), Vector3::DOWN),
        120.0f, Layer::World);
    if (result.body_)
        return Vector3(pos.x_, result.position_.y_, pos.z_);
    return pos;
}

void Outpost::Setup(const OutpostDesc& desc, Progression* progression, MaterialLibrary* materials,
    int outpostIndex)
{
    desc_ = desc;
    outpostIndex_ = outpostIndex;
    progression_ = progression;
    materials_ = materials;
    outerCleared_ = !desc_.hasOuter_;
    innerCleared_ = false;
    captureProgress_ = 0.0f;
    enemiesInZoneCount_ = 0;
    enemiesInZoneBuf_.clear();
    enemyScanTimer_ = 0.0f;
    lastSceneChildCount_ = 0;
    defenderSpawnTimer_ = DefenderSpawnInterval;
    zoneRingBlue_ = false;

    outerSnappedPos_ = SnapToTerrain(desc_.outerPos_);
    innerSnappedPos_ = SnapToTerrain(desc_.innerPos_);

    if (desc_.hasOuter_)
        BuildOuterLayer();
    BuildInnerLayer();
    BuildSkyBeacon();
}

void Outpost::Start()
{
    Scene* scene = node_ ? node_->GetScene() : nullptr;
    if (!scene)
        return;

    ea::vector<Node*> players;
    scene->GetChildrenWithComponent(players, PlayerController::GetTypeStatic(), true);
    if (!players.empty())
        player_ = players.front();
}

void Outpost::BuildOuterLayer()
{
    Scene* scene = node_ ? node_->GetScene() : nullptr;
    if (!scene)
        return;

    auto* cache = GetSubsystem<ResourceCache>();
    Node* outer = node_->CreateChild("OutpostOuter");
    outer->SetWorldPosition(outerSnappedPos_);
    outerNode_ = outer;

    Node* visual = outer->CreateChild("Visual");
    auto* model = visual->CreateComponent<StaticModel>();
    Model* mesh = cache ? cache->GetResource<Model>("Models/outpost_relay.mdl") : nullptr;
    if (mesh)
    {
        model->SetModel(mesh);
        if (Material* m0 = cache->GetResource<Material>("Materials/outpost_relay_body_Lit.xml"))
            model->SetMaterial(0, m0);
        else if (materials_)
            model->SetMaterial(0, materials_->Get("outpostCore"));
        if (Material* m1 = cache->GetResource<Material>("Materials/outpost_relay_structure_Lit.xml"))
            model->SetMaterial(1, m1);
        if (Material* m2 = cache->GetResource<Material>("Materials/outpost_relay_accent_Lit.xml"))
            model->SetMaterial(2, m2);
    }
    else
    {
        visual->SetPosition(Vector3(0.0f, 2.25f, 0.0f));
        visual->SetScale(Vector3(2.0f, 4.5f, 2.0f));
        model->SetModel(cache ? cache->GetResource<Model>("Models/Cylinder.mdl") : nullptr);
        if (materials_)
            model->SetMaterial(materials_->Get("outpostCore"));
    }

    auto* body = outer->CreateComponent<RigidBody>();
    body->SetMass(0.0f);
    body->SetCollisionLayerAndMask(Layer::Enemy,
        Layer::World | Layer::Player | Layer::Enemy | Layer::Projectile);

    auto* shape = outer->CreateComponent<CollisionShape>();
    shape->SetBox(Vector3(2.4f, 4.5f, 2.4f), Vector3(0.0f, 2.25f, 0.0f));

    auto* hp = outer->CreateComponent<Health>();
    hp->SetMax(desc_.outerHealth_ > 0.0f ? desc_.outerHealth_ : 180.0f, true);
    outerHealth_ = hp;
    // Outer caches are intentionally unprotected (0 defenders) so players can blast the box
    // from afar and skim through to snatch the dropped loot.
}

void Outpost::BuildInnerLayer()
{
    Scene* scene = node_ ? node_->GetScene() : nullptr;
    if (!scene)
        return;

    auto* cache = GetSubsystem<ResourceCache>();
    Material* wallMat = materials_ ? materials_->Get("outpostWall") : nullptr;

    Node* bunker = node_->CreateChild("VaultBunker");
    bunker->SetWorldPosition(innerSnappedPos_);
    bunker->SetWorldRotation(Quaternion(desc_.yaw_, Vector3::UP));

    const float half = BunkerSize * 0.5f;
    const float wallTotalH = BunkerHeight + BunkerFoundation;
    const float wallLocalY = (BunkerHeight - BunkerFoundation) * 0.5f;
    const float wallOffset = half - BunkerWallThickness * 0.5f;

    // Back wall (-Z), Left wall (-X), Right wall (+X)
    AddBunkerBox(bunker, "VaultWallBack", Vector3(0.0f, wallLocalY, -wallOffset),
        Vector3(BunkerSize, wallTotalH, BunkerWallThickness), wallMat, cache);
    AddBunkerBox(bunker, "VaultWallLeft", Vector3(-wallOffset, wallLocalY, 0.0f),
        Vector3(BunkerWallThickness, wallTotalH, BunkerSize), wallMat, cache);
    AddBunkerBox(bunker, "VaultWallRight", Vector3(wallOffset, wallLocalY, 0.0f),
        Vector3(BunkerWallThickness, wallTotalH, BunkerSize), wallMat, cache);

    // Front doorway (+Z local) flanks leaving a 10 m wide ski/breach opening.
    const float flankW = (BunkerSize - BunkerDoorWidth) * 0.5f;
    const float flankX = BunkerDoorWidth * 0.5f + flankW * 0.5f;
    AddBunkerBox(bunker, "VaultWallFrontL", Vector3(-flankX, wallLocalY, wallOffset),
        Vector3(flankW, wallTotalH, BunkerWallThickness), wallMat, cache);
    AddBunkerBox(bunker, "VaultWallFrontR", Vector3(flankX, wallLocalY, wallOffset),
        Vector3(flankW, wallTotalH, BunkerWallThickness), wallMat, cache);

    // Indestructible Capture Point Beacon inside bunker (Layer::World, no Health component).
    Node* core = node_->CreateChild("OutpostVaultCore");
    core->SetWorldPosition(innerSnappedPos_);
    core->SetWorldRotation(Quaternion(desc_.yaw_, Vector3::UP));
    innerCoreNode_ = core;

    innerBeaconMaterial_ = MaterialLibrary::CreateSolid(context_,
        EnemyBeaconColor, 0.38f, 0.25f, EnemyBeaconEmissive);

    Node* visual = core->CreateChild("Visual");
    auto* model = visual->CreateComponent<StaticModel>();
    Model* mesh = cache ? cache->GetResource<Model>("Models/outpost_vault_core.mdl") : nullptr;
    if (mesh)
    {
        model->SetModel(mesh);
        if (innerBeaconMaterial_)
            model->SetMaterial(0, innerBeaconMaterial_);
        if (Material* m1 = cache->GetResource<Material>("Materials/outpost_vault_core_structure_Lit.xml"))
            model->SetMaterial(1, m1);
        if (model->GetNumGeometries() > 2 && innerBeaconMaterial_)
            model->SetMaterial(2, innerBeaconMaterial_);
    }
    else
    {
        visual->SetPosition(Vector3(0.0f, 2.0f, 0.0f));
        visual->SetScale(Vector3(3.2f, 4.0f, 3.2f));
        model->SetModel(cache ? cache->GetResource<Model>("Models/Box.mdl") : nullptr);
        if (innerBeaconMaterial_)
            model->SetMaterial(innerBeaconMaterial_);
    }

    auto* body = core->CreateComponent<RigidBody>();
    body->SetMass(0.0f);
    body->SetCollisionLayerAndMask(Layer::World,
        Layer::World | Layer::Player | Layer::Enemy | Layer::Projectile);

    auto* shape = core->CreateComponent<CollisionShape>();
    shape->SetBox(Vector3(3.2f, 4.0f, 3.2f), Vector3(0.0f, 2.0f, 0.0f));

    // Ground disc visual cue showing the 11.5 m capture radius.
    Node* zoneRing = node_->CreateChild("CaptureZoneRing");
    zoneRing->SetWorldPosition(innerSnappedPos_ + Vector3(0.0f, 0.08f, 0.0f));
    zoneRing->SetScale(Vector3(CaptureRadius * 2.0f, 0.10f, CaptureRadius * 2.0f));
    zoneRingNode_ = zoneRing;

    auto* ringModel = zoneRing->CreateComponent<StaticModel>();
    ringModel->SetModel(cache ? cache->GetResource<Model>("Models/Cylinder.mdl") : nullptr);
    ringModel->SetCastShadows(false);
    zoneRingMaterial_ = MaterialLibrary::CreateUnlitAlpha(context_, EnemyRingColor);
    if (zoneRingMaterial_)
        ringModel->SetMaterial(zoneRingMaterial_);

    BuildTethers();

    // Roof added before SpawnDefenders is safe because SpawnDefenders uses SnapToFloorInside
    // below VaultRoof (y + 5.0 m). Keeping roof after initial spawn as well for clarity.
    SpawnDefenders(innerSnappedPos_, Max(1, desc_.defenderCount_));

    AddBunkerBox(bunker, "VaultRoof", Vector3(0.0f, BunkerHeight + 0.75f, 0.0f),
        Vector3(BunkerSize + 1.0f, 1.5f, BunkerSize + 1.0f), wallMat, cache);

    BuildEnemyTurrets();
}

void Outpost::BuildEnemyTurrets()
{
    for (const WeakPtr<Node>& oldTurret : enemyTurrets_)
    {
        if (oldTurret)
            oldTurret->Remove();
    }
    enemyTurrets_.clear();

    Scene* scene = node_ ? node_->GetScene() : nullptr;
    if (!scene || desc_.turretCount_ <= 0)
        return;

    const Quaternion yawRot(desc_.yaw_, Vector3::UP);
    for (int i = 0; i < desc_.turretCount_; ++i)
    {
        const float side = (i % 2 == 0) ? -1.0f : 1.0f;
        const int row = i / 2;
        const Vector3 localPos(side * (14.0f + static_cast<float>(row) * 5.0f), 0.0f,
            15.0f + static_cast<float>(row) * 6.0f);
        const Vector3 worldPos = SnapToTerrain(innerSnappedPos_ + yawRot * localPos);

        TurretSocketDesc td;
        td.name_ = Format("%s_Turret%d", desc_.name_.c_str(), i + 1);
        td.position_ = worldPos;
        td.yaw_ = desc_.yaw_;

        if (Node* turretNode = CreateEnemyAutoTurret(scene, td, desc_.tier_, materials_.Get()))
            enemyTurrets_.push_back(WeakPtr<Node>(turretNode));
    }
}

void Outpost::BuildTethers()
{
    auto* cache = GetSubsystem<ResourceCache>();
    Model* cyl = cache ? cache->GetResource<Model>("Models/Cylinder.mdl") : nullptr;

    blueTetherMaterial_ = MaterialLibrary::CreateUnlitAlpha(context_, Color(0.20f, 0.72f, 1.00f, 0.48f));
    orangeTetherMaterial_ = MaterialLibrary::CreateUnlitAlpha(context_, Color(1.00f, 0.48f, 0.12f, 0.48f));

    Node* bt = node_->CreateChild("BlueTether");
    auto* btModel = bt->CreateComponent<StaticModel>();
    btModel->SetModel(cyl);
    btModel->SetCastShadows(false);
    if (blueTetherMaterial_)
        btModel->SetMaterial(blueTetherMaterial_);
    bt->SetEnabled(false);
    blueTether_ = bt;

    orangeTethers_.clear();
    orangeTethers_.reserve(MaxOrangeTethers);
    for (int i = 0; i < MaxOrangeTethers; ++i)
    {
        Node* ot = node_->CreateChild("OrangeTether");
        auto* otModel = ot->CreateComponent<StaticModel>();
        otModel->SetModel(cyl);
        otModel->SetCastShadows(false);
        if (orangeTetherMaterial_)
            otModel->SetMaterial(orangeTetherMaterial_);
        ot->SetEnabled(false);
        orangeTethers_.push_back(WeakPtr<Node>(ot));
    }
}

void Outpost::BuildSkyBeacon()
{
    auto* cache = GetSubsystem<ResourceCache>();
    Node* beacon = node_->CreateChild("SkyBeacon");
    beacon->SetWorldPosition(innerSnappedPos_ + Vector3(0.0f, BeaconHeight * 0.5f, 0.0f));
    beacon->SetScale(Vector3(3.2f, BeaconHeight, 3.2f));
    beaconNode_ = beacon;

    auto* model = beacon->CreateComponent<StaticModel>();
    model->SetModel(cache ? cache->GetResource<Model>("Models/Cylinder.mdl") : nullptr);
    model->SetCastShadows(false);
    if (materials_)
    {
        if (Material* base = materials_->Get(BeaconMaterialName(desc_.category_)))
        {
            beaconMaterial_ = base->Clone();
            model->SetMaterial(beaconMaterial_);
        }
    }
}

void Outpost::SpawnDefenders(const Vector3& anchor, int count)
{
    Scene* scene = node_ ? node_->GetScene() : nullptr;
    if (!scene)
        return;

    const Quaternion yawRot(desc_.yaw_, Vector3::UP);
    for (int i = 0; i < count; ++i)
    {
        EnemyDesc ed;
        ed.guardOnly_ = true;

        if (desc_.tier_ >= 3 && i == count - 1)
        {
            ed.kind_ = EnemyKind::Heavy;
            ed.weapon_ = EnemyWeapon::HeavyCannon;
            ed.health_ = 360.0f;
            ed.speed_ = 2.6f;
            ed.sightRange_ = 90.0f;
        }
        else if (desc_.tier_ >= 2 && (i == count - 1 || i == count - 2))
        {
            ed.kind_ = EnemyKind::Elite;
            ed.weapon_ = EnemyWeapon::Spinfusor;
            ed.health_ = 100.0f;
            ed.sightRange_ = 130.0f;
        }
        else
        {
            ed.kind_ = EnemyKind::Rookie;
            ed.weapon_ = (i % 3 == 2) ? EnemyWeapon::GrenadeLauncher : EnemyWeapon::Chaingun;
            ed.health_ = 60.0f;
            ed.sightRange_ = 85.0f;
        }

        const float angle = (float)i * (2.0f * M_PI / (float)Max(count, 1));
        const float radius = (i == 0 ? 6.5f : 8.5f);
        Vector3 localOffset(cosf(angle) * radius, 0.0f, sinf(angle) * radius);
        localOffset.z_ = Max(localOffset.z_, -5.5f) + 5.0f; // bias toward open front doorway

        // Probe from below VaultRoof (y + 5.0 m) so defenders never spawn on top of the bunker roof.
        const Vector3 pos = SnapToFloorInside(anchor + yawRot * localOffset, innerSnappedPos_.y_ + 5.0f);
        Material* bodyMat = nullptr;
        if (materials_)
            bodyMat = materials_->Get(ed.kind_ == EnemyKind::Rookie ? "enemyRookie" : "enemyElite");

        if (Node* enemyNode = CreateEnemy(scene, ed, { pos }, nullptr, bodyMat))
        {
            enemyNode->SetWorldPosition(pos);
            defenders_.push_back(WeakPtr<Node>(enemyNode));
        }
    }
}

void Outpost::SpawnReinforcements(int count)
{
    Scene* scene = node_ ? node_->GetScene() : nullptr;
    if (!scene || count <= 0)
        return;

    const Quaternion yawRot(desc_.yaw_, Vector3::UP);
    for (int i = 0; i < count; ++i)
    {
        EnemyDesc ed;
        ed.guardOnly_ = true;

        // Reinforcements are Rookie (Chaingun/Grenade) or 1 Rookie + 1 Elite on tier >= 2; never Swarmers.
        if (desc_.tier_ >= 2 && i == 1)
        {
            ed.kind_ = EnemyKind::Elite;
            ed.weapon_ = EnemyWeapon::Spinfusor;
            ed.health_ = 100.0f;
            ed.sightRange_ = 130.0f;
        }
        else
        {
            ed.kind_ = EnemyKind::Rookie;
            ed.weapon_ = (Random(0.0f, 1.0f) < 0.35f) ? EnemyWeapon::GrenadeLauncher : EnemyWeapon::Chaingun;
            ed.health_ = 60.0f;
            ed.sightRange_ = 85.0f;
        }

        const Vector3 spawnPos = SnapToTerrain(
            innerSnappedPos_ + yawRot * Vector3(Random(-9.0f, 9.0f), 0.0f, Random(15.0f, 22.0f)));
        const Vector3 wp0 = innerSnappedPos_ + yawRot * Vector3(Random(-2.5f, 2.5f), 0.0f, 12.5f);
        const Vector3 wp1 = innerSnappedPos_ + yawRot * Vector3(Random(-3.5f, 3.5f), 0.0f, Random(0.0f, 4.0f));

        Material* bodyMat = materials_
            ? materials_->Get(ed.kind_ == EnemyKind::Rookie ? "enemyRookie" : "enemyElite")
            : nullptr;

        if (Node* enemyNode = CreateEnemy(scene, ed, { wp0, wp1 }, nullptr, bodyMat))
        {
            enemyNode->SetWorldPosition(spawnPos);
            defenders_.push_back(WeakPtr<Node>(enemyNode));
        }
    }
}

void Outpost::RestoreFromExpiry()
{
    innerCleared_ = false;
    captureProgress_ = 0.0f;
    enemiesInZoneCount_ = 0;
    enemiesInZoneBuf_.clear();
    enemyScanTimer_ = 0.0f;
    lastSceneChildCount_ = 0;
    defenderSpawnTimer_ = DefenderSpawnInterval;

    if (innerBeaconMaterial_)
    {
        innerBeaconMaterial_->SetShaderParameter("MatDiffColor", EnemyBeaconColor);
        innerBeaconMaterial_->SetShaderParameter("MatEmissiveColor", EnemyBeaconEmissive);
    }
    if (zoneRingMaterial_)
    {
        zoneRingBlue_ = false;
        zoneRingMaterial_->SetShaderParameter("MatDiffColor", EnemyRingColor);
    }

    if (beaconNode_)
    {
        beaconNode_->SetWorldPosition(innerSnappedPos_ + Vector3(0.0f, BeaconHeight * 0.5f, 0.0f));
        beaconNode_->SetScale(Vector3(3.2f, BeaconHeight, 3.2f));
        if (beaconMaterial_)
        {
            Color c = ColorForCategory(desc_.category_);
            c.a_ = 0.32f;
            beaconMaterial_->SetShaderParameter("MatDiffColor", c);
        }
    }

    if (desc_.hasOuter_)
    {
        outerCleared_ = false;
        if (outerNode_)
            outerNode_->SetEnabled(true);
        if (outerHealth_)
            outerHealth_->SetMax(desc_.outerHealth_ > 0.0f ? desc_.outerHealth_ : 180.0f, true);
    }

    // Prune dead defenders and top back up to initial defender count (spawning inside under VaultRoof).
    for (unsigned i = 0; i < defenders_.size();)
    {
        Node* dNode = defenders_[i].Get();
        auto* enemy = dNode ? dNode->GetComponent<Enemy>() : nullptr;
        if (!enemy || !enemy->IsAlive())
        {
            defenders_[i] = defenders_.back();
            defenders_.pop_back();
            continue;
        }
        ++i;
    }

    const int targetDefenders = Max(1, desc_.defenderCount_);
    const int missing = Max(0, targetDefenders - static_cast<int>(defenders_.size()));
    if (missing > 0)
        SpawnDefenders(innerSnappedPos_, missing);

    BuildEnemyTurrets();

    URHO3D_LOGINFO("Outpost '{}' restored to enemy control after dropped loot expired",
        desc_.name_.c_str());
}

void Outpost::Update(float timeStep)
{
    if (!player_)
    {
        if (Scene* scene = node_ ? node_->GetScene() : nullptr)
        {
            ea::vector<Node*> players;
            scene->GetChildrenWithComponent(players, PlayerController::GetTypeStatic(), true);
            if (!players.empty())
                player_ = players.front();
        }
    }

    if (!outerCleared_)
    {
        const bool destroyed = outerHealth_ && !outerHealth_->IsAlive();
        if (destroyed)
            CompleteOuterLayer();
    }

    if (innerCleared_)
        return;

    bool playerAlive = false;
    bool playerInZone = false;
    float playerHorizDist = M_LARGE_VALUE;
    if (player_)
    {
        auto* pHealth = player_->GetComponent<Health>();
        playerAlive = !pHealth || pHealth->IsAlive();
        const Vector3 pDelta = player_->GetWorldPosition() - innerSnappedPos_;
        playerHorizDist = Vector2(pDelta.x_, pDelta.z_).Length();
        if (playerAlive && playerHorizDist <= CaptureRadius && Abs(pDelta.y_) <= CaptureVerticalMargin)
            playerInZone = true;
    }

    if (Scene* scene = node_ ? node_->GetScene() : nullptr)
    {
        enemyScanTimer_ -= timeStep;
        const unsigned childCount = scene->GetNumChildren(false);
        const bool forcePlayerZoneRescan = playerInZone && (childCount != lastSceneChildCount_);
        lastSceneChildCount_ = childCount;
        if (forcePlayerZoneRescan)
            enemyScanTimer_ = 0.0f;

        if (enemyScanTimer_ <= 0.0f)
        {
            enemyScanTimer_ = 0.12f;
            enemiesInZoneBuf_.clear();

            static WeakPtr<Scene> cachedOutpostEnemyScene;
            static float cachedOutpostEnemyTime = -1.0f;
            static ea::vector<WeakPtr<Node>> cachedOutpostEnemies;

            const float sceneTime = scene->GetElapsedTime();
            if (forcePlayerZoneRescan || cachedOutpostEnemyScene.Get() != scene
                || sceneTime < cachedOutpostEnemyTime || (sceneTime - cachedOutpostEnemyTime) >= 0.10f)
            {
                cachedOutpostEnemyScene = scene;
                cachedOutpostEnemyTime = sceneTime;
                cachedOutpostEnemies.clear();
                enemyScanBuf_.clear();
                scene->GetChildrenWithComponent(enemyScanBuf_, Enemy::GetTypeStatic(), true);
                for (Node* eNode : enemyScanBuf_)
                    cachedOutpostEnemies.push_back(WeakPtr<Node>(eNode));
            }

            for (const WeakPtr<Node>& eWeak : cachedOutpostEnemies)
            {
                Node* eNode = eWeak.Get();
                auto* enemy = eNode ? eNode->GetComponent<Enemy>() : nullptr;
                if (!enemy || !enemy->IsAlive())
                    continue;
                const Vector3 eDelta = eNode->GetWorldPosition() - innerSnappedPos_;
                const float horiz = Vector2(eDelta.x_, eDelta.z_).Length();
                if (horiz <= CaptureRadius && Abs(eDelta.y_) <= CaptureVerticalMargin)
                    enemiesInZoneBuf_.push_back(WeakPtr<Node>(eNode));
            }
        }
        else
        {
            // Keep existing in-zone list accurate immediately when enemies die or leave the zone.
            for (unsigned i = 0; i < enemiesInZoneBuf_.size();)
            {
                Node* eNode = enemiesInZoneBuf_[i].Get();
                auto* enemy = eNode ? eNode->GetComponent<Enemy>() : nullptr;
                if (!enemy || !enemy->IsAlive())
                {
                    enemiesInZoneBuf_[i] = enemiesInZoneBuf_.back();
                    enemiesInZoneBuf_.pop_back();
                    continue;
                }
                const Vector3 eDelta = eNode->GetWorldPosition() - innerSnappedPos_;
                const float horiz = Vector2(eDelta.x_, eDelta.z_).Length();
                if (horiz > CaptureRadius || Abs(eDelta.y_) > CaptureVerticalMargin)
                {
                    enemiesInZoneBuf_[i] = enemiesInZoneBuf_.back();
                    enemiesInZoneBuf_.pop_back();
                    continue;
                }
                ++i;
            }
        }
    }
    enemiesInZoneCount_ = static_cast<int>(enemiesInZoneBuf_.size());

    float rate = 0.0f;
    if (playerInZone && enemiesInZoneBuf_.empty())
        rate = CaptureGainRate;
    else if (!playerInZone && !enemiesInZoneBuf_.empty())
        rate = -CaptureDecayRate;

    captureProgress_ = Clamp(captureProgress_ + rate * timeStep, 0.0f, 100.0f);

    if (zoneRingMaterial_)
    {
        const bool showBlue = rate > 0.0f;
        if (showBlue != zoneRingBlue_)
        {
            zoneRingBlue_ = showBlue;
            zoneRingMaterial_->SetShaderParameter("MatDiffColor",
                showBlue ? FriendlyRingColor : EnemyRingColor);
        }
    }

    if (captureProgress_ >= 100.0f)
    {
        CompleteInnerLayer();
        return;
    }

    const Vector3 beaconAnchor = innerSnappedPos_ + Vector3(0.0f, 2.2f, 0.0f);
    if (blueTether_)
    {
        if (playerInZone && player_)
            PlaceTether(blueTether_, player_->GetWorldPosition() + Vector3(0.0f, 1.1f, 0.0f), beaconAnchor);
        else
            blueTether_->SetEnabled(false);
    }

    const bool showOrange = playerInZone || captureProgress_ > 0.0f;
    unsigned usedOrange = 0;
    if (showOrange)
    {
        for (const WeakPtr<Node>& eWeak : enemiesInZoneBuf_)
        {
            Node* eNode = eWeak.Get();
            if (!eNode)
                continue;
            if (usedOrange >= orangeTethers_.size())
                break;
            PlaceTether(orangeTethers_[usedOrange],
                eNode->GetWorldPosition() + Vector3(0.0f, 1.1f, 0.0f), beaconAnchor);
            ++usedOrange;
        }
    }
    for (unsigned i = usedOrange; i < orangeTethers_.size(); ++i)
    {
        if (orangeTethers_[i])
            orangeTethers_[i]->SetEnabled(false);
    }

    // Prune dead defenders and detect engagement for 10 s reinforcement waves.
    bool anyDefenderHit = false;
    for (unsigned i = 0; i < defenders_.size();)
    {
        Node* dNode = defenders_[i].Get();
        auto* enemy = dNode ? dNode->GetComponent<Enemy>() : nullptr;
        if (!enemy || !enemy->IsAlive())
        {
            defenders_[i] = defenders_.back();
            defenders_.pop_back();
            continue;
        }
        if (enemy->GetDamageFlash() > 0.0f)
            anyDefenderHit = true;
        ++i;
    }

    const bool engaged = (playerAlive && playerHorizDist <= CaptureRadius + 28.5f)
        || captureProgress_ > 0.0f
        || (anyDefenderHit && playerAlive && playerHorizDist <= 80.0f);

    if (engaged)
    {
        defenderSpawnTimer_ -= timeStep;
        if (defenderSpawnTimer_ <= 0.0f)
        {
            defenderSpawnTimer_ = DefenderSpawnInterval;
            const int maxAlive = Max(4, desc_.defenderCount_ + 2);
            const int aliveCount = static_cast<int>(defenders_.size());
            if (aliveCount < maxAlive)
                SpawnReinforcements(Min(2, maxAlive - aliveCount));
        }
    }
}

void Outpost::CompleteOuterLayer()
{
    outerCleared_ = true;

    if (Scene* scene = node_ ? node_->GetScene() : nullptr)
    {
        const int totalCredits = Max(0, desc_.outerCredits_);
        if (totalCredits > 0)
        {
            const int c0 = totalCredits / 3;
            const int c1 = totalCredits / 3;
            const int c2 = totalCredits - c0 - c1;
            if (c0 > 0)
                SpawnCreditPickup(scene, outerSnappedPos_ + Vector3(-1.8f, 0.4f, 0.0f), c0,
                    progression_.Get(), outpostIndex_);
            if (c1 > 0)
                SpawnCreditPickup(scene, outerSnappedPos_ + Vector3(1.8f, 0.4f, 0.0f), c1,
                    progression_.Get(), outpostIndex_);
            if (c2 > 0)
                SpawnCreditPickup(scene, outerSnappedPos_ + Vector3(0.0f, 0.4f, 1.8f), c2,
                    progression_.Get(), outpostIndex_);
        }

        SpawnHealPack(scene, outerSnappedPos_ + Vector3(0.0f, 0.4f, -1.8f));
        const WeaponDesc minorDrop = (desc_.tier_ >= 2) ? CombatTuning::Spinfusor() : CombatTuning::Chaingun();
        SpawnWeaponDrop(scene, outerSnappedPos_ + Vector3(0.0f, 0.4f, 0.0f),
            minorDrop, Max(1, minorDrop.maxAmmo_ / 2), false);
    }

    if (outerNode_)
        outerNode_->SetEnabled(false);

    if (auto* sounds = GetSubsystem<SoundManager>())
        sounds->Play2D("blueprint_unlock", 0.55f, 1.25f);

    const ea::string msg = Format("{} Outer Cache broken — loot dropped!", desc_.name_.c_str());
    URHO3D_LOGINFO("{}", msg.c_str());
    if (onCleared)
        onCleared(msg, false);
}

void Outpost::CompleteInnerLayer()
{
    innerCleared_ = true;
    captureProgress_ = 100.0f;
    enemiesInZoneCount_ = 0;

    if (blueTether_)
        blueTether_->SetEnabled(false);
    for (const WeakPtr<Node>& tether : orangeTethers_)
    {
        if (tether)
            tether->SetEnabled(false);
    }

    // Deactivate surviving enemy outpost turrets belonging to this outpost.
    for (const WeakPtr<Node>& tNode : enemyTurrets_)
    {
        if (auto* turret = tNode ? tNode->GetComponent<AutoTurret>() : nullptr)
            turret->ClearTurretHead();
    }

    if (innerBeaconMaterial_)
    {
        innerBeaconMaterial_->SetShaderParameter("MatDiffColor", FriendlyBeaconColor);
        innerBeaconMaterial_->SetShaderParameter("MatEmissiveColor", FriendlyBeaconEmissive);
    }
    if (zoneRingMaterial_)
    {
        zoneRingBlue_ = true;
        zoneRingMaterial_->SetShaderParameter("MatDiffColor", FriendlyRingColor);
    }

    if (progression_)
        progression_->AddCarriedCredits(desc_.innerCredits_, outpostIndex_);

    BlueprintId unlockedId = BlueprintId::TurretPulse;
    ea::string unlockedLabel;
    bool gotBlueprint = false;
    const unsigned seed = static_cast<unsigned>(desc_.tier_ * 131 +
        Abs((int)desc_.center_.x_) * 17 + Abs((int)desc_.center_.z_) * 31);

    Scene* scene = node_ ? node_->GetScene() : nullptr;
    if (progression_)
    {
        ea::array<bool, Progression::Count> excludedMask{};
        CollectExcludedBlueprintMask(scene, excludedMask);
        gotBlueprint = progression_->CarryBlueprintForOutpost(desc_.category_, desc_.tier_, seed,
            outpostIndex_, &excludedMask, &unlockedId, &unlockedLabel);
    }

    ea::string msg;
    if (gotBlueprint)
    {
        WeaponDesc dropWeapon;
        if (scene && Progression::GetWeaponDescForBlueprint(unlockedId, dropWeapon))
            SpawnWeaponDrop(scene, innerSnappedPos_ + Vector3(0.0f, 0.4f, 2.5f), dropWeapon, dropWeapon.maxAmmo_, false);

        msg = Format("{} Control Point Captured! +{} Cr | Looted: {} (Return to Base to activate)",
            desc_.name_.c_str(), desc_.innerCredits_, unlockedLabel.c_str());
    }
    else
    {
        constexpr int FallbackBonusCredits = 200;
        if (progression_)
            progression_->AddCarriedCredits(FallbackBonusCredits, outpostIndex_);
        if (scene)
        {
            SpawnHealPack(scene, innerSnappedPos_ + Vector3(1.5f, 0.4f, 2.0f));
            const WeaponDesc bonus = CombatTuning::HeavySpinfusor();
            SpawnWeaponDrop(scene, innerSnappedPos_ + Vector3(-1.5f, 0.4f, 2.0f), bonus, bonus.maxAmmo_, false);
        }
        msg = Format("{} Control Point Captured! +{} Cr (+{} Cr bonus)",
            desc_.name_.c_str(), desc_.innerCredits_, FallbackBonusCredits);
    }

    if (beaconNode_)
    {
        beaconNode_->SetWorldPosition(innerSnappedPos_ + Vector3(0.0f, BeaconClearedHeight * 0.5f, 0.0f));
        beaconNode_->SetScale(Vector3(1.1f, BeaconClearedHeight, 1.1f));
        if (beaconMaterial_)
        {
            Color c = FriendlyBeaconColor;
            c.a_ = 0.12f;
            beaconMaterial_->SetShaderParameter("MatDiffColor", c);
        }
    }

    if (auto* sounds = GetSubsystem<SoundManager>())
        sounds->Play2D("blueprint_unlock", 0.85f);

    URHO3D_LOGINFO("{}", msg.c_str());
    if (onCleared)
        onCleared(msg, gotBlueprint);
}

bool Outpost::GetCaptureHudInfo(const Vector3& playerPos, bool& outInZone, float& outProgress,
    bool& outContested, bool& outLosing, int& outDefenders, ea::string& outName) const
{
    outProgress = captureProgress_;
    outDefenders = enemiesInZoneCount_;
    outName = desc_.name_;

    if (innerCleared_)
    {
        outInZone = false;
        outContested = false;
        outLosing = false;
        return false;
    }

    const Vector3 delta = playerPos - innerSnappedPos_;
    const float horiz = Vector2(delta.x_, delta.z_).Length();
    const float absDy = Abs(delta.y_);

    outInZone = (horiz <= CaptureRadius && absDy <= CaptureVerticalMargin);
    outContested = outInZone && (enemiesInZoneCount_ > 0);
    outLosing = !outInZone && (enemiesInZoneCount_ > 0) && (captureProgress_ > 0.0f);

    const bool nearOutpost = outInZone || (horiz <= CaptureRadius + 8.0f && absDy <= CaptureVerticalMargin + 4.0f);
    return outInZone || (nearOutpost && captureProgress_ > 0.0f);
}

MinimapMarker Outpost::GetMinimapMarker() const
{
    MinimapMarker m;
    m.pos_ = innerSnappedPos_;
    m.color_ = innerCleared_ ? FriendlyBeaconColor : ColorForCategory(desc_.category_);
    m.label_ = Format("{} T{}", CategoryLabel(desc_.category_), desc_.tier_);
    m.tier_ = desc_.tier_;
    m.cleared_ = innerCleared_;
    return m;
}

Node* CreateOutpost(Scene* scene, const OutpostDesc& desc, Progression* progression,
    MaterialLibrary* materials, int outpostIndex)
{
    if (!scene)
        return nullptr;

    Context* ctx = scene->GetContext();
    if (!ctx->IsReflected<Outpost>())
        Outpost::RegisterObject(ctx);

    Node* node = scene->CreateChild(desc.name_.empty() ? "Outpost" : desc.name_);
    node->SetWorldPosition(desc.center_);

    auto* outpost = node->CreateComponent<Outpost>();
    if (outpost)
        outpost->Setup(desc, progression, materials, outpostIndex);

    return node;
}

Node* CreateStrongholdBeacon(Scene* scene, const Vector3& position, MaterialLibrary* materials)
{
    if (!scene)
        return nullptr;

    auto* cache = scene->GetContext()->GetSubsystem<ResourceCache>();
    Node* beacon = scene->CreateChild("StrongholdBeacon");
    beacon->SetWorldPosition(position + Vector3(0.0f, BeaconHeight * 0.5f, 0.0f));
    beacon->SetScale(Vector3(4.2f, BeaconHeight, 4.2f));

    auto* model = beacon->CreateComponent<StaticModel>();
    model->SetModel(cache ? cache->GetResource<Model>("Models/Cylinder.mdl") : nullptr);
    model->SetCastShadows(false);
    if (materials)
        model->SetMaterial(materials->Get("beaconStronghold"));

    return beacon;
}

ea::vector<MinimapMarker> CollectOutpostMinimapMarkers(Scene* scene, const LevelDesc& level,
    bool strongholdCleared)
{
    ea::vector<MinimapMarker> markers;

    if (level.hasBaseZone_)
    {
        MinimapMarker base;
        base.pos_ = level.baseZone_.centre_;
        base.color_ = Color(0.25f, 0.65f, 1.00f);
        base.label_ = "BASE A";
        base.tier_ = 1;
        base.cleared_ = false;
        markers.push_back(base);
    }

    if (scene)
    {
        ea::vector<Node*> outposts;
        scene->GetChildrenWithComponent(outposts, Outpost::GetTypeStatic(), true);
        for (Node* node : outposts)
        {
            if (auto* outpost = node ? node->GetComponent<Outpost>() : nullptr)
                markers.push_back(outpost->GetMinimapMarker());
        }

        ea::vector<Node*> lootDrops;
        scene->GetChildrenWithComponent(lootDrops, CarriedLootDrop::GetTypeStatic(), true);
        for (Node* node : lootDrops)
        {
            auto* drop = node ? node->GetComponent<CarriedLootDrop>() : nullptr;
            if (!drop || drop->IsDone() || !node->IsEnabled())
                continue;

            MinimapMarker lm;
            lm.pos_ = node->GetWorldPosition();
            lm.color_ = Color(1.00f, 0.35f, 0.88f);
            lm.label_ = "LOOT";
            lm.tier_ = 2;
            lm.cleared_ = false;
            markers.push_back(lm);
        }
    }

    if (level.hasStronghold_)
    {
        MinimapMarker sh;
        sh.pos_ = level.stronghold_.corePosition_;
        sh.color_ = Color(1.00f, 0.22f, 0.18f);
        sh.label_ = "BOSS B";
        sh.tier_ = 3;
        sh.cleared_ = strongholdCleared;
        markers.push_back(sh);
    }

    return markers;
}

}
