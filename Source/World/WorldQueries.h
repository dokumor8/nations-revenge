//
// Shared world spatial queries: ground snapping, line-of-sight, ballistic arcs, and look-cone
// interaction checks. Keeps physics raycast and aiming math in one place instead of duplicating
// it across enemies, turrets, outposts, and pickups.
//
#pragma once

#include <Urho3D/Math/Vector3.h>

namespace Urho3D
{
class Scene;
}

namespace Nr
{

using namespace Urho3D;

/// Cast straight down against Layer::World starting `probeUp` metres above `position`.
/// Returns `position` with `y_` snapped to the hit surface, or `position` unchanged if no hit.
/// When `twoStage` is true, tries a short probe first (probeUp + 18 m) to reduce BVH traversal
/// on normal ground before falling back to `probeDown`.
Vector3 SnapToGround(Scene* scene, const Vector3& position, float probeUp = 6.0f,
    float probeDown = 400.0f, bool twoStage = false);

/// Cast straight down against Layer::World from `(x, startY, z)` for `maxDistance` metres.
/// Returns `(x, hitY, z)` on hit, or `(x, fallbackY, z)` if nothing is hit.
Vector3 SnapToGroundFromY(Scene* scene, float x, float z, float startY, float maxDistance,
    float fallbackY);

/// True when the segment from `from` to `to` (shortened by `targetMargin` at the destination)
/// does not intersect Layer::World. Returns true if no PhysicsWorld exists.
bool HasWorldLineOfSight(Scene* scene, const Vector3& from, const Vector3& to,
    float targetMargin = 0.0f);

/// Low-angle ballistic launch direction from `origin` to `target` for a projectile of `speed`
/// under downward `gravity`. Falls back to direct aim when out of range or gravity <= 0.
Vector3 SolveBallisticAim(const Vector3& origin, const Vector3& target, float speed, float gravity);

/// True when `eyePosition` is within a vertical cylinder of `horizRadius` and `+-vertHalfExtent`
/// around `anchor`.
bool IsInCylinderReach(const Vector3& eyePosition, const Vector3& anchor, float horizRadius,
    float vertHalfExtent);

/// True when `eyeDirection` points within the angular cone subtended by a sphere of `targetRadius`
/// at `targetCenter` plus `marginDegrees` of forgiveness.
bool IsInLookCone(const Vector3& eyePosition, const Vector3& eyeDirection,
    const Vector3& targetCenter, float targetRadius, float marginDegrees);

}
