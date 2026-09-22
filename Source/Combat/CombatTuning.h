//
// Every combat number of the game, in one place.
//
// A sibling of Core/Tuning.h rather than part of it on purpose: movement and combat are tuned
// against different harnesses by different people, and sharing one file turns every weapon tweak
// into a merge conflict in the middle of the movement numbers.
//
// A weapon here is a row of numbers. Adding one to the roster must not mean touching Weapon.cpp,
// which is why the roster is expressed entirely as WeaponDesc values.
//
#pragma once

#include "Combat/Weapon.h"

namespace Nr
{

namespace CombatTuning
{

/// Shared by every projectile. ///
/// @{
/// A projectile is a sphere of this radius, collided and drawn. Keep it in sync with the visual:
/// a shot that looks like it missed but hit reads as broken.
inline constexpr float ProjectileRadius = 0.22f;
/// How far in front of the eye a projectile is born. Slightly more than the player capsule's radius,
/// so a shot fired while standing against a wall does not explode in the shooter's face.
inline constexpr float ProjectileSpawnOffset = 0.9f;
/// @}

/// The signature weapon: a slow, flat-flying disc that hurts a lot, and the one the player starts
/// with. The disc still has to be led at 40 m/s; the blast is what gives it its second job. Shot at
/// your own feet it throws you rather than hurting you, which is the disc jump. No gravity because a
/// disc that dropped would make the lead even harder to read.
///
/// knockback_ is quoted at the centre of the blast and falls off to nothing at splashRadius_, so the
/// effective launch is about two thirds of it for a disc that lands under a standing player.
inline WeaponDesc Spinfusor()
{
    WeaponDesc desc;
    desc.name_ = "Spinfusor";
    desc.fireInterval_ = 0.85f;
    desc.magazineSize_ = 6;
    desc.reloadTime_ = 2.2f;
    desc.damage_ = 90.0f;
    desc.projectileSpeed_ = 40.0f;
    desc.splashRadius_ = 3.0f;
    desc.knockback_ = 22.0f;
    desc.range_ = 400.0f;
    desc.spreadDegrees_ = 0.0f;
    desc.gravityScale_ = 0.0f;
    desc.lifetime_ = 10.0f;
    desc.projectileMaterial_ = "accent";
    return desc;
}

/// The workhorse: a lot of small hits. The spread is small but not zero, so sustained fire at range
/// is a conversation rather than a laser, and the magazine is big enough that you rarely think
/// about it.
inline WeaponDesc Chaingun()
{
    WeaponDesc desc;
    desc.name_ = "Chaingun";
    desc.fireInterval_ = 0.09f;
    desc.magazineSize_ = 150;
    desc.reloadTime_ = 3.0f;
    desc.damage_ = 9.0f;
    desc.projectileSpeed_ = 0.0f;
    desc.splashRadius_ = 0.0f;
    desc.range_ = 300.0f;
    desc.spreadDegrees_ = 1.2f;
    desc.gravityScale_ = 0.0f;
    desc.lifetime_ = 0.0f;
    desc.projectileMaterial_ = "accent";
    return desc;
}

/// Arcing area denial. gravityScale_ 1.0 is what makes it a grenade: the shot falls exactly like a
/// thrown object, so hitting anything past a few metres is a lob rather than a shot. It throws
/// harder than it hurts per metre of radius, which is what makes a grenade at your feet a movement
/// tool as well as a mistake.
inline WeaponDesc GrenadeLauncher()
{
    WeaponDesc desc;
    desc.name_ = "Grenade Launcher";
    desc.fireInterval_ = 0.8f;
    desc.magazineSize_ = 6;
    desc.reloadTime_ = 2.6f;
    desc.damage_ = 55.0f;
    desc.projectileSpeed_ = 30.0f;
    desc.splashRadius_ = 4.0f;
    desc.knockback_ = 12.0f;
    desc.range_ = 300.0f;
    desc.spreadDegrees_ = 0.0f;
    desc.gravityScale_ = 1.0f;
    desc.lifetime_ = 8.0f;
    desc.projectileMaterial_ = "goal";
    return desc;
}

/// The long answer: perfect accuracy and a big hit, paid for with a cadence that punishes a miss.
/// Range is the longest in the roster, which is what makes it the weapon you point at something far
/// away rather than the one you carry into a fight.
inline WeaponDesc LaserRifle()
{
    WeaponDesc desc;
    desc.name_ = "Laser Rifle";
    desc.fireInterval_ = 1.1f;
    desc.magazineSize_ = 6;
    desc.reloadTime_ = 2.4f;
    desc.damage_ = 75.0f;
    desc.projectileSpeed_ = 0.0f;
    desc.splashRadius_ = 0.0f;
    desc.range_ = 600.0f;
    desc.spreadDegrees_ = 0.0f;
    desc.gravityScale_ = 0.0f;
    desc.lifetime_ = 0.0f;
    desc.projectileMaterial_ = "accent";
    return desc;
}

/// The loadout the player spawns with, before visiting a station. Medium because it is the one that
/// does not commit the player to a style they have not chosen yet.
inline const char* DefaultLoadoutPreset = "medium-trooper";

}

}
