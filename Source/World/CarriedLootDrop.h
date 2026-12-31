//
// Dropped carried loot (unbanked Credits & unactivated Blueprints) created when the player
// channels Recall (B) or dies/resets outside the Home Base banking zone.
//
// Remains in the world for 5 minutes (Tuning::CarriedLootLifetime = 300 s) with a tall
// translucent sky beacon so the player can ski back and skim-collect it. If it expires after
// 5 minutes, any source outposts tagged on its buckets/blueprints are restored to enemy control.
//
#pragma once

#include <EASTL/array.h>
#include <EASTL/vector.h>

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Core/Object.h>
#include <Urho3D/Math/Vector3.h>
#include <Urho3D/Scene/LogicComponent.h>

#include "World/Progression.h"

namespace Urho3D
{
class Node;
class Scene;
}

namespace Nr
{

using namespace Urho3D;

/// Raised when a CarriedLootDrop is recovered by the player ("picked_up") or times out ("expired").
URHO3D_EVENT(E_CARRIED_LOOT_EVENT, CarriedLootEvent)
{
    URHO3D_PARAM(P_ACTION, Action);               // String ("picked_up" | "expired")
    URHO3D_PARAM(P_CREDITS, Credits);             // int
    URHO3D_PARAM(P_BLUEPRINTS, Blueprints);       // int
    URHO3D_PARAM(P_OUTPOST_NAMES, OutpostNames);  // String
}

class CarriedLootDrop : public LogicComponent
{
    URHO3D_OBJECT(CarriedLootDrop, LogicComponent);

public:
    explicit CarriedLootDrop(Context* context);
    static void RegisterObject(Context* context);

    void SetLoot(const ea::vector<CreditBucket>& creditBuckets,
        const ea::vector<CarriedBlueprint>& blueprints, Progression* progression);

    int GetTotalCredits() const;
    int GetBlueprintCount() const { return static_cast<int>(blueprints_.size()); }
    const ea::vector<CreditBucket>& GetCreditBuckets() const { return creditBuckets_; }
    const ea::vector<CarriedBlueprint>& GetBlueprints() const { return blueprints_; }
    float GetAge() const { return age_; }
    bool IsDone() const { return done_; }

    void Start() override;
    void Update(float timeStep) override;

protected:
    void OnSceneSet(Scene* previousScene, Scene* scene) override;

private:
    void HandleEndFrame(StringHash eventType, VariantMap& eventData);
    void EmitEvent(const char* action, const ea::string& outpostNames);

    ea::vector<CreditBucket> creditBuckets_;
    ea::vector<CarriedBlueprint> blueprints_;
    WeakPtr<Progression> progression_;
    WeakPtr<Node> player_;
    Vector3 prevPlayerPos_{Vector3::ZERO};
    bool hasPrevPlayerPos_{false};
    float age_{0.0f};
    bool done_{false};
};

/// Spawn a ground-snapped CarriedLootDrop with a 65 m sky beacon at `position`.
Node* SpawnCarriedLootDrop(Scene* scene, const Vector3& position,
    const ea::vector<CreditBucket>& creditBuckets,
    const ea::vector<CarriedBlueprint>& blueprints, Progression* progression);

/// Mark all BlueprintIds currently sitting in active CarriedLootDrops in `scene`.
void CollectExcludedBlueprintMask(Scene* scene, ea::array<bool, Progression::Count>& outMask);

}
