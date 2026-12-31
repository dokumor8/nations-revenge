#include "Ui/DebugOverlay.h"

#include <Urho3D/Graphics/Graphics.h>
#include <Urho3D/Graphics/Texture2D.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Resource/Image.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/UI/BorderImage.h>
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

constexpr int CrosshairSize = 33;
constexpr int CrosshairCenter = CrosshairSize / 2;
constexpr float HitmarkerDuration = 0.18f;

void SetRgbaPixel(unsigned char* data, int size, int x, int y,
    unsigned char r, unsigned char g, unsigned char b, unsigned char a)
{
    if (x < 0 || x >= size || y < 0 || y >= size)
        return;
    unsigned char* p = data + (y * size + x) * 4;
    p[0] = r;
    p[1] = g;
    p[2] = b;
    p[3] = a;
}

/// Build a pixel-exact 33x33 RGBA crosshair: 1px center dot at (16,16) and symmetric 1px white arms
/// at +/-[4..11] px with a 1px dark outline so it stays legible against both bright sky and dark walls.
SharedPtr<Image> BuildCrosshairImage(Context* context)
{
    SharedPtr<Image> image = MakeShared<Image>(context);
    image->SetSize(CrosshairSize, CrosshairSize, 4);
    unsigned char* data = image->GetData();
    const int byteCount = CrosshairSize * CrosshairSize * 4;
    for (int i = 0; i < byteCount; ++i)
        data[i] = 0;

    bool core[CrosshairSize][CrosshairSize]{};
    core[CrosshairCenter][CrosshairCenter] = true;
    for (int d = 4; d <= 11; ++d)
    {
        core[CrosshairCenter][CrosshairCenter - d] = true;
        core[CrosshairCenter][CrosshairCenter + d] = true;
        core[CrosshairCenter - d][CrosshairCenter] = true;
        core[CrosshairCenter + d][CrosshairCenter] = true;
    }

    // 1px dark outline around every core pixel.
    for (int y = 0; y < CrosshairSize; ++y)
    {
        for (int x = 0; x < CrosshairSize; ++x)
        {
            if (core[y][x])
                continue;
            bool adjacent = false;
            for (int dy = -1; dy <= 1 && !adjacent; ++dy)
            {
                for (int dx = -1; dx <= 1; ++dx)
                {
                    const int nx = x + dx;
                    const int ny = y + dy;
                    if (nx >= 0 && nx < CrosshairSize && ny >= 0 && ny < CrosshairSize && core[ny][nx])
                    {
                        adjacent = true;
                        break;
                    }
                }
            }
            if (adjacent)
                SetRgbaPixel(data, CrosshairSize, x, y, 8, 12, 16, 200);
        }
    }

    // Crisp white core pixels on top.
    for (int y = 0; y < CrosshairSize; ++y)
    {
        for (int x = 0; x < CrosshairSize; ++x)
        {
            if (core[y][x])
                SetRgbaPixel(data, CrosshairSize, x, y, 255, 255, 255, 245);
        }
    }

    return image;
}

/// Build a matching 33x33 diagonal X hitmarker texture (white core + subtle dark casing so
/// BorderImage tinting produces crisp white hits and bright red kills).
SharedPtr<Image> BuildHitmarkerImage(Context* context)
{
    SharedPtr<Image> image = MakeShared<Image>(context);
    image->SetSize(CrosshairSize, CrosshairSize, 4);
    unsigned char* data = image->GetData();
    const int byteCount = CrosshairSize * CrosshairSize * 4;
    for (int i = 0; i < byteCount; ++i)
        data[i] = 0;

    bool core[CrosshairSize][CrosshairSize]{};
    for (int d = 5; d <= 11; ++d)
    {
        core[CrosshairCenter - d][CrosshairCenter - d] = true;
        core[CrosshairCenter - d][CrosshairCenter + d] = true;
        core[CrosshairCenter + d][CrosshairCenter - d] = true;
        core[CrosshairCenter + d][CrosshairCenter + d] = true;
    }

    for (int y = 0; y < CrosshairSize; ++y)
    {
        for (int x = 0; x < CrosshairSize; ++x)
        {
            if (core[y][x])
                continue;
            const bool adjacent =
                (x > 0 && core[y][x - 1]) || (x + 1 < CrosshairSize && core[y][x + 1])
                || (y > 0 && core[y - 1][x]) || (y + 1 < CrosshairSize && core[y + 1][x]);
            if (adjacent)
                SetRgbaPixel(data, CrosshairSize, x, y, 16, 16, 16, 190);
        }
    }

    for (int y = 0; y < CrosshairSize; ++y)
    {
        for (int x = 0; x < CrosshairSize; ++x)
        {
            if (core[y][x])
                SetRgbaPixel(data, CrosshairSize, x, y, 255, 255, 255, 255);
        }
    }

    return image;
}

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
    if (perfPanel_)
        perfPanel_->Remove();
    if (crosshair_)
        crosshair_->Remove();
    if (hitmarker_)
        hitmarker_->Remove();
}

