#include "Test/BotInput.h"

#include <Urho3D/Math/BoundingBox.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Math/Ray.h>
#include <Urho3D/Physics/CollisionShape.h>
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

bool HasLineOfSight(PhysicsWorld* physics, Structure* generator, const Vector3& from,
    const Vector3& to, bool* outBlockedByGen = nullptr)
{
    if (outBlockedByGen)
        *outBlockedByGen = false;

    const Vector3 delta = to - from;
    const float distance = delta.Length();
    if (distance < 0.2f)
        return true;

    const Vector3 dir = delta / distance;
    if (physics)
    {
        PhysicsRaycastResult result;
        physics->RaycastSingle(result, Ray(from, dir), Max(distance - 0.8f, 0.0f), Layer::World);
        if (result.body_)
            return false;
    }

    if (generator && generator->GetNode())
    {
        BoundingBox genBox;
        if (auto* shape = generator->GetNode()->GetComponent<CollisionShape>())
            genBox = shape->GetWorldBoundingBox();
        if (!genBox.Defined())
        {
            const Vector3 genPos = generator->GetNode()->GetWorldPosition();
            const Vector3 half(2.75f, 2.75f, 2.75f);
            genBox = BoundingBox(genPos - half, genPos + half);
        }

        const Vector3 pad(0.2f, 0.2f, 0.2f);
        const BoundingBox expandedGenBox(genBox.min_ - pad, genBox.max_ + pad);
        const BoundingBox& testBox = (expandedGenBox.IsInside(from) == OUTSIDE) ? expandedGenBox : genBox;
        if (testBox.IsInside(from) == OUTSIDE)
        {
            const float hitDist = Ray(from, dir).HitDistance(testBox);
            if (hitDist < distance - 0.2f)
            {
                if (outBlockedByGen)
                    *outBlockedByGen = true;
                return false;
            }
        }
    }

    return true;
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

    // Collect alive outer Transmission Stations so the bot defends and repairs the full triangle.
    ea::vector<Structure*> aliveTxStations;
    {
        ea::vector<Node*> structNodes;
        scene_->GetChildrenWithComponent(structNodes, Structure::GetTypeStatic(), true);
        for (Node* sNode : structNodes)
        {
            auto* st = sNode ? sNode->GetComponent<Structure>() : nullptr;
            if (st && st->GetRole() == StructureRole::TransmissionStation
                && st->GetHealth() && st->GetHealth()->IsAlive())
            {
                aliveTxStations.push_back(st);
            }
        }
    }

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
            const bool targetInRespawnRoom = Abs(tgtRel.x_) < 9.5f && tgtRel.z_ < -17.5f && tgtRel.z_ > -34.0f;
            if (targetInRespawnRoom)
                return baseCenter_ + Vector3(0.0f, 0.0f, -20.0f);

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
            && (Abs(tgtRel.x_) > 99.0f || Abs(tgtRel.z_) > 89.0f))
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

        // Outside Courtyard -> enter via nearest open gate corridor (never through solid South wall).
        if ((Abs(rel.x_) > 101.0f || Abs(rel.z_) > 91.0f)
            && Abs(tgtRel.x_) < 98.0f && Abs(tgtRel.z_) < 88.0f)
        {
            if (Abs(rel.x_) < 8.0f && rel.z_ > 0.0f)
                return baseCenter_ + Vector3(0.0f, 0.0f, 84.0f);
            if (Abs(rel.z_) < 8.0f)
                return baseCenter_ + Vector3(rel.x_ >= 0.0f ? 88.0f : -88.0f, 0.0f, 0.0f);

            const Vector3 gates[3] = {
                baseCenter_ + Vector3(0.0f, 0.0f, 102.0f),
                baseCenter_ + Vector3(106.0f, 0.0f, 0.0f),
                baseCenter_ + Vector3(-106.0f, 0.0f, 0.0f),
            };
            Vector3 best = gates[0];
            float bestD = (pos - gates[0]).LengthSquared();
            for (int i = 1; i < 3; ++i)
            {
                const float d = (pos - gates[i]).LengthSquared();
                if (d < bestD)
                {
                    bestD = d;
                    best = gates[i];
                }
            }
            return best;
        }

        // Outside Generator Hall -> enter via nearest open hall doorway (North/East/West).
        if ((Abs(rel.x_) > 22.5f || Abs(rel.z_) > 18.5f)
            && Abs(tgtRel.x_) < 21.5f && Abs(tgtRel.z_) < 17.5f)
        {
            const bool inDoorCorridor = (Abs(rel.x_) < 5.5f && rel.z_ > 0.0f) || (Abs(rel.z_) < 5.5f);
            if (inDoorCorridor)
                return target;

            const Vector3 doors[3] = {
                baseCenter_ + Vector3(0.0f, 0.0f, 24.0f),
                baseCenter_ + Vector3(28.0f, 0.0f, 0.0f),
                baseCenter_ + Vector3(-28.0f, 0.0f, 0.0f),
            };
            Vector3 best = doors[0];
            float bestD = (pos - doors[0]).LengthSquared();
            for (int i = 1; i < 3; ++i)
            {
                const float d = (pos - doors[i]).LengthSquared();
                if (d < bestD)
                {
                    bestD = d;
                    best = doors[i];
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
        const float stopDist = (target - rawTarget).LengthSquared() > 1.0f ? 2.5f : desiredStopDist;
        Vector3 to = target - pos;
        to.y_ = 0.0f;
        const float dist = to.Length();
        if (dist <= stopDist)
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

    // Collect alive enemy nodes once so repair-run self-defense and target selection share the scan.
    ea::vector<Node*> enemyNodes;
    scene_->GetChildrenWithComponent(enemyNodes, Enemy::GetTypeStatic(), true);

    // 1. Trigger RepairPack when generator (< 0.90) or an alive Transmission Station (< 0.50) is hurt
    //    and pack is ready (fight nearby threats while moving back to repair).
    if (repair_ && repair_->IsReady())
    {
        Structure* repairTarget = nullptr;
        if (generator_ && generator_->GetFraction() < 0.90f)
        {
            repairTarget = generator_;
        }
        else
        {
            float lowestFrac = 0.50f;
            for (Structure* tx : aliveTxStations)
            {
                const float frac = tx->GetFraction();
                if (frac < lowestFrac)
                {
                    lowestFrac = frac;
                    repairTarget = tx;
                }
            }
        }

        if (repairTarget && repairTarget->GetNode())
        {
            const Vector3 repairPos = repairTarget->GetNode()->GetWorldPosition();
            const float distToRepair = (repairPos - pos).Length();
            if (distToRepair <= RepairPack::Radius * 0.85f)
            {
                state.repair_ = true;
            }
            else
            {
                moveToward(repairPos, RepairPack::Radius * 0.65f);
                Node* closeThreat = nullptr;
                Vector3 closeAim;
                float closeDist = 45.0f;
                for (Node* eNode : enemyNodes)
                {
                    auto* enemy = eNode ? eNode->GetComponent<Enemy>() : nullptr;
                    if (!enemy || !enemy->IsAlive())
                        continue;
                    const float d = (eNode->GetWorldPosition() - pos).Length();
                    if (d >= closeDist)
                        continue;
                    const Vector3 eAim = eNode->GetWorldPosition()
                        + Vector3(0.0f, enemy->GetHeight() * 0.55f, 0.0f);
                    if (HasLineOfSight(physics, generator_, eye, eAim))
                    {
                        closeDist = d;
                        closeThreat = eNode;
                        closeAim = eAim;
                    }
                }
                if (closeThreat)
                {
                    const float err = aimAt(closeAim);
                    if (err < 8.0f)
                        state.fire_ = true;
                }
                else
                {
                    aimAt(repairTarget->GetAimPosition());
                }
                return state;
            }
        }
    }

    // 2. Resupply at the loadout station if low on health (with no pending heal) or out of ammo.
    const Weapon* w0 = holder_ ? holder_->GetWeapon(0) : nullptr;
    const Weapon* w1 = holder_ ? holder_->GetWeapon(1) : nullptr;
    const bool allDry = (!w0 || w0->IsEmpty()) && (!w1 || w1->IsEmpty());
    const bool needsHeal = health_ && health_->GetFraction() < 0.58f
        && (health_->GetCurrent() + health_->GetHealingPool()) < health_->GetMax() * 0.80f;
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
            if (bestDist <= 2.5f && useCooldown_ <= 0.0f)
            {
                state.use_ = true;
                useCooldown_ = 0.45f;
            }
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

    // 4. Find the most dangerous alive enemy (closest to Generator or alive Transmission Stations).
    Node* targetNode = nullptr;
    float bestScore = M_LARGE_VALUE;
    float nearestEnemyToBase = M_LARGE_VALUE;
    for (Node* eNode : enemyNodes)
    {
        auto* enemy = eNode ? eNode->GetComponent<Enemy>() : nullptr;
        if (!enemy || !enemy->IsAlive())
            continue;
        float toBaseObj = (eNode->GetWorldPosition() - guardPoint).Length();
        for (Structure* tx : aliveTxStations)
        {
            const float txBias = (tx->GetFraction() < 0.45f) ? 15.0f : 80.0f;
            toBaseObj = Min(toBaseObj,
                (eNode->GetWorldPosition() - tx->GetNode()->GetWorldPosition()).Length() + txBias);
        }
        const float toMe = (eNode->GetWorldPosition() - pos).Length();
        nearestEnemyToBase = Min(nearestEnemyToBase, toBaseObj);
        // Prioritize wave attackers / threats near Home Base assets rather than distant Outpost garrisons.
        if (toBaseObj > 420.0f && toMe > 180.0f)
            continue;
        const float score = toBaseObj * 0.7f + toMe * 0.3f;
        if (score < bestScore)
        {
            bestScore = score;
            targetNode = eNode;
        }
    }

    // 4b. When no enemy is close to the base and we have Credits, auto-bank carried Credits
    //     and build/upgrade an AutoTurret socket.
    if (progression_ && (!targetNode || nearestEnemyToBase > 40.0f))
    {
        if (progression_->GetCarriedCredits() >= 150
            && (Abs(pos.x_ - baseCenter_.x_) > 85.0f || Abs(pos.z_ - baseCenter_.z_) > 75.0f))
        {
            moveToward(baseCenter_, 10.0f);
            aimAt(baseCenter_ + Vector3(0.0f, 3.0f, 0.0f));
            return state;
        }

        ea::vector<Node*> socketNodes;
        scene_->GetChildrenWithComponent(socketNodes, AutoTurret::GetTypeStatic(), true);
        AutoTurret* bestSocket = nullptr;
        float bestSocketScore = M_LARGE_VALUE;
        float bestSocketDist = M_LARGE_VALUE;
        for (Node* sNode : socketNodes)
        {
            auto* turret = sNode ? sNode->GetComponent<AutoTurret>() : nullptr;
            if (!turret || turret->GetFaction() != TurretFaction::Friendly)
                continue;
            const bool canBuild = !turret->IsBuilt()
                && progression_->IsUnlocked(Progression::BlueprintForTurret(progression_->GetSelectedTurret()))
                && progression_->CanAfford(Progression::GetTurretBuildCost(progression_->GetSelectedTurret()));
            const bool canUpgrade = turret->IsBuilt() && turret->GetTier() < 3
                && progression_->CanAfford(Progression::GetTurretUpgradeCost(turret->GetTier()));
            if (!canBuild && !canUpgrade)
                continue;

            const Vector3 sPos = sNode->GetWorldPosition();
            const float d = (sPos - pos).Length();
            const bool isForward = (sPos.z_ >= baseCenter_.z_ - 10.0f)
                && !turret->GetSocketName().starts_with("SocketCore");

            float score = d;
            if (!turret->IsBuilt())
            {
                // Unbuilt forward perimeter sockets first (North/West/East), rear sockets much later.
                score += isForward ? -(sPos.z_ - baseCenter_.z_) * 0.5f : 2000.0f;
            }
            else
            {
                // Upgrade forward perimeter turrets before rear sockets; prefer lower tiers first.
                score += (isForward ? 1000.0f : 3000.0f) + static_cast<float>(turret->GetTier()) * 200.0f;
            }

            if (score < bestSocketScore)
            {
                bestSocketScore = score;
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

    const bool needsWaveResupply = ((!targetNode || nearestEnemyToBase > 160.0f)
            && ((w0 && w0->GetMaxAmmo() > 0 && w0->GetAmmo() * 2 < w0->GetMaxAmmo())
                || (w1 && w1->GetMaxAmmo() > 0 && w1->GetAmmo() * 2 < w1->GetMaxAmmo())))
        || (w0 && w0->IsEmpty() && (!targetNode || nearestEnemyToBase > 25.0f));
    if (needsWaveResupply)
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
            if (bestDist <= 2.5f && useCooldown_ <= 0.0f)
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

    auto* targetEnemy = targetNode->GetComponent<Enemy>();
    const float aimHeight = targetEnemy ? targetEnemy->GetHeight() * 0.55f : 1.0f;
    const Vector3 targetAim = targetNode->GetWorldPosition() + Vector3(0.0f, aimHeight, 0.0f);
    const float aimErr = aimAt(targetAim);
    const float dist = (targetNode->GetWorldPosition() - pos).Length();

    // Avoid Spinfusor self-splash deaths vs point-blank Swarmers: switch to Chaingun (slot 1) inside 7.5 m,
    // and switch right back to Spinfusor (slot 0) once >= 10 m away to clear clustered squads.
    const bool closeSwarmer = targetEnemy && targetEnemy->GetKind() == EnemyKind::Swarmer && dist < 7.5f;
    if (holder_ && swapCooldown_ <= 0.0f)
    {
        if (closeSwarmer && holder_->GetActiveSlot() == 0 && w1 && !w1->IsEmpty())
        {
            state.weaponSwitch_ = true;
            swapCooldown_ = 0.5f;
        }
        else if (dist >= 10.0f && holder_->GetActiveSlot() == 1 && w0 && !w0->IsEmpty())
        {
            state.weaponSwitch_ = true;
            swapCooldown_ = 0.5f;
        }
    }

    bool blockedByGen = false;
    const bool hasLos = HasLineOfSight(physics, generator_, eye, targetAim, &blockedByGen);
    const Vector3 targetPos = targetNode->GetWorldPosition();
    const bool insideRespawnRoom = pos.z_ < baseCenter_.z_ - 17.0f;
    if (insideRespawnRoom && targetPos.z_ > baseCenter_.z_ - 17.0f)
    {
        moveToward(targetPos, 2.0f);
    }
    else if (dist > 55.0f || !hasLos)
    {
        moveToward(targetPos, hasLos ? 35.0f : 2.0f);
        if (!hasLos)
        {
            const float distToGenFlat = Vector2(pos.x_ - guardPoint.x_, pos.z_ - guardPoint.z_).Length();
            if (!insideRespawnRoom
                && (blockedByGen || (generator_ && dist < 35.0f && distToGenFlat < 14.0f)))
            {
                Vector3 toTargetFlat(targetPos.x_ - pos.x_, 0.0f, targetPos.z_ - pos.z_);
                if (toTargetFlat.LengthSquared() > 1e-4f)
                {
                    toTargetFlat.Normalize();
                    const Vector3 perp(-toTargetFlat.z_, 0.0f, toTargetFlat.x_);
                    const Vector3 toGenFlat(guardPoint.x_ - pos.x_, 0.0f, guardPoint.z_ - pos.z_);
                    const float side = (toGenFlat.DotProduct(perp) > 0.0f) ? -1.0f : 1.0f;

                    Vector3 flankDir = perp * side + toTargetFlat * 0.35f;
                    if (distToGenFlat < 7.0f && toGenFlat.LengthSquared() > 1e-4f)
                        flankDir -= toGenFlat.Normalized() * 0.5f;
                    if (flankDir.LengthSquared() > 1e-4f)
                    {
                        flankDir.Normalize();
                        const Vector3 fwd = Quaternion(player_->GetYaw(), Vector3::UP) * Vector3::FORWARD;
                        const Vector3 right = Quaternion(player_->GetYaw(), Vector3::UP) * Vector3::RIGHT;
                        state.moveForward_ = Clamp(flankDir.DotProduct(fwd), -1.0f, 1.0f);
                        state.moveRight_ = Clamp(flankDir.DotProduct(right), -1.0f, 1.0f);
                    }
                }
            }
            else
            {
                state.moveRight_ = Clamp(state.moveRight_ + strafeSign_ * 0.55f, -1.0f, 1.0f);
            }
        }
    }
    else
    {
        // Strafe while keeping a safe distance from Spinfusor self-splash.
        state.moveRight_ = strafeSign_;
        if (dist < 9.0f && (!holder_ || holder_->GetActiveSlot() == 0))
            state.moveForward_ = -0.9f;
        else if (dist > 35.0f)
            state.moveForward_ = 0.7f;
    }

    if (closeSwarmer && holder_ && holder_->GetActiveSlot() == 0 && !insideRespawnRoom)
        state.moveForward_ = -0.9f;

    if (aimErr < 8.0f && dist < 190.0f && hasLos)
        state.fire_ = true;

    return state;
}

}
