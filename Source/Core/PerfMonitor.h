//
// Frame & physics timing ring buffers, periodic scene entity counts, [perf] summary logging,
// and CSV movement telemetry recording.
//
#pragma once

#include <chrono>

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Urho3D/Core/Object.h>

#include "Ui/DebugOverlay.h"

namespace Urho3D
{
class Node;
class Scene;
}

namespace Nr
{

using namespace Urho3D;

class PlayerController;

class PerfMonitor : public Object
{
    URHO3D_OBJECT(PerfMonitor, Object);

public:
    static constexpr unsigned SampleCapacity = 240;

    explicit PerfMonitor(Context* context);

    void Reset();

    void BeginFrame(bool active);
    void EndFrame(bool active);
    void BeginPhysicsStep(bool active);
    void EndPhysicsStep(bool active);

    void RefreshSceneCounts(Scene* scene);
    void UpdatePeriodicCounts(Scene* scene, float timeStep);
    PerfStats ComputeSnapshot() const;
    void LogSummary(Scene* scene);

    // ---- Movement CSV Telemetry ----------------------------------------------------------------

    void StartTelemetry(const ea::string& path, float seconds, bool quitWhenDone,
        const PlayerController* player);
    /// Returns true if the telemetry limit was reached and the caller should quit.
    bool SampleTelemetry(float timeStep, const PlayerController* player);
    /// Returns true if quitWhenDone was set for this recording.
    bool StopTelemetry();
    bool IsTelemetryActive() const { return telemetryActive_; }

private:
    std::chrono::steady_clock::time_point frameStartTime_{};
    std::chrono::steady_clock::time_point physStepStartTime_{};
    bool hasFrameStart_{};
    bool hasPhysStart_{};

    float frameSamples_[SampleCapacity]{};
    unsigned frameSampleHead_{};
    unsigned frameSampleCount_{};
    float physSamples_[SampleCapacity]{};
    unsigned physSampleHead_{};
    unsigned physSampleCount_{};

    unsigned totalFrames_{};
    double frameTimeSumMs_{};
    float maxFrameMs_{};
    unsigned physStepCount_{};
    double physTimeSumMs_{};
    float maxPhysMs_{};

    float countsTimer_{};
    unsigned cachedNodeCount_{};
    unsigned cachedEnemyCount_{};
    unsigned cachedProjectileCount_{};
    unsigned cachedPickupCount_{};
    ea::vector<Node*> scanNodes_;
    bool perfLogged_{};

    ea::vector<ea::string> telemetryRows_;
    ea::string telemetryPath_;
    float telemetryElapsed_{};
    float telemetryLimit_{};
    bool telemetryActive_{};
    bool telemetryQuitsWhenDone_{};
};

}
