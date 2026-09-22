//
// Weapons.
//
// Two implementations cover the whole planned roster: what fires an instant ray (chaingun, laser
// rifle) and what launches a travelling projectile (spinfusor, grenade launcher). A weapon is not a
// component — a WeaponHolder component drives one, which keeps weapon state out of the scene graph
// and makes swapping loadouts trivial.
//
#pragma once

#include <EASTL/string.h>

#include <Urho3D/Core/Object.h>
#include <Urho3D/Math/Vector3.h>
#include <Urho3D/Scene/LogicComponent.h>
#include <Urho3D/Scene/Node.h>

namespace Nr
{

using namespace Urho3D;

/// What a weapon needs to know about the world to fire.
struct WeaponContext
{
    /// Where the shot starts (the player's eye, not their feet).
    Vector3 origin_;
    /// Unit direction the shot travels.
    Vector3 direction_;
    /// Physics layers the shot may hit. Never includes the shooter's own layer.
    unsigned hitMask_{};
    /// The node that pulled the trigger, for damage attribution.
    Node* owner_{};
};

/// Everything that distinguishes one weapon from another. Adding a weapon should be adding a row of
/// numbers, not a class.
struct WeaponDesc
{
    ea::string name_{"Weapon"};

    /// Seconds between shots.
    float fireInterval_{0.5f};
    /// Rounds per magazine; 0 means no magazine and no reloading.
    int magazineSize_{0};
    float reloadTime_{1.5f};

    /// Damage on a direct hit. For splash weapons this is the damage at the centre.
    float damage_{40.0f};
    /// 0 for hitscan, otherwise metres per second.
    float projectileSpeed_{0.0f};
    /// Splash radius in metres; 0 means no splash.
    float splashRadius_{0.0f};
    /// Explosion knockback: the speed change, in m/s, given to a movable unit at the centre of the
    /// blast, falling off linearly to nothing at the splash radius. 0 means the blast cannot move
    /// anything, which is the right default for weapons that kill rather than throw. The player is
    /// the reference movable unit; see Combat/Knockback.h.
    float knockback_{0.0f};
    /// Maximum range, in metres. Ignored for splash weapons that inherit a lifetime.
    float range_{400.0f};

    /// Hitscan only: cone half-angle in degrees. 0 is perfectly accurate.
    float spreadDegrees_{0.0f};
    /// Projectile only: how far gravity pulls the shot, as a multiple of world gravity. 0 flies
    /// straight, 1 arcs like a thrown object.
    float gravityScale_{0.0f};
    /// Projectile only: seconds before it expires.
    float lifetime_{6.0f};

    /// Material name used for the projectile's visual, resolved through the level's material
    /// library. Hitscan weapons ignore it.
    ea::string projectileMaterial_{"accent"};
};

/// Base class. Owned by a WeaponHolder; not a scene component.
class Weapon : public Object
{
    URHO3D_OBJECT(Weapon, Object);

public:
    Weapon(Context* context, const WeaponDesc& desc);

    const WeaponDesc& GetDesc() const { return desc_; }
    const ea::string& GetName() const { return desc_.name_; }

    /// Advance timers. Call every frame regardless of whether the trigger is held.
    virtual void Update(float timeStep) = 0;
    /// Fire if the weapon is ready. Returns true if a shot actually left the barrel.
    virtual bool TryFire(const WeaponContext& context) = 0;

    void BeginReload();
    bool IsReloading() const { return reloadTimer_ > 0.0f; }
    int GetAmmo() const { return ammo_; }
    int GetMagazineSize() const { return desc_.magazineSize_; }
    /// 0..1 reload progress, for the HUD.
    float GetReloadFraction() const;

protected:
    /// Shared bookkeeping: consumes a round and starts the cooldown. Returns false when empty.
    bool ConsumeRound();

    WeaponDesc desc_;
    int ammo_{};
    float cooldown_{};
    float reloadTimer_{};
};

/// An instant ray: chaingun, laser rifle.
class HitscanWeapon : public Weapon
{
    URHO3D_OBJECT(HitscanWeapon, Weapon);

public:
    HitscanWeapon(Context* context, const WeaponDesc& desc);
    void Update(float timeStep) override;
    bool TryFire(const WeaponContext& context) override;
};

/// A travelling shot: spinfusor, grenade launcher. Projectiles are scene nodes so they can be seen
/// and collided with; they are owned by the scene, not by the weapon.
class ProjectileWeapon : public Weapon
{
    URHO3D_OBJECT(ProjectileWeapon, Weapon);

public:
    ProjectileWeapon(Context* context, const WeaponDesc& desc);
    void Update(float timeStep) override;
    bool TryFire(const WeaponContext& context) override;
};

/// Held by the player. Owns the weapons, tracks which is active, and turns "the trigger is down"
/// into weapon calls. Two slots: primary and secondary.
class WeaponHolder : public LogicComponent
{
    URHO3D_OBJECT(WeaponHolder, LogicComponent);

public:
    explicit WeaponHolder(Context* context);
    static void RegisterObject(Context* context);

    /// Replace a slot. Passing an empty desc name clears it.
    void SetWeapon(unsigned slot, const WeaponDesc& desc);
    void ClearWeapons();
    void SelectSlot(unsigned slot);
    unsigned GetActiveSlot() const { return activeSlot_; }
    /// Null when the slot is empty.
    Weapon* GetWeapon(unsigned slot) const;

    void SetTriggerHeld(bool held) { triggerHeld_ = held; }
    void SetReloadRequested(bool requested) { reloadRequested_ = requested; }

    /// Where the player is aiming. The holder does not know about cameras.
    void SetAim(const Vector3& origin, const Vector3& direction) { aimOrigin_ = origin; aimDirection_ = direction; }
    void SetHitMask(unsigned mask) { hitMask_ = mask; }

    void Update(float timeStep) override;

private:
    ea::vector<SharedPtr<Weapon>> slots_;
    unsigned activeSlot_{};
    bool triggerHeld_{};
    bool reloadRequested_{};
    Vector3 aimOrigin_;
    Vector3 aimDirection_{Vector3::FORWARD};
    unsigned hitMask_{};
};

}
