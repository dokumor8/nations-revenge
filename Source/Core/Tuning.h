//
// Every movement number of the game, in one place.
//
// The whole point of the M1 sandbox is to tune these quickly: change a value, rebuild, run
// the metrics harness, compare the table. Keep it that way — do not scatter constants.
//
#pragma once

namespace Nr
{

namespace Tuning
{

/// World. ///
/// @{
/// Must match the gravity given to the character controller, since the controller integrates the
/// vertical axis internally (see Movement/PlayerController.cpp for the split of responsibility).
/// Changed from 14.0f -> 22.0f (within 20-24 m/s^2 target): counters wide-FOV scale compression
/// and gives snappier fall arcs and downhill slope acceleration.
inline constexpr float Gravity = 22.0f;
/// @}

/// Player body. ///
/// @{
inline constexpr float PlayerHeight = 1.8f;
inline constexpr float PlayerDiameter = 0.4f;
inline constexpr float PlayerEyeHeight = 1.62f;
/// @}

/// Walking. ///
/// @{
/// Steepest slope the character can walk up. Skiing has no such limit: everything short of a wall
/// is skiable, even where doing so makes little sense.
inline constexpr float WalkMaxSlopeDegrees = 60.0f;
inline constexpr float WalkSpeed = 7.0f;
inline constexpr float WalkAccel = 55.0f;
inline constexpr float WalkFriction = 9.0f;
/// @}

/// Skiing. Friction collapses, so slopes become the engine and input authority nearly vanishes.
///
/// Note that steering is deliberately *not* a speed source: it accelerates you towards the wish
/// direction only up to SkiSteerMaxSpeed, and never decelerates you. That is what keeps flat-ground
/// skiing at walking pace while leaving slopes as the only way to go genuinely fast.
/// @{
inline constexpr float SkiFriction = 0.02f;
/// Steering acceleration while skiing. Zero on purpose: while skiing the slope is the only thing
/// allowed to change your speed, and WASD does nothing. Start moving by walking, then ski.
inline constexpr float SkiSteerAccel = 0.0f;
inline constexpr float SkiSteerMaxSpeed = 1.0f;
inline constexpr float SkiSlopeFactor = 1.0f;
/// Minimal ski carving turn rate (deg/s) while grounded and skiing above 2 m/s: reduced from
/// 38.0f -> 0.4f (~95x weaker) so ground skiing commits to slide momentum while jetpack thrust
/// (JetpackFlyAccel) and mid-air carving (AirCarveAccel) remain the primary steering tools.
inline constexpr float SkiCarveRateDegrees = 0.4f;
/// Multiplier on how hard the character is driven down a surface it is following.
///
/// This MUST stay at 1. It is tempting to over-drive the descent so the step-down always reaches the
/// surface, but the vertical velocity is fed back next frame and re-projected, so any margin above 1
/// adds to the along-slope speed every single step and the character accelerates without bound.
/// Missed contacts are recovered by SkiStickDistance instead, which cannot compound.
inline constexpr float SlopeFollowMargin = 1.0f;
/// While skiing, the surface is followed even when the controller does not consider the character
/// grounded, as long as it is this close. Without it a single missed step-down ends the follow and
/// the character flies off a slope instead of down it.
inline constexpr float SkiStickDistance = 1.5f;
/// A gap smaller than this is left alone while skiing. The ground probe reads about 0.30 m against
/// a surface the character is standing on, and it wobbles by a few centimetres as the character
/// moves. Without a deadband every wobble above the baseline fires the gap close, which shows up as
/// the character being shoved down on some frames and not others - a visible vibration, worst while
/// climbing, where the probe distance oscillates most.
inline constexpr float SkiStickDeadband = 0.15f;
/// The most a gap to the surface may be closed by in one step, in metres per second of the step it
/// is applied over. Following a slope at the slope's own rate preserves whatever height the character
/// happens to be at, so a character arriving slightly above a slope skis along it hovering and only
/// drops when skiing stops. The gap is closed as a displacement, never as a downward velocity: the
/// velocity would be read back next frame and re-projected, becoming along-slope speed, and the
/// character would accelerate without bound.
inline constexpr float SkiStickPullMax = 8.0f;
/// Distance the third person camera floats behind the character.
inline constexpr float ThirdPersonDistance = 4.5f;
/// @}

/// Landing on a slope.
///
/// A fall is not absorbed by the ground, it is redirected along it: the impact velocity is projected
/// onto the surface, so dropping onto a steep face converts the whole fall into speed down the face.
/// This is the single most important thing that makes skiing feel like Tribes rather than like
/// walking downhill — the slope you land on is a resource, not a floor.
/// @{
/// Fraction of the redirected speed that survives the impact. 1.0 is pure redirection.
inline constexpr float LandingMomentumRetention = 1.0f;
/// Below this slope angle there is nothing to redirect, so the projection is skipped.
inline constexpr float LandingMinimumSlopeDegrees = 8.0f;
/// @}

/// Airborne.
///
/// Air control is a steering force, not a speed cap: it accelerates you towards the wish direction
/// up to AirControlMaxSpeed *along that direction*, and never decelerates you. That means it still
/// bites at 30 m/s of momentum (you can carve a line in the air) while never being a way to
/// accelerate past what the terrain gives you.
/// @{
inline constexpr float AirControlAccel = 5.0f;
/// Zero means uncapped. Airborne WASD is meant to be able to build serious speed; what limits the
/// player is how long they can stay in the air and how much fuel they have, not a ceiling here.
inline constexpr float AirControlMaxSpeed = 0.0f;
/// Directional air-braking deceleration (m/s^2) when airborne wish input opposes current velocity;
/// clamped so it stops cleanly rather than reversing past WalkSpeed.
inline constexpr float AirBrakeAccel = 34.0f;
/// Perpendicular mid-air carving acceleration (m/s^2) for responsive air strafing/turning.
inline constexpr float AirCarveAccel = 16.0f;
inline constexpr float AirDrag = 0.02f;
/// @}

/// Jetpack. ///
/// @{

/// Thrust is a constant *acceleration*, not a constant speed. Held, it builds upward velocity like
/// a rocket; the cost is that the same tank has to cancel that velocity on the way back down, so
/// arresting a long fall takes most of it. That asymmetry is the point of the whole thing: altitude
/// is a commitment rather than something you can simply switch off.
///
/// NOTE: this is GROSS thrust. The character controller applies gravity itself, so what you actually
/// feel is (JetpackAscentAccel - Gravity). Anything at or below Gravity cannot lift off at all, so
/// check that constant before tuning this one. This is the single most important number for how the
/// jetpack feels.
/// Changed from 25.0f -> 34.0f to preserve +12.0 m/s^2 net ascent acceleration over Gravity = 22.0f.
inline constexpr float JetpackAscentAccel = 34.0f;
/// Terminal climb rate, cleanly bounding vertical climb height (~50.5 m on a 4 s burn).
/// Changed from 1000.0f -> 13.5f so a full tank climbs briskly without moon-rocketing.
inline constexpr float JetpackMaxAscentSpeed = 13.5f;
/// Flying: while thrust is held, WASD gets more authority than a plain glide, which is what makes
/// "hold jetpack and W" read as flying up and forwards rather than drifting.
/// @{
inline constexpr float JetpackFlyAccel = 6.0f;
/// Zero means uncapped, as above.
inline constexpr float JetpackFlyMaxSpeed = 0.0f;
/// @}
inline constexpr float JetpackMaxEnergy = 100.0f;
inline constexpr float JetpackDrainPerSecond = 20.0f;
/// Crisp immediate vertical liftoff speed (m/s) applied on ground thrust start so the jetpack
/// clears Bullet's stepUp ground margin immediately instead of ramping from zero.
inline constexpr float JetpackLiftoffSpeed = 4.2f;
/// Hysteresis energy threshold required after draining the tank to zero before holding RMB
/// re-ignites the jetpack, preventing rapid 0.25 s empty-tank sputtering loops.
inline constexpr float JetpackResumeEnergy = 8.0f;
/// Small (~1.28 m) upward hop speed (m/s) when edge-pressing RMB on the ground with zero fuel
/// or while the depletion latch is active.
inline constexpr float ZeroFuelJumpSpeed = 7.5f;
/// Fuel regen rate (energy/s): increased from 10.0f -> 13.5f (~35% faster, ~7.4 s full refill)
/// while keeping altitude commitment meaningful.
inline constexpr float JetpackRegenPerSecond = 13.5f;
/// Short cooldown (s) after releasing thrust before fuel starts regenerating: reduced from
/// 0.3f -> 0.25f for snappier recovery between jetpack bursts.
inline constexpr float JetpackRegenDelay = 0.25f;
/// @}

/// Jump. ///
/// @{
/// Upward velocity given by a jump.
///
/// This is NOT the rise clamp. The clamp is JetpackMaxAscentSpeed, which the controller is given
/// separately; the jetpack can be uncapped without touching this. Setting this enormous does not
/// uncap the jetpack - it makes the jump key fire the player upward at that many m/s.
/// Changed from 8.5f -> 10.5f to preserve ~2.5 m standing jump height under Gravity = 22.0f.
inline constexpr float JumpSpeed = 10.5f;
inline constexpr float JumpCooldown = 0.30f;
/// @}

/// Camera and input. ///
/// @{
inline constexpr float MouseSensitivity = 0.11f;
inline constexpr float MaxPitchDegrees = 89.0f;
inline constexpr float PlayerZoomFov = 32.0f;
inline constexpr float ZoomSensitivityScale = 0.42f;
/// @}

/// Game rules. ///

/// How long the player waits at the spawn after being killed. A hero-defense death is a timeout,
/// not a lost mission.
inline constexpr float RespawnSeconds = 5.0f;
/// Invulnerability duration granted after respawning.
inline constexpr float SpawnProtectionSeconds = 3.0f;
/// Recall channel time (B), post-recall cooldown, and dropped carried-loot expiry (5 min).
inline constexpr float RecallChannelSeconds = 2.8f;
inline constexpr float RecallCooldownSeconds = 20.0f;
inline constexpr float CarriedLootLifetime = 300.0f;

/// Healing. ///

/// Hit points restored per second while a healing cap is pending. Healing is never instant: a
/// station or a pack only hands out healing cap, which is converted into health at this rate.
inline constexpr float HealingPerSecond = 30.0f;
/// How long a heal pack dropped by a dead enemy stays in the world before it fades.
inline constexpr float HealPackLifetime = 60.0f;
/// How close the player must come to a heal pack to pick it up, in metres.
inline constexpr float HealPackPickupRadius = 2.2f;
/// Fraction of the player's maximum health a heal pack restores (as healing cap).
inline constexpr float HealPackFraction = 0.10f;

/// Dropped weapons. ///

/// Share of a weapon's full ammo pool a dropped box carries (a third: 100 chaingun, 8 spinfusor).
inline constexpr float WeaponDropFraction = 1.0f / 3.0f;
/// How long a dropped weapon box stays in the world, in seconds (five minutes).
inline constexpr float WeaponDropLifetime = 300.0f;
/// How close the player must come to a box of a different weapon for it to swap into their hands.
inline constexpr float WeaponDropPickupRadius = 2.2f;
/// How close the player must be to a box of a weapon they already carry for it to auto-refill them.
inline constexpr float WeaponDropRefillRadius = 2.2f;

/// Enemy aim. ///

/// Reaction lag of a rookie: it aims where the player was this many seconds ago. With flight time
/// on top, that is the lead a fast-moving player outruns.
inline constexpr float RookieAimDelay = 0.2f;

/// Gun emplacements. ///

/// How close the player's eye has to be to a turret's to climb in, and how much height difference
/// still counts (standing on the wall walk next to the pedestal).
inline constexpr float TurretReachHorizontal = 4.5f;
inline constexpr float TurretReachVertical = 3.0f;
/// Field of view through the turret: resting, and while the zoom is held.
inline constexpr float TurretBaseFov = 78.0f;
inline constexpr float TurretZoomFov = 32.0f;
/// The gun cannot be pointed straight up or into the floor of the platform.
inline constexpr float TurretMinPitch = -70.0f;
inline constexpr float TurretMaxPitch = 60.0f;
/// How long the zoom key has to be held (or released) before the zoom actually changes. A mouse
/// button read under relative capture can drop a frame; without this the view flickers.
inline constexpr float TurretZoomDebounce = 0.12f;
/// How wide the cone is in which a nearby turret counts as being looked at: a cone around the turret
/// body (metres of radius at its distance) plus a few degrees of slack.
inline constexpr float TurretLookRadius = 1.3f;
inline constexpr float TurretLookMarginDegrees = 6.0f;

/// Landing hard.
///
/// These were declared from the start and used by nothing: landing damage was a feel target with no
/// implementation, which is worse than no target at all. Landing on a slope while skiing redirects
/// the fall instead of absorbing it, so that path stays free — this is for slamming into something
/// flat.
/// @{
/// Impact speed below which a landing is free, in m/s. Changed from 34.0f -> 38.0f for Gravity = 22.0f
/// so ~30 m jetpack drops do not chip health unless slamming flat from extreme height.
inline constexpr float FallDamageSpeed = 38.0f;
/// Damage per m/s above that threshold. Terminal velocity (55 m/s) lands for about 34 damage.
inline constexpr float FallDamageScale = 1.6f;
/// @}

/// Atmospheric distance fog.
///
/// Controls how far across the valley the player can see before distant terrain and Strongholds
/// fade into atmospheric fog (used by levels that omit explicit fog start/end, such as
/// defense_base.json). Tweak these and rebuild to adjust visibility range without editing JSON.
/// @{
inline constexpr float FogStart = 300.0f;
inline constexpr float FogEnd = 900.0f;
inline constexpr bool UseHeightFog = false;
inline constexpr float FogHeight = 140.0f;
inline constexpr float FogHeightScale = 0.02f;
/// @}

}

}
