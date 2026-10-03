#include "Ui/Menu.h"

#include <Urho3D/Input/Input.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/UI/BorderImage.h>
#include <Urho3D/UI/Button.h>
#include <Urho3D/UI/Font.h>
#include <Urho3D/UI/Text.h>
#include <Urho3D/UI/UI.h>
#include <Urho3D/UI/UIElement.h>
#include <Urho3D/UI/UIEvents.h>

namespace Nr
{

namespace
{

constexpr int PanelWidth = 460;
constexpr int Margin = 28;
constexpr int TitleHeight = 44;
constexpr int SubtitleHeight = 30;
constexpr int RowHeight = 46;
constexpr int RowStride = 54;
constexpr int FooterHeight = 30;

const Color DimColor(0.0f, 0.0f, 0.0f, 0.62f);
const Color PanelColor(0.10f, 0.12f, 0.16f, 0.97f);
const Color TextColor(0.92f, 0.94f, 0.98f);
const Color DimTextColor(0.62f, 0.68f, 0.76f);
const Color RowColor(0.18f, 0.22f, 0.28f);
const Color RowHoverColor(0.30f, 0.40f, 0.52f);
const Color RowDisabledColor(0.14f, 0.15f, 0.18f);

/// True when the pointer is over an element. Asked directly, the same way the station menu does it.
bool IsPointerOver(UIElement* element)
{
    if (!element)
        return false;

    auto* ui = element->GetSubsystem<UI>();
    return ui && element->IsInside(ui->GetUICursorPosition(), true);
}

}

Menu::Menu(Context* context)
    : Object(context)
{
}

void Menu::Start()
{
    if (panel_)
        return;

    auto* ui = GetSubsystem<UI>();
    auto* cache = GetSubsystem<ResourceCache>();
    if (!ui || !cache)
        return;

    font_ = cache->GetResource<Font>("Fonts/Anonymous Pro.ttf");
    if (!font_)
    {
        URHO3D_LOGERROR("The menu cannot draw itself without 'Fonts/Anonymous Pro.ttf'");
        return;
    }

    // A dim over the whole screen, so the menu reads as being in front of the game rather than part
    // of it. Sized on show, because the window can be resized. BorderImage, not UIElement: the base
    // element draws nothing at all, so a plain UIElement here would be an invisible menu.
    dim_ = ui->GetRoot()->CreateChild<BorderImage>();
    dim_->SetAlignment(HA_LEFT, VA_TOP);
    dim_->SetColor(DimColor);
    dim_->SetVisible(false);

    panel_ = ui->GetRoot()->CreateChild<BorderImage>();
    panel_->SetAlignment(HA_CENTER, VA_CENTER);
    panel_->SetColor(PanelColor);
    panel_->SetVisible(false);

    title_ = panel_->CreateChild<Text>();
    title_->SetFont(font_, 26);
    title_->SetAlignment(HA_CENTER, VA_TOP);
    title_->SetPosition(0, 20);
    title_->SetColor(TextColor);
    title_->SetTextEffect(TE_SHADOW);
    title_->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.9f));

    subtitle_ = panel_->CreateChild<Text>();
    subtitle_->SetFont(font_, 15);
    subtitle_->SetAlignment(HA_CENTER, VA_TOP);
    subtitle_->SetColor(DimTextColor);
}

void Menu::Show(const ea::string& title, const ea::string& subtitle, const ea::vector<Item>& items)
{
    items_ = items;
    open_ = true;

    if (!panel_)
        return;

    auto* ui = GetSubsystem<UI>();
    if (ui && dim_)
        dim_->SetSize(ui->GetRoot()->GetSize());

    Rebuild();

    title_->SetText(title);
    subtitle_->SetText(subtitle);
    subtitle_->SetPosition(0, 20 + TitleHeight);
    subtitle_->SetVisible(!subtitle.empty());

    dim_->SetVisible(true);
    panel_->SetVisible(true);
}

void Menu::Hide()
{
    open_ = false;
    if (dim_)
        dim_->SetVisible(false);
    if (panel_)
        panel_->SetVisible(false);
}

void Menu::Rebuild()
{
    if (!panel_ || !font_)
        return;

    // Rows are rebuilt from scratch every show: there are a handful of them and the alternative is
    // keeping a UI tree in step with a list.
    for (Button* button : buttons_)
    {
        if (button)
            button->Remove();
    }
    buttons_.clear();

    const int rowsTop = 20 + TitleHeight + SubtitleHeight + 8;
    const int panelHeight = rowsTop + (int)items_.size() * RowStride + FooterHeight;
    panel_->SetSize(PanelWidth, panelHeight);

    for (unsigned i = 0; i < items_.size(); ++i)
    {
        Button* button = panel_->CreateChild<Button>();
        button->SetPosition(Margin, rowsTop + (int)i * RowStride);
        button->SetSize(PanelWidth - 2 * Margin, RowHeight);
        button->SetColor(items_[i].enabled_ ? RowColor : RowDisabledColor);

        // Subscribed to this button alone: E_RELEASED is sent by every button on the screen. The
        // action is recorded rather than called: it is allowed to rebuild or close this screen, and
        // doing that from inside the handler of the button that is sending the event would be tearing
        // down the sender mid-send.
        button->SubscribeToEvent(button, E_RELEASED, [this, i](StringHash, VariantMap&)
        {
            if (i >= items_.size() || !items_[i].enabled_ || !items_[i].action_)
                return;

            pendingAction_ = items_[i].action_;
            pending_ = true;
        });

        auto* label = button->CreateChild<Text>();
        label->SetFont(font_, 19);
        label->SetAlignment(HA_CENTER, VA_CENTER);
        label->SetColor(items_[i].enabled_ ? TextColor : DimTextColor);
        label->SetText(items_[i].label_);

        buttons_.push_back(button);
    }
}

void Menu::Update()
{
    // A click from last frame, acted on now that the button's handler has returned.
    if (pending_)
    {
        pending_ = false;
        const auto action = pendingAction_;
        pendingAction_ = nullptr;
        if (action)
            action();
        return;
    }

    if (!open_)
        return;

    for (unsigned i = 0; i < buttons_.size() && i < items_.size(); ++i)
    {
        if (!buttons_[i])
            continue;

        if (!items_[i].enabled_)
            buttons_[i]->SetColor(RowDisabledColor);
        else
            buttons_[i]->SetColor(IsPointerOver(buttons_[i]) ? RowHoverColor : RowColor);
    }
}

}

