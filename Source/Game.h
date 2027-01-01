//
// Top-level application shell: owns the scene lifecycle, menus, viewport, player lifecycle,
// field abilities, and orchestrates MissionSession, InteractionController, HudPresenter,
// and PerfMonitor.
//
#pragma once

#include <EASTL/string.h>

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Core/Object.h>
#include <Urho3D/Graphics/Viewport.h>
#include <Urho3D/Math/Vector3.h>
#include <Urho3D/Scene/Scene.h>

#include "Core/Tuning.h"
#include "World/LevelDesc.h"

namespace Urho3D
{
class Node;
}

namespace Nr
{

using namespace Urho3D;

class BotInputSource;
class Health;
class HudPresenter;
class InputSource;
class InteractionController;
class MaterialLibrary;
class Menu;
class MetricsRunner;
class MissionSession;
class MovementLab;
class MovementTuner;
class PerfMonitor;
class PlayerController;
class Progression;
class RepairPack;
class ScriptedInputSource;
class SoundManager;
class WeaponHolder;
class WeaponViewModel;

struct Loadout;
enum class ArmorClass;

/// How this run of the game should behave. Filled in from the command line.
struct GameOptions
{
    ea::string level_{"Levels/_dev_sandbox.json"};
    bool headless_{};
    /// When set, replay the movement maneuvers, write a JSON report here and quit.
    ea::string metricsPath_;
    /// When set, render a few frames, save a PNG here and quit.
    ea::string screenshotPath_;
    int screenshotFrames_{90};
    /// Extra fixed physics steps per frame. Metrics runs use this to replay a minute of simulation
    /// in a couple of seconds instead of a minute of wall clock.
    int fastForward_{};
    /// Override the level spawn. The screenshot mode uses it to look at a specific place.
    Vector3 spawnOverride_;
    float spawnYawOverride_{};
    bool hasSpawnOverride_{};
    /// Open the station menu as soon as a station is in view, without needing a key press.
    bool debugMenu_{};
    /// Climb into a turret as soon as one is in reach, without needing a key press.
    bool debugTurret_{};
    /// Fire a Laser Rifle shot shortly after spawn (for beam tracer screenshots).
    bool debugLaser_{};
    /// Start in the floating third-person camera rather than at the character's eyes.
    bool thirdPerson_{};
    /// Record per-frame movement telemetry here. Empty means no recording.
    ea::string telemetryPath_;
    /// Stop recording after this many seconds. Zero records until the game exits.
    float telemetrySeconds_{};

    /// Level-inspection camera for map screenshots.
    bool hasFloatingCamera_{};
    Vector3 floatingCameraPosition_;
    Vector3 floatingCameraTarget_;
    float floatingCameraFov_{78.0f};
    /// When positive, the floating camera is orthographic with this size in metres (a plan view).
    float floatingCameraOrthoSize_{};

    /// Start with the minimap held open, for screenshots.
    bool minimap_{};
    /// Start with the tuning readout instead of the player HUD (see --hud).
    bool hudDebug_{};
    /// Quit after this many seconds of play. Zero means run until something else ends it.
    float runSeconds_{};
    /// Start on the main menu instead of loading a level.
    bool startInMenu_{};
    /// Drive the player with a simple defender bot for automated combat/balance testing.
    bool bot_{};
    /// Disable distance fog in the loaded scene (for full-map overview screenshots).
    bool noFog_{false};
    /// Optional saved movement tuning JSON preset (for example Cache/movement_tuning.json).
    ea::string tuningPath_;
};

class Game : public Object
{
    URHO3D_OBJECT(Game, Object);

public:
    Game(Context* context, const GameOptions& options);

    /// Build subsystems and start. Safe to call once, after the engine has started.
    void Start();

private:
    void StartLevel(const ea::string& levelPath);
    void ReleaseLevel();
    void ShowMainMenu();
    void TogglePause();
    void SetPaused(bool paused);
    void CreateMenuViewport();
    void SetMouseCaptured(bool captured);

    void LoadLevel();
    void CreatePlayer();
    void CreateFloatingCamera();
    void CreateViewport();
    void CreateOverlay();

