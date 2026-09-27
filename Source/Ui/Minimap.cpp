#include "Ui/Minimap.h"

#include <Urho3D/Graphics/Camera.h>
#include <Urho3D/Graphics/RenderSurface.h>
#include <Urho3D/Graphics/Texture2D.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>
#include <Urho3D/UI/BorderImage.h>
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

    URHO3D_LOGINFO("Minimap ready at ({:.0f},{:.0f}) over {:.0f} m", centre.x_, centre.z_, ViewSize);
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

