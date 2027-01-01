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
        { "World",   "Gravity",            "gravity",                  "m/s2",  &MovementParams::gravity_,                  Tuning::Gravity,                  8.0f,  45.0f, 1.0f,  1 },
        { "Jetpack", "Jetpack Ascent",     "jetpackAscentAccel",       "m/s2",  &MovementParams::jetpackAscentAccel_,       Tuning::JetpackAscentAccel,       10.0f, 70.0f, 1.0f,  1 },
        { "Jetpack", "Jetpack Max Climb",  "jetpackMaxAscentSpeed",    "m/s",   &MovementParams::jetpackMaxAscentSpeed_,    Tuning::JetpackMaxAscentSpeed,    4.0f,  40.0f, 0.5f,  1 },
        { "Jetpack", "Jetpack Liftoff",    "jetpackLiftoffSpeed",      "m/s",   &MovementParams::jetpackLiftoffSpeed_,      Tuning::JetpackLiftoffSpeed,      0.0f,  12.0f, 0.25f, 2 },
        { "Jetpack", "Jetpack Fly Accel",  "jetpackFlyAccel",          "m/s2",  &MovementParams::jetpackFlyAccel_,          Tuning::JetpackFlyAccel,          0.0f,  30.0f, 0.5f,  1 },
        { "Jetpack", "Jetpack Drain",      "jetpackDrainPerSecond",    "/s",    &MovementParams::jetpackDrainPerSecond_,    Tuning::JetpackDrainPerSecond,    5.0f,  50.0f, 1.0f,  1 },
        { "Jetpack", "Jetpack Regen",      "jetpackRegenPerSecond",    "/s",    &MovementParams::jetpackRegenPerSecond_,    Tuning::JetpackRegenPerSecond,    2.0f,  50.0f, 0.5f,  1 },
        { "Jetpack", "Jetpack Regen Delay","jetpackRegenDelay",        "s",     &MovementParams::jetpackRegenDelay_,        Tuning::JetpackRegenDelay,        0.0f,  1.5f,  0.05f, 2 },
        { "Air",     "Air Control Accel",  "airControlAccel",          "m/s2",  &MovementParams::airControlAccel_,          Tuning::AirControlAccel,          0.0f,  25.0f, 0.5f,  1 },
        { "Air",     "Air Brake Accel",    "airBrakeAccel",            "m/s2",  &MovementParams::airBrakeAccel_,            Tuning::AirBrakeAccel,            0.0f,  90.0f, 2.0f,  1 },
        { "Air",     "Air Carve Accel",    "airCarveAccel",            "m/s2",  &MovementParams::airCarveAccel_,            Tuning::AirCarveAccel,            0.0f,  50.0f, 1.0f,  1 },
        { "Air",     "Air Drag",           "airDrag",                  "/s",    &MovementParams::airDrag_,                  Tuning::AirDrag,                  0.0f,  0.40f, 0.01f, 2 },
        { "Skiing",  "Ski Friction",       "skiFriction",              "/s",    &MovementParams::skiFriction_,              Tuning::SkiFriction,              0.0f,  0.40f, 0.01f, 2 },
        { "Skiing",  "Ski Slope Factor",   "skiSlopeFactor",           "x",     &MovementParams::skiSlopeFactor_,           Tuning::SkiSlopeFactor,           0.2f,  2.5f,  0.05f, 2 },
        { "Skiing",  "Ski Carve Rate",     "skiCarveRateDegrees",      "deg/s", &MovementParams::skiCarveRateDegrees_,      Tuning::SkiCarveRateDegrees,      0.0f,  60.0f, 0.5f,  1 },
        { "Skiing",  "Landing Retention",  "landingMomentumRetention", "x",     &MovementParams::landingMomentumRetention_, Tuning::LandingMomentumRetention, 0.5f,  1.0f,  0.05f, 2 },
        { "Ground",  "Walk Speed",         "walkSpeed",                "m/s",   &MovementParams::walkSpeed_,                Tuning::WalkSpeed,                3.0f,  18.0f, 0.5f,  1 },
        { "Ground",  "Walk Accel",         "walkAccel",                "m/s2",  &MovementParams::walkAccel_,                Tuning::WalkAccel,                10.0f, 140.0f, 5.0f, 1 },
        { "Ground",  "Walk Friction",      "walkFriction",             "/s",    &MovementParams::walkFriction_,             Tuning::WalkFriction,             1.0f,  30.0f, 1.0f,  1 },
        { "Ground",  "Jump Speed",         "jumpSpeed",                "m/s",   &MovementParams::jumpSpeed_,                Tuning::JumpSpeed,                4.0f,  20.0f, 0.5f,  1 },
    };
    return specs;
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
