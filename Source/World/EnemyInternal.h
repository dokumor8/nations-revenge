//
// Internal constants and helpers shared across Enemy.cpp, EnemyNavigation.cpp, and EnemyVisuals.cpp.
// Not part of the public Enemy API.
//
#pragma once

#include <cmath>

#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Math/Quaternion.h>
#include <Urho3D/Math/Vector3.h>
#include <Urho3D/Physics/RigidBody.h>
#include <Urho3D/Scene/Node.h>

#include "Core/CollisionLayers.h"
#include "World/Enemy.h"
#include "World/Structure.h"

namespace Nr
{

namespace EnemyDetail
{

constexpr float DeathDuration = 0.6f;
constexpr float DamageFlashSeconds = 2.0f;
constexpr float EnemyEyeHeight = 1.5f;
constexpr float HeavyEyeHeight = 2.1f;
constexpr float BossEyeHeight = 3.4f;
constexpr float SwarmerEyeHeight = 1.05f;
constexpr float GroundProbeUp = 6.0f;
constexpr float GroundProbeDown = 400.0f;
constexpr float HeavyDiameter = 1.1f;
constexpr float HeavyHeight = 2.5f;
constexpr float BossDiameter = 2.2f;
constexpr float BossHeight = 4.5f;
constexpr float SwarmerDiameter = 0.35f;
constexpr float SwarmerHeight = 1.35f;
constexpr float SwarmerVisualScale = 0.72f;
constexpr float SwarmerRange = 16.0f;
constexpr float SwarmerStandoff = 2.5f;
constexpr float MinStandoff = 18.0f;
constexpr float MaxStandoff = 24.5f;
constexpr float SwarmerGenMinStandoff = 9.5f;
constexpr float SwarmerGenMaxStandoff = 13.0f;
constexpr float ObjectiveLosMargin = 3.0f;
constexpr float TargetScanInterval = 0.30f;
constexpr float BaseStructureQueryRadiusSq = 160.0f * 160.0f;
constexpr float RepositionHopHeight = 3.2f;
constexpr float RepositionUpCheckDist = 5.0f;
constexpr float HopDecayRate = 16.0f;

inline float MinGeneratorStandoff(EnemyKind kind)
{
    return kind == EnemyKind::Swarmer ? SwarmerGenMinStandoff : MinStandoff;
}

inline float MaxGeneratorStandoff(EnemyKind kind)
{
    return kind == EnemyKind::Swarmer ? SwarmerGenMaxStandoff : MaxStandoff;
}

inline void SetYawIfChanged(Node* node, const Vector3& dir)
{
    if (!node)
        return;
    const Quaternion targetRot(atan2f(dir.x_, dir.z_) / M_DEGTORAD, Vector3::UP);
    if (Abs(node->GetRotation().DotProduct(targetRot)) < 0.99998f)
        node->SetRotation(targetRot);
}

inline float HorizontalDistance(const Vector3& a, const Vector3& b)
{
    return Vector3(b.x_ - a.x_, 0.0f, b.z_ - a.z_).Length();
}

inline Vector3 ObjectiveAimPoint(Node* objective)
{
    if (!objective)
        return Vector3::ZERO;
    if (auto* structure = objective->GetComponent<Structure>())
        return structure->GetAimPosition();
    return objective->GetWorldPosition();
}

inline bool IsObjectivePlayerLayer(Node* objective)
{
    if (!objective)
        return false;
    if (auto* body = objective->GetComponent<RigidBody>())
        return (body->GetCollisionLayer() & Layer::Player) != 0;
    if (auto* structure = objective->GetComponent<Structure>())
        return structure->GetRole() == StructureRole::TransmissionStation;
    return false;
}

} // namespace EnemyDetail

}
