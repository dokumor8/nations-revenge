#include "World/LevelDesc.h"

#include <Urho3D/Core/StringUtils.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Resource/JSONFile.h>
#include <Urho3D/Resource/ResourceCache.h>

#include "World/BaseBuilder.h"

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

    const JSONValue& labZones = root.Get("labZones");
    if (labZones.IsArray())
    {
        for (unsigned i = 0; i < labZones.Size(); ++i)
        {
            const JSONValue& entry = labZones[i];
            if (!entry.IsObject())
                continue;
            LabZoneDesc zone;
            zone.name_ = ReadString(entry.Get("name"), Format("Zone {}", i + 1));
            zone.description_ = ReadString(entry.Get("description"), "");
            zone.position_ = ReadVector3(entry.Get("position"), Vector3::ZERO);
            zone.yaw_ = entry.Get("yaw").GetFloat(0.0f);
            zone.trialIndex_ = entry.Get("trialIndex").GetInt(-1);
            labZones_.push_back(zone);
        }
    }

    const JSONValue& trials = root.Get("movementTrials");
    if (trials.IsArray())
    {
        for (unsigned i = 0; i < trials.Size(); ++i)
        {
            const JSONValue& entry = trials[i];
            if (!entry.IsObject())
                continue;
            MovementTrialDesc trial;
            trial.name_ = ReadString(entry.Get("name"), Format("Trial {}", i + 1));
            trial.description_ = ReadString(entry.Get("description"), "");
            trial.startPosition_ = ReadVector3(entry.Get("startPosition"), Vector3::ZERO);
            trial.startYaw_ = entry.Get("startYaw").GetFloat(0.0f);
            trial.startRadius_ = Max(1.0f, entry.Get("startRadius").GetFloat(trial.startRadius_));
            const JSONValue& cps = entry.Get("checkpoints");
            if (cps.IsArray())
            {
                for (unsigned c = 0; c < cps.Size(); ++c)
                {
                    const JSONValue& cpEntry = cps[c];
                    if (!cpEntry.IsObject())
                        continue;
                    MovementTrialCheckpointDesc cp;
                    cp.label_ = ReadString(cpEntry.Get("label"), Format("Mark {}", c + 1));
                    cp.position_ = ReadVector3(cpEntry.Get("position"), Vector3::ZERO);
                    cp.radius_ = Max(1.0f, cpEntry.Get("radius").GetFloat(cp.radius_));
                    cp.requireStop_ = cpEntry.Get("requireStop").GetBool(false);
                    cp.maxStopSpeed_ = Max(0.2f, cpEntry.Get("maxStopSpeed").GetFloat(2.5f));
                    trial.checkpoints_.push_back(cp);
                }
            }
            if (!trial.checkpoints_.empty())
                movementTrials_.push_back(trial);
        }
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

}
