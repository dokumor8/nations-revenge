#include "World/LevelDesc.h"

#include <Urho3D/Graphics/Light.h>
#include <Urho3D/Graphics/Material.h>
#include <Urho3D/Graphics/Model.h>
#include <Urho3D/Graphics/StaticModel.h>
#include <Urho3D/Graphics/Zone.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/BoundingBox.h>
#include <Urho3D/Physics/CollisionShape.h>
#include <Urho3D/Physics/RigidBody.h>
#include <Urho3D/Resource/JSONFile.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/Scene/Scene.h>

#include "Combat/Health.h"
#include "Core/CollisionLayers.h"
#include "Core/MaterialLibrary.h"
#include "Loadout/Loadout.h"
#include "World/TargetDummy.h"
#include "World/TerrainBuilder.h"

namespace Nr
{

namespace
{

Vector2 ReadVector2(const JSONValue& value, const Vector2& fallback)
{
    if (!value.IsArray() || value.Size() < 2)
        return fallback;

    return Vector2(value[0].GetFloat(), value[1].GetFloat());
}

Vector3 ReadVector3(const JSONValue& value, const Vector3& fallback)
{
    if (value.IsArray() && value.Size() >= 3)
        return Vector3(value[0].GetFloat(), value[1].GetFloat(), value[2].GetFloat());
    return fallback;
}

Color ReadColor(const JSONValue& value, const Color& fallback)
{
    if (value.IsArray() && value.Size() >= 3)
        return Color(value[0].GetFloat(), value[1].GetFloat(), value[2].GetFloat());
    return fallback;
}

ea::string ReadString(const JSONValue& value, const ea::string& fallback)
{
    return value.IsString() ? value.GetString() : fallback;
}

/// A heightmap block. Every field has a default, so a level can say just "terrain": { "position":
/// [...] } and get something reasonable rather than an error.
TerrainDesc ReadTerrain(const JSONValue& entry)
{
    TerrainDesc terrain;
    terrain.name_ = ReadString(entry.Get("name"), "Terrain");
    terrain.position_ = ReadVector3(entry.Get("position"), Vector3::ZERO);
    terrain.size_ = entry.Get("size").GetInt(terrain.size_);
    terrain.spacing_ = entry.Get("spacing").GetFloat(terrain.spacing_);
    terrain.amplitude_ = entry.Get("amplitude").GetFloat(terrain.amplitude_);
    terrain.octaves_ = entry.Get("octaves").GetInt(terrain.octaves_);
    terrain.seed_ = entry.Get("seed").GetUInt(terrain.seed_);
    terrain.frequency_ = entry.Get("frequency").GetFloat(terrain.frequency_);
    terrain.material_ = ReadString(entry.Get("material"), terrain.material_);

    const JSONValue& carve = entry.Get("carve");
    if (carve.IsObject())
    {
        terrain.carveFrom_ = ReadVector2(carve.Get("from"), Vector2::ZERO);
        terrain.carveTo_ = ReadVector2(carve.Get("to"), Vector2::ZERO);
        terrain.carveWidth_ = carve.Get("width").GetFloat(terrain.carveWidth_);
        terrain.carveDepth_ = carve.Get("depth").GetFloat(terrain.carveDepth_);
        // A carve needs a line and a depth; anything else is parsed and then ignored.
        terrain.carve_ = terrain.carveDepth_ > 0.0f && terrain.carveWidth_ > 0.0f
            && (terrain.carveTo_ - terrain.carveFrom_).LengthSquared() > M_EPSILON;
    }

    return terrain;
}

Material* ResolveMaterial(const JSONValue& box, MaterialLibrary& materials)
{
    return materials.Get(ReadString(box.Get("material"), "structure"));
}

/// Every static piece of the level is built the same way: a collision shape whose size is given
/// explicitly in the node's own space, and a child node that carries the visual and is scaled.
/// Keeping the scale off the collision node avoids Bullet's non-uniform-scaled-shape problems as
/// soon as the piece is rotated.
Node* CreateStaticBox(Scene* scene, const ea::string& name, const Vector3& position,
    const Vector3& size, const Vector3& rotationDegrees, Material* material, bool solid = true)
{
    auto* cache = scene->GetContext()->GetSubsystem<ResourceCache>();

    Node* node = scene->CreateChild(name);
    node->SetPosition(position);
    node->SetRotation(Quaternion(rotationDegrees.x_, rotationDegrees.y_, rotationDegrees.z_));

    Node* visual = node->CreateChild("Visual");
    visual->SetScale(size);
    auto* model = visual->CreateComponent<StaticModel>();
    model->SetModel(cache->GetResource<Model>("Models/Box.mdl"));
    if (material)
        model->SetMaterial(material);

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
    // Models/Cylinder.mdl is a unit cylinder: 1 across, 1 tall, centred on the origin.
    node->SetScale(Vector3(desc.radius_ * 2.0f, desc.height_, desc.radius_ * 2.0f));

    auto* model = node->CreateComponent<StaticModel>();
    model->SetModel(cache->GetResource<Model>("Models/Cylinder.mdl"));
    if (material)
        model->SetMaterial(material);

    auto* body = node->CreateComponent<RigidBody>();
    body->SetMass(0.0f);
    body->SetCollisionLayerAndMask(Layer::World, Layer::World | Layer::Player | Layer::Enemy | Layer::Projectile);

    auto* shape = node->CreateComponent<CollisionShape>();
    shape->SetCylinder(0.5f, 1.0f);

    return node;
}

/// Turn a profile into a chain of rotated slabs whose top faces are exactly the profile.
///
/// The slab's local long axis is rotated onto each segment's direction, and the slab is pushed down
/// along the segment normal by half its thickness so that its top face lies on the profile.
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
        // Upward normal of the segment, in the (axis, y) plane.
        const Vector2 normal(-direction.y_, direction.x_);
        const Vector2 middle = (from + to) * 0.5f;

