#include "World/WaveDirector.h"

#include <Urho3D/Graphics/Material.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

#include "World/Enemy.h"
#include "World/LevelDesc.h"

namespace Nr
{

WaveDirector::WaveDirector(Context* context)
    : Object(context)
{
}

void WaveDirector::Setup(Scene* scene, Node* generator, const ea::vector<EnemyPath>& paths,
    const WaveSettings& settings, Material* enemyMaterial)
{
    scene_ = scene;
    generator_ = generator;
    paths_ = paths;
    settings_ = settings;
    enemyMaterial_ = enemyMaterial;

    started_ = false;
    complete_ = false;
    wavesSpawned_ = 0;
    pendingSpawns_ = 0;
    spawnTimer_ = 0.0f;
    nextWaveTimer_ = settings_.firstWaveDelay_;
    liveEnemies_ = 0;
    spawnCounter_ = 0;
}

float WaveDirector::GetTimeToNextWave() const
{
    if (complete_ || wavesSpawned_ >= settings_.waveCount_)
        return -1.0f;

    return nextWaveTimer_;
}

void WaveDirector::Update(float timeStep)
{
    if (!scene_ || complete_)
        return;

    diagnosticTimer_ -= timeStep;
    if (diagnosticTimer_ <= 0.0f)
    {
        diagnosticTimer_ = 5.0f;
        ReportProgress();
    }

    if (pendingSpawns_ > 0)
    {
        spawnTimer_ -= timeStep;
        if (spawnTimer_ <= 0.0f)
        {
            SpawnOne(currentPath_);
            --pendingSpawns_;
            spawnTimer_ = settings_.spawnStagger_;
        }
        liveEnemies_ = CountLiveEnemies();
        return;
    }

    if (wavesSpawned_ < settings_.waveCount_)
    {
        nextWaveTimer_ -= timeStep;
        if (nextWaveTimer_ <= 0.0f)
            StartNextWave();
        liveEnemies_ = CountLiveEnemies();
        return;
    }

    // Every wave is on the field. The mission is won when the field is clear.
    liveEnemies_ = CountLiveEnemies();
    if (liveEnemies_ == 0)
    {
        complete_ = true;
        URHO3D_LOGINFO("All {} waves cleared", settings_.waveCount_);
        if (onCompleted)
            onCompleted();
    }
}

void WaveDirector::StartNextWave()
{
    if (paths_.empty())
    {
        URHO3D_LOGWARNING("Wave director has no enemy paths: waves have nowhere to come from");
        complete_ = true;
        return;
    }

    // Directions are cycled rather than random, so the player can learn the pattern and a headless
    // test produces the same sequence every run.
    currentPath_ = paths_[wavesSpawned_ % paths_.size()];
    ++wavesSpawned_;
    pendingSpawns_ = settings_.firstGroupSize_ + (wavesSpawned_ - 1) * settings_.groupGrowth_;
    spawnTimer_ = 0.0f;
    nextWaveTimer_ = settings_.waveInterval_;

    URHO3D_LOGINFO("Wave {} of {} from the {}", wavesSpawned_, settings_.waveCount_,
        currentPath_.direction_.c_str());

    if (onWaveStarted)
        onWaveStarted(currentPath_.direction_, wavesSpawned_, settings_.waveCount_);
}

void WaveDirector::SpawnOne(const EnemyPath& path)
{
    if (!scene_ || path.points_.empty())
        return;

    EnemyDesc desc;
    // Every third enemy carries the grenade launcher, so a group has something to lob with but is
    // still mostly small arms.
    desc.weapon_ = (spawnCounter_ % 3 == 2) ? EnemyWeapon::GrenadeLauncher : EnemyWeapon::Chaingun;
    ++spawnCounter_;

    CreateEnemy(scene_, desc, path.points_, generator_, enemyMaterial_.Get());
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

            // The authored road runs gate-first. Find the point nearest the requested spawn distance
            // and walk from there back to the gate, so a wave appears in the open rather than at the
            // edge of the map.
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
            for (int i = (int)spawnIndex; i >= 0; --i)
                path.points_.push_back(Vector3(road.points_[i].x_, 0.0f, road.points_[i].y_));
            for (const Vector2& point : road.approach_)
                path.points_.push_back(Vector3(point.x_, 0.0f, point.y_));

            if (path.points_.empty())
                continue;

            path.spawn_ = path.points_.front();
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

