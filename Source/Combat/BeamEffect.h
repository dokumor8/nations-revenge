//
// Visual beam tracer and impact flash for precision hitscan weapons (Laser Rifle, Rail Laser,
// Rail Auto-Turret). Fades cleanly over ~0.14 s and self-removes at end of frame.
//
#pragma once

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Math/Color.h>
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

/// Glowing hitscan beam + impact flash that fades out over ~0.14 s and removes itself.
class BeamEffect : public LogicComponent
{
    URHO3D_OBJECT(BeamEffect, LogicComponent);

public:
    explicit BeamEffect(Context* context);
    static void RegisterObject(Context* context);

    void Update(float timeStep) override;

    /// Configure beam endpoints in world space. When hasImpact is true, draws a brief flash sphere
    /// at `end`.
    void Setup(const Vector3& start, const Vector3& end,
        const Color& color = Color(0.35f, 0.88f, 1.0f, 0.92f), bool hasImpact = true);

private:
    void HandleEndFrame(StringHash eventType, VariantMap& eventData);

    float length_{1.0f};
    float age_{};
    bool dead_{};
    Color beamColor_{0.35f, 0.88f, 1.0f, 0.92f};
    Color coreColor_{0.90f, 0.98f, 1.0f, 0.98f};
    Color impactColor_{0.75f, 0.96f, 1.0f, 0.95f};

    SharedPtr<Material> beamMaterial_;
    SharedPtr<Material> coreMaterial_;
    SharedPtr<Material> impactMaterial_;
    WeakPtr<StaticModel> beam_;
    WeakPtr<StaticModel> core_;
    WeakPtr<StaticModel> impact_;
};

/// Spawn a hitscan beam tracer from `start` to `end`. Returns null when the scene cannot support one.
Node* SpawnBeamEffect(Scene* scene, const Vector3& start, const Vector3& end,
    const Color& color = Color(0.35f, 0.88f, 1.0f, 0.92f), bool hasImpact = true);

}
