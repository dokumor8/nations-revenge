#include "Combat/Knockback.h"

#include <EASTL/vector.h>

#include <Urho3D/Core/Context.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

namespace Nr
{

KnockbackReceiver::KnockbackReceiver(Context* context)
    : LogicComponent(context)
{
    // A queued impulse needs no per-frame work of its own: the unit's movement code drains it.
    SetUpdateEventMask(USE_NO_EVENT);
}

void KnockbackReceiver::RegisterObject(Context* context)
{
    context->AddFactoryReflection<KnockbackReceiver>("Component/Nr/KnockbackReceiver");
}

Vector3 KnockbackReceiver::ConsumeImpulse()
{
    const Vector3 impulse = pendingImpulse_;
    pendingImpulse_ = Vector3::ZERO;
    return impulse;
}

void ApplyExplosionKnockback(Scene* scene, const Vector3& centre, float radius, float strength)
{
    if (!scene || radius <= 0.0f || strength <= 0.0f)
        return;

    // Walked rather than queried through the physics world, because the units that need this most
    // are kinematic character controllers and have no rigid body to be found by one. A scan over
    // one scene's nodes is nothing next to a physics step, and the player list is empty until an
    // enemy uses the same component.
    ea::vector<Node*> nodes;
    scene->GetChildrenWithComponent(nodes, KnockbackReceiver::GetTypeStatic(), true);

    for (Node* node : nodes)
    {
        if (!node || !node->IsEnabled())
            continue;

        auto* receiver = node->GetComponent<KnockbackReceiver>();
        if (!receiver || receiver->GetSusceptibility() <= 0.0f)
            continue;

        const Vector3 target = node->GetWorldPosition() + receiver->GetCentreOffset();

        // Distance to the unit's surface rather than to its centre. A blast on the ground under a
        // standing character is then at distance zero, which is what makes shooting at your own feet
        // a full-strength launch instead of a glancing one.
        const float distance = Max(0.0f, (target - centre).Length() - receiver->GetBodyRadius());
        const float falloff = Clamp(1.0f - distance / radius, 0.0f, 1.0f);
        if (falloff <= 0.0f)
            continue;

        // A blast exactly at the centre has no direction of its own; lift, which is both the
        // sensible reading and the one that cannot divide by zero.
        Vector3 offset = target - centre;
        if (offset.LengthSquared() < 1e-6f)
            offset = Vector3::UP;

        receiver->AddImpulse(offset.Normalized() * (strength * falloff * receiver->GetSusceptibility()));
    }
}

}

