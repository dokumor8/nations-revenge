#include "Movement/MovementParams.h"

#include <cmath>

#include <Urho3D/Core/Context.h>
#include <Urho3D/IO/File.h>
#include <Urho3D/IO/FileSystem.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Math/Random.h>
#include <Urho3D/Resource/JSONFile.h>

namespace Nr
{

namespace
{

ea::string ResolveTuningPath(const ea::string& path)
{
    if (!path.empty() && path[0] == '/')
        return path;
    return ea::string(NR_PROJECT_ROOT) + "/" + path;
}

} // namespace

const ea::vector<MovementParamSpec>& GetMovementParamSpecs()
{
    static const ea::vector<MovementParamSpec> specs = {
        { "World",   "Gravity",            "gravity",                  "m/s2",  &MovementParams::gravity_,                  Tuning::Gravity,                  8.0f,  45.0f, 1.0f,  1,
          "Downward acceleration (m/s^2). Higher values feel snappier and speed up downhill skiing, but reduce jump height and net jetpack lift (Jetpack Ascent - Gravity)." },
        { "Jetpack", "Jetpack Ascent",     "jetpackAscentAccel",       "m/s2",  &MovementParams::jetpackAscentAccel_,       Tuning::JetpackAscentAccel,       10.0f, 70.0f, 1.0f,  1,
          "Gross upward jetpack thrust (m/s^2). Actual net climb accel is (Ascent - Gravity). Must exceed Gravity to lift off; faster climb raises full-tank height unless Drain or Max Climb is tuned." },
        { "Jetpack", "Jetpack Max Climb",  "jetpackMaxAscentSpeed",    "m/s",   &MovementParams::jetpackMaxAscentSpeed_,    Tuning::JetpackMaxAscentSpeed,    4.0f,  40.0f, 0.5f,  1,
          "Maximum upward climb speed (m/s) while holding jetpack. Caps total climb height without weakening initial lift or fall-arrest punch." },
        { "Jetpack", "Jetpack Liftoff",    "jetpackLiftoffSpeed",      "m/s",   &MovementParams::jetpackLiftoffSpeed_,      Tuning::JetpackLiftoffSpeed,      0.0f,  12.0f, 0.25f, 2,
          "Instant upward kick (m/s) on the first frame of jetpacking from the ground. Helps clear slopes cleanly; set lower if tapping RMB while landing pops you back into the air too much." },
        { "Jetpack", "Jetpack Fly Accel",  "jetpackFlyAccel",          "m/s2",  &MovementParams::jetpackFlyAccel_,          Tuning::JetpackFlyAccel,          0.0f,  30.0f, 0.5f,  1,
          "Extra horizontal WASD thrust (m/s^2) while holding jetpack. Higher values let you accelerate and maneuver briskly mid-flight (also raises Jet-Fly terminal speed)." },
        { "Jetpack", "Jetpack Drain",      "jetpackDrainPerSecond",    "/s",    &MovementParams::jetpackDrainPerSecond_,    Tuning::JetpackDrainPerSecond,    5.0f,  50.0f, 1.0f,  1,
          "Energy consumed per second (out of 100) while thrusting. Burn time = 100 / Drain. Raise Drain if you want faster climb without increasing max climb height." },
        { "Jetpack", "Jetpack Regen",      "jetpackRegenPerSecond",    "/s",    &MovementParams::jetpackRegenPerSecond_,    Tuning::JetpackRegenPerSecond,    2.0f,  50.0f, 0.5f,  1,
          "Energy recovered per second after Regen Delay expires. Full 0->100% refuel time = Regen Delay + (100 / Regen)." },
        { "Jetpack", "Jetpack Regen Delay","jetpackRegenDelay",        "s",     &MovementParams::jetpackRegenDelay_,        Tuning::JetpackRegenDelay,        0.0f,  1.5f,  0.05f, 2,
          "Pause (seconds) after releasing jetpack before energy starts refilling. Longer delay makes tapping jetpack costlier and creates a clear breather window." },
        { "Air",     "Air Control Accel",  "airControlAccel",          "m/s2",  &MovementParams::airControlAccel_,          Tuning::AirControlAccel,          0.0f,  25.0f, 0.5f,  1,
          "Forward/general airborne WASD push (m/s^2) even without jetpack. Higher values make mid-air positioning easier and raise Glide terminal speed." },
        { "Air",     "Air Brake Accel",    "airBrakeAccel",            "m/s2",  &MovementParams::airBrakeAccel_,            Tuning::AirBrakeAccel,            0.0f,  90.0f, 2.0f,  1,
          "Deceleration (m/s^2) when holding WASD opposite your airborne flight direction. Controls how crisply you can kill speed in mid-air to land on a target mark." },
        { "Air",     "Air Carve Accel",    "airCarveAccel",            "m/s2",  &MovementParams::airCarveAccel_,            Tuning::AirCarveAccel,            0.0f,  50.0f, 1.0f,  1,
          "Sideways (perpendicular) steering force (m/s^2) in the air. Higher values let you bank around corners, ridges, and castle gates while flying." },
        { "Air",     "Air Drag",           "airDrag",                  "/s",    &MovementParams::airDrag_,                  Tuning::AirDrag,                  0.0f,  0.40f, 0.01f, 2,
          "Relative fraction of horizontal speed lost per second in the air (0.02 = 2%/s). Lower values preserve glide speed longer, but dramatically raise Glide & Jet-Fly terminal speeds." },
        { "Skiing",  "Ski Friction",       "skiFriction",              "/s",    &MovementParams::skiFriction_,              Tuning::SkiFriction,              0.0f,  0.40f, 0.01f, 2,
          "Relative fraction of horizontal speed lost per second while skiing on ground (0.02 = 2%/s). Lower values preserve speed across flats and raise downhill terminal speed." },
        { "Skiing",  "Ski Slope Factor",   "skiSlopeFactor",           "x",     &MovementParams::skiSlopeFactor_,           Tuning::SkiSlopeFactor,           0.2f,  2.5f,  0.05f, 2,
          "Multiplier on gravity's along-slope push while skiing. Above 1.0 makes hills pump speed faster; below 1.0 tames downhill speed gain." },
        { "Skiing",  "Ski Carve Rate",     "skiCarveRateDegrees",      "deg/s", &MovementParams::skiCarveRateDegrees_,      Tuning::SkiCarveRateDegrees,      0.0f,  60.0f, 0.5f,  1,
          "Ground skiing turn rate (degrees/sec) when steering sideways above 2 m/s. Near 0 commits fully to terrain lines; 10-25 deg/s lets you carve turns on the snow." },
        { "Skiing",  "Landing Retention",  "landingMomentumRetention", "x",     &MovementParams::landingMomentumRetention_, Tuning::LandingMomentumRetention, 0.5f,  1.0f,  0.05f, 2,
          "Fraction of redirected fall speed kept when landing on a slope while skiing (1.0 = lossless Tribes redirect; lower values damp hard slope impacts)." },
        { "Ground",  "Walk Speed",         "walkSpeed",                "m/s",   &MovementParams::walkSpeed_,                Tuning::WalkSpeed,                3.0f,  18.0f, 0.5f,  1,
          "Base running speed on foot (m/s) when not skiing. Also scales with armor class (Pathfinder faster, Engineer slower)." },
        { "Ground",  "Walk Accel",         "walkAccel",                "m/s2",  &MovementParams::walkAccel_,                Tuning::WalkAccel,                10.0f, 140.0f, 5.0f, 1,
          "Ground acceleration and crisp direction-change rate (m/s^2) while walking, plus linear braking floor when slowing down with Ski released." },
        { "Ground",  "Walk Friction",      "walkFriction",             "/s",    &MovementParams::walkFriction_,             Tuning::WalkFriction,             1.0f,  30.0f, 1.0f,  1,
          "Relative ground braking rate (/s) when Ski is released (9.0 = rapid stop from high speed). Higher values eliminate landing slide/overshoot on pads and doorways." },
        { "Ground",  "Jump Speed",         "jumpSpeed",                "m/s",   &MovementParams::jumpSpeed_,                Tuning::JumpSpeed,                4.0f,  20.0f, 0.5f,  1,
          "Upward launch speed (m/s) for standing jumps (used in scripted jump tests; peak height = JumpSpeed^2 / (2 * Gravity))." },
    };
    return specs;
}

MovementDerivedStats MovementParams::ComputeDerived() const
{
    MovementDerivedStats s;
    const float g = Max(0.1f, gravity_);
    s.netLift_ = jetpackAscentAccel_ - gravity_;
    s.burnSeconds_ = jetpackDrainPerSecond_ > 1e-3f ? (jetpackMaxEnergy_ / jetpackDrainPerSecond_) : 0.0f;
    s.refuelSeconds_ = jetpackRegenDelay_
        + (jetpackRegenPerSecond_ > 1e-3f ? (jetpackMaxEnergy_ / jetpackRegenPerSecond_) : 0.0f);

    // Analytic standing full-tank jetpack climb (liftoff -> ramp at netLift -> cap at maxAscent -> ballistic coast).
    if (s.netLift_ > 0.05f && s.burnSeconds_ > 0.0f)
    {
        const float v0 = Min(jetpackLiftoffSpeed_, jetpackMaxAscentSpeed_);
        const float tRamp = Clamp((jetpackMaxAscentSpeed_ - v0) / s.netLift_, 0.0f, s.burnSeconds_);
        const float dRamp = v0 * tRamp + 0.5f * s.netLift_ * tRamp * tRamp;
        const float vEnd = v0 + s.netLift_ * tRamp;
        const float tCap = Max(0.0f, s.burnSeconds_ - tRamp);
        const float dCap = vEnd * tCap;
        const float dCoast = (vEnd * vEnd) / (2.0f * g);
        s.maxClimbHeight_ = dRamp + dCap + dCoast;
    }
    else if (jetpackLiftoffSpeed_ > 0.0f)
    {
        s.maxClimbHeight_ = (jetpackLiftoffSpeed_ * jetpackLiftoffSpeed_) / (2.0f * g);
    }

    if (airDrag_ > 1e-4f)
    {
        s.glideTerminalSpeed_ = airControlAccel_ / airDrag_;
        s.jetFlyTerminalSpeed_ = (airControlAccel_ + jetpackFlyAccel_) / airDrag_;
    }

    if (skiFriction_ > 1e-4f)
    {
        // Horizontal tangent of gravity on a 30-deg slope: g * sin(30) * cos(30) = g * 0.43301.
        const float slopeAccel30 = gravity_ * 0.4330127f * skiSlopeFactor_;
        s.ski30TerminalSpeed_ = slopeAccel30 / skiFriction_;
    }

    if (airBrakeAccel_ > 0.1f)
    {
        s.airBrake40Seconds_ = 40.0f / airBrakeAccel_;
        s.airBrake40Meters_ = 0.5f * 40.0f * s.airBrake40Seconds_;
    }

    // Simulate 60 Hz flat ground braking from 40 m/s down to WalkSpeed with WalkAccel + WalkFriction.
    {
        constexpr float dt = 1.0f / 60.0f;
        float v = 40.0f;
        float t = 0.0f;
        float d = 0.0f;
        for (int step = 0; step < 600 && v > walkSpeed_ + 0.05f; ++step)
        {
            v = Max(walkSpeed_, v - walkAccel_ * dt);
            v = Max(walkSpeed_, v * Max(0.0f, 1.0f - walkFriction_ * dt));
            d += v * dt;
            t += dt;
        }
        s.groundBrake40Seconds_ = t;
        s.groundBrake40Meters_ = d;
    }

    s.jumpHeight_ = (jumpSpeed_ * jumpSpeed_) / (2.0f * g);
    return s;
}

void MovementParams::RandomizeSteps(int maxSteps)
{
    const int span = Max(1, maxSteps);
    for (const MovementParamSpec& spec : GetMovementParamSpecs())
    {
        // Random integer steps in [-span, +span], matching the tuner's Left/Right increments.
        const int deltaSteps = Rand() % (2 * span + 1) - span;
        float next = Clamp(this->*(spec.field_) + static_cast<float>(deltaSteps) * spec.step_,
            spec.minValue_, spec.maxValue_);
        next = roundf(next * 100.0f) / 100.0f;
        this->*(spec.field_) = next;
    }

    // Keep jetpack physically capable of lifting off (at least +4.0 m/s^2 net climb above gravity).
    if (jetpackAscentAccel_ < gravity_ + 4.0f)
        jetpackAscentAccel_ = Min(70.0f, roundf((gravity_ + 4.0f) * 10.0f) / 10.0f);
}

bool MovementParams::SaveToFile(Context* context, const ea::string& path) const
{
    if (!context)
        return false;

    const ea::string fullPath = ResolveTuningPath(path);
    if (auto* fs = context->GetSubsystem<FileSystem>())
        fs->CreateDir(GetPath(fullPath));

    JSONFile json(context);
    JSONValue& root = json.GetRoot();
    root.SetType(JSON_OBJECT);
    for (const MovementParamSpec& spec : GetMovementParamSpecs())
        root[spec.key_] = this->*(spec.field_);

    File file(context, fullPath, FILE_WRITE);
    if (!file.IsOpen())
    {
        URHO3D_LOGERROR("MovementParams: could not open '{}' for writing", fullPath.c_str());
        return false;
    }

    const bool ok = json.Save(file, "  ");
    if (ok)
        URHO3D_LOGINFO("MovementParams: saved tuning preset to '{}'", fullPath.c_str());
    return ok;
}

bool MovementParams::LoadFromFile(Context* context, const ea::string& path)
{
    if (!context)
        return false;

    const ea::string fullPath = ResolveTuningPath(path);
    File file(context, fullPath, FILE_READ);
    if (!file.IsOpen())
        return false;

    JSONFile json(context);
    if (!json.Load(file))
    {
        URHO3D_LOGERROR("MovementParams: failed to parse '{}'", fullPath.c_str());
        return false;
    }

    const JSONValue& root = json.GetRoot();
    if (!root.IsObject())
        return false;

    for (const MovementParamSpec& spec : GetMovementParamSpecs())
    {
        const JSONValue& val = root.Get(spec.key_);
        if (val.IsNumber())
            this->*(spec.field_) = Clamp(val.GetFloat(), spec.minValue_, spec.maxValue_);
    }

    URHO3D_LOGINFO("MovementParams: loaded tuning preset from '{}'", fullPath.c_str());
    return true;
}

}
