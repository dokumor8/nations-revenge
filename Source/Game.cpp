#include "Game.h"

#include <algorithm>

#include <Urho3D/Engine/Engine.h>
#include <Urho3D/Graphics/Camera.h>
#include <Urho3D/Graphics/Graphics.h>
#include <Urho3D/Core/CoreEvents.h>
#include <Urho3D/Graphics/Octree.h>
#include <Urho3D/Graphics/Renderer.h>
#include <Urho3D/Graphics/Zone.h>
#include <Urho3D/Input/Input.h>
#include <Urho3D/Input/InputEvents.h>
#include <Urho3D/IO/File.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Physics/KinematicCharacterController.h>
#include <Urho3D/Physics/CollisionShape.h>
#include <Urho3D/Physics/PhysicsEvents.h>
#include <Urho3D/Physics/PhysicsWorld.h>
#include <Urho3D/Physics/RigidBody.h>
#include <Urho3D/Math/Ray.h>
#include <Urho3D/Graphics/Model.h>
#include <Urho3D/Graphics/StaticModel.h>
#include <Urho3D/Resource/ResourceCache.h>

#include <Urho3D/Resource/Image.h>
#include <Urho3D/Scene/LogicComponent.h>

#include "Audio/SoundManager.h"
#include "Combat/BeamEffect.h"
#include "Combat/CombatTuning.h"
#include "Combat/Health.h"
#include "Combat/Knockback.h"
#include "Combat/RepairPack.h"
#include "Combat/Weapon.h"
#include "Core/CollisionLayers.h"
#include "Core/MaterialLibrary.h"
#include "Input/InputSource.h"
#include "Loadout/Loadout.h"
#include "Movement/PlayerController.h"
#include "Test/BotInput.h"
#include "Test/Maneuvers.h"
#include "Test/MetricsRunner.h"
#include "Ui/DebugOverlay.h"
#include "Ui/EnemyHealthBars.h"
#include "Ui/HudMessages.h"
#include "Ui/Menu.h"
#include "Ui/Minimap.h"
#include "Ui/PlayerHud.h"
#include "Ui/StationMenu.h"
#include "Ui/WeaponViewModel.h"
#include "World/AutoTurret.h"
#include "World/CarriedLootDrop.h"
#include "World/CreditPickup.h"
#include "World/Enemy.h"
#include "World/HealPack.h"
#include "World/HealingBeacon.h"
#include "World/LaunchPad.h"
#include "World/Outpost.h"
#include "World/Progression.h"
#include "World/WeaponDrop.h"
#include "World/Structure.h"
#include "World/WaveDirector.h"
#include "World/Turret.h"

