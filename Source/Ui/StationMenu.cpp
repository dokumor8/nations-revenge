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

ea::string FormatText(const char* format, ...)
{
    char buffer[512];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(buffer, sizeof(buffer), format, arguments);
    va_end(arguments);
    return ea::string(buffer);
}

// Layout, in UI pixels.
const int PanelWidth = 920;
const int Margin = 28;
const int TitleY = 18;
const int StationY = 46;
const int StatsY = 72;
const int ArmorHeaderY = 98;
const int ArmorButtonsY = 118;
const int ArmorButtonHeight = 54;
const int ArmorButtonGap = 12;
const int ArmorButtonWidth = (PanelWidth - 2 * Margin - 2 * ArmorButtonGap) / 3;
const int SlotsY = ArmorButtonsY + ArmorButtonHeight + 12;
const int SlotBlockLines = 3;
const int SlotLineHeight = 20;
const int SlotBlockBottom = SlotsY + SlotBlockLines * SlotLineHeight;
const int ListHeaderY = SlotBlockBottom + 10;
const int RowsTop = ListHeaderY + 24;
const int RowHeight = 30;
const int RowGap = 5;
const int RowStride = RowHeight + RowGap;
const int ConfirmWidth = 300;
const int ConfirmHeight = 34;

// Palette.
const Color PanelColor(0.05f, 0.06f, 0.09f, 0.88f);
const Color RowColor(0.13f, 0.15f, 0.20f, 0.85f);
const Color RowHoverColor(0.30f, 0.36f, 0.48f, 0.55f);
const Color RowCursorColor(0.22f, 0.26f, 0.34f, 0.90f);
const Color RowLockedColor(0.08f, 0.09f, 0.12f, 0.65f);
const Color PrimaryColor(0.16f, 0.38f, 0.74f, 0.95f);
const Color SecondaryColor(0.14f, 0.50f, 0.34f, 0.95f);
const Color ArmorActiveColor(0.20f, 0.44f, 0.62f, 0.95f);
const Color ConfirmColor(0.17f, 0.42f, 0.30f, 0.95f);
const Color ConfirmDisabledColor(0.16f, 0.17f, 0.20f, 0.85f);
const Color TextColor(0.90f, 0.94f, 1.0f);
const Color DimTextColor(0.60f, 0.66f, 0.75f);
const Color LockedTextColor(0.45f, 0.49f, 0.56f);
const Color OfflineColor(0.90f, 0.58f, 0.32f);

bool IsPointerOver(UIElement* element)
{
    if (!element)
        return false;

    auto* ui = element->GetSubsystem<UI>();
    return ui && element->IsInside(ui->GetUICursorPosition(), true);
}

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
    return Loadout::GetArmorStats(armor).name_.c_str();
}

const char* ArmorKeyTag(ArmorClass armor)
{
    switch (armor)
    {
    case ArmorClass::Pathfinder:
        return "[L] PATHFINDER";
    case ArmorClass::Assault:
        return "[M] ASSAULT";
    case ArmorClass::Engineer:
        return "[H] ENGINEER";
    }
    return "[M] ASSAULT";
}

}

StationMenu::StationMenu(Context* context)
    : Object(context)
{
    roster_ = Loadout::GetAllWeapons();
}

