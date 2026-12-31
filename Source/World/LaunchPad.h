//
// Tribes-style upgradeable launcher pad.
//
// Stepping or skiing onto a LaunchPad adds a configured directional velocity impulse onto the
// player's current momentum (via KnockbackReceiver::AddImpulse, which PlayerController consumes
// additively for both horizontal and vertical velocity). Pads can be upgraded T1 -> T2 -> T3 with
// [E] + Banked Credits to scale launch speed.
//
#pragma once

#include <EASTL/string.h>

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Math/Color.h>
#include <Urho3D/Math/Vector3.h>
#include <Urho3D/Scene/LogicComponent.h>

#include "World/LevelDesc.h"
#include "World/Progression.h"

namespace Urho3D
{
class Material;
class Node;
class Scene;
class StaticModel;
}

namespace Nr
{

using namespace Urho3D;

class MaterialLibrary;

class LaunchPad : public LogicComponent
{
    URHO3D_OBJECT(LaunchPad, LogicComponent);

public:
    static constexpr float TriggerCooldownSeconds = 0.50f;
    static constexpr float InteractReachHorizontal = 5.2f;
    static constexpr float InteractReachVertical = 3.8f;
    static constexpr float LookRadius = 2.0f;
    static constexpr float LookMarginDegrees = 10.0f;
    static constexpr int MaxTier = 3;

    explicit LaunchPad(Context* context);
    static void RegisterObject(Context* context);

    void Setup(const LaunchPadDesc& desc, MaterialLibrary* materials);

    void FixedUpdate(float timeStep) override;
    void Update(float timeStep) override;

    bool InReach(const Vector3& eyePosition) const;
    bool IsLookedAt(const Vector3& eyePosition, const Vector3& eyeDirection) const;
    ea::string GetPromptText(const Progression& prog) const;
    bool TryInteract(Progression& prog, ea::string& outMsg);

    int GetTier() const { return tier_; }
    float GetBaseSpeed() const { return baseSpeed_; }
    float GetEffectiveSpeed() const { return baseSpeed_ * SpeedMultiplierForTier(tier_); }
    const Vector3& GetLaunchDirection() const { return direction_; }
    Vector3 GetLaunchVelocity() const { return direction_ * GetEffectiveSpeed(); }
    float GetRadius() const { return radius_; }
    const ea::string& GetPadName() const { return padName_; }

    static float SpeedMultiplierForTier(int tier);

protected:
    void OnSceneSet(Scene* previousScene, Scene* scene) override;

private:
    void BuildVisuals();
    void UpdateTierVisuals();

    ea::string padName_{"LaunchPad"};
    Vector3 direction_{0.0f, 0.45f, 0.89f};
    float baseSpeed_{34.0f};
    int tier_{1};
    float radius_{2.6f};
    float cooldown_{0.0f};
    float pulsePhase_{0.0f};

    WeakPtr<MaterialLibrary> materials_;
    WeakPtr<Node> player_;
    SharedPtr<Material> coreMaterial_;
    SharedPtr<Material> chevronMaterial_;
    Color baseCoreEmissive_{Color::BLACK};
    Color baseChevronEmissive_{Color::BLACK};
    ea::vector<WeakPtr<StaticModel>> coreModels_;
    ea::vector<WeakPtr<StaticModel>> chevronModels_;
    ea::vector<WeakPtr<Node>> tierPips_;
};

/// Create a LaunchPad node in the scene from a LaunchPadDesc.
Node* CreateLaunchPad(Scene* scene, const LaunchPadDesc& desc, MaterialLibrary* materials);

}
