#include "Audio/SoundManager.h"

#include <Urho3D/Audio/Audio.h>
#include <Urho3D/Audio/AudioDefs.h>
#include <Urho3D/Audio/Sound.h>
#include <Urho3D/Audio/SoundListener.h>
#include <Urho3D/Audio/SoundSource.h>
#include <Urho3D/Audio/SoundSource3D.h>
#include <Urho3D/Graphics/Camera.h>
#include <Urho3D/Graphics/Renderer.h>
#include <Urho3D/Graphics/Viewport.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/Scene/Node.h>

namespace Nr
{

namespace
{

constexpr unsigned MaxConcurrentOneShots = 48;

}

SoundManager::SoundManager(Context* context)
    : Object(context)
{
    Initialize();
}

SoundManager::~SoundManager()
{
    StopLoops();
    for (const SharedPtr<Node>& node : oneShotNodes_)
    {
        if (node)
        {
            if (auto* source = node->GetDerivedComponent<SoundSource>())
                source->Stop();
        }
    }
    oneShotNodes_.clear();
    sounds_.clear();

    if (auto* audio = GetSubsystem<Audio>())
    {
        if (audio->GetListener() == listener_.Get())
            audio->SetListener(nullptr);
    }
    loopNode_.Reset();
    listenerNode_.Reset();
}

void SoundManager::Initialize()
{
    if (initialized_)
        return;
    initialized_ = true;

    auto* audio = GetSubsystem<Audio>();
    if (!audio || !audio->IsInitialized())
    {
        available_ = false;
        URHO3D_LOGINFO("SoundManager: audio device unavailable (headless); SFX muted");
        return;
    }

    available_ = true;
    audio->SetMasterGain(SOUND_MASTER, 0.85f);
    audio->SetMasterGain(SOUND_EFFECT, 1.0f);

    // Preload loops
    Preload("jetpack_loop", true);
    Preload("ski_glide_loop", true);
    Preload("recall_channel", true);

    // Preload one-shots
    Preload("spinfusor_fire", false);
    Preload("chaingun_fire", false);
    Preload("grenade_fire", false);
    Preload("laser_fire", false);
    Preload("explosion", false);
    Preload("hitmarker", false);
    Preload("turret_fire", false);
    Preload("wave_horn", false);
    Preload("recall_complete", false);
    Preload("blueprint_unlock", false);
    Preload("heal_pulse", false);
    Preload("launchpad_boost", false);

    // Listener lives on a detached node synced to the active viewport camera each frame, so
    // SoundSource3D calculates attenuation across any scene (including mounted turrets & reloads).
    listenerNode_ = MakeShared<Node>(context_);
    listener_ = listenerNode_->CreateComponent<SoundListener>();
    audio->SetListener(listener_);

    // Dedicated detached node for continuous movement & channel loops. SetIgnoreSceneTimeScale(true)
    // is required because detached nodes have no scene; pause is handled via Audio::PauseSoundType.
    loopNode_ = MakeShared<Node>(context_);
    auto makeLoopSource = [this]() -> SoundSource*
    {
        auto* src = loopNode_->CreateComponent<SoundSource>();
        src->SetSoundType(SOUND_EFFECT);
        src->SetIgnoreSceneTimeScale(true);
        src->SetGain(0.0f);
        return src;
    };

    jetpackSource_ = makeLoopSource();
    skiSource_ = makeLoopSource();
    recallSource_ = makeLoopSource();

    URHO3D_LOGINFO("SoundManager initialized ({} sounds preloaded, mixRate={} Hz)",
        sounds_.size(), audio->GetMixRate());
}

void SoundManager::Preload(const ea::string& name, bool looped)
{
    auto* cache = GetSubsystem<ResourceCache>();
    if (!cache)
        return;

    const ea::string path = "Sounds/" + name + ".wav";
    if (Sound* sound = cache->GetResource<Sound>(path, false))
    {
        sound->SetLooped(looped);
        sounds_[name] = sound;
    }
    else
    {
        URHO3D_LOGWARNING("SoundManager: missing audio resource '{}'", path.c_str());
    }
}

Sound* SoundManager::ResolveSound(const ea::string& name)
{
    const auto it = sounds_.find(name);
    if (it != sounds_.end())
        return it->second.Get();

    auto* cache = GetSubsystem<ResourceCache>();
    if (!cache)
        return nullptr;

    const ea::string path = "Sounds/" + name + ".wav";
    Sound* sound = cache->GetResource<Sound>(path, false);
    sounds_[name] = sound;
    if (!sound)
        URHO3D_LOGWARNING("SoundManager: unknown sound '{}'", name.c_str());
    return sound;
}

void SoundManager::PruneFinished()
{
    for (unsigned i = oneShotNodes_.size(); i > 0; --i)
    {
        const unsigned idx = i - 1;
        Node* node = oneShotNodes_[idx];
        auto* source = node ? node->GetDerivedComponent<SoundSource>() : nullptr;
        if (!source || !source->IsPlaying())
            oneShotNodes_.erase(oneShotNodes_.begin() + idx);
    }
}

void SoundManager::Update(float timeStep)
{
    if (!available_)
        return;

    PruneFinished();

    // Keep the 3D listener aligned with whichever camera the viewport currently renders through.
    if (auto* renderer = GetSubsystem<Renderer>())
    {
        if (Viewport* viewport = renderer->GetViewport(0))
        {
            if (Camera* camera = viewport->GetCamera())
            {
                if (Node* camNode = camera->GetNode())
                    SetListenerTransform(camNode->GetWorldPosition(), camNode->GetWorldRotation());
            }
        }
    }
}

void SoundManager::SetListenerTransform(const Vector3& position, const Quaternion& rotation)
{
    if (!available_ || !listenerNode_)
        return;

    listenerNode_->SetWorldPosition(position);
    listenerNode_->SetWorldRotation(rotation);
}

void SoundManager::UpdateMovementLoops(float timeStep, bool thrusting, bool skiingOnGround, float speed)
{
    if (!available_)
        return;

    const float dt = Max(timeStep, 0.0f);

    const float jetTarget = thrusting ? 0.48f : 0.0f;
    jetpackGain_ = Lerp(jetpackGain_, jetTarget, Clamp(dt * 14.0f, 0.0f, 1.0f));
    if (jetpackSource_)
    {
        Sound* sound = ResolveSound("jetpack_loop");
        if (jetpackGain_ > 0.006f && sound)
        {
            const float pitch = 0.94f + Clamp(speed / 90.0f, 0.0f, 0.28f);
            if (!jetpackSource_->IsPlaying())
                jetpackSource_->Play(sound, sound->GetFrequency() * pitch, jetpackGain_);
            else
            {
                jetpackSource_->SetGain(jetpackGain_);
                jetpackSource_->SetFrequency(sound->GetFrequency() * pitch);
            }
        }
        else if (jetpackSource_->IsPlaying())
        {
            jetpackSource_->Stop();
        }
    }

    const float skiTarget = skiingOnGround ? Clamp((speed - 2.0f) / 36.0f, 0.04f, 0.40f) : 0.0f;
    skiGain_ = Lerp(skiGain_, skiTarget, Clamp(dt * 12.0f, 0.0f, 1.0f));
    if (skiSource_)
    {
        Sound* sound = ResolveSound("ski_glide_loop");
        if (skiGain_ > 0.006f && sound)
        {
            const float pitch = 0.85f + Clamp(speed / 55.0f, 0.0f, 0.45f);
            if (!skiSource_->IsPlaying())
                skiSource_->Play(sound, sound->GetFrequency() * pitch, skiGain_);
            else
            {
                skiSource_->SetGain(skiGain_);
                skiSource_->SetFrequency(sound->GetFrequency() * pitch);
            }
        }
        else if (skiSource_->IsPlaying())
        {
            skiSource_->Stop();
        }
    }
}

void SoundManager::SetRecallLoop(bool active, float progress)
{
    if (!available_ || !recallSource_)
        return;

    if (active)
    {
        if (Sound* sound = ResolveSound("recall_channel"))
        {
            const float pitch = 0.95f + 0.35f * Clamp(progress, 0.0f, 1.0f);
            if (!recallSource_->IsPlaying())
                recallSource_->Play(sound, sound->GetFrequency() * pitch, 0.42f);
            else
            {
                recallSource_->SetGain(0.42f);
                recallSource_->SetFrequency(sound->GetFrequency() * pitch);
            }
        }
    }
    else if (recallSource_->IsPlaying())
    {
        recallSource_->Stop();
    }
}

void SoundManager::StopLoops()
{
    jetpackGain_ = 0.0f;
    skiGain_ = 0.0f;
    if (jetpackSource_ && jetpackSource_->IsPlaying())
        jetpackSource_->Stop();
    if (skiSource_ && skiSource_->IsPlaying())
        skiSource_->Stop();
    if (recallSource_ && recallSource_->IsPlaying())
        recallSource_->Stop();
}

void SoundManager::Play2D(const ea::string& name, float gain, float pitch)
{
    if (!available_)
        return;

    Sound* sound = ResolveSound(name);
    if (!sound)
        return;

    PruneFinished();
    if (oneShotNodes_.size() >= MaxConcurrentOneShots)
    {
        if (auto* oldest = oneShotNodes_.front() ? oneShotNodes_.front()->GetDerivedComponent<SoundSource>() : nullptr)
            oldest->Stop();
        oneShotNodes_.erase(oneShotNodes_.begin());
    }

    SharedPtr<Node> node = MakeShared<Node>(context_);
    auto* source = node->CreateComponent<SoundSource>();
    source->SetSoundType(SOUND_EFFECT);
    source->SetIgnoreSceneTimeScale(true);
    source->Play(sound, sound->GetFrequency() * Clamp(pitch, 0.25f, 4.0f), Clamp(gain, 0.0f, 1.5f));
    oneShotNodes_.push_back(node);
}

void SoundManager::Play3D(const ea::string& name, const Vector3& position, float gain,
    float pitch, float nearDistance, float farDistance)
{
    if (!available_)
        return;

    Sound* sound = ResolveSound(name);
    if (!sound)
        return;

    PruneFinished();
    if (oneShotNodes_.size() >= MaxConcurrentOneShots)
    {
        if (auto* oldest = oneShotNodes_.front() ? oneShotNodes_.front()->GetDerivedComponent<SoundSource>() : nullptr)
            oldest->Stop();
        oneShotNodes_.erase(oneShotNodes_.begin());
    }

    SharedPtr<Node> node = MakeShared<Node>(context_);
    node->SetWorldPosition(position);
    auto* source = node->CreateComponent<SoundSource3D>();
    source->SetSoundType(SOUND_EFFECT);
    source->SetIgnoreSceneTimeScale(true);
    source->SetDistanceAttenuation(nearDistance, farDistance, 1.0f);
    source->CalculateAttenuation();
    source->Play(sound, sound->GetFrequency() * Clamp(pitch, 0.25f, 4.0f), Clamp(gain, 0.0f, 1.5f));
    oneShotNodes_.push_back(node);
}

void SoundManager::SetPaused(bool paused)
{
    if (!available_ || paused_ == paused)
        return;

    paused_ = paused;
    if (auto* audio = GetSubsystem<Audio>())
    {
        if (paused_)
            audio->PauseSoundType(SOUND_EFFECT);
        else
            audio->ResumeSoundType(SOUND_EFFECT);
    }
}

}