namespace Nr
{

namespace
{

/// Registering the same type twice is an error in the engine's own log, and the level builder
/// registers some of these too, so every registration goes through here.
template <class T>
void EnsureRegistered(Context* context)
{
    if (!context->IsReflected<T>())
        T::RegisterObject(context);
}

/// The levels the menu offers, in the order the design documents them: movement, then combat, then
/// the base. Everything here is a shipped level, so the menu and the command line can never disagree
/// about what exists.
struct LevelChoice
{
    const char* name_;
    const char* path_;
};

const LevelChoice LevelChoices[] = {
    { "Movement Testing", "Levels/_dev_sandbox.json" },
    { "Combat Mechanics", "Levels/_dev_combat.json" },
    { "Base Defense", "Levels/defense_base.json" },
};

void ComputeBufferStats(const float* samples, unsigned count, unsigned capacity,
    float& outAvg, float& outP95, float& outMax)
{
    if (count == 0)
    {
        outAvg = 0.0f;
        outP95 = 0.0f;
        outMax = 0.0f;
        return;
    }

    constexpr unsigned MaxSamples = 240;
    const unsigned n = count < capacity ? (count < MaxSamples ? count : MaxSamples)
                                        : (capacity < MaxSamples ? capacity : MaxSamples);
    float sorted[MaxSamples];
    double sum = 0.0;
    for (unsigned i = 0; i < n; ++i)
    {
        sorted[i] = samples[i];
        sum += static_cast<double>(samples[i]);
    }
    std::sort(sorted, sorted + n);
    const unsigned p95Idx = n > 1
        ? Min(n - 1, static_cast<unsigned>(0.95f * static_cast<float>(n - 1) + 0.5f))
        : 0u;
    outAvg = static_cast<float>(sum / static_cast<double>(n));
    outP95 = sorted[p95Idx];
    outMax = sorted[n - 1];
}

}

Game::Game(Context* context, const GameOptions& options)
    : Object(context)
    , options_(options)
{
}

void Game::Start()
{
    hudDebug_ = options_.hudDebug_;

    // Game components must be registered before the scene is asked to create one; without this
    // CreateComponent logs "unknown component type" and hands back a null pointer.
    PlayerController::RegisterObject(context_);
    EnsureRegistered<Health>(context_);
    EnsureRegistered<KnockbackReceiver>(context_);
    EnsureRegistered<RepairPack>(context_);
    EnsureRegistered<Structure>(context_);
    EnsureRegistered<Enemy>(context_);
    EnsureRegistered<HealPack>(context_);
    EnsureRegistered<WeaponDrop>(context_);
    EnsureRegistered<WeaponHolder>(context_);
    EnsureRegistered<Turret>(context_);
    EnsureRegistered<BeamEffect>(context_);
    EnsureRegistered<WeaponViewModel>(context_);
    EnsureRegistered<AutoTurret>(context_);
    EnsureRegistered<LaunchPad>(context_);
    EnsureRegistered<HealingBeacon>(context_);
    EnsureRegistered<CreditPickup>(context_);
    EnsureRegistered<CarriedLootDrop>(context_);
    EnsureRegistered<Outpost>(context_);

    // Registered as subsystems so scene components (weapons, explosions, beacons, outposts, waves)
    // can resolve materials and audio effects without passing pointers down every factory.
    materials_ = MakeShared<MaterialLibrary>(context_);
    context_->RegisterSubsystem(materials_);

    soundManager_ = MakeShared<SoundManager>(context_);
    context_->RegisterSubsystem(soundManager_);

    progression_ = MakeShared<Progression>(context_);

    // The input source decides how the player is driven: by the keyboard, by a script when the
    // metrics harness is running, or by the simple defender bot (--bot). It outlives a level as well.
    if (!options_.metricsPath_.empty())
    {
        scriptedInput_ = MakeShared<ScriptedInputSource>(context_);
        input_ = scriptedInput_;
    }
    else if (options_.bot_)
    {
        botInput_ = MakeShared<BotInputSource>(context_);
        input_ = botInput_;
    }
    else
    {
        input_ = MakeShared<LocalInputSource>(context_);
    }

    // The menus are one object in every mode, headless included: they are state machines first and
    // screens second, and the screens are built with the rest of the HUD once there is a viewport.
    menu_ = MakeShared<StationMenu>(context_);
    if (menu_)
    {
        menu_->SetWeaponUnlockChecker([this](const ea::string& name)
        {
            return progression_ ? progression_->IsWeaponUnlocked(name) : true;
        });
        menu_->Start();
    }
    menuScreen_ = MakeShared<Menu>(context_);
    menuScreen_->Start();

    SubscribeToEvent(E_BEGINFRAME, URHO3D_HANDLER(Game, HandleBeginFrame));
    SubscribeToEvent(E_UPDATE, URHO3D_HANDLER(Game, HandleUpdate));
    SubscribeToEvent(E_KEYDOWN, URHO3D_HANDLER(Game, HandleKeyDown));
    SubscribeToEvent(E_HEALTH_DESTROYED, URHO3D_HANDLER(Game, HandleHealthDestroyed));
    SubscribeToEvent(E_TARGET_HIT, URHO3D_HANDLER(Game, HandleTargetHit));
    SubscribeToEvent(E_CREDIT_PICKED_UP, URHO3D_HANDLER(Game, HandleCreditPickedUp));
    SubscribeToEvent(E_CARRIED_LOOT_EVENT, URHO3D_HANDLER(Game, HandleCarriedLootEvent));
    SubscribeToEvent(E_ENDFRAME, URHO3D_HANDLER(Game, HandleEndFrame));

    // With a level named on the command line the game goes straight into it, which is what makes
    // testing a level a one-liner. With nothing named it opens on the menu and waits to be told.
    if (options_.startInMenu_)
        ShowMainMenu();
    else
        StartLevel(options_.level_);
}

void Game::StartLevel(const ea::string& levelPath)
{
    ReleaseLevel();
    options_.level_ = levelPath;

    if (menuScreen_)
        menuScreen_->Hide();
    SetPaused(false);

    scene_ = MakeShared<Scene>(context_);
    // The Octree is what the renderer queries for visible drawables.
    scene_->CreateComponent<Octree>();
    PhysicsWorld* physics = scene_->CreateComponent<PhysicsWorld>();
    // Deterministic positions. With interpolation on, the node's transform is a smoothed value
    // between physics steps, which makes measuring the player's velocity from it impossible.
    physics->SetInterpolation(false);

    if (progression_)
        progression_->Reset();

    LoadLevel();
    if (!scene_ || title_.empty())
        return;

    CreatePlayer();
    if (input_)
        player_->SetInputSource(input_);

    CreateTurrets();
    CreateAutoTurretSockets();
    CreateLaunchPads();
    CreateTransmissionStations();
    CreateOutposts();
    CreateStronghold();

    // The generator is the mission's critical structure. Looked up once, by the flag that marks it,
    // rather than by a name in the level file that could be edited out from under this.
    ea::vector<Node*> structures;
    scene_->GetChildrenWithComponent(structures, Structure::GetTypeStatic(), true);
    for (Node* node : structures)
    {
        auto* structure = node->GetComponent<Structure>();
        if (structure && structure->IsCritical())
            generator_ = structure;
    }
    if (!generator_)
        URHO3D_LOGWARNING("Level has no critical structure: there is nothing to lose");

    // Waves. The routes come from the level's roads, so an enemy walks the same valleys the player
    // can see, and each route ends inside the hall by the generator.
    if (generator_ && !level_.waves_.waves_.empty())
    {
        const WaveSchedule& waveSchedule = level_.waves_;
        waves_ = MakeShared<WaveDirector>(context_);
        waves_->Setup(scene_, generator_->GetNode(),
            BuildEnemyPaths(level_, waveSchedule.spawnDistance_), waveSchedule);
        waves_->SetDoomWaveEnabled(level_.hasStronghold_, level_.doomWaveDelay_);
        waves_->onWaveStarted = [this](const ea::string& directions, int wave, int total)
        {
            Alert(Format("Assault drop-squads %d/%d — %s", wave, total, directions.c_str()));
        };
        waves_->onDoomWave = [this]()
        {
            Alert("DOOM WAVE — THE BOSS MARCHES ON YOUR BASE!");
        };
        // Legacy levels win on wave clear; Stronghold levels win when StrongholdCore + Boss fall.
        if (!level_.hasStronghold_)
            waves_->onCompleted = [this]() { WinMission(); };
    }

    // A level-inspection camera, when one was asked for. Built before the viewport first exists, so
    // the very first frame already looks through it rather than at the player.
    if (options_.hasFloatingCamera_)
        CreateFloatingCamera();

    if (!options_.metricsPath_.empty())
    {
        metrics_ = MakeShared<MetricsRunner>(context_);
        const ea::string header = Format("%s | level %s", level_.name_.c_str(), options_.level_.c_str());
        metrics_->Setup(player_, scriptedInput_, BuildSandboxManeuvers(), options_.metricsPath_, header);
        URHO3D_LOGINFO("Metrics mode: {} maneuvers will be replayed", BuildSandboxManeuvers().size());
    }

    SubscribeToEvent(physics, E_PHYSICSPRESTEP,
        URHO3D_HANDLER(Game, HandlePhysicsPreStep));
    SubscribeToEvent(physics, E_PHYSICSPOSTSTEP,
        URHO3D_HANDLER(Game, HandlePhysicsPostStep));
    ResetPerfStats();

    if (options_.thirdPerson_)
        ToggleThirdPerson();

    if (!options_.telemetryPath_.empty())
        StartTelemetry(options_.telemetryPath_, options_.telemetrySeconds_);

    // Everything drawn for the level is rebuilt against the new scene.
    viewportCreated_ = false;
    overlayCreated_ = false;
    debugMenuOpened_ = false;
    debugLaserFired_ = false;
    qaTeleportIndex_ = 0;
    mission_ = MissionState::Playing;
    courtyardAlertTimer_ = 0.0f;
    baseAlertTimer_ = 0.0f;
    lastGeneratorThreshold_ = 100;
    mountedTurret_ = nullptr;
    turretZoomed_ = false;
    zoomToggled_ = false;
    zoomHold_ = 0.0f;
    runTime_ = 0.0f;
    playerDown_ = false;
    respawnTimer_ = 0.0f;
    healBeaconCooldown_ = 0.0f;
    recallActive_ = false;
    recallTimer_ = 0.0f;
    recallCooldown_ = 0.0f;
    previousCycleTurret_ = false;
    previousHealBeacon_ = false;
    previousRecall_ = false;
    botPlayerDeaths_ = 0;
    botEnemyKills_ = 0;

    if (botInput_)
    {
        const Vector3 baseCenter = level_.hasBaseZone_
            ? level_.baseZone_.centre_
            : (generator_ ? generator_->GetNode()->GetWorldPosition() : Vector3::ZERO);
        botInput_->Bind(scene_, player_, holder_, health_, repair_, generator_, baseCenter,
            progression_.Get());
    }

    SetMouseCaptured(true);

    URHO3D_LOGINFO("Game started: {} (headless {})", title_.c_str(), options_.headless_);
}

void Game::SetMouseCaptured(bool captured)
{
    auto* input = GetSubsystem<Input>();
    if (!input || options_.headless_)
        return;

    if (captured)
        input->SetMouseMode(MM_RELATIVE);
    else
    {
        // Both, and in this order: MM_FREE only asks for a free cursor, it does not make one appear.
        // Visibility starts off and is what the UI reads before it will hover or click anything.
        input->SetMouseMode(MM_FREE);
        input->SetMouseVisible(true);
    }
}

void Game::ReleaseLevel()
{
    if (telemetryActive_)
        StopTelemetry();

    if (soundManager_)
        soundManager_->StopLoops();

    metrics_.Reset();
    waves_.Reset();
    messages_.Reset();
    minimap_.Reset();
    overlay_.Reset();
    playerHud_.Reset();
    enemyBars_.Reset();
    if (menu_)
        menu_->Close();

    player_ = nullptr;
    health_ = nullptr;
    holder_ = nullptr;
    viewModel_.Reset();
    repair_ = nullptr;
    generator_ = nullptr;
    strongholdCore_.Reset();
    strongholdBeaconNode_.Reset();
    boss_.Reset();
    strongholdCoreDead_ = false;
    bossDead_ = false;
    turrets_.clear();
    autoTurrets_.clear();
    launchPads_.clear();
    cachedWeaponDrops_.clear();
    weaponDropScanTimer_ = 0.0f;
    AutoTurret::SetGridRateMultiplier(1.0f);
    transmissionNodes_.clear();
    mountedTurret_ = nullptr;
    turretZoomed_ = false;
    zoomToggled_ = false;
    playerDown_ = false;
    respawnTimer_ = 0.0f;
    healBeaconCooldown_ = 0.0f;
    recallActive_ = false;
    recallTimer_ = 0.0f;
    recallCooldown_ = 0.0f;
    lastHealthSeen_ = -1.0f;

    menuOwnsInput_ = false;
    previousWeaponSwitch_ = false;
    previousUse_ = false;
    previousCycleTurret_ = false;
    previousHealBeacon_ = false;
    previousRecall_ = false;
    debugLaserFired_ = false;

    floatingCameraNode_.Reset();
    bodyNode_.Reset();
    thirdPerson_ = false;
    scene_.Reset();

    viewportCreated_ = false;
    overlayCreated_ = false;
    frameCount_ = 0;

    if (auto* renderer = GetSubsystem<Renderer>())
        renderer->SetViewport(0, nullptr);

    if (input_)
        input_->SetEnabled(true);
}

void Game::ShowMainMenu()
{
    if (!menuScreen_)
        return;

    ea::vector<Menu::Item> items;
    for (const LevelChoice& choice : LevelChoices)
    {
        items.push_back(Menu::Item{ choice.name_,
            [this, path = ea::string(choice.path_)]() { StartLevel(path); }, true });
    }
    items.push_back(Menu::Item{ "Quit", [this]() { Quit(); }, true });

    // The menu needs something to be drawn over: the engine draws no UI at all without a viewport,
    // and no level is loaded yet.
    CreateMenuViewport();

    menuScreen_->Show("NATIONS REVENGE", "Choose a level", items);

    SetMouseCaptured(false);
    if (input_)
        input_->SetEnabled(false);
    SetPaused(true);
}

void Game::TogglePause()
{
    if (!menuScreen_ || !scene_)
        return;

    if (menuScreen_->IsOpen())
    {
        menuScreen_->Hide();
        SetPaused(false);
        SetMouseCaptured(true);
        if (input_)
            input_->SetEnabled(true);
        return;
    }

    ea::vector<Menu::Item> items;
    items.push_back(Menu::Item{ "Resume", [this]() { TogglePause(); }, true });
    items.push_back(Menu::Item{ "Restart Level", [this]() { StartLevel(options_.level_); }, true });
    items.push_back(Menu::Item{ "Main Menu", [this]() { ReleaseLevel(); ShowMainMenu(); }, true });
    items.push_back(Menu::Item{ "Quit", [this]() { Quit(); }, true });

    menuScreen_->Show(title_, "Paused", items);

    SetMouseCaptured(false);
    if (input_)
        input_->SetEnabled(false);
    SetPaused(true);
}

void Game::SetPaused(bool paused)
{
    paused_ = paused;
    if (scene_)
        scene_->SetUpdateEnabled(!paused);
    if (soundManager_)
        soundManager_->SetPaused(paused);
}

void Game::CreateMenuViewport()
{
    auto* renderer = GetSubsystem<Renderer>();
    if (!renderer || options_.headless_)
        return;

    if (!menuScene_)
    {
        menuScene_ = MakeShared<Scene>(context_);
        menuCameraNode_ = menuScene_->CreateChild("MenuCamera");
        menuCameraNode_->SetPosition(Vector3(0.0f, 0.0f, -10.0f));
        auto* camera = menuCameraNode_->CreateComponent<Camera>();
        camera->SetFarClip(64.0f);
        camera->SetFov(60.0f);

        // A backdrop rather than a view of anything: dense fog in a dark zone, so the screen behind
        // the menu is a deliberate colour instead of whatever the device clears to.
        Node* zoneNode = menuScene_->CreateChild("Zone");
        auto* zone = zoneNode->CreateComponent<Zone>();
        zone->SetBoundingBox(BoundingBox(-100.0f, 100.0f));
        zone->SetAmbientColor(Color(0.05f, 0.06f, 0.09f));
        zone->SetFogColor(Color(0.05f, 0.06f, 0.09f));
        zone->SetFogStart(1.0f);
        zone->SetFogEnd(2.0f);
    }

    renderer->SetViewport(0, MakeShared<Viewport>(context_, menuScene_,
        menuCameraNode_->GetComponent<Camera>()));
    viewportCreated_ = true;
}

void Game::LoadLevel()
{
    if (!level_.Load(context_, options_.level_))
    {
        URHO3D_LOGERROR("Could not load level '{}'", options_.level_.c_str());
        Quit();
        return;
    }

    BuildLevel(context_, scene_, level_, *materials_);
    if (options_.noFog_ && scene_)
    {
        if (Node* zoneNode = scene_->GetChild("Zone", false))
        {
            if (auto* zone = zoneNode->GetComponent<Zone>())
            {
                zone->SetFogStart(100000.0f);
                zone->SetFogEnd(200000.0f);
                zone->SetHeightFog(false);
            }
        }
    }
    title_ = level_.name_;
}

void Game::CreatePlayer()
{
    Node* node = scene_->CreateChild("Player");
    const Vector3 spawn = options_.hasSpawnOverride_ ? options_.spawnOverride_ : level_.spawnPosition_;
    const float spawnYaw = options_.hasSpawnOverride_ ? options_.spawnYawOverride_ : level_.spawnYaw_;
    node->SetPosition(spawn);

    // The controller must exist before the PlayerController looks for it, because Start() order is
    // not something to rely on.
    node->CreateComponent<KinematicCharacterController>();
    player_ = node->CreateComponent<PlayerController>();
    player_->WarpTo(spawn, spawnYaw);

    // A kinematic body for everything that asks the physics world where the player is: the character
    // controller is a ghost object the engine's raycasts and blasts cannot see, so without this the
    // player is invisible to enemy fire. Kinematic, so it adds no collision response of its own.
    auto* body = node->CreateComponent<RigidBody>();
    body->SetKinematic(true);
    body->SetCollisionLayerAndMask(Layer::Player, Layer::World | Layer::Enemy | Layer::Projectile);
    auto* hitShape = node->CreateComponent<CollisionShape>();
    hitShape->SetCapsule(Tuning::PlayerDiameter, Tuning::PlayerHeight,
        Vector3(0.0f, Tuning::PlayerHeight * 0.5f, 0.0f));

    // Hit points and weapons live on the same node as the movement controller: everything about the
    // player is one node, which is what lets a shot find the player by walking up from what it hit.
    health_ = node->CreateComponent<Health>();
    health_->SetMax(200.0f, true);

    holder_ = node->CreateComponent<WeaponHolder>();
    // Shots hit the world and enemies. The player's own layer is deliberately not in the mask, so the
    // shooter can never shoot themselves whatever the camera is doing.
    holder_->SetHitMask(Layer::World | Layer::Enemy);

    // Explosions move the player without damaging them (the shot mask above excludes the player
    // layer). The movement model drains this every fixed step. The node origin is the feet, so the
    // blast is aimed half a capsule up: a disc on the ground under the player then reads as "below
    // me" and lifts rather than shoving sideways.
    auto* knockback = node->CreateComponent<KnockbackReceiver>();
    knockback->SetCentreOffset(Vector3(0.0f, Tuning::PlayerHeight * 0.5f, 0.0f));
    knockback->SetBodyRadius(Tuning::PlayerDiameter * 0.5f);

    // The repair pack is always carried; unlike the weapons it is not part of a loadout.
    repair_ = node->CreateComponent<RepairPack>();

    InstallStartingLoadout();
    if (health_)
        health_->SetMax(health_->GetMax(), true);
}

void Game::InstallStartingLoadout()
{
    if (!holder_)
        return;

    Loadout loadout;
    if (!Loadout::FromPreset(CombatTuning::DefaultLoadoutPreset, loadout))
        return;

    // A level that names an unknown preset leaves the player holding what they spawned with rather
    // than nothing, which is why this is the only place a failed preset is survivable.
    ApplyLoadout(loadout);

    URHO3D_LOGINFO("Spawn loadout: {} ({})", CombatTuning::DefaultLoadoutPreset,
        loadout.primary_.name_.c_str());
}

void Game::UpdateCombat()
{
    if (!holder_ || !player_ || !input_)
        return;

    // While a turret is manned the player's own weapons are stowed and the station prompt is not
    // offered: the use key belongs to the turret. The edge detection still advances, so leaving a
    // turret does not read the same press twice.
    if (mountedTurret_)
    {
        holder_->SetTriggerHeld(false);
        const InputState& state = input_->GetLastState();
        previousWeaponSwitch_ = state.weaponSwitch_;
        return;
    }

    // Aim through the camera rather than from the controller's yaw and pitch: the camera is what the
    // player is looking through, and if the two ever disagree the shot must follow what they saw. The
    // station prompt uses the same eye for the same reason.
    Vector3 eyePosition;
    Vector3 eyeDirection;
    GetEye(eyePosition, eyeDirection);
    holder_->SetAim(eyePosition, eyeDirection);

    // The movement controller owns sampling (see InputSource::GetLastState), so combat reads the
    // frame of intent it produced instead of taking a second bite at the same mouse deltas.
    const InputState& input = input_->GetLastState();
    holder_->SetTriggerHeld(input.fire_);
    if (repair_)
        repair_->SetRequested(input.repair_);

    // Edge-triggered: swap is an action, so a held key is one action rather than 60 a second.
    if (input.weaponSwitch_ && !previousWeaponSwitch_)
        holder_->SelectSlot(1u - holder_->GetActiveSlot());
    previousWeaponSwitch_ = input.weaponSwitch_;

    // A metrics combat maneuver's scripted shot. Fired here, on the update path, for the same reason
    // the real trigger is: creating a projectile belongs in the frame, not in Bullet's own tick.
    Vector3 testDirection;
    if (metrics_ && metrics_->TakePendingTestShot(testDirection))
        FireTestShot(testDirection);
}

void Game::FireTestShot(const Vector3& direction)
{
    if (!holder_ || !player_)
        return;

    Weapon* weapon = holder_->GetWeapon(holder_->GetActiveSlot());
    if (!weapon)
    {
        URHO3D_LOGWARNING("[metrics] test shot asked for with an empty weapon slot");
        return;
    }

    WeaponContext context;
    context.origin_ = player_->GetPosition() + Vector3(0.0f, Tuning::PlayerEyeHeight, 0.0f);
    context.direction_ = direction;
    context.hitMask_ = Layer::World | Layer::Enemy;
    context.owner_ = player_->GetNode();

    URHO3D_LOGINFO("[metrics] test shot: {} dir=({:.2f},{:.2f},{:.2f})", weapon->GetName().c_str(),
        direction.x_, direction.y_, direction.z_);
    weapon->TryFire(context);
}

void Game::UpdateInteractions(float timeStep)
{
    if (!input_ || !player_)
        return;

    const InputState& state = input_->GetLastState();
    const bool usePressed = state.use_ && !previousUse_;
    previousUse_ = state.use_;

    // 1. Mounted in a manned turret: E dismounts, look & zoom drive the turret.
    if (mountedTurret_)
    {
        if (messages_)
            messages_->SetPrompt("");

        mountedTurret_->SetLook(player_->GetYaw(), player_->GetPitch());
        mountedTurret_->SetTrigger(state.fire_ || options_.debugTurret_);

        if (state.jetpack_ != turretZoomed_)
        {
            zoomHold_ += timeStep;
            if (zoomHold_ >= Tuning::TurretZoomDebounce)
            {
                turretZoomed_ = state.jetpack_;
                mountedTurret_->SetZoom(turretZoomed_);
                zoomHold_ = 0.0f;
            }
        }
        else
        {
            zoomHold_ = 0.0f;
        }

        if (usePressed)
            DismountTurret();
        return;
    }

    // 2. Player down: no interactions allowed.
    if (playerDown_)
    {
        if (messages_)
            messages_->SetPrompt("");
        return;
    }

    // 3. Station menu open (human mode): refresh live health/weapons and handle close/apply.
    if (menu_ && !options_.bot_ && menu_->IsOpen())
    {
        if (messages_)
            messages_->SetPrompt("");
        menu_->Refresh(holder_, health_, armor_);
    }
    else
    {
        weaponDropScanTimer_ = Max(0.0f, weaponDropScanTimer_ - timeStep);
        if (scene_)
        {
            if (usePressed || weaponDropScanTimer_ <= 0.0f)
            {
                weaponDropScanTimer_ = 0.10f;
                cachedWeaponDrops_.clear();
                ea::vector<Node*> dropNodes;
                scene_->GetChildrenWithComponent(dropNodes, WeaponDrop::GetTypeStatic(), true);
                for (Node* node : dropNodes)
                    cachedWeaponDrops_.push_back(WeakPtr<Node>(node));
            }
            for (const WeakPtr<Node>& weakNode : cachedWeaponDrops_)
            {
                Node* node = weakNode.Get();
                auto* drop = node ? node->GetComponent<WeaponDrop>() : nullptr;
                if (!drop)
                    continue;
                ea::string refillMsg;
                if (drop->TryAutoRefill(player_->GetNode(), refillMsg) && !refillMsg.empty())
                    Alert(refillMsg);
            }
        }

        Vector3 eyePosition;
        Vector3 eyeDirection;
        GetEye(eyePosition, eyeDirection);

        // Priority A: LoadoutStation
        bool handledStation = false;
        if (menu_)
        {
            ea::vector<StationCandidate> candidates;
            CollectStationCandidates(candidates);

            if (options_.bot_)
            {
                for (const StationCandidate& station : candidates)
                {
                    if (!station.locked_)
                    {
                        if (usePressed)
                            StationResupply();
                        handledStation = true;
                        break;
                    }
                }
            }
            else
            {
                const StationCandidate* prompted = menu_->RefreshPrompt(candidates, eyePosition, eyeDirection);
                if (options_.debugMenu_ && !debugMenuOpened_ && prompted)
                {
                    if (menu_->Open(*prompted, holder_, armor_))
                    {
                        zoomToggled_ = false;
                        StationResupply();
                    }
                    debugMenuOpened_ = true;
                }
                if (prompted)
                {
                    handledStation = true;
                    if (messages_)
                        messages_->SetPrompt("");
                    if (usePressed)
                    {
                        if (menu_->Open(*prompted, holder_, armor_))
                        {
                            zoomToggled_ = false;
                            StationResupply();
                        }
                        else
                            URHO3D_LOGINFO("Station '{}' is offline", prompted->name_.c_str());
                    }
                }
            }
        }

        // Priority B: Manned Turret
        if (!handledStation)
        {
            Turret* lookedTurret = nullptr;
            for (Turret* turret : turrets_)
            {
                if (turret && turret->InReach(eyePosition) && turret->IsLookedAt(eyePosition, eyeDirection))
                {
                    lookedTurret = turret;
                    break;
                }
            }

            if (lookedTurret)
            {
                if (messages_)
                    messages_->SetPrompt("[E] Climb into the turret");
                if ((usePressed || options_.debugTurret_) && player_->IsOnGround())
                    MountTurret(lookedTurret);
            }
            else
            {
                // Priority C: Physical AutoTurretSocket (friendly sockets only)
                AutoTurret* lookedSocket = nullptr;
                for (AutoTurret* socket : autoTurrets_)
                {
                    if (socket && socket->GetFaction() == TurretFaction::Friendly
                        && socket->InReach(eyePosition) && socket->IsLookedAt(eyePosition, eyeDirection))
                    {
                        lookedSocket = socket;
                        break;
                    }
                }

                if (lookedSocket)
                {
                    if (messages_ && progression_)
                        messages_->SetPrompt(lookedSocket->GetPromptText(*progression_));
                    if (usePressed && progression_)
                    {
                        ea::string msg;
                        lookedSocket->TryInteract(*progression_, msg);
                        if (!msg.empty())
                            Alert(msg);
                    }
                }
                else
                {
                    // Priority D: Upgradeable LaunchPad
                    LaunchPad* lookedPad = nullptr;
                    for (LaunchPad* pad : launchPads_)
                    {
                        if (pad && pad->InReach(eyePosition) && pad->IsLookedAt(eyePosition, eyeDirection))
                        {
                            lookedPad = pad;
                            break;
                        }
                    }

                    if (lookedPad)
                    {
                        if (messages_ && progression_)
                            messages_->SetPrompt(lookedPad->GetPromptText(*progression_));
                        if (usePressed && progression_)
                        {
                            ea::string msg;
                            lookedPad->TryInteract(*progression_, msg);
                            if (!msg.empty())
                                Alert(msg);
                        }
                    }
                    else
                    {
                        // Priority E: Dropped Weapon Crate (prefer swappable different-weapon crates over full matching ones)
                        WeaponDrop* bestSwappable = nullptr;
                        float bestSwappableDistSq = M_LARGE_VALUE;
                        WeaponDrop* bestNonFull = nullptr;
                        float bestNonFullDistSq = M_LARGE_VALUE;
                        WeaponDrop* bestFullFallback = nullptr;
                        float bestFullDistSq = M_LARGE_VALUE;
                        for (const WeakPtr<Node>& weakNode : cachedWeaponDrops_)
                        {
                            Node* node = weakNode.Get();
                            auto* drop = node ? node->GetComponent<WeaponDrop>() : nullptr;
                            if (!drop || !drop->InReach(eyePosition) || !drop->IsLookedAt(eyePosition, eyeDirection))
                                continue;

                            bool isMatchingHeld = false;
                            bool isFull = false;
                            if (holder_)
                            {
                                const ea::string& dropName = drop->GetWeapon().name_;
                                for (unsigned slot = 0; slot < 2; ++slot)
                                {
                                    if (Weapon* held = holder_->GetWeapon(slot))
                                    {
                                        if (held->GetName() == dropName)
                                        {
                                            isMatchingHeld = true;
                                            const int maxAmmo = held->GetMaxAmmo();
                                            isFull = (maxAmmo <= 0 || held->GetAmmo() >= maxAmmo);
                                            break;
                                        }
                                    }
                                }
                            }

                            const float distSq = (node->GetWorldPosition() - eyePosition).LengthSquared();
                            if (!isMatchingHeld)
                            {
                                if (distSq < bestSwappableDistSq)
                                {
                                    bestSwappableDistSq = distSq;
                                    bestSwappable = drop;
                                }
                            }
                            else if (!isFull)
                            {
                                if (distSq < bestNonFullDistSq)
                                {
                                    bestNonFullDistSq = distSq;
                                    bestNonFull = drop;
                                }
                            }
                            else if (distSq < bestFullDistSq)
                            {
                                bestFullDistSq = distSq;
                                bestFullFallback = drop;
                            }
                        }

                        WeaponDrop* lookedDrop = bestSwappable ? bestSwappable
                            : (bestNonFull ? bestNonFull : bestFullFallback);

                        if (lookedDrop)
                        {
                            if (messages_)
                                messages_->SetPrompt(lookedDrop->GetPromptText(holder_));
                            if (usePressed)
                            {
                                ea::string msg;
                                lookedDrop->TryInteract(player_->GetNode(), msg);
                                if (!msg.empty())
                                    Alert(msg);
                            }
                        }
                        else if (messages_)
                        {
                            messages_->SetPrompt("");
                        }
                    }
                }
            }
        }
    }

    if (!menu_ || options_.bot_)
        return;

    const bool menuOwnsInput = menu_->IsOpen();
    if (menuOwnsInput == menuOwnsInput_)
        return;

    menuOwnsInput_ = menuOwnsInput;
    if (input_)
        input_->SetEnabled(!menuOwnsInput);
    SetMouseCaptured(!menuOwnsInput);

    if (menuOwnsInput)
    {
        zoomToggled_ = false;
        URHO3D_LOGINFO("Station menu open at '{}'", menu_->GetStationName().c_str());
        return;
    }

    previousUse_ = true;

    Loadout chosen;
    if (menu_->TakeResult(chosen))
        ApplyLoadout(chosen);
    else
        URHO3D_LOGINFO("Station menu closed without a change");
}

bool Game::IsInBankingZone(const Vector3& position) const
{
    if (level_.hasBaseZone_)
    {
        const BaseZoneDesc& zone = level_.baseZone_;
        return Abs(position.x_ - zone.centre_.x_) <= zone.courtyardHalf_.x_
            && Abs(position.z_ - zone.centre_.z_) <= zone.courtyardHalf_.y_
            && position.y_ <= zone.centre_.y_ + 25.0f;
    }
    return (position - level_.spawnPosition_).Length() <= 20.0f;
}

void Game::CheckAutoBank()
{
    if (playerDown_ || !player_ || !progression_ || !progression_->HasCarriedLoot())
        return;
    if (!IsInBankingZone(player_->GetPosition()))
        return;

    int creditsBanked = 0;
    ea::vector<BlueprintId> activatedBps;
    progression_->BankCarried(&creditsBanked, &activatedBps);

    if (!activatedBps.empty())
    {
        ReapplySuitBonuses();
        if (soundManager_)
            soundManager_->Play2D("blueprint_unlock", 0.75f);

        ea::string bpNames;
        for (unsigned i = 0; i < activatedBps.size(); ++i)
        {
            if (i > 0)
                bpNames += ", ";
            bpNames += Progression::GetBlueprintName(activatedBps[i]);
        }
        if (creditsBanked > 0)
            Alert(Format("Home Base: Banked +%d Cr & activated %s!", creditsBanked, bpNames.c_str()));
        else
            Alert(Format("Home Base: Activated %s!", bpNames.c_str()));
    }
    else if (creditsBanked > 0)
    {
        Alert(Format("Home Base: Banked +%d Cr", creditsBanked));
    }
}

bool Game::DropCarriedLootAt(const Vector3& position)
{
    if (!scene_ || !progression_ || !progression_->HasCarriedLoot())
        return false;
    if (IsInBankingZone(position))
        return false;

    ea::vector<CreditBucket> buckets;
    ea::vector<CarriedBlueprint> blueprints;
    progression_->TakeCarriedLoot(buckets, blueprints);
    SpawnCarriedLootDrop(scene_, position, buckets, blueprints, progression_.Get());
    RefreshMinimapMarkers();
    return true;
}

bool Game::IsOnFootZoomed() const
{
    if (playerDown_ || mountedTurret_ != nullptr || (menu_ && menu_->IsOpen()))
        return false;
    const bool holdZoom = input_ && input_->GetLastState().zoom_;
    return holdZoom || zoomToggled_;
}

void Game::UpdateAbilities(float timeStep, bool tookDamage)
{
    healBeaconCooldown_ = Max(0.0f, healBeaconCooldown_ - timeStep);
    recallCooldown_ = Max(0.0f, recallCooldown_ - timeStep);

    if (!input_ || !player_)
        return;

    const InputState& state = input_->GetLastState();
    const bool cyclePressed = state.cycleTurret_ && !previousCycleTurret_;
    const bool beaconPressed = state.healBeacon_ && !previousHealBeacon_;
    const bool recallPressed = state.recall_ && !previousRecall_;
    previousCycleTurret_ = state.cycleTurret_;
    previousHealBeacon_ = state.healBeacon_;
    previousRecall_ = state.recall_;

    const bool blocked = playerDown_ || mountedTurret_ != nullptr || (menu_ && menu_->IsOpen());

    if (recallActive_)
    {
        if (blocked)
        {
            recallActive_ = false;
            recallTimer_ = 0.0f;
            if (soundManager_)
                soundManager_->SetRecallLoop(false);
        }
        else if (tookDamage)
        {
            recallActive_ = false;
            recallTimer_ = 0.0f;
            if (soundManager_)
                soundManager_->SetRecallLoop(false);
            Alert("Recall interrupted by damage!");
        }
        else if (recallPressed)
        {
            recallActive_ = false;
            recallTimer_ = 0.0f;
            if (soundManager_)
                soundManager_->SetRecallLoop(false);
            Alert("Recall cancelled");
        }
        else
        {
            recallTimer_ -= timeStep;
            const float progress = Clamp(1.0f - (recallTimer_ / Tuning::RecallChannelSeconds), 0.0f, 1.0f);
            if (soundManager_)
                soundManager_->SetRecallLoop(true, progress);

            if (recallTimer_ <= 0.0f)
            {
                recallActive_ = false;
                recallTimer_ = 0.0f;
                recallCooldown_ = Tuning::RecallCooldownSeconds;
                if (soundManager_)
                {
                    soundManager_->SetRecallLoop(false);
                    soundManager_->Play2D("recall_complete", 0.85f);
                }

                const Vector3 originPos = player_->GetPosition();
                bool droppedLoot = false;
                if (progression_ && progression_->HasCarriedLoot() && scene_)
                {
                    ea::vector<CreditBucket> buckets;
                    ea::vector<CarriedBlueprint> blueprints;
                    progression_->TakeCarriedLoot(buckets, blueprints);
                    SpawnCarriedLootDrop(scene_, originPos, buckets, blueprints, progression_.Get());
                    droppedLoot = true;
                }

                player_->WarpTo(level_.spawnPosition_, level_.spawnYaw_);
                if (health_)
                    health_->SetSpawnProtection(Tuning::SpawnProtectionSeconds);
                RefreshMinimapMarkers();

                if (droppedLoot)
                    Alert("Recalled to Home Base — carried loot dropped at origin (5:00 to retrieve)!");
                else
                    Alert("Recalled to Home Base!");
            }
        }
    }
    else if (!blocked && recallPressed)
    {
        if (recallCooldown_ > 0.05f)
        {
            Alert(Format("Recall cooling down (%.1fs)", recallCooldown_));
        }
        else
        {
            recallActive_ = true;
            recallTimer_ = Tuning::RecallChannelSeconds;
            if (soundManager_)
                soundManager_->SetRecallLoop(true, 0.0f);
        }
    }

    if (blocked)
        return;

    if (cyclePressed && progression_)
    {
        const TurretKind kind = progression_->CycleSelectedTurret();
        Alert(Format("Turret kit: %s (%d Cr)", Progression::GetTurretName(kind),
            Progression::GetTurretBuildCost(kind)));
    }

    if (beaconPressed && progression_ && scene_)
    {
        const Vector3 forward = Quaternion(player_->GetYaw(), Vector3::UP) * Vector3::FORWARD;
        const Vector3 placePos = player_->GetPosition() + forward * 2.5f;
        ea::string msg;
        HealingBeacon::Deploy(scene_, placePos, *progression_, msg, &healBeaconCooldown_);
        if (!msg.empty())
            Alert(msg);
    }
}

void Game::CreateTurrets()
{
    for (const TurretDesc& desc : level_.turrets_)
    {
        Node* node = scene_->CreateChild("Turret");
        node->SetPosition(desc.position_);

        auto* turret = node->CreateComponent<Turret>();
        if (!turret)
            continue;

        turret->Setup(desc, *materials_);
        turrets_.push_back(turret);
    }

    if (!turrets_.empty())
        URHO3D_LOGINFO("{} gun emplacements ready (E to climb in)", turrets_.size());
}

void Game::CreateAutoTurretSockets()
{
    if (!scene_)
        return;

    for (const TurretSocketDesc& desc : level_.turretSockets_)
    {
        Node* node = CreateAutoTurretSocket(scene_, desc, materials_.Get());
        if (auto* turret = node ? node->GetComponent<AutoTurret>() : nullptr)
            autoTurrets_.push_back(turret);
    }

    if (!autoTurrets_.empty())
        URHO3D_LOGINFO("{} auto-turret sockets ready (E to build/upgrade, T to cycle kit)",
            autoTurrets_.size());
}

void Game::CreateLaunchPads()
{
    if (!scene_)
        return;

    for (const LaunchPadDesc& desc : level_.launchPads_)
    {
        Node* node = CreateLaunchPad(scene_, desc, materials_.Get());
        if (auto* pad = node ? node->GetComponent<LaunchPad>() : nullptr)
            launchPads_.push_back(pad);
    }

    if (!launchPads_.empty())
        URHO3D_LOGINFO("{} launch pads ready (step/ski to launch, E to upgrade)", launchPads_.size());
}

void Game::CreateTransmissionStations()
{
    transmissionNodes_.clear();
    AutoTurret::SetGridRateMultiplier(1.0f);
    if (!scene_ || level_.transmissionStations_.empty())
        return;

    for (const TransmissionStationDesc& tx : level_.transmissionStations_)
    {
        Node* txNode = CreateTransmissionStation(scene_, tx.name_, tx.position_, tx.health_,
            materials_.Get());
        if (auto* st = txNode ? txNode->GetComponent<Structure>() : nullptr)
            transmissionNodes_.push_back(TransmissionNodeEntry{ WeakPtr<Structure>(st), false });
    }

    if (!transmissionNodes_.empty())
        URHO3D_LOGINFO("{} Transmission Stations online", transmissionNodes_.size());
}

void Game::UpdateTransmissionGrid(const ea::string& justDestroyedName)
{
    const Vector3 baseCenter = level_.hasBaseZone_
        ? level_.baseZone_.centre_
        : (generator_ ? generator_->GetNode()->GetWorldPosition() : Vector3::ZERO);

    if (transmissionNodes_.empty())
    {
        AutoTurret::SetGridRateMultiplier(1.0f);
        if (minimap_)
            minimap_->SetRadarLimited(false, baseCenter, 250.0f);
        return;
    }

    int aliveCount = 0;
    for (const TransmissionNodeEntry& entry : transmissionNodes_)
    {
        if (entry.structure_ && entry.structure_->GetHealth() && entry.structure_->GetHealth()->IsAlive())
            ++aliveCount;
    }

    float mult = 1.0f;
    bool radarLimited = false;
    if (aliveCount >= 2)
    {
        mult = 1.0f;
        radarLimited = false;
    }
    else if (aliveCount == 1)
    {
        mult = 0.75f;
        radarLimited = false;
        if (!justDestroyedName.empty())
            Alert(Format("WARNING: %s DESTROYED! Auto-Turret fire rate -25%%!", justDestroyedName.c_str()));
    }
    else
    {
        mult = 0.50f;
        radarLimited = true;
        if (!justDestroyedName.empty())
            Alert("ALL TRANSMISSION STATIONS LOST! Auto-Turrets at 50% & long-range radar offline!");
    }

    AutoTurret::SetGridRateMultiplier(mult);
    if (minimap_)
        minimap_->SetRadarLimited(radarLimited, baseCenter, 250.0f);
}

void Game::CreateOutposts()
{
    if (!scene_)
        return;

    for (int i = 0; i < static_cast<int>(level_.outposts_.size()); ++i)
    {
        const OutpostDesc& desc = level_.outposts_[static_cast<unsigned>(i)];
        Node* node = CreateOutpost(scene_, desc, progression_.Get(), materials_.Get(), i);
        if (auto* outpost = node ? node->GetComponent<Outpost>() : nullptr)
        {
            outpost->onCleared = [this](const ea::string& message, bool blueprintUnlocked)
            {
                if (!message.empty())
                    Alert(message);
                RefreshMinimapMarkers();
                if (blueprintUnlocked)
                    ReapplySuitBonuses();
            };
        }
    }

    if (!level_.outposts_.empty())
        URHO3D_LOGINFO("{} two-layer enemy outposts spawned", level_.outposts_.size());
}

void Game::CreateStronghold()
{
    if (!scene_ || !level_.hasStronghold_)
        return;

    const StrongholdDesc& sh = level_.stronghold_;
    Node* coreNode = CreateStrongholdCore(scene_, sh.name_, sh.corePosition_, sh.coreHealth_,
        materials_.Get());
    strongholdCore_ = coreNode ? coreNode->GetComponent<Structure>() : nullptr;
    strongholdBeaconNode_ = CreateStrongholdBeacon(scene_, sh.corePosition_, materials_.Get());
    strongholdCoreDead_ = false;
    bossDead_ = false;

    // Spawn Dreadnought Boss guarding Stronghold B.
    EnemyDesc bossDesc;
    bossDesc.kind_ = EnemyKind::Boss;
    bossDesc.weapon_ = EnemyWeapon::BossCannon;
    bossDesc.health_ = sh.bossHealth_;
    bossDesc.speed_ = 4.2f;
    bossDesc.sightRange_ = 130.0f;
    bossDesc.guardRange_ = 45.0f;
    bossDesc.heavyPatience_ = 0.5f;
    bossDesc.guardOnly_ = true;

    Node* genNode = generator_ ? generator_->GetNode() : nullptr;
    Node* bossNode = CreateEnemy(scene_, bossDesc, { sh.bossPosition_ }, genNode,
        materials_ ? materials_->Get("boss") : nullptr);
    boss_ = bossNode ? bossNode->GetComponent<Enemy>() : nullptr;

    // Spawn Stronghold garrison defenders around the courtyard.
    auto* physics = scene_->GetComponent<PhysicsWorld>();
    const int count = Max(0, sh.garrisonCount_);
    for (int i = 0; i < count; ++i)
    {
        EnemyDesc ed;
        ed.guardOnly_ = true;
        if (i == count - 1 && count >= 3)
        {
            ed.kind_ = EnemyKind::Heavy;
            ed.weapon_ = EnemyWeapon::HeavyCannon;
            ed.health_ = 360.0f;
            ed.speed_ = 2.6f;
            ed.sightRange_ = 90.0f;
        }
        else if (i % 2 == 1)
        {
            ed.kind_ = EnemyKind::Elite;
            ed.weapon_ = EnemyWeapon::Spinfusor;
            ed.health_ = 100.0f;
            ed.sightRange_ = 140.0f;
        }
        else
        {
            ed.kind_ = EnemyKind::Rookie;
            ed.weapon_ = EnemyWeapon::Chaingun;
            ed.health_ = 65.0f;
            ed.sightRange_ = 95.0f;
        }

        const float angle = (float)i * (2.0f * M_PI / (float)Max(count, 1));
        const float radius = 16.0f + (float)(i % 2) * 10.0f;
        Vector3 pos = sh.bossPosition_ + Vector3(cosf(angle) * radius, 0.0f, sinf(angle) * radius * 0.7f);
        if (physics)
        {
            PhysicsRaycastResult res;
            physics->RaycastSingle(res, Ray(Vector3(pos.x_, 300.0f, pos.z_), Vector3::DOWN), 600.0f, Layer::World);
            if (res.body_)
                pos.y_ = res.position_.y_;
        }
        Material* bodyMat = materials_
            ? materials_->Get(ed.kind_ == EnemyKind::Rookie ? "enemyRookie" : "enemyElite")
            : nullptr;
        CreateEnemy(scene_, ed, { pos }, genNode, bodyMat);
    }

    URHO3D_LOGINFO("Stronghold '{}' ready (Core {:.0f} HP, Boss {:.0f} HP, {} garrison)",
        sh.name_.c_str(), sh.coreHealth_, sh.bossHealth_, count);
}

void Game::MountTurret(Turret* turret)
{
    if (!turret || mountedTurret_ || !player_)
        return;

    recallActive_ = false;
    recallTimer_ = 0.0f;
    if (soundManager_)
        soundManager_->SetRecallLoop(false);
    zoomToggled_ = false;

    mountedTurret_ = turret;
    if (messages_)
        messages_->SetPrompt("");
    player_->SetFrozen(true);
    player_->SetLook(turret->GetYaw(), turret->GetPitch());
    turretZoomed_ = false;
    zoomHold_ = 0.0f;
    if (holder_)
        holder_->SetTriggerHeld(false);

    if (viewport_)
    {
        if (Camera* camera = turret->GetCamera())
            viewport_->SetCamera(camera);
    }

    URHO3D_LOGINFO("Mounted a turret (E to climb out)");
}

void Game::DismountTurret()
{
    if (!mountedTurret_)
        return;

    mountedTurret_->SetTrigger(false);
    mountedTurret_->SetZoom(false);
    mountedTurret_ = nullptr;
    turretZoomed_ = false;
    zoomToggled_ = false;
    zoomHold_ = 0.0f;

    if (player_)
    {
        player_->SetFrozen(playerDown_);

        if (viewport_)
        {
            Node* cameraNode = player_->GetNode()->GetChild("Camera", false);
            if (Camera* camera = cameraNode ? cameraNode->GetComponent<Camera>() : nullptr)
                viewport_->SetCamera(camera);
        }
    }

    URHO3D_LOGINFO("Left the turret");
}

void Game::UpdateEnemyBars()
{
    if (!enemyBars_ || !scene_ || !viewport_)
        return;

    ea::vector<EnemyBarInput> bars;
    Camera* camera = viewport_->GetCamera();
    if (!camera)
    {
        enemyBars_->Refresh(nullptr, bars);
        return;
    }

    // "Looking at an enemy" is the crosshair ray reaching its body first: the same test a shot makes,
    // so what shows a bar is what the gun would hit. Also check if looking at the Generator or
    // an outer Transmission Station (which sits on Layer::Player).
    Enemy* aimed = nullptr;
    Structure* aimedStructure = nullptr;
    if (auto* physics = scene_->GetComponent<PhysicsWorld>())
    {
        Vector3 eyePosition;
        Vector3 eyeDirection;
        GetEye(eyePosition, eyeDirection);
        PhysicsRaycastResult result;
        physics->RaycastSingle(result, Ray(eyePosition, eyeDirection), 300.0f, Layer::World | Layer::Enemy);
        Node* hitNode = result.body_ ? result.body_->GetNode() : nullptr;
        aimed = hitNode ? hitNode->GetComponent<Enemy>() : nullptr;
        Node* cursor = hitNode;
        for (int depth = 0; depth < 3 && cursor && !aimedStructure; ++depth, cursor = cursor->GetParent())
            aimedStructure = cursor->GetComponent<Structure>();

        if (!aimedStructure && !transmissionNodes_.empty())
        {
            PhysicsRaycastResult txResult;
            physics->RaycastSingle(txResult, Ray(eyePosition, eyeDirection), 300.0f, Layer::World | Layer::Player);
            Node* txHit = txResult.body_ ? txResult.body_->GetNode() : nullptr;
            if (txHit && (!player_ || txHit != player_->GetNode()))
            {
                Node* txCursor = txHit;
                for (int depth = 0; depth < 3 && txCursor && !aimedStructure; ++depth, txCursor = txCursor->GetParent())
                {
                    if (auto* st = txCursor->GetComponent<Structure>();
                        st && st->GetRole() == StructureRole::TransmissionStation)
                    {
                        aimedStructure = st;
                    }
                }
            }
        }
    }

    // Push the Generator bar first (index 0) so EnemyHealthBars::MaxBars never drops it under 10x swarmers.
    if (generator_ && generator_->GetHealth() && generator_->GetHealth()->IsAlive())
    {
        const bool generatorAimed = (aimedStructure == generator_);
        if (generatorAimed || generator_->GetDamageFlash() > 0.0f)
        {
            EnemyBarInput genBar;
            genBar.anchor_ = generator_->GetNode()->GetWorldPosition()
                + Vector3(0.0f, generator_->GetBarHeightOffset(), 0.0f);
            genBar.fraction_ = generator_->GetFraction();
            bars.push_back(genBar);
        }
    }

    for (const TransmissionNodeEntry& entry : transmissionNodes_)
    {
        Structure* tx = entry.structure_.Get();
        if (!tx || !tx->GetHealth() || !tx->GetHealth()->IsAlive())
            continue;
        const bool txAimed = (aimedStructure == tx);
        if (txAimed || tx->GetDamageFlash() > 0.0f)
        {
            EnemyBarInput txBar;
            txBar.anchor_ = tx->GetNode()->GetWorldPosition()
                + Vector3(0.0f, tx->GetBarHeightOffset(), 0.0f);
            txBar.fraction_ = tx->GetFraction();
            bars.push_back(txBar);
        }
    }

    ea::vector<Node*> nodes;
    scene_->GetChildrenWithComponent(nodes, Enemy::GetTypeStatic(), true);
    for (Node* node : nodes)
    {
        auto* enemy = node ? node->GetComponent<Enemy>() : nullptr;
        if (!enemy || !enemy->IsAlive())
            continue;
        if (enemy != aimed && enemy->GetDamageFlash() <= 0.0f)
            continue;

        EnemyBarInput input;
        input.anchor_ = node->GetWorldPosition() + Vector3(0.0f, enemy->GetHeight() + 0.35f, 0.0f);
        input.fraction_ = enemy->GetHealthFraction();
        bars.push_back(input);
    }

    enemyBars_->Refresh(camera, bars);
}

void Game::CollectStationCandidates(ea::vector<StationCandidate>& candidates)
{
    candidates.clear();

    // Walked rather than cached: this only runs while the menu is shut, a scan of one scene's nodes is
    // nothing next to a physics step, and a cached list would have to be invalidated with the level.
    ea::vector<Node*> stationNodes;
    scene_->GetChildrenWithComponent(stationNodes, LoadoutStation::GetTypeStatic(), true);

    for (Node* node : stationNodes)
    {
        auto* station = node->GetComponent<LoadoutStation>();
        // The station's own Update has already decided who is standing in it, and the menu adds the
        // other half of the rule — that the player is actually looking at it.
        if (!station || !station->IsPlayerInRange())
            continue;

        StationCandidate candidate;
        candidate.node_ = node;
        candidate.name_ = node->GetName();
        candidate.locked_ = station->IsLocked();
        candidates.push_back(candidate);
    }
}

void Game::GetEye(Vector3& position, Vector3& direction) const
{
    // Mounted: the eye is the turret's, because that is the view on screen.
    if (mountedTurret_)
    {
        position = mountedTurret_->GetEye();
        direction = mountedTurret_->GetDirection();
        return;
    }

    if (!player_)
    {
        position = Vector3::ZERO;
        direction = Vector3::FORWARD;
        return;
    }

    // No camera node yet (the very first frames): the controller's own view is still well defined.
    position = player_->GetPosition() + Vector3(0.0f, Tuning::PlayerEyeHeight, 0.0f);
    direction = Quaternion(player_->GetPitch(), player_->GetYaw(), 0.0f) * Vector3::FORWARD;

    Node* cameraNode = player_->GetNode()->GetChild("Camera", false);
    if (!cameraNode)
        return;

    position = cameraNode->GetWorldPosition();
    direction = cameraNode->GetWorldRotation() * Vector3::FORWARD;
}

void Game::ApplyLoadout(const Loadout& loadout)
{
    if (!holder_)
        return;

    // The same three lines wherever a loadout comes from, the spawn or a station: two slots, and the
    // primary in hand.
    holder_->SetWeapon(0, loadout.primary_);
    holder_->SetWeapon(1, loadout.secondary_);
    holder_->SelectSlot(0);

    armor_ = loadout.armor_;
    const ArmorStats& armorStats = Loadout::GetArmorStats(loadout.armor_);

    if (player_)
    {
        player_->SetArmorStats(armorStats);
        if (progression_)
            player_->SetSuitBonuses(progression_->GetEnergyMultiplier(), progression_->GetRegenMultiplier());
    }
    if (repair_)
        repair_->SetRepairMultiplier(armorStats.repairRateScale_);

    if (viewModel_)
        viewModel_->SetActiveWeapon(loadout.primary_.name_);

    // The ceiling follows the armour + suit module bonus at once; the health itself comes from the
    // healing cap, so a station visit fills the bar over a few seconds rather than in one frame.
    if (health_)
    {
        const float bonusHp = progression_ ? progression_->GetBonusMaxHealth() : 0.0f;
        health_->SetMaxHealth(armorStats.maxHealth_ + bonusHp, false);
        health_->AddHealing(health_->GetMax());
    }

    URHO3D_LOGINFO("Loadout applied: {} primary, {} secondary, {} armour",
        loadout.primary_.name_.c_str(), loadout.secondary_.name_.c_str(),
        armorStats.name_.c_str());
}

void Game::ReapplySuitBonuses()
{
    if (!progression_)
        return;

    const ArmorStats& armorStats = Loadout::GetArmorStats(armor_);
    if (player_)
    {
        player_->SetArmorStats(armorStats);
        player_->SetSuitBonuses(progression_->GetEnergyMultiplier(), progression_->GetRegenMultiplier());
    }
    if (health_)
    {
        const float newMax = armorStats.maxHealth_ + progression_->GetBonusMaxHealth();
        const float gained = Max(0.0f, newMax - health_->GetMax());
        health_->SetMaxHealth(newMax, false);
        if (gained > 0.0f)
            health_->Heal(gained);
    }
}

void Game::UpdateFovKick(float timeStep)
{
    if (options_.headless_ || mountedTurret_ || floatingCameraNode_ || !player_)
        return;

    Node* camNode = player_->GetNode()->GetChild("Camera", false);
    Camera* cam = camNode ? camNode->GetComponent<Camera>() : nullptr;
    if (!cam)
        return;

    const bool zoomed = IsOnFootZoomed();
    const float speed = player_->GetMeasuredHorizontalSpeed();
    const float targetFov = zoomed
        ? Tuning::PlayerZoomFov
        : (78.0f + 14.0f * Clamp((speed - 14.0f) / 42.0f, 0.0f, 1.0f));
    const float lerpRate = zoomed ? 14.0f : 8.0f;
    cam->SetFov(Lerp(cam->GetFov(), targetFov, Clamp(lerpRate * timeStep, 0.0f, 1.0f)));
}

bool Game::IsStrongholdCleared() const
{
    if (!level_.hasStronghold_)
        return false;
    const bool coreDead = strongholdCoreDead_ || !strongholdCore_ || strongholdCore_->IsDestroyed()
        || (strongholdCore_->GetHealth() && !strongholdCore_->GetHealth()->IsAlive());
    const bool bossDead = bossDead_ || !boss_ || !boss_->IsAlive();
    return coreDead && bossDead;
}

void Game::RefreshMinimapMarkers()
{
    if (!minimap_ || !scene_)
        return;
    if (!level_.hasStronghold_ && level_.outposts_.empty() && transmissionNodes_.empty())
        return;

    ea::vector<MinimapMarker> markers = CollectOutpostMinimapMarkers(scene_, level_, IsStrongholdCleared());
    for (const TransmissionNodeEntry& entry : transmissionNodes_)
    {
        Structure* tx = entry.structure_.Get();
        if (!tx || !tx->GetNode())
            continue;
        const bool alive = tx->GetHealth() && tx->GetHealth()->IsAlive();
        MinimapMarker m;
        m.pos_ = tx->GetNode()->GetWorldPosition();
        m.color_ = alive ? Color(0.20f, 0.85f, 1.00f) : Color(0.35f, 0.38f, 0.42f);
        m.label_ = tx->GetNode()->GetName();
        m.tier_ = 2;
        m.cleared_ = !alive;
        markers.push_back(m);
    }
    minimap_->SetMarkers(markers);
}

void Game::CheckStrongholdVictory()
{
    if (!level_.hasStronghold_ || mission_ != MissionState::Playing)
        return;

    if (IsStrongholdCleared())
        WinMission();
}

void Game::TeleportQA()
{
    if (!player_ || !scene_)
        return;

    struct TeleportDest
    {
        ea::string label_;
        Vector3 pos_;
        float yaw_{0.0f};
    };

    ea::vector<TeleportDest> dests;
    for (const OutpostDesc& op : level_.outposts_)
    {
        const Vector3 approach = op.outerPos_ + Vector3(0.0f, 2.0f, -18.0f);
        dests.push_back(TeleportDest{ op.name_ + " (Outer Approach)", approach, 0.0f });
    }
    if (level_.hasStronghold_)
    {
        dests.push_back(TeleportDest{
            level_.stronghold_.name_ + " (South Breach)",
            level_.stronghold_.bossPosition_ + Vector3(0.0f, 2.0f, -65.0f),
            0.0f });
    }
    dests.push_back(TeleportDest{ "Home Base A", level_.spawnPosition_, level_.spawnYaw_ });

    if (dests.empty())
        return;

    const TeleportDest& dest = dests[qaTeleportIndex_ % dests.size()];
    ++qaTeleportIndex_;

    Vector3 snapped = dest.pos_;
    if (auto* physics = scene_->GetComponent<PhysicsWorld>())
    {
        PhysicsRaycastResult res;
        physics->RaycastSingle(res, Ray(Vector3(snapped.x_, 400.0f, snapped.z_), Vector3::DOWN),
            800.0f, Layer::World);
        if (res.body_)
            snapped.y_ = res.position_.y_ + 0.5f;
    }

    recallActive_ = false;
    recallTimer_ = 0.0f;
    if (soundManager_)
        soundManager_->SetRecallLoop(false);
    DismountTurret();
    player_->WarpTo(snapped, dest.yaw_);
    if (health_)
        health_->SetSpawnProtection(Tuning::SpawnProtectionSeconds);
    Alert(Format("QA [F6]: Teleported to %s", dest.label_.c_str()));
}

void Game::StationResupply()
{
    // Opening a station is the resupply: every ammo pool tops up at once, while health arrives as
    // healing cap and fills the bar over the next few seconds.
    if (holder_)
        holder_->RefillAmmo();
    if (health_)
        health_->AddHealing(health_->GetMax());
    if (menu_)
        menu_->Refresh(holder_, health_, armor_);
}

void Game::CreateFloatingCamera()
{
    floatingCameraNode_ = scene_->CreateChild("FloatingCamera");
    floatingCameraNode_->SetWorldPosition(options_.floatingCameraPosition_);
    if (!floatingCameraNode_->LookAt(options_.floatingCameraTarget_, Vector3::UP))
        URHO3D_LOGWARNING("Floating camera target is on top of the camera; keeping the default facing");

    auto* camera = floatingCameraNode_->CreateComponent<Camera>();
    // A map camera sees the whole level, so it needs a far plane a terrain at 1.5 km can use.
    camera->SetFarClip(8000.0f);
    camera->SetFov(options_.floatingCameraFov_);
    if (options_.floatingCameraOrthoSize_ > 0.0f)
    {
        camera->SetOrthographic(true);
        camera->SetOrthoSize(options_.floatingCameraOrthoSize_);
    }

    URHO3D_LOGINFO("Floating camera at ({:.0f},{:.0f},{:.0f}) looking at ({:.0f},{:.0f},{:.0f}), fov {:.0f}{}",
        options_.floatingCameraPosition_.x_, options_.floatingCameraPosition_.y_,
        options_.floatingCameraPosition_.z_, options_.floatingCameraTarget_.x_,
        options_.floatingCameraTarget_.y_, options_.floatingCameraTarget_.z_, options_.floatingCameraFov_,
        options_.floatingCameraOrthoSize_ > 0.0f ? " (orthographic)" : "");
}

void Game::CreateViewport()
{
    auto* renderer = GetSubsystem<Renderer>();
    if (!renderer)
        return;

    // A floating camera exists to look at a level without the player, so it wins whenever it is set.
    Node* cameraNode = floatingCameraNode_ ? floatingCameraNode_.Get() : nullptr;
    if (!cameraNode && player_)
        cameraNode = player_->GetNode()->GetChild("Camera", false);
    if (!cameraNode)
        return;

    Camera* camera = cameraNode->GetComponent<Camera>();
    if (!camera)
        return;

    // The minimap's player arrow lives in the scene on a view bit of its own, so the player's camera
    // must not carry that bit - otherwise a large yellow triangle hangs over the level.
    camera->SetViewMask(camera->GetViewMask() & ~Minimap::MarkerViewBit);

    // The player's eye needs a known field of view and far plane; the floating camera was configured
    // from its own options and must not have either overwritten here.
    if (!floatingCameraNode_)
    {
        camera->SetFarClip(2500.0f);
        camera->SetFov(78.0f);

        if (!options_.headless_ && player_ && !viewModel_)
        {
            viewModel_ = cameraNode->CreateComponent<WeaponViewModel>();
            if (viewModel_)
            {
                viewModel_->SetPlayerNode(player_->GetNode());
                if (holder_)
                {
                    if (Weapon* active = holder_->GetWeapon(holder_->GetActiveSlot()))
                        viewModel_->SetActiveWeapon(active->GetName());
                }
                viewModel_->SetVisible(!thirdPerson_ && !mountedTurret_ && !playerDown_);
            }
        }
    }

    SharedPtr<Viewport> viewport = MakeShared<Viewport>(context_, scene_, camera);
    renderer->SetViewport(0, viewport);
    viewport_ = viewport;
    viewportCreated_ = true;
}

void Game::CreateOverlay()
{
    // The HUD belongs to the player and would sit on top of exactly what a floating camera is there
    // to show, so map-inspection runs get a clean image.
    if (floatingCameraNode_)
    {
        overlayCreated_ = true;
        return;
    }

    overlay_ = MakeShared<DebugOverlay>(context_);
    overlay_->Start();

    // The player-facing HUD (health and fuel bars). Which of the two is on screen is one switch:
    // F1 swaps them, and --hud picks the one a run starts with.
    playerHud_ = MakeShared<PlayerHud>(context_);
    playerHud_->Start();

    enemyBars_ = MakeShared<EnemyHealthBars>(context_);
    enemyBars_->Start();
    ApplyHudMode();

    // Alerts are HUD, so they are built with the rest of it. In a headless run there is no HUD and
    // Alert() falls back to the log, which is what makes the wave test readable.
    messages_ = MakeShared<HudMessages>(context_);
    messages_->Start();

    // The minimap needs somewhere to be looking. Stronghold 1x2 maps span 2600 m centred at origin
    // with Base A, Stronghold B, and all Outpost markers; legacy levels centre on baseZone_.
    if (level_.hasStronghold_)
    {
        minimap_ = MakeShared<Minimap>(context_);
        minimap_->Start(scene_, Vector3(0.0f, 0.0f, 0.0f), 2600.0f);
        UpdateTransmissionGrid();
        RefreshMinimapMarkers();
    }
    else if (level_.hasBaseZone_)
    {
        minimap_ = MakeShared<Minimap>(context_);
        minimap_->Start(scene_, level_.baseZone_.centre_);
        UpdateTransmissionGrid();
        RefreshMinimapMarkers();
    }

    // The station menu is part of the HUD, so it is built here rather than before there is anything
    // to draw on. It guards itself against a missing UI subsystem, which is the headless case.
    if (menu_)
        menu_->Start();

    overlayCreated_ = true;
}

void Game::ApplyHudMode()
{
    if (overlay_)
        overlay_->SetVisible(hudDebug_);
    if (playerHud_)
        playerHud_->SetVisible(!hudDebug_);
}

void Game::HandleUpdate(StringHash eventType, VariantMap& eventData)
{
    using namespace Update;
    const float timeStep = eventData[P_TIMESTEP].GetFloat();

    // The screen owns the frame while it is up. The scene's own update is switched off while paused,
    // which freezes the physics, the player and the enemies together rather than one at a time. The
    // call is unconditional so a click queued last frame is still acted on after the screen closes.
    if (menuScreen_)
        menuScreen_->Update();

    if (soundManager_)
        soundManager_->Update(timeStep);

    if (playerHud_)
    {
        const bool hideVignette = !scene_ || playerDown_ || (menuScreen_ && menuScreen_->IsOpen());
        playerHud_->UpdateEffects(paused_ ? 0.0f : timeStep, hideVignette);
    }

    if (paused_)
        return;

    // --run-seconds: a bounded run, so a headless smoke test is a plain command that ends itself
    // rather than something a script has to time out and kill.
    if (options_.runSeconds_ > 0.0f)
    {
        runTime_ += timeStep;
        if (runTime_ >= options_.runSeconds_)
        {
            URHO3D_LOGINFO("Run time reached ({:.0f} s): quitting", options_.runSeconds_);
            if (options_.bot_)
                LogBotSummary("TIMEOUT");
            Quit();
            return;
        }
    }

    // One log line per hit: the only evidence a headless run has that enemy fire lands at all.
    bool tookDamage = false;
    if (health_)
    {
        const float current = health_->GetCurrent();
        if (lastHealthSeen_ >= 0.0f && current < lastHealthSeen_)
        {
            tookDamage = true;
            const float damageAmount = lastHealthSeen_ - current;
            if (playerHud_)
                playerHud_->TriggerDamageFlash(damageAmount, health_->GetMax());
            URHO3D_LOGINFO("Player took {:.0f} damage: {:.0f} / {:.0f} hp", damageAmount,
                current, health_->GetMax());
        }
        lastHealthSeen_ = current;
    }

    // The cursor can slip to another window without the game noticing, and then the view spins off
    // the desktop. A click in the world is the player asking for it back.
    if (!options_.headless_ && !(menu_ && menu_->IsOpen()))
    {
        auto* engineInput = GetSubsystem<Input>();
        if (engineInput && engineInput->IsMouseVisible() && engineInput->GetMouseButtonPress(MOUSEB_LEFT))
            SetMouseCaptured(true);
    }

    // Combat runs in every mode, including headless: it is scene state, not presentation, and a
    // headless run that quietly did not fire would be a different game from the one being played.
    UpdateCombat();
    UpdateAbilities(timeStep, tookDamage);
    UpdateInteractions(timeStep);
    CheckAutoBank();
    UpdateRespawn(timeStep);

    // The wave schedule. Runs on the frame, like combat: it spawns things and starts alerts, and
    // neither is physics. The enemies themselves think on the fixed step.
    if (waves_ && mission_ == MissionState::Playing)
        waves_->Update(timeStep);

    // Base alerts run even after the mission ends, so the last state is still readable.
    UpdateAlerts(timeStep);
    if (messages_)
        messages_->Update(timeStep);

    // --debug-laser: equip Laser Rifle and fire shortly before screenshot capture so the 0.14 s
    // beam tracer and muzzle flash are captured cleanly.
    if (options_.debugLaser_ && !debugLaserFired_ && holder_ && player_ && player_->IsInitialized())
    {
        const unsigned targetFrame = options_.screenshotPath_.empty()
            ? 2u
            : static_cast<unsigned>(Max(1, options_.screenshotFrames_ - 3));
        if (frameCount_ >= targetFrame)
        {
            const unsigned slot = holder_->GetActiveSlot();
            holder_->SetWeapon(slot, CombatTuning::LaserRifle());
            if (viewModel_)
                viewModel_->SetActiveWeapon("Laser Rifle");
            if (Weapon* laser = holder_->GetWeapon(slot))
            {
                WeaponContext ctx;
                GetEye(ctx.origin_, ctx.direction_);
                ctx.hitMask_ = Layer::World | Layer::Enemy;
                ctx.owner_ = player_->GetNode();
                laser->TryFire(ctx);
            }
            debugLaserFired_ = true;
        }
    }

    // Replay the metrics maneuvers as fast as the machine allows. The engine's own physics update
    // still runs each frame with the real timestep, so this only adds steps; every fixed step is
    // still 1/60 s, which is what keeps recorded numbers comparable between fast and slow runs.
    if (telemetryActive_)
        SampleTelemetry(eventData[P_TIMESTEP].GetFloat());

    if (options_.fastForward_ > 0 && metrics_ && !metrics_->IsFinished())
    {
        if (auto* physics = scene_->GetComponent<PhysicsWorld>())
        {
            for (int i = 0; i < options_.fastForward_ && !metrics_->IsFinished(); ++i)
                physics->Update(1.0f / 60.0f);
        }
    }
    else if (options_.fastForward_ > 0 && options_.bot_ && scene_ && mission_ == MissionState::Playing)
    {
        constexpr float step = 1.0f / 60.0f;
        for (int i = 0; i < options_.fastForward_ && mission_ == MissionState::Playing; ++i)
        {
            scene_->Update(step);
            if (options_.runSeconds_ > 0.0f)
            {
                runTime_ += step;
                if (runTime_ >= options_.runSeconds_)
                {
                    URHO3D_LOGINFO("Run time reached ({:.0f} s): quitting", options_.runSeconds_);
                    LogBotSummary("TIMEOUT");
                    Quit();
                    return;
                }
            }
            bool stepTookDamage = false;
            if (health_)
            {
                const float cur = health_->GetCurrent();
                if (lastHealthSeen_ >= 0.0f && cur < lastHealthSeen_)
                {
                    stepTookDamage = true;
                    if (playerHud_)
                        playerHud_->TriggerDamageFlash(lastHealthSeen_ - cur, health_->GetMax());
                }
                lastHealthSeen_ = cur;
            }
            UpdateCombat();
            UpdateAbilities(step, stepTookDamage);
            UpdateInteractions(step);
            CheckAutoBank();
            if (player_)
                player_->SetZoomed(mountedTurret_ ? turretZoomed_ : IsOnFootZoomed());
            UpdateRespawn(step);
            if (waves_ && mission_ == MissionState::Playing)
                waves_->Update(step);
            UpdateAlerts(step);
        }
    }

    const bool onFootZoomed = IsOnFootZoomed();
    if (player_)
        player_->SetZoomed(mountedTurret_ ? turretZoomed_ : onFootZoomed);

    if (options_.headless_)
        return;

    // The camera only exists once the player component has initialised, which happens on its first
    // update — so the viewport is created here rather than in Start(). A floating camera has no such
    // dependency and is ready immediately.
    if (!viewportCreated_ && (floatingCameraNode_ || (player_ && player_->IsInitialized())))
        CreateViewport();

    if (!overlayCreated_ && viewportCreated_)
        CreateOverlay();

    UpdateFovKick(timeStep);

    if (soundManager_ && player_)
    {
        const bool activePlayer = !playerDown_ && !mountedTurret_;
        soundManager_->UpdateMovementLoops(timeStep,
            activePlayer && player_->IsThrusting(),
            activePlayer && player_->IsSkiing() && player_->IsOnGround(),
            player_->GetMeasuredHorizontalSpeed());
    }

    const bool anyZoomed = onFootZoomed || (mountedTurret_ != nullptr && turretZoomed_);

    if (viewModel_)
        viewModel_->SetVisible(!thirdPerson_ && !mountedTurret_ && !playerDown_
            && !(menu_ && menu_->IsOpen()) && !onFootZoomed);

    if (overlay_)
    {
        overlay_->SetZoomed(anyZoomed);
        overlay_->Update(timeStep);
    }

    if (overlay_ && player_ && hudDebug_)
    {
        overlay_->Refresh(*player_, title_, timeStep, holder_, health_, generator_, repair_);
    }
    if (playerHud_ && player_ && !hudDebug_)
    {
        HudProgressionState progState;
        if (progression_)
        {
            progState.credits_ = progression_->GetBankedCredits();
            progState.bankedCredits_ = progression_->GetBankedCredits();
            progState.carriedCredits_ = progression_->GetCarriedCredits();
            progState.carriedBlueprints_ = progression_->GetCarriedBlueprintCount();
            progState.turretKitName_ = Progression::GetTurretName(progression_->GetSelectedTurret());
            progState.unlockedBlueprints_ = progression_->GetUnlockedCount();
            progState.totalBlueprints_ = Progression::GetTotalCount();
            progState.healingBeaconUnlocked_ = progression_->IsUnlocked(BlueprintId::HealingBeacon);
        }
        progState.healingBeaconCooldown_ = healBeaconCooldown_;
        progState.recallActive_ = recallActive_;
        progState.recallRemaining_ = recallTimer_;
        progState.recallProgress_ = recallActive_
            ? Clamp(1.0f - (recallTimer_ / Tuning::RecallChannelSeconds), 0.0f, 1.0f)
            : 0.0f;
        progState.recallCooldown_ = recallCooldown_;
        progState.zoomed_ = anyZoomed;
        progState.hasGenerator_ = (generator_ != nullptr);
        progState.generatorFraction_ = generator_ ? generator_->GetFraction() : 0.0f;
        for (const TransmissionNodeEntry& entry : transmissionNodes_)
        {
            Structure* tx = entry.structure_.Get();
            if (!tx || !tx->GetNode())
                continue;
            HudProgressionState::TxStatus status;
            status.name_ = tx->GetNode()->GetName();
            status.alive_ = tx->GetHealth() && tx->GetHealth()->IsAlive();
            status.fraction_ = status.alive_ ? tx->GetFraction() : 0.0f;
            progState.transmissionStations_.push_back(status);
        }
        if (scene_ && !level_.outposts_.empty())
        {
            const Vector3 playerPos = player_->GetPosition();
            outpostScanBuf_.clear();
            scene_->GetChildrenWithComponent(outpostScanBuf_, Outpost::GetTypeStatic(), true);
            for (Node* opNode : outpostScanBuf_)
            {
                auto* outpost = opNode ? opNode->GetComponent<Outpost>() : nullptr;
                if (!outpost || outpost->IsInnerCleared())
                    continue;
                bool inZone = false;
                float progress = 0.0f;
                bool contested = false;
                bool losing = false;
                int defenders = 0;
                ea::string name;
                if (outpost->GetCaptureHudInfo(playerPos, inZone, progress, contested, losing, defenders, name))
                {
                    progState.captureVisible_ = true;
                    progState.captureInZone_ = inZone;
                    progState.captureProgress_ = progress;
                    progState.captureContested_ = contested;
                    progState.captureLosing_ = losing;
                    progState.captureDefenders_ = defenders;
                    progState.captureOutpostName_ = name;
                    break;
                }
            }
        }
        progState.playerDown_ = playerDown_;
        progState.respawnRemaining_ = respawnTimer_;
        progState.spawnProtectionRemaining_ = health_ ? health_->GetSpawnProtectionRemaining() : 0.0f;
        if (waves_)
        {
            progState.currentWave_ = waves_->GetCurrentWaveNumber();
            progState.totalWaves_ = waves_->GetTotalWaves();
            progState.liveEnemies_ = waves_->GetLiveEnemyCount();
            progState.nextWaveSeconds_ = waves_->GetNextWaveCountdown();
            progState.waveInProgress_ = progState.currentWave_ > 0 && progState.liveEnemies_ > 0;
            progState.doomWaveActive_ = waves_->IsDoomWaveActive();
        }
        progState.showProgression_ = level_.hasStronghold_ || !level_.turretSockets_.empty()
            || !level_.outposts_.empty();
        playerHud_->Refresh(health_, player_->GetEnergyFraction(), holder_, &progState);
    }

    UpdateEnemyBars();

    // Hold TAB for the minimap. Read from the engine input rather than the input source: it is a HUD
    // key, not player intent, and it should work even while the source is switched off behind a menu.
    if (minimap_)
    {
        auto* engineInput = GetSubsystem<Input>();
        const bool shown = options_.minimap_ || (engineInput && engineInput->GetKeyDown(KEY_TAB));
        minimap_->SetVisible(shown);
        if (shown)
        {
            if (player_)
                minimap_->UpdateMarker(player_->GetPosition(), player_->GetYaw());
            minimapEnemyDots_.clear();
            if (scene_)
            {
                enemyScanBuf_.clear();
                scene_->GetChildrenWithComponent(enemyScanBuf_, Enemy::GetTypeStatic(), true);
                for (Node* eNode : enemyScanBuf_)
                {
                    auto* enemy = eNode ? eNode->GetComponent<Enemy>() : nullptr;
                    if (!enemy || !enemy->IsAlive())
                        continue;
                    minimapEnemyDots_.push_back(EnemyMinimapDot{
                        eNode->GetWorldPosition(),
                        enemy->GetKind() == EnemyKind::Swarmer });
                }
            }
            minimap_->UpdateEnemies(minimapEnemyDots_);
        }
    }

    if (overlay_ && overlay_->IsPerfVisible())
    {
        perfCountsTimer_ -= timeStep;
        if (perfCountsTimer_ <= 0.0f)
        {
            RefreshPerfSceneCounts();
            perfCountsTimer_ = 0.25f;
        }
        overlay_->UpdatePerf(ComputePerfSnapshot(), minimap_ && minimap_->IsVisible());
    }
}

void Game::HandleBeginFrame(StringHash eventType, VariantMap& eventData)
{
    if (scene_ && !paused_)
    {
        frameStartTime_ = std::chrono::steady_clock::now();
        hasFrameStart_ = true;
    }
    else
    {
        hasFrameStart_ = false;
    }
}

void Game::HandlePhysicsPreStep(StringHash eventType, VariantMap& eventData)
{
    using namespace PhysicsPreStep;

    if (scene_ && !paused_)
    {
        physStepStartTime_ = std::chrono::steady_clock::now();
        hasPhysStart_ = true;
    }

    if (!metrics_)
        return;

    if (!metricsStarted_)
    {
        if (!player_ || !player_->IsInitialized())
            return;
        metrics_->Begin();
        metricsStarted_ = true;
        return;
    }

    if (metrics_->IsFinished())
    {
        if (!metricsReported_)
        {
            metrics_->WriteReport();
            metricsReported_ = true;
            Quit();
        }
        return;
    }

    metrics_->Step(eventData[P_TIMESTEP].GetFloat());
}

void Game::HandlePhysicsPostStep(StringHash eventType, VariantMap& eventData)
{
    if (!scene_ || paused_ || !hasPhysStart_)
        return;

    const double ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - physStepStartTime_).count();
    const float physMs = static_cast<float>(ms);
    physSamples_[physSampleHead_] = physMs;
    physSampleHead_ = (physSampleHead_ + 1) % PerfSampleCapacity;
    if (physSampleCount_ < PerfSampleCapacity)
        ++physSampleCount_;
    ++physStepCount_;
    physTimeSumMs_ += ms;
    maxPhysMs_ = Max(maxPhysMs_, physMs);
    hasPhysStart_ = false;
}

