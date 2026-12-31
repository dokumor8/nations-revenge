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
#include "World/Structure.h"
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

/// Lowercase ASCII only, for the keywords a level file writes ("East", "Heavy").
ea::string LowerAscii(ea::string text)
{
    for (char& c : text)
    {
        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
    }
    return text;
}

/// A heightmap block. Every field has a default, so a level can say just "terrain": { "position":
/// [...] } and get something reasonable rather than an error.
TerrainDesc ReadTerrain(const JSONValue& entry)
{
    TerrainDesc terrain;
    terrain.name_ = ReadString(entry.Get("name"), "Terrain");
    terrain.position_ = ReadVector3(entry.Get("position"), Vector3::ZERO);
    terrain.size_ = entry.Get("size").GetInt(terrain.size_);
    terrain.sizeZ_ = entry.Get("sizeZ").GetInt(0);
    terrain.spacing_ = entry.Get("spacing").GetFloat(terrain.spacing_);
    terrain.amplitude_ = entry.Get("amplitude").GetFloat(terrain.amplitude_);
    if (!entry.Get("hillFloor").IsNull())
    {
        terrain.hasHillFloor_ = true;
        terrain.hillFloor_ = entry.Get("hillFloor").GetFloat(terrain.position_.y_);
    }
    terrain.octaves_ = entry.Get("octaves").GetInt(terrain.octaves_);
    terrain.seed_ = entry.Get("seed").GetUInt(terrain.seed_);
    terrain.frequency_ = entry.Get("frequency").GetFloat(terrain.frequency_);
    terrain.material_ = ReadString(entry.Get("material"), terrain.material_);
    terrain.heightmap_ = ReadString(entry.Get("heightmap"), "");
    terrain.exportHeightmap_ = ReadString(entry.Get("exportHeightmap"), "");
    terrain.applyModifiersToHeightmap_ = entry.Get("applyModifiersToHeightmap").GetBool(terrain.applyModifiersToHeightmap_);
    terrain.detailAmplitude_ = entry.Get("detailAmplitude").GetFloat(terrain.detailAmplitude_);
    terrain.detailOctaves_ = entry.Get("detailOctaves").GetInt(terrain.detailOctaves_);
    terrain.detailFrequency_ = entry.Get("detailFrequency").GetFloat(terrain.detailFrequency_);
    terrain.waveAmplitude_ = entry.Get("waveAmplitude").GetFloat(terrain.waveAmplitude_);
    terrain.waveWavelength_ = entry.Get("waveWavelength").GetFloat(terrain.waveWavelength_);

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

    const JSONValue& pads = entry.Get("pads");
    if (pads.IsArray())
    {
        for (unsigned i = 0; i < pads.Size(); ++i)
        {
            const JSONValue& padEntry = pads[i];
            if (!padEntry.IsObject())
                continue;
            TerrainPadDesc padDesc;
            padDesc.centre_ = ReadVector2(padEntry.Get("position"), Vector2::ZERO);
            padDesc.size_ = ReadVector2(padEntry.Get("size"), Vector2::ZERO);
            padDesc.height_ = padEntry.Get("height").GetFloat(0.0f);
            padDesc.blend_ = padEntry.Get("blend").GetFloat(24.0f);
            if (padDesc.size_.x_ > 0.0f && padDesc.size_.y_ > 0.0f)
                terrain.pads_.push_back(padDesc);
        }
    }

    const JSONValue& pad = entry.Get("pad");
    if (pad.IsObject())
    {
        terrain.padCentre_ = ReadVector2(pad.Get("position"), Vector2::ZERO);
        terrain.padSize_ = ReadVector2(pad.Get("size"), Vector2::ZERO);
        terrain.padHeight_ = pad.Get("height").GetFloat(terrain.padHeight_);
        terrain.padBlend_ = pad.Get("blend").GetFloat(terrain.padBlend_);
        // A pad needs a footprint; without one the height is meaningless.
        terrain.pad_ = terrain.padSize_.x_ > 0.0f && terrain.padSize_.y_ > 0.0f;
        if (terrain.pad_)
        {
            TerrainPadDesc padDesc;
            padDesc.centre_ = terrain.padCentre_;
            padDesc.size_ = terrain.padSize_;
            padDesc.height_ = terrain.padHeight_;
            padDesc.blend_ = terrain.padBlend_;
            terrain.pads_.push_back(padDesc);
        }
    }

    const JSONValue& site = entry.Get("site");
    if (site.IsObject())
    {
        terrain.siteCentre_ = ReadVector2(site.Get("position"), Vector2::ZERO);
        terrain.siteInnerRadius_ = site.Get("innerRadius").GetFloat(terrain.siteInnerRadius_);
        terrain.siteOuterRadius_ = site.Get("outerRadius").GetFloat(terrain.siteOuterRadius_);
        terrain.siteScale_ = site.Get("scale").GetFloat(terrain.siteScale_);
        terrain.site_ = terrain.siteOuterRadius_ > terrain.siteInnerRadius_;
    }

    const JSONValue& roads = entry.Get("roads");
    if (roads.IsArray())
    {
        for (unsigned i = 0; i < roads.Size(); ++i)
        {
            const JSONValue& roadEntry = roads[i];
            RoadDesc road;
            const JSONValue& points = roadEntry.Get("points");
            if (points.IsArray())
            {
                for (unsigned p = 0; p < points.Size(); ++p)
                    road.points_.push_back(ReadVector2(points[p], Vector2::ZERO));
            }
            road.width_ = roadEntry.Get("width").GetFloat(road.width_);
            road.depth_ = roadEntry.Get("depth").GetFloat(road.depth_);
            road.flatWidth_ = Max(0.0f, roadEntry.Get("flatWidth").GetFloat(0.0f));
            road.direction_ = LowerAscii(ReadString(roadEntry.Get("direction"), ""));
            const JSONValue& floorStart = roadEntry.Get("floorStart");
            const JSONValue& floorEnd = roadEntry.Get("floorEnd");
            const JSONValue& floorVal = roadEntry.Get("floor");
            if (!floorStart.IsNull() || !floorEnd.IsNull() || !floorVal.IsNull())
            {
                road.hasFloor_ = true;
                const float fallback = floorVal.GetFloat(terrain.pad_ ? terrain.padHeight_ : terrain.position_.y_);
                road.floorStart_ = floorStart.GetFloat(fallback);
                road.floorEnd_ = floorEnd.GetFloat(road.floorStart_);
            }
            const JSONValue& approach = roadEntry.Get("approach");
            if (approach.IsArray())
            {
                for (unsigned a = 0; a < approach.Size(); ++a)
                    road.approach_.push_back(ReadVector2(approach[a], Vector2::ZERO));
            }
            if (road.points_.size() >= 2 && road.width_ > 0.0f && (road.depth_ > 0.0f || road.hasFloor_))
                terrain.roads_.push_back(road);
        }
    }

    return terrain;
}

