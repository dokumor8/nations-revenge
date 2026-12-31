#include "World/MissionSession.h"

#include <cmath>

#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

#include "Combat/Health.h"
#include "Core/MaterialLibrary.h"
#include "Ui/DebugOverlay.h"
#include "Ui/Minimap.h"
#include "World/AutoTurret.h"
#include "World/Enemy.h"
#include "World/LaunchPad.h"
#include "World/Outpost.h"
#include "World/Progression.h"
#include "World/Structure.h"
#include "World/Turret.h"
#include "World/WaveDirector.h"
#include "World/WorldQueries.h"
#include "World/WorldRegistry.h"

namespace Nr
{

MissionSession::MissionSession(Context* context)
    : Object(context)
{
}

void MissionSession::EmitAlert(const ea::string& text) const
{
    if (onAlert)
        onAlert(text);
    else
        URHO3D_LOGINFO("[alert] {}", text.c_str());
}

void MissionSession::Release()
{
    waves_.Reset();
    generator_.Reset();
    strongholdCore_.Reset();
    strongholdBeaconNode_.Reset();
    boss_.Reset();
    transmissionStations_.clear();
    txDestroyedAnnounced_.clear();
    strongholdCoreDead_ = false;
    bossDead_ = false;
    mission_ = MissionState::Playing;
    courtyardAlertTimer_ = 0.0f;
    baseAlertTimer_ = 0.0f;
    lastGeneratorThreshold_ = 100;
    enemyKills_ = 0;
}

void MissionSession::StartLevel(Scene* scene, const LevelDesc& level, MaterialLibrary* materials,
    Progression* progression)
{
    Release();
    if (!scene)
        return;

    if (auto* registry = WorldRegistry::Get(scene))
    {
        for (Structure* structure : registry->GetStructures())
        {
            if (structure && structure->IsCritical())
                generator_ = structure;
        }
    }
    if (!generator_)
        URHO3D_LOGWARNING("Level has no critical structure: there is nothing to lose");

    CreateTurrets(scene, level, materials);
    CreateAutoTurretSockets(scene, level, materials);
    CreateLaunchPads(scene, level, materials);
    CreateTransmissionStations(scene, level, materials);
    CreateOutposts(scene, level, materials, progression);
    CreateStronghold(scene, level, materials);

    if (generator_ && !level.waves_.waves_.empty())
    {
        const WaveSchedule& waveSchedule = level.waves_;
        waves_ = MakeShared<WaveDirector>(context_);
        waves_->Setup(scene, generator_->GetNode(),
            BuildEnemyPaths(level, waveSchedule.spawnDistance_), waveSchedule);
        waves_->SetDoomWaveEnabled(level.hasStronghold_, level.doomWaveDelay_);
        waves_->onWaveStarted = [this](const ea::string& directions, int wave, int total)
        {
            EmitAlert(Format("Assault drop-squads %d/%d — %s", wave, total, directions.c_str()));
        };
        waves_->onDoomWave = [this]()
        {
            EmitAlert("DOOM WAVE — THE BOSS MARCHES ON YOUR BASE!");
        };
        if (!level.hasStronghold_)
        {
            const LevelDesc* levelPtr = &level;
            waves_->onCompleted = [this, levelPtr]() { WinMission(*levelPtr); };
        }
    }
}

void MissionSession::CreateTurrets(Scene* scene, const LevelDesc& level, MaterialLibrary* materials)
{
    if (!scene || !materials)
        return;

    unsigned count = 0;
    for (const TurretDesc& desc : level.turrets_)
    {
        Node* node = scene->CreateChild("Turret");
        node->SetPosition(desc.position_);

        auto* turret = node->CreateComponent<Turret>();
        if (!turret)
            continue;

        turret->Setup(desc, *materials);
        ++count;
    }

    if (count > 0)
        URHO3D_LOGINFO("{} gun emplacements ready (E to climb in)", count);
}

void MissionSession::CreateAutoTurretSockets(Scene* scene, const LevelDesc& level,
    MaterialLibrary* materials)
{
    if (!scene)
        return;

    unsigned count = 0;
    for (const TurretSocketDesc& desc : level.turretSockets_)
    {
        Node* node = CreateAutoTurretSocket(scene, desc, materials);
        if (node && node->GetComponent<AutoTurret>())
            ++count;
    }

    if (count > 0)
        URHO3D_LOGINFO("{} auto-turret sockets ready (E to build/upgrade, T to cycle kit)", count);
}

void MissionSession::CreateLaunchPads(Scene* scene, const LevelDesc& level,
    MaterialLibrary* materials)
{
    if (!scene)
        return;

    unsigned count = 0;
    for (const LaunchPadDesc& desc : level.launchPads_)
    {
        Node* node = CreateLaunchPad(scene, desc, materials);
        if (node && node->GetComponent<LaunchPad>())
            ++count;
    }

    if (count > 0)
        URHO3D_LOGINFO("{} launch pads ready (step/ski to launch, E to upgrade)", count);
}

void MissionSession::CreateTransmissionStations(Scene* scene, const LevelDesc& level,
    MaterialLibrary* materials)
{
    transmissionStations_.clear();
    txDestroyedAnnounced_.clear();
    AutoTurret::SetGridRateMultiplier(scene, 1.0f);
    if (!scene || level.transmissionStations_.empty())
        return;

    for (const TransmissionStationDesc& tx : level.transmissionStations_)
    {
        Node* txNode = CreateTransmissionStation(scene, tx.name_, tx.position_, tx.health_,
            materials);
        if (auto* st = txNode ? txNode->GetComponent<Structure>() : nullptr)
        {
            transmissionStations_.push_back(WeakPtr<Structure>(st));
            txDestroyedAnnounced_.push_back(false);
        }
    }

    if (!transmissionStations_.empty())
        URHO3D_LOGINFO("{} Transmission Stations online", transmissionStations_.size());
}

void MissionSession::CreateOutposts(Scene* scene, const LevelDesc& level, MaterialLibrary* materials,
    Progression* progression)
{
    if (!scene)
        return;

    for (int i = 0; i < static_cast<int>(level.outposts_.size()); ++i)
    {
        const OutpostDesc& desc = level.outposts_[static_cast<unsigned>(i)];
        Node* node = CreateOutpost(scene, desc, progression, materials, i);
        if (auto* outpost = node ? node->GetComponent<Outpost>() : nullptr)
        {
            outpost->onCleared = [this](const ea::string& message, bool blueprintUnlocked)
            {
                if (!message.empty())
                    EmitAlert(message);
                if (onMarkersDirty)
                    onMarkersDirty();
                if (blueprintUnlocked && onSuitBonusesChanged)
                    onSuitBonusesChanged();
            };
        }
    }

    if (!level.outposts_.empty())
        URHO3D_LOGINFO("{} two-layer enemy outposts spawned", level.outposts_.size());
}

void MissionSession::CreateStronghold(Scene* scene, const LevelDesc& level,
    MaterialLibrary* materials)
{
    if (!scene || !level.hasStronghold_)
        return;

    const StrongholdDesc& sh = level.stronghold_;
    Node* coreNode = CreateStrongholdCore(scene, sh.name_, sh.corePosition_, sh.coreHealth_,
        materials);
    strongholdCore_ = coreNode ? coreNode->GetComponent<Structure>() : nullptr;
    strongholdBeaconNode_ = CreateStrongholdBeacon(scene, sh.corePosition_, materials);
    strongholdCoreDead_ = false;
    bossDead_ = false;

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
    Node* bossNode = CreateEnemy(scene, bossDesc, { sh.bossPosition_ }, genNode,
        materials ? materials->Get("boss") : nullptr);
    boss_ = bossNode ? bossNode->GetComponent<Enemy>() : nullptr;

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
        const Vector3 rawPos = sh.bossPosition_ + Vector3(cosf(angle) * radius, 0.0f, sinf(angle) * radius * 0.7f);
        const Vector3 pos = SnapToGroundFromY(scene, rawPos.x_, rawPos.z_, 300.0f, 600.0f, rawPos.y_);
        Material* bodyMat = materials
            ? materials->Get(ed.kind_ == EnemyKind::Rookie ? "enemyRookie" : "enemyElite")
            : nullptr;
        CreateEnemy(scene, ed, { pos }, genNode, bodyMat);
    }