        const float alongDrop = normal.x_ * track.thickness_ * 0.5f;
        const float heightDrop = normal.y_ * track.thickness_ * 0.5f;

        if (track.axis_ == TrackDesc::Axis::AlongZ)
        {
            const Vector3 position(track.offset_.x_, middle.y_ - heightDrop, middle.x_ - alongDrop);
            // Rotation about x by -atan2(dy, dz) takes the slab's local +z onto the segment.
            const float pitch = -atan2f(direction.y_, direction.x_) / M_DEGTORAD;
            // The top face spans (width, length) in local x/z, which is what the ground pattern is
            // tiled across: a fixed number of metres per tile whatever size the slab is.
            SharedPtr<Material> material = materials.CreateTiled(materials.track_.Get(), Vector2(track.width_, length));
            CreateStaticBox(scene, "Track", position,
                Vector3(track.width_, track.thickness_, length), Vector3(pitch, 0.0f, 0.0f), material);
        }
        else
        {
            const Vector3 position(middle.x_ - alongDrop, middle.y_ - heightDrop, track.offset_.z_);
            // Rotation about z by atan2(dy, dx) takes the slab's local +x onto the segment.
            const float roll = atan2f(direction.y_, direction.x_) / M_DEGTORAD;
            // Here the top face spans (length, width) in local x/z.
            SharedPtr<Material> material = materials.CreateTiled(materials.track_.Get(), Vector2(length, track.width_));
            CreateStaticBox(scene, "Track", position,
                Vector3(length, track.thickness_, track.width_), Vector3(0.0f, 0.0f, roll), material);
        }
    }
}

