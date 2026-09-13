//
// Levels are data. A level file names its ski profile, its props and its spawn, and this class
// turns that into scene nodes. Keeping levels out of C++ is what lets content be authored (and
// diffed, and rewritten by a script) without touching code.
//
#pragma once

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Urho3D/Math/Color.h>
#include <Urho3D/Math/Vector2.h>
#include <Urho3D/Math/Vector3.h>

namespace Urho3D
{
class Context;
class Scene;
}

namespace Nr
{

using namespace Urho3D;

class MaterialLibrary;

/// A box prop: a wall, a crate, a launch lip, a height marker.
struct BoxDesc
{
    ea::string name_;
    ea::string material_;
    Vector3 position_;
    Vector3 size_;
    /// Euler angles in degrees, applied as (pitch, yaw, roll).
    Vector3 rotation_;
    /// False for decoration: drawn, but with no collision. A painted line on the ground should not
    /// be a wall.
    bool solid_{true};
};

/// A vertical cylinder: a pillar, a tower, a pole.
struct CylinderDesc
{
    ea::string name_;
    ea::string material_;
    Vector3 position_;
    float radius_{};
    float height_{};
};

/// The ski terrain, as a polyline of (z, y) points extruded across x.
///
/// A profile rather than a heightmap or a pile of hand-placed boxes, because the thing this game
/// is about is the *shape of the ground*: a profile is a handful of numbers that can be tuned in
/// one line, it cannot develop gaps between segments, and slopes and bowls are obvious in the file.
struct TrackDesc
{
    float width_{};
    /// How thick the generated ground slabs are, in metres. Only affects looks and how deep a
    /// cliff edge reads.
    float thickness_{};
    /// (z, y) pairs, ordered by z, forming the surface the player skis on.
    ea::vector<Vector2> profile_;
};

/// One level.
struct LevelDesc
{
    ea::string name_;
    ea::string description_;

    Vector3 spawnPosition_;
    float spawnYaw_{};

    Vector3 sunDirection_{0.35f, -0.85f, 0.4f};
    float sunBrightness_{1.15f};
    bool sunShadows_{true};
    Color ambientColor_{0.30f, 0.32f, 0.38f};
    Color fogColor_{0.42f, 0.48f, 0.58f};
    float fogStart_{120.0f};
    float fogEnd_{600.0f};

    TrackDesc track_;
    ea::vector<BoxDesc> boxes_;
    ea::vector<CylinderDesc> cylinders_;

    /// Load a level from a JSON file in the resource cache (for example
    /// "Levels/_dev_sandbox.json"). Logs what went wrong and returns false on failure.
    bool Load(Context* context, const ea::string& resourcePath);

    /// The lowest point of the ski profile, used to place the sun and the fog.
    float GetProfileMinHeight() const;
    float GetProfileMaxHeight() const;
    float GetProfileMinZ() const;
    float GetProfileMaxZ() const;
};

/// Build the level into a scene: environment, track, props. The caller owns the player.
void BuildLevel(Context* context, Scene* scene, const LevelDesc& desc, MaterialLibrary& materials);

}
