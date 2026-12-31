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

/// Portrait 1x2 render target and on-screen frame matching the 1x2 rectangular map.
constexpr int MapWidth = 220;
constexpr int MapHeight = 440;
/// How high the minimap camera sits.
constexpr float CameraHeight = 460.0f;
/// How high the player's arrow floats above terrain and structures.
constexpr float MarkerHeight = 300.0f;
constexpr float ArrowYawOffset = 0.0f;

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

SharedPtr<Image> BuildCircleDotImage(Context* context)
{
    constexpr int size = 16;
    const float center = size * 0.5f;
    const float outerRadius = size * 0.5f - 1.0f;
    const float innerRadius = outerRadius - 1.25f;

    SharedPtr<Image> image = MakeShared<Image>(context);
    image->SetSize(size, size, 4);
    unsigned char* pixels = image->GetData();

    for (int y = 0; y < size; ++y)
    {
        for (int x = 0; x < size; ++x)
        {
            const float dx = (static_cast<float>(x) + 0.5f) - center;
            const float dy = (static_cast<float>(y) + 0.5f) - center;
            const float dist = Sqrt(dx * dx + dy * dy);
            float alpha = 0.0f;
            if (dist <= innerRadius)
                alpha = 1.0f;
            else if (dist < outerRadius)
                alpha = 1.0f - (dist - innerRadius) / (outerRadius - innerRadius);

            unsigned char* pixel = pixels + (y * size + x) * 4;
            pixel[0] = 255;
            pixel[1] = 255;
            pixel[2] = 255;
            pixel[3] = static_cast<unsigned char>(Clamp(RoundToInt(alpha * 255.0f), 0, 255));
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
    markerWidgets_.clear();
    enemyDotWidgets_.clear();
    if (frame_)
        frame_->Remove();
}

void Minimap::Start(Scene* scene, const Vector3& centre)
{
    Start(scene, centre, ViewSize);
}

void Minimap::Start(Scene* scene, const Vector3& centre, float viewSize)
{
    if (frame_)
        return;

    auto* ui = GetSubsystem<UI>();
    auto* cache = GetSubsystem<ResourceCache>();
    if (!scene || !ui || !cache)
        return;

    viewSize_ = Max(viewSize, 10.0f);
    centre_ = centre;

    texture_ = MakeShared<Texture2D>(context_);
    texture_->SetSize(MapWidth, MapHeight, TextureFormat::TEX_FORMAT_RGBA8_UNORM,
        TextureFlag::BindRenderTarget, 1);
    texture_->SetFilterMode(FILTER_BILINEAR);

    // Straight down, north (+Z) up.
    cameraNode_ = scene->CreateChild("MinimapCamera");
    cameraNode_->SetPosition(centre + Vector3(0.0f, CameraHeight, 0.01f));
    cameraNode_->LookAt(centre, Vector3::FORWARD);

    auto* camera = cameraNode_->CreateComponent<Camera>();
    camera->SetOrthographic(true);
    camera->SetOrthoSize(viewSize_);
    camera->SetNearClip(1.0f);
    camera->SetFarClip(4000.0f);

    auto* surface = texture_->GetRenderSurface();
    SharedPtr<Viewport> viewport = MakeShared<Viewport>(context_, scene, camera);
    if (surface)
    {
        surface->SetViewport(0, viewport);
        surface->SetUpdateMode(SURFACE_MANUALUPDATE);
    }

    frame_ = ui->GetRoot()->CreateChild<BorderImage>();
    frame_->SetTexture(texture_);
    frame_->SetSize(MapWidth, MapHeight);
    frame_->SetAlignment(HA_RIGHT, VA_TOP);
    frame_->SetPosition(-16, 16);
    frame_->SetColor(Color::WHITE);
    frame_->SetVisible(false);

    enemyDotTexture_ = MakeShared<Texture2D>(context_);
    enemyDotTexture_->SetNumLevels(1);
    enemyDotTexture_->SetFilterMode(FILTER_BILINEAR);
    enemyDotTexture_->SetAddressMode(TextureCoordinate::U, ADDRESS_CLAMP);
    enemyDotTexture_->SetAddressMode(TextureCoordinate::V, ADDRESS_CLAMP);
    if (SharedPtr<Image> dotImage = BuildCircleDotImage(context_))
        enemyDotTexture_->SetData(dotImage);

    // Scale player arrow in world units so it reads ~18-22 px tall on the 440px minimap.
    const float markerSize = Clamp(viewSize_ * 0.045f, 36.0f, 130.0f);

    SharedPtr<Image> arrow = BuildArrowImage(context_);
    SharedPtr<Texture2D> arrowTexture = MakeShared<Texture2D>(context_);
    if (arrow && arrowTexture->SetData(arrow))
    {
        SharedPtr<Material> material = MaterialLibrary::CreateSolid(context_, Color::WHITE, 1.0f);
        if (material)
        {
            material->SetVertexShaderDefines("");
            material->SetPixelShaderDefines("");
            material->SetTechnique(0, cache->GetResource<Technique>("Techniques/DiffUnlitAlpha.xml"));
            material->SetTexture("Albedo", arrowTexture);
            material->SetShaderParameter("MatDiffColor", Color(1.0f, 0.92f, 0.24f, 0.95f));

            markerNode_ = scene->CreateChild("MinimapMarker");
            markerNode_->SetPosition(Vector3(centre.x_, MarkerHeight, centre.z_));
            markerNode_->SetScale(Vector3(markerSize, 1.0f, markerSize));

            auto* model = markerNode_->CreateComponent<StaticModel>();
            model->SetModel(cache->GetResource<Model>("Models/Plane.mdl"));
            model->SetMaterial(material);
            model->SetViewMask(MarkerViewBit);
            model->SetCastShadows(false);
            markerNode_->SetEnabled(visible_);
        }
    }

    // Compass labels along the 220x440 portrait edges.
    auto* font = cache->GetResource<Font>("Fonts/Anonymous Pro.ttf");
    const auto addLabel = [this, font](const ea::string& text, float x, float y, const Color& color)
    {
        if (!font)
            return;
        auto* label = frame_->CreateChild<Text>();
        label->SetFont(font, 14);
        label->SetText(text);
        label->SetColor(color);
        label->SetPosition(x, y);
        label->SetTextEffect(TE_SHADOW);
        label->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.9f));
    };
    const Color edge(1.0f, 1.0f, 1.0f, 0.78f);
    addLabel("N", MapWidth * 0.5f - 5.0f, 3.0f, edge);
    addLabel("S", MapWidth * 0.5f - 5.0f, MapHeight - 19.0f, edge);
    addLabel("E", MapWidth - 16.0f, MapHeight * 0.5f - 8.0f, edge);
    addLabel("W", 5.0f, MapHeight * 0.5f - 8.0f, edge);

    if (font)
    {
        radarLimitLabel_ = frame_->CreateChild<Text>();
        radarLimitLabel_->SetFont(font, 10);
        radarLimitLabel_->SetText("RADAR 250m");
        radarLimitLabel_->SetColor(Color(1.0f, 0.42f, 0.28f, 0.95f));
        radarLimitLabel_->SetPosition(6, 4);
        radarLimitLabel_->SetTextEffect(TE_SHADOW);
        radarLimitLabel_->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.9f));
        radarLimitLabel_->SetVisible(radarLimited_);
    }

    RebuildMarkerWidgets();

    URHO3D_LOGINFO("Minimap ready ({}x{}) at ({:.0f},{:.0f}) over {:.0f} m",
        MapWidth, MapHeight, centre.x_, centre.z_, viewSize_);
}