/// A station is a pad with a post on it. Physical on purpose: the player has to stand somewhere to
/// change loadout, and the pad's size is the radius they have to be inside, so it shows its own rule.
Node* CreateLoadoutStationNode(Scene* scene, const StationDesc& desc, MaterialLibrary& materials)
{
    auto* cache = scene->GetContext()->GetSubsystem<ResourceCache>();

    Node* node = scene->CreateChild(desc.name_.empty() ? "LoadoutStation" : desc.name_);
    node->SetPosition(desc.position_);

    auto* station = node->CreateComponent<LoadoutStation>();
    station->SetPresetName(desc.preset_);
    station->SetRadius(desc.radius_);
    station->SetLocked(desc.locked_);

    // Locked reads as the unfriendly colour before the player walks over, which is the point of
    // showing it in the world at all.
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

    // Decoration only: a station the player can trip over would be worse than one they can see.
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
    // The zone decides ambient light and fog, so it has to cover the heightmap as well as the props.
    // Keep the old -600..600 floor so existing levels render exactly as before, then widen for
    // anything further out — a terrain is allowed to sit well away from the origin.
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
}

}

bool LevelDesc::Load(Context* context, const ea::string& resourcePath)
{
    auto* cache = context->GetSubsystem<ResourceCache>();
    JSONFile* file = cache->GetResource<JSONFile>(resourcePath);
    if (!file)
    {
        URHO3D_LOGERROR("Level '{}' could not be loaded", resourcePath);
        return false;
    }

    const JSONValue& root = file->GetRoot();
    if (!root.IsObject())
    {
        URHO3D_LOGERROR("Level '{}' is not a JSON object", resourcePath);
        return false;
    }

    name_ = ReadString(root.Get("name"), resourcePath);
    description_ = ReadString(root.Get("description"), "");

    const JSONValue& spawn = root.Get("spawn");
    spawnPosition_ = ReadVector3(spawn.Get("position"), Vector3(0.0f, 1.0f, 0.0f));
    spawnYaw_ = spawn.Get("yaw").GetFloat(0.0f);

    const JSONValue& sun = root.Get("sun");
    sunDirection_ = ReadVector3(sun.Get("direction"), sunDirection_);
    sunBrightness_ = sun.Get("brightness").GetFloat(sunBrightness_);
    sunShadows_ = sun.Get("shadows").GetBool(sunShadows_);

    ambientColor_ = ReadColor(root.Get("ambient"), ambientColor_);

    const JSONValue& fog = root.Get("fog");
    fogColor_ = ReadColor(fog.Get("color"), fogColor_);
    fogStart_ = fog.Get("start").GetFloat(fogStart_);
    fogEnd_ = fog.Get("end").GetFloat(fogEnd_);

    const JSONValue& tracks = root.Get("tracks");
    if (tracks.IsArray())
    {
        for (unsigned i = 0; i < tracks.Size(); ++i)
        {
            const JSONValue& entry = tracks[i];
            TrackDesc track;
            track.axis_ = ReadString(entry.Get("axis"), "z") == "x" ? TrackDesc::Axis::AlongX
                                                                   : TrackDesc::Axis::AlongZ;
            track.offset_ = ReadVector3(entry.Get("offset"), Vector3::ZERO);
            track.width_ = entry.Get("width").GetFloat(80.0f);
            track.thickness_ = entry.Get("thickness").GetFloat(4.0f);

            const JSONValue& profile = entry.Get("profile");
            if (profile.IsArray())
            {
                for (unsigned j = 0; j < profile.Size(); ++j)
                {
                    const JSONValue& point = profile[j];
                    if (point.IsArray() && point.Size() >= 2)
                        track.profile_.push_back(Vector2(point[0].GetFloat(), point[1].GetFloat()));
                }
            }

            tracks_.push_back(track);
        }
    }

    // A single "terrain" object is the common case, but accepting an array costs nothing and leaves
    // room for a level made of more than one heightmap.
    const JSONValue& terrain = root.Get("terrain");
    if (terrain.IsObject())
        terrains_.push_back(ReadTerrain(terrain));
    else if (terrain.IsArray())
    {
        for (unsigned i = 0; i < terrain.Size(); ++i)
        {
            if (terrain[i].IsObject())
                terrains_.push_back(ReadTerrain(terrain[i]));
        }
    }

    const JSONValue& boxes = root.Get("boxes");
    if (boxes.IsArray())
    {
        for (unsigned i = 0; i < boxes.Size(); ++i)
        {
            const JSONValue& entry = boxes[i];
            BoxDesc box;
            box.name_ = ReadString(entry.Get("name"), "Box");
            box.material_ = ReadString(entry.Get("material"), "structure");
            box.position_ = ReadVector3(entry.Get("position"), Vector3::ZERO);
            box.size_ = ReadVector3(entry.Get("size"), Vector3::ONE);
            box.rotation_ = ReadVector3(entry.Get("rotation"), Vector3::ZERO);
            box.solid_ = entry.Get("solid").GetBool(true);
            boxes_.push_back(box);
        }
    }

    const JSONValue& cylinders = root.Get("cylinders");
    if (cylinders.IsArray())
    {
        for (unsigned i = 0; i < cylinders.Size(); ++i)
        {
            const JSONValue& entry = cylinders[i];
            CylinderDesc cylinder;
            cylinder.name_ = ReadString(entry.Get("name"), "Cylinder");
            cylinder.material_ = ReadString(entry.Get("material"), "structure");
            cylinder.position_ = ReadVector3(entry.Get("position"), Vector3::ZERO);
            cylinder.radius_ = entry.Get("radius").GetFloat(1.0f);
            cylinder.height_ = entry.Get("height").GetFloat(4.0f);
            cylinders_.push_back(cylinder);
        }
    }

    const JSONValue& targets = root.Get("targets");
    if (targets.IsArray())
    {
        for (unsigned i = 0; i < targets.Size(); ++i)
        {
            const JSONValue& entry = targets[i];
            TargetDesc target;
            target.name_ = ReadString(entry.Get("name"), "Target");
            target.material_ = ReadString(entry.Get("material"), "goal");
            target.position_ = ReadVector3(entry.Get("position"), Vector3::ZERO);
            target.size_ = ReadVector3(entry.Get("size"), Vector3(2.0f, 2.0f, 2.0f));
            target.health_ = entry.Get("health").GetFloat(100.0f);
            target.yaw_ = entry.Get("yaw").GetFloat(0.0f);
            targets_.push_back(target);
        }
    }

    const JSONValue& stations = root.Get("stations");
    if (stations.IsArray())
    {
        for (unsigned i = 0; i < stations.Size(); ++i)
        {
            const JSONValue& entry = stations[i];
            StationDesc station;
            station.name_ = ReadString(entry.Get("name"), "LoadoutStation");
            station.preset_ = ReadString(entry.Get("preset"), "");
            station.position_ = ReadVector3(entry.Get("position"), Vector3::ZERO);
            station.radius_ = entry.Get("radius").GetFloat(3.5f);
            station.locked_ = entry.Get("locked").GetBool(false);

            // A station with no preset can never be used, and the symptom (a key that does nothing)
            // is nowhere near the cause, so say so at load time.
            if (station.preset_.empty())
                URHO3D_LOGWARNING("Station '{}' names no loadout preset and cannot be used",
                    station.name_.c_str());

            stations_.push_back(station);
        }
    }

    // A level with no ground at all is almost always a format mistake rather than an intention,
    // and the symptom (everything falls forever) is far from the cause. Say so loudly.
    if (tracks_.empty())
        URHO3D_LOGERROR("Level '{}' defines no terrain profiles — the player will fall forever", name_);

    URHO3D_LOGINFO(
        "Level '{}' loaded: {} terrain profiles, {} terrain heightmaps, {} boxes, {} cylinders, {} targets, {} stations",
        name_, tracks_.size(), terrains_.size(), boxes_.size(), cylinders_.size(), targets_.size(), stations_.size());
    return true;
}

