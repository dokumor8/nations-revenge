//
// A centred list of choices.
//
// The main menu and the pause menu are the same screen with different items, so this is one class
// with a callback per row rather than two near-identical screens.
//
#pragma once

#include <EASTL/functional.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Core/Object.h>

namespace Urho3D
{
class Button;
class Font;
class Text;
class UIElement;
}

namespace Nr
{

using namespace Urho3D;

class Menu : public Object
{
    URHO3D_OBJECT(Menu, Object);

public:
    struct Item
    {
        ea::string label_;
        ea::function<void()> action_;
        bool enabled_{true};
    };

    explicit Menu(Context* context);

    /// Build the screen, hidden. Not called headless.
    void Start();
    void Show(const ea::string& title, const ea::string& subtitle, const ea::vector<Item>& items);
    void Hide();
    bool IsOpen() const { return open_; }

    /// Refresh the row under the cursor, and act on a click from the previous frame. Call it once a
    /// frame whether or not the screen is up.
    void Update();

private:
    void Rebuild();

    SharedPtr<UIElement> dim_;
    SharedPtr<UIElement> panel_;
    SharedPtr<Text> title_;
    SharedPtr<Text> subtitle_;
    /// Raw: the rows are children of the panel, which owns them, and are removed by Rebuild.
    ea::vector<Button*> buttons_;
    Font* font_{};
    ea::vector<Item> items_;
    /// A click waiting to be acted on. Deferred out of the button's own handler, because the action
    /// is allowed to rebuild or close the screen - which would tear down the button that is still on
    /// the stack sending the event.
    ea::function<void()> pendingAction_;
    bool pending_{};
    bool open_{};
};

}

