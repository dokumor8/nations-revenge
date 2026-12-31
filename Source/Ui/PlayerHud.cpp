#include "Ui/PlayerHud.h"

#include <cstdarg>
#include <cstdio>

#include <Urho3D/Graphics/Texture2D.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Resource/Image.h>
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

ea::string FormatHudText(const char* format, ...)
{
    char buffer[256];
    va_list args;
    va_start(args, format);
    vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    return ea::string(buffer);
}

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
constexpr int WeaponWidth = 350;
constexpr int WeaponRowHeight = 22;
constexpr int WeaponHeight = WeaponRowHeight * 2;
constexpr int WeaponFontSize = 16;
constexpr int WeaponMarkWidth = 4;
constexpr int WeaponMarkHeight = 16;
constexpr int WeaponMarkGap = 10;
const Color WeaponActiveColor(1.0f, 1.0f, 1.0f, 0.96f);
const Color WeaponIdleColor(0.70f, 0.76f, 0.84f, 0.55f);
const Color WeaponEmptyColor(0.95f, 0.42f, 0.34f, 0.95f);
const Color WeaponMarkColor(0.98f, 0.86f, 0.45f, 0.95f);

/// Progression, wave, outpost capture, and respawn colors.
const Color CreditsColor(0.98f, 0.86f, 0.42f, 0.96f);
const Color AbilitiesColor(0.82f, 0.90f, 0.98f, 0.92f);
const Color ShieldColor(0.32f, 0.94f, 0.88f, 0.98f);
const Color WaveCalmColor(0.92f, 0.96f, 1.0f, 0.95f);
const Color WaveActiveColor(1.0f, 0.84f, 0.34f, 0.98f);
const Color WaveDoomColor(1.0f, 0.32f, 0.24f, 0.98f);
const Color CaptureBlueColor(0.24f, 0.78f, 1.0f, 0.98f);
const Color CaptureContestedColor(1.0f, 0.52f, 0.16f, 0.98f);
const Color CaptureLosingColor(1.0f, 0.34f, 0.22f, 0.98f);
const Color CapturePausedColor(0.82f, 0.86f, 0.90f, 0.95f);
const Color CapturePausedFillColor(0.55f, 0.72f, 0.86f, 0.85f);
const Color RespawnColor(1.0f, 0.42f, 0.32f, 0.98f);
const Color RecallCyanColor(0.32f, 0.90f, 1.0f, 0.98f);
const Color ZoomBadgeColor(0.35f, 0.92f, 1.0f, 0.92f);
const Color BaseHealthyColor(0.84f, 0.94f, 1.0f, 0.92f);
const Color BaseWarnColor(1.0f, 0.78f, 0.28f, 0.96f);
const Color BaseCritColor(1.0f, 0.36f, 0.26f, 0.98f);

constexpr int CaptureBarWidth = 320;
constexpr int CaptureBarHeight = 10;

constexpr int VignetteSize = 128;

SharedPtr<Image> BuildDamageVignetteImage(Context* context)
{
    SharedPtr<Image> image = MakeShared<Image>(context);
    image->SetSize(VignetteSize, VignetteSize, 4);
    unsigned char* data = image->GetData();
    for (int y = 0; y < VignetteSize; ++y)
    {
        const float v = ((static_cast<float>(y) + 0.5f) / static_cast<float>(VignetteSize)) * 2.0f - 1.0f;
        for (int x = 0; x < VignetteSize; ++x)
        {
            const float u = ((static_cast<float>(x) + 0.5f) / static_cast<float>(VignetteSize)) * 2.0f - 1.0f;
            const float radius = Sqrt(u * u + v * v);
            unsigned char alpha = 0;
            if (radius >= 0.55f)
            {
                const float t = Clamp((radius - 0.55f) / (1.0f - 0.55f), 0.0f, 1.0f);
                const float smooth = t * t * (3.0f - 2.0f * t);
                alpha = static_cast<unsigned char>(Clamp(RoundToInt(210.0f * smooth), 0, 255));
            }
            unsigned char* p = data + (y * VignetteSize + x) * 4;
            p[0] = 220;
            p[1] = 24;
            p[2] = 20;
            p[3] = alpha;
        }
    }
    return image;
}

}

PlayerHud::PlayerHud(Context* context)
    : Object(context)
{
    progression_.showProgression_ = false;
}

