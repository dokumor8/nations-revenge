//
// Orchestration: the scene, the level, the player, and the modes the game can run in.
//
#pragma once

#include <chrono>

#include <EASTL/vector.h>

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Core/Object.h>
#include <Urho3D/Graphics/Viewport.h>
#include <Urho3D/Input/Input.h>
#include <Urho3D/Math/Vector3.h>
#include <Urho3D/Scene/Scene.h>

#include "Core/Tuning.h"
#include "Ui/Minimap.h"
#include "World/LevelDesc.h"

namespace Urho3D
{
class Node;
}

namespace Nr
{

using namespace Urho3D;

class AutoTurret;
class BotInputSource;
class DebugOverlay;
class Enemy;
class Health;
class HudMessages;
class InputSource;
class LaunchPad;
class MaterialLibrary;
class Menu;
class MetricsRunner;
class Minimap;
class Outpost;
class PlayerController;
class PlayerHud;
class Progression;
class EnemyHealthBars;
class RepairPack;
class ScriptedInputSource;
class SoundManager;
class StationMenu;
class Structure;
class Turret;
class WaveDirector;
class WeaponHolder;
class WeaponViewModel;

// Named but not included: Loadout.h needs LogicComponent in scope before it, and Game.h is included
// before that (see the note on include order in Game.cpp), so the two types this header only passes
// around are declared here and defined in Game.cpp.
struct Loadout;
struct PerfStats;
struct StationCandidate;
/// The armour classes. A scoped enum has a fixed underlying type, so this is a complete declaration.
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
    /// Open the station menu as soon as a station is in view, without needing a key press. Headless
    /// runs cannot inject input and the menu is otherwise impossible to look at from a script, which
    /// is how its layout shipped broken once already.
    bool debugMenu_{};
    /// Climb into a turret as soon as one is in reach, without needing a key press. The mirror of
    /// debugMenu_ for the emplacements.
    bool debugTurret_{};
    /// Fire a Laser Rifle shot shortly after spawn (for beam tracer screenshots).
    bool debugLaser_{};
    /// Record per-frame movement telemetry here. Empty means no recording.
    /// Start in the floating camera rather than at the character's eyes.
    bool thirdPerson_{};
    ea::string telemetryPath_;
    /// Stop recording after this many seconds. Zero records until the game exits.
    float telemetrySeconds_{};

    /// A camera that exists only to look at a level, for map work: it sits at this position, aims at
    /// this point, and is used for the viewport instead of the player's eyes. The screenshot mode is
    /// the intended user; a player's eye cannot show a whole base in one image.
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

    /// Quit after this many seconds of play. Zero means run until something else ends it. A bounded
    /// run is what makes a headless smoke test a plain command instead of `timeout` and a kill.
    float runSeconds_{};

    /// Start on the main menu instead of loading a level. Set when no level was named on the command
    /// line: naming one goes straight there, which is what makes testing a level a one-liner.
    bool startInMenu_{};

    /// Drive the player with a simple defender bot for automated combat/balance testing.
    bool bot_{};

    /// Disable distance fog in the loaded scene (for full-map overview screenshots).
    bool noFog_{false};

};

class Game : public Object
{
    URHO3D_OBJECT(Game, Object);

public:
    Game(Context* context, const GameOptions& options);

    /// Build the scene and start. Safe to call once, after the engine has started.
    void Start();

private:
    /// Drop whatever level is loaded and go to the named one. The one path into a level, whether it
    /// was named on the command line or chosen from the menu.
    void StartLevel(const ea::string& levelPath);
    /// Tear down the current level, leaving the game with no scene. The menus and the material
    /// library survive it; everything built from the level does not.
    void ReleaseLevel();
    /// The screen shown when nothing is loaded: pick a level, or leave.
    void ShowMainMenu();
    /// ESC in a level. Opens the pause screen, or closes it and resumes.
    void TogglePause();
    void SetPaused(bool paused);
    /// A backdrop and a camera, so there is something for the UI to be drawn over before a level
    /// exists. Without a viewport the engine draws no UI at all, so the main menu needs one.
    void CreateMenuViewport();

