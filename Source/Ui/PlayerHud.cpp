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
#include "Combat/Weapon.h"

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
/// The segment behind the fill that the pending healing cap will restore.
const Color PendingHealthColor(0.28f, 0.60f, 0.32f, 0.60f);

/// The weapon list, bottom right: one row per slot, the active row brighter and marked.
constexpr int WeaponWidth = 300;
constexpr int WeaponRowHeight = 22;
constexpr int WeaponHeight = WeaponRowHeight * 2;
constexpr int WeaponFontSize = 16;
constexpr int WeaponMarkWidth = 4;
constexpr int WeaponMarkHeight = 16;
const Color WeaponActiveColor(1.0f, 1.0f, 1.0f, 0.96f);
const Color WeaponIdleColor(0.70f, 0.76f, 0.84f, 0.55f);
const Color WeaponEmptyColor(0.95f, 0.42f, 0.34f, 0.95f);
const Color WeaponMarkColor(0.98f, 0.86f, 0.45f, 0.95f);

}

PlayerHud::PlayerHud(Context* context)
    : Object(context)
{
}

PlayerHud::~PlayerHud()
{
    if (root_)
        root_->Remove();
    if (weaponRoot_)
        weaponRoot_->Remove();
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

    // The pending-heal segment is created before the fill so it is drawn behind it: everything the
    // fill does not cover stays visible as a dimmer stretch of bar.
    healthPending_ = healthTrack_->CreateChild<BorderImage>();
    healthPending_->SetPosition(0, 0);
    healthPending_->SetSize(0, HealthHeight);
    healthPending_->SetColor(PendingHealthColor);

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

    // Weapon list, bottom right, mirroring the bars' inset. Rows are right-aligned so the ammo
    // numbers line up on the right edge; the active row gets a bright marker at its left end.
    weaponRoot_ = ui->GetRoot()->CreateChild<UIElement>();
    weaponRoot_->SetAlignment(HA_RIGHT, VA_BOTTOM);
    weaponRoot_->SetPosition(-Inset, -Inset);
    weaponRoot_->SetSize(WeaponWidth, WeaponHeight);

    for (int i = 0; i < 2; ++i)
    {
        weaponMark_[i] = weaponRoot_->CreateChild<BorderImage>();
        weaponMark_[i]->SetPosition(0, i * WeaponRowHeight + (WeaponRowHeight - WeaponMarkHeight) / 2);
        weaponMark_[i]->SetSize(WeaponMarkWidth, WeaponMarkHeight);
        weaponMark_[i]->SetColor(WeaponMarkColor);

        weaponText_[i] = weaponRoot_->CreateChild<Text>();
        weaponText_[i]->SetFont(font, WeaponFontSize);
        weaponText_[i]->SetPosition(0, i * WeaponRowHeight);
        weaponText_[i]->SetSize(WeaponWidth, WeaponRowHeight);
        weaponText_[i]->SetTextAlignment(HA_RIGHT);
        weaponText_[i]->SetText("");
        weaponText_[i]->SetTextEffect(TE_SHADOW);
        weaponText_[i]->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.85f));
    }

    // A SetVisible(false) before Start must stick.
    root_->SetVisible(visible_);
    weaponRoot_->SetVisible(visible_);
}

void PlayerHud::SetVisible(bool visible)
{
    visible_ = visible;
    if (root_)
        root_->SetVisible(visible);
    if (weaponRoot_)
        weaponRoot_->SetVisible(visible);
}

void PlayerHud::Refresh(const Health* health, float fuelFraction, const WeaponHolder* holder)
{
    if (!healthFill_ || !fuelFill_ || !healthText_)
        return;

    // A null health is zero, not unknown: the HUD must have a definite state in every run.
    const float healthFraction = health ? Clamp(health->GetFraction(), 0.0f, 1.0f) : 0.0f;
    const float pendingFraction = health
        ? Clamp((health->GetCurrent() + health->GetHealingPool()) / Max(health->GetMax(), 1.0f), 0.0f, 1.0f)
        : 0.0f;
    healthPending_->SetSize(static_cast<int>(pendingFraction * BarWidth + 0.5f), HealthHeight);
    healthFill_->SetSize(static_cast<int>(healthFraction * BarWidth + 0.5f), HealthHeight);
    healthFill_->SetColor(healthFraction < LowHealthFraction ? LowHealthColor : HealthColor);

    const int current = health
        ? Max(0, RoundToInt(health->GetCurrent()))
        : 0;
    healthText_->SetText(ea::to_string(current));

    const float fuel = Clamp(fuelFraction, 0.0f, 1.0f);
    fuelFill_->SetSize(static_cast<int>(fuel * BarWidth + 0.5f), FuelHeight);

    // The two weapon slots: name and ammo for each, the one in hand brighter with a marker beside it.
    for (int i = 0; i < 2; ++i)
    {
        Text* text = weaponText_[i];
        BorderImage* mark = weaponMark_[i];
        if (!text || !mark)
            continue;

        const Weapon* weapon = holder ? holder->GetWeapon(static_cast<unsigned>(i)) : nullptr;
        const bool active = holder && holder->GetActiveSlot() == static_cast<unsigned>(i);

        ea::string line;
        if (weapon)
        {
            line = weapon->GetName();
            line += "   ";
            line += weapon->GetMaxAmmo() > 0 ? ea::to_string(Max(weapon->GetAmmo(), 0)) : ea::string("--");
        }

        text->SetText(line);
        text->SetColor(weapon && weapon->IsEmpty() ? WeaponEmptyColor
                                                  : (active ? WeaponActiveColor : WeaponIdleColor));
        mark->SetVisible(active);
    }
}

}