void Game::HandleKeyDown(StringHash eventType, VariantMap& eventData)
{
    using namespace KeyDown;

    const int key = eventData[P_KEY].GetInt();

    // The menu owns the keyboard while it is up, which is what lets ESC there mean "leave without
    // changing anything" instead of the ESC that releases the cursor.
    if (menu_ && menu_->IsOpen())
    {
        menu_->HandleKeyDown(key);
        return;
    }

    if (key == KEY_ESCAPE)
    {
        // The first key most players try. In a level it opens the pause screen; with nothing loaded
        // there is nothing to pause and TogglePause does nothing.
        TogglePause();
        return;
    }

    if (paused_)
        return;

    if (key == KEY_BACKSPACE && !playerDown_)
    {
        // The respawn key is deliberately not next to the fire button and not a letter the hand rests
        // on: a respawn key beside the trigger is a mistake the player makes once and remembers.
        ResetToSpawn();
    }
    else if (key == KEY_Z)
    {
        ToggleThirdPerson();
    }
    else if (key == KEY_V && !playerDown_ && !mountedTurret_)
    {
        zoomToggled_ = !zoomToggled_;
    }
    else if (key == KEY_F2)
    {
        // Five seconds to the default place, which is what a person can produce and hand over.
        StartTelemetry("Cache/telemetry.csv", 5.0f);
    }
    else if (key == KEY_F1 && overlay_)
    {
        // Two faces of the same corner of the screen: the bars a player reads while playing, and the
        // tuning readout. The crosshair belongs to neither — it stays in both.
        hudDebug_ = !hudDebug_;
        ApplyHudMode();
        URHO3D_LOGINFO("HUD: {}", hudDebug_ ? "debug" : "player");
    }
    else if (key == KEY_F3 && overlay_)
    {
        overlay_->TogglePerfVisible();
        if (overlay_->IsPerfVisible())
        {
            RefreshPerfSceneCounts();
            perfCountsTimer_ = 0.25f;
            overlay_->UpdatePerf(ComputePerfSnapshot(), minimap_ && minimap_->IsVisible());
        }
        URHO3D_LOGINFO("Perf overlay: {}", overlay_->IsPerfVisible() ? "on" : "off");
    }
    else if (key == KEY_K && hudDebug_ && generator_)
    {
        // Development key: chip a fifth off the generator, so the damage colours, the HUD, the
        // threshold messages and the repair pack can be exercised without waiting for a wave.
        if (Health* health = generator_->GetHealth())
        {
            health->ApplyDamage(health->GetMax() * 0.2f);
            URHO3D_LOGINFO("Generator damaged to {:.0f}%", health->GetFraction() * 100.0f);
        }
    }
    else if (key == KEY_F5)
    {
        if (waves_ && mission_ == MissionState::Playing)
        {
            waves_->SkipToNextWave();
            Alert("QA [F5]: Skipped to next wave");
        }
    }
    else if (key == KEY_F6)
    {
        TeleportQA();
    }
    else if (key == KEY_F7)
    {
        if (progression_)
        {
            progression_->AddBankedCredits(500);
            ea::string unlocked;
            if (progression_->UnlockNextLocked(nullptr, &unlocked))
                Alert(Format("QA [F7]: +500 Cr | Unlocked %s", unlocked.c_str()));
            else
                Alert("QA [F7]: +500 Cr (all blueprints unlocked)");
            ReapplySuitBonuses();
        }
    }
    else if (key == KEY_F8)
    {
        if (mission_ == MissionState::Playing)
        {
            if (waves_ && !waves_->IsDoomWaveActive())
            {
                waves_->TriggerDoomWave();
                Alert("QA [F8]: Boss Doom Wave triggered!");
            }
            else if (strongholdCore_ && strongholdCore_->GetHealth() && strongholdCore_->GetHealth()->IsAlive())
            {
                Health* hp = strongholdCore_->GetHealth();
                hp->ApplyDamage(hp->GetMax() * 0.35f, player_ ? player_->GetNode() : nullptr);
                Alert(Format("QA [F8]: Stronghold Core damaged to %.0f%%", hp->GetFraction() * 100.0f));
            }
        }
    }
}