    /// Give the mouse to the game (captured, invisible) or back to the desktop (free, visible).
    /// Mode and visibility are separate flags in this engine and visibility starts off, so a screen
    /// that only sets MM_FREE leaves the player with no cursor and no way to click a button.
    void SetMouseCaptured(bool captured);

    void LoadLevel();
    void CreatePlayer();
    /// The level-inspection camera, when the options asked for one.
    void CreateFloatingCamera();
    void CreateViewport();
    void CreateOverlay();
    /// Build the level's gun emplacements, perimeter auto-turret sockets, launch pads, outposts, and stronghold.
    void CreateTurrets();
    void CreateAutoTurretSockets();
    void CreateLaunchPads();
    void CreateTransmissionStations();
    void CreateOutposts();
    void CreateStronghold();
    void UpdateTransmissionGrid(const ea::string& justDestroyedName = ea::string());
    /// True when `position` is inside the Home Base banking compound (or within 20 m of spawn on dev maps).
    bool IsInBankingZone(const Vector3& position) const;
    void CheckAutoBank();
    /// Drop carried loot on the ground if outside the banking zone; returns true if a drop spawned.
    bool DropCarriedLootAt(const Vector3& position);
    bool IsOnFootZoomed() const;
    /// Show exactly one of the two HUDs: the player's bars (release) or the tuning readout (debug).
    void ApplyHudMode();

    /// What the player starts with, before any station is visited.
    void InstallStartingLoadout();
    /// Aim, trigger and the one-shot combat keys, once per frame.
    void UpdateCombat();
    /// Fire one scripted shot, requested by a combat maneuver in the metrics harness.
    void FireTestShot(const Vector3& direction);
    /// Unified E interaction and prompt arbitration across LoadoutStation, Turret, AutoTurret,
    /// LaunchPad, and WeaponDrop.
    void UpdateInteractions(float timeStep);
    /// Field abilities: T (cycle turret kit), G (deploy Healing Beacon), B (Recall channel).
    void UpdateAbilities(float timeStep, bool tookDamage);
    /// Speed-based FOV kick (78 deg resting -> 92 deg at 56+ m/s).
    void UpdateFovKick(float timeStep);
    /// Reapply passive suit module bonuses (energy/regen/max HP) after loadout change or unlock.
    void ReapplySuitBonuses();
    /// Sync minimap waypoint markers from Outposts & Stronghold state.
    void RefreshMinimapMarkers();
    bool IsStrongholdCleared() const;
    void CheckStrongholdVictory();
    void TeleportQA();
    /// Health bars over enemies that were hit recently or are under the crosshair.
    void UpdateEnemyBars();
    void MountTurret(Turret* turret);
    void DismountTurret();
    /// The countdown after a death. Runs the clock and puts the player back at the spawn.
    void UpdateRespawn(float timeStep);
    void RespawnPlayer();
    /// The base alerts: enemies entering the courtyard or the hall, and the generator's health.
    void UpdateAlerts(float timeStep);
    /// Push an alert to the HUD, or to the log when there is no HUD.
    void Alert(const ea::string& text);
    /// Which alert ring a world position is in: 0 outside, 1 the courtyard, 2 the hall.
    int ZoneOf(const Vector3& position) const;
    /// Every station the player is standing in, as the menu wants them.
    void CollectStationCandidates(ea::vector<StationCandidate>& candidates);
    /// Where the player is looking from, and at what. The camera is the eye whenever it exists.
    void GetEye(Vector3& position, Vector3& direction) const;
    /// Put a loadout on the player. The one place weapons, armour and health are written together.
    void ApplyLoadout(const Loadout& loadout);
    /// Opening a station: ammo tops up at once, health is queued as healing cap.
    void StationResupply();

