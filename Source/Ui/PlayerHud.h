//
// The player's own status, always on screen: hit points and jetpack fuel (bottom left), the two
// carried weapons with their ammo (bottom right), plus progression, wave countdown, outpost
// capture, and respawn indicators.
//
// The bars are read without looking away from the middle of the screen, so they are bars first and
// numbers second: a bar is read in a glance while moving, the number is there when the exact value
// matters. The weapon list names the active gun brighter than the other one.
//
// Healing is gradual (see Health::AddHealing), so the health bar draws both the health the player
// has and the health the pending healing cap will restore, as a dimmer segment behind the fill.
//
#pragma once

#include <EASTL/string.h>
#include <EASTL/vector.h>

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

class Health;
class WeaponHolder;

/// Snapshot of progression, wave, outpost capture, and respawn state displayed on the HUD.
struct HudProgressionState
{
    int credits_{0};
    int bankedCredits_{0};
    int carriedCredits_{0};
    int carriedBlueprints_{0};
    ea::string turretKitName_{"Pulse"};
    int unlockedBlueprints_{1};
    int totalBlueprints_{8};
    bool healingBeaconUnlocked_{false};
    float healingBeaconCooldown_{0.0f};

    bool recallActive_{false};
    float recallProgress_{0.0f};
    float recallRemaining_{0.0f};
    float recallCooldown_{0.0f};
    bool zoomed_{false};

    struct TxStatus
    {
        ea::string name_;
        float fraction_{1.0f};
        bool alive_{true};
    };
    bool hasGenerator_{false};
    float generatorFraction_{1.0f};
    ea::vector<TxStatus> transmissionStations_;

    bool captureVisible_{false};
    bool captureInZone_{false};
    float captureProgress_{0.0f};
    bool captureContested_{false};
    bool captureLosing_{false};
    int captureDefenders_{0};
    ea::string captureOutpostName_;

    bool playerDown_{false};
    float respawnRemaining_{0.0f};
    float spawnProtectionRemaining_{0.0f};

    int currentWave_{0};
    int totalWaves_{0};
    int liveEnemies_{0};
    float nextWaveSeconds_{0.0f};
    bool waveInProgress_{false};
    bool doomWaveActive_{false};

    bool showProgression_{true};
};

class PlayerHud : public Object
{
    URHO3D_OBJECT(PlayerHud, Object);

public:
    explicit PlayerHud(Context* context);
    ~PlayerHud() override;

    /// Create the UI elements. Must not be called headless; a no-op without a UI subsystem.
    void Start();

    void SetVisible(bool visible);
    bool IsVisible() const { return visible_; }

    /// Update the progression / wave / capture snapshot shown alongside the vitals.
    void SetProgressionState(const HudProgressionState& state);

    /// Refresh the bars for this frame. Called every frame; a null health means zero, not "unknown",
    /// so a run without a player still has a well-defined HUD.
    void Refresh(const Health* health, float fuelFraction, const WeaponHolder* holder,
        const HudProgressionState* progression = nullptr);

    /// Trigger a crimson edge vignette flash scaled by incoming damage.
    void TriggerDamageFlash(float damageAmount, float maxHealth = 200.0f);
    /// Advance transient HUD effects (damage vignette decay).
    void UpdateEffects(float timeStep, bool hideVignette = false);

private:
    void RefreshProgression();

    SharedPtr<UIElement> root_;
    SharedPtr<BorderImage> healthTrack_;
    /// The part of the bar the pending healing cap will fill in, drawn behind the current health.
    SharedPtr<BorderImage> healthPending_;
    SharedPtr<BorderImage> healthFill_;
    SharedPtr<Text> healthText_;
    SharedPtr<BorderImage> fuelTrack_;
    SharedPtr<BorderImage> fuelFill_;

    SharedPtr<UIElement> progRoot_;
    SharedPtr<Text> creditsText_;
    SharedPtr<Text> abilitiesText_;
    SharedPtr<Text> spawnShieldText_;

    SharedPtr<Text> waveText_;
    SharedPtr<Text> baseStatusText_;
    SharedPtr<Text> zoomText_;

    SharedPtr<UIElement> captureRoot_;
    SharedPtr<BorderImage> captureTrack_;
    SharedPtr<BorderImage> captureFill_;
    SharedPtr<Text> captureText_;

    SharedPtr<UIElement> recallRoot_;
    SharedPtr<BorderImage> recallTrack_;
    SharedPtr<BorderImage> recallFill_;
    SharedPtr<Text> recallText_;

    SharedPtr<Text> respawnText_;

    SharedPtr<UIElement> weaponRoot_;
    SharedPtr<Text> weaponText_[2];
    SharedPtr<BorderImage> weaponMark_[2];

    SharedPtr<BorderImage> damageVignette_;
    SharedPtr<Texture2D> damageVignetteTexture_;
    float damageFlash_{0.0f};

    HudProgressionState progression_;
    bool hasProgression_{false};
    bool visible_{true};
};

}
