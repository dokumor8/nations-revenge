//
// Deployable ground Healing Beacon (unlocked from Support Outpost, deployed via [G]).
//
// Renders Models/healing_beacon.mdl + translucent 18 m emerald field ring, carries 350 HP,
// lasts 25 s, and pulses every 0.5 s to heal the player (AddHealing 25 hp/s), nearby friendly
// AutoTurrets (40 hp/s), and friendly Structure generators (50 hp/s). Max 2 active beacons.
//
#pragma once

#include <EASTL/string.h>

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Math/Vector3.h>
#include <Urho3D/Scene/LogicComponent.h>

namespace Urho3D
{
class Node;
class Scene;
}

namespace Nr
{

using namespace Urho3D;

class Health;
class Progression;

class HealingBeacon : public LogicComponent
{
    URHO3D_OBJECT(HealingBeacon, LogicComponent);

public:
    static constexpr int Cost = 120;
    static constexpr float CooldownSeconds = 20.0f;
    static constexpr float Radius = 18.0f;
    static constexpr float Duration = 25.0f;
    static constexpr float MaxHealth = 350.0f;
    static constexpr float PulseInterval = 0.5f;
    static constexpr int MaxActive = 2;

    explicit HealingBeacon(Context* context);
    static void RegisterObject(Context* context);

    static Node* Deploy(Scene* scene, const Vector3& pos, Progression& prog, ea::string& outMsg,
        float* cooldownTimer = nullptr);

    void Start() override;
    void Update(float timeStep) override;

    Health* GetHealth() const { return health_; }
    bool IsAlive() const;
    float GetAge() const { return age_; }
    float GetRemaining() const { return Max(0.0f, Duration - age_); }
    void ForceDespawn();

protected:
    void OnSceneSet(Scene* previousScene, Scene* scene) override;

private:
    void PulseHeal();
    void HandleEndFrame(StringHash eventType, VariantMap& eventData);

    WeakPtr<Health> health_;
    float age_{0.0f};
    float pulseTimer_{0.0f};
    bool done_{false};
};

}
