#include "Ui/EnemyHealthBars.h"

#include <Urho3D/Graphics/Camera.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Math/Vector2.h>
#include <Urho3D/UI/BorderImage.h>
#include <Urho3D/UI/UI.h>
#include <Urho3D/UI/UIElement.h>

namespace Nr
{

namespace
{

/// The bar itself: a thin track with a left-aligned fill. Small enough not to clutter the view at
/// range, wide enough to read a fraction at a glance.
constexpr int TrackWidth = 46;
constexpr int TrackHeight = 5;
/// At most this many bars on screen at once; enemies past it are ignored until some die.
constexpr size_t MaxBars = 64;

/// Below this fraction the fill turns red, so a nearly-dead enemy is obvious from the corner of the
/// eye without reading the width.
constexpr float LowFraction = 0.3f;

const Color TrackColor(0.04f, 0.06f, 0.08f, 0.62f);
const Color HealthyColor(0.45f, 0.92f, 0.45f, 0.95f);
const Color LowColor(0.95f, 0.26f, 0.22f, 0.96f);

}

EnemyHealthBars::EnemyHealthBars(Context* context)
    : Object(context)
{
}

EnemyHealthBars::~EnemyHealthBars()
{
    if (overlay_)
        overlay_->Remove();
}

void EnemyHealthBars::Start()
{
    if (overlay_)
        return;

    auto* ui = GetSubsystem<UI>();
    if (!ui)
        return;

    // Full-screen container under the root; bar children are positioned in root coordinates.
    overlay_ = ui->GetRoot()->CreateChild<UIElement>();
    overlay_->SetPosition(0, 0);
    overlay_->SetSize(ui->GetRoot()->GetSize());
    overlay_->SetVisible(visible_);
}

void EnemyHealthBars::EnsureBar(size_t index)
{
    if (index < bars_.size() || !overlay_)
        return;

    // BorderImage with no texture draws a solid quad in its colour.
    auto* track = overlay_->CreateChild<BorderImage>();
    track->SetTexture(nullptr);
    track->SetSize(TrackWidth, TrackHeight);
    track->SetColor(TrackColor);
    track->SetVisible(false);

    // Child of the track: its local origin is the track's top-left, so width alone scales the fill
    // from the left end.
    auto* fill = track->CreateChild<BorderImage>();
    fill->SetTexture(nullptr);
    fill->SetPosition(0, 0);
    fill->SetSize(0, TrackHeight);
    fill->SetColor(HealthyColor);

    PooledBar bar;
    bar.track_ = track;
    bar.fill_ = fill;
    bars_.push_back(bar);
}

void EnemyHealthBars::SetVisible(bool visible)
{
    visible_ = visible;
    if (overlay_)
        overlay_->SetVisible(visible);
}

void EnemyHealthBars::Refresh(Camera* camera, const ea::vector<EnemyBarInput>& bars)
{
    if (!overlay_)
        return;

    auto* ui = GetSubsystem<UI>();
    auto* root = ui ? ui->GetRoot() : nullptr;
    if (!root)
        return;

    if (!visible_ || !camera || bars.empty())
    {
        for (size_t i = 0; i < bars_.size(); ++i)
            bars_[i].track_->SetVisible(false);
        return;
    }

    // UI root size is the coordinate space the bars are placed in (respects UI scale).
    const IntVector2 screenSize = root->GetSize();
    if (screenSize.x_ <= 0 || screenSize.y_ <= 0)
    {
        for (size_t i = 0; i < bars_.size(); ++i)
            bars_[i].track_->SetVisible(false);
        return;
    }

    const size_t count = Min(bars.size(), MaxBars);
    const Matrix3x4& view = camera->GetView();

    size_t used = 0;
    for (size_t i = 0; i < count; ++i)
    {
        const Vector3& anchor = bars[i].anchor_;

        // Camera::WorldToScreenPoint clamps points behind the camera onto the screen edge (its
        // eye-space z check falls into the else branch), so test view-space z ourselves: positive
        // is in front of the camera, zero or negative is behind it.
        const float eyeZ = (view * anchor).z_;
        if (eyeZ <= 0.0f)
            continue;

        const Vector2 screen = camera->WorldToScreenPoint(anchor);
        if (screen.x_ < 0.0f || screen.x_ > 1.0f || screen.y_ < 0.0f || screen.y_ > 1.0f)
            continue;

        EnsureBar(used);
        if (used >= bars_.size())
            break;

        const float fraction = Clamp(bars[i].fraction_, 0.0f, 1.0f);

        // Centre horizontally on the projected point; the bar's bottom edge sits at projected y.
        const int x = static_cast<int>(screen.x_ * static_cast<float>(screenSize.x_) + 0.5f)
            - TrackWidth / 2;
        const int y = static_cast<int>(screen.y_ * static_cast<float>(screenSize.y_) + 0.5f)
            - TrackHeight;

        PooledBar& bar = bars_[used];
        bar.track_->SetPosition(x, y);
        bar.track_->SetVisible(true);
        bar.fill_->SetSize(static_cast<int>(fraction * TrackWidth + 0.5f), TrackHeight);
        bar.fill_->SetColor(fraction >= LowFraction ? HealthyColor : LowColor);
        ++used;
    }

    // Hide everything in the pool that this frame did not use.
    for (size_t i = used; i < bars_.size(); ++i)
        bars_[i].track_->SetVisible(false);
}

}
