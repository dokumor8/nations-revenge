//
// Procedural Home Base generator: expands a level JSON "defenseBase" block into courtyard walls,
// corner towers, wall gun emplacements, the central generator hall, roof opening, and canopy.
// Isolated here so base architecture can be redesigned independently of JSON parsing and scene wiring.
//
#pragma once

#include <EASTL/vector.h>

#include "World/LevelDesc.h"

namespace Urho3D
{
class JSONValue;
}

namespace Nr
{

using namespace Urho3D;

void ExpandDefenseBase(const JSONValue& entry, ea::vector<BoxDesc>& boxes,
    ea::vector<CylinderDesc>& cylinders, ea::vector<TurretDesc>& turrets, BaseZoneDesc& zone);

}
