#include "World/Outpost.h"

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

#include "Audio/SoundManager.h"
#include "Combat/CombatTuning.h"
#include "Combat/Health.h"
#include "Core/CollisionLayers.h"
#include "Core/MaterialLibrary.h"
#include "Movement/PlayerController.h"
#include "Ui/DebugOverlay.h"
#include "World/Enemy.h"
#include "World/HealPack.h"
#include "World/Progression.h"
#include "World/WeaponDrop.h"

namespace Nr
{

namespace
{

constexpr float SkimCaptureHorizontalRadius = 4.5f;
constexpr float SkimCaptureVerticalRadius = 6.5f;
constexpr float BeaconHeight = 160.0f;
constexpr float BeaconClearedHeight = 34.0f;
constexpr float BunkerSize = 24.0f;
constexpr float BunkerHeight = 8.0f;
constexpr float BunkerFoundation = 10.0f;
constexpr float BunkerWallThickness = 1.5f;
constexpr float BunkerDoorWidth = 10.0f;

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

void Outpost::Setup(const OutpostDesc& desc, Progression* progression, MaterialLibrary* materials)
{
    desc_ = desc;
    progression_ = progression;
    materials_ = materials;
    outerCleared_ = !desc_.hasOuter_;
    innerCleared_ = false;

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

    const int outerDefenders = desc_.tier_ >= 2 ? 2 : 1;
    SpawnDefenders(outerSnappedPos_, outerDefenders, true);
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

    // Vault Core inside bunker
    Node* core = node_->CreateChild("OutpostVaultCore");
    core->SetWorldPosition(innerSnappedPos_);
    core->SetWorldRotation(Quaternion(desc_.yaw_, Vector3::UP));
    innerCoreNode_ = core;

    Node* visual = core->CreateChild("Visual");
    auto* model = visual->CreateComponent<StaticModel>();
    Model* mesh = cache ? cache->GetResource<Model>("Models/outpost_vault_core.mdl") : nullptr;
    if (mesh)
    {
        model->SetModel(mesh);
        if (materials_)
            model->SetMaterial(0, materials_->Get("outpostCore"));
        else if (Material* m0 = cache->GetResource<Material>("Materials/outpost_vault_core_body_Lit.xml"))
            model->SetMaterial(0, m0);
        if (Material* m1 = cache->GetResource<Material>("Materials/outpost_vault_core_structure_Lit.xml"))
            model->SetMaterial(1, m1);
        if (Material* m2 = cache->GetResource<Material>("Materials/outpost_vault_core_accent_Lit.xml"))
            model->SetMaterial(2, m2);
    }
    else
    {
        visual->SetPosition(Vector3(0.0f, 2.0f, 0.0f));
        visual->SetScale(Vector3(3.2f, 4.0f, 3.2f));
        model->SetModel(cache ? cache->GetResource<Model>("Models/Box.mdl") : nullptr);
        if (materials_)
            model->SetMaterial(materials_->Get("outpostCore"));
    }

    auto* body = core->CreateComponent<RigidBody>();
    body->SetMass(0.0f);
    body->SetCollisionLayerAndMask(Layer::Enemy,
        Layer::World | Layer::Player | Layer::Enemy | Layer::Projectile);

    auto* shape = core->CreateComponent<CollisionShape>();
    shape->SetBox(Vector3(3.2f, 4.0f, 3.2f), Vector3(0.0f, 2.0f, 0.0f));

    auto* hp = core->CreateComponent<Health>();
    hp->SetMax(desc_.innerHealth_ > 0.0f ? desc_.innerHealth_ : 550.0f, true);
    innerHealth_ = hp;

    // Spawn defenders BEFORE adding VaultRoof so ground-snap raycasts land on the terrain floor inside the vault.
    SpawnDefenders(innerSnappedPos_, Max(1, desc_.defenderCount_), false);

    // Roof added after SpawnDefenders so defenders are placed inside the vault rather than on top of the roof.
    AddBunkerBox(bunker, "VaultRoof", Vector3(0.0f, BunkerHeight + 0.75f, 0.0f),
        Vector3(BunkerSize + 1.0f, 1.5f, BunkerSize + 1.0f), wallMat, cache);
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

void Outpost::SpawnDefenders(const Vector3& anchor, int count, bool outer)
{
    Scene* scene = node_ ? node_->GetScene() : nullptr;
    if (!scene)
        return;

    const Quaternion yawRot(desc_.yaw_, Vector3::UP);
    for (int i = 0; i < count; ++i)
    {
        EnemyDesc ed;
        ed.guardOnly_ = true;

        if (!outer && desc_.tier_ >= 3 && i == count - 1)
        {
            ed.kind_ = EnemyKind::Heavy;
            ed.weapon_ = EnemyWeapon::HeavyCannon;
            ed.health_ = 320.0f;
            ed.speed_ = 2.6f;
            ed.sightRange_ = 90.0f;
        }
        else if (!outer && desc_.tier_ >= 2 && (i == count - 1 || i == count - 2))
        {
            ed.kind_ = EnemyKind::Elite;
            ed.weapon_ = EnemyWeapon::Spinfusor;
            ed.health_ = 90.0f;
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
        const float radius = outer ? 4.5f : (i == 0 ? 6.5f : 8.5f);
        Vector3 localOffset(cosf(angle) * radius, 0.0f, sinf(angle) * radius);
        if (!outer)
            localOffset.z_ = Max(localOffset.z_, -5.5f) + 5.0f; // bias toward open front doorway

        const Vector3 pos = SnapToTerrain(anchor + yawRot * localOffset);
        Material* bodyMat = nullptr;
        if (materials_)
            bodyMat = materials_->Get(ed.kind_ == EnemyKind::Rookie ? "enemyRookie" : "enemyElite");

        CreateEnemy(scene, ed, { pos }, nullptr, bodyMat);
    }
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
        bool skimCaptured = false;
        if (player_)
        {
            const Vector3 delta = player_->GetWorldPosition() - outerSnappedPos_;
            const float horiz = Vector2(delta.x_, delta.z_).Length();
            if (horiz <= SkimCaptureHorizontalRadius && Abs(delta.y_) <= SkimCaptureVerticalRadius)
                skimCaptured = true;
        }

        const bool destroyed = outerHealth_ && !outerHealth_->IsAlive();
        if (skimCaptured || destroyed)
            CompleteOuterLayer();
    }

    if (!innerCleared_ && innerHealth_ && !innerHealth_->IsAlive())
        CompleteInnerLayer();
}

void Outpost::CompleteOuterLayer()
{
    outerCleared_ = true;

    if (progression_)
        progression_->AddCredits(desc_.outerCredits_);

    if (Scene* scene = node_ ? node_->GetScene() : nullptr)
    {
        SpawnHealPack(scene, outerSnappedPos_ + Vector3(1.5f, 0.4f, 0.0f));
        const WeaponDesc minorDrop = (desc_.tier_ >= 2) ? CombatTuning::Spinfusor() : CombatTuning::Chaingun();
        SpawnWeaponDrop(scene, outerSnappedPos_ + Vector3(-1.5f, 0.4f, 0.0f),
            minorDrop, Max(1, minorDrop.maxAmmo_ / 2), false);
    }

    if (outerNode_)
        outerNode_->SetEnabled(false);

    if (auto* sounds = GetSubsystem<SoundManager>())
        sounds->Play2D("blueprint_unlock", 0.55f, 1.25f);

    const ea::string msg = Format("%s Outer Cache skimmed! +%d Cr",
        desc_.name_.c_str(), desc_.outerCredits_);
    URHO3D_LOGINFO("{}", msg.c_str());
    if (onCleared)
        onCleared(msg, false);
}

void Outpost::CompleteInnerLayer()
{
    innerCleared_ = true;

    if (progression_)
        progression_->AddCredits(desc_.innerCredits_);

    BlueprintId unlockedId = BlueprintId::TurretPulse;
    ea::string unlockedLabel;
    bool gotBlueprint = false;
    const unsigned seed = static_cast<unsigned>(desc_.tier_ * 131 +
        Abs((int)desc_.center_.x_) * 17 + Abs((int)desc_.center_.z_) * 31);

    if (progression_)
        gotBlueprint = progression_->UnlockForOutpost(desc_.category_, desc_.tier_, seed, &unlockedId, &unlockedLabel);

    Scene* scene = node_ ? node_->GetScene() : nullptr;
    ea::string msg;
    if (gotBlueprint)
    {
        WeaponDesc dropWeapon;
        if (scene && Progression::GetWeaponDescForBlueprint(unlockedId, dropWeapon))
            SpawnWeaponDrop(scene, innerSnappedPos_ + Vector3(0.0f, 0.4f, 2.5f), dropWeapon, dropWeapon.maxAmmo_, false);

        msg = Format("%s Vault Cleared! +%d Cr | Unlocked: %s",
            desc_.name_.c_str(), desc_.innerCredits_, unlockedLabel.c_str());
    }
    else
    {
        constexpr int FallbackBonusCredits = 200;
        if (progression_)
            progression_->AddCredits(FallbackBonusCredits);
        if (scene)
        {
            SpawnHealPack(scene, innerSnappedPos_ + Vector3(1.5f, 0.4f, 2.0f));
            const WeaponDesc bonus = CombatTuning::HeavySpinfusor();
            SpawnWeaponDrop(scene, innerSnappedPos_ + Vector3(-1.5f, 0.4f, 2.0f), bonus, bonus.maxAmmo_, false);
        }
        msg = Format("%s Vault Cleared! +%d Cr (+%d Cr bonus)",
            desc_.name_.c_str(), desc_.innerCredits_, FallbackBonusCredits);
    }

    if (innerCoreNode_)
        innerCoreNode_->SetEnabled(false);

    if (beaconNode_)
    {
        beaconNode_->SetWorldPosition(innerSnappedPos_ + Vector3(0.0f, BeaconClearedHeight * 0.5f, 0.0f));
        beaconNode_->SetScale(Vector3(1.1f, BeaconClearedHeight, 1.1f));
        if (beaconMaterial_)
        {
            Color c = ColorForCategory(desc_.category_);
            c.a_ = 0.08f;
            beaconMaterial_->SetShaderParameter("MatDiffColor", c);
        }
    }

    if (auto* sounds = GetSubsystem<SoundManager>())
        sounds->Play2D("blueprint_unlock", 0.85f);

    URHO3D_LOGINFO("{}", msg.c_str());
    if (onCleared)
        onCleared(msg, gotBlueprint);
}

MinimapMarker Outpost::GetMinimapMarker() const
{
    MinimapMarker m;
    m.pos_ = innerSnappedPos_;
    m.color_ = ColorForCategory(desc_.category_);
    m.label_ = Format("%s T%d", CategoryLabel(desc_.category_), desc_.tier_);
    m.tier_ = desc_.tier_;
    m.cleared_ = innerCleared_;
    return m;
}

Node* CreateOutpost(Scene* scene, const OutpostDesc& desc, Progression* progression,
    MaterialLibrary* materials)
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
        outpost->Setup(desc, progression, materials);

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
