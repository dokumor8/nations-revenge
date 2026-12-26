//
// Health bars floating above enemies, projected from their world positions onto the screen.
//
// The bar sits just above each enemy's head so the player can read the fight without looking away
// from it or at the debug overlay. Drawn with plain solid-colour UI elements: no textures, no fonts,
// just a dark track and a coloured fill. Pooled and reused every frame; capped so a horde cannot
// drown the overlay in UI nodes.
//
#pragma once

#include <EASTL/vector.h>

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Core/Object.h>
#include <Urho3D/Math/Vector3.h>

namespace Urho3D
{
class BorderImage;
class Camera;
class UIElement;
}

namespace Nr
{

using namespace Urho3D;

/// One bar to draw this frame: where its bottom-centre belongs in the world, and how full it is.
struct EnemyBarInput
{
    Urho3D::Vector3 anchor_;   // world point where the bar's bottom-centre should sit (just above the enemy's head)
    float fraction_{};         // remaining health, 0..1 (clamped here)
};

class EnemyHealthBars : public Object
{
    URHO3D_OBJECT(EnemyHealthBars, Object);

public:
    explicit EnemyHealthBars(Context* context);
    ~EnemyHealthBars() override;

    /// Create the overlay container under the UI root. A no-op without a UI subsystem (headless).
    void Start();
    void SetVisible(bool visible);
    bool IsVisible() const { return visible_; }

    /// Refresh the bars for this frame. Called every frame with the active camera; hides all bars
    /// when !visible_, !camera or empty.
    void Refresh(Camera* camera, const ea::vector<EnemyBarInput>& bars);

private:
    struct PooledBar
    {
        SharedPtr<BorderImage> track_;
        SharedPtr<BorderImage> fill_;
    };

    void EnsureBar(size_t index);

    SharedPtr<UIElement> overlay_;
    ea::vector<PooledBar> bars_;
    bool visible_{true};
};

}