namespace
{

/// Walk every piece of level data and fold it into the given accumulator.
template <class T, class Folder>
T FoldLevel(const LevelDesc& desc, T initial, Folder folder)
{
    T value = initial;
    for (const TrackDesc& track : desc.tracks_)
    {
        for (const Vector2& point : track.profile_)
            value = folder(value, point);
        // The cross-axis extent only matters for tracks running along the other axis.
        value = folder(value, Vector2(track.offset_.z_ - track.width_ * 0.5f,
            track.offset_.x_ - track.width_ * 0.5f));
        value = folder(value, Vector2(track.offset_.z_ + track.width_ * 0.5f,
            track.offset_.x_ + track.width_ * 0.5f));
    }
    for (const BoxDesc& box : desc.boxes_)
    {
        value = folder(value, Vector2(box.position_.z_ - box.size_.z_ * 0.5f,
            box.position_.y_ - box.size_.y_ * 0.5f));
        value = folder(value, Vector2(box.position_.z_ + box.size_.z_ * 0.5f,
            box.position_.y_ + box.size_.y_ * 0.5f));
    }
    return value;
}

}

float LevelDesc::GetMinHeight() const
{
    // Boxes contribute their own y, but a track point's y is point.y_; folding both through the
    // same helper would mix axes, so heights are taken directly.
    float value = 0.0f;
    for (const TrackDesc& track : tracks_)
        for (const Vector2& point : track.profile_)
            value = Min(value, point.y_);
    for (const BoxDesc& box : boxes_)
        value = Min(value, box.position_.y_ - box.size_.y_ * 0.5f);
    for (const TargetDesc& target : targets_)
        value = Min(value, target.position_.y_ - target.size_.y_ * 0.5f);
    for (const TerrainDesc& terrain : terrains_)
        value = Min(value, terrain.position_.y_);
    return value;
}

