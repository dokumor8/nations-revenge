#include "Movement/PlayerController.h"

namespace
{
/// How far above the capsule's feet the ground probe starts. The distance it reports is measured
/// from there, so it is also the baseline for the gap to the surface.
constexpr float GroundProbeOffset = 0.3f;
}

#include <Urho3D/Graphics/Camera.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Physics/PhysicsEvents.h>
#include <Urho3D/Physics/PhysicsWorld.h>
#include <Urho3D/Scene/Scene.h>

#include "Combat/Health.h"
#include "Combat/Knockback.h"
#include "Core/CollisionLayers.h"
#include "Loadout/Loadout.h"
#include "World/WorldRegistry.h"

namespace Nr
{

PlayerController::PlayerController(Context* context)
    : LogicComponent(context)
{
    SetUpdateEventMask(USE_UPDATE | USE_FIXEDUPDATE);
}

void PlayerController::RegisterObject(Context* context)
{
    context->AddFactoryReflection<PlayerController>("Component/Nr/PlayerController");
}

void PlayerController::OnSceneSet(Scene* previousScene, Scene* scene)
{
    LogicComponent::OnSceneSet(previousScene, scene);
    if (auto* reg = WorldRegistry::Get(previousScene))
        reg->UnregisterPlayer(this);
    if (auto* reg = WorldRegistry::GetOrCreate(scene))
        reg->RegisterPlayer(this);
}

void PlayerController::Start()
{
    EnsureInitialized();
}

void PlayerController::EnsureInitialized()
{
    if (controller_)
        return;

    controller_ = node_->GetComponent<KinematicCharacterController>();
    if (!controller_)
    {
        URHO3D_LOGERROR("PlayerController needs a KinematicCharacterController on the same node");
        return;
    }

    ApplyPhysicsGravity();
    // We do our own horizontal damping, so the controller must not add any of its own.
    controller_->SetLinearDamping(0.0f);
    controller_->SetAngularDamping(0.0f);
    controller_->SetHeight(Tuning::PlayerHeight);
    controller_->SetDiameter(Tuning::PlayerDiameter);
    controller_->SetOffset(Vector3(0.0f, Tuning::PlayerHeight * 0.5f, 0.0f));
    controller_->SetStepHeight(0.5f);
    // Near-vertical surfaces count as ground. The game treats everything short of a true wall as
    // skiable, even where skiing it makes little sense.
    controller_->SetMaxSlope(89.0f);
    controller_->SetCollisionLayerAndMask(Layer::Player,
        Layer::World | Layer::Enemy | Layer::Trigger);

    // One call does two jobs, and the order matters.
    //
    // Bullet initialises its "jump axis" to +Z (its own Z-up convention) and setUp() does not
    // correct it, while stepUp() applies the whole vertical offset along that axis. Left alone, the
    // engine's vertical motion comes out as forward motion. A jump call with an explicit vector is
    // the only way to set the axis.
    //
    // It is also what sets the rise clamp, because it assigns Bullet's m_jumpSpeed outright. Doing
    // it with SetJumpSpeed afterwards does NOT work: the rbfx wrapper caches the value and skips the
    // call when it looks unchanged, so the clamp silently stays at whatever the jump set it to.
    // Using 1000.0f keeps Bullet's m_jumpSpeed ceiling uncapped for disc-jumps/knockback while
    // ApplyJetpack() clamps jetpack ascent to Tuning::JetpackMaxAscentSpeed.
    //
    // The velocity the call also applies is cleared immediately, so nothing is launched.
    controller_->Jump(Vector3(0.0f, 1000.0f, 0.0f));
    controller_->SetLinearVelocity(Vector3::ZERO);

    // Subscribed after the character controller has subscribed to the same event, so this runs
    // later and the teleport survives.
    if (auto* physics = node_->GetScene()->GetComponent<PhysicsWorld>())
        SubscribeToEvent(physics, E_PHYSICSPOSTUPDATE, URHO3D_HANDLER(PlayerController, HandlePhysicsPostUpdate));

    CreateCamera();

    previousPosition_ = node_->GetWorldPosition();
    hasPreviousPosition_ = true;
}

void PlayerController::CreateCamera()
{
    cameraNode_ = node_->CreateChild("Camera");
    cameraNode_->SetPosition(Vector3(0.0f, Tuning::PlayerEyeHeight, 0.0f));
    cameraNode_->CreateComponent<Camera>();
    UpdateCamera();
}

void PlayerController::HandlePhysicsPostUpdate(StringHash eventType, VariantMap& eventData)
{
    if (!hasPendingWarp_)
        return;

    node_->SetWorldPosition(pendingWarpPosition_);

    // Keep re-asserting until the controller has actually taken the position, so this cannot be
    // lost to handler ordering. Allow up to 1.2 m of vertical settle so warping slightly above
    // ground does not re-trigger the warp every step after landing.
    if (controller_)
    {
        const Vector3 raw = controller_->GetRawPosition();
        const float horiz = Vector2(raw.x_ - pendingWarpPosition_.x_, raw.z_ - pendingWarpPosition_.z_).Length();
        if (horiz < 0.5f && Abs(raw.y_ - pendingWarpPosition_.y_) < 1.2f)
            hasPendingWarp_ = false;
    }
}

void PlayerController::SetInputSource(InputSource* source)
{
    input_ = source;
}

void PlayerController::SetArmorStats(const ArmorStats& stats)
{
    walkSpeedScale_ = Max(0.1f, stats.walkSpeedScale_);
    armorEnergyScale_ = Max(0.1f, stats.energyScale_);
    armorRegenScale_ = Max(0.1f, stats.energyRegenScale_);
    UpdateDerivedEnergyStats();
}

void PlayerController::SetSuitBonuses(float energyMult, float regenMult)
{
    suitEnergyMult_ = Max(0.1f, energyMult);
    suitRegenMult_ = Max(0.1f, regenMult);
    UpdateDerivedEnergyStats();
}

void PlayerController::SetMovementParams(const MovementParams& params)
{
    params_ = params;
    ApplyPhysicsGravity();
    UpdateDerivedEnergyStats();
}

void PlayerController::ApplyPhysicsGravity()
{
    const Vector3 grav(0.0f, -params_.gravity_, 0.0f);
    if (controller_)
        controller_->SetGravity(grav);
    if (Scene* scene = node_ ? node_->GetScene() : nullptr)
    {
        if (auto* physics = scene->GetComponent<PhysicsWorld>())
            physics->SetGravity(grav);
    }
}

void PlayerController::UpdateDerivedEnergyStats()
{
    maxEnergy_ = params_.jetpackMaxEnergy_ * armorEnergyScale_ * suitEnergyMult_;
    energyRegenPerSecond_ = params_.jetpackRegenPerSecond_ * armorRegenScale_ * suitRegenMult_;
    energy_ = Clamp(energy_, 0.0f, maxEnergy_);
}

void PlayerController::WarpTo(const Vector3& position, float yaw)
{
    node_->SetWorldPosition(position);
    // Re-asserted every physics post-update until the controller agrees: see HandlePhysicsPostUpdate.
    pendingWarpPosition_ = position;
    hasPendingWarp_ = true;
    yaw_ = yaw;
    pitch_ = 0.0f;

    horizontalVelocity_ = Vector3::ZERO;
    measuredVelocity_ = Vector3::ZERO;
    previousPosition_ = position;
    hasPreviousPosition_ = true;
    energy_ = maxEnergy_;
    regenDelay_ = 0.0f;
    jumpCooldown_ = 0.0f;
    peakHeight_ = 0.0f;
    groundHeight_ = position.y_;
    wasThrusting_ = false;
    jetpackDepleted_ = false;
    prevJetpackHeld_ = false;
    thrusting_ = false;
    zoomed_ = false;
    gapCloseThisStep_ = 0.0f;
    hasSmoothedGroundNormal_ = false;
    smoothedGroundNormal_ = Vector3::UP;

    // The controller notices on its next physics pre-update that the node has moved and warps
    // itself, so setting the position is enough (WarpKinematic is protected anyway). Clearing the
    // linear velocity also clears its internal fall speed, which otherwise survives the teleport
    // and drops the player straight through the floor.
    if (controller_)
    {
        controller_->SetLinearVelocity(Vector3::ZERO);
        controller_->SetWalkIncrement(Vector3::ZERO);
    }
    skipMeasurement_ = true;

    UpdateCamera();
}

void PlayerController::SetTestVelocity(const Vector3& velocity)
{
    horizontalVelocity_ = Vector3(velocity.x_, 0.0f, velocity.z_);
    SetVerticalVelocity(velocity.y_);
}

void PlayerController::SetThirdPerson(bool enabled)
{
    thirdPerson_ = enabled;
    UpdateCamera();
}

void PlayerController::SetLook(float yaw, float pitch)
{
    yaw_ = yaw;
    pitch_ = Clamp(pitch, -Tuning::MaxPitchDegrees, Tuning::MaxPitchDegrees);
    UpdateCamera();
}

void PlayerController::ResetMeasurements()
{
    peakHeight_ = 0.0f;
    groundHeight_ = node_->GetWorldPosition().y_;
}

void PlayerController::Update(float timeStep)
{
    // Nothing to do per frame: movement is driven from FixedUpdate so that it is deterministic and
    // frame-rate independent, which the metrics harness depends on.
}

void PlayerController::FixedUpdate(float timeStep)
{
    EnsureInitialized();
    if (!controller_ || timeStep <= 0.0f)
        return;

    // Measure from the controller's RAW position. The node's transform is interpolated between
    // physics steps for smooth rendering, and differentiating that yields nonsense.
    const Vector3 position = GetPosition();
    if (skipMeasurement_)
    {
        measuredVelocity_ = Vector3::ZERO;
        skipMeasurement_ = false;
    }
    else if (hasPreviousPosition_ && timeStep > 0.0f)
    {
        measuredVelocity_ = (position - previousPosition_) / timeStep;
    }
    previousPosition_ = position;
    hasPreviousPosition_ = true;

    const InputState input = input_ ? input_->Sample(timeStep) : InputState{};

    if (!input.jetpack_ || energy_ >= Tuning::JetpackResumeEnergy)
        jetpackDepleted_ = false;
    else if (energy_ <= 0.0f && wasThrusting_)
        jetpackDepleted_ = true;

    const bool canThrust = !frozen_ && input.jetpack_ && energy_ > 0.0f && !jetpackDepleted_;

    UpdateGroundProbe(canThrust);

    // Remember how fast we are falling, so the landing redirect has an impact speed to work with:
    // by the time the controller reports us grounded it has already thrown its own vertical velocity
    // away. This must be the CURRENT rate, not the fastest ever reached during the fall. A long drop
    // that the jetpack later arrested was still remembered, and the redirect then fired with speed
    // the character no longer had - which is what launched it down a slope the moment it touched
    // down gently.
    if (!onGround_ && controller_)
        fallSpeed_ = Max(0.0f, -controller_->GetLinearVelocity().y_);

    // Frozen: something else owns the player (a manned turret, or a respawn wait). The look still
    // feeds the player's own yaw and pitch — that is how the turret's aim is read — but no movement
    // is applied and the character is held in place.
    if (frozen_)
    {
        ApplyLook(input);

        horizontalVelocity_ = Vector3::ZERO;
        measuredVelocity_ = Vector3::ZERO;
        previousPosition_ = position;
        hasPreviousPosition_ = true;
        fallSpeed_ = 0.0f;
        skiing_ = false;
        airBraking_ = false;
        wasOnGround_ = onGround_;
        prevJetpackHeld_ = input.jetpack_;
        wasThrusting_ = false;

        if (controller_)
        {
            controller_->SetLinearVelocity(Vector3::ZERO);
            controller_->SetWalkIncrement(Vector3::ZERO);
        }
        return;
    }

    ApplyLook(input);

    Vector3 localDirection(input.moveRight_, 0.0f, input.moveForward_);
    if (localDirection.LengthSquared() > 1e-6f)
        localDirection.Normalize();
    const Vector3 wishDirection = Quaternion(yaw_, Vector3::UP) * localDirection;

    skiHeld_ = input.ski_;
    airBraking_ = false;

    if (onGround_)
    {
        skiing_ = input.ski_;
        if (skiing_)
        {
            // The frame we touch down decides whether the fall was wasted, and whether it cost
            // anything: a redirected landing is free, a flat one is not.
            if (!wasOnGround_ && !ApplyLandingProjection(fallSpeed_))
                ApplyLandingDamage(fallSpeed_);
            ApplySkiing(timeStep, wishDirection, !canThrust);
        }
        else
        {
            if (!wasOnGround_)
                ApplyLandingDamage(fallSpeed_);
            ApplyWalking(timeStep, wishDirection);
        }
        fallSpeed_ = 0.0f;
    }
    else
    {
        skiing_ = false;
        ApplyAirborne(timeStep, wishDirection);
    }
    wasOnGround_ = onGround_;
    lastWishDirection_ = wishDirection;

    jumpCooldown_ -= timeStep;
    ApplyJetpack(timeStep, wishDirection, input, canThrust);

    if (input.jump_ && onGround_ && jumpCooldown_ <= 0.0f)
    {
        SetVerticalVelocity(params_.jumpSpeed_);
        jumpCooldown_ = Tuning::JumpCooldown;
        gapCloseThisStep_ = 0.0f;
    }

    // A blast is applied after the jetpack and the jump so that it adds to them rather than being
    // overwritten by them, and before the walk increment so the horizontal part is handed to the
    // controller this step. It is a one-shot velocity, not an acceleration: the model integrates it
    // exactly like momentum it already had, which is what makes a disc jump carry through a landing.
    ApplyPendingKnockback();

    // The horizontal displacement of this step. The vertical axis belongs to the controller.
    // Last, because it is a correction to whatever the rest of the model decided this step.
    ApplyWallSlide(timeStep);

    controller_->SetWalkIncrement(Vector3(horizontalVelocity_.x_ * timeStep, -gapCloseThisStep_,
        horizontalVelocity_.z_ * timeStep));
    gapCloseThisStep_ = 0.0f;

    // Track how high above the ground the player has been, which is what the jetpack feel targets
    // are measured in.
    const float height = position.y_;
    if (onGround_)
        groundHeight_ = height;
    peakHeight_ = Max(peakHeight_, height - groundHeight_);
}

void PlayerController::ApplyLook(const InputState& input)
{
    const float sensitivity = zoomed_
        ? Tuning::MouseSensitivity * Tuning::ZoomSensitivityScale
        : Tuning::MouseSensitivity;
    yaw_ = fmodf(yaw_ + input.lookYaw_ * sensitivity, 360.0f);
    pitch_ = Clamp(pitch_ + input.lookPitch_ * sensitivity,
        -Tuning::MaxPitchDegrees, Tuning::MaxPitchDegrees);

    UpdateCamera();
}

void PlayerController::UpdateCamera()
{
    if (!cameraNode_)
        return;

    const Quaternion look(pitch_, yaw_, 0.0f);
    // The controller is offset by +PlayerHeight/2, so the node sits at the capsule's feet and the eye
    // is simply PlayerEyeHeight above it. Subtracting half the height here, as if the origin were the
    // capsule's centre, put the view at knee level and made the whole world look about twice its size.
    const Vector3 eye(0.0f, Tuning::PlayerEyeHeight, 0.0f);

    if (!thirdPerson_)
    {
        cameraNode_->SetPosition(eye);
        cameraNode_->SetRotation(look);
        return;
    }

    const Vector3 forward = look * Vector3::FORWARD;
    float distance = Tuning::ThirdPersonDistance;

    // Do not put the camera inside the world. Pulling it in to whatever it can see keeps it usable
    // inside the half-pipe, where there is only a few metres of room behind the character.
    auto* physics = node_->GetScene() ? node_->GetScene()->GetComponent<PhysicsWorld>() : nullptr;
    if (physics)
    {
        const Vector3 origin = node_->GetWorldPosition() + Vector3(0.0f, Tuning::PlayerEyeHeight, 0.0f);
        PhysicsRaycastResult result;
        physics->RaycastSingle(result, Ray(origin, -forward), distance + 0.4f, Layer::World);
        if (result.body_)
            distance = Max(0.6f, result.distance_ - 0.4f);
    }

    cameraNode_->SetPosition(eye - forward * distance);
    cameraNode_->SetRotation(look);
}

void PlayerController::UpdateGroundProbe(bool suppressSlopeStick)
{
    groundNormalValid_ = false;
    groundDistance_ = M_LARGE_VALUE;
    slopeDegrees_ = 0.0f;

    auto* physics = node_->GetScene() ? node_->GetScene()->GetComponent<PhysicsWorld>() : nullptr;
    if (!physics)
    {
        onGround_ = controller_->OnGround();
        return;
    }

    // Probe from just above the capsule's feet, so the hit is the surface actually being stood on.
    const Vector3 origin = node_->GetWorldPosition() + Vector3(0.0f, GroundProbeOffset, 0.0f);
    PhysicsRaycastResult result;
    physics->RaycastSingle(result, Ray(origin, Vector3::DOWN), 2.0f, Layer::World);

    if (!result.body_ && onGround_)
    {
        // A near-vertical face is invisible to a ray pointing straight down, because the face recedes
        // as the ray falls: a character standing against one looks like it is standing on nothing.
        // The walking limit reads this probe, so on such a face it silently never applied and the
        // character could walk up a wall. Probing along the direction of travel finds the face.
        Vector3 direction(horizontalVelocity_.x_, 0.0f, horizontalVelocity_.z_);
        if (direction.LengthSquared() < 0.25f)
            direction = lastWishDirection_;

        if (direction.LengthSquared() >= 0.25f)
            physics->RaycastSingle(result, Ray(origin, direction.Normalized()), 2.0f, Layer::World);
    }

    if (result.body_)
    {
        groundNormal_ = result.normal_;
        groundDistance_ = result.distance_;
        groundNormalValid_ = true;
        slopeDegrees_ = acosf(Clamp(groundNormal_.DotProduct(Vector3::UP), -1.0f, 1.0f)) / M_DEGTORAD;
    }

    // The controller's step-down drops by at most one step height per step, so on a steep face at
    // speed it misses the surface and reports the character as airborne. It plainly is not: the probe
    // can see the face right underneath. Trusting the controller alone meant that skiing down a steep
    // face read as a fall - no slope force, the character floating off the surface, and the readout
    // saying AIR while visibly sliding.
    //
    // Three conditions keep this narrow. It applies only while skiing, so walking keeps the
    // controller's answer and stepping off a ledge still falls. It needs the probe to be inside
    // SkiStickDistance. And the character must be moving into or along the surface: moving away from
    // it is a launch off a lip, and treating that as grounded would project the velocity back onto the
    // ramp and discard the jump.
    bool probeSaysGrounded = false;
    if (!suppressSlopeStick && groundNormalValid_ && controller_)
    {
        const Vector3 velocity(horizontalVelocity_.x_, controller_->GetLinearVelocity().y_,
            horizontalVelocity_.z_);
        const float normalVel = velocity.DotProduct(groundNormal_);
        if (skiHeld_ && groundDistance_ <= Tuning::SkiStickDistance)
        {
            // While skiing uphill across convex heightmap triangle seams, a tiny positive normal
            // component (<= 1.2 m/s) while still touching the surface should not bounce the player
            // into the air; true ramp launches separate much faster or clear the surface gap.
            const bool gentleSeamClimb = wasOnGround_ && slopeDegrees_ >= 5.0f
                && groundDistance_ <= GroundProbeOffset + 0.35f && normalVel <= 1.2f;
            probeSaysGrounded = (normalVel <= 0.0f) || gentleSeamClimb;
        }
        else if (!skiHeld_ && wasOnGround_ && slopeDegrees_ <= params_.walkMaxSlopeDegrees_
            && groundDistance_ <= GroundProbeOffset + 0.55f && normalVel <= 0.5f)
        {
            // Braking with Ski released on a downhill slope: prevent Bullet's stepDown from
            // flickering airborne on every other step, which caused stumbling overshoots.
            probeSaysGrounded = true;
            const float gap = Max(0.0f, groundDistance_ - GroundProbeOffset - 0.05f);
            gapCloseThisStep_ = Max(gapCloseThisStep_, Min(gap, 0.45f));
        }
    }

    onGround_ = controller_->OnGround() || probeSaysGrounded;

    // Smooth ground normal lightly across consecutive grounded ski frames to suppress heightmap
    // triangle-seam jitter while climbing; snap immediately on landing or sharp corners (>= 22 deg).
    if (onGround_ && groundNormalValid_)
    {
        if (hasSmoothedGroundNormal_ && wasOnGround_ && skiHeld_
            && smoothedGroundNormal_.DotProduct(groundNormal_) > 0.927f)
        {
            smoothedGroundNormal_ = smoothedGroundNormal_.Lerp(groundNormal_, 0.45f).Normalized();
        }
        else
        {
            smoothedGroundNormal_ = groundNormal_;
            hasSmoothedGroundNormal_ = true;
        }
    }
    else
    {
        hasSmoothedGroundNormal_ = false;
    }
}

void PlayerController::ApplyWalking(float dt, const Vector3& wishDirection)
{
    // Walking is limited by steepness even though skiing is not: past this angle the character
    // cannot push themselves up the slope and slides back down instead. Without it they could walk
    // up anything, which is what letting the controller accept near-vertical ground also allowed.
    if (groundNormalValid_ && slopeDegrees_ > params_.walkMaxSlopeDegrees_)
    {
        const Vector3 gravity(0.0f, -params_.gravity_, 0.0f);
        Vector3 tangent = gravity - groundNormal_ * gravity.DotProduct(groundNormal_);
        tangent.y_ = 0.0f;
        horizontalVelocity_ += tangent * dt;
        horizontalVelocity_ *= Max(0.0f, 1.0f - params_.walkFriction_ * dt);
        return;
    }

    const float walkSpeed = params_.walkSpeed_ * walkSpeedScale_;
    const Vector3 target(wishDirection.x_ * walkSpeed, 0.0f, wishDirection.z_ * walkSpeed);
    const Vector3 delta = target - horizontalVelocity_;
    const float maxDelta = params_.walkAccel_ * dt;

    if (delta.LengthSquared() <= maxDelta * maxDelta)
        horizontalVelocity_ = target;
    else
        horizontalVelocity_ += delta.Normalized() * maxDelta;

    // Apply ground friction both when releasing keys AND when bleeding off excess ski/landing
    // speed above walkSpeed while holding WASD (so steering into a doorway or target pad brakes
    // crisply instead of sliding 10+ metres).
    if (wishDirection.LengthSquared() < 1e-6f)
    {
        horizontalVelocity_ *= Max(0.0f, 1.0f - params_.walkFriction_ * dt);
    }
    else
    {
        const float horizSpeed = Vector3(horizontalVelocity_.x_, 0.0f, horizontalVelocity_.z_).Length();
        if (horizSpeed > walkSpeed + 0.05f)
        {
            const float damped = Max(walkSpeed, horizSpeed * Max(0.0f, 1.0f - params_.walkFriction_ * dt));
            const float scale = damped / horizSpeed;
            horizontalVelocity_.x_ *= scale;
            horizontalVelocity_.z_ *= scale;
        }
    }
}

bool PlayerController::ApplyLandingProjection(float fallSpeed)
{
    if (fallSpeed <= 0.0f || !groundNormalValid_)
        return false;

    const float slopeDegrees = acosf(Clamp(groundNormal_.DotProduct(Vector3::UP), -1.0f, 1.0f)) / M_DEGTORAD;
    if (slopeDegrees < Tuning::LandingMinimumSlopeDegrees)
        return false;

    // Project the impact velocity onto the surface. What the ground takes away is the component
    // into the slope; what it gives back is everything along it, which on a steep face is most of
    // the fall.
    const Vector3 impact(horizontalVelocity_.x_, -fallSpeed, horizontalVelocity_.z_);
    const Vector3 projected = impact - groundNormal_ * impact.DotProduct(groundNormal_);

    // Both components have to be handed over. Keeping only the horizontal part and trusting the
    // controller to follow the slope looks fine on a gentle face and fails on a steep one: the
    // controller drops about one step height per step, which on a 70 degree face at speed is far
    // less than the surface falls away, so the character leaves the ground carrying the sideways
    // component alone - the bounce. The vertical part of the projected velocity is the descent
    // along the surface, and giving it to the controller is what keeps the character on the slope.
    horizontalVelocity_ = Vector3(projected.x_, 0.0f, projected.z_) * params_.landingMomentumRetention_;
    SetVerticalVelocity(projected.y_ * Tuning::SlopeFollowMargin);
    return true;
}

void PlayerController::ApplyLandingDamage(float fallSpeed)
{
    if (fallSpeed <= Tuning::FallDamageSpeed)
        return;

    // The player is damageable only because combat gave them a Health component. Movement does not
    // depend on combat, so a missing component simply means there is nothing to hurt.
    Health* health = node_->GetComponent<Health>();
    if (!health)
        return;

    health->ApplyDamage((fallSpeed - Tuning::FallDamageSpeed) * Tuning::FallDamageScale);
}

void PlayerController::ApplySkiing(float dt, const Vector3& wishDirection, bool allowSlopeFollow)
{
    // The whole trick of skiing: friction collapses, so the only thing left that can change your
    // velocity is the slope under you. Gravity's component along the surface is what accumulates
    // into speed, and because momentum is preserved through the next airborne phase it is also what
    // makes a good launch possible.
    if (groundNormalValid_)
    {
        const Vector3& normal = hasSmoothedGroundNormal_ ? smoothedGroundNormal_ : groundNormal_;
        const Vector3 gravity(0.0f, -params_.gravity_, 0.0f);
        Vector3 tangent = gravity - normal * gravity.DotProduct(normal);
        // Only the horizontal part matters: the controller owns the vertical axis.
        tangent.y_ = 0.0f;
        horizontalVelocity_ += tangent * (params_.skiSlopeFactor_ * dt);
    }

    // Steering is deliberately NOT a speed source: it accelerates towards the wish direction only
    // up to SkiSteerMaxSpeed, and never decelerates. Without the cap, flat-ground skiing would
    // accelerate forever at SkiSteerAccel and slopes would stop mattering.
    //
    // Subtle ski carving: when moving faster than 2 m/s with lateral input, smoothly rotate the
    // horizontal velocity around UP toward wishDirection without changing its magnitude.
    if (wishDirection.LengthSquared() > 1e-6f)
    {
        const float speed = Vector3(horizontalVelocity_.x_, 0.0f, horizontalVelocity_.z_).Length();
        if (speed > 2.0f)
        {
            const Vector3 velDir(horizontalVelocity_.x_ / speed, 0.0f, horizontalVelocity_.z_ / speed);
            const float dot = Clamp(velDir.DotProduct(wishDirection), -1.0f, 1.0f);
            const float crossY = velDir.z_ * wishDirection.x_ - velDir.x_ * wishDirection.z_;
            if (Abs(crossY) > 1e-4f)
            {
                const float angleDeg = atan2f(crossY, dot) / M_DEGTORAD;
                const float maxTurn = params_.skiCarveRateDegrees_ * dt;
                const float turnDeg = Clamp(angleDeg, -maxTurn, maxTurn);
                const Vector3 rotated = (Quaternion(turnDeg, Vector3::UP) * velDir) * speed;
                horizontalVelocity_.x_ = rotated.x_;
                horizontalVelocity_.z_ = rotated.z_;
            }
        }

        const float along = horizontalVelocity_.DotProduct(wishDirection);
        if (along < Tuning::SkiSteerMaxSpeed)
        {
            const float added = Min(Tuning::SkiSteerAccel * dt, Tuning::SkiSteerMaxSpeed - along);
            horizontalVelocity_ += wishDirection * added;
        }
    }

    horizontalVelocity_ *= Max(0.0f, 1.0f - params_.skiFriction_ * dt);

    if (allowSlopeFollow)
        ApplySlopeFollow(dt);
}

void PlayerController::ApplySlopeFollow(float dt)
{
    if (!groundNormalValid_ || !controller_)
        return;

    // Nothing to project on ground that is already flat, and running the projection there fights
    // the controller's own handling of it.
    if (slopeDegrees_ < 2.0f)
        return;

    const Vector3& normal = hasSmoothedGroundNormal_ ? smoothedGroundNormal_ : groundNormal_;
    const Vector3 velocity(horizontalVelocity_.x_, controller_->GetLinearVelocity().y_,
        horizontalVelocity_.z_);

    // Moving clearly away from the surface is a jump, launch, or lip drop — do not cancel it.
    // Allow a small convex-seam tolerance (<= 1.2 m/s) while actively grounded on a heightmap slope
    // so climbing over minor terrain facets stays smooth instead of micro-hopping.
    const float normalVel = velocity.DotProduct(normal);
    const bool allowGentleSeam = wasOnGround_ && slopeDegrees_ >= 5.0f
        && groundDistance_ <= GroundProbeOffset + 0.35f;
    if (normalVel > (allowGentleSeam ? 1.2f : 0.0f))
        return;

    const Vector3 along = velocity - normal * normalVel;
    horizontalVelocity_ = Vector3(along.x_, 0.0f, along.z_);

    SetVerticalVelocity(along.y_ * Tuning::SlopeFollowMargin);

    // Only pull downward to close a probe gap when descending or flat. Closing a gap downward
    // while climbing uphill (along.y_ > 0) fights the upward vertical velocity and causes jerky
    // frame-to-frame height oscillation on ascending slopes.
    if (along.y_ <= 0.0f)
    {
        const float gap = Max(0.0f, groundDistance_ - GroundProbeOffset - Tuning::SkiStickDeadband);
        gapCloseThisStep_ = Min(gap, Tuning::SkiStickPullMax * dt);
    }
    else
    {
        gapCloseThisStep_ = 0.0f;
    }
}

void PlayerController::ApplyWallSlide(float dt)
{
    // The controller refuses to move the character into a wall, but the model never hears about it:
    // its velocity carries on growing while the character stands still, and the moment the wall is
    // cleared all of that fires out at once. Flying against a wall is the clearest case, because
    // thrust and air control both keep feeding it.
    //
    // Probing along the direction of travel and taking the into-wall component out as it appears
    // means the model can only ever hold speed the character could actually be moving at. What is
    // left over slides along the wall, which is what should happen.
    auto* physics = node_->GetScene() ? node_->GetScene()->GetComponent<PhysicsWorld>() : nullptr;
    if (!physics)
        return;

    const Vector3 horizontal(horizontalVelocity_.x_, 0.0f, horizontalVelocity_.z_);
    const float speed = horizontal.Length();
    if (speed < 0.5f)
        return;

    const Vector3 direction = horizontal / speed;
    const Vector3 origin = node_->GetWorldPosition() + Vector3(0.0f, Tuning::PlayerHeight * 0.5f, 0.0f);
    const float reach = speed * dt + 0.35f;

    PhysicsRaycastResult result;
    physics->RaycastSingle(result, Ray(origin, direction), reach, Layer::World);
    if (!result.body_)
        return;

    const Vector3 normal = result.normal_;
    // Floors and ceilings are not walls; the slope handling deals with ground.
    if (Abs(normal.DotProduct(Vector3::UP)) > 0.7f)
        return;

    const float into = horizontal.DotProduct(normal);
    if (into >= 0.0f)
        return;

    horizontalVelocity_ -= normal * into;
}

void PlayerController::ApplyAirborne(float dt, const Vector3& wishDirection)
{
    ApplyAirControl(dt, wishDirection, params_.airControlAccel_, Tuning::AirControlMaxSpeed, true);
    horizontalVelocity_ *= Max(0.0f, 1.0f - params_.airDrag_ * dt);
}

void PlayerController::ApplyAirControl(float dt, const Vector3& wishDirection, float accel, float maxSpeed,
    bool allowBraking)
{
    // Steering, not a speed cap: the force accelerates you towards the wish direction only up to
    // maxSpeed *along that direction*, so it still bites while you are moving far faster in some
    // other direction. Capping the total speed instead (as this used to) meant air control switched
    // itself off exactly when the player most wanted it.
    if (wishDirection.LengthSquared() < 1e-6f)
        return;

    if (!allowBraking)
    {
        float added = accel * dt;
        if (maxSpeed > 0.0f)
        {
            const float along = horizontalVelocity_.DotProduct(wishDirection);
            if (along >= maxSpeed)
                return;
            added = Min(added, maxSpeed - along);
        }

        horizontalVelocity_ += wishDirection * added;
        return;
    }

    const float speedSq = Vector3(horizontalVelocity_.x_, 0.0f, horizontalVelocity_.z_).LengthSquared();
    if (speedSq < 1e-4f)
    {
        float added = accel * dt;
        if (maxSpeed > 0.0f)
            added = Min(added, maxSpeed);
        horizontalVelocity_ += wishDirection * added;
        return;
    }

    const float speed = sqrtf(speedSq);
    const Vector3 velDir(horizontalVelocity_.x_ / speed, 0.0f, horizontalVelocity_.z_ / speed);
    const float dot = Clamp(velDir.DotProduct(wishDirection), -1.0f, 1.0f);
    const Vector3 parallelWish = velDir * dot;
    const Vector3 perpWish = wishDirection - parallelWish;

    if (dot < 0.0f)
    {
        // Opposing horizontal motion: strong directional air-braking clamped so it stops cleanly
        // without reversing past WalkSpeed.
        airBraking_ = true;
        const float brakeMag = Min(params_.airBrakeAccel_ * (-dot) * dt, speed);
        horizontalVelocity_ -= velDir * brakeMag;
    }
    else
    {
        float added = accel * dt;
        if (maxSpeed > 0.0f)
        {
            const float along = horizontalVelocity_.DotProduct(wishDirection);
            added = along >= maxSpeed ? 0.0f : Min(added, maxSpeed - along);
        }
        horizontalVelocity_ += parallelWish * added;
    }

    if (perpWish.LengthSquared() > 1e-6f)
        horizontalVelocity_ += perpWish * (params_.airCarveAccel_ * dt);
}

void PlayerController::ApplyJetpack(float dt, const Vector3& wishDirection, const InputState& input,
    bool canThrust)
{
    thrusting_ = false;

    if (canThrust)
    {
        thrusting_ = true;
        energy_ = Max(0.0f, energy_ - params_.jetpackDrainPerSecond_ * dt);
        regenDelay_ = params_.jetpackRegenDelay_;

        // Accelerate, do not pin. The controller integrates gravity for us, so this is the gross
        // thrust and the net climb is (JetpackAscentAccel - gravity).
        if (controller_)
        {
            float verticalVelocity = controller_->GetLinearVelocity().y_;
            if (onGround_ && (!wasThrusting_ || verticalVelocity < params_.jetpackLiftoffSpeed_))
                verticalVelocity = Max(verticalVelocity, params_.jetpackLiftoffSpeed_);
            SetVerticalVelocity(
                Min(verticalVelocity + params_.jetpackAscentAccel_ * dt, params_.jetpackMaxAscentSpeed_));
        }

        // Thrust straight up. Steering comes from WASD, with more authority than a plain glide so
        // that "hold jetpack and W" climbs and accelerates forwards. Never re-apply air-braking here.
        ApplyAirControl(dt, wishDirection, params_.jetpackFlyAccel_, Tuning::JetpackFlyMaxSpeed, false);
    }
    else
    {
        if (input.jetpack_ && !prevJetpackHeld_ && onGround_ && jumpCooldown_ <= 0.0f)
        {
            SetVerticalVelocity(Tuning::ZeroFuelJumpSpeed);
            jumpCooldown_ = Tuning::JumpCooldown;
            gapCloseThisStep_ = 0.0f;
        }

        if (regenDelay_ > 0.0f)
        {
            regenDelay_ -= dt;
        }
        else
        {
            // Fuel comes back whenever the jetpack is not firing, after a short cooldown — in the air
            // just as much as on the ground.
            energy_ = Min(maxEnergy_, energy_ + energyRegenPerSecond_ * dt);
        }
    }

    wasThrusting_ = thrusting_;
    prevJetpackHeld_ = input.jetpack_;
}

void PlayerController::ApplyPendingKnockback()
{
    auto* receiver = node_->GetComponent<KnockbackReceiver>();
    if (!receiver)
        return;

    const Vector3 impulse = receiver->ConsumeImpulse();
    if (impulse.LengthSquared() <= 1e-8f)
        return;

    // The model owns the horizontal axis and the controller owns the vertical, so the blast is split
    // the same way every other force in this file is. Adding to the controller's current vertical
    // velocity rather than replacing it means a blast mid-jetpack keeps the thrust already banked.
    horizontalVelocity_ += Vector3(impulse.x_, 0.0f, impulse.z_);

    if (controller_)
        SetVerticalVelocity(controller_->GetLinearVelocity().y_ + impulse.y_);
    if (impulse.y_ > 0.0f)
        gapCloseThisStep_ = 0.0f;
}

void PlayerController::SetVerticalVelocity(float speed)
{
    // setLinearVelocity() splits its argument: the horizontal part becomes the walk direction and
    // the vertical part becomes the controller's internal vertical velocity. A purely vertical
    // vector therefore sets the ascent rate outright, which is all a jetpack needs. Because it is
    // re-applied every step while thrust is held, the climb stays at a steady rate instead of
    // accumulating without limit.
    if (controller_)
        controller_->SetLinearVelocity(Vector3(0.0f, speed, 0.0f));
}

float PlayerController::GetMeasuredHorizontalSpeed() const
{
    return Vector3(measuredVelocity_.x_, 0.0f, measuredVelocity_.z_).Length();
}

float PlayerController::GetVerticalVelocity() const
{
    return controller_ ? controller_->GetLinearVelocity().y_ : 0.0f;
}

Vector3 PlayerController::GetPosition() const
{
    if (controller_)
        return controller_->GetRawPosition();
    return node_->GetWorldPosition();
}

}