void Game::HandleTargetHit(StringHash eventType, VariantMap& eventData)
{
    using namespace TargetHit;

    Node* attacker = static_cast<Node*>(eventData[P_ATTACKER].GetPtr());
    if (!player_ || attacker != player_->GetNode())
        return;

    const bool killed = eventData[P_KILLED].GetBool();
    if (overlay_)
        overlay_->TriggerHitmarker(killed);
    if (soundManager_)
        soundManager_->Play2D("hitmarker", killed ? 0.85f : 0.65f, killed ? 1.15f : 1.0f);
}

void Game::HandleCreditPickedUp(StringHash eventType, VariantMap& eventData)
{
    using namespace CreditPickedUp;

    const int amount = eventData[P_AMOUNT].GetInt();
    if (amount > 0)
        Alert(Format("+%d Cr snatched!", amount));
}

void Game::HandleCarriedLootEvent(StringHash eventType, VariantMap& eventData)
{
    using namespace CarriedLootEvent;

    const ea::string action = eventData[P_ACTION].GetString();
    const int credits = eventData[P_CREDITS].GetInt();
    const int blueprints = eventData[P_BLUEPRINTS].GetInt();
    const ea::string outpostNames = eventData[P_OUTPOST_NAMES].GetString();

    if (action == "picked_up")
    {
        if (blueprints > 0)
            Alert(Format("Recovered dropped loot: +%d Cr, %d Blueprint(s)!", credits, blueprints));
        else
            Alert(Format("Recovered dropped loot: +%d Cr!", credits));
    }
    else if (action == "expired")
    {
        if (!outpostNames.empty())
            Alert(Format("Dropped loot expired — %s restored to enemy control!", outpostNames.c_str()));
        else
            Alert("Dropped carried credits expired.");
    }

    RefreshMinimapMarkers();
}