PlayerHud::~PlayerHud()
{
    if (root_)
        root_->Remove();
    if (progRoot_)
        progRoot_->Remove();
    if (waveText_)
        waveText_->Remove();
    if (baseStatusText_)
        baseStatusText_->Remove();
    if (zoomText_)
        zoomText_->Remove();
    if (captureRoot_)
        captureRoot_->Remove();
    if (recallRoot_)
        recallRoot_->Remove();
    if (respawnText_)
        respawnText_->Remove();
    if (weaponRoot_)
        weaponRoot_->Remove();
    if (damageVignette_)
        damageVignette_->Remove();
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

    // Pre-allocated fullscreen crimson vignette drawn behind HUD bars (-10 priority).
    damageVignetteTexture_ = MakeShared<Texture2D>(context_);
    damageVignetteTexture_->SetNumLevels(1);
    damageVignetteTexture_->SetFilterMode(FILTER_BILINEAR);
    damageVignetteTexture_->SetAddressMode(TextureCoordinate::U, ADDRESS_CLAMP);
    damageVignetteTexture_->SetAddressMode(TextureCoordinate::V, ADDRESS_CLAMP);
    if (SharedPtr<Image> vignetteImage = BuildDamageVignetteImage(context_))
        damageVignetteTexture_->SetData(vignetteImage);

    damageVignette_ = ui->GetRoot()->CreateChild<BorderImage>();
    damageVignette_->SetTexture(damageVignetteTexture_);
    damageVignette_->SetFullImageRect();
    damageVignette_->SetBlendMode(BLEND_ALPHA);
    damageVignette_->SetAlignment(HA_LEFT, VA_TOP);
    damageVignette_->SetPosition(0, 0);
    damageVignette_->SetSize(ui->GetRoot()->GetSize());
    damageVignette_->SetPriority(-10);
    damageVignette_->SetFocusMode(FM_NOTFOCUSABLE);
    damageVignette_->SetEnabled(false);
    damageVignette_->SetVisible(false);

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

    // Progression & ability status block stacked cleanly above the health bar.
    progRoot_ = ui->GetRoot()->CreateChild<UIElement>();
    progRoot_->SetAlignment(HA_LEFT, VA_BOTTOM);
    progRoot_->SetPosition(Inset, -(Inset + HudHeight + 10));
    progRoot_->SetSize(660, 64);

    abilitiesText_ = progRoot_->CreateChild<Text>();
    abilitiesText_->SetFont(font, 13);
    abilitiesText_->SetAlignment(HA_LEFT, VA_BOTTOM);
    abilitiesText_->SetPosition(0, 0);
    abilitiesText_->SetColor(AbilitiesColor);
    abilitiesText_->SetTextEffect(TE_SHADOW);
    abilitiesText_->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.85f));

    creditsText_ = progRoot_->CreateChild<Text>();
    creditsText_->SetFont(font, 14);
    creditsText_->SetAlignment(HA_LEFT, VA_BOTTOM);
    creditsText_->SetPosition(0, -19);
    creditsText_->SetColor(CreditsColor);
    creditsText_->SetTextEffect(TE_SHADOW);
    creditsText_->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.85f));

    spawnShieldText_ = progRoot_->CreateChild<Text>();
    spawnShieldText_->SetFont(font, 14);
    spawnShieldText_->SetAlignment(HA_LEFT, VA_BOTTOM);
    spawnShieldText_->SetPosition(0, -39);
    spawnShieldText_->SetColor(ShieldColor);
    spawnShieldText_->SetTextEffect(TE_SHADOW);
    spawnShieldText_->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.9f));
    spawnShieldText_->SetVisible(false);

    // Top-centre wave countdown / status (sits cleanly above HudMessages alerts at y=48).
    waveText_ = ui->GetRoot()->CreateChild<Text>();
    waveText_->SetFont(font, 18);
    waveText_->SetAlignment(HA_CENTER, VA_TOP);
    waveText_->SetTextAlignment(HA_CENTER);
    waveText_->SetPosition(0, 14);
    waveText_->SetColor(WaveCalmColor);
    waveText_->SetTextEffect(TE_SHADOW);
    waveText_->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.9f));
    waveText_->SetVisible(false);

    // Top-left base structure health strip (GEN + TX-SW + TX-SE) when Transmission Stations exist.
    baseStatusText_ = ui->GetRoot()->CreateChild<Text>();
    baseStatusText_->SetFont(font, 14);
    baseStatusText_->SetAlignment(HA_LEFT, VA_TOP);
    baseStatusText_->SetPosition(Inset, 14);
    baseStatusText_->SetColor(BaseHealthyColor);
    baseStatusText_->SetTextEffect(TE_SHADOW);
    baseStatusText_->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.9f));
    baseStatusText_->SetVisible(false);

    // Subtle zoom optics badge directly below the crosshair.
    zoomText_ = ui->GetRoot()->CreateChild<Text>();
    zoomText_->SetFont(font, 13);
    zoomText_->SetAlignment(HA_CENTER, VA_CENTER);
    zoomText_->SetTextAlignment(HA_CENTER);
    zoomText_->SetPosition(0, 32);
    zoomText_->SetText("ZOOM 2.4x");
    zoomText_->SetColor(ZoomBadgeColor);
    zoomText_->SetTextEffect(TE_SHADOW);
    zoomText_->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.9f));
    zoomText_->SetVisible(false);

    // Outpost capture progress bar below crosshair (reuses the center-below-crosshair slot).
    captureRoot_ = ui->GetRoot()->CreateChild<UIElement>();
    captureRoot_->SetAlignment(HA_CENTER, VA_CENTER);
    captureRoot_->SetPosition(0, 86);
    captureRoot_->SetSize(CaptureBarWidth, 38);
    captureRoot_->SetVisible(false);

    captureText_ = captureRoot_->CreateChild<Text>();
    captureText_->SetFont(font, 14);
    captureText_->SetAlignment(HA_CENTER, VA_TOP);
    captureText_->SetTextAlignment(HA_CENTER);
    captureText_->SetPosition(0, 0);
    captureText_->SetColor(CaptureBlueColor);
    captureText_->SetTextEffect(TE_SHADOW);
    captureText_->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.9f));

    captureTrack_ = captureRoot_->CreateChild<BorderImage>();
    captureTrack_->SetAlignment(HA_LEFT, VA_BOTTOM);
    captureTrack_->SetPosition(0, 0);
    captureTrack_->SetSize(CaptureBarWidth, CaptureBarHeight);
    captureTrack_->SetColor(TrackColor);

    captureFill_ = captureTrack_->CreateChild<BorderImage>();
    captureFill_->SetPosition(0, 0);
    captureFill_->SetSize(0, CaptureBarHeight);
    captureFill_->SetColor(CaptureBlueColor);

    // Recall channel bar below captureRoot_ at (0, 134) so it never overlaps captureRoot_ at (0, 86).
    recallRoot_ = ui->GetRoot()->CreateChild<UIElement>();
    recallRoot_->SetAlignment(HA_CENTER, VA_CENTER);
    recallRoot_->SetPosition(0, 134);
    recallRoot_->SetSize(CaptureBarWidth, 38);
    recallRoot_->SetVisible(false);

    recallText_ = recallRoot_->CreateChild<Text>();
    recallText_->SetFont(font, 14);
    recallText_->SetAlignment(HA_CENTER, VA_TOP);
    recallText_->SetTextAlignment(HA_CENTER);
    recallText_->SetPosition(0, 0);
    recallText_->SetColor(RecallCyanColor);
    recallText_->SetTextEffect(TE_SHADOW);
    recallText_->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.9f));

    recallTrack_ = recallRoot_->CreateChild<BorderImage>();
    recallTrack_->SetAlignment(HA_LEFT, VA_BOTTOM);
    recallTrack_->SetPosition(0, 0);
    recallTrack_->SetSize(CaptureBarWidth, CaptureBarHeight);
    recallTrack_->SetColor(TrackColor);

    recallFill_ = recallTrack_->CreateChild<BorderImage>();
    recallFill_->SetPosition(0, 0);
    recallFill_->SetSize(0, CaptureBarHeight);
    recallFill_->SetColor(RecallCyanColor);

    // Respawn banner below crosshair (only shown while playerDown_).
    respawnText_ = ui->GetRoot()->CreateChild<Text>();
    respawnText_->SetFont(font, 22);
    respawnText_->SetAlignment(HA_CENTER, VA_CENTER);
    respawnText_->SetTextAlignment(HA_CENTER);
    respawnText_->SetPosition(0, 72);
    respawnText_->SetColor(RespawnColor);
    respawnText_->SetTextEffect(TE_SHADOW);
    respawnText_->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.95f));
    respawnText_->SetVisible(false);

    // Weapon list, bottom right, mirroring the bars' inset. Both the active marker and the label
    // are right-aligned inside weaponRoot_, with the label shifted left by (WeaponMarkWidth + 10)
    // so the bar never overlaps the weapon text.
    weaponRoot_ = ui->GetRoot()->CreateChild<UIElement>();
    weaponRoot_->SetAlignment(HA_RIGHT, VA_BOTTOM);
    weaponRoot_->SetPosition(-Inset, -Inset);
    weaponRoot_->SetSize(WeaponWidth, WeaponHeight);

    for (int i = 0; i < 2; ++i)
    {
        weaponMark_[i] = weaponRoot_->CreateChild<BorderImage>();
        weaponMark_[i]->SetAlignment(HA_RIGHT, VA_TOP);
        weaponMark_[i]->SetPosition(0, i * WeaponRowHeight + (WeaponRowHeight - WeaponMarkHeight) / 2);
        weaponMark_[i]->SetSize(WeaponMarkWidth, WeaponMarkHeight);
        weaponMark_[i]->SetColor(WeaponMarkColor);

        weaponText_[i] = weaponRoot_->CreateChild<Text>();
        weaponText_[i]->SetFont(font, WeaponFontSize);
        weaponText_[i]->SetAlignment(HA_RIGHT, VA_TOP);
        weaponText_[i]->SetPosition(-(WeaponMarkWidth + WeaponMarkGap), i * WeaponRowHeight);
        weaponText_[i]->SetSize(WeaponWidth - (WeaponMarkWidth + WeaponMarkGap), WeaponRowHeight);
        weaponText_[i]->SetTextAlignment(HA_RIGHT);
        weaponText_[i]->SetText("");
        weaponText_[i]->SetTextEffect(TE_SHADOW);
        weaponText_[i]->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.85f));
    }

    // A SetVisible(false) before Start must stick.
    SetVisible(visible_);
    RefreshProgression();
}