/// Add one solid box to a level's list. The base generator below is written in terms of these so the
/// geometry reads as the shape it makes rather than as centre/size arithmetic on every line.
void AddSolidBox(ea::vector<BoxDesc>& boxes, const ea::string& name, const ea::string& material,
    const Vector3& centre, const Vector3& size)
{
    BoxDesc box;
    box.name_ = name;
    box.material_ = material;
    box.position_ = centre;
    box.size_ = size;
    boxes.push_back(box);
}

void AddSolidCylinder(ea::vector<CylinderDesc>& cylinders, const ea::string& name,
    const ea::string& material, const Vector3& centre, float radius, float height)
{
    CylinderDesc cylinder;
    cylinder.name_ = name;
    cylinder.material_ = material;
    cylinder.position_ = centre;
    cylinder.radius_ = radius;
    cylinder.height_ = height;
    cylinders.push_back(cylinder);
}

/// A wall with a full-height gateway in the middle: two solid segments and an opening between them.
/// alongZ means the wall runs along z (an east or west wall); otherwise it runs along x.
void AddGatedWall(ea::vector<BoxDesc>& boxes, const ea::string& material, const Vector3& centre,
    bool alongZ, float length, float gate, float thickness, float height)
{
    const float segment = (length - gate) * 0.5f;
    if (segment <= 0.0f)
        return;

    // Half the gap between the wall's middle and one segment's middle.
    const float offset = gate * 0.5f + segment * 0.5f;
    const Vector3 along = alongZ ? Vector3(0.0f, 0.0f, offset) : Vector3(offset, 0.0f, 0.0f);
    const Vector3 size = alongZ ? Vector3(thickness, height, segment) : Vector3(segment, height, thickness);

    AddSolidBox(boxes, "BaseWall", material, centre + along, size);
    AddSolidBox(boxes, "BaseWall", material, centre - along, size);
}

