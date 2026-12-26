//
// SDL Audio manager: preloads procedural WAV effects, syncs the 3D SoundListener to the active
// camera, drives looping movement/channel audio, and safely no-ops when headless.
//
#pragma once

#include <EASTL/string.h>
#include <EASTL/unordered_map.h>
#include <EASTL/vector.h>

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Core/Object.h>
#include <Urho3D/Math/Quaternion.h>
#include <Urho3D/Math/Vector3.h>

namespace Urho3D
{
class Node;
class Sound;
class SoundListener;
class SoundSource;
}

namespace Nr
{

using namespace Urho3D;

/// Game-wide audio subsystem registered on Context. Safe no-op in headless mode.
class SoundManager : public Object
{
    URHO3D_OBJECT(SoundManager, Object);

public:
    explicit SoundManager(Context* context);
    ~SoundManager() override;

    /// Preload sounds and create listener + loop sources if SDL audio is initialized.
    void Initialize();
    bool IsAvailable() const { return available_; }

    /// Sync the 3D listener to the active viewport camera and reap finished one-shots.
    void Update(float timeStep);

    /// Smoothly update looping jetpack thrust and ski glide audio from player state.
    void UpdateMovementLoops(float timeStep, bool thrusting, bool skiingOnGround, float speed);

    /// Start/update or stop the Recall channeling loop.
    void SetRecallLoop(bool active, float progress = 0.0f);

    /// Stop all looping sources (e.g. on level unload or player death).
    void StopLoops();

    /// Play a non-positional 2D sound effect (UI, hitmarker, player weapon fire, alerts).
    void Play2D(const ea::string& name, float gain = 0.7f, float pitch = 1.0f);
    void Play(const ea::string& name, float gain = 0.7f, float pitch = 1.0f) { Play2D(name, gain, pitch); }

    /// Play a 3D positional sound effect with distance attenuation.
    void Play3D(const ea::string& name, const Vector3& position, float gain = 0.85f,
        float pitch = 1.0f, float nearDistance = 10.0f, float farDistance = 180.0f);

    /// Explicitly set listener world transform (normally synced automatically in Update).
    void SetListenerTransform(const Vector3& position, const Quaternion& rotation);

    /// Pause or resume all "Effect" sounds (used by Game::SetPaused).
    void SetPaused(bool paused);

private:
    Sound* ResolveSound(const ea::string& name);
    void Preload(const ea::string& name, bool looped);
    void PruneFinished();

    bool initialized_{};
    bool available_{};
    bool paused_{};

    ea::unordered_map<ea::string, SharedPtr<Sound>> sounds_;

    SharedPtr<Node> listenerNode_;
    WeakPtr<SoundListener> listener_;

    SharedPtr<Node> loopNode_;
    WeakPtr<SoundSource> jetpackSource_;
    WeakPtr<SoundSource> skiSource_;
    WeakPtr<SoundSource> recallSource_;
    float jetpackGain_{};
    float skiGain_{};

    ea::vector<SharedPtr<Node>> oneShotNodes_;
};

}