void Minimap::SetMarkers(const ea::vector<MinimapMarker>& markers)
{
    markers_ = markers;
    RebuildMarkerWidgets();
}

void Minimap::RebuildMarkerWidgets()
{
    for (UIElement* widget : markerWidgets_)
    {
        if (widget)
            widget->Remove();
    }
    markerWidgets_.clear();

    if (!frame_)
        return;

    auto* cache = GetSubsystem<ResourceCache>();
    Font* font = cache ? cache->GetResource<Font>("Fonts/Anonymous Pro.ttf") : nullptr;

    const float orthoHeight = viewSize_;
    const float orthoWidth = viewSize_ * (static_cast<float>(MapWidth) / static_cast<float>(MapHeight));

    for (const MinimapMarker& marker : markers_)
    {
        const float u = Clamp(0.5f + (marker.pos_.x_ - centre_.x_) / orthoWidth, 0.04f, 0.96f);
        const float v = Clamp(0.5f - (marker.pos_.z_ - centre_.z_) / orthoHeight, 0.04f, 0.96f);
        const int px = RoundToInt(u * static_cast<float>(MapWidth));
        const int py = RoundToInt(v * static_cast<float>(MapHeight));

        const int dotSize = marker.cleared_ ? 8 : (8 + Clamp(marker.tier_, 1, 3) * 2);
        const int borderSize = dotSize + 2;

        BorderImage* outer = frame_->CreateChild<BorderImage>();
        outer->SetSize(borderSize, borderSize);
        outer->SetPosition(px - borderSize / 2, py - borderSize / 2);
        outer->SetColor(Color(0.04f, 0.05f, 0.08f, marker.cleared_ ? 0.50f : 0.92f));
        markerWidgets_.push_back(SharedPtr<UIElement>(outer));

        BorderImage* inner = outer->CreateChild<BorderImage>();
        inner->SetSize(dotSize, dotSize);
        inner->SetPosition(1, 1);
        const Color fillColor = marker.cleared_
            ? Color(marker.color_.r_ * 0.45f, marker.color_.g_ * 0.45f, marker.color_.b_ * 0.45f, 0.45f)
            : Color(marker.color_.r_, marker.color_.g_, marker.color_.b_, 0.96f);
        inner->SetColor(fillColor);

        if (font && !marker.label_.empty())
        {
            Text* label = frame_->CreateChild<Text>();
            label->SetFont(font, 9);
            label->SetTextAlignment(HA_CENTER);
            label->SetText(marker.label_);
            label->SetColor(marker.cleared_
                ? Color(0.65f, 0.70f, 0.76f, 0.55f)
                : Color(0.95f, 0.97f, 1.0f, 0.92f));
            label->SetTextEffect(TE_SHADOW);
            label->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.9f));

            const int textW = label->GetWidth();
            const int textH = label->GetHeight();
            const int labelX = Clamp(px - textW / 2, 4, Max(4, MapWidth - textW - 4));
            const int belowY = py + borderSize / 2 + 2;
            const int aboveY = py - borderSize / 2 - 2 - textH;
            const int labelY = (belowY + textH <= MapHeight - 4) ? belowY : Max(4, aboveY);
            label->SetPosition(labelX, labelY);
            markerWidgets_.push_back(SharedPtr<UIElement>(label));
        }
    }
}

