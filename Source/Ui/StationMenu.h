//
// The loadout station: the prompt that offers one, and the screen where the player picks the two
// weapons they walk away with.
//
// Both halves live here on purpose. Game's whole part in this is two sentences — "the player is
// standing in station X, open the menu" and "the menu closed, this is what they chose". Everything
// behind them, the facing test, the selection rules, the keys and the UI, is in this file.
//
#pragma once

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
///
/// Wide on purpose. A station is a pad the player stands on and the thing they aim at is the post in
/// its middle, which from a metre away is most of the way below the horizon; a narrow cone would make
/// a station unusable exactly when the player is standing in it, which is the one case that matters.
inline constexpr float StationViewConeDegrees = 45.0f;

/// How high above a station's origin the facing test aims. Matches the post the level builder stands
/// on a pad (see World/LevelDesc.cpp), so that looking at the post is what the test measures.
inline constexpr float StationAimHeight = 1.2f;

/// A station the player is standing in, as whoever owns the scene found it. A plain value on purpose:
/// the menu has no business knowing which component put it there, and a copy cannot dangle when the
/// caller's list goes away at the end of the frame.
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

    /// Build the UI. Safe, and still useful, without a UI subsystem: a headless run gets the same
    /// state machine and the same roster, and no screen to draw them on.
    void Start();

    // ---- the prompt ---------------------------------------------------------------------------

    /// Offer the nearest station that is in range — the caller checks the radius — and is actually
    /// being looked at. An empty list, or looking away from everything, clears the prompt. Returns
    /// the station offered, or null.
    const StationCandidate* RefreshPrompt(const ea::vector<StationCandidate>& candidates,
        const Vector3& eyePosition, const Vector3& viewDirection);
    /// The station the prompt is offering, or null. Locked stations are offered like any other: the
    /// prompt is how the player finds out that a station is offline.
    const StationCandidate* GetPromptedStation() const { return hasPrompt_ ? &prompted_ : nullptr; }

    // ---- the menu -----------------------------------------------------------------------------

    /// Open for a station. Refuses a locked one, and refuses when the roster is too small to offer a
    /// choice at all. The player's current weapons are pre-selected, so keeping them costs no clicks.
    bool Open(const StationCandidate& station, const WeaponHolder* holder, ArmorClass armor);
    bool IsOpen() const { return open_; }
    /// Leave without a choice: what ESC does.
    void Close();

    /// Redraw the readouts. Called every frame while the menu is up, because health is live.
    void Refresh(const WeaponHolder* holder, const Health* health, ArmorClass armor);

    /// One key press. Returns true when the menu used it. ESC leaves without a choice, ENTER or E
    /// confirms, the up and down arrows move the cursor, SPACE toggles the row under it, and the
    /// number keys toggle a row outright.
    bool HandleKeyDown(int key);

    /// Confirm the selection and close with a result. Refused, and says why, unless exactly two
    /// weapons are selected.
    bool Confirm();
    /// True once the player confirmed; the choice waits here for TakeResult().
    bool HasResult() const { return hasResult_; }
    /// Take the confirmed loadout and clear it. False when the player left with ESC, or when nothing
    /// was confirmed.
    bool TakeResult(Loadout& result);

    // ---- the state machine, on its own ---------------------------------------------------------

    /// Select a weapon by roster index. A third selection is refused, and says why.
    bool Select(int index);
    /// Drop a weapon from the selection. Returns true if it was selected.
    bool Deselect(int index);
    /// What a click on a row does.
    bool Toggle(int index);
    /// Exactly two selected: the only state the choice can be confirmed from.
    bool CanConfirm() const { return selection_.size() == 2u; }
    /// The selection as the loadout it would install. False unless exactly two are selected.
    bool BuildLoadout(Loadout& result) const;

    /// Every weapon in the game, in menu order, from the combat tuning's own roster. Nothing in this
    /// file names a weapon.
    const ea::vector<WeaponDesc>& GetRoster() const { return roster_; }
    /// Roster index of the primary and of the secondary pick, or -1 while that slot is empty.
    int GetPrimaryIndex() const;
    int GetSecondaryIndex() const;
    /// What the menu is telling the player: why confirm is unavailable, or what is chosen.
    const ea::string& GetMessage() const { return message_; }
    /// The station the menu is open at, for the title. Empty while it is closed.
    const ea::string& GetStationName() const { return stationName_; }

private:
    /// One row of the weapon list: the clickable strip, and the text on it.
    struct WeaponRow
    {
        SharedPtr<UIElement> button_;
        SharedPtr<Text> label_;
    };

    void CreateUi(Font* font);
    /// Push the whole state into the elements. Cheap, and called every frame while the menu is up.
    void Redraw();
    /// A row's text: the weapon, and its role in the choice so far.
    ea::string RowText(unsigned index) const;
    /// The message line: what is missing, or what is chosen.
    ea::string StatusText() const;
    /// Recompute GetMessage(). Called wherever the state changes rather than only where it is drawn,
    /// so that a headless run and the screen say the same thing.
    void UpdateMessage();
    /// Take a row into the selection. Silent about why it refused — Select() is what says so.
    bool AddToSelection(int index);
    /// True when the row is one of the two picks, in either slot.
    bool IsSelected(int index) const;
    /// Roster index of a weapon by name, or -1. Used to open the menu on what the player is carrying.
    int FindWeapon(const ea::string& name) const;
    /// A row's weapon name, or a placeholder when the index is out of range.
    const ea::string& RowName(unsigned index) const;

    /// Weapons, in the order the menu lists them.
    ea::vector<WeaponDesc> roster_;
    /// Roster indices in the order they were picked: [0] is the primary, [1] the secondary.
    ea::vector<int> selection_;
    /// The row the keyboard is on. Deliberately not the same thing as what is selected.
    int cursor_{};

    bool open_{};
    bool hasResult_{};
    /// True while the key that opened the menu is still held, so that key repeat cannot confirm.
    bool waitingForUseRelease_{};
    bool hasPrompt_{};
    StationCandidate prompted_;
    ea::string stationName_;

    /// The armour class the player is wearing, which the menu shows and carries forward. Armour is
    /// not switchable yet, so this is read, never chosen here.
    ArmorClass armor_{ArmorClass::Medium};
    /// What the player is carrying right now, for the readout. Refreshed every frame by the game,
    /// which owns both; never dereferenced unless the menu is open.
    const WeaponHolder* holder_{};
    const Health* health_{};

    /// Empty, or a one-shot reason the last action was refused.
    ea::string notice_;

    /// What the menu is telling the player, kept current wherever the state changes.
    ea::string message_;

    SharedPtr<UIElement> panel_;
    SharedPtr<Text> title_;
    SharedPtr<Text> stationLabel_;
    SharedPtr<Text> stats_;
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
