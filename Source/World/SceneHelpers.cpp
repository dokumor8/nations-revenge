#include "World/SceneHelpers.h"

#include <Urho3D/Core/StringUtils.h>
#include <Urho3D/Graphics/Material.h>
#include <Urho3D/Graphics/Model.h>
#include <Urho3D/Graphics/StaticModel.h>
#include <Urho3D/Physics/CollisionShape.h>
#include <Urho3D/Physics/RigidBody.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/Scene/Node.h>

#include "Core/CollisionLayers.h"

namespace Nr
{

void ApplyThreeSlotMaterials(StaticModel* model, ResourceCache* cache, const ea::string& stem,
    Material* slot0Material, bool preferSlot0Override)
{
    if (!model)
        return;

    Material* m0 = nullptr;
    if (preferSlot0Override && slot0Material)
        m0 = slot0Material;
    else if (cache)
        m0 = cache->GetResource<Material>("Materials/" + stem + "_body_Lit.xml");
    if (!m0)
        m0 = slot0Material;

    if (m0)
        model->SetMaterial(0, m0);

    if (!cache)
        return;

    if (Material* m1 = cache->GetResource<Material>("Materials/" + stem + "_structure_Lit.xml"))
        model->SetMaterial(1, m1);
    if (Material* m2 = cache->GetResource<Material>("Materials/" + stem + "_accent_Lit.xml"))
        model->SetMaterial(2, m2);
}

void ApplyHostileThreeSlotMaterials(StaticModel* model, ResourceCache* cache,
    const ea::string& stem, Material* hostileMat)
{
    if (!model)
        return;

    Material* structMat = cache
        ? cache->GetResource<Material>("Materials/" + stem + "_structure_Lit.xml")
        : nullptr;

    if (hostileMat)
        model->SetMaterial(0, hostileMat);
    if (model->GetNumGeometries() > 1 && structMat)
        model->SetMaterial(1, structMat);
    if (model->GetNumGeometries() > 2 && hostileMat)
        model->SetMaterial(2, hostileMat);
}

Node* AddStaticWorldBox(Node* parent, const ea::string& name, const Vector3& localPos,
    const Vector3& size, Material* material, ResourceCache* cache)
{
    if (!parent)
        return nullptr;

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
    return box;
}

}
