//
// A heal pack: what an enemy leaves behind when it dies.
//
// Picking one up does not top the player's bar up; it adds healing cap to their Health, which is
// then healed over a few seconds (Health::AddHealing). A player at full health walks over it
// without taking it, so a pack is never wasted.
//
#pragma once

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

class HealPack : public LogicComponent
{
    URHO3D_OBJECT(HealPack, LogicComponent);

public:
    explicit HealPack(Context* context);
    static void RegisterObject(Context* context);

    void Start() override;
    void Update(float timeStep) override;

private:
    void HandleEndFrame(StringHash eventType, VariantMap& eventData);

    WeakPtr<Node> player_;
    float age_{};
    /// Set when the pack is picked up or has lain long enough; the node goes at the end of the frame.
    bool done_{};
};

/// Drop a heal pack at a world position: it settles onto the ground there and waits to be picked up.
Node* SpawnHealPack(Scene* scene, const Vector3& position);

}
