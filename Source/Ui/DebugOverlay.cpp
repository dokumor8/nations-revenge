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
    output += Format("fps %.0f   %s\n", fps, player.IsOnGround() ? "GROUND" : "AIR");
    output += Format("speed    %6.1f m/s  (model %6.1f)\n",
        player.GetMeasuredSpeed(), player.GetModelSpeed());
    output += Format("vertical %6.1f m/s\n", player.GetMeasuredVelocity().y_);
    output += Format("slope    %6.1f deg\n", player.GetSlopeDegrees());
    output += Format("energy   %6.1f %%\n", player.GetEnergyFraction() * 100.0f);
    output += Format("peak     %6.1f m\n", player.GetPeakHeight());
    output += "RMB jet   SPACE ski   WASD move   LCTRL jump   R reset   F1 hud\n";
    output += Format("ski %s   jet %s   %s\n",
        player.IsSkiing() ? "ON " : "off",
        player.IsThrusting() ? "ON " : "off",
        player.GetJetpackModel() == JetpackModel::ViewDirected ? "view-directed" : "vertical");

    text_->SetText(output);
}

}
