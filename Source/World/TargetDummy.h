//
// A shootable target.
//
// The scarecrow the combat milestone is measured against: hit points, a material, and a reaction
// that is readable at range without any HUD attached to it — it flashes and leans when hit, and
// topples and goes dark when it is destroyed.
//
#pragma once

#include <Urho3D/Container/Ptr.h>
// StaticModel in full rather than forward declared: the component holds a WeakPtr to one, and a weak
// pointer needs the complete type to hold its reference.
#include <Urho3D/Graphics/StaticModel.h>
#include <Urho3D/Math/Vector3.h>
#include <Urho3D/Scene/LogicComponent.h>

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

class TargetDummy : public LogicComponent
{
    URHO3D_OBJECT(TargetDummy, LogicComponent);

public:
    explicit TargetDummy(Context* context);
    static void RegisterObject(Context* context);

    void Start() override;
    void Update(float timeStep) override;

    /// Give the dummy its look. The component clones the material it is handed, because a hit has to
    /// be able to flash one dummy without painting every other object that shares the level's copy.
    void SetBaseMaterial(Material* material);

    /// The plate on the front, the thing a player aims at. Optional: a dummy without one still works.
    void SetAimPlate(StaticModel* plate) { plate_ = plate; }

    Health* GetHealth() const;

    /// True once the last of its health is gone. A destroyed dummy is a wreck: it stops blocking and
    /// stops taking damage (see Health).
    bool IsDestroyed() const { return destroyed_; }

private:
    /// Paint every piece with one material, for the flash and for the wreck.
    void PaintAll(Material* material);
    /// Put the dummy back the way it was built.
    void PaintDefault();

    SharedPtr<Material> bodyMaterial_;
    SharedPtr<Material> plateMaterial_;
    SharedPtr<Material> flashMaterial_;
    SharedPtr<Material> wreckMaterial_;
    WeakPtr<StaticModel> plate_;

    /// Health as of the last frame. The reaction is driven from the difference rather than from an
    /// event, so a dummy answers anything that hurts it — a weapon, a blast, a fall — and there is
    /// exactly one place that owns its visual state.
    float lastFraction_{1.0f};
    bool destroyed_{};
    float flashTimer_{};
    float toppleTimer_{};
    /// The facing it was built with, so that a lean and a topple happen on the dummy's own axes.
    float yaw_{};
};

/// Build one. The position is the centre of the target, as a level box's is; the node is placed at
/// its feet so that toppling pivots on the ground rather than on the middle of the body.
Node* CreateTargetDummy(Scene* scene, const ea::string& name, const Vector3& position,
    const Vector3& size, float health, Material* material, float yawDegrees = 0.0f);

}
