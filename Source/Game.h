//
// Orchestration: the scene, the level, the player, and the modes the game can run in.
//
#pragma once

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Core/Object.h>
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

class DebugOverlay;
class Health;
class InputSource;
class MaterialLibrary;
class MetricsRunner;
class PlayerController;
class ScriptedInputSource;
class WeaponHolder;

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
    JetpackModel jetpackModel_{Tuning::DefaultJetpackModel};
};

class Game : public Object
{
    URHO3D_OBJECT(Game, Object);

public:
    Game(Context* context, const GameOptions& options);

    /// Build the scene and start. Safe to call once, after the engine has started.
    void Start();

private:
    void LoadLevel();
    void CreatePlayer();
    void CreateViewport();
    void CreateOverlay();

    /// What the player starts with, before any station is visited.
    void InstallStartingLoadout();
    /// Aim, trigger and the one-shot combat keys, once per frame.
    void UpdateCombat();
    /// Take the loadout of whatever station the player is standing in, on the use key.
    void UseLoadoutStation();

    void HandleUpdate(StringHash eventType, VariantMap& eventData);
    void HandlePhysicsPreStep(StringHash eventType, VariantMap& eventData);
    void HandleKeyDown(StringHash eventType, VariantMap& eventData);
    void HandleEndFrame(StringHash eventType, VariantMap& eventData);

    void ResetToSpawn();
    void Quit();

    GameOptions options_;

    SharedPtr<Scene> scene_;
    SharedPtr<MaterialLibrary> materials_;
    SharedPtr<InputSource> input_;
    SharedPtr<ScriptedInputSource> scriptedInput_;
    SharedPtr<DebugOverlay> overlay_;
    SharedPtr<MetricsRunner> metrics_;

    PlayerController* player_{};
    Health* health_{};
    WeaponHolder* holder_{};
    LevelDesc level_;
    ea::string title_;

    /// Edge detection for the action keys: holding swap or use is one action, not one per frame.
    bool previousWeaponSwitch_{};
    bool previousUse_{};

    bool viewportCreated_{};
    bool overlayCreated_{};
    bool metricsStarted_{};
    bool metricsReported_{};
    unsigned frameCount_{};
    bool screenshotTaken_{};
};

}
