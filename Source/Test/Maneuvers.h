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
};

/// The maneuvers for the development sandbox. Their start positions match that level's geometry.
ea::vector<Maneuver> BuildSandboxManeuvers();

}
