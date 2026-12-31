//
// Owns and synchronizes all gameplay HUD overlays: PlayerHud, DebugOverlay, EnemyHealthBars,
// HudMessages, and Minimap. Keeps presentation wiring out of Game.cpp.
//
#pragma once

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Core/Object.h>
#include <Urho3D/Math/Vector3.h>

#include "Ui/Minimap.h"

namespace Urho3D
{
class Camera;
class Scene;
class Viewport;
}

namespace Nr
{

using namespace Urho3D;

class DebugOverlay;
class EnemyHealthBars;
class Health;
class HudMessages;
class PerfMonitor;
class PlayerController;
class PlayerHud;
class Progression;
class RepairPack;
class Structure;
class WaveDirector;
class WeaponHolder;
struct LevelDesc;

struct HudFrameInput
{
    Scene* scene_{};
    Viewport* viewport_{};
    const LevelDesc* level_{};
    ea::string title_;
    const PlayerController* player_{};
    const Health* health_{};
    const WeaponHolder* holder_{};
    const RepairPack* repair_{};
    const Structure* generator_{};
    const ea::vector<WeakPtr<Structure>>* transmissionStations_{};
    const Progression* progression_{};
    const WaveDirector* waves_{};
    PerfMonitor* perf_{};

    Vector3 eyePosition_;
    Vector3 eyeDirection_{Vector3::FORWARD};
    float healBeaconCooldown_{};
    bool recallActive_{};
    float recallTimer_{};
    float recallCooldown_{};
    bool anyZoomed_{};
    bool playerDown_{};
    float respawnTimer_{};
    bool forceMinimap_{};
};

class HudPresenter : public Object
{
    URHO3D_OBJECT(HudPresenter, Object);

public:
    explicit HudPresenter(Context* context);

    void SetDebugMode(bool debug);
    bool IsDebugMode() const { return hudDebug_; }
    void ToggleDebugMode();

    /// Build all HUD widgets for a loaded level (skipped when `floatingCamera` is true).
    void CreateForLevel(Scene* scene, const LevelDesc& level, bool floatingCamera);
    void Release();

    void UpdateEffects(float timeStep, bool hideVignette);
    void UpdateMessages(float timeStep);
    void RefreshFrame(float timeStep, const HudFrameInput& input);

    void Alert(const ea::string& text);
    void SetPrompt(const ea::string& text);
    void SetBanner(const ea::string& text);
    void TriggerHitmarker(bool killed);
    void TriggerDamageFlash(float damageAmount, float maxHealth);

    void TogglePerfOverlay(Scene* scene, PerfMonitor& perf);

    Minimap* GetMinimap() const { return minimap_.Get(); }

private:
    void ApplyHudMode();
    void UpdateEnemyBars(const HudFrameInput& input);
    void UpdateMinimap(const HudFrameInput& input);

    SharedPtr<DebugOverlay> overlay_;
    SharedPtr<PlayerHud> playerHud_;
    SharedPtr<EnemyHealthBars> enemyBars_;
    SharedPtr<HudMessages> messages_;
    SharedPtr<Minimap> minimap_;

    ea::vector<EnemyMinimapDot> minimapEnemyDots_;
    bool hudDebug_{};
};

}