void StationMenu::Start()
{
    if (panel_)
        return;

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

void StationMenu::SetWeaponUnlockChecker(ea::function<bool(const ea::string&)> checker)
{
    unlockChecker_ = ea::move(checker);
    if (open_)
        Redraw();
}

void StationMenu::CreateUi(Font* font)
{
    auto* ui = GetSubsystem<UI>();
    if (!ui || !font)
        return;

    const int rows = static_cast<int>(roster_.size());
    const int rowsBottom = RowsTop + rows * RowStride;
    const int statusY = rowsBottom + 8;
    const int confirmY = statusY + 32;
    const int helpY = confirmY + ConfirmHeight + 12;
    const int panelHeight = helpY + 40;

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
    stats_->SetFont(font, 14);
    stats_->SetPosition(Margin, StatsY);
    stats_->SetColor(TextColor);
    stats_->SetTextEffect(TE_SHADOW);
    stats_->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.8f));

    armorHeader_ = panel_->CreateChild<Text>();
    armorHeader_->SetFont(font, 13);
    armorHeader_->SetPosition(Margin, ArmorHeaderY);
    armorHeader_->SetColor(DimTextColor);
    armorHeader_->SetText("ARMOUR CLASS   ([L/M/H] or [A] cycle)");

    const ArmorClass armorOrder[3] = { ArmorClass::Pathfinder, ArmorClass::Assault, ArmorClass::Engineer };
    for (int i = 0; i < 3; ++i)
    {
        const ArmorClass cls = armorOrder[i];
        ArmorButton& ab = armorButtons_[i];
        ab.armor_ = cls;

        Button* button = panel_->CreateChild<Button>();
        button->SetPosition(Margin + i * (ArmorButtonWidth + ArmorButtonGap), ArmorButtonsY);
        button->SetSize(ArmorButtonWidth, ArmorButtonHeight);
        button->SetColor(RowColor);
        button->SubscribeToEvent(button, E_RELEASED, [this, cls](StringHash, VariantMap&)
        {
            SetArmor(cls);
            Redraw();
        });
        ab.button_ = button;

        Text* label = button->CreateChild<Text>();
        label->SetFont(font, 11);
        label->SetPosition(8, 5);
        label->SetColor(TextColor);
        label->SetRowSpacing(1.05f);
        label->SetTextEffect(TE_SHADOW);
        label->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.8f));
        ab.label_ = label;
    }

    slots_ = panel_->CreateChild<Text>();
    slots_->SetFont(font, 14);
    slots_->SetPosition(Margin, SlotsY);
    slots_->SetColor(TextColor);
    slots_->SetTextEffect(TE_SHADOW);
    slots_->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.8f));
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
    status_->SetWidth(PanelWidth - 2 * Margin);
    status_->SetWordwrap(true);
    status_->SetColor(TextColor);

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
    help_->SetFont(font, 12);
    help_->SetPosition(Margin, helpY);
    help_->SetColor(DimTextColor);
    help_->SetRowSpacing(1.15f);
    help_->SetText(
        "Click / [1-9] / Arrows+SPACE: toggle weapon    [L/M/H] or [A]: switch armour\n"
        "ENTER or E: confirm loadout    ESC: cancel");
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
    if (station.locked_)
        return false;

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

    auto* input = GetSubsystem<Input>();
    waitingForUseRelease_ = input && input->GetKeyDown(KEY_E);

    if (tooltip_)
        tooltip_->SetVisible(false);
    stationName_ = station.name_;
    armor_ = armor;
    holder_ = holder;
    health_ = nullptr;
    selection_.clear();
    cursor_ = 0;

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

void StationMenu::Refresh(const WeaponHolder* holder, const Health* health, ArmorClass /*armor*/)
{
    if (!open_)
        return;

    // Live health/weapons refresh; intentionally keep the player's in-menu armor_ choice intact.
    holder_ = holder;
    health_ = health;

    if (waitingForUseRelease_)
    {
        auto* input = GetSubsystem<Input>();
        if (!input || !input->GetKeyDown(KEY_E))
            waitingForUseRelease_ = false;
    }

    Redraw();
}

void StationMenu::SetArmor(ArmorClass armor)
{
    armor_ = armor;
    notice_.clear();
    UpdateMessage();
}

void StationMenu::CycleArmor()
{
    switch (armor_)
    {
    case ArmorClass::Pathfinder:
        SetArmor(ArmorClass::Assault);
        break;
    case ArmorClass::Assault:
        SetArmor(ArmorClass::Engineer);
        break;
    case ArmorClass::Engineer:
        SetArmor(ArmorClass::Pathfinder);
        break;
    }
}

bool StationMenu::IsWeaponUnlocked(int index) const
{
    if (index < 0 || index >= static_cast<int>(roster_.size()))
        return false;
    if (!unlockChecker_)
        return true;
    return unlockChecker_(roster_[index].name_);
}

bool StationMenu::AddToSelection(int index)
{
    if (index < 0 || index >= static_cast<int>(roster_.size()))
        return false;

    if (!IsWeaponUnlocked(index))
        return false;

    if (selection_.size() >= 2u)
        return false;

    if (IsSelected(index))
        return false;

    selection_.push_back(index);
    return true;
}

bool StationMenu::Select(int index)
{
    if (index < 0 || index >= static_cast<int>(roster_.size()))
        return false;

    if (!IsWeaponUnlocked(index))
    {
        notice_ = FormatText("%s is LOCKED — raid a Weapons Vault outpost to unlock.",
            RowName(static_cast<unsigned>(index)).c_str());
        UpdateMessage();
        return false;
    }

    if (AddToSelection(index))
    {
        notice_.clear();
        UpdateMessage();
        return true;
    }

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

    return IsSelected(index) ? Deselect(index) : Select(index);
}