    void HandleBeginFrame(StringHash eventType, VariantMap& eventData);
    void HandleUpdate(StringHash eventType, VariantMap& eventData);
    void HandlePhysicsPreStep(StringHash eventType, VariantMap& eventData);
    void HandlePhysicsPostStep(StringHash eventType, VariantMap& eventData);
    void HandleKeyDown(StringHash eventType, VariantMap& eventData);
    /// Death: the player goes down, and the respawn countdown starts. See RespawnPlayer.
    void HandleHealthDestroyed(StringHash eventType, VariantMap& eventData);
    void HandleTargetHit(StringHash eventType, VariantMap& eventData);
    void HandleCreditPickedUp(StringHash eventType, VariantMap& eventData);
    void HandleCarriedLootEvent(StringHash eventType, VariantMap& eventData);
    void HandleEndFrame(StringHash eventType, VariantMap& eventData);

    void ResetPerfStats();
    void RefreshPerfSceneCounts();
    PerfStats ComputePerfSnapshot() const;
    void LogPerfSummary();

    void ResetToSpawn();

    /// The mission's two endings. Each is set once; both stop the waves.
    void WinMission();
    void LoseMission();
    /// Print a concise combat/balance summary for --bot runs.
    void LogBotSummary(const char* outcome);

    /// Start recording movement telemetry. Called from --telemetry and from the record key.
    /// Switch the camera between the character's eyes and floating behind it.
    void ToggleThirdPerson();
    void CreateBody();

    void StartTelemetry(const ea::string& path, float seconds);
    void StopTelemetry();
    void SampleTelemetry(float timeStep);
    void Quit();

    GameOptions options_;

    SharedPtr<Scene> scene_;
    SharedPtr<MaterialLibrary> materials_;
    SharedPtr<SoundManager> soundManager_;
    SharedPtr<Progression> progression_;
    /// The visible capsule shown in third person. Built on first use and hidden otherwise.
    SharedPtr<Node> bodyNode_;
    /// The level-inspection camera, when one was asked for. Null in a normal run.
    SharedPtr<Node> floatingCameraNode_;
    bool thirdPerson_{};
    SharedPtr<InputSource> input_;
    SharedPtr<ScriptedInputSource> scriptedInput_;
    SharedPtr<BotInputSource> botInput_;
    SharedPtr<DebugOverlay> overlay_;
    /// The player-facing HUD: health and jetpack fuel bars. Shown instead of the debug readout.
    SharedPtr<PlayerHud> playerHud_;
    /// Health bars floating above enemies. Shown in both HUD modes: it is battlefield information.
    SharedPtr<EnemyHealthBars> enemyBars_;
    /// True while the tuning readout is the one on screen.
    bool hudDebug_{};
    SharedPtr<StationMenu> menu_;
    SharedPtr<MetricsRunner> metrics_;
    SharedPtr<WaveDirector> waves_;
    SharedPtr<HudMessages> messages_;
    SharedPtr<Minimap> minimap_;
    /// The main and pause screens. Separate from the station menu, which is a loadout screen.
    SharedPtr<Menu> menuScreen_;
    /// A camera and a backdrop to draw the menu over, before any level has been loaded.
    SharedPtr<Scene> menuScene_;
    SharedPtr<Node> menuCameraNode_;
    /// The level's viewport. Its camera is swapped when the player climbs into a turret.
    SharedPtr<Viewport> viewport_;

