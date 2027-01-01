#include "Game.h"

#include <Urho3D/Core/CoreEvents.h>
#include <Urho3D/Engine/Engine.h>
#include <Urho3D/Graphics/Camera.h>
#include <Urho3D/Graphics/Graphics.h>
#include <Urho3D/Graphics/Model.h>
#include <Urho3D/Graphics/Octree.h>
#include <Urho3D/Graphics/Renderer.h>
#include <Urho3D/Graphics/StaticModel.h>
#include <Urho3D/Graphics/Zone.h>
#include <Urho3D/Input/Input.h>
#include <Urho3D/Input/InputEvents.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Physics/CollisionShape.h>
#include <Urho3D/Physics/KinematicCharacterController.h>
#include <Urho3D/Physics/PhysicsEvents.h>
#include <Urho3D/Physics/PhysicsWorld.h>
#include <Urho3D/Physics/RigidBody.h>
#include <Urho3D/Resource/Image.h>
#include <Urho3D/Resource/ResourceCache.h>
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
#include "Core/PerfMonitor.h"
#include "Input/InputSource.h"
#include "Loadout/Loadout.h"
#include "Movement/PlayerController.h"
#include "Test/BotInput.h"
#include "Test/Maneuvers.h"
#include "Test/MetricsRunner.h"
#include "Ui/DebugOverlay.h"
#include "Ui/HudPresenter.h"
#include "Ui/Menu.h"
#include "Ui/Minimap.h"
#include "Ui/MovementTuner.h"
#include "Ui/WeaponViewModel.h"
#include "World/AutoTurret.h"
#include "World/CarriedLootDrop.h"
#include "World/CreditPickup.h"
#include "World/Enemy.h"
#include "World/HealPack.h"
#include "World/HealingBeacon.h"
#include "World/InteractionController.h"
#include "World/LaunchPad.h"
#include "World/MissionSession.h"
#include "World/MovementLab.h"
#include "World/Outpost.h"
#include "World/Progression.h"
#include "World/Structure.h"
#include "World/Turret.h"
#include "World/WaveDirector.h"
#include "World/WeaponDrop.h"
#include "World/WorldQueries.h"
#include "World/WorldRegistry.h"

