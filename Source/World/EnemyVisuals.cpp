//
// Enemy node factory: builds cooked model visuals (or primitive capsule fallbacks),
// physics collider, Health, WeaponHolder, and attaches the Enemy AI component.
//
#include "World/Enemy.h"
#include "World/EnemyInternal.h"

#include <Urho3D/Graphics/Material.h>
#include <Urho3D/Graphics/Model.h>
#include <Urho3D/Graphics/StaticModel.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Physics/CollisionShape.h>
#include <Urho3D/Physics/RigidBody.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

#include "Combat/CombatTuning.h"
#include "Combat/Health.h"
#include "Combat/Weapon.h"
#include "Core/CollisionLayers.h"
#include "Core/MaterialLibrary.h"
#include "Core/Tuning.h"
#include "World/SceneHelpers.h"
#include "World/WorldQueries.h"

namespace Nr
{

using namespace EnemyDetail;

Node* CreateEnemy(Scene* scene, const EnemyDesc& desc, const ea::vector<Vector3>& route,
    Node* generator, Material* material)
{
    auto* cache = scene->GetContext()->GetSubsystem<ResourceCache>();

    Node* node = scene->CreateChild("Enemy");

    const Vector3 rawSpawn = route.empty() ? Vector3::ZERO : route.front();
    const Vector3 spawn = SnapToGround(scene, rawSpawn, 200.0f, 600.0f);
    node->SetWorldPosition(spawn);

    const bool heavy = desc.kind_ == EnemyKind::Heavy;
    const bool boss = desc.kind_ == EnemyKind::Boss;
    const bool swarmer = desc.kind_ == EnemyKind::Swarmer;
    const float diameter = boss ? BossDiameter
        : (heavy ? HeavyDiameter : (swarmer ? SwarmerDiameter : Tuning::PlayerDiameter));
    const float height = boss ? BossHeight
        : (heavy ? HeavyHeight : (swarmer ? SwarmerHeight : Tuning::PlayerHeight));
    const float radius = diameter * 0.5f;
    const float cylinderHeight = Max(0.05f, height - diameter);

    auto* materials = scene->GetContext()->GetSubsystem<MaterialLibrary>();
    Material* slot0Material = material;
    if (boss && materials)
        slot0Material = materials->Get("boss");

    const char* modelPath = boss ? "Models/boss.mdl" : (heavy ? "Models/mech.mdl" : "Models/trooper.mdl");
    const char* stem = boss ? "boss" : (heavy ? "mech" : "trooper");
    Model* m3Model = cache ? cache->GetResource<Model>(modelPath) : nullptr;

    if (m3Model)
    {
        Node* visual = node->CreateChild("Visual");
        if (swarmer)
            visual->SetScale(Vector3::ONE * SwarmerVisualScale);
        auto* staticModel = visual->CreateComponent<StaticModel>();
        staticModel->SetModel(m3Model);
        if (swarmer)
            staticModel->SetCastShadows(false);
        ApplyThreeSlotMaterials(staticModel, cache, stem, slot0Material, true);
    }
    else if (swarmer)
    {
        Node* visual = node->CreateChild("Visual");
        visual->SetPosition(Vector3(0.0f, height * 0.5f, 0.0f));
        visual->SetScale(Vector3(diameter * 1.4f, height, diameter * 1.4f));
        auto* staticModel = visual->CreateComponent<StaticModel>();
        staticModel->SetModel(cache ? cache->GetResource<Model>("Models/Box.mdl") : nullptr);
        staticModel->SetMaterial(slot0Material);
        staticModel->SetCastShadows(false);
    }
    else
    {
        Node* body = node->CreateChild("Body");
        body->SetPosition(Vector3(0.0f, height * 0.5f, 0.0f));

        Node* trunk = body->CreateChild("Trunk");
        auto* trunkModel = trunk->CreateComponent<StaticModel>();
        trunkModel->SetModel(cache->GetResource<Model>("Models/Cylinder.mdl"));
        trunkModel->SetMaterial(slot0Material);
        trunk->SetScale(Vector3(diameter, cylinderHeight, diameter));

        for (int i = 0; i < 2; ++i)
        {
            Node* cap = body->CreateChild("Cap");
            auto* capModel = cap->CreateComponent<StaticModel>();
            capModel->SetModel(cache->GetResource<Model>("Models/Sphere.mdl"));
            capModel->SetMaterial(slot0Material);
            cap->SetScale(Vector3(diameter, diameter, diameter));
            cap->SetPosition(Vector3(0.0f, (i == 0 ? -0.5f : 0.5f) * cylinderHeight, 0.0f));
        }

        if (heavy || boss)
        {
            Material* armorMaterial = materials ? materials->Get("structure") : slot0Material;
            Model* boxModel = cache->GetResource<Model>("Models/Box.mdl");
            for (int side = -1; side <= 1; side += 2)
            {
                Node* plate = body->CreateChild("ArmorPlate");
                auto* plateModel = plate->CreateComponent<StaticModel>();
                plateModel->SetModel(boxModel);
                plateModel->SetMaterial(armorMaterial);
                plate->SetScale(Vector3(diameter * 0.5f, cylinderHeight * 0.6f, diameter * 1.45f));
                plate->SetPosition(Vector3((float)side * (diameter * 0.5f + diameter * 0.12f), 0.0f, 0.0f));
            }
        }

        Node* head = node->CreateChild("Head");
        auto* headModel = head->CreateComponent<StaticModel>();
        headModel->SetModel(cache->GetResource<Model>("Models/Sphere.mdl"));
        headModel->SetMaterial(slot0Material);
        head->SetScale(Vector3(radius * 1.6f, radius * 1.6f, radius * 1.6f));
        head->SetPosition(Vector3(0.0f, height - radius, 0.0f));
    }

    auto* hitPoints = node->CreateComponent<Health>();
    hitPoints->SetMax(desc.health_ > 0.0f ? desc.health_ : 1.0f, true);

    auto* rigidBody = node->CreateComponent<RigidBody>();
    rigidBody->SetKinematic(true);
    rigidBody->SetCollisionLayerAndMask(Layer::Enemy,
        Layer::World | Layer::Player | Layer::Enemy | Layer::Projectile);

    auto* shape = node->CreateComponent<CollisionShape>();
    shape->SetCapsule(diameter, height, Vector3(0.0f, height * 0.5f, 0.0f));

    auto* holder = node->CreateComponent<WeaponHolder>();
    WeaponDesc weapon = CombatTuning::EnemyChaingun();
    if (desc.weapon_ == EnemyWeapon::GrenadeLauncher)
        weapon = CombatTuning::EnemyGrenadeLauncher();
    else if (desc.weapon_ == EnemyWeapon::Spinfusor)
        weapon = CombatTuning::EnemySpinfusor();
    else if (desc.weapon_ == EnemyWeapon::HeavyCannon)
        weapon = CombatTuning::HeavyCannon();
    else if (desc.weapon_ == EnemyWeapon::BossCannon)
        weapon = CombatTuning::BossCannon();
    else if (desc.weapon_ == EnemyWeapon::Shotgun)
        weapon = CombatTuning::SwarmerShotgun();
    holder->SetWeapon(0, weapon);
    holder->SelectSlot(0);
    holder->SetHitMask(Layer::World | Layer::Player);

    auto* enemy = node->CreateComponent<Enemy>();
    if (enemy)
        enemy->Setup(desc, route, generator);

    return node;
}

}
