#include "Ui/HudPresenter.h"

#include <Urho3D/Graphics/Camera.h>
#include <Urho3D/Graphics/Viewport.h>
#include <Urho3D/Input/Input.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Math/Ray.h>
#include <Urho3D/Physics/PhysicsWorld.h>
#include <Urho3D/Physics/RigidBody.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

#include "Combat/Health.h"
#include "Combat/RepairPack.h"
#include "Combat/Weapon.h"
#include "Core/CollisionLayers.h"
#include "Core/PerfMonitor.h"
#include "Core/Tuning.h"
#include "Movement/PlayerController.h"
#include "Ui/DebugOverlay.h"
#include "Ui/EnemyHealthBars.h"
#include "Ui/HudMessages.h"
#include "Ui/PlayerHud.h"
#include "World/AutoTurret.h"
#include "World/Enemy.h"
#include "World/LevelDesc.h"
#include "World/Outpost.h"
#include "World/Progression.h"
#include "World/Structure.h"
#include "World/WaveDirector.h"
#include "World/WorldRegistry.h"

namespace Nr
{

HudPresenter::HudPresenter(Context* context)
    : Object(context)
{
}

void HudPresenter::SetDebugMode(bool debug)
{
    hudDebug_ = debug;
    ApplyHudMode();
}

void HudPresenter::ToggleDebugMode()
{
    if (!overlay_)
        return;
    hudDebug_ = !hudDebug_;
    ApplyHudMode();
    URHO3D_LOGINFO("HUD: {}", hudDebug_ ? "debug" : "player");
}

void HudPresenter::ApplyHudMode()
{
    if (overlay_)
        overlay_->SetVisible(hudDebug_);
    if (playerHud_)
        playerHud_->SetVisible(!hudDebug_);
}

void HudPresenter::CreateForLevel(Scene* scene, const LevelDesc& level, bool floatingCamera)
{
    if (floatingCamera)
        return;

    overlay_ = MakeShared<DebugOverlay>(context_);
    overlay_->Start();

    playerHud_ = MakeShared<PlayerHud>(context_);
    playerHud_->Start();

    enemyBars_ = MakeShared<EnemyHealthBars>(context_);
    enemyBars_->Start();
    ApplyHudMode();

    messages_ = MakeShared<HudMessages>(context_);
    messages_->Start();

    if (level.hasStronghold_)
    {
        minimap_ = MakeShared<Minimap>(context_);
        minimap_->Start(scene, Vector3(0.0f, 0.0f, 0.0f), 2600.0f);
    }
    else if (level.hasBaseZone_)
    {
        minimap_ = MakeShared<Minimap>(context_);
        minimap_->Start(scene, level.baseZone_.centre_);
    }
}

void HudPresenter::Release()
{
    messages_.Reset();
    minimap_.Reset();
    overlay_.Reset();
    playerHud_.Reset();
    enemyBars_.Reset();
    minimapEnemyDots_.clear();
}

void HudPresenter::UpdateEffects(float timeStep, bool hideVignette)
{
    if (playerHud_)
        playerHud_->UpdateEffects(timeStep, hideVignette);
}

void HudPresenter::UpdateMessages(float timeStep)
{
    if (messages_)
        messages_->Update(timeStep);
}

void HudPresenter::Alert(const ea::string& text)
{
    if (messages_)
        messages_->Add(text);
    else
        URHO3D_LOGINFO("[alert] {}", text.c_str());
}

void HudPresenter::SetPrompt(const ea::string& text)
{
    if (messages_)
        messages_->SetPrompt(text);
}

void HudPresenter::SetBanner(const ea::string& text)
{
    if (messages_)
        messages_->SetBanner(text);
}

void HudPresenter::TriggerHitmarker(bool killed)
{
    if (overlay_)
        overlay_->TriggerHitmarker(killed);
}

void HudPresenter::TriggerDamageFlash(float damageAmount, float maxHealth)
{
    if (playerHud_)
        playerHud_->TriggerDamageFlash(damageAmount, maxHealth);
}

void HudPresenter::TogglePerfOverlay(Scene* scene, PerfMonitor& perf)
{
    if (!overlay_)
        return;

    overlay_->TogglePerfVisible();
    if (overlay_->IsPerfVisible())
    {
        perf.RefreshSceneCounts(scene);
        overlay_->UpdatePerf(perf.ComputeSnapshot(), minimap_ && minimap_->IsVisible());
    }
    URHO3D_LOGINFO("Perf overlay: {}", overlay_->IsPerfVisible() ? "on" : "off");
}

void HudPresenter::RefreshFrame(float timeStep, const HudFrameInput& input)
{
    if (overlay_)
    {
        overlay_->SetZoomed(input.anyZoomed_);
        overlay_->Update(timeStep);
    }

    if (overlay_ && input.player_ && hudDebug_)
    {
        overlay_->Refresh(*input.player_, input.title_, timeStep, input.holder_, input.health_,
            input.generator_, input.repair_);
    }

    if (playerHud_ && input.player_ && !hudDebug_)
    {
        HudProgressionState progState;
        if (input.progression_)
        {
            progState.credits_ = input.progression_->GetBankedCredits();
            progState.bankedCredits_ = input.progression_->GetBankedCredits();
            progState.carriedCredits_ = input.progression_->GetCarriedCredits();
            progState.carriedBlueprints_ = input.progression_->GetCarriedBlueprintCount();
            progState.turretKitName_ = Progression::GetTurretName(input.progression_->GetSelectedTurret());
            progState.unlockedBlueprints_ = input.progression_->GetUnlockedCount();
            progState.totalBlueprints_ = Progression::GetTotalCount();
            progState.healingBeaconUnlocked_ = input.progression_->IsUnlocked(BlueprintId::HealingBeacon);
        }
        progState.healingBeaconCooldown_ = input.healBeaconCooldown_;
        progState.recallActive_ = input.recallActive_;
        progState.recallRemaining_ = input.recallTimer_;
        progState.recallProgress_ = input.recallActive_
            ? Clamp(1.0f - (input.recallTimer_ / Tuning::RecallChannelSeconds), 0.0f, 1.0f)
            : 0.0f;
        progState.recallCooldown_ = input.recallCooldown_;
        progState.zoomed_ = input.anyZoomed_;
        progState.hasGenerator_ = (input.generator_ != nullptr);
        progState.generatorFraction_ = input.generator_ ? input.generator_->GetFraction() : 0.0f;

        if (input.transmissionStations_)
        {
            for (const WeakPtr<Structure>& weakTx : *input.transmissionStations_)
            {
                Structure* tx = weakTx.Get();
                if (!tx || !tx->GetNode())
                    continue;
                HudProgressionState::TxStatus status;
                status.name_ = tx->GetNode()->GetName();
                status.alive_ = tx->GetHealth() && tx->GetHealth()->IsAlive();
                status.fraction_ = status.alive_ ? tx->GetFraction() : 0.0f;
                progState.transmissionStations_.push_back(status);
            }
        }

        if (input.level_ && !input.level_->outposts_.empty())
        {
            const Vector3 playerPos = input.player_->GetPosition();
            if (auto* registry = WorldRegistry::Get(input.scene_))
            {
                for (Outpost* outpost : registry->GetOutposts())
                {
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
        }

        progState.playerDown_ = input.playerDown_;
        progState.respawnRemaining_ = input.respawnTimer_;
        progState.spawnProtectionRemaining_ = input.health_ ? input.health_->GetSpawnProtectionRemaining() : 0.0f;
        if (input.waves_)
        {
            progState.currentWave_ = input.waves_->GetCurrentWaveNumber();
            progState.totalWaves_ = input.waves_->GetTotalWaves();
            progState.liveEnemies_ = input.waves_->GetLiveEnemyCount();
            progState.nextWaveSeconds_ = input.waves_->GetNextWaveCountdown();
            progState.waveInProgress_ = progState.currentWave_ > 0 && progState.liveEnemies_ > 0;
            progState.doomWaveActive_ = input.waves_->IsDoomWaveActive();
        }
        progState.showProgression_ = input.level_ && (input.level_->hasStronghold_
            || !input.level_->turretSockets_.empty() || !input.level_->outposts_.empty());
        playerHud_->Refresh(input.health_, input.player_->GetEnergyFraction(), input.holder_, &progState);
    }

    UpdateEnemyBars(input);
    UpdateMinimap(input);

    if (overlay_ && overlay_->IsPerfVisible() && input.perf_)
    {
        input.perf_->UpdatePeriodicCounts(input.scene_, timeStep);
        overlay_->UpdatePerf(input.perf_->ComputeSnapshot(), minimap_ && minimap_->IsVisible());
    }
}

void HudPresenter::UpdateEnemyBars(const HudFrameInput& input)
{
    if (!enemyBars_ || !input.scene_ || !input.viewport_)
        return;

    ea::vector<EnemyBarInput> bars;
    Camera* camera = input.viewport_->GetCamera();
    if (!camera)
    {
        enemyBars_->Refresh(nullptr, bars);
        return;
    }

    Enemy* aimed = nullptr;
    Structure* aimedStructure = nullptr;
    AutoTurret* aimedTurret = nullptr;
    if (auto* physics = input.scene_->GetComponent<PhysicsWorld>())
    {
        PhysicsRaycastResult result;
        physics->RaycastSingle(result, Ray(input.eyePosition_, input.eyeDirection_), 300.0f,
            Layer::World | Layer::Enemy);
        Node* hitNode = result.body_ ? result.body_->GetNode() : nullptr;
        aimed = hitNode ? hitNode->GetComponent<Enemy>() : nullptr;
        Node* cursor = hitNode;
        for (int depth = 0; depth < 3 && cursor && !aimedStructure; ++depth, cursor = cursor->GetParent())
            aimedStructure = cursor->GetComponent<Structure>();

        if (!aimedStructure)
        {
            PhysicsRaycastResult playerLayerResult;
            physics->RaycastSingle(playerLayerResult, Ray(input.eyePosition_, input.eyeDirection_), 300.0f,
                Layer::World | Layer::Player);
            Node* plHit = playerLayerResult.body_ ? playerLayerResult.body_->GetNode() : nullptr;
            if (plHit && (!input.player_ || plHit != input.player_->GetNode()))
            {
                Node* plCursor = plHit;
                for (int depth = 0; depth < 3 && plCursor && !aimedStructure && !aimedTurret;
                     ++depth, plCursor = plCursor->GetParent())
                {
                    if (auto* st = plCursor->GetComponent<Structure>();
                        st && st->GetRole() == StructureRole::TransmissionStation)
                    {
                        aimedStructure = st;
                    }
                    else if (auto* at = plCursor->GetComponent<AutoTurret>();
                             at && at->GetFaction() == TurretFaction::Friendly && at->IsBuilt())
                    {
                        aimedTurret = at;
                    }
                }
            }
        }
    }

    if (input.generator_ && input.generator_->GetHealth() && input.generator_->GetHealth()->IsAlive())
    {
        const bool generatorAimed = (aimedStructure == input.generator_);
        if (generatorAimed || input.generator_->GetDamageFlash() > 0.0f)
        {
            EnemyBarInput genBar;
            genBar.anchor_ = input.generator_->GetNode()->GetWorldPosition()
                + Vector3(0.0f, input.generator_->GetBarHeightOffset(), 0.0f);
            genBar.fraction_ = input.generator_->GetFraction();
            bars.push_back(genBar);
        }
    }

    if (input.transmissionStations_)
    {
        for (const WeakPtr<Structure>& weakTx : *input.transmissionStations_)
        {
            Structure* tx = weakTx.Get();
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
    }

    if (auto* registry = WorldRegistry::Get(input.scene_))
    {
        for (AutoTurret* turret : registry->GetAutoTurrets())
        {
            if (!turret || turret->GetFaction() != TurretFaction::Friendly || !turret->IsBuilt())
                continue;
            Health* hp = turret->GetHealth();
            if (!hp || !hp->IsAlive() || !turret->GetNode())
                continue;
            if (turret != aimedTurret && turret->GetDamageFlash() <= 0.0f)
                continue;

            EnemyBarInput tBar;
            tBar.anchor_ = turret->GetNode()->GetWorldPosition() + Vector3(0.0f, 2.4f, 0.0f);
            tBar.fraction_ = hp->GetFraction();
            bars.push_back(tBar);
        }

        for (Enemy* enemy : registry->GetEnemies())
        {
            Node* node = enemy ? enemy->GetNode() : nullptr;
            if (!node || !enemy->IsAlive())
                continue;
            if (enemy != aimed && enemy->GetDamageFlash() <= 0.0f)
                continue;

            EnemyBarInput bar;
            bar.anchor_ = node->GetWorldPosition() + Vector3(0.0f, enemy->GetHeight() + 0.35f, 0.0f);
            bar.fraction_ = enemy->GetHealthFraction();
            bars.push_back(bar);
        }
    }

    enemyBars_->Refresh(camera, bars);
}

void HudPresenter::UpdateMinimap(const HudFrameInput& input)
{
    if (!minimap_)
        return;

    auto* engineInput = GetSubsystem<Input>();
    const bool shown = input.forceMinimap_ || (engineInput && engineInput->GetKeyDown(KEY_TAB));
    minimap_->SetVisible(shown);
    if (!shown)
        return;

    if (input.player_)
        minimap_->UpdateMarker(input.player_->GetPosition(), input.player_->GetYaw());

    minimapEnemyDots_.clear();
    if (auto* registry = WorldRegistry::Get(input.scene_))
    {
        for (Enemy* enemy : registry->GetEnemies())
        {
            Node* eNode = enemy ? enemy->GetNode() : nullptr;
            if (!eNode || !enemy->IsAlive())
                continue;
            minimapEnemyDots_.push_back(EnemyMinimapDot{
                eNode->GetWorldPosition(),
                enemy->GetKind() == EnemyKind::Swarmer });
        }
    }
    minimap_->UpdateEnemies(minimapEnemyDots_);
}

}
