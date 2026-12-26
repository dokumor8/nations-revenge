#include "Ui/HudMessages.h"

#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/UI/Font.h>
#include <Urho3D/UI/Text.h>
#include <Urho3D/UI/UI.h>
#include <Urho3D/UI/UIElement.h>

namespace Nr
{

namespace
{

/// How many alert lines are shown at once. More than this and the stack starts covering the fight.
constexpr unsigned MaxLines = 6;

}

HudMessages::HudMessages(Context* context)
    : Object(context)
{
}

HudMessages::~HudMessages()
{
    if (alertPanel_)
        alertPanel_->Remove();
    if (prompt_)
        prompt_->Remove();
    if (banner_)
        banner_->Remove();
}

void HudMessages::Start()
{
    auto* cache = GetSubsystem<ResourceCache>();
    auto* ui = GetSubsystem<UI>();
    if (!ui || !cache)
        return;

    auto* font = cache->GetResource<Font>("Fonts/Anonymous Pro.ttf");

    // Alerts sit under the top of the screen, centred. The player is looking at the middle of the
    // world, so the top edge is where a line can be noticed without being looked at.
    alertPanel_ = ui->GetRoot()->CreateChild<UIElement>();
    alertPanel_->SetAlignment(HA_CENTER, VA_TOP);
    alertPanel_->SetPosition(0, 46);

    alertText_ = alertPanel_->CreateChild<Text>();
    alertText_->SetFont(font, 17);
    alertText_->SetTextAlignment(HA_CENTER);
    alertText_->SetColor(Color(1.0f, 0.86f, 0.55f));
    alertText_->SetTextEffect(TE_SHADOW);
    alertText_->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.85f));

    // The interaction prompt. Unlike an alert it is owned by whoever is looking at something, and
    // it lives at the bottom of the screen where the eyes are not.
    prompt_ = ui->GetRoot()->CreateChild<Text>();
    prompt_->SetFont(font, 18);
    prompt_->SetAlignment(HA_CENTER, VA_BOTTOM);
    prompt_->SetTextAlignment(HA_CENTER);
    prompt_->SetPosition(0, -64);
    prompt_->SetColor(Color(0.95f, 0.98f, 1.0f));
    prompt_->SetTextEffect(TE_SHADOW);
    prompt_->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.85f));
    prompt_->SetVisible(false);

    // The mission banner lives in the middle and only appears when the run is over.
    banner_ = ui->GetRoot()->CreateChild<Text>();
    banner_->SetFont(font, 40);
    banner_->SetAlignment(HA_CENTER, VA_CENTER);
    banner_->SetTextAlignment(HA_CENTER);
    banner_->SetColor(Color(1.0f, 0.95f, 0.85f));
    banner_->SetTextEffect(TE_SHADOW);
    banner_->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.9f));
    banner_->SetVisible(false);
}

void HudMessages::Add(const ea::string& text, float seconds)
{
    if (text.empty())
        return;

    Entry entry;
    entry.text_ = text;
    entry.remaining_ = Max(seconds, 0.5f);
    entries_.push_back(entry);

    // Oldest first: the newest alert is the one that matters.
    while (entries_.size() > MaxLines)
        entries_.erase(entries_.begin());

    Rebuild();
}

void HudMessages::SetPrompt(const ea::string& text)
{
    if (!prompt_ || text == promptText_)
        return;

    promptText_ = text;
    prompt_->SetText(text);
    prompt_->SetVisible(!text.empty());
}

void HudMessages::SetBanner(const ea::string& text)
{
    if (!banner_)
        return;

    banner_->SetText(text);
    banner_->SetVisible(!text.empty());
}

void HudMessages::Update(float timeStep)
{
    if (entries_.empty())
        return;

    bool changed = false;
    for (Entry& entry : entries_)
    {
        entry.remaining_ -= timeStep;
        if (entry.remaining_ <= 0.0f)
            changed = true;
    }

    if (!changed)
        return;

    ea::vector<Entry> living;
    for (const Entry& entry : entries_)
    {
        if (entry.remaining_ > 0.0f)
            living.push_back(entry);
    }
    entries_ = ea::move(living);
    Rebuild();
}

void HudMessages::Rebuild()
{
    if (!alertText_)
        return;

    ea::string text;
    for (const Entry& entry : entries_)
    {
        if (!text.empty())
            text += "\n";
        text += entry.text_;
    }
    alertText_->SetText(text);
}

}

