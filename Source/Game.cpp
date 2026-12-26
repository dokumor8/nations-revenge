#include "Game.h"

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
#include "World/Enemy.h"
#include "World/HealPack.h"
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

    // Registered as a subsystem as well as being owned here, because a projectile has to resolve its
    // material by name and the weapon interfaces have nowhere to pass a library through. It belongs
    // to the game rather than to a level, so it survives switching levels.
    materials_ = MakeShared<MaterialLibrary>(context_);
    context_->RegisterSubsystem(materials_);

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
    // Built here rather than only alongside the HUD: UpdateStationMenu runs before CreateOverlay in
    // the frame, so without this the very first frame could open a menu that had no panel to show.
    if (menu_)
        menu_->Start();
    menuScreen_ = MakeShared<Menu>(context_);
    menuScreen_->Start();

    SubscribeToEvent(E_UPDATE, URHO3D_HANDLER(Game, HandleUpdate));
    SubscribeToEvent(E_KEYDOWN, URHO3D_HANDLER(Game, HandleKeyDown));
    SubscribeToEvent(E_HEALTH_DESTROYED, URHO3D_HANDLER(Game, HandleHealthDestroyed));

    if (!options_.screenshotPath_.empty())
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

    LoadLevel();
    if (!scene_ || title_.empty())
        return;

    CreatePlayer();
    if (input_)
        player_->SetInputSource(input_);

    CreateTurrets();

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
    // can see, and each route ends inside the hall by the generator. The schedule is the level
    // file's list of waves (see WaveSchedule); a level with no schedule has nothing to win.
    if (generator_ && !level_.waves_.waves_.empty())
    {
        const WaveSchedule& waveSchedule = level_.waves_;
        waves_ = MakeShared<WaveDirector>(context_);
        waves_->Setup(scene_, generator_->GetNode(),
            BuildEnemyPaths(level_, waveSchedule.spawnDistance_), waveSchedule);
        waves_->onWaveStarted = [this](const ea::string& directions, int wave, int total)
        {
            Alert(Format("Enemy wave %d of %d — %s", wave, total, directions.c_str()));
        };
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

    SubscribeToEvent(scene_->GetComponent<PhysicsWorld>(), E_PHYSICSPRESTEP,
        URHO3D_HANDLER(Game, HandlePhysicsPreStep));

    if (options_.thirdPerson_)
        ToggleThirdPerson();

    if (!options_.telemetryPath_.empty())
        StartTelemetry(options_.telemetryPath_, options_.telemetrySeconds_);

    // Everything drawn for the level is rebuilt against the new scene.
    viewportCreated_ = false;
    overlayCreated_ = false;
    debugMenuOpened_ = false;
    mission_ = MissionState::Playing;
    courtyardAlertTimer_ = 0.0f;
    baseAlertTimer_ = 0.0f;
    lastGeneratorThreshold_ = 100;
    mountedTurret_ = nullptr;
    previousTurretUse_ = false;
    turretZoomed_ = false;
    zoomHold_ = 0.0f;
    runTime_ = 0.0f;
    playerDown_ = false;
    respawnTimer_ = 0.0f;
    botPlayerDeaths_ = 0;
    botEnemyKills_ = 0;

    if (botInput_)
        botInput_->Bind(scene_, player_, holder_, health_, repair_, generator_);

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
    repair_ = nullptr;
    generator_ = nullptr;
    turrets_.clear();
    mountedTurret_ = nullptr;
    playerDown_ = false;
    respawnTimer_ = 0.0f;
    lastHealthSeen_ = -1.0f;

    menuOwnsInput_ = false;
    previousUse_ = false;
    usePressed_ = false;

    floatingCameraNode_.Reset();
    bodyNode_.Reset();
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
        previousUse_ = state.use_;
        previousWeaponSwitch_ = state.weaponSwitch_;
        usePressed_ = false;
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

    // Edge-triggered: swap and use are actions, so a held key is one action rather than 60 a second.
    if (input.weaponSwitch_ && !previousWeaponSwitch_)
        holder_->SelectSlot(1u - holder_->GetActiveSlot());
    previousWeaponSwitch_ = input.weaponSwitch_;

    // Recorded rather than acted on: which station the use key applies to is the menu's question, and
    // it is asked a few lines further down the same frame, with this frame's eye position.
    usePressed_ = input.use_ && !previousUse_;
    previousUse_ = input.use_;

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

void Game::UpdateStationMenu()
{
    if (!menu_ || !player_ || mountedTurret_ || playerDown_)
        return;

    // Bot mode resupplies directly when standing in an unlocked station instead of opening the UI.
    if (options_.bot_)
    {
        if (usePressed_)
        {
            ea::vector<StationCandidate> candidates;
            CollectStationCandidates(candidates);
            for (const StationCandidate& station : candidates)
            {
                if (!station.locked_)
                {
                    StationResupply();
                    break;
                }
            }
        }
        usePressed_ = false;
        return;
    }

    if (menu_->IsOpen())
    {
        // Health is live, so the readout is refreshed every frame rather than stamped at the opening.
        menu_->Refresh(holder_, health_, armor_);
    }
    else
    {
        // Recomputed every frame rather than cached on the key press: the prompt is what tells the
        // player a station is there, and it has to go the moment they walk away or look elsewhere.
        ea::vector<StationCandidate> candidates;
        CollectStationCandidates(candidates);

        Vector3 eyePosition;
        Vector3 eyeDirection;
        GetEye(eyePosition, eyeDirection);
        menu_->RefreshPrompt(candidates, eyePosition, eyeDirection);

        // Debug: open as soon as a station is in view. A headless run cannot inject a key press, so
        // without this the menu can only be looked at by a human with a mouse - which is how its
        // layout came to ship with overlapping text.
        if (options_.debugMenu_ && !debugMenuOpened_)
        {
            if (const StationCandidate* prompted = menu_->GetPromptedStation())
            {
                if (menu_->Open(*prompted, holder_, armor_))
                {
                    // A station is a resupply as well as a choice: using one refills every weapon.
                    // There is no reload, so this is the only way back to a full pool.
                    StationResupply();
                }
                debugMenuOpened_ = true;
            }
        }

        if (usePressed_)
        {
            const StationCandidate* station = menu_->GetPromptedStation();
            // Opening is the whole of Game's part in the menu: everything from the list of weapons to
            // the two-weapon rule is behind this call. The readout is filled in immediately rather
            // than on the next frame, so the screen never opens on a blank health line.
            if (station && menu_->Open(*station, holder_, armor_))
            {
                StationResupply();
            }
            else if (station)
                URHO3D_LOGINFO("Station '{}' is offline", station->name_.c_str());
        }
    }

    usePressed_ = false;

    // One switch, wherever the change came from: the use key opening the menu, a row button
    // confirming it, or ESC. Both directions are handled in one place so that the player's controls
    // can never be left behind on the way out of a screen.
    const bool menuOwnsInput = menu_->IsOpen();
    if (menuOwnsInput == menuOwnsInput_)
        return;

    menuOwnsInput_ = menuOwnsInput;

    // Movement, the trigger, the jetpack and ski all come from the input source, so switching it off
    // is what makes the player stand still behind the menu. It goes back on unchanged.
    if (input_)
        input_->SetEnabled(!menuOwnsInput);

    // The station menu's rows are clicked, so it needs the cursor back; closing it puts the mouse
    // back in the game's hands. Both directions go through the same helper as the main and pause
    // screens, because getting this half-right is what leaves a menu with no cursor.
    SetMouseCaptured(!menuOwnsInput);

    if (menuOwnsInput)
    {
        URHO3D_LOGINFO("Station menu open at '{}'", menu_->GetStationName().c_str());
        return;
    }

    // The key that confirmed is still being held and the input source is about to start reading it
    // again. Treat it as used, or the same press would walk straight back into the menu it just left.
    previousUse_ = true;

    Loadout chosen;
    if (menu_->TakeResult(chosen))
        ApplyLoadout(chosen);
    else
        URHO3D_LOGINFO("Station menu closed without a change");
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

void Game::UpdateTurret(float timeStep)
{
    if (!input_ || !player_)
        return;

    const InputState& state = input_->GetLastState();
    const bool usePressed = state.use_ && !previousTurretUse_;
    previousTurretUse_ = state.use_;

    if (mountedTurret_)
    {
        // The player's own view drives the turret: the movement controller is frozen while mounted,
        // so the look is all it applies, and the turret reads it back from there.
        mountedTurret_->SetLook(player_->GetYaw(), player_->GetPitch());
        // --debug-turret also holds the trigger, so a screenshot run exercises the gun as well as
        // the mount.
        mountedTurret_->SetTrigger(state.fire_ || options_.debugTurret_);

        // Zoom is held, but a mouse button read under relative capture can drop for a frame; the
        // change only lands once the button has been steady for a moment.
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
            zoomHold_ = 0.0f;

        if (usePressed)
            DismountTurret();
        return;
    }

    if (playerDown_ || (menu_ && menu_->IsOpen()))
    {
        if (messages_)
            messages_->SetPrompt("");
        return;
    }

    Vector3 eyePosition;
    Vector3 eyeDirection;
    GetEye(eyePosition, eyeDirection);

    // The prompt is the answer to "is there a turret here that I can climb into": only a turret the
    // player is both standing beside and looking at is offered, and it stops being offered the
    // moment either is untrue.
    Turret* looked = nullptr;
    for (Turret* turret : turrets_)
    {
        if (turret && turret->InReach(eyePosition) && turret->IsLookedAt(eyePosition, eyeDirection))
        {
            looked = turret;
            break;
        }
    }

    if (messages_)
        messages_->SetPrompt(looked ? "E — climb into the turret" : "");

    if (!looked || (!usePressed && !options_.debugTurret_))
        return;

    // From your feet only: a turret is a place you stand, not one you fly past.
    if (!player_->IsOnGround())
        return;

    MountTurret(looked);
}

void Game::MountTurret(Turret* turret)
{
    if (!turret || mountedTurret_ || !player_)
        return;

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
    // so what shows a bar is what the gun would hit.
    Enemy* aimed = nullptr;
    if (auto* physics = scene_->GetComponent<PhysicsWorld>())
    {
        Vector3 eyePosition;
        Vector3 eyeDirection;
        GetEye(eyePosition, eyeDirection);
        PhysicsRaycastResult result;
        physics->RaycastSingle(result, Ray(eyePosition, eyeDirection), 300.0f, Layer::World | Layer::Enemy);
        Node* hitNode = result.body_ ? result.body_->GetNode() : nullptr;
        aimed = hitNode ? hitNode->GetComponent<Enemy>() : nullptr;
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

    // The ceiling follows the armour at once; the health itself comes from the healing cap, so a
    // station visit fills the bar over a few seconds rather than in one frame. At a fresh spawn the
    // bar is already full and nothing is queued.
    if (health_)
    {
        health_->SetMax(Loadout::GetArmorStats(loadout.armor_).maxHealth_, false);
        health_->AddHealing(health_->GetMax());
    }

    URHO3D_LOGINFO("Loadout applied: {} primary, {} secondary, {} armour",
        loadout.primary_.name_.c_str(), loadout.secondary_.name_.c_str(),
        Loadout::GetArmorStats(loadout.armor_).name_.c_str());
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

    // The minimap needs somewhere to be looking. A level that built a base tells us where; a level
    // without one gets no minimap rather than one pointing at nothing.
    if (level_.hasBaseZone_)
    {
        minimap_ = MakeShared<Minimap>(context_);
        minimap_->Start(scene_, level_.baseZone_.centre_);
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
    if (health_)
    {
        const float current = health_->GetCurrent();
        if (lastHealthSeen_ >= 0.0f && current < lastHealthSeen_)
            URHO3D_LOGINFO("Player took {:.0f} damage: {:.0f} / {:.0f} hp", lastHealthSeen_ - current,
                current, health_->GetMax());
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

    // The turret and the respawn clock read the same frame of intent that combat just did.
    UpdateTurret(timeStep);
    UpdateRespawn(timeStep);

    // After combat, because combat is what reads the use key: the menu and its prompt are then
    // working from this frame's intent rather than the last one's.
    UpdateStationMenu();

    // The wave schedule. Runs on the frame, like combat: it spawns things and starts alerts, and
    // neither is physics. The enemies themselves think on the fixed step.
    if (waves_ && mission_ == MissionState::Playing)
        waves_->Update(timeStep);

    // Base alerts run even after the mission ends, so the last state is still readable.
    UpdateAlerts(timeStep);
    if (messages_)
        messages_->Update(timeStep);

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
            UpdateCombat();
            UpdateRespawn(step);
            UpdateStationMenu();
            if (waves_ && mission_ == MissionState::Playing)
                waves_->Update(step);
            UpdateAlerts(step);
        }
    }

    if (options_.headless_)
        return;

    // The camera only exists once the player component has initialised, which happens on its first
    // update — so the viewport is created here rather than in Start(). A floating camera has no such
    // dependency and is ready immediately.
    if (!viewportCreated_ && (floatingCameraNode_ || (player_ && player_->IsInitialized())))
        CreateViewport();

    if (!overlayCreated_ && viewportCreated_)
        CreateOverlay();

    if (overlay_ && player_ && hudDebug_)
    {
        overlay_->Refresh(*player_, title_, timeStep, holder_, health_, generator_, repair_);
    }
    if (playerHud_ && player_ && !hudDebug_)
    {
        playerHud_->Refresh(health_, player_->GetEnergyFraction(), holder_);
    }

    UpdateEnemyBars();

    // Hold TAB for the minimap. Read from the engine input rather than the input source: it is a HUD
    // key, not player intent, and it should work even while the source is switched off behind a menu.
    if (minimap_)
    {
        auto* engineInput = GetSubsystem<Input>();
        const bool shown = options_.minimap_ || (engineInput && engineInput->GetKeyDown(KEY_TAB));
        minimap_->SetVisible(shown);
        if (shown && player_)
            minimap_->UpdateMarker(player_->GetPosition(), player_->GetYaw());
    }
}

void Game::HandlePhysicsPreStep(StringHash eventType, VariantMap& eventData)
{
    using namespace PhysicsPreStep;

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
}

void Game::HandleHealthDestroyed(StringHash eventType, VariantMap& eventData)
{
    using namespace HealthDestroyed;

    Node* node = static_cast<Node*>(eventData[P_NODE].GetPtr());
    if (!node)
        return;

    if (node->GetComponent<Enemy>())
    {
        ++botEnemyKills_;
        return;
    }

    if (generator_ && node == generator_->GetNode())
    {
        LoseMission();
        return;
    }

    if (!player_ || node != player_->GetNode())
        return;

    ++botPlayerDeaths_;

    // Hero-defense death: the player goes down for a few seconds and comes back at the spawn. The
    // mission carries on without them — that is the clock the waves run against.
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
        health_->SetMax(health_->GetMax(), true);
    lastHealthSeen_ = health_ ? health_->GetCurrent() : -1.0f;
    if (input_)
        input_->SetEnabled(true);

    URHO3D_LOGINFO("Respawned at the spawn");
}

void Game::WinMission()
{
    if (mission_ != MissionState::Playing)
        return;

    mission_ = MissionState::Won;
    URHO3D_LOGINFO("Mission complete: every wave is cleared");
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

void Game::LogBotSummary(const char* outcome) const
{
    const float genPct = generator_ ? generator_->GetFraction() * 100.0f : 0.0f;
    const int wavesStarted = waves_ ? waves_->GetWavesStarted() : 0;
    const int wavesTotal = waves_ ? waves_->GetWaveCount() : 0;
    const int liveEnemies = waves_ ? waves_->GetLiveEnemies() : 0;
    URHO3D_LOGINFO(
        "[bot] SUMMARY outcome={} time={:.1f}s waves={}/{} kills={} live={} deaths={} gen={:.0f}%",
        outcome, runTime_, wavesStarted, wavesTotal, botEnemyKills_, liveEnemies, botPlayerDeaths_, genPct);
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
    if (screenshotTaken_)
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
    DismountTurret();
    if (player_)
        player_->WarpTo(level_.spawnPosition_, level_.spawnYaw_);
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
        bodyNode_->SetEnabled(thirdPerson_);

    if (player_)
        player_->SetThirdPerson(thirdPerson_);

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

void Game::Quit()
{
    // A recording that was still running when the game ended is still worth having.
    StopTelemetry();

    auto* engine = GetSubsystem<Engine>();
    if (engine)
        engine->Exit();
}

}
