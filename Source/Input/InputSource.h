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

    /// Combat. fire_ is a hold; the others are actions, so whoever reads them edge-detects.
    bool fire_{};
    bool weaponSwitch_{};
    /// Use whatever is under the player's feet: a loadout station, later a door or a terminal.
    bool use_{};
    /// Run the repair pack. An action, not a hold.
    bool repair_{};
    /// Base defense & field actions (edge-detected by consumers, matching weaponSwitch_ / use_).
    bool healBeacon_{};     ///< G: deploy Healing Beacon
    bool cycleTurret_{};    ///< T: cycle unlocked Auto-Turret kit
    bool dismantle_{};      ///< X: dismantle looked-at friendly Auto-Turret
    bool recall_{};         ///< B: channel Base Recall
    bool zoom_{};           ///< Left Shift: hold-to-zoom optics
};

/// Produces an InputState every fixed step.
class InputSource : public Object
{
    URHO3D_OBJECT(InputSource, Object);

public:
    explicit InputSource(Context* context) : Object(context) {}

    /// Called once per fixed step. May return an empty state when nothing is pressed.
    InputState Sample(float timeStep);

    /// The state handed out by the most recent Sample(), for systems that need intent without being
    /// the one that samples it. Movement owns sampling — it runs on the fixed step, where the look
    /// deltas belong — and combat reads this rather than sampling a second time: a mouse delta can
    /// only be consumed once, so a second sampler would silently steal every other frame of aim.
    const InputState& GetLastState() const { return lastState_; }

    /// Switch the source off while something else owns the player, such as a menu.
    ///
    /// A disabled source hands out an empty state, so movement, the trigger, the jetpack and ski are
    /// all neutral without every consumer having to know that a screen is up. Switched back on it
    /// behaves exactly as before, which is the promise a menu has to keep.
    void SetEnabled(bool enabled);
    bool IsEnabled() const { return enabled_; }

    /// Return to the initial state (used between maneuvers).
    virtual void Reset() {}

protected:
    /// The actual sampling, implemented by each concrete source.
    virtual InputState SampleImpl(float timeStep) = 0;

    /// Drop the cached state, so that a reader cannot see intent from before a reset.
    void ClearLastState() { lastState_ = InputState{}; }

    bool enabled_{true};

private:
    InputState lastState_;
};

/// Keyboard and mouse.
class LocalInputSource : public InputSource
{
    URHO3D_OBJECT(LocalInputSource, InputSource);

public:
    explicit LocalInputSource(Context* context);

    InputState SampleImpl(float timeStep) override;
    void Reset() override;

private:
    void HandleMouseMove(StringHash eventType, VariantMap& eventData);

    float pendingYaw_{};
    float pendingPitch_{};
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

    InputState SampleImpl(float timeStep) override;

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
