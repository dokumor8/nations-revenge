#include "Ui/PlayerHud.h"

#include <EASTL/string.h>

#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/UI/BorderImage.h>
#include <Urho3D/UI/Font.h>
#include <Urho3D/UI/Text.h>
#include <Urho3D/UI/UI.h>
#include <Urho3D/UI/UIElement.h>

#include "Combat/Health.h"

namespace Nr
{

namespace
{

/// Inset from the left and bottom edges. Matches the HUD's distance from the screen edge on the
/// other panels, and stays clear of the weapon view at the centre.
constexpr int Inset = 24;

/// Both bars share a width so they read as one block: health on top, fuel under it.
constexpr int BarWidth = 220;
constexpr int HealthHeight = 14;
constexpr int FuelHeight = 8;
/// Space between the two bars. Small: they belong together.
constexpr int BarGap = 6;
/// Space between the health bar and its number.
constexpr int TextGap = 8;
constexpr int HudHeight = HealthHeight + BarGap + FuelHeight;
/// Room for a four-digit health value next to the bar.
constexpr int HudWidth = BarWidth + TextGap + 64;
constexpr int HealthFontSize = 18;

/// Below this fraction the health fill turns red, so the warning is visible from the corner of the
/// eye before the number is read.
constexpr float LowHealthFraction = 0.25f;

/// Dark translucent track. BorderImage with no texture draws a solid quad in its colour, which is
/// what makes the unfilled part of each bar read as a groove rather than a hole.
const Color TrackColor(0.04f, 0.06f, 0.08f, 0.62f);
const Color HealthColor(0.45f, 0.92f, 0.45f, 0.95f);
const Color LowHealthColor(0.95f, 0.26f, 0.22f, 0.96f);
const Color FuelColor(0.24f, 0.80f, 1.0f, 0.95f);
const Color HealthTextColor(0.94f, 0.97f, 1.0f);

}

PlayerHud::PlayerHud(Context* context)
    : Object(context)
{
}

void PlayerHud::Start()
{
    if (root_)
        return;

    auto* ui = GetSubsystem<UI>();
    auto* cache = GetSubsystem<ResourceCache>();
    if (!ui || !cache)
        return;

    auto* font = cache->GetResource<Font>("Fonts/Anonymous Pro.ttf");
    if (!font)
    {
        URHO3D_LOGERROR("The player HUD cannot draw itself without 'Fonts/Anonymous Pro.ttf'");
        return;
    }

    // One container anchored to the bottom-left corner; everything inside is placed relative to it
    // so the whole block moves as one if the inset ever changes.
    root_ = ui->GetRoot()->CreateChild<UIElement>();
    root_->SetAlignment(HA_LEFT, VA_BOTTOM);
    root_->SetPosition(Inset, -Inset);
    root_->SetSize(HudWidth, HudHeight);

    // Health track, sitting above the fuel bar. VA_BOTTOM inside the container means the y offset is
    // how far the bar's bottom edge is lifted off the container's bottom.
    healthTrack_ = root_->CreateChild<BorderImage>();
    healthTrack_->SetAlignment(HA_LEFT, VA_BOTTOM);
    healthTrack_->SetPosition(0, -(FuelHeight + BarGap));
    healthTrack_->SetSize(BarWidth, HealthHeight);
    healthTrack_->SetColor(TrackColor);

    // The fill is a child of the track: its local origin is the track's top-left, so width alone
    // scales it from the left end.
    healthFill_ = healthTrack_->CreateChild<BorderImage>();
    healthFill_->SetPosition(0, 0);
    healthFill_->SetSize(0, HealthHeight);
    healthFill_->SetColor(HealthColor);

    // The number is a child of the track and vertically centred on it, because its own height
    // depends on the font's line metrics; centring inside the 14 px bar keeps the baseline right
    // without hard-coding the font height.
    healthText_ = healthTrack_->CreateChild<Text>();
    healthText_->SetFont(font, HealthFontSize);
    healthText_->SetAlignment(HA_LEFT, VA_CENTER);
    healthText_->SetPosition(BarWidth + TextGap, 0);
    healthText_->SetText("0");
    healthText_->SetColor(HealthTextColor);
    healthText_->SetTextEffect(TE_SHADOW);
    healthText_->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.9f));

    // Jetpack fuel, under the health bar: thinner, because it is a resource that refills rather
    // than a survival bar.
    fuelTrack_ = root_->CreateChild<BorderImage>();
    fuelTrack_->SetAlignment(HA_LEFT, VA_BOTTOM);
    fuelTrack_->SetPosition(0, 0);
    fuelTrack_->SetSize(BarWidth, FuelHeight);
    fuelTrack_->SetColor(TrackColor);

    fuelFill_ = fuelTrack_->CreateChild<BorderImage>();
    fuelFill_->SetPosition(0, 0);
    fuelFill_->SetSize(0, FuelHeight);
    fuelFill_->SetColor(FuelColor);

    // A SetVisible(false) before Start must stick.
    root_->SetVisible(visible_);
}

void PlayerHud::SetVisible(bool visible)
{
    visible_ = visible;
    if (root_)
        root_->SetVisible(visible);
}

void PlayerHud::Refresh(const Health* health, float fuelFraction)
{
    if (!healthFill_ || !fuelFill_ || !healthText_)
        return;

    // A null health is zero, not unknown: the HUD must have a definite state in every run.
    const float healthFraction = health ? Clamp(health->GetFraction(), 0.0f, 1.0f) : 0.0f;
    healthFill_->SetSize(static_cast<int>(healthFraction * BarWidth + 0.5f), HealthHeight);
    healthFill_->SetColor(healthFraction < LowHealthFraction ? LowHealthColor : HealthColor);

    const int current = health
        ? Max(0, RoundToInt(health->GetCurrent()))
        : 0;
    healthText_->SetText(ea::to_string(current));

    const float fuel = Clamp(fuelFraction, 0.0f, 1.0f);
    fuelFill_->SetSize(static_cast<int>(fuel * BarWidth + 0.5f), FuelHeight);
}

}
