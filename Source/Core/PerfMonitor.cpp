#include "Core/PerfMonitor.h"

#include <algorithm>

#include <Urho3D/IO/File.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/MathDefs.h>
#include <Urho3D/Scene/Node.h>
#include <Urho3D/Scene/Scene.h>

#include "Movement/PlayerController.h"
#include "World/CreditPickup.h"
#include "World/Enemy.h"
#include "World/HealPack.h"
#include "World/WeaponDrop.h"

namespace Nr
{

namespace
{

void ComputeBufferStats(const float* samples, unsigned count, unsigned capacity,
    float& outAvg, float& outP95, float& outMax)
{
    if (count == 0)
    {
        outAvg = 0.0f;
        outP95 = 0.0f;
        outMax = 0.0f;
        return;
    }

    constexpr unsigned MaxSamples = PerfMonitor::SampleCapacity;
    const unsigned n = count < capacity ? (count < MaxSamples ? count : MaxSamples)
                                        : (capacity < MaxSamples ? capacity : MaxSamples);
    float sorted[MaxSamples];
    double sum = 0.0;
    for (unsigned i = 0; i < n; ++i)
    {
        sorted[i] = samples[i];
        sum += static_cast<double>(samples[i]);
    }
    std::sort(sorted, sorted + n);
    const unsigned p95Idx = n > 1
        ? Min(n - 1, static_cast<unsigned>(0.95f * static_cast<float>(n - 1) + 0.5f))
        : 0u;
    outAvg = static_cast<float>(sum / static_cast<double>(n));
    outP95 = sorted[p95Idx];
    outMax = sorted[n - 1];
}

} // namespace

PerfMonitor::PerfMonitor(Context* context)
    : Object(context)
{
}

void PerfMonitor::Reset()
{
    hasFrameStart_ = false;
    hasPhysStart_ = false;
    frameSampleHead_ = 0;
    frameSampleCount_ = 0;
    physSampleHead_ = 0;
    physSampleCount_ = 0;
    totalFrames_ = 0;
    frameTimeSumMs_ = 0.0;
    maxFrameMs_ = 0.0f;
    physStepCount_ = 0;
    physTimeSumMs_ = 0.0;
    maxPhysMs_ = 0.0f;
    countsTimer_ = 0.0f;
    cachedNodeCount_ = 0;
    cachedEnemyCount_ = 0;
    cachedProjectileCount_ = 0;
    cachedPickupCount_ = 0;
    perfLogged_ = false;
}

void PerfMonitor::BeginFrame(bool active)
{
    if (active)
    {
        frameStartTime_ = std::chrono::steady_clock::now();
        hasFrameStart_ = true;
    }
    else
    {
        hasFrameStart_ = false;
    }
}

void PerfMonitor::EndFrame(bool active)
{
    if (!active || !hasFrameStart_)
        return;

    const double ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - frameStartTime_).count();
    const float frameMs = static_cast<float>(ms);
    frameSamples_[frameSampleHead_] = frameMs;
    frameSampleHead_ = (frameSampleHead_ + 1) % SampleCapacity;
    if (frameSampleCount_ < SampleCapacity)
        ++frameSampleCount_;
    ++totalFrames_;
    frameTimeSumMs_ += ms;
    maxFrameMs_ = Max(maxFrameMs_, frameMs);
    hasFrameStart_ = false;
}

void PerfMonitor::BeginPhysicsStep(bool active)
{
    if (active)
    {
        physStepStartTime_ = std::chrono::steady_clock::now();
        hasPhysStart_ = true;
    }
}

void PerfMonitor::EndPhysicsStep(bool active)
{
    if (!active || !hasPhysStart_)
        return;

    const double ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - physStepStartTime_).count();
    const float physMs = static_cast<float>(ms);
    physSamples_[physSampleHead_] = physMs;
    physSampleHead_ = (physSampleHead_ + 1) % SampleCapacity;
    if (physSampleCount_ < SampleCapacity)
        ++physSampleCount_;
    ++physStepCount_;
    physTimeSumMs_ += ms;
    maxPhysMs_ = Max(maxPhysMs_, physMs);
    hasPhysStart_ = false;
}

void PerfMonitor::RefreshSceneCounts(Scene* scene)
{
    if (!scene)
    {
        cachedNodeCount_ = 0;
        cachedEnemyCount_ = 0;
        cachedProjectileCount_ = 0;
        cachedPickupCount_ = 0;
        return;
    }

    scanNodes_.clear();
    scene->GetChildren(scanNodes_, true);
    cachedNodeCount_ = scanNodes_.size();

    unsigned enemies = 0;
    unsigned projectiles = 0;
    unsigned pickups = 0;
    for (Node* node : scanNodes_)
    {
        if (!node)
            continue;
        if (auto* enemy = node->GetComponent<Enemy>(); enemy && enemy->IsAlive())
            ++enemies;
        if (node->IsEnabled())
        {
            if (node->GetName() == "Projectile")
                ++projectiles;
            if (node->HasComponent<WeaponDrop>() || node->HasComponent<HealPack>()
                || node->HasComponent<CreditPickup>())
                ++pickups;
        }
    }
    cachedEnemyCount_ = enemies;
    cachedProjectileCount_ = projectiles;
    cachedPickupCount_ = pickups;
}