void Game::HandleHealthDestroyed(StringHash eventType, VariantMap& eventData)
{
    using namespace HealthDestroyed;

    Node* node = static_cast<Node*>(eventData[P_NODE].GetPtr());
    if (!node)
        return;

    if (Enemy* enemy = node->GetComponent<Enemy>())
    {
        ++botEnemyKills_;
        if (progression_)
            progression_->AddCredits(Enemy::GetKillCredits(enemy->GetKind()));
        if (boss_ && enemy == boss_.Get())
        {
            bossDead_ = true;
            Alert("Dreadnought Boss defeated!");
            RefreshMinimapMarkers();
            CheckStrongholdVictory();
        }
        return;
    }

    if (strongholdCore_ && node == strongholdCore_->GetNode())
    {
        strongholdCoreDead_ = true;
        Alert("Enemy Stronghold Core destroyed!");
        if (strongholdBeaconNode_)
        {
            Vector3 pos = strongholdBeaconNode_->GetWorldPosition();
            pos.y_ = level_.stronghold_.corePosition_.y_ + 13.0f;
            strongholdBeaconNode_->SetWorldPosition(pos);
            strongholdBeaconNode_->SetScale(Vector3(1.2f, 34.0f, 1.2f));
        }
        RefreshMinimapMarkers();
        CheckStrongholdVictory();
        return;
    }

    if (generator_ && node == generator_->GetNode())
    {
        LoseMission();
        return;
    }

    for (TransmissionNodeEntry& entry : transmissionNodes_)
    {
        if (entry.structure_ && entry.structure_->GetNode() == node && !entry.destroyedAnnounced_)
        {
            entry.destroyedAnnounced_ = true;
            UpdateTransmissionGrid(node->GetName());
            RefreshMinimapMarkers();
            return;
        }
    }

    if (!player_ || node != player_->GetNode())
        return;

    ++botPlayerDeaths_;

    // Hero-defense death: the player goes down for a few seconds and comes back at the spawn. The
    // mission carries on without them — that is the clock the waves run against.
    recallActive_ = false;
    recallTimer_ = 0.0f;
    zoomToggled_ = false;
    if (soundManager_)
        soundManager_->StopLoops();
    if (DropCarriedLootAt(player_->GetPosition()))
        Alert("Carried loot dropped at death site (5:00 to retrieve)!");
    DismountTurret();
    if (menu_)
    {
        const bool wasOpen = menu_->IsOpen();
        menu_->Close();
        if (wasOpen || menuOwnsInput_)
        {
            menuOwnsInput_ = false;
            SetMouseCaptured(true);
        }
    }
    if (messages_)
        messages_->SetPrompt("");
    playerDown_ = true;
    respawnTimer_ = Tuning::RespawnSeconds;
    player_->SetFrozen(true);
    if (input_)
        input_->SetEnabled(false);
    // While the player is down the hit body leaves the collision layers, so shots already in the
    // air fly through the corpse instead of exploding on it; RespawnPlayer puts it back.
    if (auto* body = player_->GetNode()->GetComponent<RigidBody>())
        body->SetCollisionLayerAndMask(0, 0);
    Alert("You are down");
    URHO3D_LOGINFO("Player died: respawning in {:.0f} s", Tuning::RespawnSeconds);
}