void PlayerHud::SetVisible(bool visible)
{
    visible_ = visible;
    if (root_)
        root_->SetVisible(visible);
    if (weaponRoot_)
        weaponRoot_->SetVisible(visible);
    if (progRoot_)
        progRoot_->SetVisible(visible && hasProgression_ && progression_.showProgression_);
    if (!visible)
    {
        if (waveText_)
            waveText_->SetVisible(false);
        if (baseStatusText_)
            baseStatusText_->SetVisible(false);
        if (zoomText_)
            zoomText_->SetVisible(false);
        if (captureRoot_)
            captureRoot_->SetVisible(false);
        if (recallRoot_)
            recallRoot_->SetVisible(false);
        if (respawnText_)
            respawnText_->SetVisible(false);
    }
    else
    {
        RefreshProgression();
    }
}

void PlayerHud::SetProgressionState(const HudProgressionState& state)
{
    progression_ = state;
    hasProgression_ = true;
    RefreshProgression();
}

void PlayerHud::Refresh(const Health* health, float fuelFraction, const WeaponHolder* holder,
    const HudProgressionState* progression)
{
    if (progression)
    {
        progression_ = *progression;
        hasProgression_ = true;
    }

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

    RefreshProgression();
}

void PlayerHud::TriggerDamageFlash(float damageAmount, float maxHealth)
{
    if (damageAmount <= 0.0f)
        return;

    const float intensity = Clamp(0.35f + damageAmount / Max(maxHealth * 0.4f, 1.0f), 0.35f, 1.0f);
    damageFlash_ = Max(damageFlash_, intensity);
}

