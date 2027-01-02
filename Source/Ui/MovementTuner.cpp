#include "Ui/MovementTuner.h"

#include <cmath>

#include <Urho3D/Graphics/Graphics.h>
#include <Urho3D/Input/Input.h>
#include <Urho3D/Input/InputConstants.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/UI/BorderImage.h>
#include <Urho3D/UI/Font.h>
#include <Urho3D/UI/Text.h>
#include <Urho3D/UI/UI.h>

#include "Movement/PlayerController.h"
#include "Ui/DebugOverlay.h"

namespace Nr
{

namespace
{

ea::string FormatValue(float value, int decimals)
{
    if (decimals <= 0)
        return Format("%.0f", value);
    if (decimals == 1)
        return Format("%.1f", value);
    return Format("%.2f", value);
}

} // namespace

MovementTuner::MovementTuner(Context* context)
    : Object(context)
{
}

MovementTuner::~MovementTuner()
{
    Release();
}

void MovementTuner::Start()
{
    if (panel_ || !GetSubsystem<Graphics>())
        return;

    auto* ui = GetSubsystem<UI>();
    auto* cache = GetSubsystem<ResourceCache>();
    if (!ui || !cache)
        return;

    UIElement* root = ui->GetRoot();
    panel_ = root->CreateChild<BorderImage>("MovementTunerPanel");
    panel_->SetAlignment(HA_RIGHT, VA_TOP);
    panel_->SetPosition(-16, 72);
    panel_->SetFixedSize(520, 540);
    panel_->SetColor(Color(0.05f, 0.08f, 0.12f, 0.85f));
    panel_->SetPriority(80);
    panel_->SetVisible(visible_);

    text_ = panel_->CreateChild<Text>("MovementTunerText");
    text_->SetFont(cache->GetResource<Font>("Fonts/Anonymous Pro.ttf"), 12);
    text_->SetColor(Color(0.92f, 0.96f, 1.0f));
    text_->SetPosition(12, 10);
    text_->SetTextEffect(TE_SHADOW);
    text_->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.75f));

    tooltipPanel_ = root->CreateChild<BorderImage>("MovementTunerTooltipPanel");
    tooltipPanel_->SetAlignment(HA_RIGHT, VA_TOP);
    tooltipPanel_->SetPosition(-16, 620);
    tooltipPanel_->SetFixedSize(520, 110);
    tooltipPanel_->SetColor(Color(0.07f, 0.11f, 0.17f, 0.90f));
    tooltipPanel_->SetPriority(81);
    tooltipPanel_->SetVisible(visible_);

    tooltipText_ = tooltipPanel_->CreateChild<Text>("MovementTunerTooltipText");
    tooltipText_->SetFont(cache->GetResource<Font>("Fonts/Anonymous Pro.ttf"), 12);
    tooltipText_->SetColor(Color(0.98f, 0.94f, 0.74f));
    tooltipText_->SetPosition(12, 10);
    tooltipText_->SetFixedWidth(496);
    tooltipText_->SetWordwrap(true);
    tooltipText_->SetTextEffect(TE_SHADOW);
    tooltipText_->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.75f));
}

void MovementTuner::Release()
{
    if (tooltipPanel_)
    {
        tooltipPanel_->Remove();
        tooltipPanel_.Reset();
    }
    tooltipText_.Reset();
    if (panel_)
    {
        panel_->Remove();
        panel_.Reset();
    }
    text_.Reset();
}

void MovementTuner::SetVisible(bool visible)
{
    visible_ = visible;
    if (panel_)
        panel_->SetVisible(visible_);
    if (tooltipPanel_)
        tooltipPanel_->SetVisible(visible_);
}

