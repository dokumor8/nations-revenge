#include "Test/BotInput.h"

#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Math/Ray.h>
#include <Urho3D/Physics/PhysicsWorld.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

#include "Combat/Health.h"
#include "Combat/RepairPack.h"
#include "Combat/Weapon.h"
#include "Core/CollisionLayers.h"
#include "Core/Tuning.h"
#include "Loadout/Loadout.h"
#include "Movement/PlayerController.h"
#include "World/AutoTurret.h"
#include "World/Enemy.h"
#include "World/Progression.h"
#include "World/Structure.h"

namespace Nr
{

namespace
{

float WrapAngleDelta(float delta)
{
    while (delta > 180.0f)
        delta -= 360.0f;
    while (delta < -180.0f)
        delta += 360.0f;
    return delta;
}

bool HasLineOfSight(PhysicsWorld* physics, const Vector3& from, const Vector3& to)
{
    if (!physics)
        return true;

    const Vector3 delta = to - from;
    const float distance = delta.Length();
    if (distance < 0.2f)
        return true;

    PhysicsRaycastResult result;
    physics->RaycastSingle(result, Ray(from, delta / distance), Max(distance - 0.8f, 0.0f), Layer::World);
    return !result.body_;
}

} // namespace

BotInputSource::BotInputSource(Context* context)
    : InputSource(context)
{
}

void BotInputSource::Bind(Scene* scene, PlayerController* player, WeaponHolder* holder, Health* health,
    RepairPack* repair, Structure* generator, const Vector3& baseCenter, Progression* progression)
{
    scene_ = scene;
    player_ = player;
    holder_ = holder;
    health_ = health;
    repair_ = repair;
    generator_ = generator;
    baseCenter_ = baseCenter;
    progression_ = progression;
    Reset();
}

void BotInputSource::Reset()
{
    strafeTimer_ = 0.0f;
    strafeSign_ = 1.0f;
    jetCooldown_ = 0.0f;
    jetBurst_ = 0.0f;
    swapCooldown_ = 0.0f;
    useCooldown_ = 0.0f;
    stuckTimer_ = 0.0f;
    ClearLastState();
}

InputState BotInputSource::SampleImpl(float timeStep)
{
    InputState state;
    if (!scene_ || !player_ || player_->IsFrozen() || (health_ && !health_->IsAlive()))
        return state;

    strafeTimer_ -= timeStep;
    if (strafeTimer_ <= 0.0f)
    {
        strafeTimer_ = 2.2f;
        strafeSign_ = -strafeSign_;
    }
    jetCooldown_ = Max(0.0f, jetCooldown_ - timeStep);
    jetBurst_ = Max(0.0f, jetBurst_ - timeStep);
    swapCooldown_ = Max(0.0f, swapCooldown_ - timeStep);
    useCooldown_ = Max(0.0f, useCooldown_ - timeStep);

    const Vector3 pos = player_->GetPosition();
    const Vector3 eye = pos + Vector3(0.0f, Tuning::PlayerEyeHeight, 0.0f);
    auto* physics = scene_->GetComponent<PhysicsWorld>();
    const Vector3 guardPoint = generator_ ? generator_->GetNode()->GetWorldPosition() : baseCenter_;

    // Route around Home Base A walls/doorways when moving from respawn room or hall to exterior.
    auto routeTarget = [&](const Vector3& target) -> Vector3
    {
        if (!generator_)
            return target;

        const Vector3 rel = pos - baseCenter_;
        const Vector3 tgtRel = target - baseCenter_;

        // Inside South Respawn Room -> always exit North through South hall doorway if target is outside.
        if (Abs(rel.x_) < 9.5f && rel.z_ < -17.5f && rel.z_ > -34.0f
            && (Abs(tgtRel.x_) > 8.5f || tgtRel.z_ > -17.5f))
            return baseCenter_ + Vector3(0.0f, 0.0f, -12.0f);

        // Inside Generator Hall -> exit via nearest hall doorway if target is outside the hall.
        if (Abs(rel.x_) < 22.0f && Abs(rel.z_) < 18.0f
            && (Abs(tgtRel.x_) > 23.0f || Abs(tgtRel.z_) > 19.0f))
        {
            const Vector3 doors[3] = {
                baseCenter_ + Vector3(0.0f, 0.0f, 24.0f),
                baseCenter_ + Vector3(28.0f, 0.0f, 0.0f),
                baseCenter_ + Vector3(-28.0f, 0.0f, 0.0f),
            };
            Vector3 best = doors[0];
            float bestD = (target - doors[0]).LengthSquared();
            for (int i = 1; i < 3; ++i)
            {
                const float d = (target - doors[i]).LengthSquared();
                if (d < bestD)
                {
                    bestD = d;
                    best = doors[i];
                }
            }
            return best;
        }

        // Inside Courtyard -> exit via nearest open gate if target is outside courtyard.
        if (Abs(rel.x_) < 98.0f && Abs(rel.z_) < 88.0f
            && (Abs(tgtRel.x_) > 102.0f || Abs(tgtRel.z_) > 92.0f))
        {
            const Vector3 gates[3] = {
                baseCenter_ + Vector3(0.0f, 0.0f, 98.0f),
                baseCenter_ + Vector3(108.0f, 0.0f, 0.0f),
                baseCenter_ + Vector3(-108.0f, 0.0f, 0.0f),
            };
            Vector3 best = gates[0];
            float bestD = (target - gates[0]).LengthSquared();
            for (int i = 1; i < 3; ++i)
            {
                const float d = (target - gates[i]).LengthSquared();
                if (d < bestD)
                {
                    bestD = d;
                    best = gates[i];
                }
            }
            return best;
        }

        return target;
    };

    // Helper: steer camera smoothly toward a 3D world point; returns angular error in degrees.
    auto aimAt = [&](const Vector3& target) -> float
    {
        const Vector3 delta = target - eye;
        const float horiz = Vector2(delta.x_, delta.z_).Length();
        if (horiz < 0.05f && Abs(delta.y_) < 0.05f)
            return 0.0f;

        const float desiredYaw = atan2f(delta.x_, delta.z_) / M_DEGTORAD;
        const float desiredPitch = -atan2f(delta.y_, Max(horiz, 0.05f)) / M_DEGTORAD;

        const float yawErr = WrapAngleDelta(desiredYaw - player_->GetYaw());
        const float pitchErr = Clamp(desiredPitch, -Tuning::MaxPitchDegrees, Tuning::MaxPitchDegrees)
            - player_->GetPitch();

        // Human-like turn speed (~240 deg/s).
        const float maxTurn = 240.0f * timeStep;
        const float stepYaw = Clamp(yawErr, -maxTurn, maxTurn);
        const float stepPitch = Clamp(pitchErr, -maxTurn, maxTurn);
        state.lookYaw_ = stepYaw / Tuning::MouseSensitivity;
        state.lookPitch_ = stepPitch / Tuning::MouseSensitivity;
        return sqrtf(yawErr * yawErr + pitchErr * pitchErr);
    };

    // Helper: move horizontally toward a target point using current facing.
    auto moveToward = [&](const Vector3& rawTarget, float desiredStopDist) -> float
    {
        const Vector3 target = routeTarget(rawTarget);
        Vector3 to = target - pos;
        to.y_ = 0.0f;
        const float dist = to.Length();
        if (dist <= desiredStopDist)
        {
            stuckTimer_ = 0.0f;
            return dist;
        }

        const Vector3 dir = to / dist;
        const Vector3 fwd = Quaternion(player_->GetYaw(), Vector3::UP) * Vector3::FORWARD;
        const Vector3 right = Quaternion(player_->GetYaw(), Vector3::UP) * Vector3::RIGHT;
        state.moveForward_ = Clamp(dir.DotProduct(fwd), -1.0f, 1.0f);
        state.moveRight_ = Clamp(dir.DotProduct(right), -1.0f, 1.0f);

        // Ski on downhill faces when moving fast; short jetpack hops to clear walls/ledges.
        if (player_->IsOnGround() && player_->GetSlopeDegrees() > 12.0f && player_->GetMeasuredHorizontalSpeed() > 8.0f)
            state.ski_ = true;

        if (player_->GetMeasuredHorizontalSpeed() < 1.2f)
            stuckTimer_ += timeStep;
        else
            stuckTimer_ = 0.0f;

        if (stuckTimer_ > 0.65f && player_->GetEnergyFraction() > 0.25f)
        {
            jetBurst_ = 0.70f;
            stuckTimer_ = 0.0f;
        }

        if (jetBurst_ > 0.0f && player_->GetEnergyFraction() > 0.25f)
            state.jetpack_ = true;
        else if (jetCooldown_ <= 0.0f && player_->GetEnergyFraction() > 0.65f && dist > 40.0f)
        {
            jetBurst_ = 0.55f;
            jetCooldown_ = 3.5f;
            state.jetpack_ = true;
        }
        return (rawTarget - pos).Length();
    };

    // 1. Repair generator when hurt and repair pack is ready/active.
    if (generator_ && generator_->GetFraction() < 0.78f && repair_
        && (repair_->IsReady() || repair_->IsActive()))
    {
        const Vector3 genPos = generator_->GetNode()->GetWorldPosition();
        const float dist = moveToward(genPos, RepairPack::Radius * 0.65f);
        aimAt(genPos + Vector3(0.0f, 1.5f, 0.0f));
        if (dist <= RepairPack::Radius * 0.85f && repair_->IsReady())
            state.repair_ = true;
        return state;
    }

    // 2. Resupply at the loadout station if low on health (with no pending heal) or out of ammo.
    const Weapon* w0 = holder_ ? holder_->GetWeapon(0) : nullptr;
    const Weapon* w1 = holder_ ? holder_->GetWeapon(1) : nullptr;
    const bool allDry = (!w0 || w0->IsEmpty()) && (!w1 || w1->IsEmpty());
    const bool needsHeal = health_ && health_->GetFraction() < 0.45f
        && (health_->GetCurrent() + health_->GetHealingPool()) < health_->GetMax() * 0.75f;
    if (allDry || needsHeal)
    {
        ea::vector<Node*> stations;
        scene_->GetChildrenWithComponent(stations, LoadoutStation::GetTypeStatic(), true);
        Node* bestStation = nullptr;
        float bestDist = M_LARGE_VALUE;
        for (Node* sNode : stations)
        {
            auto* st = sNode ? sNode->GetComponent<LoadoutStation>() : nullptr;
            if (!st || st->IsLocked())
                continue;
            const float d = (sNode->GetWorldPosition() - pos).Length();
            if (d < bestDist)
            {
                bestDist = d;
                bestStation = sNode;
            }
        }
        if (bestStation)
        {
            const Vector3 stPos = bestStation->GetWorldPosition();
            aimAt(stPos + Vector3(0.0f, 1.2f, 0.0f));
            moveToward(stPos, 1.8f);
            if (bestDist <= 3.2f)
                state.use_ = true;
            return state;
        }
    }

    // 3. Swap away from an empty weapon slot if the other slot still has ammo.
    if (holder_ && swapCooldown_ <= 0.0f)
    {
        const unsigned active = holder_->GetActiveSlot();
        const Weapon* activeWeapon = holder_->GetWeapon(active);
        const Weapon* otherWeapon = holder_->GetWeapon(1u - active);
        if (activeWeapon && activeWeapon->IsEmpty() && otherWeapon && !otherWeapon->IsEmpty())
        {
            state.weaponSwitch_ = true;
            swapCooldown_ = 0.5f;
        }
    }

    // 4. Find the most dangerous alive enemy (closest to the generator, breaking ties by distance).
    ea::vector<Node*> enemyNodes;
    scene_->GetChildrenWithComponent(enemyNodes, Enemy::GetTypeStatic(), true);

    Node* targetNode = nullptr;
    float bestScore = M_LARGE_VALUE;
    float nearestEnemyToBase = M_LARGE_VALUE;
    for (Node* eNode : enemyNodes)
    {
        auto* enemy = eNode ? eNode->GetComponent<Enemy>() : nullptr;
        if (!enemy || !enemy->IsAlive())
            continue;
        const float toGen = (eNode->GetWorldPosition() - guardPoint).Length();
        const float toMe = (eNode->GetWorldPosition() - pos).Length();
        nearestEnemyToBase = Min(nearestEnemyToBase, toGen);
        // Prioritize wave attackers / threats near Home Base rather than distant Outpost garrisons.
        if (toGen > 420.0f && toMe > 180.0f)
            continue;
        const float score = toGen * 0.7f + toMe * 0.3f;
        if (score < bestScore)
        {
            bestScore = score;
            targetNode = eNode;
        }
    }

    // 4b. When no enemy is close to the base and we have Credits, build/upgrade an AutoTurret socket.
    if (progression_ && (!targetNode || nearestEnemyToBase > 140.0f))
    {
        ea::vector<Node*> socketNodes;
        scene_->GetChildrenWithComponent(socketNodes, AutoTurret::GetTypeStatic(), true);
        AutoTurret* bestSocket = nullptr;
        float bestSocketDist = M_LARGE_VALUE;
        for (Node* sNode : socketNodes)
        {
            auto* turret = sNode ? sNode->GetComponent<AutoTurret>() : nullptr;
            if (!turret)
                continue;
            const bool canBuild = !turret->IsBuilt()
                && progression_->IsUnlocked(Progression::BlueprintForTurret(progression_->GetSelectedTurret()))
                && progression_->CanAfford(Progression::GetTurretBuildCost(progression_->GetSelectedTurret()));
            const bool canUpgrade = turret->IsBuilt() && turret->GetTier() < 3
                && progression_->CanAfford(Progression::GetTurretUpgradeCost(turret->GetTier()));
            if (!canBuild && !canUpgrade)
                continue;
            const float d = (sNode->GetWorldPosition() - pos).Length();
            if (d < bestSocketDist)
            {
                bestSocketDist = d;
                bestSocket = turret;
            }
        }
        if (bestSocket)
        {
            const Vector3 sPos = bestSocket->GetNode()->GetWorldPosition();
            const float aimErr = aimAt(sPos + Vector3(0.0f, 0.9f, 0.0f));
            moveToward(sPos, 2.8f);
            if (bestSocketDist <= 4.0f && aimErr < 18.0f && useCooldown_ <= 0.0f)
            {
                state.use_ = true;
                useCooldown_ = 0.45f;
            }
            return state;
        }
    }

    if (!targetNode)
    {
        // Between waves: patrol the North courtyard in front of the hall so we are ready for any gate.
        const Vector3 standby = baseCenter_ + Vector3(0.0f, 0.0f, 45.0f);
        moveToward(standby, 10.0f);
        aimAt(baseCenter_ + Vector3(0.0f, 6.0f, 120.0f));
        return state;
    }

    const Vector3 targetAim = targetNode->GetWorldPosition() + Vector3(0.0f, 1.15f, 0.0f);
    const float aimErr = aimAt(targetAim);
    const float dist = (targetNode->GetWorldPosition() - pos).Length();

    if (dist > 55.0f)
    {
        moveToward(targetNode->GetWorldPosition(), 35.0f);
    }
    else
    {
        // Strafe while keeping a safe distance from splashes.
        state.moveRight_ = strafeSign_;
        if (dist < 18.0f)
            state.moveForward_ = -0.8f;
        else if (dist > 35.0f)
            state.moveForward_ = 0.7f;
    }

    if (aimErr < 8.0f && dist < 190.0f && HasLineOfSight(physics, eye, targetAim))
        state.fire_ = true;

    return state;
}

}
