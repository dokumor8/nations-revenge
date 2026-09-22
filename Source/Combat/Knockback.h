//
// Explosion knockback: what makes a blast move a unit rather than only hurt it.
//
// A knockback is not damage and does not belong on Health. The player moves through a kinematic
// character controller, not a rigid body, so Bullet cannot push them the way it pushes a crate: a
// blast has to leave a velocity somewhere the movement model will read. That is all this component
// is. A unit opts in by carrying it, which is also how "immovable scenery" is expressed (no
// component, or susceptibility 0).
//
#pragma once

#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Math/Vector3.h>
#include <Urho3D/Scene/LogicComponent.h>

namespace Urho3D
{
class Scene;
}

namespace Nr
{

using namespace Urho3D;

/// Marks a node as something an explosion can move, and carries the impulse until the unit's own
/// movement code takes it.
class KnockbackReceiver : public LogicComponent
{
    URHO3D_OBJECT(KnockbackReceiver, LogicComponent);

public:
    explicit KnockbackReceiver(Context* context);
    static void RegisterObject(Context* context);

    /// Where a blast should aim, in the node's local space. The node origin is the feet for every
    /// character in this game, so without an offset a disc that lands on the ground below would
    /// push the character along the ground instead of up. Set it to the centre of mass.
    void SetCentreOffset(const Vector3& offset) { centreOffset_ = offset; }
    const Vector3& GetCentreOffset() const { return centreOffset_; }

    /// How wide the unit is, in metres. The blast is measured to this unit's surface rather than to
    /// its centre, so a disc that lands at the player's feet is a hit and not a near miss.
    void SetBodyRadius(float radius) { bodyRadius_ = Max(radius, 0.0f); }
    float GetBodyRadius() const { return bodyRadius_; }

    /// Multiplier on the impulse a blast delivers. 0 is immovable; 1 is the reference unit.
    void SetSusceptibility(float scale) { susceptibility_ = Max(scale, 0.0f); }
    float GetSusceptibility() const { return susceptibility_; }

    /// Queue an impulse, in metres per second. Blasts add to whatever is already queued.
    void AddImpulse(const Vector3& impulse) { pendingImpulse_ += impulse; }
    /// Take the queued impulse, clearing it. Called once per fixed step by the movement model.
    Vector3 ConsumeImpulse();

    /// The accumulated impulse as of right now, without clearing it. Diagnostic only.
    const Vector3& PeekImpulse() const { return pendingImpulse_; }

private:
    Vector3 centreOffset_;
    float bodyRadius_{0.3f};
    float susceptibility_{1.0f};
    Vector3 pendingImpulse_;
};

/// Push every movable unit inside a blast.
///
/// Radius and strength are the weapon's own numbers (see WeaponDesc::splashRadius_ and
/// WeaponDesc::knockback_): a disc and a grenade throw the same units with the same curve, so weapon
/// feel stays a row of data. The falloff is linear, matching the splash damage curve, so "where the
/// blast is strong" is one rule the player can learn.
void ApplyExplosionKnockback(Scene* scene, const Vector3& centre, float radius, float strength);

}