bool MovementTuner::HandleKeyDown(int key, PlayerController* player, ea::string& outAlert)
{
    outAlert.clear();
    if (!visible_ || !player)
        return false;

    const auto& specs = GetMovementParamSpecs();
    if (specs.empty())
        return false;

    auto* input = GetSubsystem<Input>();
    const bool fine = input && (input->GetKeyDown(KEY_LCTRL) || input->GetKeyDown(KEY_RCTRL));
    const bool coarse = input && (input->GetKeyDown(KEY_LALT) || input->GetKeyDown(KEY_RALT));

    if (key == KEY_UP)
    {
        selectedIndex_ = (selectedIndex_ + specs.size() - 1) % specs.size();
        RebuildText(player);
        return true;
    }
    if (key == KEY_DOWN)
    {
        selectedIndex_ = (selectedIndex_ + 1) % specs.size();
        RebuildText(player);
        return true;
    }
    if (key == KEY_LEFT || key == KEY_RIGHT)
    {
        const MovementParamSpec& spec = specs[selectedIndex_];
        MovementParams params = player->GetMovementParams();
        float delta = spec.step_;
        if (fine)
            delta *= 0.25f;
        else if (coarse)
            delta *= 4.0f;
        if (key == KEY_LEFT)
            delta = -delta;

        float next = Clamp(params.*(spec.field_) + delta, spec.minValue_, spec.maxValue_);
        // Clean float rounding so stepping back and forth lands cleanly on default values.
        const float snap = fine ? 1000.0f : 100.0f;
        next = roundf(next * snap) / snap;
        params.*(spec.field_) = next;
        player->SetMovementParams(params);
        RebuildText(player);
        return true;
    }
    if (key == KEY_HOME)
    {
        const MovementParamSpec& spec = specs[selectedIndex_];
        MovementParams params = player->GetMovementParams();
        params.*(spec.field_) = spec.defaultValue_;
        player->SetMovementParams(params);
        statusLine_ = Format("Reset %s -> %s", spec.label_,
            FormatValue(spec.defaultValue_, spec.decimals_).c_str());
        statusTimer_ = 2.5f;
        RebuildText(player);
        return true;
    }
    if (key == KEY_F9)
    {
        player->SetMovementParams(MovementParams::Defaults());
        statusLine_ = "Reset ALL movement params to defaults";
        statusTimer_ = 3.0f;
        outAlert = "Movement Tuner: reset all parameters to defaults";
        RebuildText(player);
        return true;
    }
    if (key == KEY_RETURN || key == KEY_KP_ENTER)
    {
        const bool ok = player->GetMovementParams().SaveToFile(context_, DefaultSavePath);
        statusLine_ = ok ? Format("Saved -> %s", DefaultSavePath) : "Save failed!";
        statusTimer_ = 3.5f;
        outAlert = ok ? Format("Movement Tuner: saved to %s", DefaultSavePath)
                      : "Movement Tuner: save failed";
        RebuildText(player);
        return true;
    }
    if (key == KEY_F10)
    {
        MovementParams loaded = player->GetMovementParams();
        if (loaded.LoadFromFile(context_, DefaultSavePath))
        {
            player->SetMovementParams(loaded);
            statusLine_ = Format("Reloaded saved <- %s", DefaultSavePath);
            statusTimer_ = 3.0f;
            outAlert = Format("Movement Tuner: reloaded %s", DefaultSavePath);
        }
        else
        {
            statusLine_ = Format("No saved preset at %s (press Enter to save first)", DefaultSavePath);
            statusTimer_ = 3.5f;
        }
        RebuildText(player);
        return true;
    }
    if (key == KEY_F11)
    {
        MovementParams mutated = player->GetMovementParams();
        mutated.RandomizeSteps(fine ? 1 : (coarse ? 5 : 3));
        player->SetMovementParams(mutated);
        statusLine_ = Format("Randomized current (+/-%d steps) — F10 reloads saved",
            fine ? 1 : (coarse ? 5 : 3));
        statusTimer_ = 3.5f;
        outAlert = "Movement Tuner [F11]: randomized settings (F10 to reload saved, Enter to keep)";
        RebuildText(player);
        return true;
    }
    if (key == KEY_F12)
    {
        MovementParams base = MovementParams::Defaults();
        const bool hadSaved = base.LoadFromFile(context_, DefaultSavePath);
        if (!hadSaved)
            base = player->GetMovementParams();
        base.RandomizeSteps(fine ? 1 : (coarse ? 5 : 3));
        player->SetMovementParams(base);
        statusLine_ = Format("Randomized from %s (+/-%d steps)",
            hadSaved ? "SAVED" : "current", fine ? 1 : (coarse ? 5 : 3));
        statusTimer_ = 3.5f;
        outAlert = hadSaved
            ? "Movement Tuner [F12]: fresh random roll from saved preset"
            : "Movement Tuner [F12]: randomized current (no saved file yet)";
        RebuildText(player);
        return true;
    }

    return false;
}

void MovementTuner::Refresh(const PlayerController* player, float timeStep)
{
    if (statusTimer_ > 0.0f)
        statusTimer_ = Max(0.0f, statusTimer_ - Max(0.0f, timeStep));

    if (!visible_ || !text_ || !player)
        return;

    RebuildText(player);
}