namespace Nr
{

namespace
{

template <class T>
void EnsureRegistered(Context* context)
{
    if (!context->IsReflected<T>())
        T::RegisterObject(context);
}

struct LevelChoice
{
    const char* name_;
    const char* path_;
};

const LevelChoice LevelChoices[] = {
    { "Movement Perfection Lab", "Levels/_dev_movement_lab.json" },
    { "Movement Sandbox (Metrics)", "Levels/_dev_sandbox.json" },
    { "Combat Mechanics", "Levels/_dev_combat.json" },
    { "Base Defense", "Levels/defense_base.json" },
};

} // namespace

Game::Game(Context* context, const GameOptions& options)
    : Object(context)
    , options_(options)
    , armor_(ArmorClass::Assault)
{
}

void Game::Start()
{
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
    EnsureRegistered<WorldRegistry>(context_);

    materials_ = MakeShared<MaterialLibrary>(context_);
    context_->RegisterSubsystem(materials_);

    soundManager_ = MakeShared<SoundManager>(context_);
    context_->RegisterSubsystem(soundManager_);

    progression_ = MakeShared<Progression>(context_);
    perf_ = MakeShared<PerfMonitor>(context_);

    hud_ = MakeShared<HudPresenter>(context_);
    hud_->SetDebugMode(options_.hudDebug_);

    interactions_ = MakeShared<InteractionController>(context_);
    interactions_->Start(progression_.Get());
    interactions_->onAlert = [this](const ea::string& text) { Alert(text); };
    interactions_->onSetPrompt = [this](const ea::string& text)
    {
        if (hud_)
            hud_->SetPrompt(text);
    };
    interactions_->onApplyLoadout = [this](const Loadout& chosen) { ApplyLoadout(chosen); };
    interactions_->onSetMouseCaptured = [this](bool captured) { SetMouseCaptured(captured); };
    interactions_->onMenuOpened = [this]() { zoomToggled_ = false; };
    interactions_->onTurretMounted = [this]()
    {
        CancelRecall();
        zoomToggled_ = false;
    };
    interactions_->onTurretDismounted = [this]() { zoomToggled_ = false; };

    mission_ = MakeShared<MissionSession>(context_);
    movementLab_ = MakeShared<MovementLab>(context_);
    movementLab_->onAlert = [this](const ea::string& text) { Alert(text); };
    movementTuner_ = MakeShared<MovementTuner>(context_);
    mission_->onAlert = [this](const ea::string& text) { Alert(text); };
    mission_->onBanner = [this](const ea::string& text)
    {
        if (hud_)
            hud_->SetBanner(text);
    };
    mission_->onSuitBonusesChanged = [this]() { ReapplySuitBonuses(); };
    mission_->onMarkersDirty = [this]()
    {
        if (mission_ && hud_)
            mission_->RefreshMinimapMarkers(scene_, level_, hud_->GetMinimap());
    };
    mission_->onMissionEnded = [this](bool won)
    {
        if (options_.bot_)
        {
            LogBotSummary(won ? "WON" : "LOST");
            if (options_.headless_)
                Quit();
        }
    };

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
    WorldRegistry::GetOrCreate(scene_);
    scene_->CreateComponent<Octree>();
    PhysicsWorld* physics = scene_->CreateComponent<PhysicsWorld>();
    physics->SetInterpolation(false);

    if (progression_)
        progression_->Reset();

    LoadLevel();
    if (!scene_ || title_.empty())
        return;

    CreatePlayer();
    if (input_ && player_)
        player_->SetInputSource(input_);
    if (player_ && !options_.tuningPath_.empty())
    {
        MovementParams loaded = player_->GetMovementParams();
        if (loaded.LoadFromFile(context_, options_.tuningPath_))
            player_->SetMovementParams(loaded);
    }

    if (mission_)
        mission_->StartLevel(scene_, level_, materials_.Get(), progression_.Get());
    if (movementLab_)
        movementLab_->Start(scene_, level_, materials_.Get(), !options_.headless_ && !options_.hasFloatingCamera_);

    if (options_.hasFloatingCamera_)
        CreateFloatingCamera();

    if (!options_.metricsPath_.empty())
    {
        metrics_ = MakeShared<MetricsRunner>(context_);
        const ea::string header = Format("%s | level %s", level_.name_.c_str(), options_.level_.c_str());
        metrics_->Setup(player_, scriptedInput_, BuildSandboxManeuvers(), options_.metricsPath_, header);
        URHO3D_LOGINFO("Metrics mode: {} maneuvers will be replayed", BuildSandboxManeuvers().size());
    }

    SubscribeToEvent(physics, E_PHYSICSPRESTEP, URHO3D_HANDLER(Game, HandlePhysicsPreStep));
    SubscribeToEvent(physics, E_PHYSICSPOSTSTEP, URHO3D_HANDLER(Game, HandlePhysicsPostStep));
    if (perf_)
        perf_->Reset();

    if (options_.thirdPerson_)
        ToggleThirdPerson();

    if (!options_.telemetryPath_.empty() && perf_)
    {
        const bool quitWhenDone = options_.headless_ && options_.metricsPath_.empty();
        perf_->StartTelemetry(options_.telemetryPath_, options_.telemetrySeconds_, quitWhenDone,
            player_.Get());
    }

    viewportCreated_ = false;
    overlayCreated_ = false;
    debugLaserFired_ = false;
    qaTeleportIndex_ = 0;
    zoomToggled_ = false;
    runTime_ = 0.0f;
    playerDown_ = false;
    respawnTimer_ = 0.0f;
    healBeaconCooldown_ = 0.0f;
    recallActive_ = false;
    recallTimer_ = 0.0f;
    recallCooldown_ = 0.0f;
    previousWeaponSwitch_ = false;
    previousCycleTurret_ = false;
    previousHealBeacon_ = false;
    previousRecall_ = false;
    botPlayerDeaths_ = 0;
    metricsStarted_ = false;
    metricsReported_ = false;

    if (botInput_)
    {
        Structure* generator = mission_ ? mission_->GetGenerator() : nullptr;
        const Vector3 baseCenter = level_.hasBaseZone_
            ? level_.baseZone_.centre_
            : (generator ? generator->GetNode()->GetWorldPosition() : Vector3::ZERO);
        botInput_->Bind(scene_, player_, holder_, health_, repair_, generator, baseCenter,
            progression_.Get());
    }

    SetMouseCaptured(true);
    URHO3D_LOGINFO("Game started: {} (headless {})", title_.c_str(), options_.headless_);
}

void Game::ReleaseLevel()
{
    if (perf_ && perf_->IsTelemetryActive())
        perf_->StopTelemetry();

    if (soundManager_)
        soundManager_->StopLoops();

    metrics_.Reset();
    if (movementLab_)
        movementLab_->Release();
    if (movementTuner_)
        movementTuner_->Release();
    if (mission_)
        mission_->Release();
    if (hud_)
        hud_->Release();
    if (interactions_)
        interactions_->Reset();

    player_.Reset();
    health_.Reset();
    holder_.Reset();
    viewModel_.Reset();
    repair_.Reset();

    zoomToggled_ = false;
    playerDown_ = false;
    respawnTimer_ = 0.0f;
    healBeaconCooldown_ = 0.0f;
    recallActive_ = false;
    recallTimer_ = 0.0f;
    recallCooldown_ = 0.0f;
    lastHealthSeen_ = -1.0f;

    previousWeaponSwitch_ = false;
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

void Game::SetMouseCaptured(bool captured)
{
    auto* input = GetSubsystem<Input>();
    if (!input || options_.headless_)
        return;

    if (captured)
    {
        input->SetMouseMode(MM_RELATIVE);
    }
    else
    {
        input->SetMouseMode(MM_FREE);
        input->SetMouseVisible(true);
    }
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

    node->CreateComponent<KinematicCharacterController>();
    player_ = node->CreateComponent<PlayerController>();
    player_->WarpTo(spawn, spawnYaw);

    auto* body = node->CreateComponent<RigidBody>();
    body->SetKinematic(true);
    body->SetCollisionLayerAndMask(Layer::Player, Layer::World | Layer::Enemy | Layer::Projectile);
    auto* hitShape = node->CreateComponent<CollisionShape>();
    hitShape->SetCapsule(Tuning::PlayerDiameter, Tuning::PlayerHeight,
        Vector3(0.0f, Tuning::PlayerHeight * 0.5f, 0.0f));

    health_ = node->CreateComponent<Health>();
    health_->SetMax(200.0f, true);

    holder_ = node->CreateComponent<WeaponHolder>();
    holder_->SetHitMask(Layer::World | Layer::Enemy);

    auto* knockback = node->CreateComponent<KnockbackReceiver>();
    knockback->SetCentreOffset(Vector3(0.0f, Tuning::PlayerHeight * 0.5f, 0.0f));
    knockback->SetBodyRadius(Tuning::PlayerDiameter * 0.5f);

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

    ApplyLoadout(loadout);
    URHO3D_LOGINFO("Spawn loadout: {} ({})", CombatTuning::DefaultLoadoutPreset,
        loadout.primary_.name_.c_str());
}

void Game::ApplyLoadout(const Loadout& loadout)
{
    if (!holder_)
        return;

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

void Game::UpdateCombat()
{
    if (!holder_ || !player_ || !input_)
        return;

    if (interactions_ && interactions_->GetMountedTurret())
    {
        holder_->SetTriggerHeld(false);
        const InputState& state = input_->GetLastState();
        previousWeaponSwitch_ = state.weaponSwitch_;
        return;
    }

    Vector3 eyePosition;
    Vector3 eyeDirection;
    GetEye(eyePosition, eyeDirection);
    holder_->SetAim(eyePosition, eyeDirection);

    const InputState& input = input_->GetLastState();
    holder_->SetTriggerHeld(input.fire_);
    if (repair_)
        repair_->SetRequested(input.repair_);

    if (input.weaponSwitch_ && !previousWeaponSwitch_)
        holder_->SelectSlot(1u - holder_->GetActiveSlot());
    previousWeaponSwitch_ = input.weaponSwitch_;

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

void Game::CheckAutoBank()
{
    if (playerDown_ || !player_ || !progression_ || !progression_->HasCarriedLoot() || !mission_)
        return;
    if (!mission_->IsInBankingZone(level_, player_->GetPosition()))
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
    if (!scene_ || !progression_ || !progression_->HasCarriedLoot() || !mission_)
        return false;
    if (mission_->IsInBankingZone(level_, position))
        return false;

    ea::vector<CreditBucket> buckets;
    ea::vector<CarriedBlueprint> blueprints;
    progression_->TakeCarriedLoot(buckets, blueprints);
    SpawnCarriedLootDrop(scene_, position, buckets, blueprints, progression_.Get());
    if (hud_)
        mission_->RefreshMinimapMarkers(scene_, level_, hud_->GetMinimap());
    return true;
}

bool Game::IsOnFootZoomed() const
{
    const bool mounted = interactions_ && interactions_->GetMountedTurret() != nullptr;
    const bool menuOpen = interactions_ && interactions_->IsMenuOpen();
    if (playerDown_ || mounted || menuOpen)
        return false;
    const bool holdZoom = input_ && input_->GetLastState().zoom_;
    return holdZoom || zoomToggled_;
}

void Game::CancelRecall()
{
    recallActive_ = false;
    recallTimer_ = 0.0f;
    if (soundManager_)
        soundManager_->SetRecallLoop(false);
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

    const bool mounted = interactions_ && interactions_->GetMountedTurret() != nullptr;
    const bool menuOpen = interactions_ && interactions_->IsMenuOpen();
    const bool blocked = playerDown_ || mounted || menuOpen;

    if (recallActive_)
    {
        if (blocked)
        {
            CancelRecall();
        }
        else if (tookDamage)
        {
            CancelRecall();
            Alert("Recall interrupted by damage!");
        }
        else if (recallPressed)
        {
            CancelRecall();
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
                if (mission_ && hud_)
                    mission_->RefreshMinimapMarkers(scene_, level_, hud_->GetMinimap());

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

void Game::UpdateFovKick(float timeStep)
{
    const bool mounted = interactions_ && interactions_->GetMountedTurret() != nullptr;
    if (options_.headless_ || mounted || floatingCameraNode_ || !player_)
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

void Game::GetEye(Vector3& position, Vector3& direction) const
{
    if (interactions_)
    {
        if (Turret* mounted = interactions_->GetMountedTurret())
        {
            position = mounted->GetEye();
            direction = mounted->GetDirection();
            return;
        }
    }

    if (!player_)
    {
        position = Vector3::ZERO;
        direction = Vector3::FORWARD;
        return;
    }

    position = player_->GetPosition() + Vector3(0.0f, Tuning::PlayerEyeHeight, 0.0f);
    direction = Quaternion(player_->GetPitch(), player_->GetYaw(), 0.0f) * Vector3::FORWARD;

    Node* cameraNode = player_->GetNode()->GetChild("Camera", false);
    if (!cameraNode)
        return;

    position = cameraNode->GetWorldPosition();
    direction = cameraNode->GetWorldRotation() * Vector3::FORWARD;
}

void Game::CreateFloatingCamera()
{
    floatingCameraNode_ = scene_->CreateChild("FloatingCamera");
    floatingCameraNode_->SetWorldPosition(options_.floatingCameraPosition_);
    if (!floatingCameraNode_->LookAt(options_.floatingCameraTarget_, Vector3::UP))
        URHO3D_LOGWARNING("Floating camera target is on top of the camera; keeping the default facing");

    auto* camera = floatingCameraNode_->CreateComponent<Camera>();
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

    Node* cameraNode = floatingCameraNode_ ? floatingCameraNode_.Get() : nullptr;
    if (!cameraNode && player_)
        cameraNode = player_->GetNode()->GetChild("Camera", false);
    if (!cameraNode)
        return;

    Camera* camera = cameraNode->GetComponent<Camera>();
    if (!camera)
        return;

    camera->SetViewMask(camera->GetViewMask() & ~Minimap::MarkerViewBit);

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
                const bool mounted = interactions_ && interactions_->GetMountedTurret() != nullptr;
                viewModel_->SetVisible(!thirdPerson_ && !mounted && !playerDown_);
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
    if (hud_)
        hud_->CreateForLevel(scene_, level_, floatingCameraNode_ != nullptr);

    if (!floatingCameraNode_)
    {
        if (mission_ && hud_ && hud_->GetMinimap())
        {
            mission_->UpdateTransmissionGrid(scene_, level_, hud_->GetMinimap());
            mission_->RefreshMinimapMarkers(scene_, level_, hud_->GetMinimap());
        }
        if (interactions_)
            interactions_->EnsureMenuUi();
        if (movementTuner_)
            movementTuner_->Start();
    }

    overlayCreated_ = true;
}

bool Game::StepSimulation(float timeStep, bool logPlayerHit)
{
    if (options_.runSeconds_ > 0.0f)
    {
        runTime_ += timeStep;
        if (runTime_ >= options_.runSeconds_)
        {
            URHO3D_LOGINFO("Run time reached ({:.0f} s): quitting", options_.runSeconds_);
            if (options_.bot_)
                LogBotSummary("TIMEOUT");
            Quit();
            return false;
        }
    }

    bool tookDamage = false;
    if (health_)
    {
        const float current = health_->GetCurrent();
        if (lastHealthSeen_ >= 0.0f && current < lastHealthSeen_)
        {
            tookDamage = true;
            const float damageAmount = lastHealthSeen_ - current;
            if (hud_)
                hud_->TriggerDamageFlash(damageAmount, health_->GetMax());
            if (logPlayerHit)
            {
                URHO3D_LOGINFO("Player took {:.0f} damage: {:.0f} / {:.0f} hp", damageAmount,
                    current, health_->GetMax());
            }
        }
        lastHealthSeen_ = current;
    }

    UpdateCombat();
    UpdateAbilities(timeStep, tookDamage);

    if (interactions_)
    {
        InteractionContext ctx;
        ctx.scene_ = scene_.Get();
        ctx.input_ = input_.Get();
        ctx.player_ = player_.Get();
        ctx.holder_ = holder_.Get();
        ctx.health_ = health_.Get();
        ctx.progression_ = progression_.Get();
        ctx.viewport_ = viewport_.Get();
        GetEye(ctx.eyePosition_, ctx.eyeDirection_);
        ctx.armor_ = armor_;
        ctx.playerDown_ = playerDown_;
        ctx.botMode_ = options_.bot_;
        ctx.debugMenu_ = options_.debugMenu_;
        ctx.debugTurret_ = options_.debugTurret_;
        interactions_->Update(timeStep, ctx);
    }

    CheckAutoBank();
    UpdateRespawn(timeStep);

    if (mission_)
        mission_->Update(timeStep, scene_, level_);
    if (movementLab_)
        movementLab_->Update(timeStep, player_.Get());

    if (player_)
    {
        const bool turretZoom = interactions_ && interactions_->GetMountedTurret()
            && interactions_->IsTurretZoomed();
        const bool mounted = interactions_ && interactions_->GetMountedTurret() != nullptr;
        player_->SetZoomed(mounted ? turretZoom : IsOnFootZoomed());
    }

    return true;
}

void Game::HandleUpdate(StringHash eventType, VariantMap& eventData)
{
    using namespace Update;
    const float timeStep = eventData[P_TIMESTEP].GetFloat();

    if (menuScreen_)
        menuScreen_->Update();

    if (soundManager_)
        soundManager_->Update(timeStep);

    if (hud_)
    {
        const bool hideVignette = !scene_ || playerDown_ || (menuScreen_ && menuScreen_->IsOpen());
        hud_->UpdateEffects(paused_ ? 0.0f : timeStep, hideVignette);
    }

    if (paused_)
        return;

    const bool stationMenuOpen = interactions_ && interactions_->IsMenuOpen();
    if (!options_.headless_ && !stationMenuOpen)
    {
        auto* engineInput = GetSubsystem<Input>();
        if (engineInput && engineInput->IsMouseVisible() && engineInput->GetMouseButtonPress(MOUSEB_LEFT))
            SetMouseCaptured(true);
    }

    if (!StepSimulation(timeStep, true))
        return;

    if (hud_)
        hud_->UpdateMessages(timeStep);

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

    if (perf_ && perf_->SampleTelemetry(timeStep, player_.Get()))
    {
        Quit();
        return;
    }

    if (options_.fastForward_ > 0 && metrics_ && !metrics_->IsFinished())
    {
        if (auto* physics = scene_->GetComponent<PhysicsWorld>())
        {
            for (int i = 0; i < options_.fastForward_ && !metrics_->IsFinished(); ++i)
                physics->Update(1.0f / 60.0f);
        }
    }
    else if (options_.fastForward_ > 0 && options_.bot_ && scene_
        && mission_ && mission_->IsPlaying())
    {
        constexpr float step = 1.0f / 60.0f;
        for (int i = 0; i < options_.fastForward_ && mission_->IsPlaying(); ++i)
        {
            scene_->Update(step);
            if (!StepSimulation(step, false))
                return;
        }
    }

    if (options_.headless_)
        return;

    if (!viewportCreated_ && (floatingCameraNode_ || (player_ && player_->IsInitialized())))
        CreateViewport();

    if (!overlayCreated_ && viewportCreated_)
        CreateOverlay();

    UpdateFovKick(timeStep);

    const bool mounted = interactions_ && interactions_->GetMountedTurret() != nullptr;
    if (soundManager_ && player_)
    {
        const bool activePlayer = !playerDown_ && !mounted;
        soundManager_->UpdateMovementLoops(timeStep,
            activePlayer && player_->IsThrusting(),
            activePlayer && player_->IsSkiing() && player_->IsOnGround(),
            player_->GetMeasuredHorizontalSpeed());
    }

    const bool onFootZoomed = IsOnFootZoomed();
    const bool anyZoomed = onFootZoomed || (mounted && interactions_->IsTurretZoomed());

    if (viewModel_)
    {
        viewModel_->SetVisible(!thirdPerson_ && !mounted && !playerDown_
            && !(interactions_ && interactions_->IsMenuOpen()) && !onFootZoomed);
    }

    if (hud_)
    {
        HudFrameInput frameInput;
        frameInput.scene_ = scene_.Get();
        frameInput.viewport_ = viewport_.Get();
        frameInput.level_ = &level_;
        frameInput.title_ = title_;
        frameInput.player_ = player_.Get();
        frameInput.health_ = health_.Get();
        frameInput.holder_ = holder_.Get();
        frameInput.repair_ = repair_.Get();
        frameInput.generator_ = mission_ ? mission_->GetGenerator() : nullptr;
        frameInput.transmissionStations_ = mission_ ? &mission_->GetTransmissionStations() : nullptr;
        frameInput.progression_ = progression_.Get();
        frameInput.waves_ = mission_ ? mission_->GetWaveDirector() : nullptr;
        frameInput.perf_ = perf_.Get();
        GetEye(frameInput.eyePosition_, frameInput.eyeDirection_);
        frameInput.healBeaconCooldown_ = healBeaconCooldown_;
        frameInput.recallActive_ = recallActive_;
        frameInput.recallTimer_ = recallTimer_;
        frameInput.recallCooldown_ = recallCooldown_;
        frameInput.anyZoomed_ = anyZoomed;
        frameInput.playerDown_ = playerDown_;
        frameInput.respawnTimer_ = respawnTimer_;
        frameInput.forceMinimap_ = options_.minimap_;
        hud_->RefreshFrame(timeStep, frameInput);
    }
    if (movementTuner_)
        movementTuner_->Refresh(player_.Get(), timeStep);
}

void Game::HandleBeginFrame(StringHash eventType, VariantMap& eventData)
{
    if (perf_)
        perf_->BeginFrame(scene_ && !paused_);
}

void Game::HandlePhysicsPreStep(StringHash eventType, VariantMap& eventData)
{
    using namespace PhysicsPreStep;

    if (perf_)
        perf_->BeginPhysicsStep(scene_ && !paused_);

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
    if (perf_)
        perf_->EndPhysicsStep(scene_ && !paused_);
}

void Game::HandleKeyDown(StringHash eventType, VariantMap& eventData)
{
    using namespace KeyDown;

    const int key = eventData[P_KEY].GetInt();

    if (interactions_ && interactions_->HandleKeyDown(key))
        return;

    if (key == KEY_ESCAPE)
    {
        TogglePause();
        return;
    }

    if (paused_)
        return;

    const bool mounted = interactions_ && interactions_->GetMountedTurret() != nullptr;

    if (key == KEY_BACKSPACE && !playerDown_)
    {
        ResetToSpawn();
    }
    else if (key == KEY_Z)
    {
        ToggleThirdPerson();
    }
    else if (key == KEY_V && !playerDown_ && !mounted)
    {
        zoomToggled_ = !zoomToggled_;
    }
    else if (key == KEY_F2 && perf_)
    {
        const bool quitWhenDone = options_.headless_ && options_.metricsPath_.empty();
        perf_->StartTelemetry("Cache/telemetry.csv", 5.0f, quitWhenDone, player_.Get());
    }
    else if (key == KEY_F1 && hud_)
    {
        hud_->ToggleDebugMode();
    }
    else if (key == KEY_F3 && hud_ && perf_)
    {
        hud_->TogglePerfOverlay(scene_, *perf_);
    }
    else if (key == KEY_F4 && movementTuner_)
    {
        movementTuner_->Toggle();
        Alert(movementTuner_->IsVisible()
            ? "Movement Tuner [F4] ON — Arrows adjust, Enter saves, Home/F9 resets"
            : "Movement Tuner [F4] OFF");
    }
    else if (movementTuner_ && movementTuner_->IsVisible())
    {
        ea::string tunerAlert;
        if (movementTuner_->HandleKeyDown(key, player_.Get(), tunerAlert))
        {
            if (!tunerAlert.empty())
                Alert(tunerAlert);
            return;
        }
    }
    if (movementLab_ && movementLab_->IsActive() && !playerDown_ && !mounted)
    {
        if (key >= KEY_1 && key <= KEY_9)
        {
            const unsigned idx = static_cast<unsigned>(key - KEY_1);
            if (idx < movementLab_->GetZoneCount())
            {
                movementLab_->TeleportToZone(idx, player_.Get());
                return;
            }
        }
        else if (key == KEY_R)
        {
            movementLab_->RetryCurrent(player_.Get());
            return;
        }
    }
    if (key == KEY_K && hud_ && hud_->IsDebugMode() && mission_ && mission_->GetGenerator())
    {
        if (Health* health = mission_->GetGenerator()->GetHealth())
        {
            health->ApplyDamage(health->GetMax() * 0.2f);
            URHO3D_LOGINFO("Generator damaged to {:.0f}%", health->GetFraction() * 100.0f);
        }
    }
    else if (key == KEY_F5 && mission_)
    {
        mission_->SkipToNextWave();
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
    else if (key == KEY_F8 && mission_)
    {
        mission_->TriggerDoomOrDamageCore(player_ ? player_->GetNode() : nullptr);
    }
}

void Game::HandleTargetHit(StringHash eventType, VariantMap& eventData)
{
    using namespace TargetHit;

    Node* attacker = static_cast<Node*>(eventData[P_ATTACKER].GetPtr());
    if (!player_ || attacker != player_->GetNode())
        return;

    const bool killed = eventData[P_KILLED].GetBool();
    if (hud_)
        hud_->TriggerHitmarker(killed);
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

    if (mission_ && hud_)
        mission_->RefreshMinimapMarkers(scene_, level_, hud_->GetMinimap());
}

void Game::HandleHealthDestroyed(StringHash eventType, VariantMap& eventData)
{
    using namespace HealthDestroyed;

    Node* node = static_cast<Node*>(eventData[P_NODE].GetPtr());
    if (!node)
        return;

    if (mission_ && mission_->HandleNodeDestroyed(node, scene_, level_, progression_.Get(),
            hud_ ? hud_->GetMinimap() : nullptr))
        return;

    if (!player_ || node != player_->GetNode())
        return;

    ++botPlayerDeaths_;

    CancelRecall();
    zoomToggled_ = false;
    if (soundManager_)
        soundManager_->StopLoops();
    if (DropCarriedLootAt(player_->GetPosition()))
        Alert("Carried loot dropped at death site (5:00 to retrieve)!");
    if (interactions_)
    {
        interactions_->DismountTurret(player_, viewport_, true);
        interactions_->ForceCloseMenu();
    }
    if (hud_)
        hud_->SetPrompt("");
    playerDown_ = true;
    respawnTimer_ = Tuning::RespawnSeconds;
    player_->SetFrozen(true);
    if (input_)
        input_->SetEnabled(false);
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

void Game::ResetToSpawn()
{
    CancelRecall();
    zoomToggled_ = false;
    if (interactions_)
        interactions_->DismountTurret(player_, viewport_, playerDown_);
    if (player_)
    {
        if (DropCarriedLootAt(player_->GetPosition()))
            Alert("Carried loot dropped before respawn (5:00 to retrieve)!");
        player_->WarpTo(level_.spawnPosition_, level_.spawnYaw_);
    }
    URHO3D_LOGINFO("Reset to spawn");
}

void Game::TeleportQA()
{
    if (!player_ || !scene_)
        return;

    if (movementLab_ && movementLab_->IsActive() && movementLab_->GetZoneCount() > 0)
    {
        const unsigned idx = qaTeleportIndex_ % movementLab_->GetZoneCount();
        ++qaTeleportIndex_;
        movementLab_->TeleportToZone(idx, player_.Get());
        return;
    }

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

    Vector3 snapped = SnapToGroundFromY(scene_, dest.pos_.x_, dest.pos_.z_, 400.0f, 800.0f, dest.pos_.y_);
    if (snapped.y_ != dest.pos_.y_)
        snapped.y_ += 0.5f;

    CancelRecall();
    if (interactions_)
        interactions_->DismountTurret(player_, viewport_, playerDown_);
    player_->WarpTo(snapped, dest.yaw_);
    if (health_)
        health_->SetSpawnProtection(Tuning::SpawnProtectionSeconds);
    Alert(Format("QA [F6]: Teleported to %s", dest.label_.c_str()));
}

void Game::Alert(const ea::string& text)
{
    if (hud_)
        hud_->Alert(text);
    else
        URHO3D_LOGINFO("[alert] {}", text.c_str());
}

void Game::LogBotSummary(const char* outcome)
{
    Structure* generator = mission_ ? mission_->GetGenerator() : nullptr;
    WaveDirector* waves = mission_ ? mission_->GetWaveDirector() : nullptr;
    const float genPct = generator ? generator->GetFraction() * 100.0f : 0.0f;
    const int wavesStarted = waves ? waves->GetWavesStarted() : 0;
    const int wavesTotal = waves ? waves->GetWaveCount() : 0;
    const int liveEnemies = waves ? waves->GetLiveEnemies() : 0;
    const int kills = mission_ ? mission_->GetEnemyKills() : 0;
    URHO3D_LOGINFO(
        "[bot] SUMMARY outcome={} time={:.1f}s waves={}/{} kills={} live={} deaths={} gen={:.0f}%",
        outcome, runTime_, wavesStarted, wavesTotal, kills, liveEnemies, botPlayerDeaths_, genPct);
    if (perf_)
        perf_->LogSummary(scene_);
}

void Game::HandleEndFrame(StringHash eventType, VariantMap& eventData)
{
    if (perf_)
        perf_->EndFrame(scene_ && !paused_);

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

void Game::ToggleThirdPerson()
{
    thirdPerson_ = !thirdPerson_;

    if (thirdPerson_)
        CreateBody();

    if (bodyNode_)
        bodyNode_->SetEnabledRecursive(thirdPerson_);

    if (player_)
        player_->SetThirdPerson(thirdPerson_);

    const bool mounted = interactions_ && interactions_->GetMountedTurret() != nullptr;
    if (viewModel_)
    {
        viewModel_->SetVisible(!thirdPerson_ && !mounted && !playerDown_
            && !(interactions_ && interactions_->IsMenuOpen()) && !IsOnFootZoomed());
    }

    URHO3D_LOGINFO("Camera: {}", thirdPerson_ ? "third person" : "first person");
}

void Game::CreateBody()
{
    if (bodyNode_ || !player_)
        return;

    auto* cache = GetSubsystem<ResourceCache>();
    const float cylinderHeight = Max(0.05f, Tuning::PlayerHeight - Tuning::PlayerDiameter);
    Material* material = materials_ ? materials_->Get("accent") : nullptr;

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
    if (perf_)
    {
        perf_->LogSummary(scene_);
        perf_->StopTelemetry();
    }

    if (auto* engine = GetSubsystem<Engine>())
        engine->Exit();
}

}