    URHO3D_LOGINFO("Stronghold '{}' ready (Core {:.0f} HP, Boss {:.0f} HP, {} garrison)",
        sh.name_.c_str(), sh.coreHealth_, sh.bossHealth_, count);
}

void MissionSession::Update(float timeStep, Scene* scene, const LevelDesc& level)
{
    if (waves_ && mission_ == MissionState::Playing)
        waves_->Update(timeStep);

    UpdateAlerts(timeStep, scene, level);
}

void MissionSession::UpdateTransmissionGrid(Scene* scene, const LevelDesc& level, Minimap* minimap,
    const ea::string& justDestroyedName)
{
    const Vector3 baseCenter = level.hasBaseZone_
        ? level.baseZone_.centre_
        : (generator_ ? generator_->GetNode()->GetWorldPosition() : Vector3::ZERO);

    if (transmissionStations_.empty())
    {
        AutoTurret::SetGridRateMultiplier(scene, 1.0f);
        if (minimap)
            minimap->SetRadarLimited(false, baseCenter, 250.0f);
        return;
    }

    int aliveCount = 0;
    for (const WeakPtr<Structure>& weakTx : transmissionStations_)
    {
        if (weakTx && weakTx->GetHealth() && weakTx->GetHealth()->IsAlive())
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
            EmitAlert(Format("WARNING: %s DESTROYED! Auto-Turret fire rate -25%%!", justDestroyedName.c_str()));
    }
    else
    {
        mult = 0.50f;
        radarLimited = true;
        if (!justDestroyedName.empty())
            EmitAlert("ALL TRANSMISSION STATIONS LOST! Auto-Turrets at 50% & long-range radar offline!");
    }

    AutoTurret::SetGridRateMultiplier(scene, mult);
    if (minimap)
        minimap->SetRadarLimited(radarLimited, baseCenter, 250.0f);
}

