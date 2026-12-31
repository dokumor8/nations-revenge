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

/// How far in front of the eye a projectile is born. Slightly more than the player capsule's radius,
/// so a shot fired while standing against a wall does not explode in the shooter's face.
inline constexpr float ProjectileSpawnOffset = 0.9f;
/// @}

/// The signature weapon: a slow, flat-flying disc that hurts a lot, and the one the player starts
/// with. The disc still has to be led at 40 m/s; the blast is what gives it its second job. Shot at
/// your own feet it throws you and takes a bite out of you, which is the disc jump. No gravity
/// because a disc that dropped would make the lead even harder to read.
///
/// knockback_ and damage_ are quoted at the centre of the blast and fall off linearly to nothing at
/// splashRadius_. The radius is deliberately generous: a disc that lands near your feet has to read
/// as a hit, because "I shot the ground next to me and nothing happened" is what made it feel broken.
inline WeaponDesc Spinfusor()
{
    WeaponDesc desc;
    desc.name_ = "Spinfusor";
    desc.fireInterval_ = 0.85f;
    desc.maxAmmo_ = 24;
    desc.damage_ = 95.0f;
    desc.projectileSpeed_ = 84.0f;
    desc.splashRadius_ = 5.0f;
    desc.knockback_ = 22.0f;
    // Self-damage is reduced: the disc is the movement tool, so a clean disc jump should cost a
    // little health rather than a third of the bar.
    desc.selfDamageScale_ = 0.35f;
    desc.range_ = 400.0f;
    desc.spreadDegrees_ = 0.0f;
    desc.gravityScale_ = 0.0f;
    desc.lifetime_ = 10.0f;
    desc.projectileMaterial_ = "accent";
    desc.dropMaterial_ = "dropBlue";
    return desc;
}

/// The workhorse: a lot of small hits. The spread is small but not zero, so sustained fire at range
/// is a conversation rather than a laser, and the pool is big enough that you rarely think about it.
/// Ammo is finite like everything else, which is what makes a station worth walking to.
///
/// It fires projectiles rather than tracing a ray: very fast ones, so hitting still feels immediate,
/// but they can be seen and dodged and they travel from the muzzle rather than from the target's
/// point of view. Hitscan made the gun answer before the shot existed.
inline WeaponDesc Chaingun()
{
    WeaponDesc desc;
    desc.name_ = "Chaingun";
    desc.fireInterval_ = 0.09f;
    desc.maxAmmo_ = 300;
    desc.damage_ = 10.0f;
    desc.projectileSpeed_ = 250.0f;
    desc.splashRadius_ = 0.0f;
    desc.range_ = 240.0f;
    // Dynamic bloom: tight initial bursts (0.9 deg) that expand up to 5.4 deg on sustained fire
    // and cool back down when the trigger is released.
    desc.spreadDegrees_ = 0.9f;
    desc.maxSpreadDegrees_ = 5.4f;
    desc.spreadBloomPerShot_ = 0.30f;
    desc.spreadDecayPerSecond_ = 3.2f;
    desc.gravityScale_ = 0.0f;
    desc.lifetime_ = 1.5f;
    desc.projectileMaterial_ = "bullet";
    desc.projectileRadius_ = 0.11f;
    desc.dropMaterial_ = "dropGray";
    return desc;
}

/// Arcing area denial. gravityScale_ 1.0 is what makes it a grenade: the shot falls exactly like a
/// thrown object, so hitting anything past a few metres is a lob rather than a shot. Its blast is
/// the same size as the spinfusor's, so the rule "explosions throw you about this far" is one rule.
inline WeaponDesc GrenadeLauncher()
{
    WeaponDesc desc;
    desc.name_ = "Grenade Launcher";
    desc.fireInterval_ = 0.75f;
    desc.maxAmmo_ = 16;
    desc.damage_ = 80.0f;
    desc.projectileSpeed_ = 34.0f;
    desc.splashRadius_ = 6.0f;
    desc.knockback_ = 12.0f;
    desc.selfDamageScale_ = 0.4f;
    desc.range_ = 300.0f;
    desc.spreadDegrees_ = 0.0f;
    desc.gravityScale_ = 1.0f;
    desc.lifetime_ = 8.0f;
    desc.projectileMaterial_ = "shell";
    desc.dropMaterial_ = "dropRed";
    return desc;
}

