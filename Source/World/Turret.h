//
// A gun emplacement the player can climb into.
//
// DEPRECATED: Manned wall turrets are slated for removal in a future gameplay overhaul
// (kept functional for now while base defense shifts fully to buildable AutoTurrets).
//
// The turret is a stationary weapon with its own gun, camera and field of view: while it is manned
// the player's feet stay where they are and the mouse turns the turret instead. Its one weakness is
// the obvious one — you cannot move — so it is a place to be for a while, not a place to live.
//
#pragma once

#include <Urho3D/Math/Vector3.h>
#include <Urho3D/Scene/LogicComponent.h>

#include "World/LevelDesc.h"

namespace Urho3D
{
class Camera;
class Node;
}

namespace Nr
{

using namespace Urho3D;

class MaterialLibrary;
class WeaponHolder;

class Turret : public LogicComponent
{
    URHO3D_OBJECT(Turret, LogicComponent);

public:
    explicit Turret(Context* context);
    static void RegisterObject(Context* context);

    /// Build the head, the barrel, the camera and the gun. Call once, after the node is placed.
    void Setup(const TurretDesc& desc, MaterialLibrary& materials);

    /// Whether a player standing at this eye, looking this way, is close enough to climb in and has
    /// the turret in front of them.
    bool InReach(const Vector3& eyePosition) const;
    bool IsLookedAt(const Vector3& eyePosition, const Vector3& eyeDirection) const;

    /// Where the player looks from while mounted, and which way the gun points.
    Vector3 GetEye() const;
    Vector3 GetDirection() const;

    /// Point the turret. The yaw and pitch come from the player's own view while mounted, so the
    /// turret turns with the same mouse pipeline the character uses.
    void SetLook(float yaw, float pitch);
    /// Hold or release the trigger. Also keeps the gun's aim in step with the turret's facing.
    void SetTrigger(bool held);
    /// Narrow the field of view while the zoom is held.
    void SetZoom(bool zoomed);

    Camera* GetCamera() const { return camera_; }
    float GetYaw() const { return yaw_; }
    float GetPitch() const { return pitch_; }

protected:
    void OnSceneSet(Scene* previousScene, Scene* scene) override;

private:
    void UpdateAim();

    Node* head_{};
    Node* barrel_{};
    Camera* camera_{};
    WeaponHolder* holder_{};
    float yaw_{};
    float pitch_{};
};

}
