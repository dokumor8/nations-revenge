//
// The loadout station: the prompt that offers one, and the screen where the player picks the armour
// class and the two weapons they walk away with.
//
// Both halves live here on purpose. Game's whole part in this is two sentences — "the player is
// standing in station X, open the menu" and "the menu closed, this is what they chose". Everything
// behind them, the facing test, the selection rules, the keys and the UI, is in this file.
//
#pragma once

#include <EASTL/functional.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Core/Object.h>
#include <Urho3D/Math/Vector3.h>
#include <Urho3D/Scene/Node.h>

#include "Combat/Weapon.h"
#include "Loadout/Loadout.h"

namespace Urho3D
{
class Font;
class Text;
class UIElement;
}

namespace Nr
{

using namespace Urho3D;

class Health;
class WeaponHolder;

/// How far off the crosshair a station may be and still count as looked at.
inline constexpr float StationViewConeDegrees = 45.0f;

/// How high above a station's origin the facing test aims.
inline constexpr float StationAimHeight = 1.2f;

/// A station the player is standing in, as whoever owns the scene found it.
struct StationCandidate
{
    Node* node_{};
    ea::string name_;
    bool locked_{};
};

/// The station prompt, and the loadout screen it opens.
class StationMenu : public Object
{
    URHO3D_OBJECT(StationMenu, Object);

public:
    explicit StationMenu(Context* context);

    /// Build the UI. Safe, and still useful, without a UI subsystem.
    void Start();

    /// Gate weapon selection by blueprint unlock state. Locked weapons render dimmed with [LOCKED]
    /// and cannot be selected into loadout slots.
    void SetWeaponUnlockChecker(ea::function<bool(const ea::string&)> checker);

    // ---- the prompt ---------------------------------------------------------------------------

    const StationCandidate* RefreshPrompt(const ea::vector<StationCandidate>& candidates,
        const Vector3& eyePosition, const Vector3& viewDirection);
    const StationCandidate* GetPromptedStation() const { return hasPrompt_ ? &prompted_ : nullptr; }

    // ---- the menu -----------------------------------------------------------------------------

    bool Open(const StationCandidate& station, const WeaponHolder* holder, ArmorClass armor);
    bool IsOpen() const { return open_; }
    void Close();

    /// Redraw live readouts (health, carried weapons) without clobbering the pending armour pick.
    void Refresh(const WeaponHolder* holder, const Health* health, ArmorClass armor);

    /// One key press. Returns true when the menu used it.
    bool HandleKeyDown(int key);

    bool Confirm();
    bool HasResult() const { return hasResult_; }
    bool TakeResult(Loadout& result);

    // ---- the state machine, on its own ---------------------------------------------------------

    void SetArmor(ArmorClass armor);
    void CycleArmor();
    ArmorClass GetSelectedArmor() const { return armor_; }

    bool Select(int index);
    bool Deselect(int index);
    bool Toggle(int index);
    bool CanConfirm() const { return selection_.size() == 2u; }
    bool BuildLoadout(Loadout& result) const;

    const ea::vector<WeaponDesc>& GetRoster() const { return roster_; }
    int GetPrimaryIndex() const;
    int GetSecondaryIndex() const;
    const ea::string& GetMessage() const { return message_; }
    const ea::string& GetStationName() const { return stationName_; }

private:
    struct WeaponRow
    {
        SharedPtr<UIElement> button_;
        SharedPtr<Text> label_;
    };

    struct ArmorButton
    {
        ArmorClass armor_{ArmorClass::Assault};
        SharedPtr<UIElement> button_;
        SharedPtr<Text> label_;
    };

    void CreateUi(Font* font);
    void Redraw();
    ea::string RowText(unsigned index) const;
    ea::string StatusText() const;
    void UpdateMessage();
    bool AddToSelection(int index);
    bool IsSelected(int index) const;
    bool IsWeaponUnlocked(int index) const;
    int FindWeapon(const ea::string& name) const;
    const ea::string& RowName(unsigned index) const;

    ea::vector<WeaponDesc> roster_;
    ea::vector<int> selection_;
    int cursor_{};

    ea::function<bool(const ea::string&)> unlockChecker_;

    bool open_{};
    bool hasResult_{};
    bool waitingForUseRelease_{};
    bool hasPrompt_{};
    StationCandidate prompted_;
    ea::string stationName_;

    ArmorClass armor_{ArmorClass::Assault};
    const WeaponHolder* holder_{};
    const Health* health_{};

    ea::string notice_;
    ea::string message_;

    SharedPtr<UIElement> panel_;
    SharedPtr<Text> title_;
    SharedPtr<Text> stationLabel_;
    SharedPtr<Text> stats_;
    SharedPtr<Text> armorHeader_;
    ArmorButton armorButtons_[3];
    SharedPtr<Text> slots_;
    SharedPtr<Text> listHeader_;
    ea::vector<WeaponRow> rows_;
    SharedPtr<Text> status_;
    SharedPtr<UIElement> confirmButton_;
    SharedPtr<Text> confirmLabel_;
    SharedPtr<Text> help_;
    SharedPtr<Text> tooltip_;
};

}
