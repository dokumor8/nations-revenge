//
// Runtime-tunable movement parameters initialized from Core/Tuning.h defaults.
//
// Lets the in-game Movement Tuner (F4) adjust gravity, jetpack, skiing, air control, and braking
// live without recompiling or restarting, and save/reload presets via Cache/movement_tuning.json.
//
#pragma once

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include "Core/Tuning.h"

namespace Urho3D
{
class Context;
}

namespace Nr
{

using namespace Urho3D;

struct MovementDerivedStats
{
    float netLift_{};               // jetpackAscentAccel - gravity (m/s^2)
    float burnSeconds_{};           // full-tank jetpack burn time (s)
    float refuelSeconds_{};         // 0 -> 100% refuel including delay (s)
    float maxClimbHeight_{};        // standing full-tank jetpack climb + coast (m)
    float glideTerminalSpeed_{};    // airControlAccel / airDrag (0 = uncapped)
    float jetFlyTerminalSpeed_{};   // (airControlAccel + jetpackFlyAccel) / airDrag (0 = uncapped)
    float ski30TerminalSpeed_{};    // steady-state speed on a 30-deg downhill slope (0 = uncapped)
    float airBrake40Seconds_{};     // time to air-brake from 40 -> 0 m/s (s)
    float airBrake40Meters_{};      // distance to air-brake from 40 -> 0 m/s (m)
    float groundBrake40Seconds_{};  // time to stop on flat ground from 40 -> WalkSpeed (s)
    float groundBrake40Meters_{};   // distance to stop on flat ground from 40 -> WalkSpeed (m)
    float jumpHeight_{};            // standing jump peak height (m)
};

struct MovementParams
{
    float gravity_{Tuning::Gravity};

    // Jetpack
    float jetpackAscentAccel_{Tuning::JetpackAscentAccel};
    float jetpackMaxAscentSpeed_{Tuning::JetpackMaxAscentSpeed};
    float jetpackLiftoffSpeed_{Tuning::JetpackLiftoffSpeed};
    float jetpackFlyAccel_{Tuning::JetpackFlyAccel};
    float jetpackMaxEnergy_{Tuning::JetpackMaxEnergy};
    float jetpackDrainPerSecond_{Tuning::JetpackDrainPerSecond};
    float jetpackRegenPerSecond_{Tuning::JetpackRegenPerSecond};
    float jetpackRegenDelay_{Tuning::JetpackRegenDelay};

    // Air control & braking
    float airControlAccel_{Tuning::AirControlAccel};
    float airBrakeAccel_{Tuning::AirBrakeAccel};
    float airCarveAccel_{Tuning::AirCarveAccel};
    float airDrag_{Tuning::AirDrag};

    // Skiing & landing
    float skiFriction_{Tuning::SkiFriction};
    float skiSlopeFactor_{Tuning::SkiSlopeFactor};
    float skiCarveRateDegrees_{Tuning::SkiCarveRateDegrees};
    float landingMomentumRetention_{Tuning::LandingMomentumRetention};

    // Ground walking & braking
    float walkSpeed_{Tuning::WalkSpeed};
    float walkAccel_{Tuning::WalkAccel};
    float walkFriction_{Tuning::WalkFriction};
    float walkMaxSlopeDegrees_{Tuning::WalkMaxSlopeDegrees};
    float jumpSpeed_{Tuning::JumpSpeed};

    static MovementParams Defaults() { return MovementParams{}; }

    /// Apply a random walk (±1..maxSteps of each parameter's tuner step) to every movement knob,
    /// clamping to valid ranges and guaranteeing JetpackAscentAccel stays cleanly above Gravity.
    void RandomizeSteps(int maxSteps = 3);

    /// Compute human-readable derived behavior (max climb height, burn/refuel times, terminal
    /// speeds, braking distances) so parameter couplings are immediately visible while tuning.
    MovementDerivedStats ComputeDerived() const;

    bool SaveToFile(Context* context, const ea::string& path) const;
    bool LoadFromFile(Context* context, const ea::string& path);
};

struct MovementParamSpec
{
    const char* group_;
    const char* label_;
    const char* key_;
    const char* unit_;
    float MovementParams::* field_;
    float defaultValue_;
    float minValue_;
    float maxValue_;
    float step_;
    int decimals_;
    const char* tooltip_;
};

const ea::vector<MovementParamSpec>& GetMovementParamSpecs();

}
