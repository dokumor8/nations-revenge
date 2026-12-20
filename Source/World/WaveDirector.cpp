#include "World/WaveDirector.h"

#include <EASTL/algorithm.h>

#include <Urho3D/Graphics/Material.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

#include "Core/MaterialLibrary.h"
#include "World/Enemy.h"
#include "World/LevelDesc.h"

namespace Nr
{

namespace
{

/// Heavy stats. A tank is a wall that walks: much more health, slower than a trooper, and with the
/// same long sight range so it notices the player as soon as the line opens up.
constexpr float HeavyHealth = 320.0f;
constexpr float HeavySpeed = 2.6f;
constexpr float HeavySightRange = 70.0f;
/// How far an elite looks. A rookie notices the player at the default 70 m; an elite covers the
/// empty middle of the bowl, which is where a spinfusor is worth carrying.
constexpr float EliteSightRange = 150.0f;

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
    diagnosticTimer_ = 5.0f;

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
            state.smallWaves_.push_back(gs);
        }
        states_.push_back(state);
    }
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

            URHO3D_LOGINFO("Wave {} of {} — {} ({} enemies)", i + 1, total, directions.c_str(), enemyCount);
            if (wave.announce_ && onWaveStarted)
                onWaveStarted(directions, i + 1, total);
        }

        for (unsigned g = 0; g < state.smallWaves_.size(); ++g)
        {
            SmallWaveState& group = state.smallWaves_[g];
            const SmallWaveDesc& desc = wave.smallWaves_[g];
            while (group.spawned_ < group.count_ && elapsed_ >= group.nextSpawnAt_)
            {
                SpawnOne(group.pathIndex_, desc.weapon_, desc.type_, group.spawned_);
                ++group.spawned_;
                group.nextSpawnAt_ += group.stagger_;
            }
            if (group.spawned_ < group.count_)
                allDone = false;
        }
    }

    allSpawned_ = allDone;

    liveEnemies_ = CountLiveEnemies();
    if (allSpawned_ && liveEnemies_ == 0)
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
    int ordinal)
{
    if (pathIndex >= paths_.size() || paths_[pathIndex].route_.empty())
        return;

    const EnemyPath& path = paths_[pathIndex];

    EnemyDesc desc;
    if (type == "elite")
    {
        desc.kind_ = EnemyKind::Elite;
        desc.weapon_ = EnemyWeapon::Spinfusor;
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

    ea::vector<Vector3> route;
    route.reserve(path.route_.size() + 1);
    route.push_back(spawn);
    for (const Vector3& point : path.route_)
        route.push_back(point);

    // Rookies are pale orange, elites and heavies darker.
    Material* body = nullptr;
    if (auto* materials = GetSubsystem<MaterialLibrary>())
        body = materials->Get(desc.kind_ == EnemyKind::Rookie ? "enemyRookie" : "enemyElite");

    CreateEnemy(scene_, desc, route, generator_, body);
}

int WaveDirector::CountLiveEnemies() const
{
    if (!scene_)
        return 0;

    ea::vector<Node*> nodes;
    scene_->GetChildrenWithComponent(nodes, Enemy::GetTypeStatic(), true);

    int count = 0;
    for (Node* node : nodes)
    {
        auto* enemy = node ? node->GetComponent<Enemy>() : nullptr;
        if (enemy && enemy->IsAlive())
            ++count;
    }
    return count;
}

void WaveDirector::ReportProgress() const
{
    if (!scene_)
        return;

    ea::vector<Node*> nodes;
    scene_->GetChildrenWithComponent(nodes, Enemy::GetTypeStatic(), true);

    int alive = 0;
    int arrived = 0;
    float nearest = M_LARGE_VALUE;
    const Vector3 centre = generator_ ? generator_->GetWorldPosition() : Vector3::ZERO;

    for (Node* node : nodes)
    {
        auto* enemy = node ? node->GetComponent<Enemy>() : nullptr;
        if (!enemy || !enemy->IsAlive())
            continue;

        ++alive;
        if (enemy->HasArrived())
            ++arrived;
        nearest = Min(nearest, (node->GetWorldPosition() - centre).Length());
    }

    URHO3D_LOGINFO("[waves] live {} arrived {} nearest {:.0f} m from the generator", alive, arrived,
        nearest < M_LARGE_VALUE ? nearest : -1.0f);
}

ea::vector<EnemyPath> BuildEnemyPaths(const LevelDesc& level, float spawnDistance)
{
    ea::vector<EnemyPath> paths;

    for (const TerrainDesc& terrain : level.terrains_)
    {
        for (const RoadDesc& road : terrain.roads_)
        {
            if (road.points_.size() < 2)
                continue;

            // The authored road runs gate-first: points_.front() is just outside the gate and the
            // rest runs out to the map edge. The spawn centre is the point nearest the requested
            // distance; a wave appears in the open around it rather than at the edge of the map.
            unsigned spawnIndex = 0;
            float best = M_LARGE_VALUE;
            for (unsigned i = 0; i < road.points_.size(); ++i)
            {
                const float difference = Abs(road.points_[i].Length() - spawnDistance);
                if (difference < best)
                {
                    best = difference;
                    spawnIndex = i;
                }
            }

            EnemyPath path;
            for (unsigned i = 0; i <= spawnIndex; ++i)
                path.route_.push_back(Vector3(road.points_[i].x_, 0.0f, road.points_[i].y_));
            // Walked inward: the gate first, then out into the courtyard.
            ea::reverse(path.route_.begin(), path.route_.end());
            for (const Vector2& point : road.approach_)
                path.route_.push_back(Vector3(point.x_, 0.0f, point.y_));

            path.spawnCentre_ = Vector3(road.points_[spawnIndex].x_, 0.0f, road.points_[spawnIndex].y_);

            // The spawn area's forward axis points down the road at the base.
            const Vector3 inward = path.route_.front() - path.spawnCentre_;
            path.spawnForward_ = inward.LengthSquared() > M_EPSILON ? inward.Normalized()
                                                                    : (-path.spawnCentre_).Normalized();
            path.spawnForward_.y_ = 0.0f;
            path.spawnForward_.Normalize();

            // +z is north and +x is east. That matches the minimap, which looks straight down with
            // the world's +x to the right and +z up the screen, so "north" on the alert is up on the
            // map and "east" is right. Getting this backwards makes the alerts worse than useless.
            const Vector2 outer = road.points_[spawnIndex];
            if (Abs(outer.x_) >= Abs(outer.y_))
                path.direction_ = outer.x_ >= 0.0f ? "east" : "west";
            else
                path.direction_ = outer.y_ >= 0.0f ? "north" : "south";

            paths.push_back(path);
        }
    }

    return paths;
}

}
