//
// Tiered two-layer Enemy Outpost on the East/West flanks:
// - Outer Layer ("Skim & Zoom"): exposed relay cache that must be destroyed by weapon damage
//   (can be blasted from afar), dropping high-speed-snatchable CreditPickups, a HealPack, and a
//   WeaponDrop on the pad.
// - Inner Layer ("Control Point"): 3-walled + roofed vault bunker sunk ~10 m into hillside,
//   housing an indestructible Tribes-style tug-of-war capture beacon (orange -> blue) with pooled
//   3D tether beams, 10 s doorway reinforcement spawns (with alive cap), enemy outpost turrets on
//   Tier 2-3, and carried blueprint/credit rewards upon reaching 100%.
//
#pragma once

#include <EASTL/functional.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Math/Color.h>
#include <Urho3D/Math/Vector3.h>
#include <Urho3D/Scene/LogicComponent.h>

#include "Ui/Minimap.h"
#include "World/LevelDesc.h"

namespace Urho3D
{
class Material;
class Node;
class Scene;
}

namespace Nr
{

using namespace Urho3D;

class Health;
class MaterialLibrary;
class Progression;

class Outpost : public LogicComponent
{
    URHO3D_OBJECT(Outpost, LogicComponent);

public:
    static constexpr float CaptureRadius = 11.5f;
    static constexpr float CaptureVerticalMargin = 8.0f;

    explicit Outpost(Context* context);
    static void RegisterObject(Context* context);

    void Setup(const OutpostDesc& desc, Progression* progression, MaterialLibrary* materials,
        int outpostIndex = -1);

    void SetOutpostIndex(int index) { outpostIndex_ = index; }
    int GetOutpostIndex() const { return outpostIndex_; }

    /// Reset this outpost to enemy-controlled state after its dropped carried loot expired (5 min).
    void RestoreFromExpiry();

    void Start() override;
    void Update(float timeStep) override;

    const OutpostDesc& GetDesc() const { return desc_; }
    const Vector3& GetOuterPosition() const { return outerSnappedPos_; }
    const Vector3& GetInnerPosition() const { return innerSnappedPos_; }
    bool IsOuterCleared() const { return outerCleared_; }
    bool IsInnerCleared() const { return innerCleared_; }
    float GetCaptureProgress() const { return captureProgress_; }

    /// Query HUD capture status for this outpost relative to `playerPos`.
    /// Returns true when the HUD capture bar should be displayed for this outpost.
    bool GetCaptureHudInfo(const Vector3& playerPos, bool& outInZone, float& outProgress,
        bool& outContested, bool& outLosing, int& outDefenders, ea::string& outName) const;

    MinimapMarker GetMinimapMarker() const;
    static Color ColorForCategory(RewardCategory category);
    static const char* CategoryLabel(RewardCategory category);

    /// Callback invoked when the outer relay or inner control point is cleared.
    ea::function<void(const ea::string& message, bool blueprintUnlocked)> onCleared;

protected:
    void OnSceneSet(Scene* previousScene, Scene* scene) override;

private:
    Vector3 SnapToTerrain(const Vector3& pos) const;
    Vector3 SnapToFloorInside(const Vector3& pos, float maxProbeY) const;
    void BuildOuterLayer();
    void BuildInnerLayer();
    void BuildEnemyTurrets();
    void BuildTethers();
    void BuildSkyBeacon();
    void SpawnDefenders(const Vector3& anchor, int count);
    void SpawnReinforcements(int count);
    void CompleteOuterLayer();
    void CompleteInnerLayer();

    OutpostDesc desc_;
    int outpostIndex_{-1};
    Vector3 outerSnappedPos_;
    Vector3 innerSnappedPos_;
    bool outerCleared_{false};
    bool innerCleared_{false};

    float captureProgress_{0.0f};
    int enemiesInZoneCount_{0};
    float defenderSpawnTimer_{10.0f};
    float enemyScanTimer_{0.0f};
    unsigned lastSceneChildCount_{0};
    bool zoneRingBlue_{false};

    WeakPtr<Progression> progression_;
    WeakPtr<MaterialLibrary> materials_;
    WeakPtr<Node> player_;
    WeakPtr<Node> outerNode_;
    WeakPtr<Health> outerHealth_;
    WeakPtr<Node> innerCoreNode_;
    SharedPtr<Material> innerBeaconMaterial_;
    WeakPtr<Node> zoneRingNode_;
    SharedPtr<Material> zoneRingMaterial_;
    WeakPtr<Node> beaconNode_;
    SharedPtr<Material> beaconMaterial_;

    SharedPtr<Material> blueTetherMaterial_;
    SharedPtr<Material> orangeTetherMaterial_;
    WeakPtr<Node> blueTether_;
    ea::vector<WeakPtr<Node>> orangeTethers_;
    ea::vector<WeakPtr<Node>> defenders_;
    ea::vector<WeakPtr<Node>> enemyTurrets_;
    ea::vector<WeakPtr<Node>> enemiesInZoneBuf_;
};

/// Spawn an Outpost node at the level's OutpostDesc position.
Node* CreateOutpost(Scene* scene, const OutpostDesc& desc, Progression* progression,
    MaterialLibrary* materials, int outpostIndex = -1);

/// Spawn the crimson Sky Beacon above the Enemy Main Stronghold B.
Node* CreateStrongholdBeacon(Scene* scene, const Vector3& position, MaterialLibrary* materials);

/// Build minimap waypoint markers for all Outposts in the scene (plus Stronghold B / Home Base A / Loot).
ea::vector<MinimapMarker> CollectOutpostMinimapMarkers(Scene* scene, const LevelDesc& level,
    bool strongholdCleared = false);

}