void Game::UpdateRespawn(float timeStep)
{
    if (!playerDown_)
        return;

    respawnTimer_ -= timeStep;
    if (respawnTimer_ <= 0.0f)
        RespawnPlayer();
}

void Game::RespawnPlayer()
{
    playerDown_ = false;
    respawnTimer_ = 0.0f;

    if (player_)
    {
        player_->SetFrozen(false);
        player_->WarpTo(level_.spawnPosition_, level_.spawnYaw_);
        if (auto* body = player_->GetNode()->GetComponent<RigidBody>())
            body->SetCollisionLayerAndMask(Layer::Player, Layer::World | Layer::Enemy | Layer::Projectile);
    }
    if (health_)
    {
        health_->SetMax(health_->GetMax(), true);
        health_->SetSpawnProtection(Tuning::SpawnProtectionSeconds);
    }
    lastHealthSeen_ = health_ ? health_->GetCurrent() : -1.0f;
    if (input_)
        input_->SetEnabled(true);

    URHO3D_LOGINFO("Respawned at Safe Respawn Room ({:.0f}s spawn protection)",
        Tuning::SpawnProtectionSeconds);
}

void Game::WinMission()
{
    if (mission_ != MissionState::Playing)
        return;

    mission_ = MissionState::Won;
    URHO3D_LOGINFO("Mission complete: {}",
        level_.hasStronghold_ ? "Enemy Stronghold and Boss destroyed" : "every wave is cleared");
    Alert("MISSION COMPLETE");
    if (messages_)
        messages_->SetBanner("MISSION COMPLETE");
    if (options_.bot_)
    {
        LogBotSummary("WON");
        if (options_.headless_)
            Quit();
    }
}