/// The long answer: perfect accuracy and a big hit, paid for with a cadence that punishes a miss.
/// Range is the longest in the roster, which is what makes it the weapon you point at something far
/// away rather than the one you carry into a fight.
inline WeaponDesc LaserRifle()
{
    WeaponDesc desc;
    desc.name_ = "Laser Rifle";
    desc.fireInterval_ = 1.0f;
    desc.maxAmmo_ = 16;
    desc.damage_ = 85.0f;
    desc.projectileSpeed_ = 0.0f;
    desc.splashRadius_ = 0.0f;
    desc.range_ = 600.0f;
    desc.spreadDegrees_ = 0.0f;
    desc.gravityScale_ = 0.0f;
    desc.lifetime_ = 0.0f;
    desc.projectileMaterial_ = "accent";
    desc.dropMaterial_ = "dropGray";
    return desc;
}

/// The enemy's sidearms. Their own rows, not the player's: a PvE enemy should be a threat in numbers
/// and a nuisance alone, so its guns do less, fire slower and spray wider than the ones in your
/// hands. Enemy fire is colour-coded so a shot coming at you reads at a glance: small grey bullets
/// from a chaingun, red shells that arc, orange discs from an elite's spinfusor.
inline WeaponDesc EnemyChaingun()
{
    WeaponDesc desc;
    desc.name_ = "Enemy Chaingun";
    desc.fireInterval_ = 0.20f;
    desc.maxAmmo_ = 0;
    desc.damage_ = 4.0f;
    desc.projectileSpeed_ = 220.0f;
    desc.range_ = 260.0f;
    // Dynamic bloom: tight initial burst (1.2 deg) that blooms up to 6.5 deg, prompting burst-cooling
    // pauses against players/turrets while spraying continuously against stationary objectives.
    desc.spreadDegrees_ = 1.2f;
    desc.maxSpreadDegrees_ = 6.5f;
    desc.spreadBloomPerShot_ = 0.55f;
    desc.spreadDecayPerSecond_ = 3.0f;
    desc.gravityScale_ = 0.0f;
    desc.lifetime_ = 1.6f;
    desc.projectileMaterial_ = "bullet";
    // Small and grey: a stream of bullets, not cannonballs.
    desc.projectileRadius_ = 0.11f;
    return desc;
}

inline WeaponDesc EnemyGrenadeLauncher()
{
    WeaponDesc desc;
    desc.name_ = "Enemy Grenade Launcher";
    desc.fireInterval_ = 2.0f;
    desc.maxAmmo_ = 0;
    desc.damage_ = 40.0f;
    desc.projectileSpeed_ = 30.0f;
    desc.splashRadius_ = 5.0f;
    desc.knockback_ = 10.0f;
    // An enemy that blows itself up with its own grenade is funny once.
    desc.selfDamageScale_ = 0.0f;
    desc.range_ = 300.0f;
    desc.gravityScale_ = 1.0f;
    desc.lifetime_ = 8.0f;
    desc.projectileMaterial_ = "shell";
    return desc;
}

/// The elite's gun: the player's signature disc in orange. Fast and flat, so an elite leads it onto
/// a player whose path is predictable - the threat the elite exists to be.
inline WeaponDesc EnemySpinfusor()
{
    WeaponDesc desc;
    desc.name_ = "Enemy Spinfusor";
    desc.fireInterval_ = 1.7f;
    desc.maxAmmo_ = 0;
    desc.damage_ = 40.0f;
    desc.projectileSpeed_ = 65.0f;
    desc.splashRadius_ = 4.5f;
    desc.knockback_ = 12.0f;
    desc.selfDamageScale_ = 0.0f;
    desc.range_ = 320.0f;
    desc.spreadDegrees_ = 0.0f;
    desc.gravityScale_ = 0.0f;
    desc.lifetime_ = 6.0f;
    desc.projectileMaterial_ = "goal";
    desc.projectileRadius_ = 0.28f;
    return desc;
}

/// The heavy's main gun: a slow, heavy, lobbed shell with a wide blast. The long fire interval and
/// heavy arc are what let the player read and dodge the shot, and the blast is big enough to make
/// missing it near the player still matter.
inline WeaponDesc HeavyCannon()
{
    WeaponDesc desc;
    desc.name_ = "Heavy Cannon";
    desc.fireInterval_ = 1.6f;
    desc.maxAmmo_ = 0;
    desc.damage_ = 38.0f;
    desc.projectileSpeed_ = 45.0f;
    desc.splashRadius_ = 6.0f;
    desc.knockback_ = 18.0f;
    // A tank that kills itself with its own shell is not a threat worth the walk.
    desc.selfDamageScale_ = 0.0f;
    desc.range_ = 320.0f;
    desc.spreadDegrees_ = 0.0f;
    desc.gravityScale_ = 1.0f;
    desc.lifetime_ = 8.0f;
    desc.projectileMaterial_ = "shell";
    desc.projectileRadius_ = 0.30f;
    return desc;
}