float LevelDesc::GetMaxHeight() const
{
    float value = 0.0f;
    for (const TrackDesc& track : tracks_)
        for (const Vector2& point : track.profile_)
            value = Max(value, point.y_);
    for (const BoxDesc& box : boxes_)
        value = Max(value, box.position_.y_ + box.size_.y_ * 0.5f);
    for (const TargetDesc& target : targets_)
        value = Max(value, target.position_.y_ + target.size_.y_ * 0.5f);
    for (const TerrainDesc& terrain : terrains_)
        value = Max(value, terrain.position_.y_ + terrain.amplitude_);
    return value;
}

float LevelDesc::GetMinX() const
{
    float value = 0.0f;
    for (const TrackDesc& track : tracks_)
    {
        if (track.axis_ == TrackDesc::Axis::AlongZ)
            value = Min(value, track.offset_.x_ - track.width_ * 0.5f);
        else
        {
            for (const Vector2& point : track.profile_)
                value = Min(value, point.x_);
        }
    }
    for (const BoxDesc& box : boxes_)
        value = Min(value, box.position_.x_ - box.size_.x_ * 0.5f);
    for (const TargetDesc& target : targets_)
        value = Min(value, target.position_.x_ - target.size_.x_ * 0.5f);
    for (const TerrainDesc& terrain : terrains_)
        value = Min(value, terrain.position_.x_);
    return value;
}

float LevelDesc::GetMaxX() const
{
    float value = 0.0f;
    for (const TrackDesc& track : tracks_)
    {
        if (track.axis_ == TrackDesc::Axis::AlongZ)
            value = Max(value, track.offset_.x_ + track.width_ * 0.5f);
        else
        {
            for (const Vector2& point : track.profile_)
                value = Max(value, point.x_);
        }
    }
    for (const BoxDesc& box : boxes_)
        value = Max(value, box.position_.x_ + box.size_.x_ * 0.5f);
    for (const TargetDesc& target : targets_)
        value = Max(value, target.position_.x_ + target.size_.x_ * 0.5f);
    for (const TerrainDesc& terrain : terrains_)
        value = Max(value, terrain.position_.x_ + (float)terrain.size_ * terrain.spacing_);
    return value;
}

