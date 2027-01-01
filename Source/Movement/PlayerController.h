//
// The player: a kinematic character controller driven by a momentum-based ski/jetpack model.
//
// Split of responsibility with the engine's KinematicCharacterController
// ---------------------------------------------------------------------
// Bullet's kinematic controller is built for walking: it integrates the vertical axis itself
// (gravity, a rise-speed clamp, a fall-speed clamp, step up and step down) and treats the vector
// handed to setWalkDirection as a per-step *displacement*, not a velocity.
//
// So:
//   * HORIZONTAL motion is ours. We own a velocity vector and integrate acceleration, friction and
//     slope forces into it each fixed step, then hand the controller "velocity * dt".
//   * VERTICAL motion is the controller's. Gravity and landing work, but the ascent rate is clamped
//     internally and exposed only through jump(). Pinning that clamp is how the jetpack thrusts —
//     see PinVerticalVelocity().
//
// This split is deliberate: it gives a real momentum model on the horizontal plane (which is where
// skiing lives) while leaving step, slope and landing resolution to proven engine code.
//
#pragma once

#include <Urho3D/Math/Vector3.h>
#include <Urho3D/Physics/KinematicCharacterController.h>
#include <Urho3D/Scene/LogicComponent.h>

#include "Core/Tuning.h"
#include "Input/InputSource.h"
#include "Movement/MovementParams.h"

namespace Nr
{

using namespace Urho3D;

struct ArmorStats;

class PlayerController : public LogicComponent
{
    URHO3D_OBJECT(PlayerController, LogicComponent);

public:
    explicit PlayerController(Context* context);
    static void RegisterObject(Context* context);

    void Start() override;
    void Update(float timeStep) override;
    void FixedUpdate(float timeStep) override;

    /// True once the controller has found and configured its KinematicCharacterController.
    bool IsInitialized() const { return controller_ != nullptr; }

    // ---- driving it ----------------------------------------------------------------

    void SetInputSource(InputSource* source);
    /// Apply armour speed/energy/regen scaling (preserving any active suit module bonuses).
    void SetArmorStats(const ArmorStats& stats);
    /// Apply suit module multipliers on top of the active armour stats.
    void SetSuitBonuses(float energyMult, float regenMult);
    /// Live runtime movement parameters (synced to PhysicsWorld + KinematicCharacterController).
    const MovementParams& GetMovementParams() const { return params_; }
    void SetMovementParams(const MovementParams& params);
    /// Float the camera behind the character instead of in its eyes.
    void SetThirdPerson(bool enabled);
    bool IsThirdPerson() const { return thirdPerson_; }
    /// Scale mouse look sensitivity while zoomed (on-foot optics or mounted turret zoom).
    void SetZoomed(bool zoomed) { zoomed_ = zoomed; }
    bool IsZoomed() const { return zoomed_; }

    /// Hold the character still while something else owns it (a manned turret). The look is still
    /// read, so the same mouse deltas steer whatever is in charge, but no movement is applied and
    /// the character is held in place.
    void SetFrozen(bool frozen) { frozen_ = frozen; }
    bool IsFrozen() const { return frozen_; }

    /// Point the view somewhere, in degrees. Used when ownership changes hands (climbing into a
    /// turret hands the turret's facing to the player's look, and the way back returns it).
    void SetLook(float yaw, float pitch);

    /// Place the player and clear all movement state. Used for spawning, respawns and by the
    /// metrics harness before every maneuver.
    void WarpTo(const Vector3& position, float yaw);

    /// Give the player a velocity outright. Only the metrics harness uses this, to start a maneuver
    /// already moving (for example to test what a landing does to speed).
    void SetTestVelocity(const Vector3& velocity);

    // ---- reading it ---------------------------------------------------------------

    /// Velocity measured from actual position deltas over the last fixed step: this is the truth
    /// after collision resolution, which makes it the right number to tune against.
    const Vector3& GetMeasuredVelocity() const { return measuredVelocity_; }
    float GetMeasuredSpeed() const { return measuredVelocity_.Length(); }
    /// Horizontal part of the measured velocity. Worth showing separately: the total drops sharply
    /// on landing purely because the vertical part is absorbed, which reads like lost momentum.
    float GetMeasuredHorizontalSpeed() const;
    /// The horizontal velocity the model is trying to produce, before collisions.
    const Vector3& GetModelVelocity() const { return horizontalVelocity_; }
    float GetModelSpeed() const { return Vector3(horizontalVelocity_.x_, 0.0f, horizontalVelocity_.z_).Length(); }

    /// The player's authoritative position. Read this rather than the node's transform.
    Vector3 GetPosition() const;

    bool IsOnGround() const { return onGround_; }
    bool IsSkiing() const { return skiing_; }
    /// Whether the ground probe found a surface this step, and the angle it reported. Diagnostic.
    bool HasGroundNormal() const { return groundNormalValid_; }
    /// Distance the ground probe found, for diagnostics.
    float GetGroundDistance() const { return groundDistance_; }
    /// Impact speed the landing redirect would use right now, for diagnostics.
    float GetFallSpeed() const { return fallSpeed_; }
    bool IsThrusting() const { return thrusting_; }
    bool IsAirBraking() const { return airBraking_; }
    float GetSlopeDegrees() const { return slopeDegrees_; }
    float GetWalkSpeed() const { return params_.walkSpeed_ * walkSpeedScale_; }
    float GetEnergy() const { return energy_; }
    float GetMaxEnergy() const { return maxEnergy_; }
    float GetEnergyFraction() const { return maxEnergy_ > 0.0f ? energy_ / maxEnergy_ : 0.0f; }
    /// The controller's internal vertical velocity, in m/s. Diagnostic only.
    float GetVerticalVelocity() const;

