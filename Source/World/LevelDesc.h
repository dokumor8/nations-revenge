//
// Levels are data. A level file names its terrain profiles, its props and its spawn, and this class
// turns that into scene nodes. Keeping levels out of C++ is what lets content be authored (and
// diffed, and rewritten by a script) without touching code.
//
#pragma once

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Urho3D/Math/Color.h>
#include <Urho3D/Math/Vector2.h>
#include <Urho3D/Math/Vector3.h>

#include "Core/Tuning.h"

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
    /// False for collision without a visual: an invisible barrier, which is how a map's edge is
    /// bounded. The opposite of a decoration, and the reason the two flags are separate.
    bool visible_{true};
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

/// A shootable target: hit points on a box assembly. Data only, because a range is a layout and a
/// layout belongs in the level file.
struct TargetDesc
{
    ea::string name_;
    ea::string material_{"goal"};
    /// Centre of the target, as with a box.
    Vector3 position_;
    Vector3 size_{2.0f, 2.0f, 2.0f};
    float health_{100.0f};
    /// Facing in degrees. A range can be arranged to look at the shooter without moving anything.
    float yaw_{};
};

/// A place to change loadout, standing on the ground.
struct StationDesc
{
    ea::string name_;
    /// The preset name (see Loadout::FromPreset).
    ea::string preset_;
    Vector3 position_;
    /// How close the player has to stand, in metres.
    float radius_{3.5f};
    bool locked_{};
};

/// The mission's critical structure: destroy it and the level is lost. Position is the centre, as a
/// box's is, because the generator is a box.
struct GeneratorDesc
{
    ea::string name_{"Generator"};
    Vector3 position_;
    Vector3 size_{5.0f, 5.0f, 5.0f};
    float health_{400.0f};
};

/// An outer Transmission Station forming a base defense triangle with the central Generator.
struct TransmissionStationDesc
{
    ea::string name_;
    Vector3 position_;
    float health_{6000.0f};
    Vector3 size_{8.0f, 16.0f, 8.0f};
};

/// One small wave: a group of enemies that comes in from one approach together. A wave is made of
/// several small waves arriving at once, from one road each.
struct SmallWaveDesc
{
    /// Which approach: "east", "west", "north" or "south". Empty means the next road in order.
    ea::string from_;
    int count_{1};
    /// "mixed" (every third enemy carries the grenade launcher), "chaingun" or "grenade". Ignored by
    /// elites (spinfusor) and heavies (heavy cannon).
    ea::string weapon_{"mixed"};
    /// Which enemy: "" or "rookie" (default), "elite", or "heavy".
    ea::string type_;
    /// Seconds between two enemies of this group. Negative means the schedule's default.
    float stagger_{-1.0f};
    /// Seconds after the start of the wave before this group's first enemy appears.
    float delay_{};
    /// Optional objective target: ""/"generator" (default), "tx_sw", or "tx_se".
    ea::string target_;
};

/// One wave — a big wave: everything that arrives together. The breather is the gap to the next
/// wave; its small waves can come from different directions at the same time.
struct WaveDesc
{
    /// Seconds from the start of the mission to this wave's first small wave.
    float at_{};
    /// Whether this wave gets an alert line. A wave can stay quiet.
    bool announce_{true};
    ea::vector<SmallWaveDesc> smallWaves_;
};

/// The wave schedule. Level data, because "how the enemies come" is the level's shape as much as its
/// terrain is, and a defense mission is designed by placing these beats.
struct WaveSchedule
{
    ea::vector<WaveDesc> waves_;
    /// Seconds between two enemies of the same wave unless the wave says otherwise.
    float defaultStagger_{0.8f};
    /// How far from the base a wave appears along its road, in metres.
    float spawnDistance_{260.0f};
    /// Radius of the disc around that road point in which enemies of a wave are spawned, in metres.
    /// Zero spawns them all on the road point itself.
    float spawnSpread_{30.0f};
};

/// A gun emplacement the player can man. Position is the eye the player looks through while mounted.
struct TurretDesc
{
    Vector3 position_;
    /// Facing at rest, in degrees.
    float yaw_{};
};

/// The two rings around a base that the alerts care about: the courtyard and the building. Filled in
/// by the base generator, which is the only thing that knows the numbers it was asked for.
struct BaseZoneDesc
{
    Vector3 centre_;
    /// Half-extents of the courtyard's interior.
    Vector2 courtyardHalf_;
    /// Half-extents of the building's interior.
    Vector2 buildingHalf_;
};