float LevelDesc::GetMinZ() const
{
    float value = 0.0f;
    for (const TrackDesc& track : tracks_)
    {
        if (track.axis_ == TrackDesc::Axis::AlongZ)
        {
            for (const Vector2& point : track.profile_)
                value = Min(value, point.x_);
        }
        else
        {
            value = Min(value, track.offset_.z_ - track.width_ * 0.5f);
        }
    }
    for (const BoxDesc& box : boxes_)
        value = Min(value, box.position_.z_ - box.size_.z_ * 0.5f);
    for (const TargetDesc& target : targets_)
        value = Min(value, target.position_.z_ - target.size_.z_ * 0.5f);
    for (const TerrainDesc& terrain : terrains_)
        value = Min(value, terrain.position_.z_);
    return value;
}

float LevelDesc::GetMaxZ() const
{
    float value = 0.0f;
    for (const TrackDesc& track : tracks_)
    {
        if (track.axis_ == TrackDesc::Axis::AlongZ)
        {
            for (const Vector2& point : track.profile_)
                value = Max(value, point.x_);
        }
        else
        {
            value = Max(value, track.offset_.z_ + track.width_ * 0.5f);
        }
    }
    for (const BoxDesc& box : boxes_)
        value = Max(value, box.position_.z_ + box.size_.z_ * 0.5f);
    for (const TargetDesc& target : targets_)
        value = Max(value, target.position_.z_ + target.size_.z_ * 0.5f);
    for (const TerrainDesc& terrain : terrains_)
        value = Max(value, terrain.position_.z_ + (float)terrain.size_ * terrain.spacing_);
    return value;
}

/// Scene components must be in the context's factory before a node can create one, or
/// CreateComponent logs "unknown component type" and hands back null. Guarded by IsReflected
/// because registering the same type twice is an error in the engine's own log.
void EnsureComponentsRegistered(Context* context)
{
    if (!context->IsReflected<Health>())
        Health::RegisterObject(context);
    if (!context->IsReflected<TargetDummy>())
        TargetDummy::RegisterObject(context);
    if (!context->IsReflected<LoadoutStation>())
        LoadoutStation::RegisterObject(context);
}

void BuildLevel(Context* context, Scene* scene, const LevelDesc& desc, MaterialLibrary& materials)
{
    EnsureComponentsRegistered(context);

    BuildEnvironment(scene, desc);

    for (const TrackDesc& track : desc.tracks_)
        BuildTrack(scene, track, materials);

    // Heightmap terrain is real ground: both the drawn hills and the collision under them. It is kept
    // separate from the profiles because the profiles are cross-sections and this is a field. The
    // material is cloned and tiled to the terrain's size so the ground pattern keeps its world scale.
    for (const TerrainDesc& terrain : desc.terrains_)
    {
        const float span = (float)terrain.size_ * terrain.spacing_;
        SharedPtr<Material> material =
            materials.CreateTiled(materials.Get(terrain.material_), Vector2(span, span));
        BuildTerrain(context, scene, terrain, material);
    }

    for (const BoxDesc& box : desc.boxes_)
    {
        // A solid skiable box (the flat jetpack pad, say) is a surface too, so it gets the pattern at
        // the same world scale. Props keep their own flat materials. The clone is held in a local so
        // it outlives the call: SetMaterial copies it, but the raw pointer must stay valid across it.
        SharedPtr<Material> tiled;
        Material* material = materials.Get(box.material_);
        if (box.solid_ && box.material_ == "ground")
        {
            tiled = materials.CreateTiled(material, Vector2(box.size_.x_, box.size_.z_));
            material = tiled.Get();
        }
        CreateStaticBox(scene, box.name_, box.position_, box.size_, box.rotation_, material, box.solid_);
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
}

}
