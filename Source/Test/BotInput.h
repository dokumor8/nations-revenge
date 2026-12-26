//
// Simple AI player input source for automated headless combat & balance runs (--bot).
//
// Deliberately simple: repairs a damaged generator, resupplies at the armoury when dry or hurt,
// otherwise engages the closest threat to the base with strafing, basic jetpack hops, and downhill
// skiing. Uses the exact same InputState pipeline as a human player.
//
#pragma once

#include <Urho3D/Container/Ptr.h>

#include "Input/InputSource.h"

namespace Urho3D
{
class Scene;
}

namespace Nr
{

class Health;
class PlayerController;
class Progression;
class RepairPack;
class Structure;
class WeaponHolder;

class BotInputSource : public InputSource
{
    URHO3D_OBJECT(BotInputSource, InputSource);

public:
    explicit BotInputSource(Context* context);

    void Bind(Scene* scene, PlayerController* player, WeaponHolder* holder, Health* health,
        RepairPack* repair, Structure* generator, const Vector3& baseCenter = Vector3::ZERO,
        Progression* progression = nullptr);
    void Reset() override;

protected:
    InputState SampleImpl(float timeStep) override;

private:
    WeakPtr<Scene> scene_;
    PlayerController* player_{};
    WeaponHolder* holder_{};
    Health* health_{};
    RepairPack* repair_{};
    Structure* generator_{};
    Progression* progression_{};
    Vector3 baseCenter_;

    float strafeTimer_{};
    float strafeSign_{1.0f};
    float jetCooldown_{};
    float jetBurst_{};
    float swapCooldown_{};
    float useCooldown_{};
    float stuckTimer_{};
};

}
