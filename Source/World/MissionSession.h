//
// Mission-level world state: spawns turrets, sockets, launch pads, transmission stations,
// outposts, stronghold, and wave director; tracks Transmission Grid degradation, base alerts,
// minimap markers, and mission win/loss state.
//
#pragma once

#include <EASTL/functional.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Core/Object.h>
#include <Urho3D/Math/Vector3.h>

#include "World/LevelDesc.h"

namespace Urho3D
{
class Node;
class Scene;
}

namespace Nr
{

using namespace Urho3D;

class Enemy;
class MaterialLibrary;
class Minimap;
class Progression;
class Structure;
class WaveDirector;

enum class MissionState
{
    Playing,
    Won,
    Lost,
};

class MissionSession : public Object
{
    URHO3D_OBJECT(MissionSession, Object);

public:
    explicit MissionSession(Context* context);

    /// Spawn all mission entities for `level` into `scene` and initialize waves/objectives.
    void StartLevel(Scene* scene, const LevelDesc& level, MaterialLibrary* materials,
        Progression* progression);
    void Release();

    /// Advance waves (while playing) and base zone/generator alerts.
    void Update(float timeStep, Scene* scene, const LevelDesc& level);

    void UpdateTransmissionGrid(Scene* scene, const LevelDesc& level, Minimap* minimap,
        const ea::string& justDestroyedName = ea::string());
    void RefreshMinimapMarkers(Scene* scene, const LevelDesc& level, Minimap* minimap) const;

    /// Handle E_HEALTH_DESTROYED for mission entities (Enemy, StrongholdCore, Generator, TX).
    /// Returns true if the node belonged to the mission session (so caller need not handle it).
    bool HandleNodeDestroyed(Node* node, Scene* scene, const LevelDesc& level,
        Progression* progression, Minimap* minimap);

    /// QA helpers (F5 / F8).
    void SkipToNextWave();
    void TriggerDoomOrDamageCore(Node* attacker);

    bool IsPlaying() const { return mission_ == MissionState::Playing; }
    MissionState GetState() const { return mission_; }
    bool IsStrongholdCleared(const LevelDesc& level) const;

    int ZoneOf(const LevelDesc& level, const Vector3& position) const;
    bool IsInBankingZone(const LevelDesc& level, const Vector3& position) const;

    Structure* GetGenerator() const { return generator_.Get(); }
    WaveDirector* GetWaveDirector() const { return waves_.Get(); }
    const ea::vector<WeakPtr<Structure>>& GetTransmissionStations() const { return transmissionStations_; }
    int GetEnemyKills() const { return enemyKills_; }

    ea::function<void(const ea::string&)> onAlert;
    ea::function<void(const ea::string&)> onBanner;
    ea::function<void()> onSuitBonusesChanged;
    ea::function<void()> onMarkersDirty;
    /// Invoked once when mission transitions from Playing -> Won or Lost.
    ea::function<void(bool won)> onMissionEnded;

private:
    void CreateTurrets(Scene* scene, const LevelDesc& level, MaterialLibrary* materials);
    void CreateAutoTurretSockets(Scene* scene, const LevelDesc& level, MaterialLibrary* materials);
    void CreateLaunchPads(Scene* scene, const LevelDesc& level, MaterialLibrary* materials);
    void CreateTransmissionStations(Scene* scene, const LevelDesc& level, MaterialLibrary* materials);
    void CreateOutposts(Scene* scene, const LevelDesc& level, MaterialLibrary* materials,
        Progression* progression);
    void CreateStronghold(Scene* scene, const LevelDesc& level, MaterialLibrary* materials);

    void UpdateAlerts(float timeStep, Scene* scene, const LevelDesc& level);
    void CheckStrongholdVictory(const LevelDesc& level);
    void WinMission(const LevelDesc& level);
    void LoseMission();
    void EmitAlert(const ea::string& text) const;

    SharedPtr<WaveDirector> waves_;
    WeakPtr<Structure> generator_;
    WeakPtr<Structure> strongholdCore_;
    WeakPtr<Node> strongholdBeaconNode_;
    WeakPtr<Enemy> boss_;
    ea::vector<WeakPtr<Structure>> transmissionStations_;
    ea::vector<bool> txDestroyedAnnounced_;

    bool strongholdCoreDead_{};
    bool bossDead_{};
    MissionState mission_{MissionState::Playing};
    float courtyardAlertTimer_{};
    float baseAlertTimer_{};
    int lastGeneratorThreshold_{100};
    int enemyKills_{};
};

}
