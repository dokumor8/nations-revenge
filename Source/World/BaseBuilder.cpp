#include "World/BaseBuilder.h"

#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Resource/JSONValue.h>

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

ea::string ReadString(const JSONValue& value, const ea::string& fallback)
{
    return value.IsString() ? value.GetString() : fallback;
}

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

void AddGatedWall(ea::vector<BoxDesc>& boxes, const ea::string& material, const Vector3& centre,
    bool alongZ, float length, float gate, float thickness, float height)
{
    const float segment = (length - gate) * 0.5f;
    if (segment <= 0.0f)
        return;

    const float offset = gate * 0.5f + segment * 0.5f;
    const Vector3 along = alongZ ? Vector3(0.0f, 0.0f, offset) : Vector3(offset, 0.0f, 0.0f);
    const Vector3 size = alongZ ? Vector3(thickness, height, segment) : Vector3(segment, height, thickness);

    AddSolidBox(boxes, "BaseWall", material, centre + along, size);
    AddSolidBox(boxes, "BaseWall", material, centre - along, size);
}

} // namespace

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
    zone.centre_ = origin;
    zone.courtyardHalf_ = Vector2(halfX, halfZ);
    const float wallTotal = wallHeight + foundation;
    const float wallY = ground + (wallHeight - foundation) * 0.5f;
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

    /// Gun emplacements on the named walls. ///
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
    const float hallTotal = hallHeight + foundation;
    const float hallY = ground + (hallHeight - foundation) * 0.5f;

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

}
