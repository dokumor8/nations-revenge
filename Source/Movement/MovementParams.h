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
};

const ea::vector<MovementParamSpec>& GetMovementParamSpecs();

}