void DebugOverlay::Start()
{
    if (panel_)
        return;

    auto* cache = GetSubsystem<ResourceCache>();
    auto* ui = GetSubsystem<UI>();
    if (!ui || !cache)
        return;

    auto* font = cache->GetResource<Font>("Fonts/Anonymous Pro.ttf");

    panel_ = ui->GetRoot()->CreateChild<UIElement>();
    panel_->SetPosition(12, 10);
    panel_->SetSize(460, 300);

    text_ = panel_->CreateChild<Text>();
    text_->SetFont(font, 13);
    text_->SetColor(Color(0.92f, 0.96f, 1.0f));
    text_->SetTextEffect(TE_SHADOW);
    text_->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.7f));
    text_->SetPosition(0, 0);

    // Independent F3 performance panel anchored top-right (shifts left when TAB minimap is open).
    perfPanel_ = ui->GetRoot()->CreateChild<BorderImage>();
    perfPanel_->SetAlignment(HA_RIGHT, VA_TOP);
    perfPanel_->SetPosition(-16, 14);
    perfPanel_->SetSize(320, 140);
    perfPanel_->SetColor(Color(0.03f, 0.05f, 0.08f, 0.72f));
    perfPanel_->SetFocusMode(FM_NOTFOCUSABLE);
    perfPanel_->SetEnabled(false);
    perfPanel_->SetVisible(perfVisible_);

    perfText_ = perfPanel_->CreateChild<Text>();
    perfText_->SetFont(font, 13);
    perfText_->SetPosition(10, 10);
    perfText_->SetColor(Color(0.92f, 0.96f, 1.0f));
    perfText_->SetTextEffect(TE_SHADOW);
    perfText_->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.85f));
    perfText_->SetRowSpacing(1.2f);

    // Pixel-exact 33x33 aiming crosshair backed by a nearest-filtered RGBA Texture2D, independent of
    // the debug panel so F1 never hides the reticle.
    crosshairTexture_ = MakeShared<Texture2D>(context_);
    crosshairTexture_->SetNumLevels(1);
    crosshairTexture_->SetFilterMode(FILTER_NEAREST);
    if (SharedPtr<Image> crosshairImage = BuildCrosshairImage(context_))
        crosshairTexture_->SetData(crosshairImage);

    crosshair_ = ui->GetRoot()->CreateChild<BorderImage>();
    crosshair_->SetTexture(crosshairTexture_);
    crosshair_->SetFullImageRect();
    crosshair_->SetBlendMode(BLEND_ALPHA);
    crosshair_->SetAlignment(HA_CENTER, VA_CENTER);
    crosshair_->SetPosition(0, 0);
    crosshair_->SetSize(CrosshairSize, CrosshairSize);
    crosshair_->SetColor(zoomed_ ? Color(0.35f, 0.92f, 1.0f, 0.96f) : Color::WHITE);
    crosshair_->SetVisible(crosshairVisible_);

    // Matching 33x33 diagonal X hitmarker flashing white on hit or bright red on kill.
    hitmarkerTexture_ = MakeShared<Texture2D>(context_);
    hitmarkerTexture_->SetNumLevels(1);
    hitmarkerTexture_->SetFilterMode(FILTER_NEAREST);
    if (SharedPtr<Image> hitImage = BuildHitmarkerImage(context_))
        hitmarkerTexture_->SetData(hitImage);

    hitmarker_ = ui->GetRoot()->CreateChild<BorderImage>();
    hitmarker_->SetTexture(hitmarkerTexture_);
    hitmarker_->SetFullImageRect();
    hitmarker_->SetBlendMode(BLEND_ALPHA);
    hitmarker_->SetAlignment(HA_CENTER, VA_CENTER);
    hitmarker_->SetPosition(0, 0);
    hitmarker_->SetSize(CrosshairSize, CrosshairSize);
    hitmarker_->SetColor(Color::WHITE);
    hitmarker_->SetVisible(false);
}

