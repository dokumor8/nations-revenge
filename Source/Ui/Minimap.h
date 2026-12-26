//
// The minimap: an orthographic look straight down at the map, on hold-TAB.
//
// It renders the scene from above into a 1x2 portrait render target so the player sees terrain,
// structures, enemies, their own heading arrow, and outpost/stronghold waypoint markers.
//
#pragma once

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Core/Object.h>
#include <Urho3D/Math/Color.h>
#include <Urho3D/Math/Vector3.h>

namespace Urho3D
{
class BorderImage;
class Node;
class Scene;
class Texture2D;
class UIElement;
}

namespace Nr
{

using namespace Urho3D;

struct MinimapMarker
{
    Vector3 pos_;
    Color color_;
    ea::string label_;
    int tier_{1};
    bool cleared_{false};
};

class Minimap : public Object
{
    URHO3D_OBJECT(Minimap, Object);

public:
    explicit Minimap(Context* context);
    ~Minimap() override;

    /// Build the camera, the render target, the 1x2 portrait frame and the player's arrow.
    void Start(Scene* scene, const Vector3& centre);
    void Start(Scene* scene, const Vector3& centre, float viewSize);

    void SetVisible(bool visible);
    bool IsVisible() const { return visible_; }

    /// Place the player's arrow and turn it to face the way the player is looking.
    void UpdateMarker(const Vector3& worldPosition, float yaw);

    /// Update outpost / stronghold / base waypoint markers rendered over the minimap frame.
    void SetMarkers(const ea::vector<MinimapMarker>& markers);

    /// Default North-South orthographic span in metres.
    static constexpr float ViewSize = 760.0f;

    /// The arrow is drawn into the scene on this view bit so only the minimap camera sees it.
    static constexpr unsigned MarkerViewBit = 1u << 7;

private:
    void RebuildMarkerWidgets();

    SharedPtr<Texture2D> texture_;
    SharedPtr<Node> cameraNode_;
    SharedPtr<BorderImage> frame_;
    SharedPtr<Node> markerNode_;
    ea::vector<MinimapMarker> markers_;
    ea::vector<SharedPtr<UIElement>> markerWidgets_;
    Vector3 centre_;
    float viewSize_{ViewSize};
    bool visible_{};
};

}
