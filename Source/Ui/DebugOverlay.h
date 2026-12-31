//
// On-screen readout of exactly the numbers the movement model is tuned against, plus the
// pixel-exact aiming crosshair and hitmarker.
//
#pragma once

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Core/Object.h>

namespace Urho3D
{
class BorderImage;
class Text;
class Texture2D;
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

struct PerfStats
{
    float fps_{};
    float avgFrameMs_{};
    float p95FrameMs_{};
    float maxFrameMs_{};
    float avgPhysMs_{};
    float p95PhysMs_{};
    float maxPhysMs_{};
    unsigned nodeCount_{};
    unsigned enemyCount_{};
    unsigned projectileCount_{};
    unsigned pickupCount_{};
};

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
    void SetZoomed(bool zoomed);
    bool IsZoomed() const { return zoomed_; }

    /// Flash the diagonal X hitmarker (white on hit, bright red on kill) for 0.18 s.
    void TriggerHitmarker(bool killed);
    /// Advance transient overlay animations (hitmarker fade).
    void Update(float timeStep);

    /// Refresh the readout. Called once per frame. The combat half is optional so that a movement-only
    /// run (the metrics harness) can ask for the same overlay without inventing a holder.
    void Refresh(const PlayerController& player, const ea::string& title, float timeStep,
        const WeaponHolder* holder = nullptr, const Health* health = nullptr,
        const Structure* generator = nullptr, const RepairPack* repair = nullptr);

    void SetPerfVisible(bool visible);
    bool IsPerfVisible() const { return perfVisible_; }
    void TogglePerfVisible() { SetPerfVisible(!perfVisible_); }
    void UpdatePerf(const PerfStats& stats, bool minimapVisible);

private:
    SharedPtr<UIElement> panel_;
    SharedPtr<Text> text_;
    SharedPtr<BorderImage> perfPanel_;
    SharedPtr<Text> perfText_;
    SharedPtr<BorderImage> crosshair_;
    SharedPtr<Texture2D> crosshairTexture_;
    SharedPtr<BorderImage> hitmarker_;
    SharedPtr<Texture2D> hitmarkerTexture_;
    float hitmarkerTimer_{0.0f};
    bool hitmarkerKill_{false};
    bool visible_{true};
    bool perfVisible_{false};
    bool crosshairVisible_{true};
    bool zoomed_{false};
};

/// printf-style formatting into an ea::string. Cheaper to read than a pile of ToString calls.
ea::string Format(const char* format, ...);

}
