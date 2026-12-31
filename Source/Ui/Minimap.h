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
class Text;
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

struct EnemyMinimapDot
{
    Vector3 pos_;
    bool isSwarmer_{false};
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

    /// Update live enemy dots rendered over the minimap frame (unrotated, pooled up to MaxEnemyDots).
    void UpdateEnemies(const ea::vector<EnemyMinimapDot>& enemies);

    /// Limit enemy radar dots to `radius` metres around `baseOrigin` or player (0/2 TX stations alive).
    void SetRadarLimited(bool limited, const Vector3& baseOrigin = Vector3::ZERO, float radius = 250.0f);
    bool IsRadarLimited() const { return radarLimited_; }

    /// Read-only access to pooled enemy dot widgets (for diagnostics/tests).
    const ea::vector<SharedPtr<BorderImage>>& GetEnemyDotWidgets() const { return enemyDotWidgets_; }

    /// Maximum pooled enemy dots on the minimap.
    static constexpr unsigned MaxEnemyDots = 512;

    /// Default North-South orthographic span in metres.
    static constexpr float ViewSize = 760.0f;

    /// The arrow is drawn into the scene on this view bit so only the minimap camera sees it.
    static constexpr unsigned MarkerViewBit = 1u << 7;

private:
    void RebuildMarkerWidgets();

    SharedPtr<Texture2D> texture_;
    SharedPtr<Texture2D> enemyDotTexture_;
    SharedPtr<Node> cameraNode_;
    SharedPtr<BorderImage> frame_;
    SharedPtr<Node> markerNode_;
    ea::vector<MinimapMarker> markers_;
    ea::vector<SharedPtr<UIElement>> markerWidgets_;
    ea::vector<SharedPtr<BorderImage>> enemyDotWidgets_;
    SharedPtr<Text> radarLimitLabel_;
    Vector3 centre_;
    Vector3 radarBaseOrigin_;
    Vector3 lastPlayerPos_;
    float viewSize_{ViewSize};
    float radarRadius_{250.0f};
    bool hasPlayerPos_{false};
    bool radarLimited_{false};
    bool visible_{};
};

}