/// One carved road: a valley the enemy can march along, given as a polyline so it can bend around
/// the map's high ground rather than running straight to the base.
struct RoadDesc
{
    /// Points in world x and z. Straight segments between them; at least two are needed. Ordered
    /// inner (gate) end first, out to the map edge; WaveDirector walks them in reverse.
    ea::vector<Vector2> points_;
    /// Waypoints after the gate: the route from the road's inner end to the generator. Authored in
    /// the level because it is routing through the base's doors, not something to guess at.
    ea::vector<Vector2> approach_;
    /// Outer half-width of the valley in metres (where the valley walls finish blending into hills).
    float width_{60.0f};
    /// Additive carve mode: how far the valley floor is cut below the noise at its centre, in metres.
    float depth_{40.0f};
    /// Valley-floor mode: when true, blends terrain down to a smooth valley floor [floorStart_..floorEnd_]
    /// instead of subtracting depth_ from random hills, keeping roads cleanly below surrounding hills.
    bool hasFloor_{};
    /// Elevation of the valley floor at points_.front() (base gate), in world metres.
    float floorStart_{1.0f};
    /// Elevation of the valley floor at points_.back() (map edge), in world metres.
    float floorEnd_{1.0f};
    /// Flat roadbed half-width at the bottom of the valley, in metres.
    float flatWidth_{0.0f};
    /// Optional explicit cardinal direction override ("north", "south", "east", "west").
    ea::string direction_;
};

/// A rectangular flat pad levelled to a fixed world height, with a smooth cosine skirt back into
/// the surrounding terrain.
struct TerrainPadDesc
{
    Vector2 centre_;
    Vector2 size_;
    float height_{};
    float blend_{24.0f};
};

/// A heightmap terrain: real ground with hills to fly over, land on and get launched by.
///
/// The profiles above are extruded cross-sections and can only ever vary along one axis, which is why
/// they are all gentle and uniform. A heightmap varies in both directions, so a single block can hold
/// a whole field of hills.
struct TerrainDesc
{
    ea::string name_{"Terrain"};
    /// World position of the terrain's minimum corner: min x and min z are the corner, and y is the
    /// base the heightmap rises from. The tallest sample lands at y + amplitude.
    Vector3 position_;
    /// Quads per side along X. The heightmap gets size+1 samples so the far edge lands exactly size*spacing
    /// from the corner, matching the arithmetic a level author writes down.
    int size_{256};
    /// Quads along Z. 0 means square (use size_). Both size_ and sizeZ_ must be multiples of 32.
    int sizeZ_{0};
    /// Metres between neighbouring vertices.
    float spacing_{4.0f};
    /// Optional carve: lower the terrain along a straight line so that a plateau has a smooth valley
    /// cut through it. This is how a half-pipe is made out of terrain rather than out of slabs, which
    /// matters because terrain is one continuous surface with no hidden boxes underneath it.
    bool carve_{};
    /// The line the carve runs along, in world x and z.
    Vector2 carveFrom_;
    Vector2 carveTo_;
    /// Half-width in metres. The falloff is a cosine, so the walls are a smooth curve with no crease.
    float carveWidth_{40.0f};
    /// Depth in metres. The valley floor bottoms out at the terrain's base.
    float carveDepth_{};

    /// Optional site: keep the terrain's relief gentle around a built base while the rest of the map
    /// is dramatic. The relief is *scaled* towards the middle height rather than flattened, so a
    /// courtyard stays uneven - which is what a base wants underfoot - instead of becoming a table.
    bool site_{};
    /// Centre of the site in world x and z.
    Vector2 siteCentre_;
    /// Inside this radius the relief is scaled by siteScale_.
    float siteInnerRadius_{150.0f};
    /// Outside this radius the full relief is back.
    float siteOuterRadius_{320.0f};
    /// Fraction of the full relief kept inside the site. 1 is no damping, 0 is flat.
    float siteScale_{0.15f};

    /// Valleys cut across the map for the enemy to march along, and for the player to read the map
    /// by. Roads are carved less inside the site, so they do not dig a pit in the courtyard.
    ea::vector<RoadDesc> roads_;