void MovementTuner::RebuildText(const PlayerController* player)
{
    if (!text_ || !player)
        return;

    const MovementParams& params = player->GetMovementParams();
    const MovementDerivedStats derived = params.ComputeDerived();
    const auto& specs = GetMovementParamSpecs();

    auto fmtCap = [](float v) -> ea::string
    {
        return v > 0.0f ? Format("%.0f", v) : ea::string("inf");
    };

    ea::string out;
    out += "LIVE MOVEMENT TUNER [F4]\n";
    out += "Up/Dn: Select | L/R: Adjust (Ctrl=Fine Alt=4x)\n";
    out += "Home: Reset 1 | F9: Defaults | Enter: Save | F10: Load\n";
    out += "F11: Random Walk | F12: Load Saved + Random Walk\n";
    out += "----------------------------------------------------\n";
    out += Format("Climb: %.1fm (Net %+.1f m/s2 | Burn %.1fs | Refuel %.1fs)\n",
        derived.maxClimbHeight_, derived.netLift_, derived.burnSeconds_, derived.refuelSeconds_);
    out += Format("TopSpd: Glide %s | JetFly %s | 30degSki %s m/s\n",
        fmtCap(derived.glideTerminalSpeed_).c_str(),
        fmtCap(derived.jetFlyTerminalSpeed_).c_str(),
        fmtCap(derived.ski30TerminalSpeed_).c_str());
    out += Format("Brake(40->0): Air %.1fs/%.0fm | Gnd %.2fs/%.0fm | Live %.1f %s\n",
        derived.airBrake40Seconds_, derived.airBrake40Meters_,
        derived.groundBrake40Seconds_, derived.groundBrake40Meters_,
        player->GetMeasuredHorizontalSpeed(),
        player->IsOnGround() ? (player->IsSkiing() ? "SKI" : "GND") : (player->IsThrusting() ? "JET" : "AIR"));
    out += "----------------------------------------------------\n";

    const char* lastGroup = "";
    for (unsigned i = 0; i < specs.size(); ++i)
    {
        const MovementParamSpec& spec = specs[i];
        if (ea::string(spec.group_) != lastGroup)
        {
            if (i > 0)
                out += "\n";
            out += Format("[%s]\n", spec.group_);
            lastGroup = spec.group_;
        }

        const float val = params.*(spec.field_);
        const bool modified = Abs(val - spec.defaultValue_) > 1e-4f;
        const char* cursor = (i == selectedIndex_) ? ">" : " ";
        const char* mark = modified ? "*" : " ";
        ea::string valStr = FormatValue(val, spec.decimals_);
        if (modified)
        {
            ea::string defStr = FormatValue(spec.defaultValue_, spec.decimals_);
            out += Format("%s%s %-19s %6s %-5s (def %s)\n",
                cursor, mark, spec.label_, valStr.c_str(), spec.unit_, defStr.c_str());
        }
        else
        {
            out += Format("%s%s %-19s %6s %-5s\n",
                cursor, mark, spec.label_, valStr.c_str(), spec.unit_);
        }
    }

    if (statusTimer_ > 0.0f && !statusLine_.empty())
    {
        out += "----------------------------------------------------\n";
        out += statusLine_;
    }

    text_->SetText(out);
    int panelWidth = 520;
    int panelHeight = 540;
    if (panel_)
    {
        panelWidth = Max(520, text_->GetWidth() + 24);
        panelHeight = Max(460, text_->GetHeight() + 20);
        panel_->SetFixedSize(panelWidth, panelHeight);
    }

    if (tooltipPanel_ && tooltipText_ && selectedIndex_ < specs.size())
    {
        const MovementParamSpec& sel = specs[selectedIndex_];
        const float curVal = params.*(sel.field_);
        const ea::string tip = Format("%s = %s %s  (range %s..%s, default %s)\n%s",
            sel.label_,
            FormatValue(curVal, sel.decimals_).c_str(),
            sel.unit_,
            FormatValue(sel.minValue_, sel.decimals_).c_str(),
            FormatValue(sel.maxValue_, sel.decimals_).c_str(),
            FormatValue(sel.defaultValue_, sel.decimals_).c_str(),
            sel.tooltip_ ? sel.tooltip_ : "");
        tooltipText_->SetFixedWidth(panelWidth - 24);
        tooltipText_->SetText(tip);
        const int tipHeight = Max(76, tooltipText_->GetHeight() + 20);
        tooltipPanel_->SetPosition(-16, 72 + panelHeight + 8);
        tooltipPanel_->SetFixedSize(panelWidth, tipHeight);
    }
}

}