/// The gun on a manned emplacement: a chaingun with a longer reach, a single projectile stream and
/// no pool to run dry. It is what makes sitting still in one place worth the trade.
inline WeaponDesc TurretGun()
{
    WeaponDesc desc;
    desc.name_ = "Turret Gun";
    desc.fireInterval_ = 0.13f;
    desc.maxAmmo_ = 0;
    desc.damage_ = 30.0f;
    desc.projectileSpeed_ = 320.0f;
    desc.range_ = 420.0f;
    desc.spreadDegrees_ = 0.4f;
    desc.gravityScale_ = 0.0f;
    desc.lifetime_ = 1.6f;
    desc.projectileMaterial_ = "accent";
    return desc;
}

/// -----------------------------------------------------------------------------------------------
/// Milestone 1 & 3 Additions: Blueprint Weapon Upgrades, Automated Base Turrets, and Boss Weapon.
/// Added to support outpost weapon vault drops (HeavySpinfusor, StormChaingun, RailLaser),
/// physical perimeter auto-turret sockets (AutoTurretPulse, AutoTurretFlak, AutoTurretRail), and
/// the North Stronghold Dreadnought Boss (BossCannon).
/// -----------------------------------------------------------------------------------------------

/// Upgraded Spinfusor unlocked from Weapons Vault outposts: slower cadence and smaller pool in
/// exchange for a heavier, faster disc and wider blast.
inline WeaponDesc HeavySpinfusor()
{
    WeaponDesc desc;
    desc.name_ = "Heavy Spinfusor";
    desc.fireInterval_ = 1.00f;
    desc.maxAmmo_ = 18;
    desc.damage_ = 140.0f;
    desc.projectileSpeed_ = 92.0f;
    desc.splashRadius_ = 6.2f;
    desc.knockback_ = 26.0f;
    desc.selfDamageScale_ = 0.30f;
    desc.range_ = 450.0f;
    desc.spreadDegrees_ = 0.0f;
    desc.gravityScale_ = 0.0f;
    desc.lifetime_ = 10.0f;
    desc.projectileMaterial_ = "accent";
    desc.projectileRadius_ = 0.30f;
    desc.dropMaterial_ = "dropBlue";
    return desc;
}

/// Upgraded Chaingun unlocked from Weapons Vault outposts: higher fire rate, tighter spread, and
/// heavier rounds.
inline WeaponDesc StormChaingun()
{
    WeaponDesc desc;
    desc.name_ = "Storm Chaingun";
    desc.fireInterval_ = 0.065f;
    desc.maxAmmo_ = 400;
    desc.damage_ = 12.0f;
    desc.projectileSpeed_ = 280.0f;
    desc.splashRadius_ = 0.0f;
    desc.range_ = 280.0f;
    // Dynamic bloom: tighter initial cone (0.75 deg) blooming up to 4.8 deg on sustained fire.
    desc.spreadDegrees_ = 0.75f;
    desc.maxSpreadDegrees_ = 4.8f;
    desc.spreadBloomPerShot_ = 0.22f;
    desc.spreadDecayPerSecond_ = 3.5f;
    desc.gravityScale_ = 0.0f;
    desc.lifetime_ = 1.5f;
    desc.projectileMaterial_ = "bullet";
    desc.projectileRadius_ = 0.11f;
    desc.dropMaterial_ = "dropGray";
    return desc;
}

/// Upgraded Laser Rifle unlocked from Weapons Vault outposts: devastating hitscan rail shot with
/// visible beam tracer and long range, gated by a deliberate recharge cadence.
inline WeaponDesc RailLaser()
{
    WeaponDesc desc;
    desc.name_ = "Rail Laser";
    desc.fireInterval_ = 1.15f;
    desc.maxAmmo_ = 14;
    desc.damage_ = 145.0f;
    desc.projectileSpeed_ = 0.0f;
    desc.splashRadius_ = 0.0f;
    desc.range_ = 750.0f;
    desc.spreadDegrees_ = 0.0f;
    desc.gravityScale_ = 0.0f;
    desc.lifetime_ = 0.0f;
    desc.projectileMaterial_ = "accent";
    desc.dropMaterial_ = "dropGray";
    return desc;
}

/// Base perimeter Pulse Auto-Turret (unlocked from start): rapid projectile stream effective
/// against Rookies and skirmishers without soloing late waves.
inline WeaponDesc AutoTurretPulse()
{
    WeaponDesc desc;
    desc.name_ = "Auto-Turret Pulse";
    desc.fireInterval_ = 0.22f;
    desc.maxAmmo_ = 0;
    desc.damage_ = 16.0f;
    desc.projectileSpeed_ = 220.0f;
    desc.splashRadius_ = 0.0f;
    desc.range_ = 140.0f;
    desc.spreadDegrees_ = 0.7f;
    desc.gravityScale_ = 0.0f;
    desc.lifetime_ = 1.2f;
    desc.projectileMaterial_ = "accent";
    desc.projectileRadius_ = 0.14f;
    return desc;
}