    /// Optional flat pad: a rectangular area levelled to a fixed world height, with a smooth skirt
    /// back into the noise. This is how a hand-built base sits on hilly ground without floating or
    /// being buried: the pad is the site, and the skirt keeps the join walkable rather than a cliff.
    bool pad_{};
    /// Centre of the pad in world x and z.
    Vector2 padCentre_;
    /// Full extents of the flat area in x and z.
    Vector2 padSize_;
    /// World y the pad is levelled to.
    float padHeight_{};
    /// Metres of blend around the pad where it returns to the noise height.
    float padBlend_{24.0f};
    /// Multi-pad list; singular JSON "pad" is also appended here on load.
    ea::vector<TerrainPadDesc> pads_;

    /// Optional PNG resource path (8-bit grayscale/RGBA, 16-bit grayscale PNG, or R+G 16-bit PNG).
    ea::string heightmap_;
    /// Optional output PNG path (relative to NR_PROJECT_ROOT or absolute) to dump final 16-bit heightmap.
    ea::string exportHeightmap_;
    /// Apply pad/roads/site/carve modifiers on top of a loaded heightmap.
    bool applyModifiersToHeightmap_{true};

    /// Higher-frequency hill detail (added on top of macro FBM noise while keeping slopes skiable).
    float detailAmplitude_{0.0f};
    int detailOctaves_{3};
    float detailFrequency_{14.0f};

    /// Smooth ocean-wave micro-undulation outside flat pads and roadbeds (0 disables).
    float waveAmplitude_{0.0f};
    float waveWavelength_{46.0f};

    /// Peak-to-trough height in metres: the lowest sample sits at position_.y_ and the highest
    /// amplitude above it. The generated field is rescaled to use the whole range.
    float amplitude_{70.0f};
    /// Optional minimum elevation for raw hill noise, in world metres. Keeps hill quadrants clearly
    /// above floor-levelled road valleys while preserving rolling bowls and saddles between peaks.
    bool hasHillFloor_{};
    float hillFloor_{0.0f};
    int octaves_{4};
    unsigned seed_{1};
    /// Noise cycles across the whole terrain.
    float frequency_{1.5f};
    ea::string material_{"terrain"};
};

/// A piece of skiable ground, as a polyline extruded across the other horizontal axis.
///
/// A profile rather than a heightmap or a pile of hand-placed boxes, because the thing this game is
/// about is the *shape of the ground*: a profile is a handful of numbers that can be tuned in one
/// line, it cannot develop gaps between segments, and slopes, ramps and bowls are obvious in the
/// file. Running profiles along x as well as z is what makes a basin expressible at all.
struct TrackDesc
{
    enum class Axis
    {
        /// Profile points are (z, y); the slab is extruded across x.
        AlongZ,
        /// Profile points are (x, y); the slab is extruded across z.
        AlongX,
    };

    Axis axis_{Axis::AlongZ};
    /// Centre of the extrusion on the cross axis (x for AlongZ, z for AlongX).
    Vector3 offset_;
    /// Width across the cross axis.
    float width_{};
    /// How thick the generated slabs are, in metres. Only affects looks and how deep a cliff reads.
    float thickness_{};
    /// (axis, y) pairs in absolute world coordinates, ordered along the axis.
    ea::vector<Vector2> profile_;
};

/// Reward category advertised upfront by an Enemy Outpost's sky beacon & minimap marker.
enum class RewardCategory
{
    TurretBlueprint,
    SupportModule,
    WeaponsVault,
    SuitLab
};

/// A tiered two-layer Enemy Outpost: exposed "Skim & Zoom" outer relay plus enclosed
/// "Breach & Brawl" inner vault core.
struct OutpostDesc
{
    ea::string name_;
    int tier_{1};
    RewardCategory category_{RewardCategory::TurretBlueprint};
    Vector3 center_;
    float yaw_{0.0f};
    Vector3 outerPos_;
    float outerHealth_{200.0f};
    int outerCredits_{150};
    Vector3 innerPos_;
    float innerHealth_{600.0f};
    int innerCredits_{350};
    int defenderCount_{3};
    int turretCount_{0};
    bool hasOuter_{true};
};

/// A physical Home Base perimeter socket where the player can build/upgrade an auto-turret.
struct TurretSocketDesc
{
    ea::string name_;
    Vector3 position_;
    float yaw_{0.0f};
};

/// A Tribes-style upgradeable launcher pad that adds a fixed momentum impulse along direction_.
struct LaunchPadDesc
{
    ea::string name_{"LaunchPad"};
    Vector3 position_{Vector3::ZERO};
    Vector3 direction_{0.0f, 0.45f, 0.89f};
    float speed_{34.0f};
    int tier_{1};
    float radius_{2.6f};
};

