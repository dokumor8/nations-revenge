#include "Input/InputSource.h"

#include <Urho3D/Input/Input.h>
#include <Urho3D/Input/InputEvents.h>

namespace Nr
{

InputState InputSource::Sample(float timeStep)
{
    // A disabled source produces no intent at all, and caches that too: a reader asking for the last
    // state while a menu is up must not see the frame of intent from before it opened.
    lastState_ = enabled_ ? SampleImpl(timeStep) : InputState{};
    return lastState_;
}

void InputSource::SetEnabled(bool enabled)
{
    if (enabled_ == enabled)
        return;

    enabled_ = enabled;

    // Whatever was sampled before the switch is not intent any more.
    ClearLastState();
}

LocalInputSource::LocalInputSource(Context* context)
    : InputSource(context)
{
    SubscribeToEvent(E_MOUSEMOVE, URHO3D_HANDLER(LocalInputSource, HandleMouseMove));
}

void LocalInputSource::HandleMouseMove(StringHash eventType, VariantMap& eventData)
{
    if (!enabled_)
        return;

    // Only accumulate while the cursor is captured, otherwise the player would spin whenever the
    // mouse crosses the window.
    auto* input = GetSubsystem<Input>();
    if (input && !input->IsMouseVisible())
    {
        pendingYaw_ += static_cast<float>(eventData[MouseMove::P_DX].GetInt());
        pendingPitch_ += static_cast<float>(eventData[MouseMove::P_DY].GetInt());
    }
}

InputState LocalInputSource::SampleImpl(float timeStep)
{
    InputState state;

    // Nothing here has to know about being disabled: InputSource::Sample() does not call this at all
    // when the source is off, so the keys are simply not read.
    auto* input = GetSubsystem<Input>();

    if (input->GetKeyDown(KEY_W))
        state.moveForward_ += 1.0f;
    if (input->GetKeyDown(KEY_S))
        state.moveForward_ -= 1.0f;
    if (input->GetKeyDown(KEY_D))
        state.moveRight_ += 1.0f;
    if (input->GetKeyDown(KEY_A))
        state.moveRight_ -= 1.0f;

    state.lookYaw_ = pendingYaw_;
    state.lookPitch_ = pendingPitch_;
    pendingYaw_ = 0.0f;
    pendingPitch_ = 0.0f;

    // Tribes-like bindings: the jetpack is the right mouse button and skiing is the space bar.
    // Ctrl jump binding was removed (no Shift sprint either); InputState::jump_ remains for
    // scripted movement tests (Maneuvers.cpp::jump_still).
    state.ski_ = input->GetKeyDown(KEY_SPACE);
    state.jetpack_ = input->GetMouseButtonDown(MOUSEB_RIGHT);
    state.jump_ = false;

    // Combat. Left mouse fires because the right one is the jetpack and cannot be both. BACKSPACE
    // resets to spawn (see Game::HandleKeyDown). There is no reload key: ammo is finite and a
    // loadout station is the only thing that fills it.
    state.fire_ = input->GetMouseButtonDown(MOUSEB_LEFT);
    state.weaponSwitch_ = input->GetKeyDown(KEY_Q);
    state.use_ = input->GetKeyDown(KEY_E);
    // F runs the repair pack. It is a separate key from use because a station and a wounded
    // generator can be in the same place, and the player should not have to choose.
    state.repair_ = input->GetKeyDown(KEY_F);
    state.healBeacon_ = input->GetKeyDown(KEY_G);
    state.cycleTurret_ = input->GetKeyDown(KEY_T);
    state.dismantle_ = input->GetKeyDown(KEY_X);
    state.recall_ = input->GetKeyDown(KEY_B);
    state.zoom_ = input->GetKeyDown(KEY_LSHIFT);
    return state;
}

void LocalInputSource::Reset()
{
    pendingYaw_ = 0.0f;
    pendingPitch_ = 0.0f;
    // Keys are polled rather than latched, so nothing else needs clearing here; the cached state is
    // dropped so that a reader cannot act on intent from before the reset.
    ClearLastState();
}

void ScriptedInputSource::SetPhases(const ea::vector<InputPhase>& phases)
{
    phases_ = phases;
    Reset();
}

void ScriptedInputSource::Reset()
{
    phaseIndex_ = 0;
    phaseTime_ = 0.0f;
    ClearLastState();
}

bool ScriptedInputSource::IsFinished() const
{
    return phaseIndex_ >= phases_.size();
}

float ScriptedInputSource::GetTotalDuration() const
{
    float total = 0.0f;
    for (const InputPhase& phase : phases_)
        total += phase.duration_;
    return total;
}

InputState ScriptedInputSource::SampleImpl(float timeStep)
{
    if (IsFinished())
        return InputState{};

    const InputPhase& phase = phases_[phaseIndex_];
    const InputState state = phase.state_;

    phaseTime_ += timeStep;
    while (!IsFinished() && phaseTime_ >= phases_[phaseIndex_].duration_)
    {
        phaseTime_ -= phases_[phaseIndex_].duration_;
        ++phaseIndex_;
    }

    return state;
}

}
