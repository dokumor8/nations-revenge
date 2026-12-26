#include "Ui/StationMenu.h"

#include <cstdarg>
#include <cstdio>

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Input/Input.h>
#include <Urho3D/Input/InputConstants.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/Color.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/UI/BorderImage.h>
#include <Urho3D/UI/Button.h>
#include <Urho3D/UI/Font.h>
#include <Urho3D/UI/Text.h>
#include <Urho3D/UI/UI.h>
#include <Urho3D/UI/UIElement.h>
#include <Urho3D/UI/UIEvents.h>

#include "Combat/Health.h"

namespace Nr
{

namespace
{

/// printf-style formatting into an ea::string. Local on purpose: this screen is self-contained and
/// does not lean on the debug overlay's formatter.
ea::string FormatText(const char* format, ...)
{
    char buffer[512];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(buffer, sizeof(buffer), format, arguments);
    va_end(arguments);
    return ea::string(buffer);
}

// Layout, in UI pixels. Fixed rather than responsive: the game has one window size and one font, and
// a menu that reflows is a menu that moves under the player's hand.
const int PanelWidth = 800;
const int Margin = 28;
const int RowHeight = 32;
const int RowGap = 6;
const int RowStride = RowHeight + RowGap;
const int TitleY = 20;
const int StationY = 50;
const int StatsY = 80;
const int SlotsY = 108;
// The slot block is THREE lines: primary, secondary, and what is being carried now. It used to be
// two, and the header below it was a hard-coded offset that kept the old assumption - so adding the
// third line put the header inside the block and the first weapon row on top of the header. Nothing
// but looking at the screen would have caught it, so the layout is now derived rather than guessed.
//
// Note that Text::SetRowSpacing is a MULTIPLIER on the line height, not a pixel gap: the 2.0 that
// used to be set here doubled every line and is most of why the block was twice as tall as the
// constants assumed.
const int SlotBlockLines = 3;
const int SlotLineHeight = 22;
const int SlotBlockBottom = SlotsY + SlotBlockLines * SlotLineHeight;
const int ListHeaderY = SlotBlockBottom + 14;
const int RowsTop = ListHeaderY + 28;
const int ConfirmWidth = 300;
const int ConfirmHeight = 34;

// The palette. Two accents only: blue is the primary, green the secondary, and nothing else on the
// screen is coloured, so "which is which" survives a glance.
const Color PanelColor(0.05f, 0.06f, 0.09f, 0.88f);
const Color RowColor(0.13f, 0.15f, 0.20f, 0.85f);
const Color RowHoverColor(0.30f, 0.36f, 0.48f, 0.55f);
const Color RowCursorColor(0.22f, 0.26f, 0.34f, 0.90f);
const Color PrimaryColor(0.16f, 0.38f, 0.74f, 0.95f);
const Color SecondaryColor(0.14f, 0.50f, 0.34f, 0.95f);
const Color ConfirmColor(0.17f, 0.42f, 0.30f, 0.95f);
const Color ConfirmDisabledColor(0.16f, 0.17f, 0.20f, 0.85f);
const Color TextColor(0.90f, 0.94f, 1.0f);
const Color DimTextColor(0.60f, 0.66f, 0.75f);
const Color OfflineColor(0.90f, 0.58f, 0.32f);

/// True when the pointer is over an element.
///
/// Asked directly rather than through the engine's hover bookkeeping: a plain Button has no hover
/// state of its own to draw with — its hover styling is a texture offset — and highlighting the row
/// under the cursor is this menu's business anyway.
bool IsPointerOver(UIElement* element)
{
    if (!element)
        return false;

    auto* ui = element->GetSubsystem<UI>();
    return ui && element->IsInside(ui->GetUICursorPosition(), true);
}

/// A ten-cell health bar, the same one the debug overlay uses: read at a glance, while moving.
ea::string Bar(float fraction)
{
    const int filled = Clamp(static_cast<int>(fraction * 10.0f + 0.5f), 0, 10);

    ea::string bar;
    for (int i = 0; i < 10; ++i)
        bar += i < filled ? "#" : "-";
    return bar;
}

const char* ArmorName(ArmorClass armor)
{
    // Straight out of the armour table, so the menu cannot disagree with what is actually worn.
    return Loadout::GetArmorStats(armor).name_.c_str();
}

}

StationMenu::StationMenu(Context* context)
    : Object(context)
{
    // Read here rather than when the screen is built: the roster is plain data with no engine
    // dependency, and a headless run has to have exactly the same menu as a windowed one, minus the
    // screen.
    roster_ = Loadout::GetAllWeapons();
}

void StationMenu::Start()
{
    // Idempotent: it is called once early (so the panel exists before anything can open the menu)
    // and once when the HUD is built, for the case where there was no UI subsystem the first time.
    if (panel_)
        return;

    // Only the screen needs a UI subsystem; everything below this line draws.
    auto* ui = GetSubsystem<UI>();
    if (!ui)
        return;

    auto* cache = GetSubsystem<ResourceCache>();
    Font* font = cache ? cache->GetResource<Font>("Fonts/Anonymous Pro.ttf") : nullptr;
    if (!font)
    {
        URHO3D_LOGERROR("The station menu cannot draw itself without 'Fonts/Anonymous Pro.ttf'");
        return;
    }

    CreateUi(font);
}

void StationMenu::CreateUi(Font* font)
{
    auto* ui = GetSubsystem<UI>();
    if (!ui || !font)
        return;

    const int rows = static_cast<int>(roster_.size());
    const int rowsBottom = RowsTop + rows * RowStride;
    const int statusY = rowsBottom + 8;
    const int confirmY = statusY + 30;
    const int helpY = confirmY + ConfirmHeight + 14;
    const int panelHeight = helpY + 24;

    // The prompt lives outside the panel: it has to be readable while walking towards a station, and
    // low enough on the screen that it never covers what is being aimed at.
    tooltip_ = ui->GetRoot()->CreateChild<Text>();
    tooltip_->SetFont(font, 16);
    tooltip_->SetAlignment(HA_CENTER, VA_CENTER);
    tooltip_->SetPosition(0, 120);
    tooltip_->SetColor(TextColor);
    tooltip_->SetTextEffect(TE_SHADOW);
    tooltip_->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.85f));
    tooltip_->SetVisible(false);

    panel_ = ui->GetRoot()->CreateChild<BorderImage>();
    panel_->SetAlignment(HA_CENTER, VA_CENTER);
    panel_->SetSize(PanelWidth, panelHeight);
    panel_->SetColor(PanelColor);
    panel_->SetVisible(false);

    title_ = panel_->CreateChild<Text>();
    title_->SetFont(font, 20);
    title_->SetPosition(Margin, TitleY);
    title_->SetColor(TextColor);
    title_->SetText("LOADOUT STATION");

    stationLabel_ = panel_->CreateChild<Text>();
    stationLabel_->SetFont(font, 14);
    stationLabel_->SetPosition(Margin, StationY);
    stationLabel_->SetColor(DimTextColor);

    stats_ = panel_->CreateChild<Text>();
    stats_->SetFont(font, 15);
    stats_->SetPosition(Margin, StatsY);
    stats_->SetColor(TextColor);
    stats_->SetTextEffect(TE_SHADOW);
    stats_->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.8f));

    // The two slots are shown above the list, apart from it: what the player has chosen and what they
    // are choosing from are different questions.
    slots_ = panel_->CreateChild<Text>();
    slots_->SetFont(font, 15);
    slots_->SetPosition(Margin, SlotsY);
    slots_->SetColor(TextColor);
    slots_->SetTextEffect(TE_SHADOW);
    slots_->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.8f));
    // Left at the default spacing: this is a multiplier, and anything above 1 inflates the block.
    slots_->SetRowSpacing(1.0f);

    listHeader_ = panel_->CreateChild<Text>();
    listHeader_->SetFont(font, 14);
    listHeader_->SetPosition(Margin, ListHeaderY);
    listHeader_->SetColor(DimTextColor);

    rows_.clear();
    int y = RowsTop;
    for (unsigned i = 0; i < roster_.size(); ++i)
    {
        WeaponRow row;

        Button* button = panel_->CreateChild<Button>();
        button->SetPosition(Margin, y);
        button->SetSize(PanelWidth - 2 * Margin, RowHeight);
        button->SetColor(RowColor);
        // Subscribed to this button alone: E_RELEASED is sent by every button on the screen, and a
        // row that reacted to the confirm button's click would be a bug the player finds immediately.
        button->SubscribeToEvent(button, E_RELEASED, [this, i](StringHash, VariantMap&)
        {
            cursor_ = static_cast<int>(i);
            Toggle(cursor_);
            Redraw();
        });
        row.button_ = button;

        Text* label = button->CreateChild<Text>();
        label->SetFont(font, 15);
        label->SetPosition(12, 6);
        label->SetColor(TextColor);
        label->SetTextEffect(TE_SHADOW);
        label->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.8f));
        row.label_ = label;

        rows_.push_back(row);
        y += RowStride;
    }

    status_ = panel_->CreateChild<Text>();
    status_->SetFont(font, 14);
    status_->SetPosition(Margin, statusY);
    status_->SetColor(TextColor);

    // A Button, not a plain strip: Button is what turns a click into an event, and confirming has to
    // be reachable with the mouse like every other control on the screen.
    Button* confirm = panel_->CreateChild<Button>();
    confirm->SetPosition(Margin, confirmY);
    confirm->SetSize(ConfirmWidth, ConfirmHeight);
    confirm->SetColor(ConfirmDisabledColor);
    confirm->SubscribeToEvent(confirm, E_RELEASED, [this](StringHash, VariantMap&)
    {
        Confirm();
        Redraw();
    });
    confirmButton_ = confirm;

    confirmLabel_ = confirmButton_->CreateChild<Text>();
    confirmLabel_->SetFont(font, 15);
    confirmLabel_->SetPosition(12, 7);
    confirmLabel_->SetColor(TextColor);
    confirmLabel_->SetTextEffect(TE_SHADOW);
    confirmLabel_->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.8f));

    help_ = panel_->CreateChild<Text>();
    help_->SetFont(font, 13);
    help_->SetPosition(Margin, helpY);
    help_->SetColor(DimTextColor);
    help_->SetText("Click a weapon, or move with the arrows and toggle with SPACE"
        "       ENTER or E confirms       ESC leaves without changing anything");
}

