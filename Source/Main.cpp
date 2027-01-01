//
// Entry point.
//
#include <CLI11/CLI11.hpp>

#include <Urho3D/Graphics/Graphics.h>

#include <cstdio>

#include <Urho3D/Engine/Application.h>
#include <Urho3D/Engine/Engine.h>
#include <Urho3D/Engine/EngineDefs.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/Math/Random.h>

#include "Game.h"
#include "Test/SelfTest.h"

using namespace Urho3D;

/// Bootstraps the engine and runs the game.
///
/// The order matters: Setup() runs BEFORE the command line is parsed, so it may only *register*
/// options. Their values are read in Start(), which runs after parsing. The engine also registers
/// its own options (--headless among them) after Setup(), so nothing here may collide with an
/// engine parameter name.
class NationsRevengeApplication : public Application
{
    URHO3D_OBJECT(NationsRevengeApplication, Application);

public:
    explicit NationsRevengeApplication(Context* context)
        : Application(context)
    {
    }

    void Setup() override
    {
        engineParameters_[EP_APPLICATION_NAME] = "Nations Revenge";
        engineParameters_[EP_ORGANIZATION_NAME] = "NationsRevenge";
        engineParameters_[EP_WINDOW_TITLE] = "Nations Revenge";
        engineParameters_[EP_WINDOW_WIDTH] = 1600;
        engineParameters_[EP_WINDOW_HEIGHT] = 900;
        engineParameters_[EP_FULL_SCREEN] = false;
        engineParameters_[EP_VSYNC] = true;
        engineParameters_[EP_MULTI_SAMPLE] = 4;
        engineParameters_[EP_LOG_NAME] = "NationsRevenge.log";
        // Minimize SDL audio buffer latency (clamped to Audio::MIN_BUFFERLENGTH = 20 ms -> 1024 samples at 48 kHz).
        engineParameters_[EP_SOUND_BUFFER] = 20;
        engineParameters_[EP_SOUND_MIX_RATE] = 48000;
        // ResourceRoot.ini of the project root says where Data and CoreData live.
        engineParameters_[EP_RESOURCE_PREFIX_PATHS] = NR_PROJECT_ROOT;

        CLI::App& parser = GetCommandLineParser();
        parser.add_option("--level", level_, "Level file, for example Levels/_dev_sandbox.json");
        parser.add_option("--metrics", metricsPath_,
            "Replay the movement maneuvers, write a JSON report here, and quit");
        parser.add_option("--screenshot", screenshotPath_, "Render some frames, save a PNG here, and quit");
        parser.add_option("--frames", frames_, "Frames to render before the screenshot");
        parser.add_option("--spawn", spawn_, "Override the spawn point: x,y,z,yaw (for screenshots)");
        parser.add_option("--telemetry", telemetry_, "Record per-frame movement telemetry to this CSV");
        parser.add_option("--telemetry-seconds", telemetrySeconds_, "Stop recording after this long");
        parser.add_flag("--third-person", thirdPerson_, "Start with the camera behind the character");
        parser.add_flag("--debug-menu", debugMenu_,
            "Open the station menu as soon as a station is in view (for screenshots and UI work)");
        parser.add_flag("--debug-turret", debugTurret_,
            "Climb into a turret as soon as one is in reach (for screenshots and UI work)");
        parser.add_flag("--debug-laser", debugLaser_,
            "Fire a Laser Rifle shot shortly after spawn (for beam tracer screenshots)");
        parser.add_option("--fast-forward", fastForward_,
            "Extra fixed physics steps per frame, to replay the metrics maneuvers faster than real time");
        parser.add_option("--camera", camera_,
            "Level-inspection camera for screenshots: x,y,z,targetx,targety,targetz");
        parser.add_option("--fov", fov_, "Field of view for --camera, in degrees (default 78)");
        parser.add_option("--ortho", ortho_,
            "Make --camera orthographic with this size in metres, for plan views");
        parser.add_flag("--minimap", minimap_, "Start with the minimap open (for screenshots)");
        parser.add_flag("--menu", menu_, "Open the main menu even when a level was named");
        parser.add_option("--run-seconds", runSeconds_,
            "Quit after this many seconds of play (a bounded headless run)");
        parser.add_option("--hud", hud_,
            "HUD to start with: 'player' (health and fuel bars) or 'debug' (the tuning readout)");
        parser.add_flag("--bot", bot_,
            "Drive the player with a simple defender bot (for automated combat/balance tests)");
        parser.add_flag("--no-fog", noFog_,
            "Disable distance fog (for full-map overview screenshots)");
        parser.add_flag("--self-test", selfTest_,
            "Run deterministic headless self-tests and exit");
        parser.add_option("--self-test-filter", selfTestFilter_,
            "Optional domain/name filter for --self-test (progression, combat, world, ui)");
        parser.add_option("--seed", seed_,
            "Optional deterministic RNG seed (0 uses default clock seed)");
        parser.add_option("--tuning", tuningPath_,
            "Optional saved movement tuning JSON preset (for example Cache/movement_tuning.json)");
    }