void Minimap::UpdateMarker(const Vector3& worldPosition, float yaw)
{
    lastPlayerPos_ = worldPosition;
    hasPlayerPos_ = true;

    if (!markerNode_)
        return;

    markerNode_->SetPosition(Vector3(worldPosition.x_, MarkerHeight, worldPosition.z_));
    markerNode_->SetRotation(Quaternion(yaw + ArrowYawOffset, Vector3::UP));
}

void Minimap::SetRadarLimited(bool limited, const Vector3& baseOrigin, float radius)
{
    radarLimited_ = limited;
    radarBaseOrigin_ = baseOrigin;
    radarRadius_ = Max(radius, 1.0f);
    if (radarLimitLabel_)
        radarLimitLabel_->SetVisible(radarLimited_);
}

void Minimap::UpdateEnemies(const ea::vector<EnemyMinimapDot>& enemies)
{
    if (!frame_)
        return;

    if (!visible_)
    {
        for (const SharedPtr<BorderImage>& dot : enemyDotWidgets_)
        {
            if (dot)
                dot->SetVisible(false);
        }
        return;
    }

    const float radiusSq = radarRadius_ * radarRadius_;
    const auto inRadarRange = [this, radiusSq](const Vector3& pos) -> bool
    {
        if (!radarLimited_)
            return true;
        const float dxBase = pos.x_ - radarBaseOrigin_.x_;
        const float dzBase = pos.z_ - radarBaseOrigin_.z_;
        if (dxBase * dxBase + dzBase * dzBase <= radiusSq)
            return true;
        if (hasPlayerPos_)
        {
            const float dxP = pos.x_ - lastPlayerPos_.x_;
            const float dzP = pos.z_ - lastPlayerPos_.z_;
            if (dxP * dxP + dzP * dzP <= radiusSq)
                return true;
        }
        return false;
    };

    const unsigned maxCount = Min(static_cast<unsigned>(enemies.size()), MaxEnemyDots);
    while (enemyDotWidgets_.size() < maxCount)
    {
        BorderImage* dot = frame_->CreateChild<BorderImage>();
        if (enemyDotTexture_)
        {
            dot->SetTexture(enemyDotTexture_);
            dot->SetFullImageRect();
        }
        dot->SetBlendMode(BLEND_ALPHA);
        dot->SetPriority(-1);
        dot->SetFocusMode(FM_NOTFOCUSABLE);
        dot->SetEnabled(false);
        dot->SetVisible(false);
        enemyDotWidgets_.push_back(SharedPtr<BorderImage>(dot));
    }

    const float orthoHeight = viewSize_;
    const float orthoWidth = viewSize_ * (static_cast<float>(MapWidth) / static_cast<float>(MapHeight));

    const Color normalDotColor(1.00f, 0.36f, 0.14f, 0.95f);
    const Color swarmerDotColor(1.00f, 0.52f, 0.22f, 0.90f);

    unsigned widgetIdx = 0;
    for (unsigned i = 0; i < enemies.size() && widgetIdx < MaxEnemyDots; ++i)
    {
        const EnemyMinimapDot& info = enemies[i];
        if (!inRadarRange(info.pos_))
            continue;

        BorderImage* dot = enemyDotWidgets_[widgetIdx++];
        if (!dot)
            continue;

        const float u = Clamp(0.5f + (info.pos_.x_ - centre_.x_) / orthoWidth, 0.04f, 0.96f);
        const float v = Clamp(0.5f - (info.pos_.z_ - centre_.z_) / orthoHeight, 0.04f, 0.96f);
        const int px = RoundToInt(u * static_cast<float>(MapWidth));
        const int py = RoundToInt(v * static_cast<float>(MapHeight));

        const int dotSize = info.isSwarmer_ ? 3 : 6;
        dot->SetSize(dotSize, dotSize);
        dot->SetPosition(px - dotSize / 2, py - dotSize / 2);
        dot->SetColor(info.isSwarmer_ ? swarmerDotColor : normalDotColor);
        dot->SetVisible(true);
    }

    for (unsigned i = widgetIdx; i < enemyDotWidgets_.size(); ++i)
    {
        if (enemyDotWidgets_[i])
            enemyDotWidgets_[i]->SetVisible(false);
    }
}

void Minimap::SetVisible(bool visible)
{
    if (visible_ == visible)
        return;

    visible_ = visible;
    if (frame_)
        frame_->SetVisible(visible);
    if (!visible)
    {
        for (const SharedPtr<BorderImage>& dot : enemyDotWidgets_)
        {
            if (dot)
                dot->SetVisible(false);
        }
    }
    if (markerNode_)
        markerNode_->SetEnabled(visible);
    if (texture_)
    {
        if (auto* surface = texture_->GetRenderSurface())
            surface->SetUpdateMode(visible ? SURFACE_UPDATEALWAYS : SURFACE_MANUALUPDATE);
    }
}

}