    PlayerController* player_{};
    Health* health_{};
    WeaponHolder* holder_{};
    WeakPtr<WeaponViewModel> viewModel_;
    /// The player's support ability.
    RepairPack* repair_{};
    /// The critical structure the mission is about.
    Structure* generator_{};
    /// Enemy Stronghold Core & Boss (when level_.hasStronghold_).
    WeakPtr<Structure> strongholdCore_;
    WeakPtr<Node> strongholdBeaconNode_;
    WeakPtr<Enemy> boss_;
    bool strongholdCoreDead_{};
    bool bossDead_{};
    /// Outer Transmission Stations forming the base defense triangle with the Generator.
    struct TransmissionNodeEntry
    {
        WeakPtr<Structure> structure_;
        bool destroyedAnnounced_{false};
    };
    ea::vector<TransmissionNodeEntry> transmissionNodes_;
    /// The level's gun emplacements, and the one the player is sitting in.
    ea::vector<Turret*> turrets_;
    ea::vector<AutoTurret*> autoTurrets_;
    ea::vector<LaunchPad*> launchPads_;
    Turret* mountedTurret_{};
    /// Zoom state while mounted, and how long the mouse button has disagreed with it.
    bool turretZoomed_{};
    bool zoomToggled_{};
    float zoomHold_{};
    /// Seconds of play so far, for the --run-seconds bound.
    float runTime_{};
    /// True while the player is down and waiting out the respawn timer.
    bool playerDown_{};
    float respawnTimer_{};
    /// Deployable Healing Beacon and Base Recall channel state.
    float healBeaconCooldown_{};
    bool recallActive_{};
    float recallTimer_{};
    float recallCooldown_{};
    /// Bot run telemetry counters.
    int botPlayerDeaths_{};
    int botEnemyKills_{};
    /// Health at the end of the last frame, for one log line per hit.
    float lastHealthSeen_{-1.0f};
    LevelDesc level_;
    ea::string title_;

    /// How the run ended. Playing until one of the two endings fires.
    enum class MissionState
    {
        Playing,
        Won,
        Lost,
    };
    MissionState mission_{MissionState::Playing};

    /// Alert pacing: a group walking in together should produce one line, not six.
    float courtyardAlertTimer_{};
    float baseAlertTimer_{};
    /// The lowest generator threshold announced so far, so each 20% is announced once, downward only.
    int lastGeneratorThreshold_{100};

    /// The armour class the player is wearing.
    ArmorClass armor_;

    /// Edge detection for the action keys: holding swap or use is one action, not one per frame.
    bool previousWeaponSwitch_{};
    bool previousUse_{};
    bool previousCycleTurret_{};
    bool previousHealBeacon_{};
    bool previousRecall_{};
    /// True while the menu owns the mouse and the input source, so the switch happens exactly once.
    bool menuOwnsInput_{};
    /// True while the pause screen is up: the scene stops updating, so nothing in the world moves.
    bool paused_{};

    bool viewportCreated_{};
    bool overlayCreated_{};
    bool debugMenuOpened_{};
    bool debugLaserFired_{};
    int qaTeleportIndex_{};
    ea::vector<ea::string> telemetryRows_;
    ea::string telemetryPath_;
    float telemetryElapsed_{};
    float telemetryLimit_{};
    bool telemetryActive_{};
    bool telemetryQuitsWhenDone_{};
    bool metricsStarted_{};
    bool metricsReported_{};
    unsigned frameCount_{};
    bool screenshotTaken_{};

    static constexpr unsigned PerfSampleCapacity = 240;
    std::chrono::steady_clock::time_point frameStartTime_{};
    std::chrono::steady_clock::time_point physStepStartTime_{};
    bool hasFrameStart_{};
    bool hasPhysStart_{};
    float frameSamples_[PerfSampleCapacity]{};
    unsigned frameSampleHead_{};
    unsigned frameSampleCount_{};
    float physSamples_[PerfSampleCapacity]{};
    unsigned physSampleHead_{};
    unsigned physSampleCount_{};
    unsigned totalFrames_{};
    double frameTimeSumMs_{};
    float maxFrameMs_{};
    unsigned physStepCount_{};
    double physTimeSumMs_{};
    float maxPhysMs_{};
    float perfCountsTimer_{};
    unsigned cachedNodeCount_{};
    unsigned cachedEnemyCount_{};
    unsigned cachedProjectileCount_{};
    unsigned cachedPickupCount_{};
    ea::vector<Node*> perfScanNodes_;
    ea::vector<Node*> outpostScanBuf_;
    ea::vector<Node*> enemyScanBuf_;
    ea::vector<WeakPtr<Node>> cachedWeaponDrops_;
    float weaponDropScanTimer_{0.0f};
    ea::vector<EnemyMinimapDot> minimapEnemyDots_;
    bool perfLogged_{};
};

}