void StationMenu::Close()
{
    open_ = false;
    hasResult_ = false;
    hasPrompt_ = false;
    waitingForUseRelease_ = false;
    notice_.clear();
    holder_ = nullptr;
    health_ = nullptr;
    UpdateMessage();

    if (panel_)
        panel_->SetVisible(false);
    if (tooltip_)
        tooltip_->SetVisible(false);
}

bool StationMenu::Open(const StationCandidate& station, const WeaponHolder* holder, ArmorClass armor)
{
    // A locked station is a prompt, not a screen: there is nothing to choose at one.
    if (station.locked_)
        return false;

    // Two weapons is the whole rule. A roster that cannot fill both slots would leave the player
    // staring at a screen they can never confirm, so it is refused loudly instead.
    if (roster_.size() < 2u)
    {
        URHO3D_LOGERROR("The weapon roster holds {} weapons; a station needs at least two",
            static_cast<unsigned>(roster_.size()));
        return false;
    }

    open_ = true;
    hasResult_ = false;
    notice_.clear();
    hasPrompt_ = false;

    // The use key is down right now: it is what opened this menu. A desktop repeats a held key, and a
    // repeat of that press must not be read as a confirm — E means confirm again only once let go.
    auto* input = GetSubsystem<Input>();
    waitingForUseRelease_ = input && input->GetKeyDown(KEY_E);

    // The prompt has done its job; leaving it up behind the panel would just be noise.
    if (tooltip_)
        tooltip_->SetVisible(false);
    stationName_ = station.name_;
    armor_ = armor;
    holder_ = holder;
    health_ = nullptr;
    selection_.clear();
    cursor_ = 0;

    // Start from what the player is already carrying, so that keeping a loadout is a confirm rather
    // than a re-pick, and so that the screen shows where the choice is coming from.
    if (holder)
    {
        for (unsigned slot = 0; slot < 2; ++slot)
        {
            const Weapon* weapon = holder->GetWeapon(slot);
            if (!weapon)
                continue;

            const int index = FindWeapon(weapon->GetName());
            if (index >= 0)
            {
                AddToSelection(index);
                cursor_ = index;
            }
        }
    }

    if (panel_)
        panel_->SetVisible(true);

    Redraw();
    return true;
}

