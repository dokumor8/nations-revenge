#include "Test/MetricsRunner.h"

#include <Urho3D/IO/File.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Scene/Node.h>

#include "Combat/Health.h"
#include "Input/InputSource.h"
#include "Movement/PlayerController.h"
#include "Ui/DebugOverlay.h"

namespace Nr
{

MetricsRunner::MetricsRunner(Context* context)
    : Object(context)
{
}

void MetricsRunner::Setup(PlayerController* player, ScriptedInputSource* input,
    ea::vector<Maneuver> maneuvers, const ea::string& outputPath, const ea::string& header)
{
    player_ = player;
    input_ = input;
    maneuvers_ = std::move(maneuvers);
    outputPath_ = outputPath;
    header_ = header;
    results_.clear();
    currentIndex_ = 0;
    finished_ = false;
}

void MetricsRunner::Begin()
{
    if (maneuvers_.empty() || !player_ || !input_)
    {
        finished_ = true;
        return;
    }

    StartManeuver(0);
}

void MetricsRunner::StartManeuver(unsigned index)
{
    currentIndex_ = index;
    elapsed_ = 0.0f;
    topSpeed_ = 0.0f;

    const Maneuver& maneuver = maneuvers_[index];
    player_->WarpTo(maneuver.start_, maneuver.startYaw_);
    player_->ResetMeasurements();
    input_->SetPhases(maneuver.phases_);

    phase_ = Phase::Settling;
    settleElapsed_ = 0.0f;
    traceTimer_ = 0.0f;
    startPosition_ = maneuver.start_;
    startEnergy_ = player_->GetEnergy();
    // The script is armed only when measurement starts, so settling cannot eat a short phase.
    input_->SetPhases({});
    // A combat scenario's shot is per maneuver, exactly like the input script and the settled state.
    pendingTestShot_ = false;
    testShotFired_ = false;
    measurementsReset_ = false;
    URHO3D_LOGINFO("[metrics] {} — {}", maneuver.name_.c_str(), maneuver.intent_.c_str());
}

void MetricsRunner::Step(float timeStep)
{
    if (finished_ || currentIndex_ >= maneuvers_.size())
        return;

    const Maneuver& maneuver = maneuvers_[currentIndex_];

    if (phase_ == Phase::Settling)
    {
        settleElapsed_ += timeStep;
        if (settleElapsed_ < maneuver.settleTime_)
            return;

        // From here on the player is resting on the ground with clean state, so the run starts.
        phase_ = Phase::Running;
        elapsed_ = 0.0f;
        topSpeed_ = 0.0f;
        traceTimer_ = 0.0f;
        player_->ResetMeasurements();
        player_->SetTestVelocity(maneuver.startVelocity_);
        input_->SetPhases(maneuver.phases_);
        startPosition_ = player_->GetPosition();
        startEnergy_ = player_->GetEnergy();
        Health* health = GetPlayerHealth();
        startHealth_ = health ? health->GetCurrent() : 0.0f;
        return;
    }

    elapsed_ += timeStep;
    if (maneuver.resetMeasurementsAt_ >= 0.0f && !measurementsReset_
        && elapsed_ >= maneuver.resetMeasurementsAt_)
    {
        measurementsReset_ = true;
        topSpeed_ = 0.0f;
        player_->ResetMeasurements();
        startPosition_ = player_->GetPosition();
        startEnergy_ = player_->GetEnergy();
        Health* health = GetPlayerHealth();
        startHealth_ = health ? health->GetCurrent() : 0.0f;
    }
    topSpeed_ = Max(topSpeed_, player_->GetMeasuredSpeed());

    // A combat maneuver asks its owner for one scripted shot at the chosen moment. It is not fired
    // here: this runs in the physics pre-step, and a projectile rigid body must not be created in
    // the middle of Bullet's own tick. TakePendingTestShot hands the request to the update path.
    if (maneuver.fireAtTime_ >= 0.0f && !testShotFired_ && elapsed_ >= maneuver.fireAtTime_)
    {
        testShotFired_ = true;
        pendingTestShot_ = true;
        testShotDirection_ = maneuver.fireDirection_;
    }

    traceTimer_ -= timeStep;
    if (traceTimer_ <= 0.0f && elapsed_ >= maneuver.traceFrom_)
    {
        traceTimer_ = maneuver.traceInterval_;
        const Vector3 position = player_->GetPosition();
        Health* health = GetPlayerHealth();
        URHO3D_LOGINFO(
            "[trace] {:<14} t={:>5.1f} pos=({:>7.1f},{:>7.1f},{:>7.1f}) spd={:>6.1f} vy={:>6.1f} "
            "ground={} ski={} slope={:>5.1f} probe={} d={:>4.2f} model={:>6.1f} thrust={} energy={:>5.1f} hp={:>5.0f}",
            maneuver.name_.c_str(), elapsed_, position.x_, position.y_, position.z_,
            player_->GetMeasuredSpeed(), player_->GetVerticalVelocity(),
            player_->IsOnGround() ? 1 : 0, player_->IsSkiing() ? 1 : 0, player_->GetSlopeDegrees(),
            player_->HasGroundNormal() ? 1 : 0, player_->GetGroundDistance(), player_->GetModelSpeed(),
            player_->IsThrusting() ? 1 : 0, player_->GetEnergy(), health ? health->GetCurrent() : 0.0f);
    }

    if (elapsed_ >= maneuver.duration_)
        FinishManeuver();
}

void MetricsRunner::FinishManeuver()
{
    const Maneuver& maneuver = maneuvers_[currentIndex_];
    const Vector3 position = player_->GetPosition();
    const Vector3 delta = position - startPosition_;

    ManeuverResult result;
    result.name_ = maneuver.name_;
    result.intent_ = maneuver.intent_;
    result.topSpeed_ = topSpeed_;
    result.endSpeed_ = player_->GetMeasuredSpeed();
    // Horizontal distance: "how far did that launch carry me" is a ground-plane question.
    result.distance_ = Vector3(delta.x_, 0.0f, delta.z_).Length();
    result.peakHeight_ = player_->GetPeakHeight();
    result.energyUsed_ = startEnergy_ - player_->GetEnergy();
    result.duration_ = elapsed_;
    Health* health = GetPlayerHealth();
    result.healthLost_ = health ? Max(0.0f, startHealth_ - health->GetCurrent()) : 0.0f;
    result.endPosition_ = position;
    results_.push_back(result);

    if (currentIndex_ + 1 >= maneuvers_.size())
        finished_ = true;
    else
        StartManeuver(currentIndex_ + 1);
}

void MetricsRunner::WriteReport()
{
    URHO3D_LOGINFO("=== metrics: {} ===", header_.c_str());
    URHO3D_LOGINFO("{:<16} {:>9} {:>9} {:>9} {:>9} {:>8} {:>8}", "maneuver", "top m/s", "end m/s",
        "dist m", "peak m", "energy", "hp lost");
    for (const ManeuverResult& result : results_)
    {
        URHO3D_LOGINFO("{:<16} {:>9.1f} {:>9.1f} {:>9.1f} {:>9.1f} {:>8.0f} {:>8.0f}",
            result.name_.c_str(), result.topSpeed_, result.endSpeed_, result.distance_,
            result.peakHeight_, result.energyUsed_, result.healthLost_);
    }

    ea::string json;
    json += "{\n";
    json += Format("  \"header\": \"%s\",\n", header_.c_str());
    json += "  \"maneuvers\": [\n";
    for (unsigned i = 0; i < results_.size(); ++i)
    {
        const ManeuverResult& result = results_[i];
        json += "    {";
        json += Format("\"name\": \"%s\", ", result.name_.c_str());
        json += Format("\"topSpeed\": %.2f, ", result.topSpeed_);
        json += Format("\"endSpeed\": %.2f, ", result.endSpeed_);
        json += Format("\"distance\": %.2f, ", result.distance_);
        json += Format("\"peakHeight\": %.2f, ", result.peakHeight_);
        json += Format("\"energyUsed\": %.2f, ", result.energyUsed_);
        json += Format("\"duration\": %.2f, ", result.duration_);
        json += Format("\"healthLost\": %.2f, ", result.healthLost_);
        json += Format("\"endPosition\": [%.2f, %.2f, %.2f]}", result.endPosition_.x_,
            result.endPosition_.y_, result.endPosition_.z_);
        json += (i + 1 < results_.size()) ? ",\n" : "\n";
    }
    json += "  ]\n}\n";

    if (!outputPath_.empty())
    {
        File file(context_, outputPath_, FILE_WRITE);
        if (file.IsOpen())
        {
            file.Write(json.c_str(), json.length());
            URHO3D_LOGINFO("Metrics report written to {}", outputPath_.c_str());
        }
        else
        {
            URHO3D_LOGERROR("Could not write the metrics report to {}", outputPath_.c_str());
        }
    }
}

bool MetricsRunner::TakePendingTestShot(Vector3& direction)
{
    if (!pendingTestShot_)
        return false;

    pendingTestShot_ = false;
    direction = testShotDirection_;
    return true;
}

Health* MetricsRunner::GetPlayerHealth() const
{
    Node* node = player_ ? player_->GetNode() : nullptr;
    return node ? node->GetComponent<Health>() : nullptr;
}

}