void DebugOverlay::SetCrosshairVisible(bool visible)
{
    crosshairVisible_ = visible;
    if (crosshair_)
        crosshair_->SetVisible(visible);
    if (hitmarker_)
        hitmarker_->SetVisible(visible && hitmarkerTimer_ > 0.0f);
}

void DebugOverlay::SetZoomed(bool zoomed)
{
    if (zoomed_ == zoomed)
        return;
    zoomed_ = zoomed;
    if (crosshair_)
        crosshair_->SetColor(zoomed_ ? Color(0.35f, 0.92f, 1.0f, 0.96f) : Color::WHITE);
}

void DebugOverlay::TriggerHitmarker(bool killed)
{
    hitmarkerTimer_ = HitmarkerDuration;
    hitmarkerKill_ = killed;
    if (hitmarker_)
    {
        const Color color = killed ? Color(1.0f, 0.22f, 0.18f, 1.0f) : Color(1.0f, 1.0f, 1.0f, 1.0f);
        hitmarker_->SetColor(color);
        hitmarker_->SetVisible(crosshairVisible_);
    }
}

void DebugOverlay::Update(float timeStep)
{
    if (hitmarkerTimer_ <= 0.0f)
        return;

    hitmarkerTimer_ = Max(0.0f, hitmarkerTimer_ - Max(timeStep, 0.0f));
    if (!hitmarker_)
        return;

    if (hitmarkerTimer_ <= 0.0f || !crosshairVisible_)
    {
        hitmarker_->SetVisible(false);
        return;
    }

    const float alpha = Clamp(hitmarkerTimer_ / HitmarkerDuration, 0.0f, 1.0f);
    const Color color = hitmarkerKill_
        ? Color(1.0f, 0.22f, 0.18f, alpha)
        : Color(1.0f, 1.0f, 1.0f, alpha);
    hitmarker_->SetColor(color);
    hitmarker_->SetVisible(true);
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
    output += Format("fps %.0f   %s   %s%s\n", fps, player.IsOnGround() ? "GROUND" : "AIR",
        player.IsSkiing() ? "SKIING" : (player.IsThrusting() ? "THRUSTING" : ""),
        zoomed_ ? "   [ZOOM 2.4x]" : "");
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

    output += Format("LMB fire   Q swap   E use   F repair   V/Shift zoom   B recall   SPACE ski   RMB jet   Z cam\n");

    text_->SetText(output);
}

void DebugOverlay::SetPerfVisible(bool visible)
{
    perfVisible_ = visible;
    if (perfPanel_)
        perfPanel_->SetVisible(visible);
}

void DebugOverlay::UpdatePerf(const PerfStats& stats, bool minimapVisible)
{
    if (!perfPanel_ || !perfText_)
        return;

    perfPanel_->SetPosition(minimapVisible ? -248 : -16, 14);
    if (!perfVisible_)
        return;

    ea::string output;
    output += Format("PERF [F3]   %5.1f fps\n", stats.fps_);
    output += Format("Frame %5.2f  p95 %5.2f  max %5.2f ms\n",
        stats.avgFrameMs_, stats.p95FrameMs_, stats.maxFrameMs_);
    output += Format("Phys  %5.2f  p95 %5.2f  max %5.2f ms\n",
        stats.avgPhysMs_, stats.p95PhysMs_, stats.maxPhysMs_);
    output += Format("Nodes %-5u  Enemies %u\n", stats.nodeCount_, stats.enemyCount_);
    output += Format("Proj  %-5u  Pickups %u", stats.projectileCount_, stats.pickupCount_);
    perfText_->SetText(output);
}

}
