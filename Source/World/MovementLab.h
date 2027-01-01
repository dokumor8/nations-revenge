//
// Interactive Movement Perfection Lab controller: manages named terrain zones (1..5 teleport),
// glowing start/checkpoint/target pads snapped cleanly to ground, live trial timers, landing-stop
// accuracy checks, personal bests, and a compact top-center Lab HUD bar.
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
class BorderImage;
class Material;
class Node;
class Scene;
class Text;
}

namespace Nr
{

using namespace Urho3D;

class MaterialLibrary;
class PlayerController;

class MovementLab : public Object
{
    URHO3D_OBJECT(MovementLab, Object);

public:
    explicit MovementLab(Context* context);
    ~MovementLab() override;

    /// Populate trial markers and HUD for a level. No-op if the level defines no lab zones or trials.
    void Start(Scene* scene, const LevelDesc& level, MaterialLibrary* materials, bool createUi);
    void Release();

    bool IsActive() const { return !zones_.empty() || !trials_.empty(); }
    unsigned GetZoneCount() const { return zones_.size(); }
    unsigned GetTrialCount() const { return trials_.size(); }

    /// Warp the player to a named lab zone (0-indexed) and arm its associated trial if any.
    bool TeleportToZone(unsigned zoneIndex, PlayerController* player);
    /// Warp back to the current trial's start (or active zone start) for instant retry [R].
    bool RetryCurrent(PlayerController* player);
    /// Start a specific trial by index (also used by deterministic self-tests).
    bool BeginTrial(unsigned trialIndex, PlayerController* player, bool warpToStart);

    /// Tick active trial proximity, checkpoint tags, stop-inside-mark checks, and Lab HUD text.
    void Update(float timeStep, const PlayerController* player);

    int GetActiveTrialIndex() const { return activeTrial_; }
    unsigned GetActiveCheckpointIndex() const { return activeCheckpoint_; }
    float GetElapsedTime() const { return elapsedTime_; }
    float GetPeakSpeed() const { return peakSpeed_; }
    float GetBestTime(unsigned trialIndex) const;
    int GetCompletedCount(unsigned trialIndex) const;

    ea::function<void(const ea::string&)> onAlert;

private:
    struct CheckpointVisual
    {
        Vector3 position_;
        WeakPtr<Node> padNode_;
        WeakPtr<Node> beaconNode_;
    };

    struct TrialRuntime
    {
        MovementTrialDesc desc_;
        Vector3 resolvedStart_;
        WeakPtr<Node> startPad_;
        WeakPtr<Node> startBeacon_;
        ea::vector<CheckpointVisual> checkpoints_;
        float bestTime_{-1.0f};
        int completions_{0};
    };

    void CreateUi();
    void UpdateMarkerHighlights();
    void RefreshHud(const PlayerController* player);
    void BuildPadVisual(Scene* scene, const ea::string& name, const Vector3& pos, float radius,
        float beaconHeight, Material* mat, WeakPtr<Node>& outPad, WeakPtr<Node>& outBeacon);

    ea::vector<LabZoneDesc> zones_;
    ea::vector<TrialRuntime> trials_;
    WeakPtr<Scene> scene_;
    MaterialLibrary* materials_{};

    int activeZone_{0};
    int activeTrial_{-1};
    unsigned activeCheckpoint_{0};
    float elapsedTime_{0.0f};
    float peakSpeed_{0.0f};
    float insideStartCooldown_{0.0f};
    float lastFinishTime_{-1.0f};
    float lastFinishPeak_{0.0f};
    ea::string lastFinishName_;
    float finishBannerTimer_{0.0f};

    SharedPtr<BorderImage> panel_;
    SharedPtr<Text> text_;
};

}
