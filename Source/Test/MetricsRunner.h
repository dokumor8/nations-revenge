//
// Replays the maneuvers and reports what happened.
//
#pragma once

#include <EASTL/vector.h>

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Core/Object.h>

#include "Test/Maneuvers.h"

namespace Nr
{

using namespace Urho3D;

class PlayerController;
class ScriptedInputSource;
class Health;

/// What one maneuver produced.
struct ManeuverResult
{
    ea::string name_;
    ea::string intent_;
    float topSpeed_{};
    float endSpeed_{};
    float distance_{};
    float peakHeight_{};
    float energyUsed_{};
    float duration_{};
    /// Health spent during the run. Almost always zero for a movement maneuver; it is what makes a
    /// combat maneuver's self-damage a number rather than a feeling.
    float healthLost_{};
    Vector3 endPosition_;
};

/// Drives the player through each maneuver in turn and writes a report.
///
/// The numbers are deliberately the measured ones (position deltas), not the model's intentions,
/// because the interesting failures are the ones where the world refuses to cooperate.
class MetricsRunner : public Object
{
    URHO3D_OBJECT(MetricsRunner, Object);

public:
    explicit MetricsRunner(Context* context);

    void Setup(PlayerController* player, ScriptedInputSource* input, ea::vector<Maneuver> maneuvers,
        const ea::string& outputPath, const ea::string& header);

    /// Begin the first maneuver. Call once the scene is running.
    void Begin();

    /// Advance the harness. Call once per fixed step.
    void Step(float timeStep);

    bool IsFinished() const { return finished_; }

    /// Log a readable table and write the JSON report.
    void WriteReport();

    /// A one-shot test shot a combat maneuver has asked for, for the owner to fire on the update
    /// path. Returns false when there is nothing to fire; clears the request when it returns true.
    /// The shot is not fired from inside Step() because that runs in the physics pre-step, where
    /// creating a projectile body is not safe.
    bool TakePendingTestShot(Vector3& direction);

private:
    void StartManeuver(unsigned index);
    void FinishManeuver();
    /// The player's hit points, or null when the harness is running without combat.
    Health* GetPlayerHealth() const;

    PlayerController* player_{};
    ScriptedInputSource* input_{};
    ea::vector<Maneuver> maneuvers_;
    ea::vector<ManeuverResult> results_;
    ea::string outputPath_;
    ea::string header_;

    /// A maneuver first settles, then runs; only the running part is measured.
    enum class Phase
    {
        Settling,
        Running,
    };

    Phase phase_{Phase::Settling};
    float settleElapsed_{};
    float traceTimer_{};
    unsigned currentIndex_{};
    float elapsed_{};
    float topSpeed_{};
    float startEnergy_{};
    float startHealth_{};
    Vector3 startPosition_;
    bool finished_{};

    /// Set by Step when a combat maneuver's fire time arrives; cleared by TakePendingTestShot.
    bool pendingTestShot_{};
    bool testShotFired_{};
    bool measurementsReset_{};
    Vector3 testShotDirection_;
};

}
