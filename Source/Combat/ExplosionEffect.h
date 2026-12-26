//
// The visual for an explosion.
//
// Programmer art, like the rest of the game: no authored asset is needed to read a blast, and the
// effect is deliberately sized to the blast radius so that what the eye sees and what the damage
// and knockback use are the same sphere. A translucent shell is the thing that made "why did that
// not hit?" answerable at a glance.
//
#pragma once

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Math/Vector3.h>
#include <Urho3D/Scene/LogicComponent.h>

namespace Urho3D
{
class Material;
class Scene;
class StaticModel;
}

namespace Nr
{

using namespace Urho3D;

/// Raised when an explosion spawns in the scene.
URHO3D_EVENT(E_EXPLOSION, Explosion)
{
    URHO3D_PARAM(P_POSITION, Position); // Vector3
    URHO3D_PARAM(P_RADIUS, Radius);     // float
}

/// A blast drawn as a bright core inside an expanding, fading shell. Self-deleting.
class ExplosionEffect : public LogicComponent
{
    URHO3D_OBJECT(ExplosionEffect, LogicComponent);

public:
    explicit ExplosionEffect(Context* context);
    static void RegisterObject(Context* context);

    void Update(float timeStep) override;

    /// Build the spheres. The node is placed by the spawner; radius is the blast radius in metres.
    void Setup(float radius);

private:
    void HandleEndFrame(StringHash eventType, VariantMap& eventData);

    float radius_{1.0f};
    float age_{};
    bool dead_{};
    SharedPtr<Material> shellMaterial_;
    WeakPtr<StaticModel> shell_;
    WeakPtr<StaticModel> core_;
};

/// Spawn the effect at a blast. Returns null when the scene cannot support one.
Node* SpawnExplosionEffect(Scene* scene, const Vector3& position, float radius);

}

