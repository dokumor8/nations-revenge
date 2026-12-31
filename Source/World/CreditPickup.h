//
// Pickupable Credit cache dropped by broken Outpost Outer Caches.
//
// Uses swept-segment skim detection against the player's body centre across frames so players
// skiing past at high speed (50+ m/s) reliably snatch Credits without tunneling, while a teleport
// guard prevents warping across the map from vacuuming distant caches.
//
#pragma once

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Core/Object.h>
#include <Urho3D/Math/Vector3.h>
#include <Urho3D/Scene/LogicComponent.h>

namespace Urho3D
{
class Node;
class Scene;
}

namespace Nr
{

using namespace Urho3D;

class Progression;

/// Raised when the player snatches a CreditPickup.
URHO3D_EVENT(E_CREDIT_PICKED_UP, CreditPickedUp)
{
    URHO3D_PARAM(P_AMOUNT, Amount); // int
}

class CreditPickup : public LogicComponent
{
    URHO3D_OBJECT(CreditPickup, LogicComponent);

public:
    explicit CreditPickup(Context* context);
    static void RegisterObject(Context* context);

    void SetPickup(int credits, Progression* progression, int sourceOutpostIndex = -1);
    int GetCredits() const { return credits_; }
    void SetSourceOutpostIndex(int idx) { sourceOutpostIndex_ = idx; }
    int GetSourceOutpostIndex() const { return sourceOutpostIndex_; }

    void Start() override;
    void Update(float timeStep) override;

private:
    void HandleEndFrame(StringHash eventType, VariantMap& eventData);

    int credits_{};
    int sourceOutpostIndex_{-1};
    WeakPtr<Progression> progression_;
    WeakPtr<Node> player_;
    Vector3 prevPlayerPos_{Vector3::ZERO};
    bool hasPrevPlayerPos_{false};
    float age_{};
    bool done_{};
};

/// Spawn a bright gold spinning CreditPickup on the ground at `position`.
Node* SpawnCreditPickup(Scene* scene, const Vector3& position, int credits, Progression* progression,
    int sourceOutpostIndex = -1);

}