bool StationMenu::Confirm()
{
    if (!open_)
        return false;

    if (!CanConfirm())
    {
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
        if (!waitingForUseRelease_)
        {
            Confirm();
            Redraw();
        }
        return true;

    case KEY_L:
        SetArmor(ArmorClass::Pathfinder);
        Redraw();
        return true;

    case KEY_M:
        SetArmor(ArmorClass::Assault);
        Redraw();
        return true;

    case KEY_H:
        SetArmor(ArmorClass::Engineer);
        Redraw();
        return true;

    case KEY_A:
        CycleArmor();
        Redraw();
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

            const Vector3 aim = candidate.node_->GetWorldPosition() + Vector3(0.0f, StationAimHeight, 0.0f);
            const Vector3 toStation = aim - eyePosition;
            const float distance = toStation.Length();

            const bool facing = distance < 0.001f || toStation.DotProduct(view) / distance >= minimumDot;
            if (!facing)
                continue;

            if (candidate.locked_)
            {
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
    if (!IsWeaponUnlocked(static_cast<int>(index)))
        return FormatText("[LOCKED]  %s", RowName(index).c_str());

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
        return FormatText("Ready: %s | %s + %s   (ENTER / E to confirm)",
            ArmorName(armor_),
            RowName(static_cast<unsigned>(selection_[0])).c_str(),
            RowName(static_cast<unsigned>(selection_[1])).c_str());
    }
}

void StationMenu::Redraw()
{
    UpdateMessage();

    if (!panel_)
        return;

    if (stationLabel_)
        stationLabel_->SetText(FormatText("Station %s", stationName_.c_str()));

    if (stats_)
    {
        const ArmorStats& armorStats = Loadout::GetArmorStats(armor_);
        const float current = health_ ? health_->GetCurrent() : 0.0f;
        const float maximum = health_ ? health_->GetMax() : 0.0f;
        stats_->SetText(FormatText("ARMOUR  %-10s (%.0f HP, %.0f%% Spd, %.0f%% Fuel, %.0f%% Reg, %.0f%% Rep)   HEALTH %.0f/%.0f %s",
            ArmorName(armor_),
            armorStats.maxHealth_,
            armorStats.walkSpeedScale_ * 100.0f,
            armorStats.energyScale_ * 100.0f,
            armorStats.energyRegenScale_ * 100.0f,
            armorStats.repairRateScale_ * 100.0f,
            current, maximum,
            Bar(maximum > 0.0f ? current / maximum : 0.0f).c_str()));
    }

    for (int i = 0; i < 3; ++i)
    {
        ArmorButton& ab = armorButtons_[i];
        const bool selected = (ab.armor_ == armor_);
        const ArmorStats& st = Loadout::GetArmorStats(ab.armor_);

        if (ab.button_)
        {
            Color color = selected ? ArmorActiveColor : RowColor;
            if (!selected && IsPointerOver(ab.button_))
                color = RowHoverColor;
            ab.button_->SetColor(color);
        }
        if (ab.label_)
        {
            ab.label_->SetColor(selected ? Color::WHITE : TextColor);
            ab.label_->SetText(FormatText("%s (%s)%s\n%.0f HP  %.0f%% Spd  %.0f%% Fuel\n%.0f%% Reg  %.0f%% Repair",
                ArmorKeyTag(ab.armor_),
                st.roleTag_ ? st.roleTag_ : "",
                selected ? " *" : "",
                st.maxHealth_,
                st.walkSpeedScale_ * 100.0f,
                st.energyScale_ * 100.0f,
                st.energyRegenScale_ * 100.0f,
                st.repairRateScale_ * 100.0f));
        }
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
        const bool unlocked = IsWeaponUnlocked(static_cast<int>(i));
        const bool primary = unlocked && GetPrimaryIndex() == static_cast<int>(i);
        const bool secondary = unlocked && GetSecondaryIndex() == static_cast<int>(i);
        const bool onCursor = cursor_ == static_cast<int>(i);

        if (row.button_)
        {
            Color color = RowLockedColor;
            if (unlocked)
            {
                color = onCursor ? RowCursorColor : RowColor;
                if (IsPointerOver(row.button_))
                    color = RowHoverColor;
                if (primary)
                    color = PrimaryColor;
                else if (secondary)
                    color = SecondaryColor;
            }
            else if (onCursor)
            {
                color = Color(0.11f, 0.12f, 0.16f, 0.78f);
            }
            row.button_->SetColor(color);
        }

        if (row.label_)
        {
            row.label_->SetText(RowText(i));
            row.label_->SetColor(!unlocked ? LockedTextColor
                : ((primary || secondary) ? Color::WHITE : TextColor));
        }
    }

    if (status_)
    {
        status_->SetText(message_);
        status_->SetColor(notice_.empty() ? TextColor : OfflineColor);
    }

    if (confirmButton_)
    {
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