/// The Enemy Main Stronghold + Boss guarding the North end of the 1x2 map.
struct StrongholdDesc
{
    ea::string name_{"EnemyStronghold"};
    Vector3 corePosition_;
    float coreHealth_{3500.0f};
    Vector3 bossPosition_;
    float bossHealth_{2600.0f};
    int garrisonCount_{5};
};

/// Safe enclosed Respawn Room attached to the Home Base hall.
struct RespawnRoomDesc
{
    Vector3 center_;
    Vector3 size_{18.0f, 7.0f, 14.0f};
    float doorWidth_{8.0f};
};

/// A named teleport zone inside a Movement Lab level (bound to keys 1..5 and F6).
struct LabZoneDesc
{
    ea::string name_;
    ea::string description_;
    Vector3 position_;
    float yaw_{0.0f};
    int trialIndex_{-1};
};

/// One ordered checkpoint or final target mark inside a MovementTrialDesc.
struct MovementTrialCheckpointDesc
{
    ea::string label_;
    Vector3 position_;
    float radius_{6.0f};
    bool requireStop_{false};
    float maxStopSpeed_{2.5f};
};

/// An interactive timed movement trial (A->B precision drop, C<->D shuttle, ridge climb, breach).
struct MovementTrialDesc
{
    ea::string name_;
    ea::string description_;
    Vector3 startPosition_;
    float startYaw_{0.0f};
    float startRadius_{4.5f};
    ea::vector<MovementTrialCheckpointDesc> checkpoints_;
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
    float fogStart_{Tuning::FogStart};
    float fogEnd_{Tuning::FogEnd};
    bool useHeightFog_{Tuning::UseHeightFog};
    float fogHeight_{Tuning::FogHeight};
    float fogHeightScale_{Tuning::FogHeightScale};

    ea::vector<TrackDesc> tracks_;
    ea::vector<TerrainDesc> terrains_;
    ea::vector<BoxDesc> boxes_;
    ea::vector<CylinderDesc> cylinders_;
    ea::vector<TargetDesc> targets_;
    ea::vector<StationDesc> stations_;
    /// The critical structure. One per level is enough for now.
    GeneratorDesc generator_;
    bool hasGenerator_{};
    /// Outer Transmission Stations forming a base defense triangle with the central Generator.
    ea::vector<TransmissionStationDesc> transmissionStations_;
    /// The wave schedule.
    WaveSchedule waves_;
    /// Gun emplacements: where they are, and which way they face before anyone climbs in.
    ea::vector<TurretDesc> turrets_;
    /// The alert rings around the base, when the level builds one.
    BaseZoneDesc baseZone_;
    bool hasBaseZone_{};
    /// Tiered two-layer enemy outposts.
    ea::vector<OutpostDesc> outposts_;
    /// Physical Home Base auto-turret sockets.
    ea::vector<TurretSocketDesc> turretSockets_;
    /// Tribes-style upgradeable launcher pads.
    ea::vector<LaunchPadDesc> launchPads_;
    /// Enemy Main Stronghold + Boss.
    StrongholdDesc stronghold_;
    bool hasStronghold_{};
    /// Safe enclosed respawn alcove.
    RespawnRoomDesc respawnRoom_;
    bool hasRespawnRoom_{};
    /// Movement Perfection Lab zones & timed interactive trials (optional).
    ea::vector<LabZoneDesc> labZones_;
    ea::vector<MovementTrialDesc> movementTrials_;
    /// Seconds after the last scheduled wave before the anti-stall Boss Doom Wave launches.
    float doomWaveDelay_{150.0f};

    /// Load a level from a JSON file in the resource cache (for example
    /// "Levels/_dev_sandbox.json"). Logs what went wrong and returns false on failure.
    bool Load(Context* context, const ea::string& resourcePath);

    /// Extents of the level, used to size the lighting zone. Measured from every profile and prop.
    float GetMinHeight() const;
    float GetMaxHeight() const;
    float GetMinX() const;
    float GetMaxX() const;
    float GetMinZ() const;
    float GetMaxZ() const;
};

/// Build the level into a scene: environment, terrain profiles, props. The caller owns the player.
void BuildLevel(Context* context, Scene* scene, const LevelDesc& desc, MaterialLibrary& materials);

}
