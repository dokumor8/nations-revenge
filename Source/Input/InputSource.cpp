#include "Input/InputSource.h"

#include <Urho3D/Input/Input.h>
#include <Urho3D/Input/InputEvents.h>

namespace Nr
{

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

InputState LocalInputSource::Sample(float timeStep)
{
    InputState state;

    if (!enabled_)
    {
        pendingYaw_ = 0.0f;
        pendingPitch_ = 0.0f;
        return state;
    }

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
    // Jump moves off the space bar, which now belongs to skiing.
    state.ski_ = input->GetKeyDown(KEY_SPACE);
    state.jetpack_ = input->GetMouseButtonDown(MOUSEB_RIGHT);
    state.jump_ = input->GetKeyDown(KEY_LCTRL) || input->GetKeyDown(KEY_RCTRL);
    return state;
}

void LocalInputSource::Reset()
{
    pendingYaw_ = 0.0f;
    pendingPitch_ = 0.0f;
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

InputState ScriptedInputSource::Sample(float timeStep)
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
