//
// Waves of enemies, and the win condition.
//
// The director owns the schedule, not the enemies: the level file lists waves, each made of groups
// (see WaveSchedule), the director announces and spawns them and waits for the field to clear.
// Losing is the generator's business, not this class's.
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
class Node;
class Scene;
}

namespace Nr
{

using namespace Urho3D;

/// One approach to the base: where a wave appears, the route from the gate inwards, and the name of
/// the direction it comes from, for the alert.
struct EnemyPath
{
    /// Centre of the spawn area: the road point nearest the requested spawn distance.
    Vector3 spawnCentre_;
    /// Unit direction along the road at the spawn centre, pointing towards the base.
    Vector3 spawnForward_;
    /// Outer road points walked inward down to road.points_[0] (excluding courtyard approach_).
    ea::vector<Vector3> outerRoute_;
    /// The road's inner end (just outside its gate), the approach points through the courtyard, and
    /// the spot where the enemy stops to work on the generator.
    ea::vector<Vector3> route_;
    /// Gate-to-generator approach waypoints (`points_[0]` + `approach_`), used as data-driven
    /// fallback routing when an outer Transmission Station falls.
    ea::vector<Vector3> approachRoute_;
    /// Full road from outer edge down to the generator (used by Boss Doom March).
    ea::vector<Vector3> fullRoute_;
    ea::string direction_;
};

class WaveDirector : public Object
{
    URHO3D_OBJECT(WaveDirector, Object);

public:
    explicit WaveDirector(Context* context);

    void Setup(Scene* scene, Node* generator, const ea::vector<EnemyPath>& paths,
        const WaveSchedule& schedule);

    /// Enable anti-stall Boss Doom Wave after the final scheduled wave (used when level has Stronghold).
    void SetDoomWaveEnabled(bool enabled, float delayAfterLastWave = 150.0f);

    /// Advance the schedule. Call once per frame.
    void Update(float timeStep);

    /// QA F5: immediately advance clock to the next pending wave (or trigger Doom Wave).
    void SkipToNextWave();
    /// QA F8 / timeout: trigger the anti-stall Boss Doom Wave immediately.
    void TriggerDoomWave();

    /// True once every small wave of every wave has spawned and every enemy is dead or gone: the win
    /// condition.
    bool IsComplete() const { return complete_; }
    /// Waves whose first enemy has appeared so far.
    int GetWavesStarted() const { return wavesStarted_; }
    int GetWaveCount() const { return (int)schedule_.waves_.size(); }
    int GetCurrentWaveNumber() const { return wavesStarted_; }
    int GetTotalWaves() const { return (int)schedule_.waves_.size(); }
    /// Seconds until the next wave that has not started, or negative when there is none pending.
    float GetTimeToNextWave() const;
    /// HUD helper: seconds until next scheduled wave, or until Doom Wave if enabled.
    float GetNextWaveCountdown() const;
    /// Enemies alive in the scene right now.
    int GetLiveEnemies() const { return liveEnemies_; }
    int GetLiveEnemyCount() const { return liveEnemies_; }
    bool IsDoomWaveActive() const { return doomWaveActive_; }

    /// The directions a wave comes from ("east, west") and its number when an announced wave starts.
    ea::function<void(const ea::string& directions, int wave, int total)> onWaveStarted;
    /// Called once when the anti-stall Boss Doom Wave triggers.
    ea::function<void()> onDoomWave;
    /// Called once, when the last enemy of the last wave is gone.
    ea::function<void()> onCompleted;

private:
    /// Where one small wave is in its own timeline. Times are measured against the mission clock, so
    /// the small waves of one wave — and the next wave — can be on the field together.
    struct SmallWaveState
    {
        unsigned pathIndex_{};
        int count_{};
        int spawned_{};
        float nextSpawnAt_{};
        float stagger_{};
        ea::string target_;
    };

    struct WaveState
    {
        bool started_{};
        ea::vector<SmallWaveState> smallWaves_;
    };

    unsigned ResolvePath(unsigned ordinal, const ea::string& from) const;
    Node* FindTransmissionStation(const ea::string& target) const;
    void SpawnOne(unsigned pathIndex, const ea::string& weapon, const ea::string& type,
        const ea::string& target, int ordinal);
    int CountLiveEnemies() const;
    /// Log how the waves are progressing. A headless run is otherwise blind to it, and "are they
    /// moving?" is the first question when something looks wrong.
    void ReportProgress() const;

    Scene* scene_{};
    WeakPtr<Node> generator_;
    ea::vector<EnemyPath> paths_;
    WaveSchedule schedule_;
    ea::vector<WaveState> states_;

    /// Seconds since the level started playing.
    float elapsed_{};
    bool complete_{};
    bool allSpawned_{};
    int wavesStarted_{};
    int liveEnemies_{};
    float liveCountTimer_{0.0f};
    float diagnosticTimer_{5.0f};

    bool doomEnabled_{false};
    float doomDelayAfterLast_{150.0f};
    float doomCountdown_{0.0f};
    bool doomWaveTriggered_{false};
    bool doomWaveActive_{false};
};

/// Build the enemy approaches from a level's roads. A road is authored from the gate outward; its
/// spawn centre is the point nearest the requested distance from the base, and an enemy spawned
/// anywhere in the spawn area around it walks in through the road's gate.
ea::vector<EnemyPath> BuildEnemyPaths(const LevelDesc& level, float spawnDistance);

}
