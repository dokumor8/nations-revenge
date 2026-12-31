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

/// Raised whenever a weapon fires a shot.
URHO3D_EVENT(E_WEAPON_FIRED, WeaponFired)
{
    URHO3D_PARAM(P_NODE, Node);         // Node* (shooter/owner node, may be null)
    URHO3D_PARAM(P_WEAPON, Weapon);     // String (weapon name)
    URHO3D_PARAM(P_POSITION, Position); // Vector3 (muzzle world position)
}

/// Raised when a weapon hit reduces a target's Health.
URHO3D_EVENT(E_TARGET_HIT, TargetHit)
{
    URHO3D_PARAM(P_ATTACKER, Attacker); // Node*
    URHO3D_PARAM(P_TARGET, Target);     // Node*
    URHO3D_PARAM(P_KILLED, Killed);     // bool
}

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
    /// Shots carried; 0 means unlimited. There is no reloading and no magazine: the pool simply
    /// drains, and a loadout station is the only thing that refills it.
    int maxAmmo_{0};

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
    /// Fraction of its own blast damage the shooter takes, 0..1. Splash damage cannot reach the
    /// player through the physics query (a kinematic character has no rigid body), so this is the
    /// one path by which a disc jump costs health. 0 turns self-damage off; 1 is a blast that does
    /// not care who set it off.
    float selfDamageScale_{1.0f};
    /// Maximum range, in metres. Ignored for splash weapons that inherit a lifetime.
    float range_{400.0f};

    /// Cone half-angle in degrees (applied to hitscan rays and projectiles). 0 is perfectly accurate.
    float spreadDegrees_{0.0f};
    /// Dynamic spread bloom ceiling in degrees; if > spreadDegrees_, spread blooms up to this value
    /// on sustained fire and decays back toward spreadDegrees_ when not firing.
    float maxSpreadDegrees_{0.0f};
    /// Degrees added to currentSpreadBloom_ per fired shot.
    float spreadBloomPerShot_{0.0f};
    /// Degrees per second cooled back toward zero when not firing.
    float spreadDecayPerSecond_{0.0f};
    /// Hitscan only: number of rays/pellets fired per trigger pull.
    int pelletCount_{1};
    /// Projectile only: how far gravity pulls the shot, as a multiple of world gravity. 0 flies
    /// straight, 1 arcs like a thrown object.
    float gravityScale_{0.0f};
    /// Projectile only: seconds before it expires.
    float lifetime_{6.0f};

    /// Material name used for the projectile's visual, resolved through the level's material
    /// library. Hitscan weapons ignore it.
    ea::string projectileMaterial_{"accent"};
    /// Projectile only: the radius of the shot's sphere, collision and visual alike. A small round
    /// reads as a bullet, a big one as a shell.
    float projectileRadius_{0.22f};
    /// Material name of the box this weapon leaves when dropped on the ground (see World/WeaponDrop).
    /// Empty means the default grey box.
    ea::string dropMaterial_{};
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

    /// Shots left in the pool. A finite weapon at zero simply stops firing; there is no reload.
    int GetAmmo() const { return ammo_; }
    /// The pool size, 0 when the weapon is unlimited.
    int GetMaxAmmo() const { return desc_.maxAmmo_; }
    /// True when a finite weapon is out, so the HUD can say why the trigger does nothing.
    bool IsEmpty() const { return desc_.maxAmmo_ > 0 && ammo_ <= 0; }
    /// Fill the pool. A loadout station is the only caller: resupply is a place, not a key.
    void RefillAmmo() { ammo_ = Max(desc_.maxAmmo_, 0); }
    /// Set the pool outright, for a weapon that came out of a dropped box with ammo already spent.
    void SetAmmo(int ammo) { ammo_ = Clamp(ammo, 0, Max(desc_.maxAmmo_, 0)); }

    /// Dynamic spread bloom state (read-only queries + reset).
    bool HasSpreadBloom() const { return desc_.maxSpreadDegrees_ > desc_.spreadDegrees_ && desc_.spreadBloomPerShot_ > 0.0f; }
    float GetCurrentSpreadDegrees() const;
    float GetSpreadBloomFraction() const;
    void ResetSpreadBloom() { currentSpreadBloom_ = 0.0f; spreadHoldTimer_ = 0.0f; }

protected:
    /// Shared bookkeeping: consumes a round and starts the cooldown. Returns false when empty.
    bool ConsumeRound();
    void UpdateSpreadBloom(float timeStep);
    void OnShotFiredBloom();

    WeaponDesc desc_;
    int ammo_{};
    float cooldown_{};
    float currentSpreadBloom_{0.0f};
    float spreadHoldTimer_{0.0f};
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
    /// Replace a slot with a weapon that has already spent some of its pool (a dropped one).
    void SetWeapon(unsigned slot, const WeaponDesc& desc, int ammo);
    void ClearWeapons();
    void SelectSlot(unsigned slot);
    unsigned GetActiveSlot() const { return activeSlot_; }
    /// Null when the slot is empty.
    Weapon* GetWeapon(unsigned slot) const;

    void SetTriggerHeld(bool held) { triggerHeld_ = held; }
    /// Fill every slot's ammo pool. Called by a loadout station, the game's only resupply.
    void RefillAmmo();

    /// Where the player is aiming. The holder does not know about cameras.
    void SetAim(const Vector3& origin, const Vector3& direction) { aimOrigin_ = origin; aimDirection_ = direction; }
    void SetHitMask(unsigned mask) { hitMask_ = mask; }

    void Update(float timeStep) override;

private:
    ea::vector<SharedPtr<Weapon>> slots_;
    unsigned activeSlot_{};
    bool triggerHeld_{};
    Vector3 aimOrigin_;
    Vector3 aimDirection_{Vector3::FORWARD};
    unsigned hitMask_{};
};

}
