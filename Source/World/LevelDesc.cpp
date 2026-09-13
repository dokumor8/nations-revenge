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

#include "Core/CollisionLayers.h"
#include "Core/MaterialLibrary.h"

namespace Nr
{

namespace
{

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

/// Turn the (z, y) profile into a chain of rotated slabs whose top faces are exactly the profile.
void BuildTrack(Scene* scene, const TrackDesc& track, Material* material)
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
        // Upward normal of the segment, in the (z, y) plane.
        const Vector2 normal(-direction.y_, direction.x_);

        const Vector2 middle = (from + to) * 0.5f;

        const Vector3 position(
            0.0f,
            middle.y_ - normal.y_ * track.thickness_ * 0.5f,
            middle.x_ - normal.x_ * track.thickness_ * 0.5f);

        // Rotation about x by -atan2(dy, dz) takes the slab's local +z onto the segment direction.
        const float pitch = -atan2f(direction.y_, direction.x_) / M_DEGTORAD;

        CreateStaticBox(scene, "Track", position,
            Vector3(track.width_, track.thickness_, length), Vector3(pitch, 0.0f, 0.0f), material);
    }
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

    const float minHeight = desc.GetProfileMinHeight();
    const float minZ = desc.GetProfileMinZ();
    const float maxZ = desc.GetProfileMaxZ();

    Node* zoneNode = scene->CreateChild("Zone");
    auto* zone = zoneNode->CreateComponent<Zone>();
    zone->SetBoundingBox(BoundingBox(
        Vector3(-600.0f, minHeight - 200.0f, minZ - 300.0f),
        Vector3(600.0f, minHeight + 600.0f, maxZ + 300.0f)));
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

    const JSONValue& track = root.Get("track");
    track_.width_ = track.Get("width").GetFloat(80.0f);
    track_.thickness_ = track.Get("thickness").GetFloat(4.0f);
    const JSONValue& profile = track.Get("profile");
    if (profile.IsArray())
    {
        for (unsigned i = 0; i < profile.Size(); ++i)
        {
            const JSONValue& point = profile[i];
            if (point.IsArray() && point.Size() >= 2)
                track_.profile_.push_back(Vector2(point[0].GetFloat(), point[1].GetFloat()));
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

    URHO3D_LOGINFO("Level '{}' loaded: {} track segments, {} boxes, {} cylinders", name_,
        track_.profile_.size(), boxes_.size(), cylinders_.size());
    return true;
}

float LevelDesc::GetProfileMinHeight() const
{
    float value = 0.0f;
    for (const Vector2& point : track_.profile_)
        value = Min(value, point.y_);
    for (const BoxDesc& box : boxes_)
        value = Min(value, box.position_.y_ - box.size_.y_ * 0.5f);
    return value;
}

float LevelDesc::GetProfileMaxHeight() const
{
    float value = 0.0f;
    for (const Vector2& point : track_.profile_)
        value = Max(value, point.y_);
    for (const BoxDesc& box : boxes_)
        value = Max(value, box.position_.y_ + box.size_.y_ * 0.5f);
    return value;
}

float LevelDesc::GetProfileMinZ() const
{
    float value = 0.0f;
    for (const Vector2& point : track_.profile_)
        value = Min(value, point.x_);
    for (const BoxDesc& box : boxes_)
        value = Min(value, box.position_.z_ - box.size_.z_ * 0.5f);
    return value;
}

float LevelDesc::GetProfileMaxZ() const
{
    float value = 0.0f;
    for (const Vector2& point : track_.profile_)
        value = Max(value, point.x_);
    for (const BoxDesc& box : boxes_)
        value = Max(value, box.position_.z_ + box.size_.z_ * 0.5f);
    return value;
}

void BuildLevel(Context* context, Scene* scene, const LevelDesc& desc, MaterialLibrary& materials)
{
    BuildEnvironment(scene, desc);

    BuildTrack(scene, desc.track_, materials.track_.Get());

    for (const BoxDesc& box : desc.boxes_)
    {
        CreateStaticBox(scene, box.name_, box.position_, box.size_, box.rotation_,
            materials.Get(box.material_), box.solid_);
    }

    for (const CylinderDesc& cylinder : desc.cylinders_)
        CreateStaticCylinder(scene, cylinder, materials.Get(cylinder.material_));
}

}
