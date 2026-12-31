//
// Enemy spatial navigation: ground snapping, generator bounds & standoff separation, doorway LOS
// steering, waypoint walking, tactical repositioning, and firing strafe.
//
#include "World/Enemy.h"
#include "World/EnemyInternal.h"

#include <Urho3D/Math/BoundingBox.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Math/Ray.h>
#include <Urho3D/Physics/CollisionShape.h>
#include <Urho3D/Physics/PhysicsWorld.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

#include "Combat/Health.h"
#include "Core/CollisionLayers.h"
#include "World/WorldQueries.h"

namespace Nr
{

using namespace EnemyDetail;

bool Enemy::GetGeneratorBounds(Vector3& outMin, Vector3& outMax) const
{
    if (!generator_)
        return false;

    if (genBoundsValid_ && genBoundsTarget_ == generator_)
    {
        outMin = genBoundsMin_;
        outMax = genBoundsMax_;
        return true;
    }

    if (auto* shape = generator_->GetComponent<CollisionShape>())
    {
        const BoundingBox box = shape->GetWorldBoundingBox();
        if (box.Defined())
        {
            genBoundsTarget_ = generator_;
            genBoundsMin_ = box.min_;
            genBoundsMax_ = box.max_;
            genBoundsValid_ = true;
            outMin = genBoundsMin_;
            outMax = genBoundsMax_;
            return true;
        }
    }

    const Vector3 pos = generator_->GetWorldPosition();
    const Vector3 half(2.75f, 2.75f, 2.75f);
    genBoundsTarget_ = generator_;
    genBoundsMin_ = pos - half;
    genBoundsMax_ = pos + half;
    genBoundsValid_ = true;
    outMin = genBoundsMin_;
    outMax = genBoundsMax_;
    return true;
}

bool Enemy::IntersectsGeneratorPadded(const Vector3& from, const Vector3& to, float pad) const
{
    if (!node_ || !generator_)
        return false;

    const Vector3 genPos = generator_->GetWorldPosition();
    if (Abs(from.x_ - genPos.x_) > 18.0f && Abs(to.x_ - genPos.x_) > 18.0f)
        return false;
    if (Abs(from.z_ - genPos.z_) > 18.0f && Abs(to.z_ - genPos.z_) > 18.0f)
        return false;

    Vector3 genMin, genMax;
    if (!GetGeneratorBounds(genMin, genMax))
        return false;

    const float myMinY = Min(from.y_, to.y_);
    const float myMaxY = Max(from.y_, to.y_) + GetHeight();
    if (myMaxY < genMin.y_ - 0.5f || myMinY > genMax.y_ + 0.5f)
        return false;

    const BoundingBox flatGen(
        Vector3(genMin.x_ - pad, -1.0f, genMin.z_ - pad),
        Vector3(genMax.x_ + pad, 1.0f, genMax.z_ + pad));
    const Vector3 fromFlat(from.x_, 0.0f, from.z_);
    const Vector3 toFlat(to.x_, 0.0f, to.z_);
    if (flatGen.IsInside(fromFlat) != OUTSIDE || flatGen.IsInside(toFlat) != OUTSIDE)
        return true;

    const Vector3 delta = toFlat - fromFlat;
    const float dist = delta.Length();
    if (dist < 1e-4f)
        return false;

    return Ray(fromFlat, delta / dist).HitDistance(flatGen) <= dist;
}

void Enemy::EnforceGeneratorSeparation()
{
    if (!node_ || !generator_ || !IsAlive())
        return;

    const Vector3 curPos = node_->GetWorldPosition();
    const Vector3 genPos = generator_->GetWorldPosition();
    if (Abs(curPos.x_ - genPos.x_) > 16.0f || Abs(curPos.z_ - genPos.z_) > 16.0f)
        return;

    Vector3 genMin, genMax;
    if (!GetGeneratorBounds(genMin, genMax))
        return;

    Vector3 pos = curPos;
    if (pos.y_ + GetHeight() < genMin.y_ - 0.5f || pos.y_ > genMax.y_ + 0.5f)
        return;

    const float pad = GetBodyRadius() + 0.45f;
    const float minX = genMin.x_ - pad;
    const float maxX = genMax.x_ + pad;
    const float minZ = genMin.z_ - pad;
    const float maxZ = genMax.z_ + pad;

    if (pos.x_ <= minX || pos.x_ >= maxX || pos.z_ <= minZ || pos.z_ >= maxZ)
        return;

    const float dLeft = pos.x_ - minX;
    const float dRight = maxX - pos.x_;
    const float dBack = pos.z_ - minZ;
    const float dFront = maxZ - pos.z_;

    float minPen = dLeft;
    int edge = 0;
    if (dRight < minPen) { minPen = dRight; edge = 1; }
    if (dBack < minPen) { minPen = dBack; edge = 2; }
    if (dFront < minPen) { edge = 3; }

    if (edge == 0) pos.x_ = minX;
    else if (edge == 1) pos.x_ = maxX;
    else if (edge == 2) pos.z_ = minZ;
    else pos.z_ = maxZ;

    node_->SetWorldPosition(OnGround(pos) + Vector3(0.0f, currentHopOffset_, 0.0f));
}

Vector3 Enemy::OnGround(const Vector3& position) const
{
    const Vector3 probePos(position.x_, position.y_ - currentHopOffset_, position.z_);
    return SnapToGround(node_ ? node_->GetScene() : nullptr, probePos, GroundProbeUp,
        GroundProbeDown, true);
}

bool Enemy::HasClearWorldLOSFrom(const Vector3& basePos, const Vector3& target, float targetMargin) const
{
    const Vector3 eye = basePos + Vector3(0.0f, EyeHeight(), 0.0f);
    return HasWorldLineOfSight(node_ ? node_->GetScene() : nullptr, eye, target, targetMargin);
}

bool Enemy::HasClearWorldLOS(const Vector3& target, float targetMargin) const
{
    return node_ ? HasClearWorldLOSFrom(node_->GetWorldPosition(), target, targetMargin) : false;
}

bool Enemy::HasObjectiveClearWorldLOS()
{
    if (!node_ || !generator_)
        return false;

    const Vector3 pos = node_->GetWorldPosition();
    if (objectiveLosValid_ && objectiveLosTarget_ == generator_)
    {
        // Layer::World is static. Refresh at ~3.3 Hz when stationary, and cap moving refreshes at ~5.5 Hz.
        const float movedSq = (pos - objectiveLosPos_).LengthSquared();
        const float elapsed = 0.30f - objectiveLosTimer_;
        if (objectiveLosTimer_ > 0.0f && (elapsed < 0.18f || movedSq <= 1.0f))
            return objectiveLosClear_;
    }

    objectiveLosClear_ = HasClearWorldLOS(ObjectiveAimPoint(generator_), ObjectiveLosMargin);
    objectiveLosTarget_ = generator_;
    objectiveLosPos_ = pos;
    objectiveLosTimer_ = 0.30f;
    objectiveLosValid_ = true;
    return objectiveLosClear_;
}

Vector3 Enemy::SteerTowardObjective(const Vector3& pos, const Vector3& toGen, float horizDist,
    float step, bool wideAngles)
{
    if (horizDist <= 1e-4f)
        return Vector3::ZERO;

    const Vector3 baseDir = toGen / horizDist;
    if (steerProbeTimer_ <= 0.0f)
    {
        const float probeDist = Max(step + 0.5f, desc_.speed_ * 0.15f + 0.45f);
        const float angles5[5] = { 0.0f, 45.0f, -45.0f, 80.0f, -80.0f };
        const float angles3[3] = { 0.0f, 45.0f, -45.0f };
        const float* angles = wideAngles ? angles5 : angles3;
        const int count = wideAngles ? 5 : 3;

        Vector3 chosen = Vector3::ZERO;
        for (int i = 0; i < count; ++i)
        {
            const float angle = angles[i];
            const Vector3 cand = angle == 0.0f ? baseDir : (Quaternion(angle, Vector3::UP) * baseDir);
            if (IsMoveClear(cand, probeDist))
            {
                chosen = cand;
                break;
            }
        }

        steerDir_ = chosen;
        steerProbeTimer_ = (chosen.LengthSquared() > 1e-4f) ? 0.18f : 0.40f;
    }

    if (steerDir_.LengthSquared() <= 1e-4f)
        return Vector3::ZERO;

    const Vector3 nextPos = pos + steerDir_ * step;
    if (IntersectsGeneratorPadded(pos, nextPos, GetBodyRadius() + 0.55f))
    {
        steerDir_ = Vector3::ZERO;
        steerProbeTimer_ = 0.0f;
        return Vector3::ZERO;
    }
    if (!desc_.guardOnly_ && generator_)
    {
        Health* objHealth = generator_->GetComponent<Health>();
        if (!objHealth || objHealth->IsAlive())
        {
            const Vector3 genPos = generator_->GetWorldPosition();
            const float curDist = HorizontalDistance(pos, genPos);
            const float nextDist = HorizontalDistance(nextPos, genPos);
            const float minAllowed = Min(curDist, MinGeneratorStandoff(desc_.kind_));
            if (nextDist < minAllowed - 1e-3f)
            {
                steerDir_ = Vector3::ZERO;
                steerProbeTimer_ = 0.0f;
                return Vector3::ZERO;
            }
        }
    }

    return steerDir_;
}

void Enemy::Walk(float timeStep)
{
    if (!node_)
        return;

    const Vector3 position = node_->GetWorldPosition();

    if (!desc_.guardOnly_ && generator_)
    {
        Health* objHealth = generator_->GetComponent<Health>();
        if (!objHealth || objHealth->IsAlive())
        {
            const float maxStandoff = MaxGeneratorStandoff(desc_.kind_);
            const Vector3 genPos = generator_->GetWorldPosition();
            Vector3 toGen = genPos - position;
            toGen.y_ = 0.0f;
            const float genDist = toGen.Length();
            if (genDist <= maxStandoff && HasObjectiveClearWorldLOS())
            {
                inside_ = true;
                if (genDist > 1e-4f)
                {
                    const Vector3 dir = toGen / genDist;
                    node_->SetRotation(Quaternion(atan2f(dir.x_, dir.z_) / M_DEGTORAD, Vector3::UP));
                }
                EnforceGeneratorSeparation();
                return;
            }
        }
    }

    if (waypoint_ >= route_.size())
    {
        if (desc_.guardOnly_)
        {
            if (!route_.empty())
            {
                Vector3 toPost = route_.back() - position;
                toPost.y_ = 0.0f;
                const float dist = toPost.Length();
                if (dist > desc_.waypointRadius_ * 2.0f)
                {
                    const Vector3 direction = toPost / dist;
                    const Vector3 nextPos = position + direction * (desc_.speed_ * timeStep);
                    Vector3 groundedPos = nextPos;
                    if (groundSnapTimer_ <= 0.0f || currentHopOffset_ > 0.0f)
                    {
                        groundedPos = OnGround(nextPos);
                        groundSnapTimer_ = 0.15f;
                    }
                    node_->SetWorldPosition(groundedPos + Vector3(0.0f, currentHopOffset_, 0.0f));
                    SetYawIfChanged(node_, direction);
                    EnforceGeneratorSeparation();
                }
            }
        }
        else if (generator_)
        {
            Health* objHealth = generator_->GetComponent<Health>();
            if (objHealth && !objHealth->IsAlive())
            {
                inside_ = true;
                EnforceGeneratorSeparation();
                return;
            }

            inside_ = false;
            const Vector3 genPos = generator_->GetWorldPosition();
            Vector3 toGen = genPos - position;
            toGen.y_ = 0.0f;
            const float dist = toGen.Length();
            if (dist > 1e-4f)
            {
                const float step = desc_.speed_ * timeStep;
                const Vector3 moveDir = SteerTowardObjective(position, toGen, dist, step, true);
                if (moveDir.LengthSquared() > 1e-4f)
                {
                    const Vector3 nextPos = position + moveDir * step;
                    Vector3 groundedPos = nextPos;
                    if (groundSnapTimer_ <= 0.0f || currentHopOffset_ > 0.0f)
                    {
                        groundedPos = OnGround(nextPos);
                        groundSnapTimer_ = 0.15f;
                    }
                    node_->SetWorldPosition(groundedPos + Vector3(0.0f, currentHopOffset_, 0.0f));
                    SetYawIfChanged(node_, moveDir);
                    EnforceGeneratorSeparation();

                    const Vector3 movedPos = node_->GetWorldPosition();
                    const float newDist = HorizontalDistance(movedPos, genPos);
                    if (newDist <= MaxGeneratorStandoff(desc_.kind_) && HasObjectiveClearWorldLOS())
                    {
                        inside_ = true;
                        Vector3 faceGen = genPos - movedPos;
                        faceGen.y_ = 0.0f;
                        if (faceGen.LengthSquared() > 1e-4f)
                        {
                            faceGen.Normalize();
                            node_->SetRotation(Quaternion(atan2f(faceGen.x_, faceGen.z_) / M_DEGTORAD, Vector3::UP));
                        }
                    }
                }
            }
        }
        else
        {
            inside_ = true;
            EnforceGeneratorSeparation();
        }
        return;
    }

    Vector3 toTarget = route_[waypoint_] - position;
    toTarget.y_ = 0.0f;
    const float distance = toTarget.Length();

    if (distance <= desc_.waypointRadius_)
    {
        ++waypoint_;
        steerDir_ = Vector3::ZERO;
        steerProbeTimer_ = 0.0f;
        if (waypoint_ >= route_.size() && !desc_.guardOnly_)
        {
            if (!generator_)
            {
                inside_ = true;
            }
            else
            {
                Health* objHealth = generator_->GetComponent<Health>();
                const float dist = HorizontalDistance(position, generator_->GetWorldPosition());
                if ((objHealth && !objHealth->IsAlive())
                    || (dist <= MaxGeneratorStandoff(desc_.kind_) && HasObjectiveClearWorldLOS()))
                    inside_ = true;
            }
        }
        return;
    }

    const Vector3 direction = toTarget / distance;
    const Vector3 nextPos = position + direction * (desc_.speed_ * timeStep);

    Vector3 groundedPos = nextPos;
    if (groundSnapTimer_ <= 0.0f || currentHopOffset_ > 0.0f)
    {
        groundedPos = OnGround(nextPos);
        groundSnapTimer_ = 0.15f;
    }
    node_->SetWorldPosition(groundedPos + Vector3(0.0f, currentHopOffset_, 0.0f));
    SetYawIfChanged(node_, direction);
    EnforceGeneratorSeparation();

    if (!desc_.guardOnly_ && generator_)
    {
        Health* objHealth = generator_->GetComponent<Health>();
        if (!objHealth || objHealth->IsAlive())
        {
            const Vector3 movedPos = node_->GetWorldPosition();
            const Vector3 genPos = generator_->GetWorldPosition();
            const float newDist = HorizontalDistance(movedPos, genPos);
            if (newDist <= MaxGeneratorStandoff(desc_.kind_) && HasObjectiveClearWorldLOS())
            {
                inside_ = true;
                Vector3 faceGen = genPos - movedPos;
                faceGen.y_ = 0.0f;
                if (faceGen.LengthSquared() > 1e-4f)
                {
                    faceGen.Normalize();
                    node_->SetRotation(Quaternion(atan2f(faceGen.x_, faceGen.z_) / M_DEGTORAD, Vector3::UP));
                }
            }
        }
    }
}

bool Enemy::IsMoveClear(const Vector3& dir, float dist) const
{
    if (!node_ || dist <= 0.0f)
        return false;

    const Vector3 pos = node_->GetWorldPosition();
    const Vector3 nextPos = pos + dir * dist;
    if (IntersectsGeneratorPadded(pos, nextPos, GetBodyRadius() + 0.55f))
        return false;

    if (!desc_.guardOnly_ && generator_)
    {
        Health* objHealth = generator_->GetComponent<Health>();
        if (!objHealth || objHealth->IsAlive())
        {
            const Vector3 genPos = generator_->GetWorldPosition();
            const float curDist = HorizontalDistance(pos, genPos);
            const float nextDist = HorizontalDistance(nextPos, genPos);
            const float minAllowed = Min(curDist, MinGeneratorStandoff(desc_.kind_));
            if (nextDist < minAllowed - 1e-3f)
                return false;
        }
    }

    Scene* scene = node_->GetScene();
    auto* physics = scene ? scene->GetComponent<PhysicsWorld>() : nullptr;
    if (!physics)
        return true;

    const float eyeH = EyeHeight();
    PhysicsRaycastResult wallHit;
    physics->RaycastSingle(wallHit, Ray(pos + Vector3(0.0f, eyeH, 0.0f), dir), dist, Layer::World);
    if (wallHit.body_)
        return false;

    const Vector3 probe = pos + dir * Min(dist, 2.0f);
    PhysicsRaycastResult groundHit;
    physics->RaycastSingle(groundHit, Ray(probe + Vector3(0.0f, GroundProbeUp, 0.0f), Vector3::DOWN),
        GroundProbeUp + 6.0f + currentHopOffset_, Layer::World);
    if (!groundHit.body_ || Abs(groundHit.position_.y_ - (pos.y_ - currentHopOffset_)) > 2.5f)
        return false;

    return true;
}

void Enemy::ChooseRepositionDirection(const Vector3& targetPos)
{
    if (!node_)
        return;

    const Vector3 pos = node_->GetWorldPosition();
    Vector3 toTarget = targetPos - pos;
    toTarget.y_ = 0.0f;
    if (toTarget.LengthSquared() < 1e-4f)
        toTarget = node_->GetWorldRotation() * Vector3::FORWARD;
    else
        toTarget.Normalize();

    const Vector3 lateral = Vector3(-toTarget.z_, 0.0f, toTarget.x_).Normalized() * strafeSign_;
    const Vector3 candidates[6] = {
        lateral,
        -lateral,
        (lateral + toTarget).Normalized(),
        (-lateral + toTarget).Normalized(),
        (lateral - toTarget).Normalized(),
        (-lateral - toTarget).Normalized(),
    };

    for (const Vector3& cand : candidates)
    {
        if (IsMoveClear(cand, 3.5f))
        {
            repositionDir_ = cand;
            strafeSign_ = -strafeSign_;
            return;
        }
    }

    for (const Vector3& cand : candidates)
    {
        if (IsMoveClear(cand, 1.8f))
        {
            repositionDir_ = cand;
            strafeSign_ = -strafeSign_;
            return;
        }
    }

    repositionDir_ = lateral;
    strafeSign_ = -strafeSign_;
}

void Enemy::Strafe(float timeStep)
{
    if (!node_ || desc_.strafeSpeed_ <= 0.0f)
        return;

    const float prevSign = strafeSign_;
    strafeOffset_ += strafeSign_ * desc_.strafeSpeed_ * timeStep;
    if (Abs(strafeOffset_) >= desc_.strafeRange_)
        strafeSign_ = -strafeSign_;

    // Sideways relative to where the enemy faces (ShootAt turns it to the player every step).
    const Vector3 forward = node_->GetWorldRotation() * Vector3::FORWARD;
    const Vector3 side = forward.CrossProduct(Vector3::UP).Normalized() * strafeSign_;
    const float checkDist = desc_.strafeSpeed_ * 0.6f + 0.6f;
    const Vector3 pos = node_->GetWorldPosition();

    if (IntersectsGeneratorPadded(pos, pos + side * checkDist, GetBodyRadius() + 0.55f))
    {
        strafeSign_ = -strafeSign_;
        strafeCheckTimer_ = 0.0f;
        return;
    }

    if (!desc_.guardOnly_ && generator_)
    {
        Health* objHealth = generator_->GetComponent<Health>();
        if (!objHealth || objHealth->IsAlive())
        {
            const Vector3 genPos = generator_->GetWorldPosition();
            const float curDist = HorizontalDistance(pos, genPos);
            const float nextDist = HorizontalDistance(pos + side * checkDist, genPos);
            const float minAllowed = Min(curDist, MinGeneratorStandoff(desc_.kind_));
            if (nextDist < minAllowed - 1e-3f)
            {
                strafeSign_ = -strafeSign_;
                strafeCheckTimer_ = 0.0f;
                return;
            }
        }
    }

    // A wall right beside the firing spot flips the shuffle instead of being walked through.
    if (strafeCheckTimer_ <= 0.0f || strafeSign_ != prevSign)
    {
        strafeCheckTimer_ = 0.10f;
        strafeBlockedCached_ = false;
        Scene* scene = node_->GetScene();
        auto* physics = scene ? scene->GetComponent<PhysicsWorld>() : nullptr;
        if (physics)
        {
            PhysicsRaycastResult result;
            const Vector3 chest = pos + Vector3(0.0f, EyeHeight(), 0.0f);
            physics->RaycastSingle(result, Ray(chest, side), checkDist, Layer::World);
            if (result.body_)
                strafeBlockedCached_ = true;
        }
    }
    if (strafeBlockedCached_)
    {
        strafeSign_ = -strafeSign_;
        strafeCheckTimer_ = 0.0f;
        return;
    }

    const Vector3 nextPos = pos + side * (desc_.strafeSpeed_ * timeStep);
    Vector3 groundedPos = nextPos;
    if (groundSnapTimer_ <= 0.0f || currentHopOffset_ > 0.0f)
    {
        groundedPos = OnGround(nextPos);
        groundSnapTimer_ = 0.15f;
    }
    node_->SetWorldPosition(groundedPos + Vector3(0.0f, currentHopOffset_, 0.0f));
    EnforceGeneratorSeparation();
}

}
