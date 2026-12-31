#include "World/WaveDirector.h"

#include <EASTL/algorithm.h>

#include <Urho3D/Graphics/Material.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

#include "Audio/SoundManager.h"
#include "Combat/Health.h"
#include "Core/MaterialLibrary.h"
#include "World/Enemy.h"
#include "World/LevelDesc.h"
#include "World/Structure.h"
#include "World/WorldRegistry.h"

namespace Nr
{

namespace
{

/// Elite & Heavy stats: bumped to balance upgraded player Spinfusor/Laser/Grenade output.
constexpr float EliteHealth = 100.0f;
constexpr float HeavyHealth = 360.0f;
constexpr float HeavySpeed = 2.6f;
constexpr float HeavySightRange = 70.0f;
/// How far an elite looks. A rookie notices the player at the default 70 m; an elite covers the
/// empty middle of the bowl, which is where a spinfusor is worth carrying.
constexpr float EliteSightRange = 150.0f;
/// Swarmer stats: fast, fragile close-range shotgun swarm unit.
constexpr float SwarmerHealth = 20.0f;
constexpr float SwarmerSpeed = 8.0f;
constexpr float SwarmerSightRange = 60.0f;
constexpr float SwarmerGuardRange = 16.0f;

ea::string NormalizeTargetKey(const ea::string& raw)
{
    ea::string out = raw;
    for (char& c : out)
    {
        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
        else if (c == '-')
            c = '_';
    }
    return out;
}

}

WaveDirector::WaveDirector(Context* context)
    : Object(context)
{
}

void WaveDirector::Setup(Scene* scene, Node* generator, const ea::vector<EnemyPath>& paths,
    const WaveSchedule& schedule)
{
    scene_ = scene;
    generator_ = generator;
    paths_ = paths;
    schedule_ = schedule;

    complete_ = false;
    allSpawned_ = false;
    wavesStarted_ = 0;
    elapsed_ = 0.0f;
    liveEnemies_ = 0;
    liveCountTimer_ = 0.0f;
    diagnosticTimer_ = 5.0f;
    doomCountdown_ = doomDelayAfterLast_;
    doomWaveTriggered_ = false;
    doomWaveActive_ = false;

    states_.clear();
    unsigned ordinal = 0;
    for (const WaveDesc& wave : schedule_.waves_)
    {
        WaveState state;
        for (const SmallWaveDesc& small : wave.smallWaves_)
        {
            SmallWaveState gs;
            gs.pathIndex_ = ResolvePath(ordinal++, small.from_);
            gs.count_ = small.count_;
            gs.stagger_ = small.stagger_ >= 0.0f ? small.stagger_ : schedule_.defaultStagger_;
            gs.nextSpawnAt_ = wave.at_ + small.delay_;
            gs.target_ = NormalizeTargetKey(small.target_);
            state.smallWaves_.push_back(gs);
        }
        states_.push_back(state);
    }
}

void WaveDirector::SetDoomWaveEnabled(bool enabled, float delayAfterLastWave)
{
    doomEnabled_ = enabled;
    doomDelayAfterLast_ = Max(0.0f, delayAfterLastWave);
    doomCountdown_ = doomDelayAfterLast_;
}

void WaveDirector::SkipToNextWave()
{
    if (complete_)
        return;

    float earliest = M_LARGE_VALUE;
    for (unsigned i = 0; i < states_.size(); ++i)
    {
        if (!states_[i].started_ && schedule_.waves_[i].at_ < earliest)
            earliest = schedule_.waves_[i].at_;
    }

    if (earliest < M_LARGE_VALUE)
    {
        elapsed_ = Max(elapsed_, earliest);
        URHO3D_LOGINFO("WaveDirector: skipped clock to {:.1f}s", elapsed_);
        return;
    }

    if (doomEnabled_ && !doomWaveTriggered_)
        TriggerDoomWave();
}

void WaveDirector::TriggerDoomWave()
{
    if (doomWaveTriggered_ || !scene_)
        return;

    doomWaveTriggered_ = true;
    doomWaveActive_ = true;

    URHO3D_LOGINFO("DOOM WAVE — THE BOSS MARCHES ON YOUR BASE!");
    if (auto* sounds = GetSubsystem<SoundManager>())
        sounds->Play2D("wave_horn", 0.90f, 0.82f);

    // Choose the central ("north") full valley route for the Boss Doom March.
    ea::vector<Vector3> bossRoute;
    if (!paths_.empty())
    {
        unsigned bestPath = 0;
        for (unsigned i = 0; i < paths_.size(); ++i)
        {
            if (paths_[i].direction_ == "north")
            {
                bestPath = i;
                break;
            }
        }
        bossRoute = !paths_[bestPath].fullRoute_.empty() ? paths_[bestPath].fullRoute_ : paths_[bestPath].route_;
    }

    // Switch any live Boss in the scene to march straight down the central valley to Home Base A.
    if (auto* registry = WorldRegistry::Get(scene_))
    {
        for (Enemy* enemy : registry->GetEnemies())
        {
            if (enemy && enemy->IsAlive() && enemy->GetKind() == EnemyKind::Boss)
            {
                enemy->SwitchToDoomMarch(bossRoute, generator_);
                URHO3D_LOGINFO("Boss switched to Doom March ({} waypoints)", bossRoute.size());
            }
        }
    }

    // Spawn the massive final siege escort (8 Rookies, 4 Elites, 3 Heavies) across approaches.
    if (!paths_.empty())
    {
        for (int i = 0; i < 8; ++i)
            SpawnOne(static_cast<unsigned>(i) % paths_.size(), "mixed", "", ea::string(), i);
        for (int i = 0; i < 4; ++i)
            SpawnOne(static_cast<unsigned>(i) % paths_.size(), "spinfusor", "elite", ea::string(), i);
        for (int i = 0; i < 3; ++i)
            SpawnOne(static_cast<unsigned>(i) % paths_.size(), "heavy", "heavy", ea::string(), i);
    }

    if (onDoomWave)
        onDoomWave();
}

float WaveDirector::GetNextWaveCountdown() const
{
    if (complete_)
        return -1.0f;

    const float next = GetTimeToNextWave();
    if (next >= 0.0f)
        return next;

    if (doomEnabled_ && !doomWaveTriggered_)
        return allSpawned_ ? Max(0.0f, doomCountdown_) : doomDelayAfterLast_;

    return -1.0f;
}

unsigned WaveDirector::ResolvePath(unsigned ordinal, const ea::string& from) const
{
    if (paths_.empty())
        return 0;

    if (!from.empty())
    {
        ea::string wanted = from;
        for (char& c : wanted)
        {
            if (c >= 'A' && c <= 'Z')
                c = (char)(c - 'A' + 'a');
        }

        ea::vector<unsigned> matches;
        for (unsigned p = 0; p < paths_.size(); ++p)
        {
            if (paths_[p].direction_ == wanted)
                matches.push_back(p);
        }
        if (!matches.empty())
            return matches[ordinal % matches.size()];

        URHO3D_LOGWARNING("A wave wants to come from '{}' but the level has no such road; using the next road in order",
            from.c_str());
    }

    return ordinal % paths_.size();
}

Node* WaveDirector::FindTransmissionStation(const ea::string& target) const
{
    auto* registry = WorldRegistry::Get(scene_);
    if (!registry || target.empty())
        return nullptr;

    const ea::string key = NormalizeTargetKey(target);
    Node* sideFallback = nullptr;
    const float genX = generator_ ? generator_->GetWorldPosition().x_ : 0.0f;

    for (Structure* structure : registry->GetStructures())
    {
        Node* sNode = structure ? structure->GetNode() : nullptr;
        if (!sNode || structure->GetRole() != StructureRole::TransmissionStation)
            continue;

        if (NormalizeTargetKey(sNode->GetName()) == key)
            return sNode;

        const float sx = sNode->GetWorldPosition().x_;
        if ((key == "tx_sw" && sx < genX) || (key == "tx_se" && sx >= genX))
            sideFallback = sNode;
    }

    return sideFallback;
}

float WaveDirector::GetTimeToNextWave() const
{
    if (complete_)
        return -1.0f;

    float best = -1.0f;
    for (unsigned i = 0; i < states_.size(); ++i)
    {
        if (states_[i].started_)
            continue;

        const float remaining = schedule_.waves_[i].at_ - elapsed_;
        if (best < 0.0f || remaining < best)
            best = remaining;
    }
    return best;
}

void WaveDirector::Update(float timeStep)
{
    if (!scene_ || complete_)
        return;

    elapsed_ += timeStep;

    if (paths_.empty() && !schedule_.waves_.empty())
    {
        URHO3D_LOGWARNING("Wave director has no enemy paths: waves have nowhere to come from");
        complete_ = true;
        if (onCompleted)
            onCompleted();
        return;
    }

    const int total = (int)schedule_.waves_.size();
    bool allDone = true;

    // Every small wave runs its own timeline against the mission clock, so the small waves of one
    // wave arrive together from several directions, and two waves can be on the field at once.
    for (unsigned i = 0; i < states_.size(); ++i)
    {
        const WaveDesc& wave = schedule_.waves_[i];
        WaveState& state = states_[i];

        if (!state.started_)
        {
            if (elapsed_ < wave.at_)
            {
                allDone = false;
                continue;
            }

            state.started_ = true;
            ++wavesStarted_;

            ea::string directions;
            int enemyCount = 0;
            for (const SmallWaveState& group : state.smallWaves_)
            {
                const ea::string& direction = paths_[group.pathIndex_].direction_;
                if (directions.find(direction) == ea::string::npos)
                {
                    if (!directions.empty())
                        directions += ", ";
                    directions += direction;
                }
                enemyCount += group.count_;
            }

            URHO3D_LOGINFO("Assault drop-squads {}/{} — {} ({} enemies)", i + 1, total, directions.c_str(),
                enemyCount);
            if (wave.announce_)
            {
                if (auto* sounds = GetSubsystem<SoundManager>())
                    sounds->Play2D("wave_horn", 0.85f);
                if (onWaveStarted)
                    onWaveStarted(directions, i + 1, total);
            }
        }

        for (unsigned g = 0; g < state.smallWaves_.size(); ++g)
        {
            SmallWaveState& group = state.smallWaves_[g];
            const SmallWaveDesc& desc = wave.smallWaves_[g];
            while (group.spawned_ < group.count_ && elapsed_ >= group.nextSpawnAt_)
            {
                SpawnOne(group.pathIndex_, desc.weapon_, desc.type_, group.target_, group.spawned_);
                ++group.spawned_;
                group.nextSpawnAt_ += group.stagger_;
            }
            if (group.spawned_ < group.count_)
                allDone = false;
        }
    }

    allSpawned_ = allDone;

    liveCountTimer_ -= timeStep;
    if (liveCountTimer_ <= 0.0f || (allSpawned_ && liveEnemies_ <= 8))
    {
        liveEnemies_ = CountLiveEnemies();
        liveCountTimer_ = 0.10f;
    }
    if (allSpawned_ && doomEnabled_ && !doomWaveTriggered_)
    {
        doomCountdown_ -= timeStep;
        if (doomCountdown_ <= 0.0f)
            TriggerDoomWave();
    }

    if (allSpawned_ && liveEnemies_ == 0 && !doomEnabled_)
    {
        complete_ = true;
        URHO3D_LOGINFO("All {} waves cleared", total);
        if (onCompleted)
            onCompleted();
        return;
    }

    diagnosticTimer_ -= timeStep;
    if (diagnosticTimer_ <= 0.0f)
    {
        diagnosticTimer_ = 5.0f;
        ReportProgress();
    }
}

void WaveDirector::SpawnOne(unsigned pathIndex, const ea::string& weapon, const ea::string& type,
    const ea::string& target, int ordinal)
{
    if (pathIndex >= paths_.size() || paths_[pathIndex].route_.empty())
        return;

    const EnemyPath& path = paths_[pathIndex];

    EnemyDesc desc;
    if (type == "elite")
    {
        desc.kind_ = EnemyKind::Elite;
        desc.weapon_ = EnemyWeapon::Spinfusor;
        desc.health_ = EliteHealth;
        // Elites see further than a rookie: they are the ones who pick a player off a wall or out of
        // the air from across the bowl, and their spinfusor has the reach for it.
        desc.sightRange_ = EliteSightRange;
    }
    else if (type == "heavy")
    {
        desc.kind_ = EnemyKind::Heavy;
        desc.weapon_ = EnemyWeapon::HeavyCannon;
        desc.health_ = HeavyHealth;
        desc.speed_ = HeavySpeed;
        desc.sightRange_ = HeavySightRange;
    }
    else if (type == "swarmer")
    {
        desc.kind_ = EnemyKind::Swarmer;
        desc.weapon_ = EnemyWeapon::Shotgun;
        desc.health_ = SwarmerHealth;
        desc.speed_ = SwarmerSpeed;
        desc.sightRange_ = SwarmerSightRange;
        desc.guardRange_ = SwarmerGuardRange;
        desc.strafeSpeed_ = 0.0f;
    }
    else if (weapon == "chaingun")
        desc.weapon_ = EnemyWeapon::Chaingun;
    else if (weapon == "grenade")
        desc.weapon_ = EnemyWeapon::GrenadeLauncher;
    else
        // Mixed: every third enemy carries the grenade launcher, so a group has something to lob
        // with but is still mostly small arms.
        desc.weapon_ = (ordinal % 3 == 2) ? EnemyWeapon::GrenadeLauncher : EnemyWeapon::Chaingun;

    // A random point in the spawn area: a disc around the road's spawn centre, so a group comes out
    // of a patch of ground instead of off a single point in single file.
    Vector3 spawn = path.spawnCentre_;
    const float spread = schedule_.spawnSpread_;
    if (spread > 0.0f)
    {
        const float angle = Random() * 2.0f * M_PI;
        const float radius = sqrtf(Random()) * spread;
        const Vector3 right = path.spawnForward_.CrossProduct(Vector3::UP).Normalized();
        spawn += path.spawnForward_ * (sinf(angle) * radius) + right * (cosf(angle) * radius);
    }

    Node* objectiveNode = generator_.Get();
    Node* fallbackNode = nullptr;
    ea::vector<Vector3> fallbackRoute;

    ea::vector<Vector3> route;
    if (target == "tx_sw" || target == "tx_se")
    {
        if (Node* txNode = FindTransmissionStation(target))
        {
            auto* txHealth = txNode->GetComponent<Health>();
            if (!txHealth || txHealth->IsAlive())
            {
                objectiveNode = txNode;
                fallbackNode = generator_.Get();
                fallbackRoute = path.approachRoute_;
                if (fallbackRoute.empty() && fallbackNode)
                    fallbackRoute.push_back(fallbackNode->GetWorldPosition());

                const ea::vector<Vector3>& outer = !path.outerRoute_.empty() ? path.outerRoute_ : path.route_;
                route.reserve(outer.size() + 3);
                route.push_back(spawn);
                for (const Vector3& point : outer)
                    route.push_back(point);

                // Branch from outer gate road directly to the Transmission Station's perimeter,
                // bypassing road.approach_ so attackers never enter the courtyard/Generator hall.
                const Vector3 txPos = txNode->GetWorldPosition();
                route.push_back(Vector3(txPos.x_, txPos.y_, txPos.z_ + 40.0f));
                route.push_back(Vector3(txPos.x_, txPos.y_, txPos.z_ + 14.0f));
            }
        }
    }

    if (route.empty())
    {
        route.reserve(path.route_.size() + 1);
        route.push_back(spawn);
        for (const Vector3& point : path.route_)
            route.push_back(point);
    }

    // Rookies and swarmers are pale orange, elites and heavies darker.
    Material* body = nullptr;
    if (auto* materials = GetSubsystem<MaterialLibrary>())
        body = materials->Get(
            (desc.kind_ == EnemyKind::Rookie || desc.kind_ == EnemyKind::Swarmer) ? "enemyRookie" : "enemyElite");

    if (Node* enemyNode = CreateEnemy(scene_, desc, route, objectiveNode, body))
    {
        if (fallbackNode)
        {
            if (auto* enemy = enemyNode->GetComponent<Enemy>())
                enemy->SetFallbackGenerator(fallbackNode, fallbackRoute);
        }
    }
}

int WaveDirector::CountLiveEnemies() const
{
    auto* registry = WorldRegistry::Get(scene_);
    if (!registry)
        return 0;

    int count = 0;
    for (Enemy* enemy : registry->GetEnemies())
    {
        if (enemy && enemy->IsAlive() && !enemy->IsGuardOnly())
            ++count;
    }
    return count;
}

void WaveDirector::ReportProgress() const
{
    auto* registry = WorldRegistry::Get(scene_);
    if (!registry)
        return;

    int alive = 0;
    int arrived = 0;
    float nearest = M_LARGE_VALUE;
    const Vector3 centre = generator_ ? generator_->GetWorldPosition() : Vector3::ZERO;

    for (Enemy* enemy : registry->GetEnemies())
    {
        if (!enemy || !enemy->IsAlive() || enemy->IsGuardOnly() || !enemy->GetNode())
            continue;

        ++alive;
        if (enemy->HasArrived())
            ++arrived;
        nearest = Min(nearest, (enemy->GetNode()->GetWorldPosition() - centre).Length());
    }

    URHO3D_LOGINFO("[waves] live {} arrived {} nearest {:.0f} m from the generator", alive, arrived,
        nearest < M_LARGE_VALUE ? nearest : -1.0f);
}

ea::vector<EnemyPath> BuildEnemyPaths(const LevelDesc& level, float spawnDistance)
{
    ea::vector<EnemyPath> paths;
    const Vector2 baseAnchor = level.hasBaseZone_
        ? Vector2(level.baseZone_.centre_.x_, level.baseZone_.centre_.z_)
        : Vector2::ZERO;

    for (const TerrainDesc& terrain : level.terrains_)
    {
        for (const RoadDesc& road : terrain.roads_)
        {
            if (road.points_.size() < 2)
                continue;

            // The authored road runs gate-first: points_.front() is just outside the gate and the
            // rest runs out to the map edge. The spawn centre is the point nearest the requested
            // distance from the Home Base anchor (or origin when no defenseBase is present).
            unsigned spawnIndex = 0;
            float best = M_LARGE_VALUE;
            for (unsigned i = 0; i < road.points_.size(); ++i)
            {
                const float difference = Abs((road.points_[i] - baseAnchor).Length() - spawnDistance);
                if (difference < best)
                {
                    best = difference;
                    spawnIndex = i;
                }
            }

            EnemyPath path;
            for (unsigned i = 0; i <= spawnIndex; ++i)
                path.outerRoute_.push_back(Vector3(road.points_[i].x_, 0.0f, road.points_[i].y_));
            // Walked inward: outer road down to road.points_[0] just outside the gate.
            ea::reverse(path.outerRoute_.begin(), path.outerRoute_.end());

            path.route_ = path.outerRoute_;
            path.approachRoute_.push_back(Vector3(road.points_.front().x_, 0.0f, road.points_.front().y_));
            for (const Vector2& point : road.approach_)
            {
                const Vector3 wp(point.x_, 0.0f, point.y_);
                path.route_.push_back(wp);
                path.approachRoute_.push_back(wp);
            }

            // Full road from outer edge down to the generator (used by Boss Doom March).
            for (unsigned i = static_cast<unsigned>(road.points_.size()); i > 0; --i)
                path.fullRoute_.push_back(Vector3(road.points_[i - 1].x_, 0.0f, road.points_[i - 1].y_));
            for (const Vector2& point : road.approach_)
                path.fullRoute_.push_back(Vector3(point.x_, 0.0f, point.y_));

            path.spawnCentre_ = Vector3(road.points_[spawnIndex].x_, 0.0f, road.points_[spawnIndex].y_);

            // The spawn area's forward axis points down the road at the base.
            const Vector3 inward = path.route_.front() - path.spawnCentre_;
            const Vector3 toBase = Vector3(baseAnchor.x_, 0.0f, baseAnchor.y_) - path.spawnCentre_;
            path.spawnForward_ = inward.LengthSquared() > M_EPSILON ? inward.Normalized()
                                                                    : toBase.Normalized();
            path.spawnForward_.y_ = 0.0f;
            path.spawnForward_.Normalize();

            // +z is north and +x is east. Allow explicit RoadDesc::direction_ override first,
            // otherwise classify relative to baseAnchor.
            if (!road.direction_.empty())
            {
                path.direction_ = road.direction_;
            }
            else
            {
                const Vector2 rel = road.points_[spawnIndex] - baseAnchor;
                if (Abs(rel.x_) >= Abs(rel.y_))
                    path.direction_ = rel.x_ >= 0.0f ? "east" : "west";
                else
                    path.direction_ = rel.y_ >= 0.0f ? "north" : "south";
            }

            paths.push_back(path);
        }
    }

    return paths;
}

}