void Game::LoseMission()
{
    if (mission_ != MissionState::Playing)
        return;

    mission_ = MissionState::Lost;
    URHO3D_LOGINFO("Mission failed: the generator is destroyed");
    Alert("GENERATOR DESTROYED");
    if (messages_)
        messages_->SetBanner("GENERATOR DESTROYED");
    if (options_.bot_)
    {
        LogBotSummary("LOST");
        if (options_.headless_)
            Quit();
    }
}

void Game::LogBotSummary(const char* outcome)
{
    const float genPct = generator_ ? generator_->GetFraction() * 100.0f : 0.0f;
    const int wavesStarted = waves_ ? waves_->GetWavesStarted() : 0;
    const int wavesTotal = waves_ ? waves_->GetWaveCount() : 0;
    const int liveEnemies = waves_ ? waves_->GetLiveEnemies() : 0;
    URHO3D_LOGINFO(
        "[bot] SUMMARY outcome={} time={:.1f}s waves={}/{} kills={} live={} deaths={} gen={:.0f}%",
        outcome, runTime_, wavesStarted, wavesTotal, botEnemyKills_, liveEnemies, botPlayerDeaths_, genPct);
    LogPerfSummary();
}

void Game::Alert(const ea::string& text)
{
    if (messages_)
        messages_->Add(text);
    else
        URHO3D_LOGINFO("[alert] {}", text.c_str());
}

