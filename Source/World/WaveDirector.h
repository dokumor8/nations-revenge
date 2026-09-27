//
// Waves of enemies, and the win condition.
//
// The director owns the schedule, not the enemies: it spawns a group down one road, waits, and
// spawns the next. When the last wave is down and the field is clear, the mission is won. Losing is
// the generator's business, not this class's.
//
#pragma once

#include <EASTL/functional.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Core/Object.h>
#include <Urho3D/Math/Vector3.h>

#include "World/LevelDesc.h"

namespace Urho3D
{
class Material;
class Node;
class Scene;
}

namespace Nr
{

using namespace Urho3D;

/// One route an enemy can take: a spawn point on a road, the waypoints to the base, and the name of
/// the direction it comes from, for the alert.
struct EnemyPath
{
    ea::vector<Vector3> points_;
    Vector3 spawn_;
    ea::string direction_;
};

class WaveDirector : public Object
{
    URHO3D_OBJECT(WaveDirector, Object);

public:
    explicit WaveDirector(Context* context);

    void Setup(Scene* scene, Node* generator, const ea::vector<EnemyPath>& paths,
        const WaveSettings& settings, Material* enemyMaterial);

    /// Advance the schedule. Call once per frame.
    void Update(float timeStep);

    /// True once every wave has spawned and every enemy is dead or gone: the win condition.
    bool IsComplete() const { return complete_; }
    int GetWavesSpawned() const { return wavesSpawned_; }
    int GetWaveCount() const { return settings_.waveCount_; }
    /// Seconds until the next wave appears, or negative when there is nothing pending.
    float GetTimeToNextWave() const;
    /// Enemies alive in the scene right now.
    int GetLiveEnemies() const { return liveEnemies_; }

    /// Direction name and wave number when a wave starts.
    ea::function<void(const ea::string& direction, int wave, int total)> onWaveStarted;
    /// Called once, when the last enemy of the last wave is gone.
    ea::function<void()> onCompleted;

private:
    void StartNextWave();
    void SpawnOne(const EnemyPath& path);
    int CountLiveEnemies() const;
    /// Log how the waves are progressing. A headless run is otherwise blind to it, and "are they
    /// moving?" is the first question when something looks wrong.
    void ReportProgress() const;

    Scene* scene_{};
    WeakPtr<Node> generator_;
    ea::vector<EnemyPath> paths_;
    WaveSettings settings_;
    SharedPtr<Material> enemyMaterial_;

    bool started_{};
    bool complete_{};
    int wavesSpawned_{};
    /// Enemies of the current wave still to appear.
    int pendingSpawns_{};
    float spawnTimer_{};
    float nextWaveTimer_{};
    EnemyPath currentPath_;
    int liveEnemies_{};
    /// Total enemies spawned, so the weapon mix is deterministic rather than random.
    int spawnCounter_{};
    float diagnosticTimer_{5.0f};
};

/// Build the enemy routes from a level's roads. A road is authored from the gate outward; an enemy
/// walks it the other way, starting at the point nearest the requested distance from the base.
ea::vector<EnemyPath> BuildEnemyPaths(const LevelDesc& level, float spawnDistance);

}

