//
// First-person weapon silhouette, recoil kick, and muzzle flash attached to the player's Camera node.
//
#pragma once

#include <EASTL/string.h>

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Math/Color.h>
#include <Urho3D/Math/Vector3.h>
#include <Urho3D/Scene/LogicComponent.h>

namespace Urho3D
{
class Material;
class Node;
class StaticModel;
}

namespace Nr
{

using namespace Urho3D;

/// Multi-part first-person weapon viewmodel attached as a LogicComponent on the player Camera node.
/// Listens for E_WEAPON_FIRED strictly filtered to `P_NODE == playerNode_` to drive recoil kick
/// and a brief emissive muzzle flash.
class WeaponViewModel : public LogicComponent
{
    URHO3D_OBJECT(WeaponViewModel, LogicComponent);

public:
    explicit WeaponViewModel(Context* context);
    ~WeaponViewModel() override;

    static void RegisterObject(Context* context);

    void Start() override;
    void Stop() override;
    void Update(float timeStep) override;

    /// Show or hide the weapon silhouette (hidden in third person, mounted turret, or when down).
    void SetVisible(bool visible);
    bool IsVisible() const { return visible_; }

    /// Adapt proportions, body tone, and emissive accent color for the active weapon name.
    void SetActiveWeapon(const ea::string& weaponName);
    const ea::string& GetActiveWeapon() const { return activeWeapon_; }

    /// Set the owning player node used to filter E_WEAPON_FIRED events (`P_NODE == playerNode_`).
    void SetPlayerNode(Node* playerNode);
    Node* GetPlayerNode() const { return playerNode_; }

    /// Rest local offset relative to the Camera node.
    static const Vector3 RestPosition;

private:
    struct WeaponStyle
    {
        Vector3 receiverScale_{0.078f, 0.084f, 0.28f};
        Vector3 barrelPos_{0.0f, 0.018f, 0.22f};
        float barrelDiameter_{0.052f};
        float barrelLength_{0.28f};
        Vector3 shroudPos_{0.0f, 0.024f, 0.14f};
        Vector3 shroudScale_{0.068f, 0.044f, 0.24f};
        float muzzleDiameter_{0.068f};
        float muzzleLength_{0.036f};
        float muzzleZ_{0.35f};
        Vector3 accentPos_{0.0f, 0.050f, 0.11f};
        Vector3 accentScale_{0.026f, 0.014f, 0.23f};
        Color bodyColor_{0.24f, 0.28f, 0.36f};
        Color barrelColor_{0.32f, 0.35f, 0.40f};
        Color accentColor_{0.20f, 0.72f, 1.00f};
        Color flashColor_{0.45f, 0.92f, 1.00f, 0.94f};
        float recoilKickZ_{0.065f};
        float recoilKickPitch_{4.5f};
        bool rotaryBarrel_{false};
    };

    void BuildHierarchy();
    void ApplyWeaponStyle();
    static WeaponStyle ResolveStyle(const ea::string& weaponName);

    void HandleWeaponFired(StringHash eventType, VariantMap& eventData);

    WeakPtr<Node> playerNode_;
    WeakPtr<Node> rootNode_;
    WeakPtr<Node> receiverNode_;
    WeakPtr<Node> barrelNode_;
    WeakPtr<Node> shroudNode_;
    WeakPtr<Node> muzzleRingNode_;
    WeakPtr<Node> gripNode_;
    WeakPtr<Node> accentNode_;
    WeakPtr<Node> flashNode_;

    SharedPtr<Material> bodyMaterial_;
    SharedPtr<Material> barrelMaterial_;
    SharedPtr<Material> accentMaterial_;
    SharedPtr<Material> flashMaterial_;

    ea::string activeWeapon_{"Spinfusor"};
    ea::string lastHolderWeapon_;
    WeaponStyle style_;

    bool visible_{true};
    bool built_{false};

    float recoilZ_{};
    float recoilPitch_{};
    float barrelRoll_{};
    float flashTimer_{};
    float bobPhase_{};
    Vector3 bobOffset_;
    float bobRoll_{};
};

}
