//
// Timed alert lines and the mission banner.
//
// Alerts are the game talking to the player about something they cannot see: a wave arriving on the
// far side of the map, enemies getting into the base. They fade on their own, so nobody has to
// dismiss them mid-fight.
//
#pragma once

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Core/Object.h>

namespace Urho3D
{
class Text;
class UIElement;
}

namespace Nr
{

using namespace Urho3D;

class HudMessages : public Object
{
    URHO3D_OBJECT(HudMessages, Object);

public:
    explicit HudMessages(Context* context);
    ~HudMessages() override;

    /// Create the UI. Must not be called headless.
    void Start();

    /// Push an alert line. It fades after its own time; older lines are pushed down the list.
    void Add(const ea::string& text, float seconds = 6.0f);
    /// The persistent interaction prompt (\"E — climb into the turret\"). Shown while the text is
    /// non-empty; an empty string hides it. Not an alert: nothing times it out.
    void SetPrompt(const ea::string& text);
    /// The big centred line for a finished mission. An empty string clears it.
    void SetBanner(const ea::string& text);

    void Update(float timeStep);

private:
    struct Entry
    {
        ea::string text_;
        float remaining_{};
    };

    void Rebuild();

    ea::vector<Entry> entries_;
    ea::string promptText_;
    SharedPtr<UIElement> alertPanel_;
    SharedPtr<Text> alertText_;
    SharedPtr<Text> prompt_;
    SharedPtr<Text> banner_;
};

}

