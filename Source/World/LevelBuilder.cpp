//
// Scene instantiation for a loaded LevelDesc: lighting/fog zone, ski tracks, heightmap terrains,
// respawn alcove, static props, loadout stations, target dummies, and critical generator.
//
#include "World/LevelDesc.h"

#include <cmath>

#include <Urho3D/Graphics/Light.h>
#include <Urho3D/Graphics/Material.h>
#include <Urho3D/Graphics/Model.h>
#include <Urho3D/Graphics/StaticModel.h>
#include <Urho3D/Graphics/Zone.h>
#include <Urho3D/Math/BoundingBox.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Physics/CollisionShape.h>
#include <Urho3D/Physics/RigidBody.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/Scene/Scene.h>

#include "Combat/Health.h"
#include "Core/CollisionLayers.h"
#include "Core/MaterialLibrary.h"
#include "Loadout/Loadout.h"
#include "World/Structure.h"
#include "World/TargetDummy.h"
#include "World/TerrainBuilder.h"

namespace Nr
{

namespace
{

Node* CreateStaticBox(Scene* scene, const ea::string& name, const Vector3& position,
    const Vector3& size, const Vector3& rotationDegrees, Material* material, bool solid = true,
    bool visible = true)
{
    auto* cache = scene->GetContext()->GetSubsystem<ResourceCache>();

    Node* node = scene->CreateChild(name);
    node->SetPosition(position);
    node->SetRotation(Quaternion(rotationDegrees.x_, rotationDegrees.y_, rotationDegrees.z_));

    if (visible)
    {
        Node* visual = node->CreateChild("Visual");
        visual->SetScale(size);
        auto* model = visual->CreateComponent<StaticModel>();
        model->SetModel(cache->GetResource<Model>("Models/Box.mdl"));
        if (material)
            model->SetMaterial(material);
    }

    if (solid)
    {
        auto* body = node->CreateComponent<RigidBody>();
        body->SetMass(0.0f);
        body->SetCollisionLayerAndMask(Layer::World,
            Layer::World | Layer::Player | Layer::Enemy | Layer::Projectile);

        auto* shape = node->CreateComponent<CollisionShape>();
        shape->SetBox(size);
    }

    return node;
}

Node* CreateStaticCylinder(Scene* scene, const CylinderDesc& desc, Material* material)
{
    auto* cache = scene->GetContext()->GetSubsystem<ResourceCache>();

    Node* node = scene->CreateChild(desc.name_);
    node->SetPosition(desc.position_);
    node->SetScale(Vector3(desc.radius_ * 2.0f, desc.height_, desc.radius_ * 2.0f));

    auto* model = node->CreateComponent<StaticModel>();
    model->SetModel(cache->GetResource<Model>("Models/Cylinder.mdl"));
    if (material)
        model->SetMaterial(material);

    auto* body = node->CreateComponent<RigidBody>();
    body->SetMass(0.0f);
    body->SetCollisionLayerAndMask(Layer::World,
        Layer::World | Layer::Player | Layer::Enemy | Layer::Projectile);

    auto* shape = node->CreateComponent<CollisionShape>();
    shape->SetCylinder(0.5f, 1.0f);

    return node;
}

void BuildTrack(Scene* scene, const TrackDesc& track, MaterialLibrary& materials)
{
    if (track.profile_.size() < 2)
        return;

    for (unsigned i = 0; i + 1 < track.profile_.size(); ++i)
    {
        const Vector2 from = track.profile_[i];
        const Vector2 to = track.profile_[i + 1];

        const Vector2 delta = to - from;
        const float length = delta.Length();
        if (length < M_EPSILON)
            continue;

        const Vector2 direction = delta / length;
        const Vector2 normal(-direction.y_, direction.x_);
        const Vector2 middle = (from + to) * 0.5f;

        const float alongDrop = normal.x_ * track.thickness_ * 0.5f;
        const float heightDrop = normal.y_ * track.thickness_ * 0.5f;

        if (track.axis_ == TrackDesc::Axis::AlongZ)
        {
            const Vector3 position(track.offset_.x_, middle.y_ - heightDrop, middle.x_ - alongDrop);
            const float pitch = -atan2f(direction.y_, direction.x_) / M_DEGTORAD;
            SharedPtr<Material> material = materials.CreateTiled(materials.track_.Get(), Vector2(track.width_, length));
            CreateStaticBox(scene, "Track", position,
                Vector3(track.width_, track.thickness_, length), Vector3(pitch, 0.0f, 0.0f), material);
        }
        else
        {
            const Vector3 position(middle.x_ - alongDrop, middle.y_ - heightDrop, track.offset_.z_);
            const float roll = atan2f(direction.y_, direction.x_) / M_DEGTORAD;
            SharedPtr<Material> material = materials.CreateTiled(materials.track_.Get(), Vector2(length, track.width_));
            CreateStaticBox(scene, "Track", position,
                Vector3(length, track.thickness_, track.width_), Vector3(0.0f, 0.0f, roll), material);
        }
    }
}

Node* CreateLoadoutStationNode(Scene* scene, const StationDesc& desc, MaterialLibrary& materials)
{
    auto* cache = scene->GetContext()->GetSubsystem<ResourceCache>();

    Node* node = scene->CreateChild(desc.name_.empty() ? "LoadoutStation" : desc.name_);
    node->SetPosition(desc.position_);

    auto* station = node->CreateComponent<LoadoutStation>();
    station->SetPresetName(desc.preset_);
    station->SetRadius(desc.radius_);
    station->SetLocked(desc.locked_);

    Material* material = materials.Get(desc.locked_ ? "goal" : "accent");

    const auto addPiece = [&](const ea::string& pieceName, const Vector3& centre, const Vector3& size)
    {
        Node* piece = node->CreateChild(pieceName);
        piece->SetPosition(centre);
        piece->SetScale(size);
        auto* model = piece->CreateComponent<StaticModel>();
        model->SetModel(cache->GetResource<Model>("Models/Box.mdl"));
        model->SetMaterial(material);
        return piece;
    };

    addPiece("Pad", Vector3(0.0f, 0.06f, 0.0f), Vector3(desc.radius_ * 2.0f, 0.12f, desc.radius_ * 2.0f));
    addPiece("Post", Vector3(0.0f, 1.2f, 0.0f), Vector3(0.25f, 2.4f, 0.25f));

    return node;
}

void BuildEnvironment(Scene* scene, const LevelDesc& desc)
{
    Node* sunNode = scene->CreateChild("Sun");
    sunNode->SetDirection(desc.sunDirection_);
    auto* sun = sunNode->CreateComponent<Light>();
    sun->SetLightType(LIGHT_DIRECTIONAL);
    sun->SetColor(Color(1.0f, 0.96f, 0.88f));
    sun->SetBrightness(desc.sunBrightness_);
    sun->SetCastShadows(desc.sunShadows_);

    const float minHeight = desc.GetMinHeight();
    const float minZ = desc.GetMinZ();
    const float maxZ = desc.GetMaxZ();
    const float minX = Min(desc.GetMinX(), -600.0f);
    const float maxX = Max(desc.GetMaxX(), 600.0f);

    Node* zoneNode = scene->CreateChild("Zone");
    auto* zone = zoneNode->CreateComponent<Zone>();
    zone->SetBoundingBox(BoundingBox(Vector3(minX, minHeight - 200.0f, minZ - 300.0f),
        Vector3(maxX, minHeight + 600.0f, maxZ + 300.0f)));
    zone->SetAmbientColor(desc.ambientColor_);
    zone->SetFogColor(desc.fogColor_);
    zone->SetFogStart(desc.fogStart_);
    zone->SetFogEnd(desc.fogEnd_);
    if (desc.useHeightFog_)
    {
        zone->SetHeightFog(true);
        zone->SetFogHeight(desc.fogHeight_);
        zone->SetFogHeightScale(desc.fogHeightScale_);
    }
}

void EnsureComponentsRegistered(Context* context)
{
    if (!context->IsReflected<Health>())
        Health::RegisterObject(context);
    if (!context->IsReflected<TargetDummy>())
        TargetDummy::RegisterObject(context);
    if (!context->IsReflected<LoadoutStation>())
        LoadoutStation::RegisterObject(context);
    if (!context->IsReflected<Structure>())
        Structure::RegisterObject(context);
}

void BuildRespawnRoom(Scene* scene, const RespawnRoomDesc& room, MaterialLibrary& materials)
{
    const float halfX = room.size_.x_ * 0.5f;
    const float halfZ = room.size_.z_ * 0.5f;
    const float height = Max(room.size_.y_, 4.0f);
    const float thick = 1.5f;
    const float floorY = room.center_.y_;
    const float wallY = floorY + height * 0.5f;
    const float roofThick = 1.2f;
    Material* wallMat = materials.Get("structure");
    Material* roofMat = materials.Get("tower");

    CreateStaticBox(scene, "RespawnWallWest",
        Vector3(room.center_.x_ - halfX - thick * 0.5f, wallY, room.center_.z_),
        Vector3(thick, height, room.size_.z_ + thick * 2.0f), Vector3::ZERO, wallMat);
    CreateStaticBox(scene, "RespawnWallEast",
        Vector3(room.center_.x_ + halfX + thick * 0.5f, wallY, room.center_.z_),
        Vector3(thick, height, room.size_.z_ + thick * 2.0f), Vector3::ZERO, wallMat);
    CreateStaticBox(scene, "RespawnWallSouth",
        Vector3(room.center_.x_, wallY, room.center_.z_ - halfZ - thick * 0.5f),
        Vector3(room.size_.x_ + thick * 2.0f, height, thick), Vector3::ZERO, wallMat);

    const float doorW = Clamp(room.doorWidth_, 2.0f, room.size_.x_ - 1.0f);
    const float flankW = (room.size_.x_ - doorW) * 0.5f;
    if (flankW > 0.1f)
    {
        const float flankX = doorW * 0.5f + flankW * 0.5f;
        const float northZ = room.center_.z_ + halfZ - thick * 0.5f;
        CreateStaticBox(scene, "RespawnWallNorthWest",
            Vector3(room.center_.x_ - flankX, wallY, northZ),
            Vector3(flankW, height, thick), Vector3::ZERO, wallMat);
        CreateStaticBox(scene, "RespawnWallNorthEast",
            Vector3(room.center_.x_ + flankX, wallY, northZ),
            Vector3(flankW, height, thick), Vector3::ZERO, wallMat);
    }

    CreateStaticBox(scene, "RespawnRoof",
        Vector3(room.center_.x_, floorY + height + roofThick * 0.5f, room.center_.z_),
        Vector3(room.size_.x_ + thick * 2.0f, roofThick, room.size_.z_ + thick * 2.0f),
        Vector3::ZERO, roofMat);
}

} // namespace

void BuildLevel(Context* context, Scene* scene, const LevelDesc& desc, MaterialLibrary& materials)
{
    EnsureComponentsRegistered(context);

    BuildEnvironment(scene, desc);

    for (const TrackDesc& track : desc.tracks_)
        BuildTrack(scene, track, materials);

    for (const TerrainDesc& terrain : desc.terrains_)
    {
        const float spanX = (float)terrain.size_ * terrain.spacing_;
        const float spanZ = (float)(terrain.sizeZ_ > 0 ? terrain.sizeZ_ : terrain.size_) * terrain.spacing_;
        SharedPtr<Material> material =
            materials.CreateTiled(materials.Get(terrain.material_), Vector2(spanX, spanZ));
        BuildTerrain(context, scene, terrain, material);
    }

    if (desc.hasRespawnRoom_)
        BuildRespawnRoom(scene, desc.respawnRoom_, materials);

    for (const BoxDesc& box : desc.boxes_)
    {
        SharedPtr<Material> tiled;
        Material* material = materials.Get(box.material_);
        if (box.solid_ && box.material_ == "ground")
        {
            tiled = materials.CreateTiled(material, Vector2(box.size_.x_, box.size_.z_));
            material = tiled.Get();
        }
        CreateStaticBox(scene, box.name_, box.position_, box.size_, box.rotation_, material, box.solid_,
            box.visible_);
    }

    for (const CylinderDesc& cylinder : desc.cylinders_)
        CreateStaticCylinder(scene, cylinder, materials.Get(cylinder.material_));

    for (const TargetDesc& target : desc.targets_)
    {
        CreateTargetDummy(scene, target.name_, target.position_, target.size_, target.health_,
            materials.Get(target.material_), target.yaw_);
    }

    for (const StationDesc& station : desc.stations_)
        CreateLoadoutStationNode(scene, station, materials);

    if (desc.hasGenerator_)
    {
        CreateGenerator(scene, desc.generator_.name_, desc.generator_.position_,
            desc.generator_.size_, desc.generator_.health_, materials.Get("goal"));
    }
}

}