/// Expand a "defenseBase" block into ordinary boxes and cylinders.
///
/// The base is a composition, not a new kind of object: turning it into boxes at load time means the
/// level format stays "a list of props", the extents and rendering paths need no changes, and the
/// whole base is still tuned from a handful of numbers in the level file rather than from code.
///
/// Shape, as asked for and as the reference level shows: a walled courtyard whose four walls each
/// have a gateway, corner towers, and a roofed hall in the middle with doors on the east and west so
/// a skier can cross it in a straight line. The hall's only vertical way in is a hole in the middle
/// of its roof, over the equipment.
///
/// Every wall is sunk by `foundation` below the reference ground. The courtyard is uneven ground, not
/// a slab, so a wall that stopped at `ground` would float over every dip.
void ExpandDefenseBase(const JSONValue& entry, ea::vector<BoxDesc>& boxes,
    ea::vector<CylinderDesc>& cylinders, ea::vector<TurretDesc>& turrets, BaseZoneDesc& zone)
{
    const Vector3 origin = ReadVector3(entry.Get("position"), Vector3::ZERO);
    const float ground = entry.Get("ground").GetFloat(0.0f);
    const float foundation = entry.Get("foundation").GetFloat(14.0f);

    /// Courtyard. ///
    const JSONValue& courtyard = entry.Get("courtyard");
    const Vector2 courtyardSize = ReadVector2(courtyard.Get("size"), Vector2(190.0f, 160.0f));
    const float wallHeight = courtyard.Get("wallHeight").GetFloat(10.0f);
    const float wallThickness = courtyard.Get("wallThickness").GetFloat(3.0f);
    const float gateWidth = courtyard.Get("gateWidth").GetFloat(16.0f);
    const bool southGate = courtyard.Get("southGate").GetBool(true);
    const ea::string wallMaterial = ReadString(courtyard.Get("material"), "tower");

    const float halfX = courtyardSize.x_ * 0.5f;
    const float halfZ = courtyardSize.y_ * 0.5f;
    // The alert rings, for whoever is watching the base.
    zone.centre_ = origin;
    zone.courtyardHalf_ = Vector2(halfX, halfZ);
    // One combined height from the buried foot to the wall walk; the height in the file is the part
    // that stands above the reference ground.
    const float wallTotal = wallHeight + foundation;
    const float wallY = ground + (wallHeight - foundation) * 0.5f;
    // The wall sits outside the courtyard's inner face, so the size asked for is the usable space.
    const float wallOffsetX = halfX + wallThickness * 0.5f;
    const float wallOffsetZ = halfZ + wallThickness * 0.5f;

    AddGatedWall(boxes, wallMaterial, Vector3(origin.x_ + wallOffsetX, wallY, origin.z_), true,
        courtyardSize.y_, gateWidth, wallThickness, wallTotal);
    AddGatedWall(boxes, wallMaterial, Vector3(origin.x_ - wallOffsetX, wallY, origin.z_), true,
        courtyardSize.y_, gateWidth, wallThickness, wallTotal);
    AddGatedWall(boxes, wallMaterial, Vector3(origin.x_, wallY, origin.z_ + wallOffsetZ), false,
        courtyardSize.x_, gateWidth, wallThickness, wallTotal);
    if (southGate)
    {
        AddGatedWall(boxes, wallMaterial, Vector3(origin.x_, wallY, origin.z_ - wallOffsetZ), false,
            courtyardSize.x_, gateWidth, wallThickness, wallTotal);
    }
    else
    {
        AddSolidBox(boxes, "BaseWall", wallMaterial,
            Vector3(origin.x_, wallY, origin.z_ - wallOffsetZ),
            Vector3(courtyardSize.x_, wallTotal, wallThickness));
    }

    // Corner towers, as in the reference: they read the compound from a distance and give the walls
    // something to run into. Decoration, but cheap and structural to the silhouette.
    const float towerSize = wallThickness * 4.0f;
    const float towerTop = ground + wallHeight + 5.0f;
    const float towerHeight = towerTop - (ground - foundation);
    for (int signX = -1; signX <= 1; signX += 2)
    {
        for (int signZ = -1; signZ <= 1; signZ += 2)
        {
            AddSolidBox(boxes, "BaseCornerTower", wallMaterial,
                Vector3(origin.x_ + (float)signX * wallOffsetX, towerTop - towerHeight * 0.5f,
                    origin.z_ + (float)signZ * wallOffsetZ),
                Vector3(towerSize, towerHeight, towerSize));
        }
    }

    /// Gun emplacements, on the walls named in the block: a pedestal on the wall walk and a turret
    /// above it that the player can climb into. One per wall segment, so a pair flanks each gateway.
    const JSONValue& turretSides = entry.Get("turrets");
    if (turretSides.IsArray())
    {
        const float segment = (courtyardSize.y_ - gateWidth) * 0.5f;
        const float flank = gateWidth * 0.5f + segment * 0.5f;
        for (unsigned i = 0; i < turretSides.Size(); ++i)
        {
            const ea::string side = ReadString(turretSides[i], "");
            float x = origin.x_;
            float yaw = 0.0f;
            if (side == "east")
            {
                x = origin.x_ + wallOffsetX;
                yaw = 90.0f;
            }
            else if (side == "west")
            {
                x = origin.x_ - wallOffsetX;
                yaw = -90.0f;
            }
            else
                continue;

            for (int sign = -1; sign <= 1; sign += 2)
            {
                const float z = origin.z_ + (float)sign * flank;
                AddSolidCylinder(cylinders, "BaseTurretBase", "tower",
                    Vector3(x, ground + wallHeight + 0.6f, z), 1.6f, 1.2f);

                TurretDesc turret;
                turret.position_ = Vector3(x, ground + wallHeight + 2.0f, z);
                turret.yaw_ = yaw;
                turrets.push_back(turret);
            }
        }
    }

    /// The hall. ///
    const JSONValue& building = entry.Get("building");
    const Vector2 buildingSize = ReadVector2(building.Get("size"), Vector2(40.0f, 32.0f));
    const float hallHeight = building.Get("wallHeight").GetFloat(9.0f);
    const float hallThickness = building.Get("wallThickness").GetFloat(2.0f);
    const float doorWidth = building.Get("doorWidth").GetFloat(14.0f);
    const float northDoorWidth = building.Get("northDoorWidth").GetFloat(0.0f);
    const float southDoorWidth = building.Get("southDoorWidth").GetFloat(0.0f);
    const float doorHeight = building.Get("doorHeight").GetFloat(7.0f);
    const float roofThickness = building.Get("roofThickness").GetFloat(1.5f);
    const float roofHole = building.Get("roofHole").GetFloat(12.0f);
    const ea::string hallMaterial = ReadString(building.Get("material"), "structure");
    const ea::string ceilingMaterial = ReadString(building.Get("ceilingMaterial"), "tower");

    const float hallHalfX = buildingSize.x_ * 0.5f;
    const float hallHalfZ = buildingSize.y_ * 0.5f;
    zone.buildingHalf_ = Vector2(Max(hallHalfX - hallThickness, 1.0f),
        Max(hallHalfZ - hallThickness, 1.0f));
    const float hallOffsetX = hallHalfX - hallThickness * 0.5f;
    const float hallOffsetZ = hallHalfZ - hallThickness * 0.5f;
    // Same buried-foot treatment as the courtyard walls.
    const float hallTotal = hallHeight + foundation;
    const float hallY = ground + (hallHeight - foundation) * 0.5f;

    // East and west walls: two segments each with the doorway between them, plus a lintel above the
    // opening up to the wall top. The doorway is the "wide corridor" the level is skied through.
    const float doorSegment = (buildingSize.y_ - doorWidth) * 0.5f;
    const float doorFlank = doorWidth * 0.5f + doorSegment * 0.5f;
    const float lintelHeight = Max(hallHeight - doorHeight, 0.0f);
    for (int sign = -1; sign <= 1; sign += 2)
    {
        const float x = origin.x_ + (float)sign * hallOffsetX;
        AddSolidBox(boxes, "BaseHallWall", hallMaterial,
            Vector3(x, hallY, origin.z_ + doorFlank), Vector3(hallThickness, hallTotal, doorSegment));
        AddSolidBox(boxes, "BaseHallWall", hallMaterial,
            Vector3(x, hallY, origin.z_ - doorFlank), Vector3(hallThickness, hallTotal, doorSegment));
        if (lintelHeight > 0.0f)
        {
            AddSolidBox(boxes, "BaseHallLintel", hallMaterial,
                Vector3(x, ground + doorHeight + lintelHeight * 0.5f, origin.z_),
                Vector3(hallThickness, lintelHeight, doorWidth));
        }
    }

    // North and south walls: optionally gated (northDoorWidth / southDoorWidth) so the front
    // gate opens North toward the battlefield and the South Respawn Room connects straight into
    // the generator hall, or solid when omitted.
    const auto addEndWall = [&](int sign, float endDoorWidth)
    {
        const float z = origin.z_ + (float)sign * hallOffsetZ;
        if (endDoorWidth > 0.0f && endDoorWidth < buildingSize.x_)
        {
            const float seg = (buildingSize.x_ - endDoorWidth) * 0.5f;
            const float flank = endDoorWidth * 0.5f + seg * 0.5f;
            AddSolidBox(boxes, "BaseHallWall", hallMaterial,
                Vector3(origin.x_ + flank, hallY, z), Vector3(seg, hallTotal, hallThickness));
            AddSolidBox(boxes, "BaseHallWall", hallMaterial,
                Vector3(origin.x_ - flank, hallY, z), Vector3(seg, hallTotal, hallThickness));
            if (lintelHeight > 0.0f)
            {
                AddSolidBox(boxes, "BaseHallLintel", hallMaterial,
                    Vector3(origin.x_, ground + doorHeight + lintelHeight * 0.5f, z),
                    Vector3(endDoorWidth, lintelHeight, hallThickness));
            }
        }
        else
        {
            AddSolidBox(boxes, "BaseHallWall", hallMaterial,
                Vector3(origin.x_, hallY, z),
                Vector3(buildingSize.x_, hallTotal, hallThickness));
        }
    };
    addEndWall(1, northDoorWidth);
    addEndWall(-1, southDoorWidth);

    // The roof: a solid lid on the walls with one square opening in the middle, over the equipment.
    // The reference level is roofed like this, and it makes the room a dark defensible box whose only
    // vertical way in is a hole the player has to line up - which is a better problem than a slot.
    // Four slabs leave the hole open: the hole is the gap between them.
    const float roofY = ground + hallHeight + roofThickness * 0.5f;
    const float roofHalfX = hallHalfX + 1.0f;
    const float roofHalfZ = hallHalfZ + 1.0f;
    const float holeHalf = Clamp(roofHole * 0.5f, 0.0f, Min(roofHalfX, roofHalfZ) - 1.0f);
    const float stripX = roofHalfZ - holeHalf;
    const float stripZ = roofHalfX - holeHalf;
    if (stripX > 0.0f && stripZ > 0.0f)
    {
        AddSolidBox(boxes, "BaseHallRoof", ceilingMaterial,
            Vector3(origin.x_, roofY, origin.z_ - (roofHalfZ + holeHalf) * 0.5f),
            Vector3(roofHalfX * 2.0f, roofThickness, stripX));
        AddSolidBox(boxes, "BaseHallRoof", ceilingMaterial,
            Vector3(origin.x_, roofY, origin.z_ + (roofHalfZ + holeHalf) * 0.5f),
            Vector3(roofHalfX * 2.0f, roofThickness, stripX));
        AddSolidBox(boxes, "BaseHallRoof", ceilingMaterial,
            Vector3(origin.x_ - (roofHalfX + holeHalf) * 0.5f, roofY, origin.z_),
            Vector3(stripZ, roofThickness, roofHole));
        AddSolidBox(boxes, "BaseHallRoof", ceilingMaterial,
            Vector3(origin.x_ + (roofHalfX + holeHalf) * 0.5f, roofY, origin.z_),
            Vector3(stripZ, roofThickness, roofHole));
    }

    // The canopy: a smaller second roof floating above the hole on four pillars. It is the answer to
    // "fly over the base and shoot down the hole": from the air the generator is covered, and the only
    // way in is from the side, under the canopy and down. The pillars stand outside the hole, so the
    // hole itself is still clear.
    const JSONValue& canopy = building.Get("canopy");
    const float canopySize = canopy.Get("size").GetFloat(16.0f);
    const float canopyHeight = canopy.Get("height").GetFloat(5.0f);
    const float canopyThickness = canopy.Get("thickness").GetFloat(1.5f);
    const float canopyPillar = canopy.Get("pillar").GetFloat(1.5f);
    if (canopySize > holeHalf * 2.0f && canopyHeight > 0.0f)
    {
        const float roofTop = ground + hallHeight + roofThickness;
        AddSolidBox(boxes, "BaseHallCanopy", ceilingMaterial,
            Vector3(origin.x_, roofTop + canopyHeight + canopyThickness * 0.5f, origin.z_),
            Vector3(canopySize, canopyThickness, canopySize));

        const float pillarOffset = canopySize * 0.5f - canopyPillar * 0.5f;
        const float pillarY = roofTop + canopyHeight * 0.5f;
        for (int signX = -1; signX <= 1; signX += 2)
        {
            for (int signZ = -1; signZ <= 1; signZ += 2)
            {
                AddSolidBox(boxes, "BaseHallCanopyPillar", hallMaterial,
                    Vector3(origin.x_ + (float)signX * pillarOffset, pillarY,
                        origin.z_ + (float)signZ * pillarOffset),
                    Vector3(canopyPillar, canopyHeight, canopyPillar));
            }
        }
    }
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
    const Vector3& size, const Vector3& rotationDegrees, Material* material, bool solid = true,
    bool visible = true)
{
    auto* cache = scene->GetContext()->GetSubsystem<ResourceCache>();

    Node* node = scene->CreateChild(name);
    node->SetPosition(position);
    node->SetRotation(Quaternion(rotationDegrees.x_, rotationDegrees.y_, rotationDegrees.z_));

    // An invisible bound: collision with nothing drawn. The material is ignored, not defaulted, so a
    // map's edge never accidentally shows up as a wall.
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
    if (desc.useHeightFog_)
    {
        zone->SetHeightFog(true);
        zone->SetFogHeight(desc.fogHeight_);
        zone->SetFogHeightScale(desc.fogHeightScale_);
    }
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
    fogEnd_ = Max(fogEnd_, fogStart_ + 1.0f);
    useHeightFog_ = fog.Get("heightFog").GetBool(useHeightFog_);
    fogHeight_ = fog.Get("fogHeight").GetFloat(fogHeight_);
    fogHeightScale_ = fog.Get("fogHeightScale").GetFloat(fogHeightScale_);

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
            box.visible_ = entry.Get("visible").GetBool(true);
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

    // The defense base is a composition, expanded here into the ordinary box and cylinder lists so
    // everything downstream (extents, rendering, collision) treats it as level geometry.
    const JSONValue& defenseBase = root.Get("defenseBase");
    if (defenseBase.IsObject())
    {
        ExpandDefenseBase(defenseBase, boxes_, cylinders_, turrets_, baseZone_);
        hasBaseZone_ = true;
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

    const JSONValue& generator = root.Get("generator");
    if (generator.IsObject())
    {
        generator_.name_ = ReadString(generator.Get("name"), "Generator");
        generator_.position_ = ReadVector3(generator.Get("position"), Vector3::ZERO);
        generator_.size_ = ReadVector3(generator.Get("size"), generator_.size_);
        generator_.health_ = generator.Get("health").GetFloat(generator_.health_);
        hasGenerator_ = true;
    }

    const JSONValue& transmissionStations = root.Get("transmissionStations");
    if (transmissionStations.IsArray())
    {
        for (unsigned i = 0; i < transmissionStations.Size(); ++i)
        {
            const JSONValue& entry = transmissionStations[i];
            if (!entry.IsObject())
                continue;
            TransmissionStationDesc tx;
            tx.name_ = ReadString(entry.Get("name"), Format("TX-{}", i + 1));
            tx.position_ = ReadVector3(entry.Get("position"), Vector3::ZERO);
            tx.health_ = entry.Get("health").GetFloat(tx.health_);
            tx.size_ = ReadVector3(entry.Get("size"), tx.size_);
            transmissionStations_.push_back(tx);
        }
    }

    const JSONValue& waveDefaults = root.Get("waveDefaults");
    if (waveDefaults.IsObject())
    {
        waves_.defaultStagger_ = waveDefaults.Get("stagger").GetFloat(waves_.defaultStagger_);
        waves_.spawnDistance_ = waveDefaults.Get("spawnDistance").GetFloat(waves_.spawnDistance_);
        waves_.spawnSpread_ = waveDefaults.Get("spawnSpread").GetFloat(waves_.spawnSpread_);
    }

    const JSONValue& waves = root.Get("waves");
    if (waves.IsArray())
    {
        for (unsigned i = 0; i < waves.Size(); ++i)
        {
            const JSONValue& entry = waves[i];
            WaveDesc wave;
            wave.at_ = entry.Get("at").GetFloat(wave.at_);
            wave.announce_ = entry.Get("announce").GetBool(wave.announce_);

            // A wave's own weapon/type/stagger/target are defaults for its small waves; one can override.
            const ea::string weaponDefault = LowerAscii(ReadString(entry.Get("weapon"), "mixed"));
            const ea::string typeDefault = LowerAscii(ReadString(entry.Get("type"), ""));
            const float staggerDefault = entry.Get("stagger").GetFloat(-1.0f);
            const ea::string targetDefault = LowerAscii(ReadString(entry.Get("target"), ""));

            const JSONValue& smallWaves = entry.Get("smallWaves");
            if (smallWaves.IsArray())
            {
                for (unsigned g = 0; g < smallWaves.Size(); ++g)
                {
                    const JSONValue& small = smallWaves[g];
                    SmallWaveDesc desc;
                    desc.from_ = ReadString(small.Get("from"), "");
                    desc.count_ = small.Get("count").GetInt(desc.count_);
                    desc.weapon_ = LowerAscii(ReadString(small.Get("weapon"), weaponDefault));
                    desc.type_ = LowerAscii(ReadString(small.Get("type"), typeDefault));
                    desc.stagger_ = small.Get("stagger").GetFloat(staggerDefault);
                    desc.delay_ = small.Get("delay").GetFloat(0.0f);
                    desc.target_ = LowerAscii(ReadString(small.Get("target"), targetDefault));
                    if (desc.count_ <= 0)
                        continue;
                    wave.smallWaves_.push_back(desc);
                }
            }
            else
            {
                // A wave written as a single small wave: { "at": ..., "from": ..., "count": ... }.
                SmallWaveDesc desc;
                desc.from_ = ReadString(entry.Get("from"), "");
                desc.count_ = entry.Get("count").GetInt(desc.count_);
                desc.weapon_ = weaponDefault;
                desc.type_ = typeDefault;
                desc.stagger_ = staggerDefault;
                desc.target_ = targetDefault;
                if (desc.count_ > 0)
                    wave.smallWaves_.push_back(desc);
            }

            if (wave.smallWaves_.empty())
            {
                URHO3D_LOGWARNING("Wave {} has no small waves with enemies; skipped", i);
                continue;
            }
            waves_.waves_.push_back(wave);
        }
    }
    else if (waves.IsObject())
        URHO3D_LOGWARNING("Level '{}' has the old formula 'waves' object; the wave script is a list of waves now "
                          "('waves': [ { at, smallWaves: [ { from, count, ... } ] } ]) and nothing was read from it",
            name_);

    doomWaveDelay_ = root.Get("doomWaveDelay").GetFloat(doomWaveDelay_);

    const auto parseCategory = [](const ea::string& raw) -> RewardCategory
    {
        const ea::string key = LowerAscii(raw);
        if (key == "supportmodule" || key == "support_module" || key == "support")
            return RewardCategory::SupportModule;
        if (key == "weaponsvault" || key == "weapons_vault" || key == "weapons")
            return RewardCategory::WeaponsVault;
        if (key == "suitlab" || key == "suit_lab" || key == "suit")
            return RewardCategory::SuitLab;
        return RewardCategory::TurretBlueprint;
    };

    const JSONValue& outposts = root.Get("outposts");
    if (outposts.IsArray())
    {
        for (unsigned i = 0; i < outposts.Size(); ++i)
        {
            const JSONValue& entry = outposts[i];
            if (!entry.IsObject())
                continue;
            OutpostDesc outpost;
            outpost.name_ = ReadString(entry.Get("name"), Format("Outpost{}", i + 1));
            outpost.tier_ = Clamp(entry.Get("tier").GetInt(1), 1, 3);
            outpost.category_ = parseCategory(ReadString(entry.Get("category"), "TurretBlueprint"));
            outpost.center_ = ReadVector3(entry.Get("center"), Vector3::ZERO);
            outpost.yaw_ = entry.Get("yaw").GetFloat(0.0f);
            outpost.outerPos_ = ReadVector3(entry.Get("outerPos"), outpost.center_);
            outpost.outerHealth_ = entry.Get("outerHealth").GetFloat(outpost.outerHealth_);
            outpost.outerCredits_ = entry.Get("outerCredits").GetInt(outpost.outerCredits_);
            outpost.innerPos_ = ReadVector3(entry.Get("innerPos"), outpost.center_);
            outpost.innerHealth_ = entry.Get("innerHealth").GetFloat(outpost.innerHealth_);
            outpost.innerCredits_ = entry.Get("innerCredits").GetInt(outpost.innerCredits_);
            outpost.defenderCount_ = entry.Get("defenderCount").GetInt(outpost.defenderCount_);
            outpost.turretCount_ = Max(0, entry.Get("turretCount").GetInt(outpost.turretCount_));
            outpost.hasOuter_ = entry.Get("hasOuter").GetBool(outpost.hasOuter_);
            outposts_.push_back(outpost);
        }
    }

    const JSONValue& turretSockets = root.Get("turretSockets");
    if (turretSockets.IsArray())
    {
        for (unsigned i = 0; i < turretSockets.Size(); ++i)
        {
            const JSONValue& entry = turretSockets[i];
            if (!entry.IsObject())
                continue;
            TurretSocketDesc socket;
            socket.name_ = ReadString(entry.Get("name"), Format("TurretSocket{}", i + 1));
            socket.position_ = ReadVector3(entry.Get("position"), Vector3::ZERO);
            socket.yaw_ = entry.Get("yaw").GetFloat(0.0f);
            turretSockets_.push_back(socket);
        }
    }

    const JSONValue& launchPads = root.Get("launchPads");
    if (launchPads.IsArray())
    {
        for (unsigned i = 0; i < launchPads.Size(); ++i)
        {
            const JSONValue& entry = launchPads[i];
            if (!entry.IsObject())
                continue;
            LaunchPadDesc pad;
            pad.name_ = ReadString(entry.Get("name"), Format("LaunchPad{}", i + 1));
            pad.position_ = ReadVector3(entry.Get("position"), Vector3::ZERO);
            pad.direction_ = ReadVector3(entry.Get("direction"), pad.direction_);
            pad.speed_ = entry.Get("speed").GetFloat(pad.speed_);
            pad.tier_ = Clamp(entry.Get("tier").GetInt(pad.tier_), 1, 3);
            pad.radius_ = Max(0.5f, entry.Get("radius").GetFloat(pad.radius_));
            launchPads_.push_back(pad);
        }
    }

    const JSONValue& stronghold = root.Get("stronghold");
    if (stronghold.IsObject())
    {
        stronghold_.name_ = ReadString(stronghold.Get("name"), stronghold_.name_);
        stronghold_.corePosition_ = ReadVector3(stronghold.Get("corePosition"), Vector3::ZERO);
        stronghold_.coreHealth_ = stronghold.Get("coreHealth").GetFloat(stronghold_.coreHealth_);
        stronghold_.bossPosition_ = ReadVector3(stronghold.Get("bossPosition"), stronghold_.corePosition_);
        stronghold_.bossHealth_ = stronghold.Get("bossHealth").GetFloat(stronghold_.bossHealth_);
        stronghold_.garrisonCount_ = stronghold.Get("garrisonCount").GetInt(stronghold_.garrisonCount_);
        hasStronghold_ = true;
    }

    const JSONValue& respawnRoom = root.Get("respawnRoom");
    if (respawnRoom.IsObject())
    {
        respawnRoom_.center_ = ReadVector3(respawnRoom.Get("center"), Vector3::ZERO);
        respawnRoom_.size_ = ReadVector3(respawnRoom.Get("size"), respawnRoom_.size_);
        respawnRoom_.doorWidth_ = respawnRoom.Get("doorWidth").GetFloat(respawnRoom_.doorWidth_);
        hasRespawnRoom_ = true;
    }

    // A level with no ground at all is almost always a format mistake rather than an intention,
    // and the symptom (everything falls forever) is far from the cause. Say so loudly. A heightmap
    // is ground just as much as a profile is, so either one satisfies this.
    if (tracks_.empty() && terrains_.empty())
        URHO3D_LOGERROR("Level '{}' defines no ground — the player will fall forever", name_);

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
    {
        // An invisible bound is not part of the level's shape; its size is deliberately absurd.
        if (!box.visible_)
            continue;
        value = Min(value, box.position_.y_ - box.size_.y_ * 0.5f);
    }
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
    {
        if (!box.visible_)
            continue;
        value = Max(value, box.position_.y_ + box.size_.y_ * 0.5f);
    }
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
    {
        if (!box.visible_)
            continue;
        value = Min(value, box.position_.x_ - box.size_.x_ * 0.5f);
    }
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
    {
        if (!box.visible_)
            continue;
        value = Max(value, box.position_.x_ + box.size_.x_ * 0.5f);
    }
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
    {
        if (!box.visible_)
            continue;
        value = Min(value, box.position_.z_ - box.size_.z_ * 0.5f);
    }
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
    {
        if (!box.visible_)
            continue;
        value = Max(value, box.position_.z_ + box.size_.z_ * 0.5f);
    }
    for (const TargetDesc& target : targets_)
        value = Max(value, target.position_.z_ + target.size_.z_ * 0.5f);
    for (const TerrainDesc& terrain : terrains_)
    {
        const int sizeZ = terrain.sizeZ_ > 0 ? terrain.sizeZ_ : terrain.size_;
        value = Max(value, terrain.position_.z_ + (float)sizeZ * terrain.spacing_);
    }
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
    if (!context->IsReflected<Structure>())
        Structure::RegisterObject(context);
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
        const float spanX = (float)terrain.size_ * terrain.spacing_;
        const float spanZ = (float)(terrain.sizeZ_ > 0 ? terrain.sizeZ_ : terrain.size_) * terrain.spacing_;
        SharedPtr<Material> material =
            materials.CreateTiled(materials.Get(terrain.material_), Vector2(spanX, spanZ));
        BuildTerrain(context, scene, terrain, material);
    }

    if (desc.hasRespawnRoom_)
    {
        const RespawnRoomDesc& room = desc.respawnRoom_;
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
