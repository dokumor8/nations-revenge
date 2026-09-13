#include "Ui/DebugOverlay.h"

#include <Urho3D/Graphics/Graphics.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/UI/Font.h>
#include <Urho3D/UI/Text.h>
#include <Urho3D/UI/UI.h>
#include <Urho3D/UI/UIElement.h>

#include <cstdarg>
#include <cstdio>

#include "Movement/PlayerController.h"

namespace Nr
{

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

void DebugOverlay::Refresh(const PlayerController& player, const ea::string& title, float timeStep)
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
    output += Format("FUEL   %5.1f %%   %4.1f s of thrust left%s\n",
        player.GetEnergyFraction() * 100.0f,
        player.GetEnergy() / Tuning::JetpackDrainPerSecond,
        player.IsOnGround() ? "  (refuelling)" : "  (ground only)");
    output += Format("peak   %6.1f m\n", player.GetPeakHeight());
    output += Format("RMB jet   SPACE ski   WASD move   LCTRL jump   R reset   F1 hud\n");
    output += Format("jetpack: %s\n",
        player.GetJetpackModel() == JetpackModel::ViewDirected ? "view-directed" : "vertical");

    text_->SetText(output);
}

}
