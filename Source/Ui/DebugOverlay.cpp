#include "Ui/DebugOverlay.h"

#include <Urho3D/Graphics/Graphics.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/UI/Font.h>
#include <Urho3D/UI/Text.h>
#include <Urho3D/UI/UI.h>
#include <Urho3D/UI/UIElement.h>

#include <cstdarg>
#include <cstdio>

#include "Combat/Health.h"
#include "Combat/RepairPack.h"
#include "Combat/Weapon.h"
#include "Movement/PlayerController.h"
#include "World/Structure.h"

namespace Nr
{

namespace
{

/// A ten-cell bar. At a glance while moving, a bar is read faster than a number, and both are shown
/// anyway because the number is what gets tuned and the bar is what gets played.
ea::string Bar(float fraction)
{
    const int filled = Clamp(static_cast<int>(fraction * 10.0f + 0.5f), 0, 10);

    ea::string bar;
    for (int i = 0; i < 10; ++i)
        bar += i < filled ? "#" : "-";
    return bar;
}

}

ea::string Format(const char* format, ...)
{
    char buffer[512];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(buffer, sizeof(buffer), format, arguments);
    va_end(arguments);
    return ea::string(buffer);
}

DebugOverlay::DebugOverlay(Context* context)
    : Object(context)
{
}

DebugOverlay::~DebugOverlay()
{
    if (panel_)
        panel_->Remove();
    if (crosshair_)
        crosshair_->Remove();
}

void DebugOverlay::Start()
{
    auto* cache = GetSubsystem<ResourceCache>();
    auto* ui = GetSubsystem<UI>();
    if (!ui || !cache)
        return;

    panel_ = ui->GetRoot()->CreateChild<UIElement>();
    panel_->SetPosition(12, 10);
    panel_->SetSize(460, 300);

    text_ = panel_->CreateChild<Text>();
    text_->SetFont(cache->GetResource<Font>("Fonts/Anonymous Pro.ttf"), 13);
    text_->SetColor(Color(0.92f, 0.96f, 1.0f));
    text_->SetTextEffect(TE_SHADOW);
    text_->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.7f));
    text_->SetPosition(0, 0);

    // Aiming reference. Drawn as text so it needs no texture and cannot fail to load, and kept out
    // of the debug panel so F1 does not take it away.
    crosshair_ = ui->GetRoot()->CreateChild<Text>();
    crosshair_->SetFont(cache->GetResource<Font>("Fonts/Anonymous Pro.ttf"), 16);
    crosshair_->SetAlignment(HA_CENTER, VA_CENTER);
    crosshair_->SetTextAlignment(HA_CENTER);
    crosshair_->SetText("  |\n--+--\n  |");
    crosshair_->SetColor(Color(0.95f, 0.98f, 1.0f, 0.85f));
    crosshair_->SetTextEffect(TE_SHADOW);
    crosshair_->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.85f));
}

void DebugOverlay::SetCrosshairVisible(bool visible)
{
    crosshairVisible_ = visible;
    if (crosshair_)
        crosshair_->SetVisible(visible);
}

void DebugOverlay::Toggle()
{
    SetVisible(!visible_);
}

void DebugOverlay::SetVisible(bool visible)
{
    visible_ = visible;
    if (panel_)
        panel_->SetVisible(visible);
}

void DebugOverlay::Refresh(const PlayerController& player, const ea::string& title, float timeStep,
    const WeaponHolder* holder, const Health* health, const Structure* generator,
    const RepairPack* repair)
{
    if (!text_ || !visible_)
        return;

    auto* graphics = GetSubsystem<Graphics>();
    const float fps = timeStep > 0.0f ? 1.0f / timeStep : 0.0f;

    // The measured speed is the truth after collision resolution; the model speed is what the
    // movement code is trying to produce. When they diverge, something is being blocked.
    ea::string output;
    output += Format("%s\n", title.c_str());
    output += Format("fps %.0f   %s   %s\n", fps, player.IsOnGround() ? "GROUND" : "AIR",
        player.IsSkiing() ? "SKIING" : (player.IsThrusting() ? "THRUSTING" : ""));
    // Horizontal and vertical are shown apart on purpose: total speed drops hard on landing because
    // the vertical part is absorbed by the ground, which is not lost momentum and should not read
    // as if it were.
    output += Format("speed  total %6.1f   horiz %6.1f   vert %6.1f  m/s\n",
        player.GetMeasuredSpeed(), player.GetMeasuredHorizontalSpeed(),
        player.GetMeasuredVelocity().y_);
    output += Format("slope  %6.1f deg\n", player.GetSlopeDegrees());
    output += Format("FUEL   %5.1f %%   %4.1f s of thrust%s\n",
        player.GetEnergyFraction() * 100.0f,
        player.GetEnergy() / Tuning::JetpackDrainPerSecond,
        player.IsThrusting() ? "  (burning)" : "  (refilling)");
    output += Format("peak   %6.1f m\n", player.GetPeakHeight());

    // Combat, under the movement block: the movement readout is tuned every session and must not
    // move around the screen.
    if (health)
    {
        output += Format("hp     %5.0f / %-5.0f %s\n", health->GetCurrent(), health->GetMax(),
            Bar(health->GetFraction()).c_str());
    }

    if (holder)
    {
        const unsigned slot = holder->GetActiveSlot();
        const Weapon* weapon = holder->GetWeapon(slot);
        if (!weapon)
            output += Format("gun    %s slot empty\n", slot == 0 ? "primary" : "secondary");
        else
        {
            const WeaponDesc& desc = weapon->GetDesc();
            output += Format("gun    %-16s %-9s %s\n", desc.name_.c_str(),
                slot == 0 ? "(primary)" : "(secondary)",
                weapon->IsEmpty() ? "EMPTY" : "");

            // Finite ammo, no reload: the bar reads how much is left, and the number is what gets
            // tuned. A station is the only way back up, so running dry is a walk rather than a pause.
            const int maximum = weapon->GetMaxAmmo();
            if (maximum > 0)
            {
                output += Format("ammo   %3d / %3d   %s\n", weapon->GetAmmo(), maximum,
                    Bar(static_cast<float>(weapon->GetAmmo()) / static_cast<float>(maximum)).c_str());
            }
            else
                output += Format("ammo   unlimited\n");
        }
    }

    // The mission state, under the combat block: the generator's health and the repair pack are what
    // a defense run is actually about.
    if (generator)
    {
        output += Format("GEN    %5.1f %%   %s\n", generator->GetFraction() * 100.0f,
            Bar(generator->GetFraction()).c_str());
    }

    if (repair)
    {
        if (repair->IsActive())
            output += Format("repair ACTIVE for %4.1f s   (%d in range)\n",
                repair->GetActiveRemaining(), repair->GetStructuresInRange());
        else if (!repair->IsReady())
            output += Format("repair ready in %4.1f s\n", repair->GetCooldownRemaining());
        else
            output += Format("repair ready (F)\n");
    }

    output += Format("LMB fire   Q swap   E use   F repair   SPACE ski   RMB jet   Z camera   BACKSPACE respawn\n");

    text_->SetText(output);
}

}
