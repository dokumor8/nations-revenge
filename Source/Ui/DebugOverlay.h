//
// On-screen readout of exactly the numbers the movement model is tuned against.
//
#pragma once

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Core/Object.h>

namespace Urho3D
{
class Text;
class UIElement;
}

namespace Nr
{

using namespace Urho3D;

class PlayerController;
class WeaponHolder;
class Health;
class RepairPack;
class Structure;

class DebugOverlay : public Object
{
    URHO3D_OBJECT(DebugOverlay, Object);

public:
    explicit DebugOverlay(Context* context);
    ~DebugOverlay() override;

    /// Create the UI elements. Must not be called in headless mode.
    void Start();

    void Toggle();
    void SetVisible(bool visible);
    bool IsVisible() const { return visible_; }

    /// The aiming reference is independent of the debug panel: turning the numbers off should not
    /// leave the player without a crosshair.
    void SetCrosshairVisible(bool visible);
    bool IsCrosshairVisible() const { return crosshairVisible_; }

    /// Refresh the readout. Called once per frame. The combat half is optional so that a movement-only
    /// run (the metrics harness) can ask for the same overlay without inventing a holder.
    void Refresh(const PlayerController& player, const ea::string& title, float timeStep,
        const WeaponHolder* holder = nullptr, const Health* health = nullptr,
        const Structure* generator = nullptr, const RepairPack* repair = nullptr);

private:
    SharedPtr<UIElement> panel_;
    SharedPtr<Text> text_;
    SharedPtr<Text> crosshair_;
    bool visible_{true};
    bool crosshairVisible_{true};
};

/// printf-style formatting into an ea::string. Cheaper to read than a pile of ToString calls.
ea::string Format(const char* format, ...);

}