void StationMenu::Refresh(const WeaponHolder* holder, const Health* health, ArmorClass armor)
{
    if (!open_)
        return;

    holder_ = holder;
    health_ = health;
    armor_ = armor;

    if (waitingForUseRelease_)
    {
        auto* input = GetSubsystem<Input>();
        if (!input || !input->GetKeyDown(KEY_E))
            waitingForUseRelease_ = false;
    }

    Redraw();
}

bool StationMenu::AddToSelection(int index)
{
    if (index < 0 || index >= static_cast<int>(roster_.size()))
        return false;

    if (selection_.size() >= 2u)
        return false;

    // Already picked, in either slot: clicking it again is a no-op rather than a second slot.
    if (IsSelected(index))
        return false;

    selection_.push_back(index);
    return true;
}

bool StationMenu::Select(int index)
{
    if (index < 0 || index >= static_cast<int>(roster_.size()))
        return false;

    if (AddToSelection(index))
    {
        notice_.clear();
        UpdateMessage();
        return true;
    }

    // A refusal the player cannot read is a refusal they will repeat, so each one says which rule it
    // ran into.
    notice_ = IsSelected(index)
        ? FormatText("%s is already one of your two.", RowName(static_cast<unsigned>(index)).c_str())
        : FormatText("%s would be a third weapon: you carry two. Deselect one first.",
            RowName(static_cast<unsigned>(index)).c_str());
    UpdateMessage();
    return false;
}