/// Base perimeter Flak Auto-Turret (blueprint unlock): lobbed splash shells that punish clustered
/// waves at medium range.
inline WeaponDesc AutoTurretFlak()
{
    WeaponDesc desc;
    desc.name_ = "Auto-Turret Flak";
    desc.fireInterval_ = 1.35f;
    desc.maxAmmo_ = 0;
    desc.damage_ = 55.0f;
    desc.projectileSpeed_ = 55.0f;
    desc.splashRadius_ = 6.5f;
    desc.knockback_ = 8.0f;
    desc.selfDamageScale_ = 0.0f;
    desc.range_ = 150.0f;
    desc.spreadDegrees_ = 0.8f;
    desc.gravityScale_ = 0.6f;
    desc.lifetime_ = 4.0f;
    desc.projectileMaterial_ = "ramp";
    desc.projectileRadius_ = 0.26f;
    return desc;
}

/// Base perimeter Rail Auto-Turret (Tier 2/3 blueprint unlock): long-range hitscan beam sniper for
/// punishing Elites and Heavies on approach.
inline WeaponDesc AutoTurretRail()
{
    WeaponDesc desc;
    desc.name_ = "Auto-Turret Rail";
    desc.fireInterval_ = 1.65f;
    desc.maxAmmo_ = 0;
    desc.damage_ = 95.0f;
    desc.projectileSpeed_ = 0.0f;
    desc.splashRadius_ = 0.0f;
    desc.range_ = 220.0f;
    desc.spreadDegrees_ = 0.0f;
    desc.gravityScale_ = 0.0f;
    desc.lifetime_ = 0.0f;
    desc.projectileMaterial_ = "accent";
    return desc;
}

/// Dreadnought Boss main gun: heavy lobbed explosive cannon with wide blast radius and knockback.
inline WeaponDesc BossCannon()
{
    WeaponDesc desc;
    desc.name_ = "Boss Cannon";
    desc.fireInterval_ = 1.45f;
    desc.maxAmmo_ = 0;
    desc.damage_ = 60.0f;
    desc.projectileSpeed_ = 62.0f;
    desc.splashRadius_ = 7.0f;
    desc.knockback_ = 22.0f;
    desc.selfDamageScale_ = 0.0f;
    desc.range_ = 360.0f;
    desc.spreadDegrees_ = 0.5f;
    desc.gravityScale_ = 0.5f;
    desc.lifetime_ = 7.0f;
    desc.projectileMaterial_ = "shell";
    desc.projectileRadius_ = 0.36f;
    return desc;
}

/// Swarmer close-range hitscan shotgun: 4 pellets x 0.6 dmg every 1.2 s = 2.0 DPS (~1/10th of
/// EnemyChaingun's 20.0 DPS), zero projectile bodies and zero beam nodes.
inline WeaponDesc SwarmerShotgun()
{
    WeaponDesc desc;
    desc.name_ = "Swarmer Shotgun";
    desc.fireInterval_ = 1.2f;
    desc.maxAmmo_ = 0;
    desc.damage_ = 0.6f;
    desc.projectileSpeed_ = 0.0f;
    desc.range_ = 16.0f;
    desc.spreadDegrees_ = 8.0f;
    desc.pelletCount_ = 4;
    return desc;
}

/// Defensive enemy auto-turret guarding Tier 2-3 outposts: steady mid-range suppression fire
/// with visible tracer bolts so attackers can dodge, flank, or snipe from outside 110 m.
inline WeaponDesc EnemyOutpostTurret()
{
    WeaponDesc desc;
    desc.name_ = "Enemy Outpost Turret";
    desc.fireInterval_ = 0.32f;
    desc.maxAmmo_ = 0;
    desc.damage_ = 12.0f;
    desc.projectileSpeed_ = 140.0f;
    desc.splashRadius_ = 0.0f;
    desc.range_ = 110.0f;
    desc.spreadDegrees_ = 1.5f;
    desc.gravityScale_ = 0.0f;
    desc.lifetime_ = 1.2f;
    desc.projectileMaterial_ = "goal";
    desc.projectileRadius_ = 0.14f;
    return desc;
}

/// The loadout the player spawns with, before visiting a station. Medium because it is the one that
/// does not commit the player to a style they have not chosen yet.
inline const char* DefaultLoadoutPreset = "medium-trooper";

}

}