void PlayerHud::UpdateEffects(float timeStep, bool hideVignette)
{
    damageFlash_ = Max(0.0f, damageFlash_ - Max(timeStep, 0.0f) * 2.2f);
    if (!damageVignette_)
        return;

    if (hideVignette || damageFlash_ <= 0.005f)
    {
        damageVignette_->SetVisible(false);
        return;
    }

    if (auto* ui = GetSubsystem<UI>())
    {
        if (auto* uiRoot = ui->GetRoot())
            damageVignette_->SetSize(uiRoot->GetSize());
    }
    damageVignette_->SetColor(Color(1.0f, 1.0f, 1.0f, damageFlash_ * 0.85f));
    damageVignette_->SetVisible(true);
}

void PlayerHud::RefreshProgression()
{
    if (!root_)
        return;

    const bool showProg = visible_ && hasProgression_ && progression_.showProgression_;
    if (progRoot_)
        progRoot_->SetVisible(showProg);

    if (showProg)
    {
        if (creditsText_)
        {
            const int banked = progression_.bankedCredits_ > 0 || progression_.carriedCredits_ > 0
                ? progression_.bankedCredits_
                : progression_.credits_;
            const int carried = progression_.carriedCredits_;
            const int carriedBp = progression_.carriedBlueprints_;
            if (progression_.totalBlueprints_ > 0)
            {
                if (carriedBp > 0)
                {
                    creditsText_->SetText(FormatHudText(
                        "Banked: %d Cr  |  Carried: %d Cr (+%d BP)  |  BP: %d/%d",
                        banked, carried, carriedBp,
                        progression_.unlockedBlueprints_, progression_.totalBlueprints_));
                }
                else
                {
                    creditsText_->SetText(FormatHudText(
                        "Banked: %d Cr  |  Carried: %d Cr  |  BP: %d/%d",
                        banked, carried,
                        progression_.unlockedBlueprints_, progression_.totalBlueprints_));
                }
            }
            else
            {
                creditsText_->SetText(FormatHudText("Banked: %d Cr  |  Carried: %d Cr", banked, carried));
            }
        }

        if (abilitiesText_)
        {
            const ea::string beaconStr = !progression_.healingBeaconUnlocked_
                ? ea::string("Beacon [G]: LOCKED")
                : (progression_.healingBeaconCooldown_ > 0.05f
                    ? FormatHudText("Beacon [G]: %.1fs", progression_.healingBeaconCooldown_)
                    : ea::string("Beacon [G]: READY"));

            const ea::string kitStr = progression_.turretKitName_.empty()
                ? ea::string("Kit [T]: --")
                : FormatHudText("Kit [T]: %s", progression_.turretKitName_.c_str());

            const ea::string recallStr = progression_.recallActive_
                ? FormatHudText("Recall [B]: %.1fs", Max(0.0f, progression_.recallRemaining_))
                : (progression_.recallCooldown_ > 0.05f
                    ? FormatHudText("Recall [B]: %.1fs", progression_.recallCooldown_)
                    : ea::string("Recall [B]: READY"));

            abilitiesText_->SetText(FormatHudText("%s   |   %s   |   %s",
                kitStr.c_str(), beaconStr.c_str(), recallStr.c_str()));
        }

        if (spawnShieldText_)
        {
            const bool shielded = progression_.spawnProtectionRemaining_ > 0.01f;
            spawnShieldText_->SetVisible(shielded);
            if (shielded)
            {
                spawnShieldText_->SetText(FormatHudText("SPAWN PROTECTION %.1fs",
                    progression_.spawnProtectionRemaining_));
            }
        }
    }

    if (waveText_)
    {
        bool showWave = visible_ && hasProgression_;
        if (showWave)
        {
            if (progression_.doomWaveActive_)
            {
                waveText_->SetColor(WaveDoomColor);
                waveText_->SetText(progression_.liveEnemies_ > 0
                    ? FormatHudText("DOOM WAVE ACTIVE (%d left)", progression_.liveEnemies_)
                    : ea::string("DOOM WAVE ACTIVE"));
            }
            else if (progression_.waveInProgress_ && progression_.currentWave_ > 0)
            {
                waveText_->SetColor(WaveActiveColor);
                waveText_->SetText(FormatHudText("WAVE %d IN PROGRESS (%d left)",
                    progression_.currentWave_, progression_.liveEnemies_));
            }
            else if (progression_.nextWaveSeconds_ > 0.0f)
            {
                const int secs = Max(0, CeilToInt(progression_.nextWaveSeconds_));
                waveText_->SetColor(WaveCalmColor);
                waveText_->SetText(FormatHudText("NEXT WAVE %02d:%02d", secs / 60, secs % 60));
            }
            else if (progression_.totalWaves_ > 0 && progression_.currentWave_ >= progression_.totalWaves_)
            {
                waveText_->SetColor(WaveCalmColor);
                waveText_->SetText("ALL WAVES CLEARED");
            }
            else
            {
                showWave = false;
            }
        }
        waveText_->SetVisible(showWave);
    }

    if (baseStatusText_)
    {
        const bool showBase = visible_ && hasProgression_ && !progression_.transmissionStations_.empty();
        baseStatusText_->SetVisible(showBase);
        if (showBase)
        {
            ea::string line;
            bool anyDown = false;
            bool anyDamaged = false;
            if (progression_.hasGenerator_)
            {
                const int genPct = Clamp(RoundToInt(progression_.generatorFraction_ * 100.0f), 0, 100);
                line = FormatHudText("GEN %d%%", genPct);
                if (genPct < 50)
                    anyDown = true;
                else if (genPct < 99)
                    anyDamaged = true;
            }
            for (const HudProgressionState::TxStatus& tx : progression_.transmissionStations_)
            {
                if (!line.empty())
                    line += " | ";
                if (tx.alive_)
                {
                    const int pct = Clamp(RoundToInt(tx.fraction_ * 100.0f), 0, 100);
                    line += FormatHudText("%s %d%%", tx.name_.c_str(), pct);
                    if (pct < 99)
                        anyDamaged = true;
                }
                else
                {
                    line += FormatHudText("%s LOST", tx.name_.c_str());
                    anyDown = true;
                }
            }
            baseStatusText_->SetText(line);
            baseStatusText_->SetColor(anyDown ? BaseCritColor : (anyDamaged ? BaseWarnColor : BaseHealthyColor));
        }
    }

    if (zoomText_)
    {
        zoomText_->SetVisible(visible_ && hasProgression_ && progression_.zoomed_ && !progression_.playerDown_);
    }

    if (captureRoot_)
    {
        const bool showCapture = visible_ && hasProgression_ && progression_.captureVisible_
            && !progression_.playerDown_;
        captureRoot_->SetVisible(showCapture);
        if (showCapture)
        {
            const float pct = Clamp(progression_.captureProgress_, 0.0f, 100.0f);
            const float frac = pct / 100.0f;
            const char* outpostName = progression_.captureOutpostName_.empty()
                ? "OUTPOST"
                : progression_.captureOutpostName_.c_str();

            Color textColor = CapturePausedColor;
            Color fillColor = CapturePausedFillColor;
            ea::string statusText;

            if (progression_.captureInZone_ && (progression_.captureContested_ || progression_.captureDefenders_ > 0))
            {
                textColor = CaptureContestedColor;
                fillColor = CaptureContestedColor;
                statusText = FormatHudText("CONTESTED — CLEAR DEFENDERS (%d)  |  %.0f%%",
                    progression_.captureDefenders_, pct);
            }
            else if (progression_.captureInZone_)
            {
                textColor = CaptureBlueColor;
                fillColor = CaptureBlueColor;
                statusText = FormatHudText("CAPTURING %s  |  %.0f%%", outpostName, pct);
            }
            else if (progression_.captureLosing_)
            {
                textColor = CaptureLosingColor;
                fillColor = CaptureLosingColor;
                statusText = FormatHudText("LOSING %s (-8%%/s)  |  %.0f%%", outpostName, pct);
            }
            else
            {
                textColor = CapturePausedColor;
                fillColor = CapturePausedFillColor;
                statusText = FormatHudText("CAPTURE PAUSED (%s)  |  %.0f%%", outpostName, pct);
            }

            if (captureFill_)
            {
                captureFill_->SetSize(static_cast<int>(frac * CaptureBarWidth + 0.5f), CaptureBarHeight);
                captureFill_->SetColor(fillColor);
            }
            if (captureText_)
            {
                captureText_->SetColor(textColor);
                captureText_->SetText(statusText);
            }
        }
    }

    if (recallRoot_)
    {
        const bool showRecall = visible_ && hasProgression_ && progression_.recallActive_
            && !progression_.playerDown_;
        recallRoot_->SetVisible(showRecall);
        if (showRecall)
        {
            if (recallText_)
                recallText_->SetText(FormatHudText("RECALLING TO BASE... %.1fs",
                    Max(0.0f, progression_.recallRemaining_)));
            if (recallFill_)
            {
                const float frac = Clamp(progression_.recallProgress_, 0.0f, 1.0f);
                recallFill_->SetSize(static_cast<int>(frac * CaptureBarWidth + 0.5f), CaptureBarHeight);
            }
        }
    }

    if (respawnText_)
    {
        const bool showRespawn = visible_ && hasProgression_ && progression_.playerDown_;
        respawnText_->SetVisible(showRespawn);
        if (showRespawn)
        {
            respawnText_->SetText(FormatHudText("RESPAWNING IN %.1fs",
                Max(0.0f, progression_.respawnRemaining_)));
        }
    }
}

}