bool StationMenu::IsSelected(int index) const
{
    for (int selected : selection_)
    {
        if (selected == index)
            return true;
    }

    return false;
}

bool StationMenu::Deselect(int index)
{
    for (auto i = selection_.begin(); i != selection_.end(); ++i)
    {
        if (*i != index)
            continue;

        selection_.erase(i);
        notice_.clear();
        UpdateMessage();
        return true;
    }

    return false;
}

bool StationMenu::Toggle(int index)
{
    if (index < 0 || index >= static_cast<int>(roster_.size()))
        return false;

    // Clicking a selected row takes it out, which is the only way back from a full pair.
    return IsSelected(index) ? Deselect(index) : Select(index);
}

bool StationMenu::Confirm()
{
    if (!open_)
        return false;

    if (!CanConfirm())
    {
        // Left open on purpose: the player is one click away from being able to confirm, and the
        // message line is already telling them which way.
        notice_ = selection_.size() == 1u
            ? "One more weapon: a loadout is a primary and a secondary, no more and no fewer."
            : "Pick two weapons first: a loadout is a primary and a secondary.";
        UpdateMessage();
        return false;
    }

    hasResult_ = true;
    open_ = false;

    if (panel_)
        panel_->SetVisible(false);

    return true;
}

bool StationMenu::TakeResult(Loadout& result)
{
    if (!hasResult_)
        return false;

    hasResult_ = false;

    if (!BuildLoadout(result))
        return false;

    // The choice is spent: a second station starts from scratch rather than from a stale selection.
    selection_.clear();
    holder_ = nullptr;
    health_ = nullptr;
    notice_.clear();
    UpdateMessage();
    return true;
}

bool StationMenu::BuildLoadout(Loadout& result) const
{
    if (!CanConfirm())
        return false;

    // Armour is carried, not chosen: it is not switchable yet, so the station keeps the class the
    // player walked in with. The pack is left at its default for the same reason.
    result.armor_ = armor_;
    result.primary_ = roster_[selection_[0]];
    result.secondary_ = roster_[selection_[1]];
    return true;
}

int StationMenu::FindWeapon(const ea::string& name) const
{
    for (unsigned i = 0; i < roster_.size(); ++i)
    {
        if (roster_[i].name_ == name)
            return static_cast<int>(i);
    }

    return -1;
}

const ea::string& StationMenu::RowName(unsigned index) const
{
    static const ea::string unknown("weapon");
    return index < roster_.size() ? roster_[index].name_ : unknown;
}

int StationMenu::GetPrimaryIndex() const
{
    return selection_.empty() ? -1 : selection_[0];
}

int StationMenu::GetSecondaryIndex() const
{
    return selection_.size() < 2u ? -1 : selection_[1];
}