    void Start() override
    {
        if (seed_ != 0)
            SetRandomSeed(seed_);
        if (selfTest_)
        {
            const int rc = Nr::RunSelfTests(context_, ea::string(selfTestFilter_.c_str()));
            if (rc == 0)
            {
                if (auto* engine = GetSubsystem<Engine>())
                    engine->Exit();
            }
            else
            {
                ErrorExit("Self-tests failed");
            }
            return;
        }
        Nr::GameOptions options;
        // Not read from engineParameters_[EP_HEADLESS]: the engine merges command-line parameters
        // into its own map and never writes them back, so that entry always says false and every
        // headless run reported "headless false". What the game actually cares about is whether
        // there is a device to draw on, which is the condition the rest of the code branches on.
        options.headless_ = engineParameters_[EP_HEADLESS].GetBool() || !GetSubsystem<Graphics>();
        if (!level_.empty())
            options.level_ = ea::string(level_.c_str());
        // With no level named the game opens on the menu. Named levels, metrics runs, screenshot runs
        // and headless runs all go straight where they were pointed: a menu in an unattended run
        // would sit there forever waiting for a click. --menu forces it back on for screenshots.
        options.startInMenu_ = !options.headless_
            && (menu_ || (level_.empty() && metricsPath_.empty() && screenshotPath_.empty() && !bot_));
        options.bot_ = bot_;
        options.noFog_ = noFog_;
        if (!tuningPath_.empty())
            options.tuningPath_ = ea::string(tuningPath_.c_str());
        if (!metricsPath_.empty())
            options.metricsPath_ = ea::string(metricsPath_.c_str());
        if (!screenshotPath_.empty())
            options.screenshotPath_ = ea::string(screenshotPath_.c_str());
        if (frames_ > 0)
            options.screenshotFrames_ = frames_;
        if (fastForward_ > 0)
            options.fastForward_ = fastForward_;

        options.debugMenu_ = debugMenu_;
        options.debugTurret_ = debugTurret_;
        options.debugLaser_ = debugLaser_;
        options.thirdPerson_ = thirdPerson_;

        if (!camera_.empty())
        {
            float px = 0.0f, py = 0.0f, pz = 0.0f, tx = 0.0f, ty = 0.0f, tz = 0.0f;
            if (sscanf(camera_.c_str(), "%f,%f,%f,%f,%f,%f", &px, &py, &pz, &tx, &ty, &tz) == 6)
            {
                options.hasFloatingCamera_ = true;
                options.floatingCameraPosition_ = Vector3(px, py, pz);
                options.floatingCameraTarget_ = Vector3(tx, ty, tz);
            }
            else
            {
                URHO3D_LOGERROR("--camera expects x,y,z,targetx,targety,targetz");
            }
        }
        options.floatingCameraFov_ = fov_;
        options.floatingCameraOrthoSize_ = ortho_;
        options.minimap_ = minimap_;
        if (hud_ == "debug")
            options.hudDebug_ = true;
        else if (!hud_.empty() && hud_ != "player")
            URHO3D_LOGERROR("--hud expects 'player' or 'debug'");

        if (!telemetry_.empty())
        {
            options.telemetryPath_ = ea::string(telemetry_.c_str());
            options.telemetrySeconds_ = telemetrySeconds_;
        }
        if (runSeconds_ > 0.0f)
            options.runSeconds_ = runSeconds_;

        if (!spawn_.empty())
        {
            float x = 0.0f, y = 0.0f, z = 0.0f, yaw = 0.0f;
            if (sscanf(spawn_.c_str(), "%f,%f,%f,%f", &x, &y, &z, &yaw) == 4)
            {
                options.spawnOverride_ = Vector3(x, y, z);
                options.spawnYawOverride_ = yaw;
                options.hasSpawnOverride_ = true;
            }
            else
            {
                URHO3D_LOGERROR("--spawn expects x,y,z,yaw");
            }
        }
        game_ = MakeShared<Nr::Game>(context_, options);
        game_->Start();
    }

    void Stop() override
    {
        game_.Reset();
    }

private:
    std::string level_;
    std::string metricsPath_;
    std::string screenshotPath_;
    int frames_{};
    int fastForward_{};
    std::string spawn_;
    bool debugMenu_{};
    bool debugTurret_{};
    bool debugLaser_{};
    bool thirdPerson_{};
    std::string telemetry_;
    float telemetrySeconds_{};
    std::string camera_;
    float fov_{78.0f};
    float ortho_{};
    bool minimap_{};
    bool menu_{};
    float runSeconds_{};
    std::string hud_;
    bool bot_{};
    bool noFog_{};
    bool selfTest_{};
    std::string selfTestFilter_;
    unsigned seed_{0};
    std::string tuningPath_;

    SharedPtr<Nr::Game> game_;
};

URHO3D_DEFINE_APPLICATION_MAIN(NationsRevengeApplication)
