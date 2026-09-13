//
// Player intent, decoupled from where it came from.
//
// This split is what makes the game testable: the same PlayerController is driven by the keyboard
// interactively, by a script during the metrics harness, and by the self tests.
//
#pragma once

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Urho3D/Core/Object.h>
#include <Urho3D/Math/Vector3.h>

namespace Nr
{

using namespace Urho3D;

/// One frame of intent, in human units. Look is relative (mouse deltas), so a recorded input
/// sequence replays exactly.
struct InputState
{
    float moveForward_{};   ///< -1 (back) .. 1 (forward)
    float moveRight_{};     ///< -1 (left) .. 1 (right)
    float lookYaw_{};       ///< degrees, relative to the previous frame
    float lookPitch_{};     ///< degrees, relative to the previous frame
    bool ski_{};
    bool jetpack_{};
    bool jump_{};
};

/// Produces an InputState every fixed step.
class InputSource : public Object
{
    URHO3D_OBJECT(InputSource, Object);

public:
    explicit InputSource(Context* context) : Object(context) {}

    /// Called once per fixed step. May return an empty state when nothing is pressed.
    virtual InputState Sample(float timeStep) = 0;

    /// Return to the initial state (used between maneuvers).
    virtual void Reset() {}
};

/// Keyboard and mouse.
class LocalInputSource : public InputSource
{
    URHO3D_OBJECT(LocalInputSource, InputSource);

public:
    explicit LocalInputSource(Context* context);

    InputState Sample(float timeStep) override;
    void Reset() override;

private:
    void HandleMouseMove(StringHash eventType, VariantMap& eventData);

    float pendingYaw_{};
    float pendingPitch_{};
    bool enabled_{true};

public:
    /// Disable while a menu or the debug overlay owns the input.
    void SetEnabled(bool enabled) { enabled_ = enabled; }
    bool IsEnabled() const { return enabled_; }
};

/// One timed phase of a scripted maneuver.
struct InputPhase
{
    /// How long the phase lasts, in seconds.
    float duration_{};
    /// The intent held during the phase.
    InputState state_{};
};

/// Replays a fixed list of phases. This is how the metrics harness and the automated tests drive
/// the player, and why their results are comparable between runs.
class ScriptedInputSource : public InputSource
{
    URHO3D_OBJECT(ScriptedInputSource, InputSource);

public:
    explicit ScriptedInputSource(Context* context) : InputSource(context) {}

    /// Replace the script and start from the beginning.
    void SetPhases(const ea::vector<InputPhase>& phases);
    void Reset() override;

    InputState Sample(float timeStep) override;

    /// True once every phase has been consumed.
    bool IsFinished() const;
    /// Total scripted duration, in seconds.
    float GetTotalDuration() const;

private:
    ea::vector<InputPhase> phases_;
    unsigned phaseIndex_{};
    float phaseTime_{};
};

}
