//
// The minimap: an orthographic look straight down at the base, on hold-TAB.
//
// It is the same scene rendered again from above into a texture, not a drawing. That means it shows
// exactly what is there — enemies walking the valleys, the compound, the player — without a second
// description of the level to keep in sync. The cost is one small render target, and only while it
// is on screen.
//
#pragma once

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Core/Object.h>
#include <Urho3D/Math/Vector3.h>

namespace Urho3D
{
class BorderImage;
class Node;
class Scene;
class Texture2D;
}

namespace Nr
{

using namespace Urho3D;

class Minimap : public Object
{
    URHO3D_OBJECT(Minimap, Object);

public:
    explicit Minimap(Context* context);
    ~Minimap() override;

    /// Build the camera, the render target, the frame and the player's arrow. Not called headless.
    void Start(Scene* scene, const Vector3& centre);
    void SetVisible(bool visible);
    bool IsVisible() const { return visible_; }

    /// Place the player's arrow and turn it to face the way the player is looking.
    void UpdateMarker(const Vector3& worldPosition, float yaw);

    /// Metres across the short axis of the map. Big enough to see a wave leave its spawn.
    static constexpr float ViewSize = 760.0f;

    /// The arrow is drawn into the scene, because rbfx's UI has no rotation and a compass that can
    /// only point eight ways is not a compass. It carries this view bit alone, so the player's camera
    /// never draws it and the minimap's always does.
    static constexpr unsigned MarkerViewBit = 1u << 7;

private:
    SharedPtr<Texture2D> texture_;
    SharedPtr<Node> cameraNode_;
    SharedPtr<BorderImage> frame_;
    SharedPtr<Node> markerNode_;
    Vector3 centre_;
    bool visible_{};
};

}