    /// Advance one gameplay tick (shared by normal frames and --bot --fast-forward).
    /// Returns false if the run ended (e.g. --run-seconds reached) and called Quit().
    bool StepSimulation(float timeStep, bool logPlayerHit);

    void InstallStartingLoadout();
    void ApplyLoadout(const Loadout& loadout);
    void ReapplySuitBonuses();

    void UpdateCombat();
    void FireTestShot(const Vector3& direction);
    void UpdateAbilities(float timeStep, bool tookDamage);
    void CheckAutoBank();
    bool DropCarriedLootAt(const Vector3& position);
    bool IsOnFootZoomed() const;
    void UpdateFovKick(float timeStep);

    void UpdateRespawn(float timeStep);
    void RespawnPlayer();
    void ResetToSpawn();
    void CancelRecall();
    void TeleportQA();

    void GetEye(Vector3& position, Vector3& direction) const;
    void Alert(const ea::string& text);
    void LogBotSummary(const char* outcome);

    void ToggleThirdPerson();
    void CreateBody();
    void Quit();

    void HandleBeginFrame(StringHash eventType, VariantMap& eventData);
    void HandleUpdate(StringHash eventType, VariantMap& eventData);
    void HandlePhysicsPreStep(StringHash eventType, VariantMap& eventData);
    void HandlePhysicsPostStep(StringHash eventType, VariantMap& eventData);
    void HandleKeyDown(StringHash eventType, VariantMap& eventData);
    void HandleHealthDestroyed(StringHash eventType, VariantMap& eventData);
    void HandleTargetHit(StringHash eventType, VariantMap& eventData);
    void HandleCreditPickedUp(StringHash eventType, VariantMap& eventData);
    void HandleCarriedLootEvent(StringHash eventType, VariantMap& eventData);
    void HandleEndFrame(StringHash eventType, VariantMap& eventData);

    GameOptions options_;

    SharedPtr<Scene> scene_;
    SharedPtr<MaterialLibrary> materials_;
    SharedPtr<SoundManager> soundManager_;
    SharedPtr<Progression> progression_;
    SharedPtr<PerfMonitor> perf_;
    SharedPtr<HudPresenter> hud_;
    SharedPtr<InteractionController> interactions_;
    SharedPtr<MissionSession> mission_;
    SharedPtr<MovementLab> movementLab_;
    SharedPtr<MovementTuner> movementTuner_;
    SharedPtr<MetricsRunner> metrics_;
    SharedPtr<Menu> menuScreen_;

    SharedPtr<InputSource> input_;
    SharedPtr<ScriptedInputSource> scriptedInput_;
    SharedPtr<BotInputSource> botInput_;

    SharedPtr<Scene> menuScene_;
    SharedPtr<Node> menuCameraNode_;
    SharedPtr<Viewport> viewport_;
    SharedPtr<Node> floatingCameraNode_;
    SharedPtr<Node> bodyNode_;

    WeakPtr<PlayerController> player_;
    WeakPtr<Health> health_;
    WeakPtr<WeaponHolder> holder_;
    WeakPtr<WeaponViewModel> viewModel_;
    WeakPtr<RepairPack> repair_;

    LevelDesc level_;
    ea::string title_;
    ArmorClass armor_;

    bool thirdPerson_{};
    bool zoomToggled_{};
    float runTime_{};
    bool playerDown_{};
    float respawnTimer_{};
    float healBeaconCooldown_{};
    bool recallActive_{};
    float recallTimer_{};
    float recallCooldown_{};
    int botPlayerDeaths_{};
    float lastHealthSeen_{-1.0f};

    bool previousWeaponSwitch_{};
    bool previousCycleTurret_{};
    bool previousHealBeacon_{};
    bool previousRecall_{};
    bool paused_{};

    bool viewportCreated_{};
    bool overlayCreated_{};
    bool debugLaserFired_{};
    int qaTeleportIndex_{};
    bool metricsStarted_{};
    bool metricsReported_{};
    unsigned frameCount_{};
    bool screenshotTaken_{};
};

}