void MissionSession::RefreshMinimapMarkers(Scene* scene, const LevelDesc& level,
    Minimap* minimap) const
{
    if (!minimap || !scene)
        return;
    if (!level.hasStronghold_ && level.outposts_.empty() && transmissionStations_.empty())
        return;

    ea::vector<MinimapMarker> markers = CollectOutpostMinimapMarkers(scene, level, IsStrongholdCleared(level));
    for (const WeakPtr<Structure>& weakTx : transmissionStations_)
    {
        Structure* tx = weakTx.Get();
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
    minimap->SetMarkers(markers);
}

bool MissionSession::IsStrongholdCleared(const LevelDesc& level) const
{
    if (!level.hasStronghold_)
        return false;
    const bool coreDead = strongholdCoreDead_ || !strongholdCore_ || strongholdCore_->IsDestroyed()
        || (strongholdCore_->GetHealth() && !strongholdCore_->GetHealth()->IsAlive());
    const bool bossDead = bossDead_ || !boss_ || !boss_->IsAlive();
    return coreDead && bossDead;
}

void MissionSession::CheckStrongholdVictory(const LevelDesc& level)
{
    if (!level.hasStronghold_ || mission_ != MissionState::Playing)
        return;

    if (IsStrongholdCleared(level))
        WinMission(level);
}

void MissionSession::WinMission(const LevelDesc& level)
{
    if (mission_ != MissionState::Playing)
        return;

    mission_ = MissionState::Won;
    URHO3D_LOGINFO("Mission complete: {}",
        level.hasStronghold_ ? "Enemy Stronghold and Boss destroyed" : "every wave is cleared");
    EmitAlert("MISSION COMPLETE");
    if (onBanner)
        onBanner("MISSION COMPLETE");
    if (onMissionEnded)
        onMissionEnded(true);
}

void MissionSession::LoseMission()
{
    if (mission_ != MissionState::Playing)
        return;

    mission_ = MissionState::Lost;
    URHO3D_LOGINFO("Mission failed: the generator is destroyed");
    EmitAlert("GENERATOR DESTROYED");
    if (onBanner)
        onBanner("GENERATOR DESTROYED");
    if (onMissionEnded)
        onMissionEnded(false);
}

bool MissionSession::HandleNodeDestroyed(Node* node, Scene* scene, const LevelDesc& level,
    Progression* progression, Minimap* minimap)
{
    if (!node)
        return false;

    if (Enemy* enemy = node->GetComponent<Enemy>())
    {
        ++enemyKills_;
        if (progression)
            progression->AddCredits(Enemy::GetKillCredits(enemy->GetKind()));
        if (boss_ && enemy == boss_.Get())
        {
            bossDead_ = true;
            EmitAlert("Dreadnought Boss defeated!");
            RefreshMinimapMarkers(scene, level, minimap);
            CheckStrongholdVictory(level);
        }
        return true;
    }

    if (strongholdCore_ && node == strongholdCore_->GetNode())
    {
        strongholdCoreDead_ = true;
        EmitAlert("Enemy Stronghold Core destroyed!");
        if (strongholdBeaconNode_)
        {
            Vector3 pos = strongholdBeaconNode_->GetWorldPosition();
            pos.y_ = level.stronghold_.corePosition_.y_ + 13.0f;
            strongholdBeaconNode_->SetWorldPosition(pos);
            strongholdBeaconNode_->SetScale(Vector3(1.2f, 34.0f, 1.2f));
        }
        RefreshMinimapMarkers(scene, level, minimap);
        CheckStrongholdVictory(level);
        return true;
    }

    if (generator_ && node == generator_->GetNode())
    {
        LoseMission();
        return true;
    }

    for (unsigned i = 0; i < transmissionStations_.size(); ++i)
    {
        if (transmissionStations_[i] && transmissionStations_[i]->GetNode() == node
            && !txDestroyedAnnounced_[i])
        {
            txDestroyedAnnounced_[i] = true;
            UpdateTransmissionGrid(scene, level, minimap, node->GetName());
            RefreshMinimapMarkers(scene, level, minimap);
            return true;
        }
    }

    return false;
}

void MissionSession::SkipToNextWave()
{
    if (waves_ && mission_ == MissionState::Playing)
    {
        waves_->SkipToNextWave();
        EmitAlert("QA [F5]: Skipped to next wave");
    }
}

void MissionSession::TriggerDoomOrDamageCore(Node* attacker)
{
    if (mission_ != MissionState::Playing)
        return;

    if (waves_ && !waves_->IsDoomWaveActive())
    {
        waves_->TriggerDoomWave();
        EmitAlert("QA [F8]: Boss Doom Wave triggered!");
    }
    else if (strongholdCore_ && strongholdCore_->GetHealth() && strongholdCore_->GetHealth()->IsAlive())
    {
        Health* hp = strongholdCore_->GetHealth();
        hp->ApplyDamage(hp->GetMax() * 0.35f, attacker);
        EmitAlert(Format("QA [F8]: Stronghold Core damaged to %.0f%%", hp->GetFraction() * 100.0f));
    }
}

int MissionSession::ZoneOf(const LevelDesc& level, const Vector3& position) const
{
    if (!level.hasBaseZone_)
        return 0;

    const BaseZoneDesc& zone = level.baseZone_;
    const float x = Abs(position.x_ - zone.centre_.x_);
    const float z = Abs(position.z_ - zone.centre_.z_);
    if (x <= zone.buildingHalf_.x_ && z <= zone.buildingHalf_.y_)
        return 2;
    if (x <= zone.courtyardHalf_.x_ && z <= zone.courtyardHalf_.y_)
        return 1;
    return 0;
}

bool MissionSession::IsInBankingZone(const LevelDesc& level, const Vector3& position) const
{
    if (level.hasBaseZone_)
    {
        const BaseZoneDesc& zone = level.baseZone_;
        return Abs(position.x_ - zone.centre_.x_) <= zone.courtyardHalf_.x_
            && Abs(position.z_ - zone.centre_.z_) <= zone.courtyardHalf_.y_
            && position.y_ <= zone.centre_.y_ + 25.0f;
    }
    return (position - level.spawnPosition_).Length() <= 20.0f;
}

void MissionSession::UpdateAlerts(float timeStep, Scene* scene, const LevelDesc& level)
{
    courtyardAlertTimer_ = Max(0.0f, courtyardAlertTimer_ - timeStep);
    baseAlertTimer_ = Max(0.0f, baseAlertTimer_ - timeStep);

    auto* registry = WorldRegistry::Get(scene);
    if (!registry || !level.hasBaseZone_)
        return;

    for (Enemy* enemy : registry->GetEnemies())
    {
        Node* node = enemy ? enemy->GetNode() : nullptr;
        if (!node || !enemy->IsAlive())
            continue;

        const int zone = ZoneOf(level, node->GetWorldPosition());
        const int previous = enemy->GetZone();
        enemy->SetZone(zone);
        if (zone <= previous)
            continue;

        if (zone == 1 && courtyardAlertTimer_ <= 0.0f)
        {
            EmitAlert("Enemies in the courtyard");
            courtyardAlertTimer_ = 10.0f;
        }
        if (zone == 2 && baseAlertTimer_ <= 0.0f)
        {
            EmitAlert("Enemies in the base");
            baseAlertTimer_ = 5.0f;
        }
    }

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
            EmitAlert(Format("Generator HP %d%%", crossed));
        }
    }
}

}
