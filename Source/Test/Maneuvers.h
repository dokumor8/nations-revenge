//
// The maneuvers the metrics harness replays.
//
// Each one is a fixed starting state plus a fixed script of intent, so its numbers are comparable
// between runs and between tuning changes. This is what turns "does it feel right" into a table.
//
#pragma once

#include <Urho3D/Math/Vector3.h>

#include "Input/InputSource.h"

namespace Nr
{

using namespace Urho3D;

struct Maneuver
{
    ea::string name_;
    /// What the maneuver is for, printed with the results.
    ea::string intent_;
    Vector3 start_;
    float startYaw_{};
    ea::vector<InputPhase> phases_;
    /// Total time to run, which may exceed the scripted phases to let the player coast.
    float duration_{};
    /// Time spent letting the player come to rest after the spawn warp, before anything is
    /// measured. Without it every maneuver would be polluted by the teleport and by whatever
    /// fall state the previous maneuver left behind.
    float settleTime_{0.6f};
    /// Horizontal plus vertical velocity handed to the player when the run starts. Lets a maneuver
    /// begin already moving, which is the only way to test things like what a landing does to speed.
    Vector3 startVelocity_;
    /// Seconds between trace lines during the run. Lower it to look at a single moment closely.
    float traceInterval_{0.5f};
    /// Seconds to wait before tracing at all, so a long fall can be skipped and the landing itself
    /// examined frame by frame.
    float traceFrom_{0.0f};

    /// Combat scenarios only. Seconds into the run at which the harness fires the active weapon
    /// once, or negative for "this maneuver does not shoot". The shot is fired from the player's eye
    /// in fireDirection_, so a movement result and a blast result use the same scripted timing.
    float fireAtTime_{-1.0f};
    /// Direction of that one shot. The default is straight down: the disc-jump setup.
    Vector3 fireDirection_{0.0f, -1.0f, 0.0f};
    /// Optional time (s) at which to reset peakHeight / distance / topSpeed measurements, so a
    /// setup phase (e.g. draining jetpack fuel before testing a zero-fuel hop) does not mask the
    /// target behavior. Negative disables the reset.
    float resetMeasurementsAt_{-1.0f};
};

/// The maneuvers for the development sandbox. Their start positions match that level's geometry.
ea::vector<Maneuver> BuildSandboxManeuvers();

}
