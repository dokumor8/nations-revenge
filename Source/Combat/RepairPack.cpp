#include "Combat/RepairPack.h"

#include <EASTL/vector.h>

#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

#include "Combat/Health.h"
#include "World/AutoTurret.h"
#include "World/HealingBeacon.h"
#include "World/Structure.h"
#include "World/WorldRegistry.h"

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
    auto* registry = WorldRegistry::Get(node_ ? node_->GetScene() : nullptr);
    if (!registry)
        return;

    const Vector3 origin = node_->GetWorldPosition();
    structuresInRange_ = 0;

    for (Structure* structure : registry->GetStructures())
    {
        Node* candidate = structure ? structure->GetNode() : nullptr;
        if (!candidate || !structure->IsFriendly())
            continue;
        if ((candidate->GetWorldPosition() - origin).Length() > Radius)
            continue;

        ++structuresInRange_;

        Health* health = structure->GetHealth();
        if (health && health->IsAlive())
        {
            // Full health across the full duration, scaled by armour repair perk (e.g. Engineer 1.5x).
            health->Heal(health->GetMax() * timeStep * repairMultiplier_ / Duration);
        }
    }

    for (AutoTurret* turret : registry->GetAutoTurrets())
    {
        Node* candidate = turret ? turret->GetNode() : nullptr;
        if (!candidate || turret->GetFaction() != TurretFaction::Friendly || !turret->IsBuilt())
            continue;
        if ((candidate->GetWorldPosition() - origin).Length() > Radius)
            continue;

        ++structuresInRange_;

        if (Health* health = turret->GetHealth())
        {
            if (health->IsAlive())
                health->Heal(health->GetMax() * timeStep * repairMultiplier_ / Duration);
        }
    }

    for (HealingBeacon* beacon : registry->GetHealingBeacons())
    {
        Node* candidate = beacon ? beacon->GetNode() : nullptr;
        if (!candidate || !beacon->IsAlive())
            continue;
        if ((candidate->GetWorldPosition() - origin).Length() > Radius)
            continue;

        ++structuresInRange_;

        if (Health* health = beacon->GetHealth())
        {
            if (health->IsAlive())
                health->Heal(health->GetMax() * timeStep * repairMultiplier_ / Duration);
        }
    }
}

}

