//
// In-game live movement parameter tuner (toggled with F4).
//
// Operates without uncapturing the mouse or pausing simulation: adjust gravity, jetpack thrust,
// air control, ski friction, and ground braking with arrow keys while actively skiing/flying, and
// save/reload presets to Cache/movement_tuning.json.
//
#pragma once

#include <EASTL/string.h>

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Core/Object.h>

#include "Movement/MovementParams.h"

namespace Urho3D
{
class BorderImage;
class Text;
}

namespace Nr
{

using namespace Urho3D;

class PlayerController;

class MovementTuner : public Object
{
    URHO3D_OBJECT(MovementTuner, Object);

public:
    static constexpr const char* DefaultSavePath = "Cache/movement_tuning.json";

    explicit MovementTuner(Context* context);
    ~MovementTuner() override;

    /// Create the UI panel (skipped in headless mode).
    void Start();
    void Release();

    void SetVisible(bool visible);
    void Toggle() { SetVisible(!visible_); }
    bool IsVisible() const { return visible_; }

    /// Handle tuning hotkeys while visible. Returns true if the key was consumed.
    bool HandleKeyDown(int key, PlayerController* player, ea::string& outAlert);

    /// Refresh live text readout (speed, net lift, parameter list).
    void Refresh(const PlayerController* player, float timeStep);

private:
    void RebuildText(const PlayerController* player);

    SharedPtr<BorderImage> panel_;
    SharedPtr<Text> text_;
    SharedPtr<BorderImage> tooltipPanel_;
    SharedPtr<Text> tooltipText_;
    unsigned selectedIndex_{0};
    bool visible_{false};
    float statusTimer_{0.0f};
    ea::string statusLine_;
};

}
