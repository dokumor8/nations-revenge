//
// Tiered two-layer Enemy Outpost on the East/West flanks:
// - Outer Layer ("Skim & Zoom"): exposed relay spire with 4.5 m proximity skim capture OR weapon
//   destruction -> instant Credits + minor drop without stopping.
// - Inner Layer ("Breach & Brawl"): 3-walled + roofed vault bunker sunk ~10 m into hillside,
//   housing outpost_vault_core.mdl + garrison defenders -> unlocks category Blueprint + drops
//   weapon crate + dims/shrinks the 160 m color-coded Sky Beacon.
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
    explicit Outpost(Context* context);
    static void RegisterObject(Context* context);

    void Setup(const OutpostDesc& desc, Progression* progression, MaterialLibrary* materials);

    void Start() override;
    void Update(float timeStep) override;

    const OutpostDesc& GetDesc() const { return desc_; }
    const Vector3& GetOuterPosition() const { return outerSnappedPos_; }
    const Vector3& GetInnerPosition() const { return innerSnappedPos_; }
    bool IsOuterCleared() const { return outerCleared_; }
    bool IsInnerCleared() const { return innerCleared_; }

    MinimapMarker GetMinimapMarker() const;
    static Color ColorForCategory(RewardCategory category);
    static const char* CategoryLabel(RewardCategory category);

    /// Callback invoked when the outer relay or inner vault is cleared (for HUD alerts & suit updates).
    ea::function<void(const ea::string& message, bool blueprintUnlocked)> onCleared;

private:
    Vector3 SnapToTerrain(const Vector3& pos) const;
    void BuildOuterLayer();
    void BuildInnerLayer();
    void BuildSkyBeacon();
    void SpawnDefenders(const Vector3& anchor, int count, bool outer);
    void CompleteOuterLayer();
    void CompleteInnerLayer();

    OutpostDesc desc_;
    Vector3 outerSnappedPos_;
    Vector3 innerSnappedPos_;
    bool outerCleared_{false};
    bool innerCleared_{false};

    WeakPtr<Progression> progression_;
    WeakPtr<MaterialLibrary> materials_;
    WeakPtr<Node> player_;
    WeakPtr<Node> outerNode_;
    WeakPtr<Health> outerHealth_;
    WeakPtr<Node> innerCoreNode_;
    WeakPtr<Health> innerHealth_;
    WeakPtr<Node> beaconNode_;
    SharedPtr<Material> beaconMaterial_;
};

/// Spawn an Outpost node at the level's OutpostDesc position.
Node* CreateOutpost(Scene* scene, const OutpostDesc& desc, Progression* progression,
    MaterialLibrary* materials);

/// Spawn the crimson Sky Beacon above the Enemy Main Stronghold B.
Node* CreateStrongholdBeacon(Scene* scene, const Vector3& position, MaterialLibrary* materials);

/// Build minimap waypoint markers for all Outposts in the scene (plus Stronghold B / Home Base A).
ea::vector<MinimapMarker> CollectOutpostMinimapMarkers(Scene* scene, const LevelDesc& level,
    bool strongholdCleared = false);

}
