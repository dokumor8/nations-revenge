#include "Ui/Minimap.h"

#include <Urho3D/Graphics/Camera.h>
#include <Urho3D/Graphics/RenderSurface.h>
#include <Urho3D/Graphics/Texture2D.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>
#include <Urho3D/UI/BorderImage.h>
#include <Urho3D/UI/Font.h>
#include <Urho3D/UI/Text.h>
#include <Urho3D/UI/UI.h>

namespace Nr
{

namespace
{

/// The render target and the on-screen frame. Small on purpose: it is a map, not a window.
constexpr int MapWidth = 360;
constexpr int MapHeight = 260;
/// How high the camera sits. Inside the level's light zone: above it there is no ambient and the map
/// comes out black.
constexpr float CameraHeight = 460.0f;

/// The compass point a yaw is closest to, given yaw 0 faces +z and +z is north. The map is drawn
/// north-up, so "N" means up on the map, which is the whole point of printing it.
const char* CompassPoint(float yaw)
{
    static const char* points[] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
    int index = (int)roundf(yaw / 45.0f) % 8;
    if (index < 0)
        index += 8;
    return points[index];
}

}

Minimap::Minimap(Context* context)
    : Object(context)
{
}

void Minimap::Start(Scene* scene, const Vector3& centre)
{
    auto* ui = GetSubsystem<UI>();
    if (!scene || !ui)
        return;

    texture_ = MakeShared<Texture2D>(context_);
    texture_->SetSize(MapWidth, MapHeight, TextureFormat::TEX_FORMAT_RGBA8_UNORM,
        TextureFlag::BindRenderTarget, 1);
    texture_->SetFilterMode(FILTER_BILINEAR);

    // Straight down, north up. The tiny offset keeps the look direction off the up axis, which is
    // the degenerate case for a look-at.
    cameraNode_ = scene->CreateChild("MinimapCamera");
    cameraNode_->SetPosition(centre + Vector3(0.0f, CameraHeight, 0.01f));
    cameraNode_->LookAt(centre, Vector3::FORWARD);

    auto* camera = cameraNode_->CreateComponent<Camera>();
    camera->SetOrthographic(true);
    camera->SetOrthoSize(ViewSize);
    camera->SetNearClip(1.0f);
    camera->SetFarClip(4000.0f);

    // The scene is rendered again into the texture. The engine only updates a render-surface viewport
    // while the texture is visible, so a hidden map costs nothing.
    auto* surface = texture_->GetRenderSurface();
    SharedPtr<Viewport> viewport = MakeShared<Viewport>(context_, scene, camera);
    if (surface)
    {
        surface->SetViewport(0, viewport);
        // Always, not "when visible": the map is a UI texture, and the UI pass does not mark render
        // surfaces visible the way a material on a model does. Left on the default the map is simply
        // never rendered and the frame comes out empty.
        surface->SetUpdateMode(SURFACE_UPDATEALWAYS);
    }

    frame_ = ui->GetRoot()->CreateChild<BorderImage>();
    frame_->SetTexture(texture_);
    frame_->SetSize(MapWidth, MapHeight);
    frame_->SetAlignment(HA_RIGHT, VA_TOP);
    frame_->SetPosition(-16, 16);
    // Untinted: the map is the scene, and tinting it would be a lie about what is out there.
    frame_->SetColor(Color::WHITE);
    frame_->SetVisible(false);

    centre_ = centre;

    // The compass. Without it "a wave from the east" is a direction the player has to work out from
    // the terrain, which is exactly the complaint this answers.
    auto* font = GetSubsystem<ResourceCache>()
        ? GetSubsystem<ResourceCache>()->GetResource<Font>("Fonts/Anonymous Pro.ttf")
        : nullptr;
    const auto addLabel = [this, font](const ea::string& text, float x, float y, const Color& color)
    {
        auto* label = frame_->CreateChild<Text>();
        label->SetFont(font, 14);
        label->SetText(text);
        label->SetColor(color);
        label->SetPosition(x, y);
        label->SetTextEffect(TE_SHADOW);
        label->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.9f));
    };
    const Color edge(1.0f, 1.0f, 1.0f, 0.75f);
    addLabel("N", MapWidth * 0.5f - 5.0f, 2.0f, edge);
    addLabel("S", MapWidth * 0.5f - 5.0f, MapHeight - 18.0f, edge);
    addLabel("E", MapWidth - 18.0f, MapHeight * 0.5f - 8.0f, edge);
    addLabel("W", 6.0f, MapHeight * 0.5f - 8.0f, edge);

    // The player's own marker: a compass letter, bright enough to find at a glance.
    marker_ = frame_->CreateChild<Text>();
    marker_->SetFont(font, 16);
    marker_->SetText("N");
    marker_->SetColor(Color(1.0f, 0.92f, 0.25f));
    marker_->SetTextEffect(TE_SHADOW);
    marker_->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.95f));

    URHO3D_LOGINFO("Minimap ready at ({:.0f},{:.0f}) over {:.0f} m", centre.x_, centre.z_, ViewSize);
}

void Minimap::UpdateMarker(const Vector3& worldPosition, float yaw)
{
    if (!marker_)
        return;

    // The camera looks straight down with world +x to the right and world +z up the screen, so the
    // map is a plain linear projection of x and z.
    const float halfHeight = ViewSize * 0.5f;
    const float halfWidth = halfHeight * ((float)MapWidth / (float)MapHeight);

    const float u = (worldPosition.x_ - centre_.x_) / (2.0f * halfWidth) + 0.5f;
    const float v = 0.5f - (worldPosition.z_ - centre_.z_) / (2.0f * halfHeight);

    // Clamped to the frame: a player outside the window should still see the edge their marker is
    // hanging off, rather than lose it entirely.
    const float x = Clamp(u, 0.02f, 0.98f);
    const float y = Clamp(v, 0.02f, 0.98f);

    marker_->SetPosition(x * MapWidth - 8.0f, y * MapHeight - 10.0f);
    marker_->SetText(CompassPoint(yaw));
}

void Minimap::SetVisible(bool visible)
{
    if (visible_ == visible)
        return;

    visible_ = visible;
    if (frame_)
        frame_->SetVisible(visible);
}

}

