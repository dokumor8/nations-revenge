#include "World/MovementLab.h"

#include <Urho3D/Graphics/Graphics.h>
#include <Urho3D/Graphics/Material.h>
#include <Urho3D/Graphics/Model.h>
#include <Urho3D/Graphics/StaticModel.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>
#include <Urho3D/UI/BorderImage.h>
#include <Urho3D/UI/Font.h>
#include <Urho3D/UI/Text.h>
#include <Urho3D/UI/UI.h>

#include "Audio/SoundManager.h"
#include "Core/MaterialLibrary.h"
#include "Movement/PlayerController.h"
#include "Ui/DebugOverlay.h"
#include "World/WorldQueries.h"

namespace Nr
{

namespace
{

constexpr float VerticalCheckTolerance = 5.5f;

float HorizontalDistanceXZ(const Vector3& a, const Vector3& b)
{
    return Vector3(b.x_ - a.x_, 0.0f, b.z_ - a.z_).Length();
}

} // namespace

MovementLab::MovementLab(Context* context)
    : Object(context)
{
}

MovementLab::~MovementLab()
{
    Release();
}

void MovementLab::Start(Scene* scene, const LevelDesc& level, MaterialLibrary* materials, bool createUi)
{
    Release();
    if (!scene || (level.labZones_.empty() && level.movementTrials_.empty()))
        return;

    scene_ = scene;
    materials_ = materials;
    zones_ = level.labZones_;

    Material* startMat = materials ? materials->Get("accent") : nullptr;
    Material* midMat = materials ? materials->Get("goal") : nullptr;
    Material* finalMat = materials ? materials->Get("healPack") : nullptr;
    if (!finalMat)
        finalMat = startMat;

    for (unsigned t = 0; t < level.movementTrials_.size(); ++t)
    {
        TrialRuntime rt;
        rt.desc_ = level.movementTrials_[t];
        // Snap start position cleanly to actual surface height (works on both flat slabs and heightmaps).
        rt.resolvedStart_ = SnapToGroundFromY(scene, rt.desc_.startPosition_.x_, rt.desc_.startPosition_.z_,
            rt.desc_.startPosition_.y_ + 45.0f, 120.0f, rt.desc_.startPosition_.y_);

        BuildPadVisual(scene, Format("Trial%u_Start", t + 1), rt.resolvedStart_, rt.desc_.startRadius_,
            26.0f, startMat, rt.startPad_, rt.startBeacon_);

        for (unsigned c = 0; c < rt.desc_.checkpoints_.size(); ++c)
        {
            const MovementTrialCheckpointDesc& cp = rt.desc_.checkpoints_[c];
            const Vector3 resolved = SnapToGroundFromY(scene, cp.position_.x_, cp.position_.z_,
                cp.position_.y_ + 45.0f, 120.0f, cp.position_.y_);
            const bool isFinal = (c + 1 == rt.desc_.checkpoints_.size());

            CheckpointVisual vis;
            vis.position_ = resolved;
            BuildPadVisual(scene, Format("Trial%u_CP%u", t + 1, c + 1), resolved, cp.radius_,
                isFinal ? 40.0f : 30.0f, isFinal ? finalMat : midMat, vis.padNode_, vis.beaconNode_);
            rt.checkpoints_.push_back(vis);
        }

        trials_.push_back(rt);
    }

    if (createUi)
        CreateUi();

    UpdateMarkerHighlights();
    URHO3D_LOGINFO("MovementLab ready: {} zone(s), {} timed trial(s) ([1-5] zones, [R] retry, [F4] tuner)",
        zones_.size(), trials_.size());
}

void MovementLab::Release()
{
    if (panel_)
    {
        panel_->Remove();
        panel_.Reset();
    }
    text_.Reset();
    zones_.clear();
    trials_.clear();
    scene_.Reset();
    materials_ = nullptr;
    activeZone_ = 0;
    activeTrial_ = -1;
    activeCheckpoint_ = 0;
    elapsedTime_ = 0.0f;
    peakSpeed_ = 0.0f;
    insideStartCooldown_ = 0.0f;
    finishBannerTimer_ = 0.0f;
}

void MovementLab::CreateUi()
{
    if (panel_ || !GetSubsystem<Graphics>())
        return;

    auto* ui = GetSubsystem<UI>();
    auto* cache = GetSubsystem<ResourceCache>();
    if (!ui || !cache)
        return;

    UIElement* root = ui->GetRoot();
    panel_ = root->CreateChild<BorderImage>("MovementLabPanel");
    panel_->SetAlignment(HA_CENTER, VA_TOP);
    panel_->SetPosition(0, 12);
    panel_->SetFixedSize(760, 74);
    panel_->SetColor(Color(0.05f, 0.08f, 0.13f, 0.78f));
    panel_->SetPriority(60);

    text_ = panel_->CreateChild<Text>("MovementLabText");
    text_->SetFont(cache->GetResource<Font>("Fonts/Anonymous Pro.ttf"), 13);
    text_->SetColor(Color(0.92f, 0.97f, 1.0f));
    text_->SetPosition(12, 8);
    text_->SetTextEffect(TE_SHADOW);
    text_->SetEffectColor(Color(0.0f, 0.0f, 0.0f, 0.75f));
}

void MovementLab::BuildPadVisual(Scene* scene, const ea::string& name, const Vector3& pos, float radius,
    float beaconHeight, Material* mat, WeakPtr<Node>& outPad, WeakPtr<Node>& outBeacon)
{
    auto* cache = context_->GetSubsystem<ResourceCache>();
    if (!scene || !cache)
        return;

    Model* cylModel = cache->GetResource<Model>("Models/Cylinder.mdl");
    if (!cylModel)
        return;

    Node* pad = scene->CreateChild(name + "_Pad");
    pad->SetPosition(pos + Vector3(0.0f, 0.06f, 0.0f));
    pad->SetScale(Vector3(radius * 2.0f, 0.12f, radius * 2.0f));
    auto* padModel = pad->CreateComponent<StaticModel>();
    padModel->SetModel(cylModel);
    if (mat)
        padModel->SetMaterial(mat);
    padModel->SetCastShadows(false);
    outPad = pad;

    Node* beacon = scene->CreateChild(name + "_Beacon");
    beacon->SetPosition(pos + Vector3(0.0f, beaconHeight * 0.5f, 0.0f));
    beacon->SetScale(Vector3(0.32f, beaconHeight, 0.32f));
    auto* beaconModel = beacon->CreateComponent<StaticModel>();
    beaconModel->SetModel(cylModel);
    if (mat)
        beaconModel->SetMaterial(mat);
    beaconModel->SetCastShadows(false);
    outBeacon = beacon;
}

bool MovementLab::TeleportToZone(unsigned zoneIndex, PlayerController* player)
{
    if (!player || !scene_ || zoneIndex >= zones_.size())
        return false;

    activeZone_ = static_cast<int>(zoneIndex);
    const LabZoneDesc& zone = zones_[zoneIndex];
    Vector3 target = SnapToGroundFromY(scene_, zone.position_.x_, zone.position_.z_,
        zone.position_.y_ + 45.0f, 120.0f, zone.position_.y_);
    target.y_ += 0.6f;

    player->WarpTo(target, zone.yaw_);

    if (zone.trialIndex_ >= 0 && static_cast<unsigned>(zone.trialIndex_) < trials_.size())
    {
        BeginTrial(static_cast<unsigned>(zone.trialIndex_), player, false);
        insideStartCooldown_ = 1.0f;
    }
    else
    {
        activeTrial_ = -1;
        activeCheckpoint_ = 0;
        elapsedTime_ = 0.0f;
        peakSpeed_ = 0.0f;
        UpdateMarkerHighlights();
    }

    if (onAlert)
        onAlert(Format("Zone %u: %s — %s", zoneIndex + 1, zone.name_.c_str(), zone.description_.c_str()));
    return true;
}

bool MovementLab::RetryCurrent(PlayerController* player)
{
    if (!player)
        return false;

    if (activeTrial_ >= 0 && static_cast<unsigned>(activeTrial_) < trials_.size())
        return BeginTrial(static_cast<unsigned>(activeTrial_), player, true);

    if (activeZone_ >= 0 && static_cast<unsigned>(activeZone_) < zones_.size())
        return TeleportToZone(static_cast<unsigned>(activeZone_), player);

    return false;
}

bool MovementLab::BeginTrial(unsigned trialIndex, PlayerController* player, bool warpToStart)
{
    if (trialIndex >= trials_.size())
        return false;

    TrialRuntime& rt = trials_[trialIndex];
    if (warpToStart && player)
    {
        Vector3 startPos = rt.resolvedStart_;
        startPos.y_ += 0.6f;
        player->WarpTo(startPos, rt.desc_.startYaw_);
    }

    activeTrial_ = static_cast<int>(trialIndex);
    activeCheckpoint_ = 0;
    elapsedTime_ = 0.0f;
    peakSpeed_ = 0.0f;
    insideStartCooldown_ = 1.0f;
    UpdateMarkerHighlights();

    if (onAlert)
        onAlert(Format("Trial Started: %s — %s", rt.desc_.name_.c_str(), rt.desc_.description_.c_str()));
    return true;
}

float MovementLab::GetBestTime(unsigned trialIndex) const
{
    return trialIndex < trials_.size() ? trials_[trialIndex].bestTime_ : -1.0f;
}

int MovementLab::GetCompletedCount(unsigned trialIndex) const
{
    return trialIndex < trials_.size() ? trials_[trialIndex].completions_ : 0;
}

void MovementLab::UpdateMarkerHighlights()
{
    for (unsigned t = 0; t < trials_.size(); ++t)
    {
        TrialRuntime& rt = trials_[t];
        const bool isActiveTrial = (static_cast<int>(t) == activeTrial_);
        for (unsigned c = 0; c < rt.checkpoints_.size(); ++c)
        {
            const bool isNextTarget = isActiveTrial && (c == activeCheckpoint_);
            if (Node* beacon = rt.checkpoints_[c].beaconNode_.Get())
            {
                const float height = isNextTarget ? 60.0f : 26.0f;
                const float width = isNextTarget ? 0.65f : 0.25f;
                beacon->SetPosition(rt.checkpoints_[c].position_ + Vector3(0.0f, height * 0.5f, 0.0f));
                beacon->SetScale(Vector3(width, height, width));
            }
        }
    }
}

void MovementLab::Update(float timeStep, const PlayerController* player)
{
    if (!IsActive() || !player || timeStep <= 0.0f)
        return;

    insideStartCooldown_ = Max(0.0f, insideStartCooldown_ - timeStep);
    finishBannerTimer_ = Max(0.0f, finishBannerTimer_ - timeStep);

    const Vector3 pos = player->GetPosition();
    const float hSpeed = player->GetMeasuredHorizontalSpeed();

    // Auto-start any trial when the player steps onto its Start Pad.
    if (insideStartCooldown_ <= 0.0f)
    {
        for (unsigned t = 0; t < trials_.size(); ++t)
        {
            if (static_cast<int>(t) == activeTrial_)
                continue;
            const TrialRuntime& rt = trials_[t];
            if (HorizontalDistanceXZ(pos, rt.resolvedStart_) <= rt.desc_.startRadius_
                && Abs(pos.y_ - rt.resolvedStart_.y_) <= VerticalCheckTolerance)
            {
                BeginTrial(t, nullptr, false);
                break;
            }
        }
    }

    if (activeTrial_ >= 0 && static_cast<unsigned>(activeTrial_) < trials_.size())
    {
        TrialRuntime& rt = trials_[static_cast<unsigned>(activeTrial_)];
        elapsedTime_ += timeStep;
        peakSpeed_ = Max(peakSpeed_, hSpeed);

        if (activeCheckpoint_ < rt.desc_.checkpoints_.size())
        {
            const MovementTrialCheckpointDesc& cp = rt.desc_.checkpoints_[activeCheckpoint_];
            const Vector3& cpPos = rt.checkpoints_[activeCheckpoint_].position_;
            const float dist = HorizontalDistanceXZ(pos, cpPos);
            const bool withinVert = Abs(pos.y_ - cpPos.y_) <= VerticalCheckTolerance;

            if (dist <= cp.radius_ && withinVert)
            {
                const float effectiveSpeed = Max(hSpeed, player->GetModelSpeed());
                const bool stopSatisfied = !cp.requireStop_
                    || (player->IsOnGround() && effectiveSpeed <= cp.maxStopSpeed_);
                if (stopSatisfied)
                {
                    ++activeCheckpoint_;
                    if (activeCheckpoint_ >= rt.desc_.checkpoints_.size())
                    {
                        ++rt.completions_;
                        const bool isNewBest = (rt.bestTime_ < 0.0f || elapsedTime_ < rt.bestTime_);
                        if (isNewBest)
                            rt.bestTime_ = elapsedTime_;

                        lastFinishName_ = rt.desc_.name_;
                        lastFinishTime_ = elapsedTime_;
                        lastFinishPeak_ = peakSpeed_;
                        finishBannerTimer_ = 4.5f;

                        if (auto* sounds = GetSubsystem<SoundManager>())
                            sounds->Play2D("outpost_capture", 0.75f);

                        if (onAlert)
                        {
                            onAlert(Format("TRIAL COMPLETE: %s in %.2f s (peak %.1f m/s%s) — [R] Retry",
                                rt.desc_.name_.c_str(), elapsedTime_, peakSpeed_,
                                isNewBest ? ", NEW BEST!" : ""));
                        }
                        URHO3D_LOGINFO("MovementLab: '{}' completed in {:.2f}s (peak {:.1f} m/s, best {:.2f}s)",
                            rt.desc_.name_.c_str(), elapsedTime_, peakSpeed_, rt.bestTime_);

                        activeTrial_ = -1;
                        activeCheckpoint_ = 0;
                        insideStartCooldown_ = 1.2f;
                        UpdateMarkerHighlights();
                    }
                    else
                    {
                        if (auto* sounds = GetSubsystem<SoundManager>())
                            sounds->Play2D("credit_pickup", 0.75f);
                        if (onAlert)
                        {
                            const auto& nextCp = rt.desc_.checkpoints_[activeCheckpoint_];
                            onAlert(Format("Checkpoint %u/%u! Next: %s",
                                activeCheckpoint_, rt.desc_.checkpoints_.size(), nextCp.label_.c_str()));
                        }
                        UpdateMarkerHighlights();
                    }
                }
            }
        }
    }

    RefreshHud(player);
}

void MovementLab::RefreshHud(const PlayerController* player)
{
    if (!text_ || !player)
        return;

    ea::string line1 = "MOVEMENT LAB  ";
    for (unsigned i = 0; i < zones_.size(); ++i)
    {
        if (i > 0)
            line1 += " | ";
        line1 += Format("%s[%u]%s",
            static_cast<int>(i) == activeZone_ ? "*" : "",
            i + 1,
            zones_[i].name_.c_str());
    }
    line1 += "  | [R] Retry | [F4] Tuner";

    ea::string line2;
    if (activeTrial_ >= 0 && static_cast<unsigned>(activeTrial_) < trials_.size())
    {
        const TrialRuntime& rt = trials_[static_cast<unsigned>(activeTrial_)];
        const unsigned cpIdx = Min(activeCheckpoint_, static_cast<unsigned>(rt.desc_.checkpoints_.size() - 1));
        const MovementTrialCheckpointDesc& cp = rt.desc_.checkpoints_[cpIdx];
        const Vector3& cpPos = rt.checkpoints_[cpIdx].position_;
        const float dist = HorizontalDistanceXZ(player->GetPosition(), cpPos);
        const bool inZone = dist <= cp.radius_ && Abs(player->GetPosition().y_ - cpPos.y_) <= VerticalCheckTolerance;

        ea::string bestStr = rt.bestTime_ >= 0.0f ? Format("Best %.2fs", rt.bestTime_) : "Best --";
        ea::string stopCue = (cp.requireStop_ && inZone)
            ? Format(" | BRAKE! (<= %.1f m/s on ground)", cp.maxStopSpeed_)
            : "";
        line2 = Format("TRIAL: %s | %.2fs | Peak %.1f m/s | %s (%.0fm) | %s%s",
            rt.desc_.name_.c_str(), elapsedTime_, peakSpeed_, cp.label_.c_str(), dist,
            bestStr.c_str(), stopCue.c_str());
    }
    else if (finishBannerTimer_ > 0.0f && lastFinishTime_ >= 0.0f)
    {
        line2 = Format("FINISHED: %s in %.2fs (Peak %.1f m/s) — Press [R] to retry or [1-%u] to switch zone",
            lastFinishName_.c_str(), lastFinishTime_, lastFinishPeak_, zones_.size());
    }
    else
    {
        line2 = Format("Step onto a cyan Start Pad or press [1-%u] to start a zone trial. [F4] opens the live parameter tuner.",
            zones_.size());
    }

    text_->SetText(line1 + "\n" + line2);
    if (panel_)
    {
        const int w = Max(760, text_->GetWidth() + 28);
        panel_->SetFixedSize(w, 52);
    }
}

}