void PerfMonitor::UpdatePeriodicCounts(Scene* scene, float timeStep)
{
    countsTimer_ -= timeStep;
    if (countsTimer_ <= 0.0f)
    {
        RefreshSceneCounts(scene);
        countsTimer_ = 0.25f;
    }
}

PerfStats PerfMonitor::ComputeSnapshot() const
{
    PerfStats stats;
    ComputeBufferStats(frameSamples_, frameSampleCount_, SampleCapacity,
        stats.avgFrameMs_, stats.p95FrameMs_, stats.maxFrameMs_);
    ComputeBufferStats(physSamples_, physSampleCount_, SampleCapacity,
        stats.avgPhysMs_, stats.p95PhysMs_, stats.maxPhysMs_);
    stats.fps_ = stats.avgFrameMs_ > 0.0f ? 1000.0f / stats.avgFrameMs_ : 0.0f;
    stats.nodeCount_ = cachedNodeCount_;
    stats.enemyCount_ = cachedEnemyCount_;
    stats.projectileCount_ = cachedProjectileCount_;
    stats.pickupCount_ = cachedPickupCount_;
    return stats;
}

void PerfMonitor::LogSummary(Scene* scene)
{
    if (perfLogged_ || totalFrames_ == 0)
        return;

    perfLogged_ = true;
    RefreshSceneCounts(scene);
    const PerfStats rolling = ComputeSnapshot();
    const float avgFrameMs = static_cast<float>(frameTimeSumMs_ / static_cast<double>(totalFrames_));
    const float fps = avgFrameMs > 0.0f ? 1000.0f / avgFrameMs : 0.0f;
    const float avgPhysMs = physStepCount_ > 0
        ? static_cast<float>(physTimeSumMs_ / static_cast<double>(physStepCount_))
        : 0.0f;

    URHO3D_LOGINFO(
        "[perf] frames={} fps={:.1f} frame_ms(avg={:.2f} p95={:.2f} max={:.2f}) "
        "phys_ms(avg={:.2f} p95={:.2f} max={:.2f}) nodes={} enemies={}",
        totalFrames_, fps, avgFrameMs, rolling.p95FrameMs_, maxFrameMs_,
        avgPhysMs, rolling.p95PhysMs_, maxPhysMs_, cachedNodeCount_, cachedEnemyCount_);
}

void PerfMonitor::StartTelemetry(const ea::string& path, float seconds, bool quitWhenDone,
    const PlayerController* player)
{
    if (!player || telemetryActive_)
        return;

    telemetryPath_ = path;
    telemetryLimit_ = seconds;
    telemetryElapsed_ = 0.0f;
    telemetryRows_.clear();
    telemetryRows_.push_back(
        "t,x,y,z,modelVx,modelVz,measVx,measVy,measVz,controllerVy,fallSpeed,onGround,skiing,"
        "thrusting,slope,probe,probeDistance,energy");

    telemetryActive_ = true;
    telemetryQuitsWhenDone_ = quitWhenDone;
    URHO3D_LOGINFO("Telemetry: recording to '{}'", telemetryPath_.c_str());
}

bool PerfMonitor::SampleTelemetry(float timeStep, const PlayerController* player)
{
    if (!telemetryActive_ || !player)
        return false;

    telemetryElapsed_ += timeStep;

    const Vector3 position = player->GetPosition();
    const Vector3 measured = player->GetMeasuredVelocity();
    const Vector3 model = player->GetModelVelocity();

    telemetryRows_.push_back(Format(
        "%.4f,%.4f,%.4f,%.4f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.2f,%d,%d,%d,%.1f,%d,%.3f,%.2f",
        telemetryElapsed_, position.x_, position.y_, position.z_,
        model.x_, model.z_, measured.x_, measured.y_, measured.z_,
        player->GetVerticalVelocity(), player->GetFallSpeed(), player->IsOnGround() ? 1 : 0,
        player->IsSkiing() ? 1 : 0, player->IsThrusting() ? 1 : 0,
        player->GetSlopeDegrees(), player->HasGroundNormal() ? 1 : 0,
        player->GetGroundDistance(), player->GetEnergy()));

    if (telemetryLimit_ > 0.0f && telemetryElapsed_ >= telemetryLimit_)
        return StopTelemetry();

    return false;
}

bool PerfMonitor::StopTelemetry()
{
    if (!telemetryActive_)
        return false;

    telemetryActive_ = false;

    File file(context_, telemetryPath_, FILE_WRITE);
    if (!file.IsOpen())
    {
        URHO3D_LOGERROR("Telemetry: could not write '{}'", telemetryPath_.c_str());
        return false;
    }

    for (const ea::string& row : telemetryRows_)
    {
        file.Write(row.c_str(), row.length());
        file.Write("\n", 1);
    }

    URHO3D_LOGINFO("Telemetry: wrote {} samples to '{}'", telemetryRows_.size() - 1,
        telemetryPath_.c_str());

    return telemetryQuitsWhenDone_;
}

}