bool StationMenu::HandleKeyDown(int key)
{
    if (!open_)
        return false;

    switch (key)
    {
    case KEY_ESCAPE:
        Close();
        return true;

    case KEY_RETURN:
    case KEY_KP_ENTER:
        Confirm();
        Redraw();
        return true;

    case KEY_E:
        // Still holding the key that opened the menu: this is either that press arriving late or the
        // desktop repeating it, and neither of them is a confirm.
        if (!waitingForUseRelease_)
        {
            Confirm();
            Redraw();
        }
        return true;

    case KEY_UP:
        if (!roster_.empty())
            cursor_ = (cursor_ + static_cast<int>(roster_.size()) - 1) % static_cast<int>(roster_.size());
        Redraw();
        return true;

    case KEY_DOWN:
        if (!roster_.empty())
            cursor_ = (cursor_ + 1) % static_cast<int>(roster_.size());
        Redraw();
        return true;

    case KEY_SPACE:
        Toggle(cursor_);
        Redraw();
        return true;

    default:
        break;
    }

    // Number keys are the shortcut when the player does not want to touch the mouse at all. The digit
    // keys are contiguous, which is what makes a range test honest here.
    if (key >= KEY_1 && key <= KEY_9)
    {
        const int index = static_cast<int>(key - KEY_1);
        if (index < static_cast<int>(roster_.size()))
        {
            cursor_ = index;
            Toggle(index);
            Redraw();
            return true;
        }
    }

    return false;
}

const StationCandidate* StationMenu::RefreshPrompt(const ea::vector<StationCandidate>& candidates,
    const Vector3& eyePosition, const Vector3& viewDirection)
{
    hasPrompt_ = false;

    // Nothing is offered while the menu is up: the prompt is what opens it, and two prompts for the
    // same action on one screen is one too many.
    const float viewLengthSquared = viewDirection.LengthSquared();
    if (!open_ && viewLengthSquared > 0.0001f)
    {
        const Vector3 view = viewDirection / Sqrt(viewLengthSquared);
        const float minimumDot = Cos(StationViewConeDegrees);

        const StationCandidate* offline = nullptr;
        float offlineDistance = 0.0f;
        float nearestDistance = 0.0f;

        for (const StationCandidate& candidate : candidates)
        {
            if (!candidate.node_)
                continue;

            // Aimed at the post rather than at the pad: the pad is underfoot, and a station the player
            // is standing on would then be behind them.
            const Vector3 aim = candidate.node_->GetWorldPosition() + Vector3(0.0f, StationAimHeight, 0.0f);
            const Vector3 toStation = aim - eyePosition;
            const float distance = toStation.Length();

            // Standing on the station counts as facing it, whatever the crosshair is doing.
            const bool facing = distance < 0.001f || toStation.DotProduct(view) / distance >= minimumDot;
            if (!facing)
                continue;

            if (candidate.locked_)
            {
                // Kept, but only as the answer of last resort: a locked station is the one thing on the
                // screen that has to say so, which is how a milestone reads as "come back later".
                if (!offline || distance < offlineDistance)
                {
                    offline = &candidate;
                    offlineDistance = distance;
                }
                continue;
            }

            if (!hasPrompt_ || distance < nearestDistance)
            {
                prompted_ = candidate;
                nearestDistance = distance;
                hasPrompt_ = true;
            }
        }

        // The nearest station the player can actually use wins. The offline one is only offered when
        // it is the only thing they are facing.
        if (!hasPrompt_ && offline)
        {
            prompted_ = *offline;
            hasPrompt_ = true;
        }
    }

    if (tooltip_)
    {
        if (hasPrompt_)
        {
            tooltip_->SetText(prompted_.locked_ ? "[LOCKED] Station offline" : "[E] Use station");
            tooltip_->SetColor(prompted_.locked_ ? OfflineColor : TextColor);
        }
        tooltip_->SetVisible(hasPrompt_);
    }

    return hasPrompt_ ? &prompted_ : nullptr;
}

ea::string StationMenu::RowText(unsigned index) const
{
    const bool primary = GetPrimaryIndex() == static_cast<int>(index);
    const bool secondary = GetSecondaryIndex() == static_cast<int>(index);

    const char* mark = primary ? "[1]" : (secondary ? "[2]" : "[ ]");
    const char* role = primary ? "   PRIMARY" : (secondary ? "   SECONDARY" : "");
    return FormatText("%s  %s%s", mark, RowName(index).c_str(), role);
}

void StationMenu::UpdateMessage()
{
    message_ = StatusText();
}