int Game::ZoneOf(const Vector3& position) const
{
    if (!level_.hasBaseZone_)
        return 0;

    const BaseZoneDesc& zone = level_.baseZone_;
    const float x = Abs(position.x_ - zone.centre_.x_);
    const float z = Abs(position.z_ - zone.centre_.z_);
    if (x <= zone.buildingHalf_.x_ && z <= zone.buildingHalf_.y_)
        return 2;
    if (x <= zone.courtyardHalf_.x_ && z <= zone.courtyardHalf_.y_)
        return 1;
    return 0;
}

void Game::UpdateAlerts(float timeStep)
{
    courtyardAlertTimer_ = Max(0.0f, courtyardAlertTimer_ - timeStep);
    baseAlertTimer_ = Max(0.0f, baseAlertTimer_ - timeStep);

    if (!scene_ || !level_.hasBaseZone_)
        return;

    ea::vector<Node*> nodes;
    scene_->GetChildrenWithComponent(nodes, Enemy::GetTypeStatic(), true);

    for (Node* node : nodes)
    {
        auto* enemy = node ? node->GetComponent<Enemy>() : nullptr;
        if (!enemy || !enemy->IsAlive())
            continue;

        // Only a step inward is news. An enemy that stays in the courtyard is not a new arrival, and
        // the cooldown keeps a whole group from producing a line each.
        const int zone = ZoneOf(node->GetWorldPosition());
        const int previous = enemy->GetZone();
        enemy->SetZone(zone);
        if (zone <= previous)
            continue;

        if (zone == 1 && courtyardAlertTimer_ <= 0.0f)
        {
            Alert("Enemies in the courtyard");
            courtyardAlertTimer_ = 10.0f;
        }
        if (zone == 2 && baseAlertTimer_ <= 0.0f)
        {
            Alert("Enemies in the base");
            baseAlertTimer_ = 5.0f;
        }
    }

    // Generator health, announced on the way down through each 20% and never on the way back up:
    // a repair is good news the bar already tells the player.
    if (generator_)
    {
        const float percent = generator_->GetFraction() * 100.0f;
        const int thresholds[] = { 80, 60, 40, 20 };
        int crossed = 0;
        for (const int threshold : thresholds)
        {
            if (percent <= (float)threshold && lastGeneratorThreshold_ > threshold)
                crossed = threshold;
        }
        if (crossed > 0)
        {
            lastGeneratorThreshold_ = crossed;
            Alert(Format("Generator HP %d%%", crossed));
        }
    }
}

void Game::HandleEndFrame(StringHash eventType, VariantMap& eventData)
{
    if (scene_ && !paused_ && hasFrameStart_)
    {
        const double ms = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - frameStartTime_).count();
        const float frameMs = static_cast<float>(ms);
        frameSamples_[frameSampleHead_] = frameMs;
        frameSampleHead_ = (frameSampleHead_ + 1) % PerfSampleCapacity;
        if (frameSampleCount_ < PerfSampleCapacity)
            ++frameSampleCount_;
        ++totalFrames_;
        frameTimeSumMs_ += ms;
        maxFrameMs_ = Max(maxFrameMs_, frameMs);
        hasFrameStart_ = false;
    }

    if (options_.screenshotPath_.empty() || screenshotTaken_)
        return;

    if (++frameCount_ < static_cast<unsigned>(options_.screenshotFrames_))
        return;

    auto* graphics = GetSubsystem<Graphics>();
    if (!graphics)
    {
        screenshotTaken_ = true;
        Quit();
        return;
    }

    Image image(context_);
    if (graphics->TakeScreenShot(image) && image.SavePNG(options_.screenshotPath_))
        URHO3D_LOGINFO("Screenshot written to {}", options_.screenshotPath_.c_str());
    else
        URHO3D_LOGERROR("Could not write the screenshot to {}", options_.screenshotPath_.c_str());

    screenshotTaken_ = true;
    Quit();
}

void Game::ResetToSpawn()
{
    recallActive_ = false;
    recallTimer_ = 0.0f;
    if (soundManager_)
        soundManager_->SetRecallLoop(false);
    zoomToggled_ = false;
    DismountTurret();
    if (player_)
    {
        if (DropCarriedLootAt(player_->GetPosition()))
            Alert("Carried loot dropped before respawn (5:00 to retrieve)!");
        player_->WarpTo(level_.spawnPosition_, level_.spawnYaw_);
    }
    URHO3D_LOGINFO("Reset to spawn");
}

void Game::StartTelemetry(const ea::string& path, float seconds)
{
    if (!player_ || telemetryActive_)
        return;

    telemetryPath_ = path;
    telemetryLimit_ = seconds;
    telemetryElapsed_ = 0.0f;
    telemetryRows_.clear();
    telemetryRows_.push_back(
        "t,x,y,z,modelVx,modelVz,measVx,measVy,measVz,controllerVy,fallSpeed,onGround,skiing,"
        "thrusting,slope,probe,probeDistance,energy");

    telemetryActive_ = true;
    // Only when the run exists to make the recording: a player pressing the record key keeps playing.
    telemetryQuitsWhenDone_ = options_.headless_ && options_.metricsPath_.empty();
    URHO3D_LOGINFO("Telemetry: recording to '{}'", telemetryPath_.c_str());
}

void Game::SampleTelemetry(float timeStep)
{
    if (!telemetryActive_ || !player_)
        return;

    telemetryElapsed_ += timeStep;

    const Vector3 position = player_->GetPosition();
    const Vector3 measured = player_->GetMeasuredVelocity();
    const Vector3 model = player_->GetModelVelocity();

    telemetryRows_.push_back(Format(
        "%.4f,%.4f,%.4f,%.4f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.2f,%d,%d,%d,%.1f,%d,%.3f,%.2f",
        telemetryElapsed_, position.x_, position.y_, position.z_,
        model.x_, model.z_, measured.x_, measured.y_, measured.z_,
        player_->GetVerticalVelocity(), player_->GetFallSpeed(), player_->IsOnGround() ? 1 : 0,
        player_->IsSkiing() ? 1 : 0, player_->IsThrusting() ? 1 : 0,
        player_->GetSlopeDegrees(), player_->HasGroundNormal() ? 1 : 0,
        player_->GetGroundDistance(), player_->GetEnergy()));

    // A run that is never stopped would grow without bound, so the end of the window is also the
    // point at which it is written out.
    if (telemetryLimit_ > 0.0f && telemetryElapsed_ >= telemetryLimit_)
        StopTelemetry();
}

void Game::StopTelemetry()
{
    if (!telemetryActive_)
        return;

    telemetryActive_ = false;

    File file(context_, telemetryPath_, FILE_WRITE);
    if (!file.IsOpen())
    {
        URHO3D_LOGERROR("Telemetry: could not write '{}'", telemetryPath_.c_str());
        return;
    }

    for (const ea::string& row : telemetryRows_)
    {
        file.Write(row.c_str(), row.length());
        file.Write("\n", 1);
    }

    URHO3D_LOGINFO("Telemetry: wrote {} samples to '{}'", telemetryRows_.size() - 1,
        telemetryPath_.c_str());

    if (telemetryQuitsWhenDone_)
        Quit();
}

void Game::ToggleThirdPerson()
{
    thirdPerson_ = !thirdPerson_;

    if (thirdPerson_)
        CreateBody();

    if (bodyNode_)
        bodyNode_->SetEnabledRecursive(thirdPerson_);

    if (player_)
        player_->SetThirdPerson(thirdPerson_);

    if (viewModel_)
        viewModel_->SetVisible(!thirdPerson_ && !mountedTurret_ && !playerDown_
            && !(menu_ && menu_->IsOpen()) && !IsOnFootZoomed());

    URHO3D_LOGINFO("Camera: {}", thirdPerson_ ? "third person" : "first person");
}

void Game::CreateBody()
{
    if (bodyNode_ || !player_)
        return;

    // The capsule the character controller actually moves, so third person shows the shape that is
    // interacting with the world rather than a decoration. Cylinder plus two spheres, because the
    // engine ships no capsule model. The node's origin is the capsule's centre.
    auto* cache = GetSubsystem<ResourceCache>();
    const float radius = Tuning::PlayerDiameter * 0.5f;
    const float cylinderHeight = Max(0.05f, Tuning::PlayerHeight - Tuning::PlayerDiameter);
    Material* material = materials_ ? materials_->Get("accent") : nullptr;

    // Same reason as the eye: the node is at the capsule's feet, so the body is lifted by half its
    // height to sit on them rather than being centred on them and half buried.
    bodyNode_ = player_->GetNode()->CreateChild("Body");
    bodyNode_->SetPosition(Vector3(0.0f, Tuning::PlayerHeight * 0.5f, 0.0f));

    Node* trunk = bodyNode_->CreateChild("BodyTrunk");
    auto* trunkModel = trunk->CreateComponent<StaticModel>();
    trunkModel->SetModel(cache->GetResource<Model>("Models/Cylinder.mdl"));
    trunkModel->SetMaterial(material);
    trunk->SetScale(Vector3(Tuning::PlayerDiameter, cylinderHeight, Tuning::PlayerDiameter));

    for (int i = 0; i < 2; ++i)
    {
        Node* cap = bodyNode_->CreateChild("BodyCap");
        auto* capModel = cap->CreateComponent<StaticModel>();
        capModel->SetModel(cache->GetResource<Model>("Models/Sphere.mdl"));
        capModel->SetMaterial(material);
        cap->SetScale(Vector3(Tuning::PlayerDiameter, Tuning::PlayerDiameter, Tuning::PlayerDiameter));
        cap->SetPosition(Vector3(0.0f, (i == 0 ? -0.5f : 0.5f) * cylinderHeight, 0.0f));
    }
}

void Game::ResetPerfStats()
{
    hasFrameStart_ = false;
    hasPhysStart_ = false;
    frameSampleHead_ = 0;
    frameSampleCount_ = 0;
    physSampleHead_ = 0;
    physSampleCount_ = 0;
    totalFrames_ = 0;
    frameTimeSumMs_ = 0.0;
    maxFrameMs_ = 0.0f;
    physStepCount_ = 0;
    physTimeSumMs_ = 0.0;
    maxPhysMs_ = 0.0f;
    perfCountsTimer_ = 0.0f;
    cachedNodeCount_ = 0;
    cachedEnemyCount_ = 0;
    cachedProjectileCount_ = 0;
    cachedPickupCount_ = 0;
    perfLogged_ = false;
}

void Game::RefreshPerfSceneCounts()
{
    if (!scene_)
    {
        cachedNodeCount_ = 0;
        cachedEnemyCount_ = 0;
        cachedProjectileCount_ = 0;
        cachedPickupCount_ = 0;
        return;
    }

    perfScanNodes_.clear();
    scene_->GetChildren(perfScanNodes_, true);
    cachedNodeCount_ = perfScanNodes_.size();

    unsigned enemies = 0;
    unsigned projectiles = 0;
    unsigned pickups = 0;
    for (Node* node : perfScanNodes_)
    {
        if (!node)
            continue;
        if (auto* enemy = node->GetComponent<Enemy>(); enemy && enemy->IsAlive())
            ++enemies;
        if (node->IsEnabled())
        {
            if (node->GetName() == "Projectile")
                ++projectiles;
            if (node->HasComponent<WeaponDrop>() || node->HasComponent<HealPack>()
                || node->HasComponent<CreditPickup>())
                ++pickups;
        }
    }
    cachedEnemyCount_ = enemies;
    cachedProjectileCount_ = projectiles;
    cachedPickupCount_ = pickups;
}

PerfStats Game::ComputePerfSnapshot() const
{
    PerfStats stats;
    ComputeBufferStats(frameSamples_, frameSampleCount_, PerfSampleCapacity,
        stats.avgFrameMs_, stats.p95FrameMs_, stats.maxFrameMs_);
    ComputeBufferStats(physSamples_, physSampleCount_, PerfSampleCapacity,
        stats.avgPhysMs_, stats.p95PhysMs_, stats.maxPhysMs_);
    stats.fps_ = stats.avgFrameMs_ > 0.0f ? 1000.0f / stats.avgFrameMs_ : 0.0f;
    stats.nodeCount_ = cachedNodeCount_;
    stats.enemyCount_ = cachedEnemyCount_;
    stats.projectileCount_ = cachedProjectileCount_;
    stats.pickupCount_ = cachedPickupCount_;
    return stats;
}

void Game::LogPerfSummary()
{
    if (perfLogged_ || totalFrames_ == 0)
        return;

    perfLogged_ = true;
    RefreshPerfSceneCounts();
    const PerfStats rolling = ComputePerfSnapshot();
    const float avgFrameMs = static_cast<float>(frameTimeSumMs_ / static_cast<double>(totalFrames_));
    const float fps = avgFrameMs > 0.0f ? 1000.0f / avgFrameMs : 0.0f;
    const float avgPhysMs = physStepCount_ > 0
        ? static_cast<float>(physTimeSumMs_ / static_cast<double>(physStepCount_))
        : 0.0f;

    URHO3D_LOGINFO(
        "[perf] frames={} fps={:.1f} frame_ms(avg={:.2f} p95={:.2f} max={:.2f}) "
        "phys_ms(avg={:.2f} p95={:.2f} max={:.2f}) nodes={} enemies={}",
        totalFrames_, fps, avgFrameMs, rolling.p95FrameMs_, maxFrameMs_,
        avgPhysMs, rolling.p95PhysMs_, maxPhysMs_, cachedNodeCount_, cachedEnemyCount_);
}

void Game::Quit()
{
    LogPerfSummary();

    // A recording that was still running when the game ended is still worth having.
    StopTelemetry();

    auto* engine = GetSubsystem<Engine>();
    if (engine)
        engine->Exit();
}

}
