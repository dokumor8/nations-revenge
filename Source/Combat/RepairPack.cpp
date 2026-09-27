#include "Combat/RepairPack.h"

#include <EASTL/vector.h>

#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

#include "Combat/Health.h"
#include "World/Structure.h"

namespace Nr
{

RepairPack::RepairPack(Context* context)
    : LogicComponent(context)
{
    SetUpdateEventMask(USE_UPDATE);
}

void RepairPack::RegisterObject(Context* context)
{
    context->AddFactoryReflection<RepairPack>("Component/Nr/RepairPack");
}

void RepairPack::Update(float timeStep)
{
    if (activeTimer_ > 0.0f)
    {
        activeTimer_ = Max(0.0f, activeTimer_ - timeStep);
        HealNearby(timeStep);
        if (activeTimer_ <= 0.0f)
            cooldownTimer_ = Cooldown;
    }
    else if (cooldownTimer_ > 0.0f)
    {
        cooldownTimer_ = Max(0.0f, cooldownTimer_ - timeStep);
    }

    // Starting is checked last, so a press on the frame the pack becomes ready still works, and a
    // press while it is running or down does nothing rather than queueing a second burn.
    if (requested_ && IsReady())
        activeTimer_ = Duration;
    requested_ = false;
}

void RepairPack::HealNearby(float timeStep)
{
    Scene* scene = node_ ? node_->GetScene() : nullptr;
    if (!scene)
        return;

    ea::vector<Node*> nodes;
    scene->GetChildrenWithComponent(nodes, Structure::GetTypeStatic(), true);

    const Vector3 origin = node_->GetWorldPosition();
    structuresInRange_ = 0;

    for (Node* candidate : nodes)
    {
        if (!candidate)
            continue;
        if ((candidate->GetWorldPosition() - origin).Length() > Radius)
            continue;

        ++structuresInRange_;

        auto* structure = candidate->GetComponent<Structure>();
        Health* health = structure ? structure->GetHealth() : nullptr;
        if (health && health->IsAlive())
        {
            // Full health across the full duration, so a pack started at any level ends at 100%.
            health->Heal(health->GetMax() * timeStep / Duration);
        }
    }
}

}