ea::string StationMenu::StatusText() const
{
    if (!notice_.empty())
        return notice_;

    switch (selection_.size())
    {
    case 0u:
        return "Pick two weapons. The first you pick is your primary, the second your secondary.";

    case 1u:
        return FormatText("Primary: %s.   Pick one more to be able to confirm.",
            RowName(static_cast<unsigned>(selection_[0])).c_str());

    default:
        return FormatText("Ready: %s primary, %s secondary.   ENTER or E to take this loadout.",
            RowName(static_cast<unsigned>(selection_[0])).c_str(),
            RowName(static_cast<unsigned>(selection_[1])).c_str());
    }
}

void StationMenu::Redraw()
{
    // The message is state rather than a drawing product, and it is kept current even when there is
    // nothing to draw on: that is what lets the state machine be exercised in a headless run.
    UpdateMessage();

    if (!panel_)
        return;

    if (stationLabel_)
        stationLabel_->SetText(FormatText("Station %s", stationName_.c_str()));

    // Armour and health come from the same table and the same component the rest of the game reads,
    // so the menu cannot show a number that is not real. Health is refilled by taking a station, which
    // is worth saying out loud.
    if (stats_)
    {
        const float current = health_ ? health_->GetCurrent() : 0.0f;
        const float maximum = health_ ? health_->GetMax() : 0.0f;
        stats_->SetText(FormatText("ARMOUR  %-7s (max hp %.0f)      HEALTH  %.0f / %.0f  %s",
            ArmorName(armor_), Loadout::GetArmorStats(armor_).maxHealth_, current, maximum,
            Bar(maximum > 0.0f ? current / maximum : 0.0f).c_str()));
    }

    if (slots_)
    {
        auto slotName = [this](int index) -> ea::string
        {
            return index < 0 ? ea::string("-- nothing chosen --") : RowName(static_cast<unsigned>(index));
        };

        ea::string carried("empty");
        if (holder_)
        {
            const Weapon* primary = holder_->GetWeapon(0);
            const Weapon* secondary = holder_->GetWeapon(1);
            if (primary && secondary)
                carried = FormatText("%s / %s", primary->GetName().c_str(), secondary->GetName().c_str());
            else if (primary)
                carried = primary->GetName();
            else if (secondary)
                carried = secondary->GetName();
        }

        slots_->SetText(FormatText("PRIMARY    %s\nSECONDARY  %s\ncarrying now: %s",
            slotName(GetPrimaryIndex()).c_str(), slotName(GetSecondaryIndex()).c_str(), carried.c_str()));
    }

    if (listHeader_)
        listHeader_->SetText(FormatText("WEAPONS  (%u in the game)", static_cast<unsigned>(roster_.size())));

    for (unsigned i = 0; i < rows_.size(); ++i)
    {
        WeaponRow& row = rows_[i];
        const bool primary = GetPrimaryIndex() == static_cast<int>(i);
        const bool secondary = GetSecondaryIndex() == static_cast<int>(i);
        const bool onCursor = cursor_ == static_cast<int>(i);

        if (row.button_)
        {
            Color color = onCursor ? RowCursorColor : RowColor;
            if (IsPointerOver(row.button_))
                color = RowHoverColor;
            if (primary)
                color = PrimaryColor;
            else if (secondary)
                color = SecondaryColor;
            row.button_->SetColor(color);
        }

        if (row.label_)
        {
            row.label_->SetText(RowText(i));
            row.label_->SetColor(primary || secondary ? Color::WHITE : TextColor);
        }
    }

    if (status_)
    {
        status_->SetText(message_);
        status_->SetColor(notice_.empty() ? TextColor : OfflineColor);
    }

    if (confirmButton_)
    {
        // Unavailable rather than hidden: the button staying put is what tells the player that there
        // is something left to do, and the label says what.
        const bool ready = CanConfirm();
        confirmButton_->SetEnabled(ready);
        confirmButton_->SetColor(!ready ? ConfirmDisabledColor
            : (IsPointerOver(confirmButton_) ? RowHoverColor : ConfirmColor));

        if (confirmLabel_)
        {
            confirmLabel_->SetColor(ready ? Color::WHITE : DimTextColor);
            confirmLabel_->SetText(ready
                ? ea::string("CONFIRM LOADOUT    (ENTER / E)")
                : FormatText("CONFIRM UNAVAILABLE  (%u of 2 chosen)", static_cast<unsigned>(selection_.size())));
        }
    }
}

}
