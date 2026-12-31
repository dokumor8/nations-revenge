#include "World/WorldQueries.h"

#include <cmath>

#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Math/Ray.h>
#include <Urho3D/Math/Vector2.h>
#include <Urho3D/Physics/PhysicsWorld.h>
#include <Urho3D/Scene/Scene.h>

#include "Core/CollisionLayers.h"

namespace Nr
{

Vector3 SnapToGround(Scene* scene, const Vector3& position, float probeUp, float probeDown,
    bool twoStage)
{
    auto* physics = scene ? scene->GetComponent<PhysicsWorld>() : nullptr;
    if (!physics)
        return position;

    const Vector3 origin(position.x_, position.y_ + probeUp, position.z_);
    PhysicsRaycastResult result;
    if (twoStage)
    {
        const float shortDist = Min(probeDown, probeUp + 18.0f);
        physics->RaycastSingle(result, Ray(origin, Vector3::DOWN), shortDist, Layer::World);
        if (!result.body_ && probeDown > shortDist)
            physics->RaycastSingle(result, Ray(origin, Vector3::DOWN), probeDown, Layer::World);
    }
    else
    {
        physics->RaycastSingle(result, Ray(origin, Vector3::DOWN), probeDown, Layer::World);
    }

    if (result.body_)
        return Vector3(position.x_, result.position_.y_, position.z_);
    return position;
}

Vector3 SnapToGroundFromY(Scene* scene, float x, float z, float startY, float maxDistance,
    float fallbackY)
{
    auto* physics = scene ? scene->GetComponent<PhysicsWorld>() : nullptr;
    if (!physics)
        return Vector3(x, fallbackY, z);

    PhysicsRaycastResult result;
    physics->RaycastSingle(result, Ray(Vector3(x, startY, z), Vector3::DOWN), maxDistance,
        Layer::World);
    if (result.body_)
        return Vector3(x, result.position_.y_, z);
    return Vector3(x, fallbackY, z);
}

bool HasWorldLineOfSight(Scene* scene, const Vector3& from, const Vector3& to, float targetMargin)
{
    const Vector3 delta = to - from;
    const float distance = delta.Length();
    if (distance < 0.05f)
        return true;

    auto* physics = scene ? scene->GetComponent<PhysicsWorld>() : nullptr;
    if (!physics)
        return true;

    const float rayDist = Max(distance - targetMargin, 0.0f);
    if (rayDist <= 1e-4f)
        return true;

    PhysicsRaycastResult result;
    physics->RaycastSingle(result, Ray(from, delta / distance), rayDist, Layer::World);
    return result.body_ == nullptr;
}

Vector3 SolveBallisticAim(const Vector3& origin, const Vector3& target, float speed, float gravity)
{
    const Vector3 delta = target - origin;
    if (delta.LengthSquared() < 1e-6f)
        return Vector3::FORWARD;

    const float horizontal = Vector2(delta.x_, delta.z_).Length();
    if (horizontal < 0.1f || speed <= 0.0f || gravity <= 0.0f)
        return delta.Normalized();

    const float v2 = speed * speed;
    const float root = v2 * v2 - gravity * (gravity * horizontal * horizontal + 2.0f * delta.y_ * v2);
    if (root < 0.0f)
        return delta.Normalized();

    const float angle = atanf((v2 - sqrtf(root)) / (gravity * horizontal));
    const Vector3 flat = Vector3(delta.x_, 0.0f, delta.z_) / horizontal;
    return (flat * cosf(angle) + Vector3::UP * sinf(angle)).Normalized();
}

bool IsInCylinderReach(const Vector3& eyePosition, const Vector3& anchor, float horizRadius,
    float vertHalfExtent)
{
    const Vector3 delta = eyePosition - anchor;
    const float horizontal = Vector2(delta.x_, delta.z_).Length();
    return horizontal <= horizRadius && Abs(delta.y_) <= vertHalfExtent;
}

bool IsInLookCone(const Vector3& eyePosition, const Vector3& eyeDirection,
    const Vector3& targetCenter, float targetRadius, float marginDegrees)
{
    const Vector3 toTarget = targetCenter - eyePosition;
    const float distance = toTarget.Length();
    if (distance < 0.05f)
        return true;
    if (eyeDirection.LengthSquared() < 1e-6f)
        return false;

    const float cone = atan2f(targetRadius, Max(distance, 0.5f)) + marginDegrees * M_DEGTORAD;
    return eyeDirection.Normalized().DotProduct(toTarget / distance) >= cosf(cone);
}

}
