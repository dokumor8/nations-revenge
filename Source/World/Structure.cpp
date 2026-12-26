#include "World/Structure.h"

#include <Urho3D/Graphics/Material.h>
#include <Urho3D/Graphics/Model.h>
#include <Urho3D/Graphics/StaticModel.h>
#include <Urho3D/Math/BoundingBox.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Physics/CollisionShape.h>
#include <Urho3D/Physics/RigidBody.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

#include "Combat/Health.h"
#include "Core/CollisionLayers.h"
#include "Core/MaterialLibrary.h"

namespace Nr
{

namespace
{

/// The health fraction below which a structure is painted as damaged rather than healthy.
constexpr float DamagedFraction = 0.55f;

SharedPtr<Material> TintedClone(Material* source, const ea::string& parameter, const Color& color)
{
    if (!source)
        return nullptr;

    SharedPtr<Material> clone = source->Clone();
    clone->SetShaderParameter(parameter, color);
    return clone;
}

}

Structure::Structure(Context* context)
    : LogicComponent(context)
{
    SetUpdateEventMask(USE_UPDATE);
}

void Structure::RegisterObject(Context* context)
{
    context->AddFactoryReflection<Structure>("Component/Nr/Structure");
}

Health* Structure::GetHealth() const
{
    return node_ ? node_->GetComponent<Health>() : nullptr;
}

float Structure::GetFraction() const
{
    Health* health = GetHealth();
    return health ? health->GetFraction() : 0.0f;
}

float Structure::GetBarHeightOffset() const
{
    if (node_)
    {
        if (auto* shape = node_->GetComponent<CollisionShape>())
        {
            const BoundingBox box = shape->GetWorldBoundingBox();
            if (box.Defined())
                return box.max_.y_ - node_->GetWorldPosition().y_ + 0.65f;
        }
    }
    return 3.4f;
}

void Structure::Start()
{
    if (Health* health = GetHealth())
        lastFraction_ = health->GetFraction();
}

void Structure::SetBaseMaterial(Material* material)
{
    // Three states the player can read from across the courtyard: intact, hurt, wrecked. A colour
    // change is enough; nothing here needs an authored damaged mesh.
    healthyMaterial_ = material ? material->Clone() : nullptr;
    damagedMaterial_ = TintedClone(material, "MatDiffColor", Color(0.55f, 0.30f, 0.12f));
    wreckMaterial_ = TintedClone(material, "MatDiffColor", Color(0.08f, 0.08f, 0.09f));

    Paint(healthyMaterial_.Get());
}

void Structure::Paint(Material* material)
{
    if (!node_ || !material)
        return;

    for (Node* piece : node_->GetChildren())
    {
        if (auto* model = piece->GetComponent<StaticModel>())
        {
            if (model->GetNumGeometries() > 1)
                model->SetMaterial(0, material);
            else
                model->SetMaterial(material);
        }
    }
}

void Structure::Update(float timeStep)
{
    damageFlash_ = Max(0.0f, damageFlash_ - Max(0.0f, timeStep));

    Health* health = GetHealth();
    if (!health)
        return;

    const float fraction = health->GetFraction();
    if (fraction >= lastFraction_ - 1e-4f)
    {
        // Healing (or a refill) only ever repaints to the healthy look; it does not flash.
        if (fraction > lastFraction_ + 1e-4f && !destroyed_)
            Paint(fraction > DamagedFraction ? healthyMaterial_.Get() : damagedMaterial_.Get());
        lastFraction_ = fraction;
        return;
    }

    lastFraction_ = fraction;
    damageFlash_ = 2.5f;

    if (!health->IsAlive())
    {
        if (!destroyed_)
        {
            destroyed_ = true;
            Paint(wreckMaterial_.Get());
        }
        return;
    }

    Paint(fraction > DamagedFraction ? healthyMaterial_.Get() : damagedMaterial_.Get());
}

Node* CreateGenerator(Scene* scene, const ea::string& name, const Vector3& position,
    const Vector3& size, float health, Material* material)
{
    auto* cache = scene->GetContext()->GetSubsystem<ResourceCache>();

    Node* node = scene->CreateChild(name.empty() ? "Generator" : name);
    node->SetPosition(position);

    Node* visual = node->CreateChild("Visual");
    visual->SetScale(size);
    auto* model = visual->CreateComponent<StaticModel>();
    model->SetModel(cache->GetResource<Model>("Models/Box.mdl"));
    if (material)
        model->SetMaterial(material);

    // Hit points first: the Structure's Start() reads the health it is going to watch.
    auto* hitPoints = node->CreateComponent<Health>();
    hitPoints->SetMax(health > 0.0f ? health : 1.0f, true);

    // Enemy layer rather than World: both the player's and an enemy's shot masks already include it,
    // and the character controller treats it as solid, so nobody walks through the generator.
    auto* body = node->CreateComponent<RigidBody>();
    body->SetMass(0.0f);
    body->SetCollisionLayerAndMask(Layer::Enemy,
        Layer::World | Layer::Player | Layer::Enemy | Layer::Projectile);

    auto* shape = node->CreateComponent<CollisionShape>();
    shape->SetBox(size);

    auto* structure = node->CreateComponent<Structure>();
    if (structure)
    {
        structure->SetBaseMaterial(material);
        structure->SetCritical(true);
        structure->SetFriendly(true);
    }

    return node;
}

Node* CreateStrongholdCore(Scene* scene, const ea::string& name, const Vector3& position,
    float health, MaterialLibrary* materials)
{
    if (!scene)
        return nullptr;

    auto* cache = scene->GetContext()->GetSubsystem<ResourceCache>();
    Material* coreMat = materials ? materials->Get("outpostCore") : nullptr;

    Node* node = scene->CreateChild(name.empty() ? "StrongholdCore" : name);
    // StrongholdDesc::corePosition_ is placed at plinth top/center (e.g. [0, 16, 905], plinth top is 13.5).
    // outpost_vault_core.mdl has pivot at Y = 0 and height 4.0 m. Scaling 1.75x makes it 5.6 x 7.0 x 5.6 m.
    constexpr float CoreScale = 1.75f;
    node->SetPosition(position - Vector3(0.0f, 2.5f, 0.0f));

    Node* visual = node->CreateChild("Visual");
    auto* model = visual->CreateComponent<StaticModel>();
    Model* coreMesh = cache ? cache->GetResource<Model>("Models/outpost_vault_core.mdl") : nullptr;
    if (coreMesh)
    {
        visual->SetScale(Vector3::ONE * CoreScale);
        model->SetModel(coreMesh);
        if (coreMat)
            model->SetMaterial(0, coreMat);
        if (Material* structMat = cache->GetResource<Material>("Materials/outpost_vault_core_structure_Lit.xml"))
            model->SetMaterial(1, structMat);
        if (Material* accentMat = cache->GetResource<Material>("Materials/outpost_vault_core_accent_Lit.xml"))
            model->SetMaterial(2, accentMat);
    }
    else
    {
        visual->SetPosition(Vector3(0.0f, 3.0f, 0.0f));
        visual->SetScale(Vector3(5.5f, 6.0f, 5.5f));
        model->SetModel(cache ? cache->GetResource<Model>("Models/Box.mdl") : nullptr);
        if (coreMat)
            model->SetMaterial(coreMat);
    }

    auto* hitPoints = node->CreateComponent<Health>();
    hitPoints->SetMax(health > 0.0f ? health : 1.0f, true);

    auto* body = node->CreateComponent<RigidBody>();
    body->SetMass(0.0f);
    body->SetCollisionLayerAndMask(Layer::Enemy,
        Layer::World | Layer::Player | Layer::Enemy | Layer::Projectile);

    auto* shape = node->CreateComponent<CollisionShape>();
    shape->SetBox(Vector3(5.4f, 7.0f, 5.4f), Vector3(0.0f, 3.5f, 0.0f));

    auto* structure = node->CreateComponent<Structure>();
    if (structure)
    {
        structure->SetBaseMaterial(coreMat);
        structure->SetCritical(false);
        structure->SetFriendly(false);
    }

    return node;
}

}