    float GetYaw() const { return yaw_; }
    float GetPitch() const { return pitch_; }

    /// Peak height above the ground recorded since the last ResetMeasurements().
    float GetPeakHeight() const { return peakHeight_; }
    void ResetMeasurements();

protected:
    void OnSceneSet(Scene* previousScene, Scene* scene) override;

private:
    /// One-time setup, driven from every entry point rather than trusting the engine's component
    /// start order. Movement silently doing nothing is the worst possible failure mode here.
    void EnsureInitialized();
    /// The character controller rewrites the node transform from its own state every physics
    /// post-update, so a teleport has to be re-asserted after that has happened.
    void HandlePhysicsPostUpdate(StringHash eventType, VariantMap& eventData);
    void UpdateGroundProbe(bool suppressSlopeStick = false);
    void ApplyLook(const InputState& input);
    void ApplyWalking(float dt, const Vector3& wishDirection);
    void ApplySkiing(float dt, const Vector3& wishDirection, bool allowSlopeFollow = true);
    void ApplyAirborne(float dt, const Vector3& wishDirection);
    /// Steering force towards a direction, capped along that direction rather than in total.
    /// When allowBraking is true, opposing input applies directional air-braking and perpendicular
    /// input applies air-carving; ApplyJetpack passes false so braking is never applied twice.
    void ApplyAirControl(float dt, const Vector3& wishDirection, float accel, float maxSpeed,
        bool allowBraking = true);
    void UpdateDerivedEnergyStats();
    /// Redirect a fall into the slope under the player. Returns true if it actually redirected,
    /// which is also what decides whether the landing is allowed to hurt.
    bool ApplyLandingProjection(float fallSpeed);
    /// Charge health for a hard landing that was not redirected. See Tuning::FallDamageSpeed.
    void ApplyLandingDamage(float fallSpeed);
    /// Keep the character on the surface it is descending. See the definition for why.
    void ApplySlopeFollow(float dt);
    /// Remove the part of the model velocity that is driving into a wall. See the definition.
    void ApplyWallSlide(float dt);
    void ApplyJetpack(float dt, const Vector3& wishDirection, const InputState& input, bool canThrust);
    /// Take any velocity a blast queued on this node and add it to the model. See Combat/Knockback.h.
    void ApplyPendingKnockback();

    /// Set the controller's internal vertical velocity outright.
    void SetVerticalVelocity(float speed);
    void CreateCamera();
    void UpdateCamera();

    void ApplyPhysicsGravity();

    WeakPtr<KinematicCharacterController> controller_;
    WeakPtr<Node> cameraNode_;
    InputSource* input_{};

    MovementParams params_{MovementParams::Defaults()};
    Vector3 horizontalVelocity_;
    Vector3 measuredVelocity_;
    Vector3 previousPosition_;
    Vector3 groundNormal_{Vector3::UP};
    Vector3 smoothedGroundNormal_{Vector3::UP};
    bool hasSmoothedGroundNormal_{};
    bool groundNormalValid_{};
    bool onGround_{};
    bool skiing_{};
    bool thrusting_{};
    bool wasThrusting_{};
    bool jetpackDepleted_{};
    bool prevJetpackHeld_{};
    bool airBraking_{};
    /// Set while something else owns the player: the input is read for its look, nothing else.
    bool frozen_{};
    float slopeDegrees_{};
    float walkSpeedScale_{1.0f};
    float armorEnergyScale_{1.0f};
    float armorRegenScale_{1.0f};
    float suitEnergyMult_{1.0f};
    float suitRegenMult_{1.0f};
    float maxEnergy_{Tuning::JetpackMaxEnergy};
    float energyRegenPerSecond_{Tuning::JetpackRegenPerSecond};
    float energy_{Tuning::JetpackMaxEnergy};
    float regenDelay_{};
    float jumpCooldown_{};
    float yaw_{};
    float pitch_{};
    float peakHeight_{};
    float groundHeight_{};
    bool hasPreviousPosition_{};
    /// Fastest fall since leaving the ground. The controller zeroes its own vertical velocity the
    /// moment it touches down, so the impact speed has to be remembered from the step before.
    float fallSpeed_{};
    bool wasOnGround_{};
    /// Set by WarpTo so the step that follows a teleport is not mistaken for a huge velocity.
    bool skipMeasurement_{};
    bool hasPendingWarp_{};
    Vector3 pendingWarpPosition_;
    /// Distance to the surface the ground probe found, and whether skiing was held this step.
    float groundDistance_{};
    bool skiHeld_{};
    bool thirdPerson_{};
    bool zoomed_{};
    /// How far down the character is moved this step to close a gap to the surface, in metres.
    float gapCloseThisStep_{};
    /// The direction the player asked to move last step. The ground probe falls back to it when the
    /// character is standing still against a face, where there is no velocity to point a ray along.
    Vector3 lastWishDirection_;
};

}
