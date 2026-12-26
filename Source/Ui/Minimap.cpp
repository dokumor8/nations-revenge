#include "Ui/Minimap.h"

#include <Urho3D/Graphics/Camera.h>
#include <Urho3D/Graphics/Material.h>
#include <Urho3D/Graphics/Model.h>
#include <Urho3D/Graphics/RenderSurface.h>
#include <Urho3D/Graphics/StaticModel.h>
#include <Urho3D/Graphics/Technique.h>
#include <Urho3D/Graphics/Texture2D.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Resource/Image.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>
#include <Urho3D/UI/BorderImage.h>
#include <Urho3D/UI/Font.h>
#include <Urho3D/UI/Text.h>
#include <Urho3D/UI/UI.h>

#include "Core/MaterialLibrary.h"

namespace Nr
{

namespace
{

/// The render target and the on-screen frame. Small on purpose: it is a map, not a window.
constexpr int MapWidth = 360;
constexpr int MapHeight = 260;
/// How high the minimap camera sits. Inside the level's light zone: above it there is no ambient and
/// the map comes out black.
constexpr float CameraHeight = 460.0f;
/// How high the player's arrow floats. Above the terrain and the roofs, and with an orthographic
/// camera straight down the height costs no accuracy: x and z land where they should.
constexpr float MarkerHeight = 300.0f;
/// How wide the arrow is drawn on the ground, in metres. A 760 m map is 260 px tall, so this is a
/// little over twenty pixels.
constexpr float MarkerSize = 62.0f;
/// Turns the arrow texture onto the map's compass. The texture's apex sits at v = 0, and Plane.mdl
/// puts v = 0 at its own +z (checked against the model's vertices: v0 is at (+0.5, 0, +0.5) with
/// uv (1, 0) and v1 at (-0.5, 0, -0.5) with uv (0, 1)). Yaw 0 is also +z, so no correction is
/// needed and the two agree by construction rather than by luck.
constexpr float ArrowYawOffset = 0.0f;

/// A triangle pointing up the image, on transparency. Generated rather than authored: it is a debug
/// compass, and a 64x64 arrow does not need a file.
SharedPtr<Image> BuildArrowImage(Context* context)
{
    constexpr int size = 64;
    const float apexX = size * 0.5f;
    const float apexY = 4.0f;
    const float leftX = 10.0f;
    const float rightX = size - 10.0f;
    const float baseY = size - 6.0f;

    const auto edge = [](float px, float py, float x0, float y0, float x1, float y1)
    {
        return (px - x0) * (y1 - y0) - (py - y0) * (x1 - x0);
    };

    SharedPtr<Image> image = MakeShared<Image>(context);
    image->SetSize(size, size, 4);
    unsigned char* pixels = image->GetData();

    for (int y = 0; y < size; ++y)
    {
        for (int x = 0; x < size; ++x)
        {
            const float px = (float)x + 0.5f;
            const float py = (float)y + 0.5f;
            const float e0 = edge(px, py, apexX, apexY, leftX, baseY);
            const float e1 = edge(px, py, leftX, baseY, rightX, baseY);
            const float e2 = edge(px, py, rightX, baseY, apexX, apexY);
            const bool inside = (e0 >= 0.0f && e1 >= 0.0f && e2 >= 0.0f)
                || (e0 <= 0.0f && e1 <= 0.0f && e2 <= 0.0f);

            unsigned char* pixel = pixels + (y * size + x) * 4;
            if (inside)
            {
                pixel[0] = 255;
                pixel[1] = 235;
                pixel[2] = 60;
                pixel[3] = 255;
            }
            else
            {
                pixel[0] = pixel[1] = pixel[2] = pixel[3] = 0;
            }
        }
    }
    return image;
}

}

Minimap::Minimap(Context* context)
    : Object(context)
{
}

Minimap::~Minimap()
{
    if (texture_)
    {
        if (auto* surface = texture_->GetRenderSurface())
            surface->SetViewport(0, nullptr);
    }
    if (frame_)
        frame_->Remove();
}

void Minimap::Start(Scene* scene, const Vector3& centre)
{
    auto* ui = GetSubsystem<UI>();
    auto* cache = GetSubsystem<ResourceCache>();
    if (!scene || !ui || !cache)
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
        // The map starts hidden: stay in manual mode until SetVisible(true) turns live updates on,
        // so we do not re-render the whole scene into the minimap texture while TAB is not held.
        surface->SetUpdateMode(SURFACE_MANUALUPDATE);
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

    // The player's arrow. Drawn into the scene so it can point anywhere, on a view bit the player's
    // own camera does not have.
    SharedPtr<Image> arrow = BuildArrowImage(context_);
    SharedPtr<Texture2D> arrowTexture = MakeShared<Texture2D>(context_);
    if (arrow && arrowTexture->SetData(arrow))
    {
        SharedPtr<Material> material = MaterialLibrary::CreateSolid(context_, Color::WHITE, 1.0f);
        if (material)
        {
            // The library's materials are PBR; the define has to go or it overrides the unlit
            // technique and the arrow samples the missing-albedo checker instead.
            material->SetVertexShaderDefines("");
            material->SetPixelShaderDefines("");
            material->SetTechnique(0, cache->GetResource<Technique>("Techniques/DiffUnlitAlpha.xml"));
            material->SetTexture("Albedo", arrowTexture);
            material->SetShaderParameter("MatDiffColor", Color(1.0f, 0.92f, 0.24f, 0.95f));

            markerNode_ = scene->CreateChild("MinimapMarker");
            markerNode_->SetPosition(Vector3(centre.x_, MarkerHeight, centre.z_));
            markerNode_->SetScale(Vector3(MarkerSize, 1.0f, MarkerSize));

            auto* model = markerNode_->CreateComponent<StaticModel>();
            model->SetModel(cache->GetResource<Model>("Models/Plane.mdl"));
            model->SetMaterial(material);
            model->SetViewMask(MarkerViewBit);
            model->SetCastShadows(false);
            markerNode_->SetEnabled(visible_);
        }
    }

    // The compass. Without it "a wave from the east" is a direction the player has to work out from
    // the terrain, which is exactly the complaint this answers.
    auto* font = cache->GetResource<Font>("Fonts/Anonymous Pro.ttf");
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

    URHO3D_LOGINFO("Minimap ready at ({:.0f},{:.0f}) over {:.0f} m", centre.x_, centre.z_, ViewSize);
}

void Minimap::UpdateMarker(const Vector3& worldPosition, float yaw)
{
    if (!markerNode_)
        return;

    // An orthographic camera straight down puts x and z exactly where they are, so the arrow only has
    // to be taken there and turned. The height is out of everyone's way.
    markerNode_->SetPosition(Vector3(worldPosition.x_, MarkerHeight, worldPosition.z_));
    // The texture points up the image; the offset turns that into the map's north.
    markerNode_->SetRotation(Quaternion(yaw + ArrowYawOffset, Vector3::UP));
}

void Minimap::SetVisible(bool visible)
{
    if (visible_ == visible)
        return;

    visible_ = visible;
    if (frame_)
        frame_->SetVisible(visible);
    if (markerNode_)
        markerNode_->SetEnabled(visible);
    if (texture_)
    {
        if (auto* surface = texture_->GetRenderSurface())
            surface->SetUpdateMode(visible ? SURFACE_UPDATEALWAYS : SURFACE_MANUALUPDATE);
    }
}

}

